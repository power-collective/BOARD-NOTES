#!/usr/bin/env python3
"""cmp.py VARIANT BUILT.bin -- compare built app with the stock image region, print differing bytes"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import variants
vn, vc = variants.get(sys.argv[1])
a = open(sys.argv[2], 'rb').read()
b = open(vc['path'], 'rb').read()[:vc['app_end'] - 0x08000000]
d = [i for i in range(min(len(a), len(b))) if a[i] != b[i]]
print('[%s] built %d bytes, stock %d bytes, %d differing bytes' % (vn, len(a), len(b), len(d)))
for i in d[:40]:
    print('  %08x  built %02x  stock %02x' % (0x08000000 + i, a[i], b[i]))
sys.exit(0 if a == b else 1)
