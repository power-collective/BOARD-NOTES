#!/usr/bin/env python3
"""Reflash sector 7 (0x08007000-0x08007FFF) of the BD0073 from a chosen image.

  patch_sector7.py nosleep   -> flashes bd0073.nosleep.bin
                                (bl 0x080074c4 @0x08007284 -> NOP NOP: never enters STOP)
  patch_sector7.py restore   -> flashes bd0073.bin (verified original)

Halts in place, programs, verifies the whole sector, then resets the MCU and
checks that uwTick advances. Board must be awake (SWD reachable) to start.
"""
import sys, os, time
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..", "..")
sys.path.insert(0, ROOT)
import pyrsp_py32f003 as P

mode = sys.argv[1] if len(sys.argv) > 1 else "nosleep"
img = {"nosleep": "bd0073.nosleep.bin", "restore": "bd0073.bin"}[mode]
data = open(os.path.join(HERE, "..", img), "rb").read()
SEC = 0x08007000
want = data[0x7000:0x8000]
orig = open(os.path.join(HERE, "..", "bd0073.bin"), "rb").read()[0x7000:0x8000]
diff = [i for i in range(4096) if want[i] != orig[i]]
print(f"image {img}: sector 7 differs from original at {[hex(SEC + i) for i in diff]}")

m = P.PY32F003("/dev/cu.usbmodem1101", verbose=False)
m.halt()
m.enable_debug_clock()
m.write_u32(0x40015804, m.read_u32(0x40015804) | 2)
m.write_u32(0x40015808, m.read_u32(0x40015808) | (1 << 12))
print("halted at PC", hex(m.read_pc()))

cur = m.dump_memory(SEC, 4096)
if cur == want:
    print("sector already matches target image; nothing to do")
    m.resume(); m.close(); sys.exit(0)

m.configure_hsi_24mhz()
m.flash_unlock()
m.flash_configure_timing_24mhz()
m.flash_erase_page(SEC)
print("sector erased")
for i in range(32):
    m.flash_program_page_128(SEC + i * 128, want[i * 128:(i + 1) * 128])
back = m.dump_memory(SEC, 4096)
bad = [i for i in range(4096) if back[i] != want[i]]
print("VERIFY:", "OK, sector matches" if not bad else f"MISMATCH at {[hex(SEC + i) for i in bad[:8]]}")
w = m.read_u32(0x08007284)
print(f"word @0x08007284 = {w:#010x} ({'NOPs' if w == 0xbf00bf00 else 'bl' if w == 0xf91ef000 else '??'})")

m.reset_via_aircr()
time.sleep(0.5)
try:
    m.halt(); t1 = m.read_u32(0x20000238); m.resume()
    time.sleep(0.5)
    m.halt(); t2 = m.read_u32(0x20000238); pc = m.read_pc(); m.resume()
    print(f"after reset: uwTick {t1}->{t2}, PC {pc:#x} -> {'RUNNING' if t2 > t1 else 'NOT RUNNING'}")
except Exception as e:
    print("post-reset check failed:", e)
m.close()
