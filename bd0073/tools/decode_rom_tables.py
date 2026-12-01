#!/usr/bin/env python3
"""Decode the ROM data tables of bd0073.bin referenced in STATIC_ANALYSIS_NOTES.md:
 - 0x08007fb0  101 x u16  sqrt duty table (1000*sqrt((100-i)/100)) used by fcn.08000a84
 - 0x08008114 / 0x08008179  101-byte gamma tables (0..255 / 8..255)
 - 0x080081de..0x080083fc  PLS916H channel-index lists, 0x90-separated (fcn.0800167c expander)
 - 0x080083fd  7-segment table, 0x08008408  20 x u16 battery mV -> % thresholds
Usage: decode_rom_tables.py [bd0073.bin]"""
import struct, sys, os
FW = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "bd0073.bin")
d = open(FW, "rb").read(); B = 0x08000000
print("sqrt-duty table @0x08007fb0:", [struct.unpack_from('<H', d, 0x7fb0+2*i)[0] for i in range(101)])
print("mV curves @0x08008078 (33):", [struct.unpack_from('<H', d, 0x8078+2*i)[0] for i in range(33)])
print("mV curves @0x080080ba (45):", [struct.unpack_from('<H', d, 0x80ba+2*i)[0] for i in range(45)])
print("gamma1 @0x08008114:", list(d[0x8114:0x8114+101]))
print("gamma2 @0x08008179:", list(d[0x8179:0x8179+101]))
print("seg7 @0x080083fd:", [hex(x) for x in d[0x83fd:0x8407]])
print("batt mV->% table @0x08008408:", [struct.unpack_from('<H', d, 0x8408+2*i)[0] for i in range(20)])
print("\nPLS916H channel lists (0x90 = separator):")
seg = d[0x81de:0x83fd]; cur = []; start = 0x81de
for k, b in enumerate(seg):
    if b == 0x90:
        if cur: print(f"  {B+start:#x} n={len(cur):2d} {cur}")
        cur = []; start = 0x81de + k + 1
    else:
        cur.append(b)
if cur: print(f"  {B+start:#x} n={len(cur):2d} {cur}")
