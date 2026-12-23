#!/usr/bin/env python3
"""Writes tests/data/ui_song.bitlody and its media: a complete little song for developing and testing views.

usage: make_ui_song.py            (standard library only, always produces the same files)
"""
import json
import math
import os
import random
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
B, BAR, S = 960, 3840, 240          # ticks per beat, bar and sixteenth
rnd = random.Random(7)
ids = iter(range(2, 100000))
CHORDS = [(57, [0, 3, 7, 10]), (53, [0, 4, 7, 11]), (48, [0, 4, 7, 11]), (55, [0, 4, 7, 9])]   # Am7 Fmaj7 Cmaj7 G6


def nid(prefix):
    return f"{prefix}{next(ids)}"


def clip(name, start_bar, bars, notes, **extra):
    c = {"id": nid("c"), "type": "midi", "name": name, "start": start_bar * BAR, "length": bars * BAR}
    c.update(extra)
    c["notes"] = sorted([[int(a), int(b), p, v] for a, b, p, v in notes])
    return c


def drums(bars, fill=False, busy=False):
    out = []
    for b in range(bars):
        for i in range(16):
            t = b * BAR + i * S
            if i % 4 == 0 or (busy and i == 14):
                out.append((t, 120, 36, 118 if i % 8 == 0 else 104))
            if i in (4, 12):
                out.append((t, 120, 38, 110))
                out.append((t, 120, 39, 70))
            if i % 2 == 0:
                out.append((t, 110, 42, 92 if i % 4 == 2 else 66))
            elif busy:
                out.append((t, 90, 42, 44))
            if i == 14 and b % 2 == 1:
                out.append((t, 230, 46, 80))
        if fill and b == bars - 1:
            for i, p in enumerate((50, 48, 45, 43)):
                out.append((b * BAR + (12 + i) * S, 200, p, 90 + 8 * i))
    return out


def bass(bars, octave=False):
    out = []
    for b in range(bars):
        root = CHORDS[b % 4][0] - 24
        for i in (0, 3, 6, 8, 11, 14):
            out.append((b * BAR + i * S, S * 2 - 30, root + (12 if octave and i in (3, 11) else 0), 112 if i == 0 else 92))
    return out


def keys(bars):
    out = []
    for b in range(bars):
        root, shape = CHORDS[b % 4]
        for i, l in ((0, 5), (6, 4), (11, 5)):
            for k, step in enumerate(shape):
                p = root + step
                p = p - 12 if p > 69 else p
                out.append((b * BAR + i * S + k * 6, l * S - 40, p, 84 - k * 3))
    return out


