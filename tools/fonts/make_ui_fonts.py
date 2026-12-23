#!/usr/bin/env python3
"""Builds assets/fonts/ui-*.ttz from Resource Han Rounded CN (https://github.com/CyanoHao/Resource-Han-Rounded, OFL 1.1).

usage: make_ui_fonts.py <folder with ResourceHanRoundedCN-Medium.ttf and -Bold.ttf> <output folder>

Needs `pip install fonttools`. Keeps Latin, Greek, kana, symbols, all of GB 2312 and the common characters of
Big5, and everything the program itself says; anything rarer comes from a system font at run time. Output: "TTZ1", u32 size, zlib stream of the font.
"""
import io
import os
import struct
import sys
import zlib

from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont


ROOT = Path(__file__).resolve().parents[2]


def own_characters():
    """What the program says, in Simplified and in Traditional characters."""
    texts = "".join(p.read_text(encoding="utf-8") for kind in ("*.cpp", "*.h", "*.mm") for p in (ROOT / "src").rglob(kind))
    chars = {c for c in texts if "\u3400" <= c <= "\u9fff"}
    for line in (ROOT / "assets/lang/zh-Hant.txt").read_text(encoding="utf-8").splitlines():
        source, _, target = line.partition("\t")
        if not line.startswith("#") and set(source) <= chars:
            chars |= set(target)
    return {ord(c) for c in chars}


def characters(levels):
    chars = set(range(0x20, 0x7F)) | set(range(0xA0, 0x180)) | set(range(0x391, 0x3CA)) | set(range(0x2010, 0x2028)) | set(range(0x2030, 0x203C))
    chars |= set(range(0x3000, 0x3030)) | set(range(0x3040, 0x3100)) | set(range(0xFF01, 0xFF5F)) | set(range(0x2190, 0x219A)) | set(range(0x2460, 0x2474))
    chars |= {ord(c) for c in "\u20ac\u2122\u2212\u00d7\u00f7\u2248\u2260\u2264\u2265\u221e\u25a0\u25a1\u25b2\u25b3\u25bc\u25bd\u25c0\u25b6\u25c6\u25c7\u25cb\u25cf\u2605\u2606\u2640\u2642\u266a\u266b\u266d\u266e\u266f\u2713\u2717\ufffd"}
    for hi in range(0xB0, 0xF8):          # GB 2312: rows 16-55 are the common characters, 56-87 the rest
        if hi >= 0xD8 and levels < 2:
            break
        for lo in range(0xA1, 0xFF):
            try:
                chars.add(ord(bytes((hi, lo)).decode("gb2312")))
            except UnicodeDecodeError:
                pass
    for hi in range(0xA4, 0xC7):          # Big5 level 1: 5401 common traditional characters
        for lo in list(range(0x40, 0x7F)) + list(range(0xA1, 0xFF)):
            try:
                chars.add(ord(bytes((hi, lo)).decode("big5")))
            except UnicodeDecodeError:
                pass
    return chars | own_characters()


def build(source, target, levels):
    options = subset.Options()
    options.hinting = False
    options.layout_features = []
    options.name_IDs = [0, 1, 2, 3, 4, 5, 6, 13, 14]
    options.notdef_outline = True
    options.drop_tables += ["DSIG", "GSUB", "GPOS", "GDEF", "BASE", "VORG", "vhea", "vmtx", "gasp", "meta"]
    font = TTFont(source)
    s = subset.Subsetter(options)
    s.populate(unicodes=characters(levels))
    s.subset(font)
    raw = io.BytesIO()
    font.save(raw)
    raw = raw.getvalue()
    with open(target, "wb") as f:
        f.write(b"TTZ1" + struct.pack("<I", len(raw)) + zlib.compress(raw, 9))
    print(f"{target}: {len(font.getBestCmap())} characters, {len(raw)} -> {os.path.getsize(target)} bytes")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    build(os.path.join(sys.argv[1], "ResourceHanRoundedCN-Medium.ttf"), os.path.join(sys.argv[2], "ui-regular.ttz"), 2)
    build(os.path.join(sys.argv[1], "ResourceHanRoundedCN-Bold.ttf"), os.path.join(sys.argv[2], "ui-bold.ttz"), 1)
