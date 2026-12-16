#!/usr/bin/env python3
"""mkfull.py APP.bin OUT.bin -- app padded with 0xFF to the full 64 KB of internal flash."""
import sys
app = open(sys.argv[1], 'rb').read()
assert len(app) <= 0x10000, 'app larger than flash'
open(sys.argv[2], 'wb').write(app + b'\xff' * (0x10000 - len(app)))
