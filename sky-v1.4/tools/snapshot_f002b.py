#!/usr/bin/env python3
"""Live register snapshot for a PY32F002B / PY32C641 over a Black Magic Probe.

Peripheral set differs from the PY32F030: GPIOA/B/C (no GPIOF), only TIM1 +
TIM14 + LPTIM, one ADC, I2C/SPI1/USART1, COMP1/2, no DMA, no TIM3/16/17.
UID moves to 0x1FFF0000; FLASH regs are at 0x40022000 with OPTR at +0x128.

usage: snapshot_f002b.py [/dev/cu.usbmodemXXXX] [out.json]
"""
import json, sys, time, os
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", ".."))
import pyrsp_py32f003 as P

dev = sys.argv[1] if len(sys.argv) > 1 else "/dev/cu.usbmodem1101"
out = sys.argv[2] if len(sys.argv) > 2 else None

RCC = 0x40021000
GPIOA, GPIOB, GPIOC = 0x50000000, 0x50000400, 0x50000800
TIM1, TIM14, LPTIM = 0x40012C00, 0x40002000, 0x40007C00
ADC, IWDG, EXTI = 0x40012400, 0x40003000, 0x40021800
USART1, SPI1, I2C = 0x40013800, 0x40013000, 0x40005400
COMP1, COMP2, SYSCFG = 0x40010200, 0x40010210, 0x40010000
DBGMCU, FLASH, PWR, CRC = 0x40015800, 0x40022000, 0x40007000, 0x40023000
UID = 0x1FFF0000

REGS = {
  "core": {"CPUID": 0xE000ED00, "VTOR": 0xE000ED08, "AIRCR": 0xE000ED0C, "SCR": 0xE000ED10,
           "SYST_CSR": 0xE000E010, "SYST_RVR": 0xE000E014, "NVIC_ISER": 0xE000E100,
           "DHCSR": 0xE000EDF0},
  "id": {"DBGMCU_IDCODE": DBGMCU, "DBGMCU_CR": DBGMCU + 4, "APBFZ1": DBGMCU + 8,
         "APBFZ2": DBGMCU + 0xC, "UID0": UID, "UID1": UID + 4, "UID2": UID + 8,
         "FLASHSIZE": 0x1FFF01FC, "FLASH_ACR": FLASH, "FLASH_SR": FLASH + 0x18,
         "FLASH_CR": FLASH + 0x1C, "FLASH_OPTR": FLASH + 0x128, "FLASH_SDKR": FLASH + 0x12C,
         "FLASH_WRPR": FLASH + 0x134},
  "rcc": {"CR": RCC, "ICSCR": RCC + 4, "CFGR": RCC + 8, "ECSCR": RCC + 0x10,
          "CIER": RCC + 0x18, "IOPENR": RCC + 0x34, "AHBENR": RCC + 0x38,
          "APBENR1": RCC + 0x3C, "APBENR2": RCC + 0x40, "CCIPR": RCC + 0x54,
          "BDCR": RCC + 0x5C, "CSR": RCC + 0x60, "VREFBUF": RCC + 0x64},
  "pwr": {"CR1": PWR, "CR2": PWR + 4, "SR": PWR + 0x14},
  "syscfg": {"CFGR1": SYSCFG, "CFGR2": SYSCFG + 4},
  "comp": {"C1_CSR": COMP1, "C1_FR": COMP1 + 4, "C2_CSR": COMP2, "C2_FR": COMP2 + 4},
  "exti": {"RTSR": EXTI, "FTSR": EXTI + 4, "SWIER": EXTI + 8, "PR": EXTI + 0xC,
           "EXTICR1": EXTI + 0x60, "EXTICR2": EXTI + 0x64, "IMR": EXTI + 0x80,
           "EMR": EXTI + 0x84},
  "iwdg": {"KR": IWDG, "PR": IWDG + 4, "RLR": IWDG + 8, "SR": IWDG + 0xC},
  "adc": {"ISR": ADC, "IER": ADC + 4, "CR": ADC + 8, "CFGR1": ADC + 0xC, "CFGR2": ADC + 0x10,
          "SMPR": ADC + 0x14, "TR": ADC + 0x20, "CHSELR": ADC + 0x28, "DR": ADC + 0x40,
          "CCSR": ADC + 0x44, "CCR": ADC + 0x308},
  "lptim": {"ISR": LPTIM, "CFGR": LPTIM + 0x10, "CR": LPTIM + 0x14, "ARR": LPTIM + 0x18,
            "CNT": LPTIM + 0x1C},
  "usart1": {"SR": USART1, "DR": USART1 + 4, "BRR": USART1 + 8, "CR1": USART1 + 0xC,
             "CR2": USART1 + 0x10, "CR3": USART1 + 0x14},
  "spi1": {"CR1": SPI1, "CR2": SPI1 + 4, "SR": SPI1 + 8},
  "i2c": {"CR1": I2C, "CR2": I2C + 4, "OAR1": I2C + 8, "CCR": I2C + 0x1C},
}
GPIO_OFF = {"MODER": 0, "OTYPER": 4, "OSPEEDR": 8, "PUPDR": 0xC, "IDR": 0x10,
            "ODR": 0x14, "AFRL": 0x20, "AFRH": 0x24}
