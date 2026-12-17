#!/usr/bin/env python3
"""
boottrace.py -- whole-image check: boot the stock-equivalent build and the C build from
Reset_Handler in the emulator and compare their peripheral access traces.

    python3 tools/boottrace.py [build/full] [--ticks N] [--seeds K] [--csrc "src/a.c src/b.c"]

The environment is made deterministic in "firmware terms", so that two images that behave the
same see exactly the same world even though they execute different instructions:
  * every peripheral read returns the next value of a seeded pseudo-random sequence (biased
    towards 0/1/0xFF... so ready-flag polling loops terminate), identical for both images as
    long as they read the same registers in the same order;
  * the time base is emulated: a virtual 1 ms tick injects SysTick_Handler every time,
    TIM17_IRQHandler every time (stock: 10 kHz; here 1 kHz, identical for both images) and
    TIM16_IRQHandler every 4th tick (250 Hz), each with the timer's SR.UIF and DIER.UIE forced on
    and only once its HAL handle has been initialised (registers saved and restored around them).
    A tick is due whenever HAL_GetTick is entered or after every TICK_MMIO peripheral accesses:
    this firmware's main loop is free-running (no 1 ms flag) but touches peripherals on every pass
    (button IDR read, display), so injection points are tied to firmware events, not instruction
    counts, and are identical for two equivalent images.
  * the ms delay fn_08009c20 polls the RAM countdown 0x20000148 (decremented at 1 kHz from the
    TIM16 handler) without peripheral accesses: each poll that still reads a non-zero count is
    a tick (DELAY_ADDR hook), so the boot delays complete in both images alike.
  * GPIO input data registers (IDR) return a fixed value you can choose (--idr-a/--idr-b/--idr-f),
    e.g. PA0 low = button pressed, PA11 = charger status.
SRAM starts zeroed like after power-up. The run covers boot, init, the periodic tasks driven
by SysTick and, after the idle timeout, the sleep path.
"""
import sys, os, argparse, subprocess, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS
from unicorn import UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ, UC_HOOK_CODE
from unicorn.arm_const import *

CHUNK = 20000           # instructions without MMIO that count as "idle"
TICK_MMIO = 1000        # peripheral accesses per injected tick while busy
REGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R4, UC_ARM_REG_R5,
        UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
        UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_XPSR]
GPIO_IDR = {0x50000010: 'a', 0x50000410: 'b', 0x50001410: 'f'}
EVENT_ADDR, EVENT_MASK = None, 0                # no 1 ms main-loop flag in this firmware (hook disabled)
DELAY_ADDR = 0x20000148                         # delay_ms countdown (fn_08009c20 polls it, the TIM16
                                                # handler decrements it via fn_08009c68 at 1 kHz)
TICK_IRQS = ['SysTick_Handler', 'TIM16_IRQHandler']
TIM_IRQ = {                                    # handler -> (TIMx base, handle address, every Nth tick)
    'TIM16_IRQHandler': (0x40014400, 0x20000410, 1),   # 2 kHz in stock, 1 kHz here
}


