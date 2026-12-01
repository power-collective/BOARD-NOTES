#!/usr/bin/env python3
"""Peripheral literal-pool census for alpha_led_m.bin (PY32F002B / PY32C641),
with the inline-GPIO fix: on ARMv6-M `movs rX,5; lsls rX,rX,0x1c` builds
0x50000000 without a literal, so a plain word scan reports GPIOA as unused.
This script does the word scan AND decodes the inline movs/lsls pattern.
Adapted from ../../bd0073/tools/r2_periph_scan.py for the F002B memory map.
Usage: r2_periph_scan.py [alpha_led_m.bin]"""
import struct, sys, os
FW = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "alpha_led_m.bin")
BASE = 0x08000000
# PY32F002B map (py32f002bx5.h). NO DMA, NO TIM3/16/17, NO GPIOF. GPIOC exists.
PERIPH = [
 (0x40002000,"TIM14"),(0x40003000,"IWDG"),(0x40005400,"I2C1"),(0x40007000,"PWR"),
 (0x40007c00,"LPTIM"),(0x40010000,"SYSCFG"),(0x40010200,"COMP1"),(0x40010210,"COMP2"),
 (0x40012400,"ADC"),(0x40012708,"ADC_COMMON"),(0x40012c00,"TIM1"),(0x40013000,"SPI1"),
 (0x40013800,"USART1"),(0x40015800,"DBGMCU"),
 (0x40021000,"RCC"),(0x40021800,"EXTI"),(0x40022000,"FLASH"),(0x40023000,"CRC"),
 (0x50000000,"GPIOA"),(0x50000400,"GPIOB"),(0x50000800,"GPIOC"),
 (0x1fff0000,"UID"),(0x1fff0080,"OB"),(0x1fff0280,"OTP"),(0x1fff01fc,"FLASHSIZE"),
 (0xe000e010,"SysTick"),(0xe000e100,"NVIC"),(0xe000ed00,"SCB"),
]
def which(addr):
    for base,name in PERIPH:
        if name in ("COMP1","COMP2"): span = 0x10
        elif name in ("SysTick",): span = 0x10
        elif name == "ADC_COMMON": span = 0x8
        elif name == "FLASHSIZE": span = 0x4
        elif base >= 0xe0000000: span = 0x100
        elif base < 0x20000000: span = 0x80
        else: span = 0x400
        if base <= addr < base+span:
            return name, addr-base
    return None
data = open(FW,"rb").read()
hits = {}
print("=== Literal pool (word-aligned) ===")
for off in range(0, len(data)-3, 4):
    w = struct.unpack_from("<I", data, off)[0]
    r = which(w)
    if r:
        hits.setdefault(r[0],{}).setdefault(r[1],[]).append(BASE+off)
for name in sorted(hits, key=lambda n:-sum(len(v) for v in hits[n].values())):
    total=sum(len(v) for v in hits[name].values())
    regs=sorted(hits[name])
    print(f"{name:11} refs={total:3}  reg offsets: {', '.join('+%#x'%r for r in regs)}")
print("\n=== Inline movs/lsls materialisations (the GPIO trap) ===")
inl = {}
for off in range(0, len(data)-3, 2):
    h1, h2 = struct.unpack_from("<HH", data, off)
    if (h1 & 0xf800) == 0x2000 and (h2 & 0xf800) == 0x0000:
        rd, imm = (h1>>8)&7, h1&0xff
        rd2, rm, sh = h2&7, (h2>>3)&7, (h2>>6)&0x1f
        if rd == rd2 == rm and sh:
            v = (imm << sh) & 0xffffffff
            r = which(v)
            if r:
                inl.setdefault(r[0], []).append(BASE+off)
for name,lst in sorted(inl.items(), key=lambda kv:-len(kv[1])):
    print(f"{name:11} inline={len(lst):3}  at: {' '.join('%#x'%a for a in lst)}")
print("\n=== CORRECTED totals ===")
allk = set(hits)|set(inl)
for name in sorted(allk, key=lambda n: -(sum(len(v) for v in hits.get(n,{}).values())+len(inl.get(n,[])))):
    lit = sum(len(v) for v in hits.get(name,{}).values()); ii = len(inl.get(name,[]))
    print(f"{name:11} total={lit+ii:3}  (literal {lit}, inline {ii})")