def arp(bars):
    out = []
    for b in range(bars):
        root, shape = CHORDS[b % 4]
        for i in range(16):
            out.append((b * BAR + i * S, S - 40, root + 12 + shape[i % 4] + 12 * ((i // 4) % 2), 70 + (18 if i % 4 == 0 else 0)))
    return out


LEAD = [(0, 3, 69), (3, 1, 72), (4, 3, 76), (8, 2, 74), (10, 2, 72), (12, 4, 71), (16, 3, 72), (19, 1, 74), (20, 4, 76), (24, 2, 79), (26, 2, 76), (28, 4, 74),
        (32, 3, 77), (35, 1, 76), (36, 4, 74), (40, 2, 72), (42, 2, 74), (44, 4, 76), (48, 6, 69), (54, 2, 71), (56, 4, 72), (60, 4, 74)]


def lead(bars, up=0):
    out = []
    for rep in range(max(1, bars // 4)):
        out += [((rep * 64 + s) * S, l * S - 24, p + up, rnd.randrange(84, 118)) for s, l, p in LEAD]
    return [n for n in out if n[0] < bars * BAR]


def write_wav(name, seconds, voice):
    rate = 44100
    n = int(seconds * rate)
    path = os.path.join(HERE, "Media", name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    frames = bytearray()
    for i in range(n):
        frames += struct.pack("<h", int(max(-1, min(1, voice(i / rate))) * 30000))
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(frames)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16) + b"data" + struct.pack("<I", len(frames)) + frames)
    return {"id": nid("f"), "name": name[:-4], "file": name, "sampleRate": rate, "channels": 1, "frames": n}


def vox(t):
    word = max(0.0, math.sin(t * 2.1) * 0.6 + math.sin(t * 5.3) * 0.5) ** 0.8
    f = 220 * 2 ** ((0, 3, 5, 7, 5, 3)[int(t * 1.6) % 6] / 12) * (1 + 0.006 * math.sin(t * 34))
    return word * 0.5 * sum(math.sin(2 * math.pi * f * k * t) / k ** 1.4 for k in range(1, 7)) * 0.7


def rain(t):
    return (rnd.random() * 2 - 1) * (0.10 + 0.05 * math.sin(t * 0.9)) + (0.5 * math.exp(-((t * 7) % 1) * 30) * (rnd.random() - 0.5) if rnd.random() < 0.8 else 0)


def track(name, kind, color, volume, pan, devices, clips, **extra):
    t = {"id": nid("t"), "type": kind, "name": name, "color": color, "volume": volume, "pan": pan}
    t.update(extra)
    t["devices"] = [{"id": nid("d"), "type": d, "name": n, "params": p} for d, n, p in devices]
    t["clips"] = clips
    return t


media = [write_wav("vocal.wav", 8.0, vox), write_wav("rain.wav", 11.5, rain)]
reverb = track("混响", "return", 5, -6.0, 0.0, [("reverb", "Reverb", {})], [])
echo = track("延迟", "return", 8, -9.0, 0.0, [("delay", "Delay", {})], [])


def sends(r, d):
    return [{"to": reverb["id"], "level": r}, {"to": echo["id"], "level": d}]


def audio(name, start, bars, m, **extra):
    return {"id": nid("c"), "type": "audio", "name": name, "start": int(start * BAR), "length": int(bars * BAR), "audio": dict({"media": media[m]["id"]}, **extra)}


tracks = [
    track("鼓组", "instrument", 12, -4.2, 0.0, [("drums", "Drum Machine", {}), ("compressor", "Compressor", {})],
          [clip("引子鼓", 2, 2, drums(2)), clip("主歌鼓", 4, 4, drums(4, fill=True), link=1), clip("主歌鼓", 8, 4, drums(4, fill=True), link=1), clip("副歌鼓", 12, 8, drums(8, True, True))], sends=sends(-24, -60)),
    track("贝斯", "instrument", 1, -6.5, 0.0, [("fm", "FM Synth", {}), ("saturator", "Saturator", {})], [clip("跳根音", 4, 8, bass(4), loop=True, loopLength=4 * BAR), clip("八度推进", 12, 8, bass(8, True))]),
    track("电钢琴", "instrument", 7, -9.0, -0.15, [("fm", "FM Synth", {}), ("chorus", "Chorus", {}), ("eq", "EQ", {})], [clip("云层", 0, 4, keys(4)), clip("切分和弦", 4, 8, keys(8)), clip("切分和弦 亮", 12, 8, keys(8))], sends=sends(-14, -30)),
    track("芯片主音", "instrument", 4, -7.5, 0.0, [("chip", "Chip Synth", {}), ("eq", "EQ", {}), ("delay", "Delay", {})],
          [clip("主旋律 A", 4, 4, lead(4)), clip("主旋律 B", 8, 4, lead(4, 0)), clip("副歌旋律", 12, 8, lead(8, 5))], armed=True, sends=sends(-12, -16)),
    track("糖果琶音", "instrument", 6, -14.0, 0.3, [("arp", "Arpeggiator", {}), ("poly", "Poly Synth", {}), ("filter", "Filter", {})], [clip("星点", 0, 4, arp(4)), clip("星点", 8, 4, arp(4)), clip("星点 密", 12, 8, arp(8))], sends=sends(-10, -12)),
    track("弦乐铺底", "instrument", 9, -15.0, 0.0, [("poly", "Poly Synth", {}), ("reverb", "Reverb", {})], [clip("弦乐", 0, 4, [(b * BAR, BAR - 60, CHORDS[b][0] + s, 70) for b in range(4) for s in CHORDS[b][1]])]),
    track("人声", "audio", 11, -5.0, 0.0, [("eq", "EQ", {}), ("compressor", "Compressor", {})], [audio("主唱 主歌 1", 4, 4, 0, fadeIn=240, fadeOut=480), audio("主唱 主歌 2", 8, 3, 0, offset=0.8, gain=-2.0), audio("主唱 副歌", 12, 4, 0, semitones=2.0), audio("主唱 副歌 2", 16, 4, 0)], sends=sends(-10, -20)),
    track("氛围", "audio", 14, -20.0, 0.0, [("filter", "Filter", {})], [audio("雨声", 0, 6, 1, fadeOut=3840), audio("上升", 11, 1, 1, offset=4.0, reversed=True)], mute=True),
    reverb, echo,
]
lead_track, arp_track = tracks[3], tracks[4]
lead_track["automation"] = [{"id": nid("a"), "param": "volume", "points": [[0, -12.0], [4 * BAR, -7.5], [12 * BAR, -6.0, 0.3], [20 * BAR, -7.5]]}]
arp_track["automation"] = [{"id": nid("a"), "device": arp_track["devices"][2]["id"], "param": "cutoff", "points": [[0, 400.0, 0.4], [4 * BAR, 6000.0], [8 * BAR, 900.0, -0.3], [12 * BAR, 9000.0], [20 * BAR, 3000.0]]}]
song = {
    "format": "bitlody-song", "version": 1, "ticksPerBeat": 960, "name": "夏夜电波", "author": "Bitlody", "notes": "界面开发和测试用的歌。",
    "tempo": [{"pos": 0, "bpm": 128}], "meters": [{"pos": 0, "num": 4, "den": 4}], "key": {"root": "A", "scale": "minor"}, "swing": 0.1,
    "loop": {"enabled": True, "start": 8 * BAR, "end": 12 * BAR},
    "markers": [{"id": nid("m"), "pos": a * BAR, "length": n * BAR, "name": t, "color": c} for a, n, t, c in ((0, 4, "前奏", 6), (4, 8, "主歌", 4), (12, 8, "副歌", 0))],
    "media": media, "tracks": tracks, "master": {"id": "t1", "type": "master", "name": "Master", "color": 15, "volume": 0, "pan": 0, "devices": [{"id": nid("d"), "type": "limiter", "name": "Limiter", "params": {}}]},
}
with open(os.path.join(HERE, "ui_song.bitlody"), "w", encoding="utf-8", newline="\n") as f:
    json.dump(song, f, ensure_ascii=False, separators=(",", ":"))
    f.write("\n")
print("notes:", sum(len(c.get("notes", [])) for t in tracks for c in t["clips"]))
