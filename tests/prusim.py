#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
pruddp - cycle-counting simulator for the PRU0 firmware.

Runs the real firmware ELF (decoded from pru-objdump's disassembly), with
PRU shared RAM and the PRU0 control registers (CTRL, CYCLE) modelled, logs
every write to R30 with its cycle time, and decodes the waveform on each
output back into 24-bit pixel words. Only the instructions the firmware
uses are implemented; anything else stops the run with an error.

Instruction costs are a model, not the TRM: 1 cycle per instruction, and
LBBO/SBBO cost a fixed latency plus one cycle per 4 bytes. The firmware
times its edges from the cycle counter, so the costs only move jitter and
how much of each window the work uses; the tests run with optimistic and
pessimistic costs.

Usage: prusim.py [--objdump pru-objdump] firmware.elf   (runs the self-tests)
"""
import argparse
import random
import re
import subprocess
import sys

SHARED_BASE = 0x00010000
SHARED_SIZE = 0x3000
CTRL_BASE = 0x00022000
CYCLE_OFF = 0x0C
CTR_EN = 1 << 3

# control block offsets (firmware/shared.h)
CB = dict(MAGIC=0x00, VERSION=0x04, CMD=0x08, NPIX=0x0C, NSLOTS=0x10, T0H=0x14,
          T1H=0x18, TBIT=0x1C, TRESET=0x20, ACTIVE=0x24, SLOTBITS=0x28,
          FRAMES=0x30, STATUS=0x34, HEARTBEAT=0x38, FRAME=0x100)
MAGIC = 0x50444450
STATUS_READY = 0x59444552
REG_ALIAS = {"sp": 2, "ra": 3, "fp": 4}


class SimError(Exception):
    pass


def parse_objdump(objdump, elf):
    out = subprocess.run([objdump, "-d", elf], check=True, capture_output=True, text=True).stdout
    prog = {}
    line_re = re.compile(r"^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(\S+)\s*(.*)$")
    for line in out.splitlines():
        m = line_re.match(line)
        if not m:
            continue
        addr = int(m.group(1), 16)
        ops = [o.strip() for o in m.group(4).split(",")] if m.group(4).strip() else []
        prog[addr] = (m.group(3), ops, line.strip())
    if not prog:
        raise SimError("no instructions found in objdump output")
    return prog


class Field:
    """A register operand: byte offset in the register file and width in bytes."""
    __slots__ = ("reg", "off", "width")

    def __init__(self, text):
        t = text.strip().lstrip("&")
        m = re.match(r"^(r(\d+)|sp|ra|fp)(?:\.([bw])(\d))?$", t)
        if not m:
            raise SimError("bad register operand '%s'" % text)
        self.reg = int(m.group(2)) if m.group(2) is not None else REG_ALIAS[m.group(1)]
        sel, idx = m.group(3), m.group(4)
        if sel is None:
            self.off, self.width = self.reg * 4, 4
        elif sel == "b":
            self.off, self.width = self.reg * 4 + int(idx), 1
        else:
            self.off, self.width = self.reg * 4 + int(idx), 2


def is_reg(text):
    return re.match(r"^&?(r\d+|sp|ra|fp)(\.[bw]\d)?$", text.strip()) is not None


class PRU:
    def __init__(self, prog, shared, lbbo_lat=3, sbbo_lat=2):
        self.prog = prog
        self.regs = bytearray(128)
        self.shared = shared            # bytearray(SHARED_SIZE)
        self.pc = min(prog)             # entry: first instruction of .text
        self.t = 0                      # cycles since start
        self.lbbo_lat = lbbo_lat
        self.sbbo_lat = sbbo_lat
        self.ctrl = 0x8003              # running: RUNSTATE, EN, SOFT_RST_N (reads 1); counter off
        self.cyc_value = 0
        self.cyc_since = 0
        self.r30_log = []               # (cycle, value)
        self.writes = []                # (cycle, shared offset, value) for words written

    # registers ---------------------------------------------------------
    def rd(self, f):
        return int.from_bytes(self.regs[f.off:f.off + f.width], "little")

    def wr(self, f, v):
        v &= (1 << (8 * f.width)) - 1
        self.regs[f.off:f.off + f.width] = v.to_bytes(f.width, "little")
        if f.reg == 30:
            self.r30_log.append((self.t, self.rd(Field("r30"))))

    def op(self, text):
        text = text.strip()
        if is_reg(text):
            return self.rd(Field(text))
        return int(text, 0)

    # memory ------------------------------------------------------------
    def cycle_now(self):
        if self.ctrl & CTR_EN:
            return min(self.cyc_value + (self.t - self.cyc_since), 0xFFFFFFFF)
        return self.cyc_value

    def mem_read(self, addr, n):
        if SHARED_BASE <= addr and addr + n <= SHARED_BASE + SHARED_SIZE:
            o = addr - SHARED_BASE
            return bytes(self.shared[o:o + n])
        if addr == CTRL_BASE and n == 4:
            return self.ctrl.to_bytes(4, "little")
        if addr == CTRL_BASE + CYCLE_OFF and n == 4:
            return self.cycle_now().to_bytes(4, "little")
        raise SimError("read of %d bytes at 0x%x not modelled" % (n, addr))

    def mem_write(self, addr, data):
        n = len(data)
        if SHARED_BASE <= addr and addr + n <= SHARED_BASE + SHARED_SIZE:
            o = addr - SHARED_BASE
            self.shared[o:o + n] = data
            if n == 4:
                self.writes.append((self.t, o, int.from_bytes(data, "little")))
            return
        if addr == CTRL_BASE and n == 4:
            new = int.from_bytes(data, "little")
            if not new & 1:
                raise SimError("firmware cleared SOFT_RST_N (would reset itself)")
            if (self.ctrl & CTR_EN) and not (new & CTR_EN):
                self.cyc_value = self.cycle_now()
            if not (self.ctrl & CTR_EN) and (new & CTR_EN):
                self.cyc_since = self.t
            self.ctrl = new
            return
        if addr == CTRL_BASE + CYCLE_OFF and n == 4:
            if self.ctrl & CTR_EN:
                raise SimError("CYCLE written while the counter runs (ignored by hardware)")
            self.cyc_value = int.from_bytes(data, "little")
            return
        raise SimError("write of %d bytes at 0x%x not modelled" % (n, addr))

    # execution ---------------------------------------------------------
    def step(self):
        if self.pc not in self.prog:
            raise SimError("pc 0x%x outside the program" % self.pc)
        mn, ops, text = self.prog[self.pc]
        cost = 1
        nxt = self.pc + 4

        def target(s):
            return int(s.split()[0], 16)

        if mn == "ldi":
            self.wr(Field(ops[0]), int(ops[1], 0))
        elif mn == "mov":
            self.wr(Field(ops[0]), self.op(ops[1]))
        elif mn in ("add", "sub", "lsl", "and", "or"):
            a, b = self.op(ops[1]), self.op(ops[2])
            v = {"add": a + b, "sub": a - b, "lsl": a << (b & 31),
                 "and": a & b, "or": a | b}[mn]
            self.wr(Field(ops[0]), v)
        elif mn in ("set", "clr"):
            a, bit = self.op(ops[1]), self.op(ops[2]) & 31
            self.wr(Field(ops[0]), a | (1 << bit) if mn == "set" else a & ~(1 << bit))
        elif mn == "zero":
            f = Field(ops[0])
            n = int(ops[1], 0)
            self.regs[f.off:f.off + n] = bytes(n)
        elif mn in ("lbbo", "sbbo"):
            f = Field(ops[0])
            base = self.op(ops[1])
            off = self.op(ops[2])
            n = self.op(ops[3])
            addr = (base + off) & 0xFFFFFFFF
            if not 1 <= n <= 124 or f.off + n > 128:
                raise SimError("%s count %d out of range: %s" % (mn, n, text))
            if mn == "lbbo":
                self.regs[f.off:f.off + n] = self.mem_read(addr, n)
                cost = self.lbbo_lat + (n + 3) // 4
            else:
                self.mem_write(addr, bytes(self.regs[f.off:f.off + n]))
                cost = self.sbbo_lat + (n + 3) // 4
        elif mn == "qba":
            nxt = target(ops[0])
        elif mn in ("qbeq", "qbne", "qblt", "qbgt", "qbbc", "qbbs"):
            r1 = self.rd(Field(ops[1]))
            o = self.op(ops[2])
            take = {"qbeq": o == r1, "qbne": o != r1, "qblt": o < r1, "qbgt": o > r1,
                    "qbbc": not (r1 >> (o & 31)) & 1, "qbbs": bool((r1 >> (o & 31)) & 1)}[mn]
            if take:
                nxt = target(ops[0])
        else:
            raise SimError("instruction not modelled: %s" % text)
        self.t += cost
        self.pc = nxt

    def run_until(self, cond, max_cycles):
        limit = self.t + max_cycles
        while not cond(self):
            if self.t > limit:
                raise SimError("timeout after %d cycles at pc 0x%x" % (max_cycles, self.pc))
            self.step()

    # helpers -------------------------------------------------------------
    def word(self, off):
        return int.from_bytes(self.shared[off:off + 4], "little")

    def set_word(self, off, v):
        self.shared[off:off + 4] = (v & 0xFFFFFFFF).to_bytes(4, "little")


def build_shared(npix, slot_bits, words, t0h, t1h, tbit, treset, magic=MAGIC, cmd=1, nslots=None):
    sh = bytearray(SHARED_SIZE)

    def put(off, v):
        sh[off:off + 4] = (v & 0xFFFFFFFF).to_bytes(4, "little")
    ns = len(slot_bits) if nslots is None else nslots
    active = 0
    sb = [0, 0]
    for s, b in enumerate(slot_bits):
        active |= 1 << b
        sb[s // 4] |= b << (8 * (s % 4))
    put(CB["MAGIC"], magic)
    put(CB["VERSION"], 1)
    put(CB["CMD"], cmd)
    put(CB["NPIX"], npix)
    put(CB["NSLOTS"], ns)
    put(CB["T0H"], t0h)
    put(CB["T1H"], t1h)
    put(CB["TBIT"], tbit)
    put(CB["TRESET"], treset)
    put(CB["ACTIVE"], active)
    put(CB["SLOTBITS"], sb[0])
    put(CB["SLOTBITS"] + 4, sb[1])
    for i, w in enumerate(words):
        put(CB["FRAME"] + 4 * i, w)
    return sh


def boot(prog, shared, **costs):
    """Run the firmware from reset until it reaches its idle poll with the
    shared RAM content restored (the boot code clears MAGIC and CMD)."""
    saved = bytes(shared[:0x10])
    p = PRU(prog, shared, **costs)
    p.run_until(lambda q: q.word(CB["STATUS"]) == STATUS_READY, 1000)
    shared[:0x10] = saved          # the ARM writes its request after boot
    return p


def decode(p, slot_bits, t0h, t1h, tbit, tol):
    """Decode R30 activity of one frame into per-slot lists of 24-bit words."""
    log = p.r30_log
    active = 0
    for b in slot_bits:
        active |= 1 << b
    for _, v in log:
        if v & ~active:
            raise SimError("an inactive R30 bit went high: 0x%x" % v)
    result = []
    rises_all = []
    for b in slot_bits:
        level, rise = 0, None
        pulses = []
        for t, v in log:
            bit = (v >> b) & 1
            if bit and not level:
                rise = t
            elif level and not bit:
                pulses.append((rise, t - rise))
            level = bit
        if level:
            raise SimError("output bit %d left high" % b)
        bits = []
        for k, (r, h) in enumerate(pulses):
            if abs(h - t0h) <= tol:
                bits.append(0)
            elif abs(h - t1h) <= tol:
                bits.append(1)
            else:
                raise SimError("bit %d pulse %d: high %d cycles (T0H %d, T1H %d)" % (b, k, h, t0h, t1h))
            if k and abs((r - pulses[k - 1][0]) - tbit) > tol:
                raise SimError("bit %d pulse %d: period %d cycles (TBIT %d)" % (b, k, r - pulses[k - 1][0], tbit))
        if len(bits) % 24:
            raise SimError("bit %d: %d bits is not whole pixels" % (b, len(bits)))
        words = []
        for i in range(0, len(bits), 24):
            w = 0
            for x in bits[i:i + 24]:
                w = (w << 1) | x
            words.append(w)
        result.append(words)
        rises_all.append([r for r, _ in pulses])
    # all outputs rise on the same R30 write
    for rs in rises_all[1:]:
        if rs != rises_all[0]:
            raise SimError("outputs do not rise together")
    return result, (rises_all[0] if rises_all else [])


def run_frame(prog, npix, slot_bits, words, timing, costs, tol=12, expect_frames=1):
    t0h, t1h, tbit, treset = timing
    sh = build_shared(npix, slot_bits, words, t0h, t1h, tbit, treset)
    p = boot(prog, sh, **costs)
    frames0 = p.word(CB["FRAMES"])
    p.r30_log.clear()
    budget = npix * 24 * tbit + treset + 20000
    p.run_until(lambda q: q.word(CB["CMD"]) == 0, budget)
    if p.word(CB["FRAMES"]) != frames0 + expect_frames:
        raise SimError("frame counter %d, expected %d" % (p.word(CB["FRAMES"]), frames0 + expect_frames))
    got, rises = decode(p, slot_bits, t0h, t1h, tbit, tol)
    ns = len(slot_bits)
    for s in range(ns):
        want = [words[i * ns + s] & 0xFFFFFF for i in range(npix)]
        if got[s] != want:
            bad = next(i for i in range(npix) if got[s][i] != want[i])
            raise SimError("slot %d pixel %d: got %06x want %06x" % (s, bad, got[s][bad], want[bad]))
    # latch: lines low for TRESET before CMD is cleared
    last_fall = max(t for t, v in p.r30_log)
    clear_t = max(t for t, off, v in p.writes if off == CB["CMD"] and v == 0)
    if clear_t - last_fall < treset:
        raise SimError("latch time %d < %d cycles" % (clear_t - last_fall, treset))
    # schedule jitter: rising edges against the ideal grid
    jit = max(abs((r - rises[0]) - k * tbit) for k, r in enumerate(rises)) if rises else 0
    return p, jit


def selftest(prog):
    rnd = random.Random(1234)
    timings = {
        "ws2812": (70, 140, 250, 60000),
        "sk6812": (60, 120, 250, 16000),
        "ws2811-400k": (100, 240, 500, 60000),
    }
    cost_sets = {"fast": dict(lbbo_lat=2, sbbo_lat=1), "slow": dict(lbbo_lat=8, sbbo_lat=4)}
    cases = [
        ("1 output", 3, [2]),
        ("3 outputs (P9_30 P9_27 P8_12)", 5, [2, 5, 14]),
        ("8 outputs", 4, [0, 1, 2, 3, 4, 5, 6, 14]),
        ("2 outputs, 40 pixels", 40, [15, 3]),
    ]
    n = 0
    worst = 0
    for tname, timing in timings.items():
        for cname, costs in cost_sets.items():
            for label, npix, bits in cases:
                words = [rnd.getrandbits(24) for _ in range(npix * len(bits))]
                words[0] = 0xFFFFFF
                words[-1] = 0x000000
                _, jit = run_frame(prog, npix, bits, words, timing, costs)
                worst = max(worst, jit)
                n += 1
                print("  ok  %-12s %-5s %-32s jitter %d cycles" % (tname, cname, label, jit))

    # two frames back to back with new data
    timing = timings["ws2812"]
    bits = [2, 5]
    w1 = [rnd.getrandbits(24) for _ in range(6)]
    sh = build_shared(3, bits, w1, *timing)
    p = boot(prog, sh)
    p.run_until(lambda q: q.word(CB["CMD"]) == 0, 3 * 24 * 250 + 80000)
    w2 = [rnd.getrandbits(24) for _ in range(6)]
    for i, w in enumerate(w2):
        p.set_word(CB["FRAME"] + 4 * i, w)
    p.r30_log.clear()
    p.writes.clear()
    p.set_word(CB["CMD"], 1)
    p.run_until(lambda q: q.word(CB["CMD"]) == 0, 3 * 24 * 250 + 80000)
    got, _ = decode(p, bits, 70, 140, 250, 12)
    assert got == [[w2[i * 2 + s] for i in range(3)] for s in range(2)], "second frame data"
    assert p.word(CB["FRAMES"]) == 2, "frame counter after two frames"
    print("  ok  two frames back to back")
    n += 1

    # bad requests: no output, CMD cleared, frame not counted
    for label, kw in (("nslots 0", dict(nslots=0)), ("nslots 9", dict(nslots=9))):
        sh = build_shared(3, [2], [1, 2, 3], *timing, **kw)
        p = boot(prog, sh)
        p.r30_log.clear()
        p.run_until(lambda q: q.word(CB["CMD"]) == 0, 5000)
        assert not any(v for _, v in p.r30_log), label + ": output toggled"
        assert p.word(CB["FRAMES"]) == 0, label + ": frame counted"
        print("  ok  rejected %s" % label)
        n += 1
    sh = build_shared(0, [2], [], *timing)
    p = boot(prog, sh)
    p.run_until(lambda q: q.word(CB["CMD"]) == 0, 5000)
    assert p.word(CB["FRAMES"]) == 0
    print("  ok  rejected npix 0")
    n += 1

    # without the magic word the firmware must ignore CMD
    sh = build_shared(3, [2], [1, 2, 3], *timing, magic=0)
    p = boot(prog, sh)
    p.r30_log.clear()
    p.run_until(lambda q: q.t > 20000, 30000)
    assert p.word(CB["CMD"]) == 1 and not any(v for _, v in p.r30_log), "acted without magic"
    hb = p.word(CB["HEARTBEAT"])
    assert hb > 50, "heartbeat not counting (%d)" % hb
    print("  ok  ignores requests without magic; heartbeat %d after 20000 cycles" % hb)
    n += 1
    print("%d simulation cases passed; worst rising-edge jitter %d cycles (%d ns)" % (n, worst, worst * 5))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[1])
    ap.add_argument("--objdump", default="pru-objdump")
    ap.add_argument("elf")
    a = ap.parse_args()
    prog = parse_objdump(a.objdump, a.elf)
    print("%s: %d instructions" % (a.elf, len(prog)))
    try:
        selftest(prog)
    except (SimError, AssertionError) as e:
        print("FAIL:", e)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