TIM_OFF = {"CR1": 0, "CR2": 4, "SMCR": 8, "DIER": 0xC, "SR": 0x10, "CCMR1": 0x18,
           "CCMR2": 0x1C, "CCER": 0x20, "CNT": 0x24, "PSC": 0x28, "ARR": 0x2C,
           "RCR": 0x30, "CCR1": 0x34, "CCR2": 0x38, "CCR3": 0x3C, "CCR4": 0x40,
           "BDTR": 0x44}


def rd(m, a):
    try:
        return m.read_u32(a)
    except Exception:
        return None


snap = {"meta": {"device": dev, "time": time.strftime("%Y-%m-%d %H:%M:%S"), "part": "PY32F002B/C641"}}
m = P.PY32F003(dev, verbose=False)
m.halt()
pc = m.read_pc()
snap["meta"]["pc_at_halt"] = pc
iopenr = rd(m, RCC + 0x34)
print(f"PC=0x{pc:08x}  RCC_IOPENR=0x{iopenr:08x}  ({'LIVE APP' if iopenr else 'RESET STATE'})")
try:
    m.enable_debug_clock()
    m.write_u32(DBGMCU + 4, (rd(m, DBGMCU + 4) or 0) | 2)
    m.write_u32(DBGMCU + 8, (rd(m, DBGMCU + 8) or 0) | (1 << 12))
    print(f"APBFZ1 after freeze attempt = 0x{rd(m, DBGMCU+8):08x}")
except Exception as e:
    print("freeze attempt failed:", e)

t1 = time.time()
for blk, regs in REGS.items():
    snap[blk] = {k: rd(m, a) for k, a in regs.items()}
for name, base in (("GPIOA", GPIOA), ("GPIOB", GPIOB), ("GPIOC", GPIOC)):
    snap[name] = {k: rd(m, base + o) for k, o in GPIO_OFF.items()}
for name, base in (("TIM1", TIM1), ("TIM14", TIM14)):
    snap[name] = {k: rd(m, base + o) for k, o in TIM_OFF.items()}
snap["GPIO_IDR_2"] = {n: rd(m, b + 0x10) for n, b in (("A", GPIOA), ("B", GPIOB), ("C", GPIOC))}
snap["meta"]["pc_after"] = m.read_pc()
snap["meta"]["burst_s"] = round(time.time() - t1, 2)
m.resume()
m.close()


def fmt(v):
    return "----------" if v is None else f"0x{v:08x}"


for blk in REGS:
    print(f"\n[{blk}]")
    print("  " + "  ".join(f"{k}={fmt(v)}" for k, v in snap[blk].items()))
MODES = ["IN", "OUT", "AF", "AN"]
PULLS = ["-", "PU", "PD", "??"]
for port in ("GPIOA", "GPIOB", "GPIOC"):
    g = snap[port]
    if g["MODER"] is None:
        print(f"\n[{port}] unreadable")
        continue
    print(f"\n[{port}] " + "  ".join(f"{k}={fmt(v)}" for k, v in g.items()))
    for pin in range(8):
        mode = (g["MODER"] >> (2 * pin)) & 3
        pull = (g["PUPDR"] >> (2 * pin)) & 3
        ot = (g["OTYPER"] >> pin) & 1
        idr = (g["IDR"] >> pin) & 1
        odr = (g["ODR"] >> pin) & 1
        af = (g["AFRL"] >> (4 * pin)) & 0xF
        s = f"  P{port[-1]}{pin:<2} {MODES[mode]:<3} {PULLS[pull]:<2} IDR={idr} ODR={odr}"
        if mode in (1, 2):
            s += f" {'OD' if ot else 'PP'}"
        if mode == 2:
            s += f" AF{af}"
        print(s)
for t in ("TIM1", "TIM14"):
    print(f"\n[{t}] " + "  ".join(f"{k}={fmt(v)}" for k, v in snap[t].items()))
print("\n[IDR resample]", {k: fmt(v) for k, v in snap["GPIO_IDR_2"].items()})
if out:
    json.dump(snap, open(out, "w"), indent=1)
    print("\nwrote", out)
