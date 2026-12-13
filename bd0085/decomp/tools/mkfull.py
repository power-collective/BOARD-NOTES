#!/usr/bin/env python3
"""mkfull.py STOCK.bin APP.bin OUT.bin -- new app + stock config page (0x0800F000..), 64 KB."""
import sys
stock = open(sys.argv[1], 'rb').read()
app = open(sys.argv[2], 'rb').read()
assert len(stock) == 0x10000
assert len(app) <= 0xF000, 'app overlaps config page'
out = app + b'\xff' * (0xF000 - len(app)) + stock[0xF000:]
open(sys.argv[3], 'wb').write(out)
