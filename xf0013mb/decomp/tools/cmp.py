#!/usr/bin/env python3
"""cmp.py BUILT.bin STOCK_pod.bin -- compare app region, print differing instructions"""
import sys
a = open(sys.argv[1], 'rb').read()
b = open(sys.argv[2], 'rb').read()[0x1000:0x6C40]
d = [i for i in range(min(len(a), len(b))) if a[i] != b[i]]
print('built %d bytes, stock %d bytes, %d differing bytes' % (len(a), len(b), len(d)))
for i in d[:40]:
    print('  %08x  built %02x  stock %02x' % (0x08001000 + i, a[i], b[i]))
sys.exit(0 if a == b else 1)
