"""Draws the Firekeeper flame icon (no image libraries needed) -> packaging/firekeeper.ico"""
import math, os, struct, zlib

def flame(size):
    px = bytearray()
    for y in range(size):
        px.append(0)
        for x in range(size):
            u = (x + .5) / size * 2 - 1           # -1..1
            v = (y + .5) / size * 2 - 1
            def drop(cx, cy, r, h):                 # teardrop: circle bottom, point at top
                dx, dy = u - cx, v - cy
                if dy >= 0:
                    return math.hypot(dx, dy) / r
                t = -dy / h                         # 0 at centre .. 1 at tip
                w = r * (1 - t) ** 1.3 * (1 + .25 * t)
                return 9 if t > 1 or w <= 0 else abs(dx + .18 * r * math.sin(t * 3)) / w
            outer = drop(0, .3, .62, 1.25)
            inner = drop(.04, .45, .32, .7)
            if inner <= 1:
                c, a = (255, 214, 120), min(1, (1 - inner) * size / 6)
            elif outer <= 1:
                c, a = (236, 120, 36), min(1, (1 - outer) * size / 6)
            else:
                c, a = (0, 0, 0), 0
            if inner <= 1 and inner > .8:          # blend edge of inner into outer
                k = (inner - .8) / .2
                c = tuple(int(c[i] * (1 - k) + (236, 120, 36)[i] * k) for i in range(3)); a = 1
            px += bytes(c) + bytes([int(255 * max(0, a))])
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(px), 9)) + chunk(b"IEND", b""))

sizes = [16, 24, 32, 48, 64, 128, 256]
pngs = [flame(s) for s in sizes]
out = struct.pack("<HHH", 0, 1, len(sizes))
off = 6 + 16 * len(sizes)
for s, p in zip(sizes, pngs):
    out += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(p), off); off += len(p)
here = os.path.dirname(os.path.abspath(__file__))
open(os.path.join(here, "firekeeper.ico"), "wb").write(out + b"".join(pngs))
open(os.path.join(here, "firekeeper-256.png"), "wb").write(pngs[-1])
print("icon written")
