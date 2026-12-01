#!/usr/bin/env python3
"""Peripheral literal-pool census for bd0073.bin (PY32F030x8), with the
inline-GPIOA fix: on ARMv6-M `movs rX,5; lsls rX,rX,0x1c` builds 0x50000000
without a literal, so a word scan reports GPIOA as unused. This script does
the word scan AND decodes the inline pattern (any `movs rX,#imm; lsls rX,rX,#n`
that lands in a peripheral window) from the raw Thumb-16 stream.
Usage: r2_periph_scan.py [bd0073.bin]"""
import struct, sys, os
FW = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "bd0073.bin")
BASE = 0x08000000
PERIPH = [
 (0x40000000,"TIM2?"),(0x40000400,"TIM3"),(0x40002000,"TIM14"),(0x40002400,"LED"),(0x40002800,"RTC"),
 (0x40002c00,"WWDG"),(0x40003000,"IWDG"),(0x40003800,"SPI2"),(0x40004400,"USART2"),
 (0x40005400,"I2C"),(0x40007000,"PWR"),(0x40007c00,"LPTIM"),(0x40010000,"SYSCFG"),
 (0x40010200,"COMP1"),(0x40010210,"COMP2"),(0x40012400,"ADC"),(0x40012c00,"TIM1"),
 (0x40013000,"SPI1"),(0x40013800,"USART1"),(0x40014400,"TIM16"),(0x40014800,"TIM17"),
 (0x40015800,"DBGMCU"),(0x40020000,"DMA"),(0x40021000,"RCC"),(0x40021800,"EXTI"),
 (0x40022000,"FLASH"),(0x40023000,"CRC"),
 (0x50000000,"GPIOA"),(0x50000400,"GPIOB"),(0x50001400,"GPIOF"),
 (0xe000e010,"SysTick"),(0xe000e100,"NVIC"),(0xe000ed00,"SCB"),(0xe000e000,"ITM_SCS"),
]
def which(addr):
    for base,name in PERIPH:
        span = 0x10 if (name.startswith("COMP") or name=="SysTick" or name=="ITM_SCS") else (0x400 if base < 0xe0000000 else 0x100)
        if base <= addr < base+span:
            return name, addr-base
    return None
data = open(FW,"rb").read()
hits, sites = {}, {}
# --- 1. word-aligned literal pool scan ---
for off in range(0, len(data)-3, 4):
    w = struct.unpack_from("<I", data, off)[0]
    if 0x40000000 <= w < 0x40024000 or 0x50000000 <= w < 0x50001800 or 0xe000e000 <= w < 0xe000f000:
        r = which(w)
        if r:
            name,reg = r
            hits.setdefault(name,{}).setdefault(reg,[]).append(BASE+off)
print("=== Literal pool (word-aligned) ===")
for name in sorted(hits, key=lambda n:-sum(len(v) for v in hits[n].values())):
    total=sum(len(v) for v in hits[name].values())
    regs=sorted(hits[name])
    print(f"{name:8} refs={total:3}  offsets: {', '.join('+%#x'%r for r in regs)}")
# --- 2. inline materialisation: movs rX,#imm (0x20xx | rd<<8) ; lsls rX,rX,#n (0x0000|imm5<<6|rm<<3|rd) ---
print("\n=== Inline movs/lsls materialisations (GPIOA trap) ===")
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
    print(f"{name:8} inline={len(lst):3}  at: {' '.join('%#x'%a for a in lst)}")
