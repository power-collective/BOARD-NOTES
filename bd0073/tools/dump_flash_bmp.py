#!/usr/bin/env python3
"""Dump internal flash over the BMP. Attach (halt in place), freeze IWDG via DBGMCU,
read in 1 KiB chunks, resume, write file + md5.
usage: dump_flash_bmp.py out.bin [/dev/cu.usbmodemXXXX] [size]"""
import sys, os, time, hashlib
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", ".."))
import pyrsp_py32f003 as P
out = sys.argv[1]; dev = sys.argv[2] if len(sys.argv) > 2 else "/dev/cu.usbmodem1101"
size = int(sys.argv[3], 0) if len(sys.argv) > 3 else 0x10000
m = P.PY32F003(dev, verbose=False)
m.halt(); pc0 = m.read_pc()
m.enable_debug_clock(); m.write_u32(0x40015804, m.read_u32(0x40015804) | 2)
m.write_u32(0x40015808, m.read_u32(0x40015808) | (1 << 12))
sanity = m.read_u32(0xE000ED00)
t0 = time.time(); buf = bytearray()
for off in range(0, size, 0x400):
    buf += m.dump_memory(0x08000000 + off, 0x400)
dt = time.time() - t0
pc1 = m.read_pc(); m.resume(); m.close()
open(out, "wb").write(buf)
print(f"{out}: {len(buf)} bytes in {dt:.1f}s md5={hashlib.md5(buf).hexdigest()} CPUID=0x{sanity:08x} PC {pc0:#010x}->{pc1:#010x}")
