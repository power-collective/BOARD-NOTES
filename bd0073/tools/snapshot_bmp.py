#!/usr/bin/env python3
"""Live register snapshot of a PY32F030-class board over a Black Magic Probe.

Attaches WITHOUT reset (pyrsp attach halts the core in place), tries to freeze
the IWDG via DBGMCU, then reads clocks -> enables -> GPIO -> peripherals in one
burst (RE_METHODOLOGY 3a order). Prints decoded output and writes raw words to
a JSON file.

usage: snapshot_bmp.py [/dev/cu.usbmodemXXXX] [out.json]
"""
import json, sys, time, os
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", ".."))
import pyrsp_py32f003 as P

dev = sys.argv[1] if len(sys.argv) > 1 else "/dev/cu.usbmodem1101"
out = sys.argv[2] if len(sys.argv) > 2 else None

RCC = 0x40021000; GPIOA = 0x50000000; GPIOB = 0x50000400; GPIOF = 0x50001400
TIM1 = 0x40012C00; TIM3 = 0x40000400; TIM14 = 0x40002000; TIM16 = 0x40014400; TIM17 = 0x40014800
LPTIM = 0x40007C00; ADC = 0x40012400; EXTI = 0x40021800; IWDG = 0x40003000
USART1 = 0x40013800; USART2 = 0x40004400; SPI1 = 0x40013000; SPI2 = 0x40003800; I2C = 0x40005400
DBGMCU = 0x40015800; FLASH = 0x40022000; SYSCFG = 0x40010000; DMA = 0x40020000; PWR = 0x40007000
UID = 0x1FFF0E00

REGS = {
  "core": {"CPUID": 0xE000ED00, "VTOR": 0xE000ED08, "AIRCR": 0xE000ED0C, "SCR": 0xE000ED10,
           "SYST_CSR": 0xE000E010, "SYST_RVR": 0xE000E014, "NVIC_ISER": 0xE000E100,
           "DHCSR": 0xE000EDF0, "DEMCR": 0xE000EDFC},
  "id": {"DBGMCU_IDCODE": DBGMCU, "DBGMCU_CR": DBGMCU+4, "APBFZ1": DBGMCU+8, "APBFZ2": DBGMCU+0xC,
         "UID0": UID, "UID1": UID+4, "UID2": UID+8, "FLASH_OPTR": FLASH+0x20, "FLASH_SDKR": FLASH+0x24,
         "FLASH_WRPR": FLASH+0x2C, "FLASH_ACR": FLASH, "TRIM_0F00": 0x1FFF0F00, "TRIM_0F04": 0x1FFF0F04,
         "TRIM_0F10": 0x1FFF0F10},
  "rcc": {"CR": RCC, "ICSCR": RCC+4, "CFGR": RCC+8, "PLLCFGR": RCC+0xC, "ECSCR": RCC+0x10,
          "IOPENR": RCC+0x34, "AHBENR": RCC+0x38, "APBENR1": RCC+0x3C, "APBENR2": RCC+0x40,
          "CCIPR": RCC+0x54, "BDCR": RCC+0x5C, "CSR": RCC+0x60},
  "pwr": {"CR1": PWR, "CR2": PWR+4, "SR": PWR+0x14},
  "syscfg": {"CFGR1": SYSCFG, "CFGR2": SYSCFG+4, "CFGR3": SYSCFG+0x18},
  "exti": {"RTSR": EXTI, "FTSR": EXTI+4, "SWIER": EXTI+8, "PR": EXTI+0xC, "EXTICR1": EXTI+0x60,
           "EXTICR2": EXTI+0x64, "EXTICR3": EXTI+0x68, "IMR": EXTI+0x80, "EMR": EXTI+0x84},
  "iwdg": {"KR": IWDG, "PR": IWDG+4, "RLR": IWDG+8, "SR": IWDG+0xC},
  "adc": {"ISR": ADC, "IER": ADC+4, "CR": ADC+8, "CFGR1": ADC+0xC, "CFGR2": ADC+0x10, "SMPR": ADC+0x14,
          "TR": ADC+0x20, "CHSELR": ADC+0x28, "DR": ADC+0x40, "CCR": ADC+0x308},
  "dma": {"ISR": DMA, "CH1_CCR": DMA+8, "CH1_CNDTR": DMA+0xC, "CH1_CPAR": DMA+0x10, "CH1_CMAR": DMA+0x14,
          "CH2_CCR": DMA+0x1C, "CH2_CNDTR": DMA+0x20, "CH2_CPAR": DMA+0x24, "CH2_CMAR": DMA+0x28,
          "CH3_CCR": DMA+0x30, "CH3_CPAR": DMA+0x38, "CH3_CMAR": DMA+0x3C},
  "lptim": {"ISR": LPTIM, "IER": LPTIM+0x08, "CFGR": LPTIM+0x0C, "CR": LPTIM+0x10, "ARR": LPTIM+0x18, "CNT": LPTIM+0x1C},  # offsets per py32f030xx.svd (fixed 2026-11-26: CFGR was read at +0x10 = CR)
  "usart1": {"CR1": USART1+0xC, "CR2": USART1+0x10, "CR3": USART1+0x14, "BRR": USART1+8, "SR": USART1},
  "usart2": {"CR1": USART2+0xC, "CR2": USART2+0x10, "CR3": USART2+0x14, "BRR": USART2+8},
  "spi1": {"CR1": SPI1, "CR2": SPI1+4, "SR": SPI1+8},
  "spi2": {"CR1": SPI2, "CR2": SPI2+4, "SR": SPI2+8},
  "i2c": {"CR1": I2C, "CR2": I2C+4, "CCR": I2C+0x1C, "OAR1": I2C+8},
}
GPIO_OFF = {"MODER":0,"OTYPER":4,"OSPEEDR":8,"PUPDR":0xC,"IDR":0x10,"ODR":0x14,"AFRL":0x20,"AFRH":0x24}
TIM_OFF = {"CR1":0,"CR2":4,"SMCR":8,"DIER":0xC,"SR":0x10,"CCMR1":0x18,"CCMR2":0x1C,"CCER":0x20,
           "CNT":0x24,"PSC":0x28,"ARR":0x2C,"RCR":0x30,"CCR1":0x34,"CCR2":0x38,"CCR3":0x3C,"CCR4":0x40,"BDTR":0x44}

