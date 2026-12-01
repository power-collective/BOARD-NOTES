#!/usr/bin/env python3
"""Dump full SRAM once, then sample animating regs across N free-run intervals."""
import sys, os, time, struct, json
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", ".."))
import pyrsp_py32f003 as P
dev = "/dev/cu.usbmodem1101"; outdir = os.path.join(os.path.dirname(__file__), "..")
m = P.PY32F003(dev, verbose=False)
m.halt(); m.enable_debug_clock()
m.write_u32(0x40015804, m.read_u32(0x40015804) | 2); m.write_u32(0x40015808, m.read_u32(0x40015808) | (1<<12))
ram = b"".join(m.dump_memory(0x20000000 + o, 0x400) for o in range(0, 0x2000, 0x400))
open(os.path.join(outdir, "sram_1.bin"), "wb").write(ram)
print("SRAM 8K dumped, md5-ish sum", sum(ram) & 0xffffffff)
vt = struct.unpack_from("<48I", ram, 0)
print("RAM vector table:", " ".join(f"{i}:{v:#x}" for i, v in enumerate(vt) if v and v != 0x80000e7))
print("DMA buf @0x20000388:", struct.unpack_from("<16H", ram, 0x388))
samples = []
for i in range(6):
    m.resume(); time.sleep(0.25); m.halt()
    s = {"pc": m.read_pc(),
         "IDR_A": m.read_u32(0x50000010), "IDR_B": m.read_u32(0x50000410), "IDR_F": m.read_u32(0x50001410),
         "ODR_A": m.read_u32(0x50000014), "ODR_B": m.read_u32(0x50000414), "ODR_F": m.read_u32(0x50001414),
         "T3_CCR1": m.read_u32(0x40000434), "T3_CCR2": m.read_u32(0x40000438), "T3_CCR3": m.read_u32(0x4000043c),
         "T1_CCR2": m.read_u32(0x40012c38), "T1_CCR4": m.read_u32(0x40012c40), "T1_CCER": m.read_u32(0x40012c20),
         "ADC_DR": m.read_u32(0x40012440), "dma": struct.unpack("<8H", m.dump_memory(0x20000388, 16)),
         "tick?": m.read_u32(0x20000000 + 0x3a0)}
    samples.append(s); print(i, {k: (hex(v) if isinstance(v, int) else v) for k, v in s.items()})
m.resume(); m.close()
json.dump(samples, open(os.path.join(outdir, "samples_1.json"), "w"), indent=1)
