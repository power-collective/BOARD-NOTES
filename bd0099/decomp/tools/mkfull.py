#!/usr/bin/env python3
"""mkfull.py STOCK.bin APP.bin OUT.bin -- stock bootloader/marker + new app + stock config page."""
import sys
stock = bytearray(open(sys.argv[1], 'rb').read())
app = open(sys.argv[2], 'rb').read()
assert len(stock) == 0x10000
assert 0x1000 + len(app) <= 0xF000, 'app overlaps config page'
out = stock[:0x1000] + app + b'\xff' * (0xF000 - 0x1000 - len(app)) + stock[0xF000:]
assert out[0xF80:0x1000] == b'\xa5' * 128, 'boot marker missing in stock image'
open(sys.argv[3], 'wb').write(out)