def rd(m, a):
    try: return m.read_u32(a)
    except Exception as e: return None

snap = {"meta": {"device": dev, "time": time.strftime("%Y-%m-%d %H:%M:%S")}}
t0 = time.time()
m = P.PY32F003(dev, verbose=False)
m.halt()
pc = m.read_pc()
snap["meta"]["pc_at_halt"] = pc
print(f"attached+halted in {time.time()-t0:.2f}s  PC=0x{pc:08x}")
iopenr = rd(m, RCC+0x34)
print(f"RCC_IOPENR=0x{iopenr:08x}  ({'LIVE APP' if iopenr else 'RESET STATE!'})")
# try to freeze IWDG during halt
try:
    m.enable_debug_clock()
    m.write_u32(DBGMCU+4, rd(m, DBGMCU+4) | 2)
    m.write_u32(DBGMCU+8, rd(m, DBGMCU+8) | (1<<12))
    print(f"APBFZ1 after freeze attempt = 0x{rd(m, DBGMCU+8):08x}")
except Exception as e:
    print("freeze attempt failed:", e)

t1 = time.time()
for blk, regs in REGS.items():
    snap[blk] = {k: rd(m, a) for k, a in regs.items()}
for name, base in (("GPIOA",GPIOA),("GPIOB",GPIOB),("GPIOF",GPIOF)):
    snap[name] = {k: rd(m, base+o) for k, o in GPIO_OFF.items()}
for name, base in (("TIM1",TIM1),("TIM3",TIM3),("TIM14",TIM14),("TIM16",TIM16),("TIM17",TIM17)):
    snap[name] = {k: rd(m, base+o) for k, o in TIM_OFF.items()}
snap["regs"] = {}
try:
    snap["regs"] = {k: v for k, v in m.dump_registers().items()} if isinstance(m.dump_registers(), dict) else str(m.dump_registers())
except Exception as e:
    snap["regs"] = str(e)
# second GPIO read to catch anything animating
snap["GPIO_IDR_2"] = {n: rd(m, b+0x10) for n, b in (("A",GPIOA),("B",GPIOB),("F",GPIOF))}
snap["meta"]["pc_after"] = m.read_pc()
snap["meta"]["burst_s"] = round(time.time()-t1, 2)
print(f"burst read done in {snap['meta']['burst_s']}s, PC now 0x{snap['meta']['pc_after']:08x}")
m.close()

def fmt(v): return "----------" if v is None else f"0x{v:08x}"
for blk in REGS:
    print(f"\n[{blk}]"); print("  " + "  ".join(f"{k}={fmt(v)}" for k, v in snap[blk].items()))
MODES = ["IN","OUT","AF","AN"]; PULLS = ["-","PU","PD","??"]
for port in ("GPIOA","GPIOB","GPIOF"):
    g = snap[port]
    if g["MODER"] is None: print(f"\n[{port}] unreadable"); continue
    print(f"\n[{port}] " + "  ".join(f"{k}={fmt(v)}" for k, v in g.items()))
    for pin in range(16 if port != "GPIOF" else 5):
        mode = (g["MODER"] >> (2*pin)) & 3; pull = (g["PUPDR"] >> (2*pin)) & 3
        ot = (g["OTYPER"] >> pin) & 1; idr = (g["IDR"] >> pin) & 1; odr = (g["ODR"] >> pin) & 1
        af = ((g["AFRL"] if pin < 8 else g["AFRH"]) >> (4*(pin % 8))) & 0xF
        spd = (g["OSPEEDR"] >> (2*pin)) & 3
        s = f"  P{port[-1]}{pin:<2} {MODES[mode]:<3} {PULLS[pull]:<2} IDR={idr} ODR={odr}"
        if mode == 1 or mode == 2: s += f" {'OD' if ot else 'PP'} spd={spd}"
        if mode == 2: s += f" AF{af}"
        print(s)
for t in ("TIM1","TIM3","TIM14","TIM16","TIM17"):
    print(f"\n[{t}] " + "  ".join(f"{k}={fmt(v)}" for k, v in snap[t].items()))
print("\n[regs]", snap["regs"])
if out:
    json.dump(snap, open(out, "w"), indent=1)
    print("wrote", out)
