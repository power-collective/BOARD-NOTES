#!/usr/bin/env python3
"""Recover the pin map by enumerating every byte write to the GPIO output
registers and recording the bit mask written.

GPIO register model recovered from the configurator fcn 0x000050c4:
  port p in 0..3 (A..D) is the BYTE INDEX inside each 16-byte register group.
    0x40040020 + p   REG_B
    0x40040030 + p   REG_E
    0x40040040 + p   REG_C
    0x40040050 + p   REG_D
    0x40040060 + p   REG_A   (direction / enable)
    0x40040070 + p   ODR-like (writes here are 'drive pin')
    0x40040080 + p   second output group (set/clear)
    0x40040090 + p   input data?
"""
import struct, os, collections
d = open(os.path.join(os.path.dirname(__file__), "..", "lostbar.bin"), "rb").read()
GRP = {0x20:"B", 0x30:"E", 0x40:"C", 0x50:"D", 0x60:"A/DIR", 0x70:"OUT0", 0x80:"OUT1", 0x90:"IN"}
hits = collections.defaultdict(collections.Counter)
for off in range(0, len(d)-1, 2):
    h = struct.unpack_from("<H", d, off)[0]
    if (h & 0xF800) != 0x4800: continue
    rd = (h >> 8) & 7
    pc = (off+4) & ~3; la = pc + (h & 0xFF)*4
    if la+4 > len(d): continue
    base = struct.unpack_from("<I", d, la)[0]
    if not (0x40040000 <= base < 0x400400A0): continue
    adj = 0; imm_val = {}
    for k in range(1, 12):
        p = off + 2*k
        if p+2 > len(d): break
        x = struct.unpack_from("<H", d, p)[0]
        if (x & 0xF800) == 0x2000:                       # movs rN,#imm
            imm_val[(x >> 8) & 7] = x & 0xFF
        if (x & 0xF800) == 0x3800 and ((x >> 8) & 7) == rd: adj = -(x & 0xFF)
        if (x & 0xF800) == 0x3000 and ((x >> 8) & 7) == rd: adj =  (x & 0xFF)
        if (x & 0xF800) == 0x7000:                       # strb rT,[rN,#imm5]
            rt, rn, imm = x & 7, (x >> 3) & 7, (x >> 6) & 0x1F
            if rn == rd and rt in imm_val:
                a = base + adj + imm
                hits[a][imm_val[rt]] += 1
        if (x & 0xF800) == 0x4800 and ((x >> 8) & 7) == rd: break
for a in sorted(hits):
    grp = GRP.get(a & 0xF0, "?"); port = "ABCD"[(a & 0x0F)] if (a & 0x0F) < 4 else f"+{a & 0xF:x}"
    masks = hits[a]
    pins = sorted({b for m in masks if m for b in range(8) if m & (1 << b)})
    print(f"0x{a:08x}  grp={grp:5} port={port}  masks={{" +
          ", ".join(f"0x{m:02x}:{n}" for m, n in sorted(masks.items())) + "}  pins touched=" +
          (",".join(f"P{port}{b}" for b in pins) if pins else "-"))
