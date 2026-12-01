#!/usr/bin/env python3
"""Faithful trace of the Keil __decompress1 at 0x00005f18 (ARMv6-M), used by the
scatter-load entry {src=0x00007728, dst=0x20000000, size=0x130}.

Register trace from the disassembly:
  r0=src r1=dst r2=size ; r4 = dst+size (end)
  loop:                      ; 0x5f1c
    r5 = *r0++                               ; token
    r3 = (r5 << 29) >> 29 = r5 & 7           ; literal count
    if r3 == 0:  r3 = *r0++
    r2 = r5 >> 4 (asr)                       ; run/match count
    if r2 == 0:  r2 = *r0++
    ; literal copy is a bottom-tested loop entered at the DECREMENT:
    do { r3-- ; if r3 != 0 { *r1++ = *r0++ } } while r3 != 0   <-- i.e. copies r3-1 bytes
    if (r5 & 0x08):                          ; bmi on (r5<<28)
        r3 = *r0++ ; r3 = r1 - r3            ; back-reference
        r2 += 2
        do { r2-- ; if r2 >= 0 { *r1++ = *r3++ } } while r2 >= 0   ; copies r2+1 bytes
    else:
        r3 = 0
        do { r2-- ; if r2 >= 0 { *r1++ = 0 } } while r2 >= 0       ; copies r2+1 zeros
  while r1 < r4
"""
import sys, os
d = open(os.path.join(os.path.dirname(__file__), "..", "lostbar.bin"), "rb").read()
SRC, DST, SIZE = 0x7728, 0x20000000, 0x130

def decompress(src, size):
    p, out = src, bytearray()
    while len(out) < size:
        tok = d[p]; p += 1
        lit = tok & 7
        if lit == 0:
            lit = d[p]; p += 1
        n = tok >> 4
        if n == 0:
            n = d[p]; p += 1
        # literal loop: `subs r3,#1; bne body` entered at the subs -> copies lit-1 bytes
        for _ in range(lit - 1):
            out.append(d[p]); p += 1
        if tok & 0x08:
            back = d[p]; p += 1
            start = len(out) - back
            # `adds r2,#2` then `subs r2,#1; bpl body` entered at subs -> copies n+2 bytes
            for i in range(n + 2):
                out.append(out[start + i])
        else:
            # `subs r2,#1; bmi exit` entered at subs -> emits n zeros
            out.extend(b"\x00" * n)
    return bytes(out[:size]), p

rw, end = decompress(SRC, SIZE)
print(f"decompressed {len(rw)} bytes, consumed 0x{SRC:04x}..0x{end:04x}\n")
for a in range(0, len(rw), 16):
    row = rw[a:a+16]
    asc = "".join(chr(b) if 32 <= b < 127 else "." for b in row)
    print(f"0x{DST+a:08x}  " + " ".join(f"{b:02x}" for b in row) + f"  |{asc}|")
if len(sys.argv) > 1:
    open(sys.argv[1], "wb").write(rw); print(f"\nwrote {sys.argv[1]}")
