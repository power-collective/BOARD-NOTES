#!/usr/bin/env python3
"""mkfull.py STOCK.bin APP.bin OUT.bin -- new app + stock NVM store (0x0800D000..), 64 KB."""
import sys
stock = open(sys.argv[1], 'rb').read()
app = open(sys.argv[2], 'rb').read()
assert len(stock) == 0x10000
assert len(app) <= 0xD000, 'app overlaps the NVM store at 0x0800D000'
out = app + b'\xff' * (0xD000 - len(app)) + stock[0xD000:]
open(sys.argv[3], 'wb').write(out)
