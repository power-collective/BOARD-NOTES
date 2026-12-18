#!/usr/bin/env python3
"""
sys_a_cov.py -- directed harness for src/sys_a_tick_irq.c (complements tools/equiv.py).

    V=m1 $PY tools/sys_a_cov.py [fn ...] [-n 2000] [-v] [--seed S]

Random state cannot reach much of this module: wait_ms / SPI / DMA / RCC polls end every trial
at the instruction limit (lcd_power_on, batt_sample_volts, draw_percent, clock_config), the
NVIC_SystemReset copies spin forever, and the interesting branches sit at narrow thresholds
(10 s fire cutoff, 20000-tick stuck MIC, 30-tick gate-stuck watchdog, 2.4/2.5 V hysteresis,
debounce counts, animation pace/frame limits).

This harness reuses equiv.py's builds/emulator/comparison and adds, per trial:
  * planted scenarios: RAM near every threshold, GPIOA/GPIOB PID bits (PA3 MIC, PB1 CHRG),
    TIM6 STS, realistic ADC values for the coil measurement, Vbat floats around 2.4/2.5 V;
  * stubs (code hooks on entry, looked up per build by symbol): each logs a pseudo-write
    (0xFFFF0000+i, args...) into the write log so call order and arguments are compared, and
    returns a seeded value. Stubs of the LCD/SPI-NOR primitives also log the stack pointer and
    their stack arguments: those primitives DMA from stack slots, so the stack depth at the call
    is part of the stock behaviour (it lands in DMA CMAR) and is checked exactly here;
  * GPIO_InitPeripheral / NVIC_Init / EXTI_InitPeripheral are stubbed and log their whole init
    struct (nothing masked: the fields stock leaves to stale stack, e.g. draw_exti_init's
    Pull/Current/NVIC priority, are planted with the pinned real-boot values in the stock run by
    tools/stale_plant.py, so the C must write exactly those);
  * the out-of-line NVIC_SystemReset copies (fnm1_08003c4c / fnm1_08003c68) log 'reset' and end
    the trial as a return, so the final SRAM is compared on the reset paths too;
  * PLL lock / clock-switch / HSI-HSE ready are seeded so clock_config returns.
The one stack-depth difference that is accepted (lcd_power_on's final lcd_fill_rect, 8 bytes
deeper in C) is excluded from the SP check; everything else, including its arguments, is compared.
Planted-bug check: see notes_sys_a.md.
"""
import sys, os, random, struct, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
import stale_plant
from equiv import R, fill, RET_MAGIC, SP0, RAM_CMP
from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import *

FUNCS = ['fnm1_08000eb8', 'fnm1_08000f64', 'fnm1_080012dc', 'fnm1_08001338', 'fnm1_08001608', 'fnm1_08001664',
         'draw_exti_init', 'fnm1_080018cc', 'fnm1_08001e04', 'EXTI0_1_IRQHandler', 'EXTI2_3_IRQHandler',
         'fnm1_08002224', 'fnm1_080023f4', 'draw_glitch_window_tick', 'draw_event_window_tick', 'fnm1_080024d8',
         'fnm1_08002a00', 'fnm1_08002edc', 'LPTIM_TIM6_IRQHandler', 'fnm1_0800369c', 'fnm1_080036b0',
         'fnm1_0800371c', 'fnm1_08003750', 'fnm1_080038bc', 'fnm1_08003a28', 'fnm1_08003a6c', 'fnm1_08003c84',
         'fnm1_08003d68', 'clock_config', 'HardFault_Handler']

