#!/usr/bin/env python3
"""cmp.py BUILT.bin -- compare a baseline build of 0x08001800.. against the stock dump."""
import sys, os
HERE = os.path.dirname(os.path.abspath(__file__))
a = open(sys.argv[1], 'rb').read()[:0x5A9C - 0x1800]
b = open(os.path.join(HERE, '..', '..', 'mn30_flash.bin'), 'rb').read()[0x1800:0x5A9C]
if a == b:
    print('OK: %d bytes identical to stock 0x08001800..0x08005A9B' % len(a)); sys.exit(0)
d = [i for i in range(min(len(a), len(b))) if a[i] != b[i]]
print('MISMATCH: sizes %d/%d, %d bytes differ, first at %s' % (len(a), len(b), len(d), ', '.join(hex(0x08001800 + i) for i in d[:8])))
sys.exit(1)
