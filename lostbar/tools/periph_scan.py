#!/usr/bin/env python3
"""LOST BAR peripheral census.
Two passes:
 1. True literal-pool refs: decode every Thumb-16 `ldr rX,[pc,#imm]` (0x48xx-0x4Fxx)
    and resolve the literal it actually loads. Avoids the aliasing noise of a blind
    word scan.
 2. ARMv6-M inline base construction: `movs rX,#imm ; lsls rX,rX,#n`.
Usage: periph_scan.py [lostbar.bin]"""
import struct, sys, os
FW = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "lostbar.bin")
BASE = 0x00000000
d = open(FW, "rb").read()

def is_mmio(v):
    return (0x40000000 <= v < 0x50000000) or (0xE0000000 <= v < 0xE0100000) \
        or (0x00100000 <= v < 0x00200000) or (0x1FFF0000 <= v < 0x20000000)

lit = {}   # value -> list of (insn_addr, reg)
for off in range(0, len(d)-1, 2):
    h = struct.unpack_from("<H", d, off)[0]
    if (h & 0xF800) == 0x4800:                 # LDR Rd,[PC,#imm8*4]
        rd = (h >> 8) & 7
        pc = (BASE + off + 4) & ~3
        la = pc + (h & 0xFF) * 4
        if la + 4 <= len(d):
            v = struct.unpack_from("<I", d, la)[0]
            if is_mmio(v):
                lit.setdefault(v, []).append((BASE + off, rd, la))

inl = {}   # value -> list of insn_addr
for off in range(0, len(d)-3, 2):
    h1, h2 = struct.unpack_from("<HH", d, off)
    if (h1 & 0xF800) == 0x2000 and (h2 & 0xF800) == 0x0000:
        rd, imm = (h1 >> 8) & 7, h1 & 0xFF
        rd2, rm, sh = h2 & 7, (h2 >> 3) & 7, (h2 >> 6) & 0x1F
        if rd == rd2 == rm and sh:
            v = (imm << sh) & 0xFFFFFFFF
            if is_mmio(v):
                inl.setdefault(v, []).append(BASE + off)

print("=== Literal-pool MMIO (via ldr rX,[pc,#imm]) ===")
for v in sorted(lit):
    s = lit[v]
    print(f"0x{v:08x}  refs={len(s):3}  insns: " + " ".join(f"{a:#x}" for a, _, _ in s[:16])
          + (" ..." if len(s) > 16 else ""))
print("\n=== Inline movs/lsls MMIO construction ===")
for v in sorted(inl):
    print(f"0x{v:08x}  n={len(inl[v]):3}  at: " + " ".join(f"{a:#x}" for a in inl[v][:20])
          + (" ..." if len(inl[v]) > 20 else ""))