# stub name -> (number of logged argument registers, kind)
#   kind: 0 plain, 'sp' + n stack words logged with SP, 'float' returns a float, 'reset' ends the trial
STUBS = {
    # LCD / SPI NOR primitives: stack depth matters (DMA from stack slots)
    'fnm1_080034ac': (1, 'sp0'), 'fnm1_080034cc': (1, 'sp0'), 'lcd_fill_rect': (4, 'sp1'),
    'lcd_draw_xflash': (4, 'sp1'), 'fnm1_08006600': (4, 'sp1'), 'fnm1_0800472c': (3, 'sp0'),
    'fnm1_08004bc0': (1, 0),
    # other modules
    'fnm1_08001224': (0, 0), 'fnm1_080075f0': (0, 0), 'batt_read_volts': (0, 'float'), 'fnm1_08005bb0': (0, 0),
    'fnm1_08004684': (0, 0), 'fnm1_08004be8': (1, 0), 'fnm1_08004c04': (1, 0), 'heater_off_quiet': (0, 0),
    'fnm1_0800651c': (0, 0), 'fnm1_08004e84': (0, 0), 'fnm1_08003e74': (0, 0), 'fnm1_080015dc': (0, 0),
    'fnm1_08007618': (0, 0), 'fnm1_080078e4': (1, 0), 'fnm1_0800620c': (1, 0), 'fnm1_080075bc': (1, 0),
    'wait_ms_tick': (0, 0), 'ui_ms_counter_tick': (0, 0), 'fnm1_08007ae8': (0, 0), 'flag7f_bit7_set': (1, 0),
    'fnm1_08004bac': (1, 0), 'fnm1_080075c8': (1, 0), 'ui_enter_screen': (0, 0), 'wdt_check_loop_stall': (0, 0),
    'fnm1_08006860': (0, 0), 'wait_ms': (1, 0),
    # CMSIS NVIC_SystemReset copies: end the trial
    'fnm1_08003c4c': (0, 'reset'), 'fnm1_08003c68': (0, 'reset'),
    # library calls that poll hardware
    'RCC_EnablePll': (1, 'pll'), 'RCC_DeInit': (0, 0), 'RCC_WaitHsiStable': (0, 'ok'), 'RCC_WaitHseStable': (0, 'ok'),
    'RCC_GetSysclkSrc': (0, 'sysclk'),
    # struct-logging stubs
    'GPIO_InitPeripheral': (2, 'gpio'), 'NVIC_Init': (1, 'nvic'), 'EXTI_InitPeripheral': (1, 'exti'),
}
SYMS = {}
DIRS = {}

ADC_C, ADC_A, ADC_B, LSB = 0x20000038, 0x20000034, 0x20000036, 0x2000011C


def w32(uc, a, v): uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))
def w16(uc, a, v): uc.mem_write(a, struct.pack('<H', v & 0xFFFF))
def w8(uc, a, v):  uc.mem_write(a, bytes([v & 0xFF]))
def wf(uc, a, f):  uc.mem_write(a, struct.pack('<f', f))
def r32(uc, a):    return struct.unpack('<I', uc.mem_read(a, 4))[0]


def near(r, lim, span=3):
    return r.choice([lim - 1, lim, lim + 1, r.randrange(max(0, lim - span), lim + span + 1), 0, 0xFFFA,
                     r.getrandbits(16)])


