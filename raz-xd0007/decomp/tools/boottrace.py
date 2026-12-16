#!/usr/bin/env python3
"""
boottrace.py -- whole-image check: boot the stock-equivalent build and the C build from
Reset_Handler in the emulator and compare their peripheral access traces.

    V=a python3 tools/boottrace.py [--ticks N] [--seeds K] [--csrc "src/a.c src/b.c"]

The environment is made deterministic in "firmware terms", so that two images that behave the
same see exactly the same world even though they execute different instructions:
  * every peripheral read returns the next value of a seeded pseudo-random sequence (biased
    towards 0/1/0xFF... so ready-flag polling loops terminate), identical for both images as
    long as they read the same registers in the same order;
  * the time base is emulated: LPTIM_TIM6_IRQHandler (TIM6 STS.UDITF forced on) is injected
    (registers saved and restored around it) whenever the main loop reads its run flag
    (0x2000007C, once per pass), whenever a busy-wait reads the timeout counter 0x20000058, or
    after every TICK_MMIO peripheral accesses -- only once the TIM6 init function has run.
    Injection points are therefore tied to firmware events, not instruction counts.
  * GPIO input data registers (PID) return a fixed value you can choose (--idr-a/--idr-b/--idr-c),
    e.g. to hold the draw sensor (PA0) high.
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
GPIO_IDR = {0x40010810: 'a', 0x40010C10: 'b', 0x40011010: 'c'}
EVENT_READS = (0x2000007C, 0x20000058, 0x200000B8)  # main-loop pass flag; busy-wait timeout counter; delay_ms counter
TICK_IRQ = 'LPTIM_TIM6_IRQHandler'
TIM6 = 0x40001000
TIM6_INIT = ('tick_timer_base_init', 'tim6_tick_init')     # first existing name is used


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

        def on_w(uc_, acc, addr, size, value, _):
            self.trace.append(('w', addr, size, value & ((1 << (8 * size)) - 1)))
            self.mmio_since_tick += 1; self.mmio_in_chunk += 1

        for lo, hi in equiv.MMIO:
            uc.hook_add(UC_HOOK_MEM_READ, on_r, begin=lo, end=hi - 1)
            uc.hook_add(UC_HOOK_MEM_WRITE, on_w, begin=lo, end=hi - 1)
        uc.hook_add(UC_HOOK_MEM_WRITE, on_w, begin=equiv.FLASH[0], end=equiv.FLASH[1] - 1)

        # virtual time: a tick is due when the main loop finds no pending events (it would
        # sleep/spin until the next SysTick) or whenever something samples uwTick (HAL_Delay,
        # HAL timeouts). Both are firmware-level events, identical in equivalent images.
        self.in_irq = False
        self.tick_due = False
        self.timer_on = False
        # emu_stop() inside a read hook re-executes the load on resume: let that one retry through
        self.skip_pc = None
        def on_events(uc_, acc, addr, size, value, _):
            if not self.in_irq and self.timer_on:
                pc = uc_.reg_read(UC_ARM_REG_PC)
                if pc == self.skip_pc:
                    self.skip_pc = None
                    return
                self.skip_pc = pc
                self.tick_due = True
                uc_.emu_stop()
        for ea in EVENT_READS:
            uc.hook_add(UC_HOOK_MEM_READ, on_events, begin=ea, end=ea + 1)
        def on_tinit(uc_, addr, size, _):
            self.timer_on = True
        ti = next(n for n in TIM6_INIT if n in syms)
        uc.hook_add(UC_HOOK_CODE, on_tinit, begin=syms[ti] & ~1, end=syms[ti] & ~1)
        uc.reg_write(UC_ARM_REG_SP, struct.unpack_from('<I', image, equiv.APP - 0x08000000)[0])
        uc.reg_write(UC_ARM_REG_PC, struct.unpack_from('<I', image, equiv.APP - 0x08000000 + 4)[0])
        self.end = None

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
        self.ticks += 1
        return True

    def run(self, ticks, max_slices=None):
        max_slices = max_slices or 20 * ticks + 1000
        uc = self.uc
        done = 0
        last_pc = None
        try:
            while self.ticks < ticks and done < max_slices:
                self.mmio_in_chunk = 0
                self.tick_due = False
                pc = uc.reg_read(UC_ARM_REG_PC) | 1
                uc.emu_start(pc, equiv.RET_MAGIC, count=CHUNK)
                done += 1
                npc = uc.reg_read(UC_ARM_REG_PC) & ~1
                if self.mmio_in_chunk == 0 and not self.tick_due and npc == last_pc and not self.timer_on:
                    self.end = 'stuck'
                    break
                last_pc = npc
                if self.timer_on and (self.tick_due or self.mmio_since_tick >= TICK_MMIO or self.mmio_in_chunk == 0):
                    self.mmio_since_tick = 0
                    v = int.from_bytes(uc.mem_read(TIM6 + 0x10, 4), 'little') | 1     # STS.UDITF
                    uc.mem_write(TIM6 + 0x10, v.to_bytes(4, 'little'))
                    v = int.from_bytes(uc.mem_read(TIM6 + 0x0C, 4), 'little') | 1     # DINTEN.UIEN
                    uc.mem_write(TIM6 + 0x0C, v.to_bytes(4, 'little'))
                    self.irq(TICK_IRQ)
        except UcError as ex:
            self.end = 'fault %s' % ex
        return self


def fmt(t):
    if t[0] == 'irq':
        return 'irq ' + t[1]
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
    ap.add_argument('--build', default=None, help='build dir for the C image (default build/<V>/full)')
    ap.add_argument('--ticks', type=int, default=3000, help='TIM6 interrupts to simulate')
    ap.add_argument('--seeds', type=int, default=3)
    ap.add_argument('--csrc', help='C files to link (default: all of src/*.c)')
    ap.add_argument('--idr-a', type=lambda x: int(x, 0), default=0x0000, help='GPIOA PID (PA0 = 0x0001 draw sensor)')
    ap.add_argument('--idr-b', type=lambda x: int(x, 0), default=0x0004, help='GPIOB PID (PB2 pulled up)')
    ap.add_argument('--idr-c', type=lambda x: int(x, 0), default=0x0000, help='GPIOC PID')
    ap.add_argument('--ignore', default='', help='comma-separated peripheral addresses to leave out of the comparison, '
                    'e.g. a register that stock code fills from uninitialised stack')
    ap.add_argument('--mask', default='', help='comma-separated ADDR:BITS, bits of a register value left out of the '
                    'comparison (stale-stack fields), e.g. 0x40000400:0xF800')
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    os.chdir(equiv.ROOT)
    V = equiv.VNAME
    base = 'build/%s/baseline' % V
    a.build = a.build or 'build/%s/full' % V
    build('make --no-print-directory V=%s BASELINE=1 BUILD=%s %s/app.bin' % (V, base, base))
    csrc = ' CSRC="%s"' % a.csrc if a.csrc else ''
    build('make --no-print-directory V=%s%s BUILD=%s %s/app.bin' % (V, csrc, a.build, a.build))
    ia, ib = equiv.load_image(base), equiv.load_image(a.build)
    sa, sb = equiv.symbols(base + '/app.elf'), equiv.symbols(a.build + '/app.elf')
    idr = {'a': a.idr_a, 'b': a.idr_b, 'c': a.idr_c}
    ok = True
    for s in range(a.seeds):
        A = Machine(ia, sa, 777 + s, idr).run(a.ticks)
        B = Machine(ib, sb, 777 + s, idr).run(a.ticks)
        ign = set(int(x, 0) for x in a.ignore.split(',') if x)
        msk = dict((int(x.split(':')[0], 0), int(x.split(':')[1], 0)) for x in a.mask.split(',') if x)
        def keep(tr):
            return [(t[0], t[1], t[2], t[3] & ~msk[t[1]]) if t[0] in 'rw' and t[1] in msk else t
                    for t in tr if not (t[0] in 'rw' and t[1] in ign)]
        ta, tb = keep(A.trace), keep(B.trace)
        k = min(len(ta), len(tb))
        d = next((i for i in range(k) if ta[i] != tb[i]), None)
        nw = sum(1 for x in ta[:k] if x[0] == 'w')
        print('seed %d: stock %d events, %d ticks%s, in %s | C %d events, %d ticks%s, in %s' % (
            s, len(ta), A.ticks, (' (' + A.end + ')') if A.end else '', where(A, sa), len(tb), B.ticks,
            (' (' + B.end + ')') if B.end else '', where(B, sb)))
        if d is None and (A.end, where(A, sa) if A.end else '') == (B.end, where(B, sb) if B.end else ''):
            print('   identical over %d events (%d peripheral writes)' % (k, nw))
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
