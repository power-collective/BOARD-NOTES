#!/usr/bin/env python3
"""Decode the MX_GPIO_Init pin table at 0x08003a34 in alpha_led_m.bin.
Each entry is 16 bytes: {u32 port_base, u32 (1<<pin), u32 MODER value, u32 OSPEEDR value}.
fcn.080031d0 walks 11 entries writing GPIOx->MODER (+0x00) and GPIOx->OSPEEDR (+0x08)
with the 2-bit field mask built as (1<<pin)**2 * 3."""
import struct, sys, os
FW = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "alpha_led_m.bin")
TBL, N = 0x3a34, 11
P = {0x50000000: "A", 0x50000400: "B", 0x50000800: "C"}
MODE = {0: "INPUT", 1: "OUTPUT", 2: "AF", 3: "ANALOG"}
SPD = {0: "low", 1: "medium", 2: "high", 3: "very-high"}
d = open(FW, "rb").read()
print(f"{'entry':>5}  {'addr':<12} pin   MODER      OSPEEDR")
for i in range(N):
    port, mask, mode, spd = struct.unpack_from("<IIII", d, TBL + i*16)
    pin = mask.bit_length() - 1
    print(f"{i:5}  0x{0x08000000+TBL+i*16:08x}  P{P.get(port,hex(port))}{pin}  "
          f"{mode} {MODE[mode]:<7}  {spd} {SPD[spd]}")
