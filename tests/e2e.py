#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
pruddp - end-to-end test without hardware.

DDP packets over UDP -> pruddp --fake (writes the PRU shared RAM image to a
file) -> the real PRU0 firmware in tests/prusim.py -> waveform decoded back
into pixels -> compared with an independent Python model of colour order
and brightness.

Usage: e2e.py --pruddp build/pruddp [--objdump pru-objdump] firmware.elf
"""
import argparse
import os
import random
import socket
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import prusim  # noqa: E402

PIN_BITS = {"P9_31": 0, "P9_29": 1, "P9_30": 2, "P9_28": 3, "P9_27": 5, "P8_12": 14, "P8_11": 15}


def expected_word(order, r, g, b, brightness):
    def sc(v):
        if brightness >= 100:
            return v
        if brightness <= 0:
            return 0
        return (v * brightness + 50) // 100
    comp = {"R": r, "G": g, "B": b}
    w = 0
    for ch in order:
        w = (w << 8) | sc(comp[ch])
    return w


def ddp_packet(flags, offset, data, seq):
    return (bytes([0x40 | flags, seq & 0x0F, 0x0B, 1]) + offset.to_bytes(4, "big")
            + len(data).to_bytes(2, "big") + data)


def run_case(args, prog, rnd, label, outputs, brightness, chunk):
    port = rnd.randint(41000, 49000)
    total = sum(n for _, n, _ in outputs)
    rgb = bytes(rnd.getrandbits(8) for _ in range(total * 3))
    with tempfile.TemporaryDirectory() as d:
        conf = os.path.join(d, "pruddp.conf")
        shm = os.path.join(d, "shm.bin")
        with open(conf, "w") as f:
            for pin, n, order in outputs:
                f.write("output = %s %d %s\n" % (pin, n, order))
            f.write("ddp_port = %d\nbrightness = %d\nidle_timeout = 0\n" % (port, brightness))
        proc = subprocess.Popen([args.pruddp, "-c", conf, "--fake", shm, "--exit-after", "1"],
                                stderr=subprocess.PIPE, text=True)
        start = time.time()
        while True:
            line = proc.stderr.readline()
            if "listening for DDP" in line:
                break
            if (not line and proc.poll() is not None) or time.time() - start > 5:
                raise prusim.SimError("%s: pruddp did not start: %s" % (label, line + proc.stderr.read()))
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        seq = 1
        for off in range(0, len(rgb), chunk):
            last = off + chunk >= len(rgb)
            sock.sendto(ddp_packet(0x01 if last else 0, off, rgb[off:off + chunk], seq), ("127.0.0.1", port))
            seq = seq % 15 + 1
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            raise prusim.SimError("%s: pruddp did not exit after the frame" % label)
        if proc.returncode != 0:
            raise prusim.SimError("%s: pruddp exit %d: %s" % (label, proc.returncode, proc.stderr.read()))
        shared = bytearray(open(shm, "rb").read())

    word = lambda off: int.from_bytes(shared[off:off + 4], "little")
    cb = prusim.CB
    assert word(cb["MAGIC"]) == prusim.MAGIC and word(cb["CMD"]) == 1, "request not written"
    npix, nslots = word(cb["NPIX"]), word(cb["NSLOTS"])
    slotbits = list(shared[cb["SLOTBITS"]:cb["SLOTBITS"] + nslots])
    assert slotbits == [PIN_BITS[p] for p, _, _ in outputs], "slot to R30 bit mapping %s" % slotbits
    timing = (word(cb["T0H"]), word(cb["T1H"]), word(cb["TBIT"]), word(cb["TRESET"]))
    assert timing == (70, 140, 250, 60000), "ws2812 timing in cycles: %s" % (timing,)

    p = prusim.boot(prog, shared)
    p.r30_log.clear()
    p.run_until(lambda q: q.word(cb["CMD"]) == 0, npix * 24 * timing[2] + timing[3] + 20000)
    got, _ = prusim.decode(p, slotbits, timing[0], timing[1], timing[2], 12)
    start = 0
    for s, (pin, n, order) in enumerate(outputs):
        want = []
        for i in range(npix):
            if i < n:
                r, g, b = rgb[(start + i) * 3:(start + i) * 3 + 3]
                want.append(expected_word(order, r, g, b, brightness))
            else:
                want.append(0)
        if got[s] != want:
            i = next(k for k in range(npix) if got[s][k] != want[k])
            raise prusim.SimError("%s: %s pixel %d got %06x want %06x" % (label, pin, i, got[s][i], want[i]))
        start += n
    print("  ok  %s" % label)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--objdump", default="pru-objdump")
    ap.add_argument("--pruddp", required=True)
    ap.add_argument("elf")
    a = ap.parse_args()
    prog = prusim.parse_objdump(a.objdump, a.elf)
    rnd = random.Random(4321)
    cases = [
        ("3 strips GRB/RGB/BRG, 3 pixels per packet", [("P9_30", 7, "GRB"), ("P9_27", 5, "RGB"), ("P8_12", 7, "BRG")], 100, 9),
        ("3 strips, brightness 37%, one packet", [("P9_30", 7, "GRB"), ("P9_27", 5, "RGB"), ("P8_12", 7, "BRG")], 37, 1440),
        ("1 strip of 60, 10 pixels per packet", [("P8_11", 60, "GRB")], 100, 30),
        ("HDMI-audio pins P9_31 P9_29 P9_28, odd packet size", [("P9_31", 4, "GRB"), ("P9_29", 9, "GRB"), ("P9_28", 2, "RGB")], 100, 7),
    ]
    try:
        for label, outs, br, chunk in cases:
            run_case(a, prog, rnd, label, outs, br, chunk)
    except (prusim.SimError, AssertionError) as e:
        print("FAIL:", e)
        return 1
    print("%d end-to-end cases passed" % len(cases))
    return 0


if __name__ == "__main__":
    sys.exit(main())
