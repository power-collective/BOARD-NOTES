#!/usr/bin/env python3
"""Map the 0x40006000 interrupt/flag block.
Two banks are visible in the code:
  0x40006000 + 4*n   : cleared by the IRQn handler itself  (pending/ack bank)
  0x40006020 + 4*n   : cleared by code before an operation, then polled until
                       non-zero  (software 'done' flag bank, set by the handler path)
  0x40006100 + 4*n / 0x40006120 + 4*n : second group (enable / second ack?)
Here we list every site that touches either bank and which byte offset it uses."""
import struct, os, collections
d = open(os.path.join(os.path.dirname(__file__), "..", "lostbar.bin"), "rb").read()
BASES = [0x40006000, 0x40006020, 0x40006040, 0x40006100, 0x40006120, 0x40006140]
hits = collections.defaultdict(list)
for off in range(0, len(d)-1, 2):
    h = struct.unpack_from("<H", d, off)[0]
    if (h & 0xF800) != 0x4800: continue
    rd = (h >> 8) & 7
    pc = (off+4) & ~3; la = pc + (h & 0xFF)*4
    if la+4 > len(d): continue
    v = struct.unpack_from("<I", d, la)[0]
    if v not in BASES: continue
    for k in range(1, 10):
        p = off + 2*k
        if p+2 > len(d): break
        x = struct.unpack_from("<H", d, p)[0]
        if (x & 0xF800) in (0x7000, 0x7800):            # strb/ldrb imm5
            rn, imm = (x >> 3) & 7, (x >> 6) & 0x1F
            if rn == rd:
                op = "strb" if (x & 0xF800) == 0x7000 else "ldrb"
                hits[v + imm].append((p, op))
        if (x & 0xF800) == 0x4800 and ((x >> 8) & 7) == rd: break
for a in sorted(hits):
    ops = collections.Counter(o for _, o in hits[a])
    n = (a & 0x1F) // 4
    print(f"0x{a:08x}  (bank 0x{a & ~0x1F:08x} slot {n})  " +
          " ".join(f"{k}x{v}" for k, v in sorted(ops.items())) +
          "   sites: " + " ".join(f"{p:#x}" for p, _ in hits[a][:10]))
