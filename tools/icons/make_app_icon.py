#!/usr/bin/env python3
"""Draws the icons of the application and of its song files: a cat made of the cells of a level meter.
Standard library only.

usage: make_app_icon.py <output folder>      writes icon-1024.png, icon-32.png, song.icns and song.ico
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

    def box(self, x, y, w, h, r, top, bottom, alpha=1.0, blur=0.0, cut=0.0):
        """cut: takes this much off the upper right corner."""
        cx, cy, n = x + w / 2, y + h / 2, self.n
        pad = blur + 1
        for j in range(max(0, int(y - pad)), min(n, int(y + h + pad) + 1)):
            colour = mix(top, bottom, min(1.0, max(0.0, (j + 0.5 - y) / h)))
            for i in range(max(0, int(x - pad)), min(n, int(x + w + pad) + 1)):
                d = round_box(i + 0.5, j + 0.5, cx, cy, w / 2, h / 2, r)
                if cut:
                    d = max(d, ((i + 0.5) - (j + 0.5) - (x + w - y - cut)) / math.sqrt(2))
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

    def argb(self):
        """The form that macOS wants for the two smallest sizes: planes, in runs of up to 128 plain bytes."""
        planes = [bytes(round(p[3] * 255) for p in self.px)] + [bytes(round(p[c]) for p in self.px) for c in range(3)]
        return b"ARGB" + b"".join(bytes([len(plane[i:i + 128]) - 1]) + plane[i:i + 128] for plane in planes for i in range(0, len(plane), 128))

    def png(self):
        n = self.n
        raw = bytearray()
        for j in range(n):
            raw.append(0)
            for i in range(n):
                p = self.px[j * n + i]
                raw += bytes((round(p[0]), round(p[1]), round(p[2]), round(p[3] * 255)))

        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

        return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")


def draw_cat(pic, k, centre, middle, pitch, shine):
    cell = pitch * 0.84
    left, top = centre - pitch * 4.5 + (pitch - cell) / 2, middle - pitch * 4.0 + (pitch - cell) / 2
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
            if c == "o" and shine:
                pic.box((x + cell * 0.5) * k, (y + cell * 0.16) * k, cell * 0.3 * k, cell * 0.3 * k, cell * 0.08 * k, (255, 255, 255), (255, 255, 255), 0.9)


def draw(size):
    k = size / 1024
    pic = Picture(size)
    if size >= 128:
        pic.box(100 * k, 116 * k, 824 * k, 824 * k, 186 * k, (10, 14, 18), (10, 14, 18), 0.35, 22 * k)
    margin = 100 if size >= 128 else 16
    side = 1024 - 2 * margin
    pic.box(margin * k, margin * k, side * k, side * k, side * 0.226 * k, rgb("#46565f"), rgb("#252e35"))
    pitch = side * 0.0865
    draw_cat(pic, k, 512, 512 - pitch * 0.1, pitch, size >= 128)
    return pic


# The clips under the cat: row, first and last sixteenth, colour.
CLIPS = [(0, 0, 7, "#e98f97"), (0, 8, 16, "#e98f97"), (1, 2, 10, "#8fb4e6"), (1, 11, 16, "#8fb4e6"), (2, 0, 5, "#8fd6a0"), (2, 6, 13, "#8fd6a0")]


def draw_song(size):
    """A sheet of paper with a folded corner."""
    k = size / 1024
    pic = Picture(size)
    large = size >= 64
    x, y, w, h = (166, 60, 692, 892) if large else (112, 16, 800, 992)
    cut = 168 if large else 250
    if large:
        pic.box(x * k, (y + 14) * k, w * k, h * k, 64 * k, (10, 14, 18), (10, 14, 18), 0.32, 20 * k, cut * k)
    pic.box(x * k, y * k, w * k, h * k, 64 * k, rgb("#46565f"), rgb("#252e35"), cut=cut * k)
    pic.box((x + w - cut) * k, y * k, cut * k, cut * k, 44 * k, rgb("#93a5af"), rgb("#6d808b"), cut=cut * k)
    if not large:
        draw_cat(pic, k, x + w / 2, y + h * 0.57, w * 0.1, False)
        return pic
    draw_cat(pic, k, x + w / 2, y + h * 0.462, w * 0.08, size >= 128)
    left, unit = x + w * 0.14, w * 0.72 / 16
    for row, first, last, colour in CLIPS:
        base = rgb(colour)
        pic.box((left + first * unit) * k, (y + h * 0.745 + row * 54) * k, ((last - first) * unit - 8) * k, 40 * k, 12 * k, mix(base, (255, 255, 255), 0.1), mix(base, (0, 0, 0), 0.1))
    return pic


def icns(pictures, smallest):
    kinds = {32: ["ic11"], 64: ["ic12"], 128: ["ic07"], 256: ["ic08", "ic13"], 512: ["ic09", "ic14"], 1024: ["ic10"]}
    entries = list(smallest.items()) + [(kind, png) for size, png in pictures.items() for kind in kinds.get(size, [])]
    parts = b"".join(kind.encode() + struct.pack(">I", len(data) + 8) + data for kind, data in entries)
    return b"icns" + struct.pack(">I", len(parts) + 8) + parts


def ico(pictures):
    chosen = [(size, png) for size, png in pictures.items() if size <= 256]
    head, at = struct.pack("<HHH", 0, 1, len(chosen)), 6 + 16 * len(chosen)
    for size, png in chosen:
        head += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(png), at)
        at += len(png)
    return head + b"".join(png for _, png in chosen)


def write(folder, name, data):
    with open(os.path.join(folder, name), "wb") as f:
        f.write(data)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    for s in (1024, 32):
        write(sys.argv[1], f"icon-{s}.png", draw(s).png())
    songs = {s: draw_song(s).png() for s in (16, 24, 32, 48, 64, 128, 256, 512, 1024)}
    write(sys.argv[1], "song.icns", icns(songs, {"ic04": draw_song(16).argb(), "ic05": draw_song(32).argb()}))
    write(sys.argv[1], "song.ico", ico(songs))
