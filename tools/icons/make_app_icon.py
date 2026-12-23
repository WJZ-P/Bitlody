#!/usr/bin/env python3
"""Draws the application icon: a cat made of the cells of a level meter. Standard library only.

usage: make_app_icon.py <output folder>      writes icon-1024.png and icon-32.png
"""
import math
import os
import struct
import sys
import zlib

CAT = [
    "#.......#",
    "##.....##",
    "#########",
    "#########",
    "##o###o##",
    "#########",
    "####n####",
    ".#######.",
]
# Bottom to top, like a meter: quiet green up to a hot coral.
ROWS = ["#8fd6a0", "#95d19b", "#b3d58c", "#d2d182", "#e6c97c", "#eab27d", "#e99a8b", "#e98f97"]


def rgb(h):
    return tuple(int(h[i:i + 2], 16) for i in (1, 3, 5))


def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def round_box(px, py, cx, cy, hw, hh, r):
    qx, qy = abs(px - cx) - hw + r, abs(py - cy) - hh + r
    return min(max(qx, qy), 0.0) + math.hypot(max(qx, 0.0), max(qy, 0.0)) - r


class Picture:
    def __init__(self, size):
        self.n = size
        self.px = [[0.0, 0.0, 0.0, 0.0] for _ in range(size * size)]

    def box(self, x, y, w, h, r, top, bottom, alpha=1.0, blur=0.0):
        cx, cy, n = x + w / 2, y + h / 2, self.n
        pad = blur + 1
        for j in range(max(0, int(y - pad)), min(n, int(y + h + pad) + 1)):
            colour = mix(top, bottom, min(1.0, max(0.0, (j + 0.5 - y) / h)))
            for i in range(max(0, int(x - pad)), min(n, int(x + w + pad) + 1)):
                d = round_box(i + 0.5, j + 0.5, cx, cy, w / 2, h / 2, r)
                if blur:
                    t = min(1.0, max(0.0, 0.5 - d / (2 * blur)))
                    a = t * t * (3 - 2 * t) * alpha
                else:
                    a = min(1.0, max(0.0, 0.5 - d)) * alpha
                if a <= 0:
                    continue
                p = self.px[j * n + i]
                out = a + p[3] * (1 - a)
                for k in range(3):
                    p[k] = (colour[k] * a + p[k] * p[3] * (1 - a)) / out
                p[3] = out

    def save(self, path):
        n = self.n
        raw = bytearray()
        for j in range(n):
            raw.append(0)
            for i in range(n):
                p = self.px[j * n + i]
                raw += bytes((round(p[0]), round(p[1]), round(p[2]), round(p[3] * 255)))

        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

        with open(path, "wb") as f:
            f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def draw(size):
    k = size / 1024
    pic = Picture(size)
    if size >= 128:
        pic.box(100 * k, 116 * k, 824 * k, 824 * k, 186 * k, (10, 14, 18), (10, 14, 18), 0.35, 22 * k)
    margin = 100 if size >= 128 else 16
    side = 1024 - 2 * margin
    pic.box(margin * k, margin * k, side * k, side * k, side * 0.226 * k, rgb("#46565f"), rgb("#252e35"))
    pitch = side * 0.0865
    cell = pitch * 0.84
    left, top = 512 - pitch * 4.5 + (pitch - cell) / 2, 512 - pitch * 4.0 + (pitch - cell) / 2 - pitch * 0.1
    for row, line in enumerate(CAT):
        base = rgb(ROWS[len(CAT) - 1 - row])
        for col, c in enumerate(line):
            if c == ".":
                continue
            x, y = left + col * pitch, top + row * pitch
            if c == "o":
                hi, lo = rgb("#20282e"), rgb("#20282e")
            elif c == "n":
                hi, lo = rgb("#fff3e6"), rgb("#f7dfd0")
            else:
                hi, lo = mix(base, (255, 255, 255), 0.16), mix(base, (0, 0, 0), 0.06)
            pic.box(x * k, y * k, cell * k, cell * k, cell * 0.22 * k, hi, lo)
            if c == "o" and size >= 128:
                pic.box((x + cell * 0.5) * k, (y + cell * 0.16) * k, cell * 0.3 * k, cell * 0.3 * k, cell * 0.08 * k, (255, 255, 255), (255, 255, 255), 0.9)
    return pic


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    for s in (1024, 32):
        draw(s).save(os.path.join(sys.argv[1], f"icon-{s}.png"))