def plant(uc, r, name):
    """scenario per function under test (applied after the random fill)"""
    if r.random() < 0.9:                                   # RCC CTRL PLL ready
        w32(uc, 0x40021000, r32(uc, 0x40021000) | (1 << 25))
    if r.random() < 0.7:                                   # PA3 MIC / PB1 CHRG
        w32(uc, 0x40010810, r.choice([0, 8, 0xFFFFFFF7, 0xFFFFFFFF]))
        w32(uc, 0x40010C10, r.choice([0, 2, 0xFFFFFFFD, 0xFFFFFFFF]))
    for a in (0x20000019, 0x2000001A, 0x2000001B, 0x2000001C):
        if r.random() < 0.5:
            w8(uc, a, r.getrandbits(8))
    if name == 'fnm1_08000eb8':
        w8(uc, 0x200000D4, r.choice([0, 1, 1, 2]))
        w16(uc, 0x200000D6, near(r, 1000))
        w16(uc, 0x200000D8, near(r, 10000))
    if name == 'fnm1_08001664':
        w32(uc, 0x20000134, r.choice([0, 59999, 60000, 299999, 300000, 339999, 340000, 340001, r.getrandbits(20),
                                      r.getrandbits(32)]))
    if name == 'fnm1_08001608':
        w8(uc, 0x2000003C, r.choice([0, 6, 7, 8, 9, r.getrandbits(8)]))
    if name in ('fnm1_08001338', 'fnm1_08003c84'):
        w8(uc, 0x20000027, r.choice([4, 5, 60, 61, 0, 0xFF, r.getrandbits(8)]))
        w8(uc, 0x20000026, r.choice([9, 10, 11, 27, 28, 29, 0, r.getrandbits(8)]))
        w8(uc, 0x20000140, r.choice([0, 0, 1, r.getrandbits(8)]))
    if name == 'fnm1_080023f4':
        w16(uc, ADC_A, near(r, 1000))
        w16(uc, ADC_B, near(r, 1000))
        w16(uc, 0x2000005E, near(r, 30))
    if name in ('draw_glitch_window_tick', 'draw_event_window_tick', 'LPTIM_TIM6_IRQHandler'):
        w16(uc, 0x20000150, near(r, 120))
        w16(uc, 0x20000152, near(r, 30))
        w16(uc, 0x2000014E, near(r, 2000))
        w16(uc, 0x20000154, near(r, 50))
    if name in ('fnm1_080024d8', 'fnm1_08002a00'):
        w8(uc, 0x200000F6, r.choice([0, 0, 1, 1, 2, 3, r.getrandbits(8)]))
    if name == 'LPTIM_TIM6_IRQHandler':
        w32(uc, 0x40001010, r.choice([1, 0xFFFF, 0, r.getrandbits(16)]))       # TIM6 STS
        w32(uc, 0x4000100C, r.choice([1, 0xFFFF, r.getrandbits(16)]))          # TIM6 DINTEN
        w8(uc, 0x20000059, r.choice([3, 3, 2, 4, 0xFF]))
        w8(uc, 0x20000058, r.choice([1, 1, 0, 2, 0xFF]))
        w8(uc, 0x2000005A, r.choice([9, 9, 8, 10, 0xFF]))
        w16(uc, 0x20000114, near(r, 1000))
        w16(uc, 0x2000011A, near(r, 0xFFFA, 1))
        w16(uc, 0x2000005C, near(r, 0xFFFA, 1))
        w8(uc, 0x20000140, r.choice([0, 0, 1, r.getrandbits(8)]))
        w8(uc, 0x20000019, r.getrandbits(8) | (0x20 if r.random() < 0.6 else 0))
    if name == 'fnm1_080036b0':
        wf(uc, 0x2000012C, r.choice([2.0, 2.39, 2.4, 2.4000001, 2.45, 2.4999, 2.5, 2.51, 3.7, float('nan'),
                                     -1.0, 0.0]))
    if name in ('fnm1_08003a28', 'fnm1_08003a6c', 'fnm1_0800371c'):
        w16(uc, 0x2000014A, r.choice([0, 1, 2, 3, 19999, 20000, 20001, 0xFFF9, 0xFFFA, r.getrandbits(16)]))
        w16(uc, 0x2000014C, r.choice([0, 1, 2, 3, 0xFFF9, 0xFFFA, r.getrandbits(16)]))
        w8(uc, 0x20000006, r.choice([0, 1, 2, 3, 4, r.getrandbits(8)]))
    if name == 'fnm1_08003d68':
        w8(uc, 0x200000CD, r.choice([0, 0, 0, 1]))
        for a in (0x2000001E, 0x20000020):
            w16(uc, a, r.choice([0, 1, 2, 3, r.getrandbits(16)]))
        w16(uc, 0x20000022, r.choice([0, 0, 1, 4, 5, 6, r.getrandbits(16)]))
        w16(uc, 0x20000024, near(r, 1000))
    if name in ('fnm1_08003750', 'fnm1_080038bc'):
        a = r.choice([1500, 1800, 2000, r.randrange(0, 4096)])
        b = r.choice([a, a + 1, a - 1, a - 100, a - 600, r.randrange(0, 4096)])
        lsb = r.choice([80, 121, 150, r.randrange(1, 400)])
        w16(uc, ADC_C, a)
        w16(uc, ADC_A, b & 0xFFFF)
        w16(uc, ADC_B, b & 0xFFFF)
        w16(uc, LSB, lsb)
    if name == 'fnm1_080012dc':                            # stack args: w, src, stride (realistic)
        w32(uc, SP0, r.choice([5, 10, 13, 0, 1, r.randrange(0, 64)]))
        w32(uc, SP0 + 4, r.choice([0x20000958, 0x20000958, 0x20001000 + r.randrange(0, 0x200)]))
        w32(uc, SP0 + 8, r.choice([40, 40, 0, r.randrange(0, 48)]))   # keeps dst below the stack
    if name == 'fnm1_08002224':
        w8(uc, 0x20000006, r.choice([0, 0, 1, r.getrandbits(8)]))


