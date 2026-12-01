#!/usr/bin/env python3
"""Enumerate every call to the GPIO mode configurator fcn 0x50c4 (port,pin,mode)
and to the output-write helpers, recovering the literal arguments by a tiny
backward scan for movs/mov-immediate into r0/r1/r2."""
import struct, sys, os
d = open(os.path.join(os.path.dirname(__file__), "..", "lostbar.bin"), "rb").read()

def bl_target(a):
    h1, h2 = struct.unpack_from("<HH", d, a)
    if (h1 & 0xF800) != 0xF000 or (h2 & 0xF800) != 0xF800: return None
    imm = ((h1 & 0x7FF) << 12) | ((h2 & 0x7FF) << 1)
    if imm & 0x400000: imm -= 0x800000
    return a + 4 + imm

def args_before(a, nargs=3, back=20):
    """Walk backwards collecting the last movs rN,#imm / mov rN,rM for N<nargs."""
    vals = {}
    for k in range(1, back):
        p = a - 2*k
        if p < 0: break
        h = struct.unpack_from("<H", d, p)[0]
        if (h & 0xF800) == 0x2000:                       # movs rD,#imm8
            rd, imm = (h >> 8) & 7, h & 0xFF
            if rd < nargs and rd not in vals: vals[rd] = imm
        elif (h & 0xFFC0) == 0x4600:                     # mov rD,rM (lo regs)
            rd, rm = h & 7, (h >> 3) & 7
            if rd < nargs and rd not in vals and rm in vals: vals[rd] = vals[rm]
        elif (h & 0xF800) in (0xF000,):                  # hit a previous BL -> stop
            break
    return vals

TARGETS = {}
for t in sys.argv[1:]:
    TARGETS[int(t, 16)] = t
if not TARGETS: TARGETS = {0x50c4: "GPIO_SetMode"}

for off in range(0, len(d)-3, 2):
    t = bl_target(off)
    if t in TARGETS:
        v = args_before(off)
        p, pin, m = v.get(0), v.get(1), v.get(2)
        pn = "ABCD"[p] if isinstance(p, int) and p < 4 else f"?{p}"
        print(f"0x{off:04x}  bl {TARGETS[t]}(port={p}/{pn}, pin={pin}, mode={m})")
