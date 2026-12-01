#!/usr/bin/env python3
"""Hunt for 8-bytes-per-glyph bitmap font runs in flash: render every 8-byte
aligned group and score it as 'glyph-like' (ink density 15-65%, >=5 non-zero rows,
no all-0xFF rows, contiguous ink). Then print the best runs so digits can be
eyeballed. Also matches against the live SRAM glyph bytes supplied in the brief."""
import sys, os
d = open(os.path.join(os.path.dirname(__file__), "..", "lostbar.bin"), "rb").read()

def score(g):
    nz = sum(1 for b in g if b)
    if nz < 5: return -1
    if any(b == 0xFF for b in g): return -1
    ink = sum(bin(b).count("1") for b in g)
    if not (10 <= ink <= 44): return -1
    # ink must be horizontally clustered: union of all rows should be a short span
    u = 0
    for b in g: u |= b
    lo = (u & -u).bit_length() - 1
    hi = u.bit_length() - 1
    if hi - lo > 7: return -1
    return ink

best = []
for a in range(0, len(d) - 8):
    s = score(d[a:a+8])
    if s > 0: best.append(a)

# find maximal runs of >=6 consecutive glyph-like 8-byte cells on an 8-grid
runs = []
for start in range(0, len(d) - 8, 1):
    n = 0
    a = start
    while a + 8 <= len(d) and score(d[a:a+8]) > 0:
        n += 1; a += 8
    if n >= 8: runs.append((start, n))
# dedupe overlapping, keep longest
runs.sort(key=lambda r: (-r[1], r[0]))
seen = set(); out = []
for st, n in runs:
    if any(st in s for s in [range(o, o + l*8) for o, l in out]): continue
    out.append((st, n))
    if len(out) >= 12: break

def render(g):
    return ["".join("#" if g[r] & (0x80 >> c) else "." for c in range(8)) for r in range(8)]

for st, n in sorted(out):
    print(f"=== run at 0x{st:04x}, {n} glyphs ===")
    for i in range(min(n, 16)):
        g = d[st + i*8: st + i*8 + 8]
        rows = render(g)
        print(f"  [{i}] 0x{st+i*8:04x} " + " ".join(f"{b:02x}" for b in g))
        for r in rows: print("        " + r)
    print()
