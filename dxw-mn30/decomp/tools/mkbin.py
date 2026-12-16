#!/usr/bin/env python3
"""mkbin.py APP.elf OUT.bin -- flash image 0x08001800..0x08005FEF (0xFF fill) from the ELF's loadable
sections (by load address). Refuses anything outside that range (the protected pages 0-2 or the
stock word at 0x08005FF0)."""
import sys, subprocess
LO, HI = 0x08001800, 0x08005FF0
tmp = sys.argv[2] + '.hex'
subprocess.run(['arm-none-eabi-objcopy', '-O', 'ihex', sys.argv[1], tmp], check=True)
ihex = open(tmp).read()
mem = {}
ext = 0
for ln in ihex.split():
    n, a, t = int(ln[1:3], 16), int(ln[3:7], 16), int(ln[7:9], 16)
    d = bytes.fromhex(ln[9:9 + 2 * n])
    if t == 4: ext = int.from_bytes(d, 'big') << 16
    elif t == 0:
        for i, b in enumerate(d): mem[ext + a + i] = b
bad = [a for a in mem if not LO <= a < HI]
if bad:
    sys.exit('mkbin: %d bytes outside 0x%08x..0x%08x, first 0x%08x' % (len(bad), LO, HI, min(bad)))
top = max(mem) + 1
out = bytearray(b'\xff' * (top - LO))
for a, b in mem.items(): out[a - LO] = b
open(sys.argv[2], 'wb').write(out)