class Machine:
    def __init__(self, image, syms, seed, idr):
        self.uc = uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        self.syms = syms
        uc.mem_map(equiv.FLASH[0], equiv.FLASH[1] - equiv.FLASH[0])
        uc.mem_write(equiv.FLASH[0], image)
        uc.mem_map(0x1FFF0000, 0x1000)
        r = equiv.R(seed)
        uc.mem_write(0x1FFF0000, equiv.fill(r, 0x1000, False))
        uc.mem_map(0x20000000, 0x2000)
        for lo, hi in equiv.MMIO:
            uc.mem_map(lo, hi - lo)
        blob = equiv.fill(r, 0x400 * len(equiv.Emu.BLOCKS), True)      # peripheral reset state
        for i, base in enumerate(equiv.Emu.BLOCKS):
            if base < 0xE0000000:
                uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        self.rng = equiv.R(seed * 7919 + 1)
        self.idr = idr
        self.trace = []          # ('w'|'r', addr, size, value)
        self.mmio_since_tick = 0
        self.mmio_in_chunk = 0
        self.ticks = 0

        def on_r(uc_, acc, addr, size, value, _):
            if addr in GPIO_IDR:
                v = idr[GPIO_IDR[addr]]
            elif 0xE000E000 <= addr < 0xE000F000:
                v = 0                               # SCB/NVIC/SysTick: read back as zero
            else:
                # mostly behave like memory (read back what was written), sometimes set or
                # clear random bits so hardware-driven flags appear/disappear
                stored = int.from_bytes(uc_.mem_read(addr, size), 'little')
                x = self.rng.random()
                rnd = self.rng.getrandbits(32)
                v = stored if x < 0.6 else (stored | rnd) if x < 0.8 else (stored & rnd)
            v &= (1 << (8 * size)) - 1
            uc_.mem_write(addr, v.to_bytes(size, 'little'))
            self.trace.append(('r', addr, size, v & ((1 << (8 * size)) - 1)))
            self.mmio_since_tick += 1; self.mmio_in_chunk += 1
            self.busy_check(uc_)

        def on_w(uc_, acc, addr, size, value, _):
            self.trace.append(('w', addr, size, value & ((1 << (8 * size)) - 1)))
            self.mmio_since_tick += 1; self.mmio_in_chunk += 1
            self.busy_check(uc_)

        for lo, hi in equiv.MMIO:
            uc.hook_add(UC_HOOK_MEM_READ, on_r, begin=lo, end=hi - 1)
            uc.hook_add(UC_HOOK_MEM_WRITE, on_w, begin=lo, end=hi - 1)
        uc.hook_add(UC_HOOK_MEM_WRITE, on_w, begin=equiv.FLASH[0], end=equiv.FLASH[1] - 1)

        # virtual time: a tick is due when the main loop finds no pending events (it would
        # sleep/spin until the next SysTick) or whenever something samples uwTick (HAL_Delay,
        # HAL timeouts). Both are firmware-level events, identical in equivalent images.
        self.in_irq = False
        self.tick_due = False
        def on_events(uc_, acc, addr, size, value, _):
            if not self.in_irq and uc_.mem_read(EVENT_ADDR, 1)[0] & EVENT_MASK == 0:
                self.tick_due = True
                uc_.emu_stop()
        # entering HAL_GetTick = "time passes". A code hook fires again when emulation restarts
        # at the same instruction, hence the skip flag.
        self.skip_gettick = False
        def on_gettick(uc_, addr, size, _):
            if self.in_irq:
                return
            if self.skip_gettick:
                self.skip_gettick = False
                return
            self.tick_due = True
            self.skip_gettick = True
            uc_.emu_stop()
        if EVENT_ADDR is not None:
            uc.hook_add(UC_HOOK_MEM_READ, on_events, begin=EVENT_ADDR, end=EVENT_ADDR)
        # the ms delay spins on a RAM word without touching a peripheral: every poll that still
        # sees a non-zero count is "time passes" (one tick). A firmware-level event (one per loop
        # pass over the countdown word), so identical for two equivalent images.
        def on_delay(uc_, acc, addr, size, value, _):
            if not self.in_irq and int.from_bytes(uc_.mem_read(DELAY_ADDR, 4), 'little') != 0:
                self.tick_due = True
                uc_.emu_stop()
        if DELAY_ADDR is not None:
            uc.hook_add(UC_HOOK_MEM_READ, on_delay, begin=DELAY_ADDR, end=DELAY_ADDR + 3)
        gt = syms['HAL_GetTick'] & ~1
        uc.hook_add(UC_HOOK_CODE, on_gettick, begin=gt, end=gt)
        uc.reg_write(UC_ARM_REG_SP, struct.unpack_from('<I', image, equiv.APP - 0x08000000)[0])
        uc.reg_write(UC_ARM_REG_PC, struct.unpack_from('<I', image, equiv.APP - 0x08000000 + 4)[0])
        self.end = None

    def busy_check(self, uc_):
        # busy-wait time base: stop exactly at the TICK_MMIO-th peripheral access (not at the end of
        # an instruction slice), so two images that make the same accesses get the tick at the same
        # point even when their poll loops take different instruction counts per iteration
        if not self.in_irq and self.mmio_since_tick >= TICK_MMIO:
            self.tick_due = True
            uc_.emu_stop()

    def irq(self, handler):
        uc = self.uc
        if uc.reg_read(UC_ARM_REG_PRIMASK) & 1:
            return False
        saved = [uc.reg_read(r) for r in REGS]
        uc.reg_write(UC_ARM_REG_SP, (saved[13] - 32) & ~7)     # room for the hardware frame
        uc.reg_write(UC_ARM_REG_LR, equiv.RET_MAGIC | 1)
        self.trace.append(('irq', handler, 0, 0))
        self.in_irq = True
        uc.emu_start(self.syms[handler] | 1, equiv.RET_MAGIC, count=200000)
        self.in_irq = False
        for r, v in zip(REGS, saved):
            if r == UC_ARM_REG_PC:
                v |= 1
            uc.reg_write(r, v)
        if handler == TICK_IRQS[0]:
            self.ticks += 1
        return True

    def run(self, ticks, max_slices=None):
        max_slices = max_slices or 20 * ticks + 1000
        uc = self.uc
        err = self.syms['Error_Handler'] & ~1
        done = 0
        try:
            while self.ticks < ticks and done < max_slices:
                self.mmio_in_chunk = 0
                self.tick_due = False
                pc = uc.reg_read(UC_ARM_REG_PC) | 1
                uc.emu_start(pc, err, count=CHUNK)
                done += 1
                if uc.reg_read(UC_ARM_REG_PC) & ~1 == err:
                    # a HAL call failed on the random hardware: log it and carry on as if
                    # Error_Handler had returned, so the rest of init still gets exercised
                    self.trace.append(('err', uc.reg_read(UC_ARM_REG_LR), 0, 0))
                    uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
                    continue
                if self.tick_due or self.mmio_since_tick >= TICK_MMIO:
                    self.mmio_since_tick = 0
                    for h in TICK_IRQS:
                        if h in TIM_IRQ:
                            tim, htim, every = TIM_IRQ[h]
                            if self.ticks % every or int.from_bytes(uc.mem_read(htim, 4), 'little') != tim:
                                continue                      # not this tick / not initialised yet
                            for off in (0x10, 0x0C):          # SR.UIF, DIER.UIE
                                v = int.from_bytes(uc.mem_read(tim + off, 4), 'little') | 1
                                uc.mem_write(tim + off, v.to_bytes(4, 'little'))
                        self.irq(h)
        except UcError as ex:
            self.end = 'fault %s' % ex
        return self


