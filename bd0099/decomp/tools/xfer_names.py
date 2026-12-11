#!/usr/bin/env python3
"""xfer_names.py -- carry function names over from a sibling decomp project whose firmware shares
library code (Puya HAL, ARMCC runtime) with this one.

    TARGET_IMG=../pod.bin python3 tools/xfer_names.py build/fw0.S ../../bd0053/decomp/src/fw.S ../../bd0053/bd0053_v05.bin [more pairs...]
    (TARGET_IMG defaults to ../dumps/flash.bin)

Both listings are gen.py output. Function extents = from a function's first instruction to the
next function start. Two functions match when their bytes are identical after masking what is
allowed to differ between two images: `bl` encodings and literal words that are RAM or flash
addresses. Prints `addr name  # source (exact|masked)` for every match whose name is not generic.
"""
import re, struct, sys

def funcs_of(listing):
    """[(addr, name, end)] from a gen.py listing"""
    out, cur = [], None
    for ln in open(listing):
        m = re.match(r'\s+\.type (\S+), %function', ln)
        if m:
            cur = m.group(1); continue
        m = re.search(r'@ ([0-9a-f]{8})', ln)
        if m and cur:
            out.append((int(m.group(1), 16), cur)); cur = None
        m = re.match(r'^__fw_rodata:', ln)
        if m:
            rod = None
    out.sort()
    res = []
    for i, (a, n) in enumerate(out):
        e = out[i + 1][0] if i + 1 < len(out) else None
        res.append((a, n, e))
    return res

def skeleton(img, base, a, e):
    b = bytearray(img[a - base:e - base])
    i = 0
    while i + 1 < len(b):
        h = b[i] | b[i + 1] << 8
        if 0xF000 <= h <= 0xF7FF and i + 3 < len(b) and (b[i + 2] | b[i + 3] << 8) & 0xF800 in (0xF800, 0xE800):
            b[i:i + 4] = b'\0\0\0\0'; i += 4; continue
        i += 2
    for i in range(0, len(b) - 3, 4):
        if (a + i) % 4 == 0:
            v = struct.unpack_from('<I', b, i)[0]
            if 0x20000000 <= v < 0x20004000 or 0x08000000 <= v < 0x08010000:
                b[i:i + 4] = b'\0\0\0\0'
    return bytes(b)

def main():
    tgt_listing = sys.argv[1]
    import os
    timg = open(os.environ.get('TARGET_IMG', '../dumps/flash.bin'), 'rb').read()
    tf = funcs_of(tgt_listing)
    rodata_t = max(a for a, _, _ in tf)
    pairs = list(zip(sys.argv[2::2], sys.argv[3::2]))
    found = {}
    for listing, binpath in pairs:
        src = open(binpath, 'rb').read()
        sf = funcs_of(listing)
        tag = listing.split('/')[-4] if listing.count('/') >= 3 else listing
        # index source functions by exact bytes and by skeleton
        exact, masked = {}, {}
        for a, n, e in sf:
            if e is None or n.startswith(('fn_', 'L_')):
                continue
            raw = src[a - 0x08000000:e - 0x08000000]
            exact.setdefault(raw, []).append((n, a))
            masked.setdefault(skeleton(src, 0x08000000, a, e), []).append((n, a))
        for a, n, e in tf:
            if e is None or a in found:
                continue
            raw = timg[a - 0x08000000:e - 0x08000000]
            hit = exact.get(raw)
            kind = 'exact'
            if not hit:
                hit = masked.get(skeleton(timg, 0x08000000, a, e)); kind = 'masked'
            if hit:
                names = sorted(set(x[0] for x in hit))
                found[a] = (names[0], '%s %s %s' % (tag, kind, ' | '.join(names) if len(names) > 1 else ''))
    for a in sorted(found):
        n, why = found[a]
        print('%08x %-32s # %s' % (a, n, why.strip()))
    print('# %d of %d functions named' % (len(found), len(tf)), file=sys.stderr)

if __name__ == '__main__':
    main()
