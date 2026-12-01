#!/usr/bin/env python3
"""For each MMIO base in the census, find the register offsets the code actually
touches: scan forward from every `ldr rX,[pc,#imm]` literal load for the next few
instructions that use rX as a base in ldr/str (imm5) or ldrb/strb, and record the
byte offset. Also records the opcode so reads vs writes can be told apart."""
import struct, sys, os, collections
FW = os.path.join(os.path.dirname(__file__), "..", "lostbar.bin")
d = open(FW, "rb").read()
def is_mmio(v):
    return (0x40000000 <= v < 0x50000000) or (0xE0000000 <= v < 0xE0100000)
res = collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
sites = collections.defaultdict(lambda: collections.defaultdict(list))
for off in range(0, len(d)-1, 2):
    h = struct.unpack_from("<H", d, off)[0]
    if (h & 0xF800) != 0x4800: continue
    rd = (h >> 8) & 7
    pc = (off + 4) & ~3
    la = pc + (h & 0xFF) * 4
    if la + 4 > len(d): continue
    v = struct.unpack_from("<I", d, la)[0]
    if not is_mmio(v): continue
    # walk forward up to 14 halfwords looking for rd used as a base register
    cur = rd
    for k in range(1, 15):
        p = off + 2*k
        if p + 2 > len(d): break
        x = struct.unpack_from("<H", d, p)[0]
        top = x & 0xF800
        # LDR/STR (imm5) word: 0110 0 imm5 Rn Rt (STR=0x6000, LDR=0x6800)
        # LDRB/STRB imm5:      0111 1/0 ... (STRB=0x7000, LDRB=0x7800)
        # LDRH/STRH imm5:      1000 0/1 ... (STRH=0x8000, LDRH=0x8800)
        if top in (0x6000,0x6800,0x7000,0x7800,0x8000,0x8800):
            rn = (x >> 3) & 7; imm5 = (x >> 6) & 0x1F
            if rn == cur:
                mul = {0x6000:4,0x6800:4,0x7000:1,0x7800:1,0x8000:2,0x8800:2}[top]
                op  = {0x6000:'str',0x6800:'ldr',0x7000:'strb',0x7800:'ldrb',0x8000:'strh',0x8800:'ldrh'}[top]
                res[v][imm5*mul][op] += 1
                sites[v][imm5*mul].append((p, op))
        # stop if rd is overwritten by another pc-relative load or movs
        if (x & 0xF800) == 0x4800 and ((x>>8)&7) == cur: break
        if (x & 0xF800) == 0x2000 and ((x>>8)&7) == cur: break
for v in sorted(res):
    tot = sum(sum(c.values()) for c in res[v].values())
    parts = []
    for o in sorted(res[v]):
        ops = "/".join(f"{k}:{n}" for k,n in sorted(res[v][o].items()))
        parts.append(f"+0x{o:02x}({ops})")
    print(f"0x{v:08x}  accesses={tot}\n    " + "  ".join(parts))