class CovEmu(equiv.Emu):
    def __init__(self, image):
        super().__init__(image)
        stale_plant.install_build(self.uc, DIRS[image])   # pinned real-boot values, include/stale.h
        self.syms = SYMS[image]
        self.rev = {v & ~1: k for k, v in self.syms.items()}
        self.srng = random.Random(0)
        self.testing = None
        for i, (nm, (na, kind)) in enumerate(STUBS.items()):
            if nm in self.syms:
                a = self.syms[nm] & ~1
                self.uc.hook_add(UC_HOOK_CODE, self._stub(i, nm, na, kind), begin=a, end=a)

    def _stub(self, i, nm, na, kind):
        def cb(uc, addr, size, _):
            if self.testing == nm:
                return
            regs = [uc.reg_read(x) for x in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
            sp = uc.reg_read(UC_ARM_REG_SP)
            tag = 0xFFFF0000 + i
            self.wlog.append((tag, 0, 0))
            if kind == 'gpio':
                for v in (regs[0],) + struct.unpack('<6I', uc.mem_read(regs[1], 24)):
                    self.wlog.append((tag, 4, v))
            elif kind == 'nvic':
                ch, prio, cmd = uc.mem_read(regs[0], 3)
                self.wlog.append((tag, 4, ch | prio << 8 | cmd << 16))
            elif kind == 'exti':                 # line, mode, trigger, cmd (byte 7 is padding, never read)
                line = r32(uc, regs[0])
                mode, trig, cmd = uc.mem_read(regs[0] + 4, 3)
                self.wlog.append((tag, 4, line))
                self.wlog.append((tag, 4, mode | trig << 8 | cmd << 16))
            else:
                for k in range(na):
                    self.wlog.append((tag, 4, regs[k]))
            if isinstance(kind, str) and kind.startswith('sp'):
                # KNOWN: lcd_power_on's final lcd_fill_rect runs 8 bytes deeper in the C build
                # (gcc cannot keep the 5th argument in a pushed-register slot); its args are compared
                if not (self.testing == 'fnm1_08002a00' and nm == 'lcd_fill_rect'):
                    self.wlog.append((tag, 4, sp))
                for k in range(int(kind[2:])):
                    self.wlog.append((tag, 4, r32(uc, sp + 4 * k)))
            if kind == 'reset':
                uc.reg_write(UC_ARM_REG_PC, RET_MAGIC | 1)
                return
            ret = self.srng.getrandbits(32)
            if kind == 'ok':
                ret = 1 if self.srng.random() < 0.99 else 0
            elif kind == 'sysclk':
                ret = 0x4000 if self.srng.random() < 0.8 else 0
            elif kind == 'float':
                f = self.srng.choice([2.3, 2.4, 2.5, 3.0, 3.7, 4.2, float('nan')])
                ret = struct.unpack('<I', struct.pack('<f', f))[0]
            elif kind == 'pll':
                if self.srng.random() < 0.95:
                    w32(uc, 0x40021000, r32(uc, 0x40021000) | (1 << 25))
            uc.reg_write(UC_ARM_REG_R0, ret)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        return cb

    def run(self, seed, entry, args, limit, bias):
        uc, r = self.uc, R(seed)
        self.testing = self.rev.get(entry & ~1)
        self.srng = random.Random(seed * 7 + 3)
        uc.mem_write(0x08000000, self.image)
        uc.mem_write(0x1FFF0000, fill(r, 0x1000, False))
        uc.mem_write(0x20000000, fill(r, 0x2000, bias))
        blob = fill(r, 0x400 * len(self.BLOCKS), bias)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        plant(uc, R(seed ^ 0x1234), self.testing)
        self.wlog, self.rlog = [], []
        for i, reg in enumerate((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)):
            uc.reg_write(reg, args[i] if i < len(args) else r.small())
        for reg in (UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R12):
            uc.reg_write(reg, 0xDEAD0000)
        uc.reg_write(UC_ARM_REG_SP, SP0)
        uc.reg_write(UC_ARM_REG_LR, RET_MAGIC | 1)
        end = 'return'
        try:
            uc.emu_start(entry | 1, RET_MAGIC, count=limit)
            if uc.reg_read(UC_ARM_REG_PC) & ~1 != RET_MAGIC:
                end = 'limit'
        except UcError as e:
            end = 'fault:%s@%08x' % (e, uc.reg_read(UC_ARM_REG_PC))
        res = type('Result', (), {})()
        res.end, res.wlog, res.rlog = end, self.wlog, self.rlog
        res.r0 = uc.reg_read(UC_ARM_REG_R0)
        res.ram = bytes(uc.mem_read(RAM_CMP[0], RAM_CMP[1] - RAM_CMP[0]))
        return res


_orig_load = equiv.load_image


def load_image(d):
    img = _orig_load(d)
    SYMS[img] = equiv.symbols(d + '/app.elf')
    DIRS[img] = d
    return img


equiv.load_image = load_image
equiv.Emu = CovEmu
os.environ['SYS_A_COV'] = '1'          # args_sys_a.py: no KNOWN entries under this harness

if __name__ == '__main__':
    argv = sys.argv[1:]
    cfile = 'src/sys_a_tick_irq.c'
    if argv and argv[0].endswith('.c'):
        cfile = argv.pop(0)
    if not any(not a.startswith('-') and not a.isdigit() for a in argv):
        argv = FUNCS + argv
    sys.argv[1:] = [cfile] + argv
    equiv.main()
