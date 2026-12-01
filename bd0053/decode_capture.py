#!/usr/bin/env python3
"""Decode the PLS916H byte-stream capture `output.nb` (hex text) into frames.

The capture was logged by a byte-aligned SPI decoder, but every PLS916H frame ends with one
extra CLK pulse (the latch), so the byte alignment drifts one bit per frame.  This script
re-aligns on the 32-bit header 5A FF 01 5A at any bit offset, validates header / sum8 / tail,
and prints per-channel statistics and the two 7-segment readouts over time.

Usage: python3 decode_capture.py [output.nb]
"""
import re
import sys
from collections import Counter

SEG7 = {0x3F: 0, 0x06: 1, 0x5B: 2, 0x4F: 3, 0x66: 4, 0x6D: 5, 0x7D: 6, 0x07: 7, 0x7F: 8, 0x6F: 9}
HEADER = bytes.fromhex("5aff015a24213d01835aff025b")
TAIL = bytes.fromhex("5aff045d")
FRAME_BYTES = 13 + 144 + 1 + 4


def load_bits(path):
    hexs = re.sub(r"[^0-9a-fA-F]", "", open(path).read())
    return bin(int(hexs, 16))[2:].zfill(len(hexs) * 4)


def frames_from_bits(bits):
    pat = bin(0x5AFF015A)[2:].zfill(32)
    out = []
    for m in re.finditer("(?=%s)" % pat, bits):
        p = m.start()
        chunk = bits[p:p + FRAME_BYTES * 8]
        if len(chunk) < FRAME_BYTES * 8:
            break
        by = bytes(int(chunk[i:i + 8], 2) for i in range(0, len(chunk), 8))
        data = by[13:157]
        ok = by[:13] == HEADER and by[158:] == TAIL and (sum(data) & 0xFF) == by[157]
        out.append((p, ok, data))
    return out


def digit(frame, base):
    pat = sum((1 if frame[base + s] else 0) << s for s in range(7))
    return SEG7.get(pat, "?" if pat else "-")


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "output.nb"
    bits = load_bits(path)
    frames = frames_from_bits(bits)
    good = [d for _, ok, d in frames if ok]
    spacing = Counter(b - a for (a, _, _), (b, _, _) in zip(frames, frames[1:]))
    print(f"frames found {len(frames)}, valid {len(good)}, start-to-start spacing (bits): {spacing.most_common(3)}")

    ever = [0] * 144
    for f in good:
        for i, b in enumerate(f):
            if b:
                ever[i] += 1
    print("never lit:", [i for i in range(144) if not ever[i]])
    print("brightness values used:", sorted({b for f in good for b in f}))

    prev, runs = None, []
    for f in good:
        state = (digit(f, 0), digit(f, 8), int(bool(f[7])), digit(f, 40), digit(f, 48), int(bool(f[47])))
        if state == prev:
            runs[-1][1] += 1
        else:
            runs.append([state, 1])
            prev = state
    print("display1 (tens, ones, >=100) / display2 (tens, ones, >=100), run lengths:")
    for st, n in runs:
        print("  ", st, "x", n)


if __name__ == "__main__":
    main()