def fmt(t):
    if t[0] == 'irq':
        return 'irq ' + t[1]
    if t[0] == 'err':
        return 'Error_Handler from %08x' % t[1]
    return '%s %08x/%d=%x' % t


def where(m, syms):
    pc = m.uc.reg_read(UC_ARM_REG_PC) & ~1
    best = max(((v & ~1, k) for k, v in syms.items() if (v & ~1) <= pc and equiv.APP <= v < 0x08010000
                and not k.startswith('L_')), default=(0, '?'))
    return '%s+0x%x' % (best[1], pc - best[0])


def build(cmd):
    subprocess.check_call(cmd, shell=True, cwd=equiv.ROOT, stdout=subprocess.DEVNULL)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('build', nargs='?', default='build/full')
    ap.add_argument('--ticks', type=int, default=3000, help='SysTick interrupts to simulate (1 per ms)')
    ap.add_argument('--seeds', type=int, default=3)
    ap.add_argument('--csrc', help='C files to link (default: all of src/*.c)')
    ap.add_argument('--idr-a', type=lambda x: int(x, 0), default=0x0001, help='GPIOA IDR (PA0 = 0x0001 button released; PA11 = 0x0800 charger)')
    ap.add_argument('--idr-b', type=lambda x: int(x, 0), default=0x0000, help='GPIOB IDR')
    ap.add_argument('--idr-f', type=lambda x: int(x, 0), default=0x0000, help='GPIOF IDR')
    ap.add_argument('--ignore', default='', help='comma-separated peripheral addresses to leave out of the comparison, '
                    'e.g. a register that stock code fills from uninitialised stack')
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    os.chdir(equiv.ROOT)
    build('make --no-print-directory BASELINE=1 BUILD=build/baseline build/baseline/app.bin')
    csrc = ' CSRC="%s"' % a.csrc if a.csrc else ''
    build('make --no-print-directory%s BUILD=%s %s/app.bin' % (csrc, a.build, a.build))
    ia, ib = equiv.load_image('build/baseline'), equiv.load_image(a.build)
    sa, sb = equiv.symbols('build/baseline/app.elf'), equiv.symbols(a.build + '/app.elf')
    idr = {'a': a.idr_a, 'b': a.idr_b, 'f': a.idr_f}
    ok = True
    for s in range(a.seeds):
        A = Machine(ia, sa, 777 + s, idr).run(a.ticks)
        B = Machine(ib, sb, 777 + s, idr).run(a.ticks)
        ign = set(int(x, 0) for x in a.ignore.split(',') if x)
        ta = [('err', 0, 0, 0) if t[0] == 'err' else t for t in A.trace if not (t[0] in 'rw' and t[1] in ign)]
        tb = [('err', 0, 0, 0) if t[0] == 'err' else t for t in B.trace if not (t[0] in 'rw' and t[1] in ign)]
        k = min(len(ta), len(tb))
        d = next((i for i in range(k) if ta[i] != tb[i]), None)
        nw = sum(1 for x in ta[:k] if x[0] == 'w')
        nerr = sum(1 for x in ta[:k] if x[0] == 'err')
        print('seed %d: stock %d events, %d ticks%s, in %s | C %d events, %d ticks%s, in %s' % (
            s, len(ta), A.ticks, (' (' + A.end + ')') if A.end else '', where(A, sa), len(tb), B.ticks,
            (' (' + B.end + ')') if B.end else '', where(B, sb)))
        if d is None and (A.end, where(A, sa) if A.end else '') == (B.end, where(B, sb) if B.end else ''):
            print('   identical over %d events (%d peripheral writes, %d HAL errors skipped)' % (k, nw, nerr))
        else:
            ok = False
            if d is not None:
                print('   first mismatch at event #%d:' % d)
                for i in range(max(0, d - 4), min(k, d + 3)):
                    fa = fmt(ta[i]); fb = fmt(tb[i])
                    print('   %s %6d  %-28s %-28s' % ('>' if i == d else ' ', i, fa, fb))
            else:
                print('   endings differ: %s vs %s' % (A.end, B.end))
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
