#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# pruddp - low-current test sender over DDP. Two modes, both keep only a few
# LEDs lit at once, so they are safe on a small bench supply:
#   default : one pixel traces up the strip, cycling through --colors
#   --comet : a short block of fixed colors (a "comet") traces up together
# pruddp (or any DDP receiver) must be running in DDP mode (service up, not --test).
#
# Master: D:\Freeport\_projects\SparkGDX\LEDShow\_scripts\pruddp\tools\ddp_chase.py
# Run on the BBB:
#   python3 tools/ddp_chase.py                        # one pixel, red->green->blue
#   python3 tools/ddp_chase.py --comet                # 6-LED comet R O Y G B V
#   python3 tools/ddp_chase.py --comet RYGCBM --fps 60 --host 192.168.20.107
# Stop with Ctrl-C (it blanks the strip on exit). Python 3 standard library only.
import argparse
import socket
import sys
import time

COLORS = {
    "R": (255, 0, 0), "O": (255, 80, 0), "Y": (255, 255, 0), "G": (0, 255, 0),
    "B": (0, 0, 255), "V": (160, 0, 255), "W": (255, 255, 255),
    "C": (0, 255, 255), "M": (255, 0, 255), "P": (255, 0, 150),
}


def ddp_packet(data, seq):
    # DDP: flags ver1(0x40)|push(0x01), seq, type 0, id 1, offset 0 (4 BE), len (2 BE)
    return (bytes([0x41, seq & 0x0F, 0x00, 0x01]) + (0).to_bytes(4, "big")
            + len(data).to_bytes(2, "big") + bytes(data))


def scale(rgb, b):
    return (rgb[0] * b // 100, rgb[1] * b // 100, rgb[2] * b // 100)


def main():
    ap = argparse.ArgumentParser(description="Moving test patterns over DDP (low current).")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=4048)
    ap.add_argument("--count", type=int, default=300, help="pixels to cover (>= strip length)")
    ap.add_argument("--colors", default="RGB", help="single-pixel mode: cycle these, e.g. RGB")
    ap.add_argument("--comet", nargs="?", const="ROYGBV", default=None,
                    help="comet mode: a block of these colors moves up (default ROYGBV = red,orange,yellow,green,blue,violet)")
    ap.add_argument("--gap", type=int, default=0, help="comet mode: blank pixels between repeats")
    ap.add_argument("--repeat", type=int, default=1, help="comet mode: how many comets in the moving train")
    ap.add_argument("--wrap", action="store_true", help="comet mode: wrap around the ends seamlessly instead of sliding off and restarting")
    ap.add_argument("--fill", default=None, help="static fill mode: light a range one color, e.g. R (held, not moving)")
    ap.add_argument("--first", type=int, default=None, help="fill mode: light the first N pixels (default: all)")
    ap.add_argument("--fraction", type=int, default=None, help="fill mode: light the first 1/Dth of the strip, e.g. 3 = first third")
    ap.add_argument("--fps", type=float, default=50.0)
    ap.add_argument("--bright", type=int, default=100, help="0..100")
    a = ap.parse_args()

    b = max(0, min(100, a.bright))
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    period = 1.0 / a.fps if a.fps > 0 else 0
    s = 0

    def send(buf):
        nonlocal s
        sock.sendto(ddp_packet(buf, s), (a.host, a.port))
        s = (s + 1) & 0x0F
        if period:
            time.sleep(period)

    try:
        if a.fill is not None:
            # tokens: comma/space separated, each COLOR or COLOR:COUNT.
            # one bare color -> use --first/--fraction (or whole strip).
            # anything with a count or more than one token -> laid end to end from pixel 0;
            # a trailing bare color fills the remainder.
            toks = [t for t in a.fill.upper().replace(" ", ",").split(",") if t]
            segs = []
            if len(toks) == 1 and ":" not in toks[0]:
                c = toks[0][:1]
                if c not in COLORS:
                    print("unknown --fill color (use one of %s)" % "".join(COLORS), file=sys.stderr)
                    return 2
                n_on = a.count
                if a.first is not None:
                    n_on = max(0, min(a.first, a.count))
                elif a.fraction:
                    n_on = a.count // max(1, a.fraction)
                segs = [(c, n_on)]
            else:
                for t in toks:
                    c, _, n = t.partition(":")
                    c = c[:1]
                    if c not in COLORS:
                        print("unknown --fill color '%s' (use one of %s)" % (c, "".join(COLORS)), file=sys.stderr)
                        return 2
                    segs.append((c, int(n) if n else None))
            buf = bytearray(a.count * 3)
            pos = 0
            labels = []
            for c, n in segs:
                if n is None:
                    n = a.count - pos
                n = max(0, min(n, a.count - pos))
                col = scale(COLORS[c], b)
                for i in range(pos, pos + n):
                    o = i * 3
                    buf[o], buf[o + 1], buf[o + 2] = col
                labels.append("%d%s" % (n, c))
                pos += n
                if pos >= a.count:
                    break
            print("ddp_chase fill -> %s:%d  %d px  %s  (%d lit, held)  (Ctrl-C to stop)"
                  % (a.host, a.port, a.count, "+".join(labels), pos))
            while True:
                send(buf)                        # resend to beat pruddp's idle blank
        elif a.comet is not None:
            comet = [scale(COLORS[c], b) for c in a.comet.upper() if c in COLORS]
            if not comet:
                print("no valid colors in --comet", file=sys.stderr)
                return 2
            L = len(comet)
            rep = max(1, a.repeat)
            stride = L + max(0, a.gap)            # start-to-start distance between comets
            span = (rep - 1) * stride + L         # total length of the moving train
            names = "".join(c for c in a.comet.upper() if c in COLORS)
            print("ddp_chase comet -> %s:%d  %d px  %dx %d-LED comet [%s] gap %d  (%d lit)  %.0f fps  (Ctrl-C to stop)"
                  % (a.host, a.port, a.count, rep, L, names, a.gap, rep * L, a.fps))
            heads = range(a.count) if a.wrap else range(a.count + span)
            while True:
                for head in heads:
                    buf = bytearray(a.count * 3)
                    for r in range(rep):         # each comet, front at head - r*stride
                        base = head - r * stride
                        for k in range(L):       # comet[0] leads (front, highest index)
                            p = base - k
                            if a.wrap:
                                p %= a.count     # seamless wrap around the ends
                            elif not (0 <= p < a.count):
                                continue
                            o = p * 3
                            buf[o], buf[o + 1], buf[o + 2] = comet[k]
                    send(buf)
        else:
            seq = [c for c in a.colors.upper() if c in COLORS]
            if not seq:
                print("no valid colors in --colors", file=sys.stderr)
                return 2
            print("ddp_chase -> %s:%d  %d px  colors=%s  %.0f fps  (Ctrl-C to stop)"
                  % (a.host, a.port, a.count, "".join(seq), a.fps))
            ci = 0
            while True:
                col = scale(COLORS[seq[ci]], b)
                for i in range(a.count):
                    buf = bytearray(a.count * 3)
                    o = i * 3
                    buf[o], buf[o + 1], buf[o + 2] = col
                    send(buf)
                ci = (ci + 1) % len(seq)
    except KeyboardInterrupt:
        sock.sendto(ddp_packet(bytearray(a.count * 3), s), (a.host, a.port))
        print("\nstopped, strip blanked")
        return 0


if __name__ == "__main__":
    sys.exit(main())
