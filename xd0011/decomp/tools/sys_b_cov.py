#!/usr/bin/env python3
"""
sys_b_cov.py -- directed harness for src/mainloop.c (module sys_b; complements tools/equiv.py).

    V=m1 $PY tools/sys_b_cov.py [fn ...] [-n 2000] [-v] [--seed S]

Random state cannot reach most of this module: main() hangs in wait_ms(500) (no tick ISR) and
never returns, the sleep path hangs in WFI / clock polling, the coil and battery checks need
float readings next to their double thresholds (0.6 / 3.2 ohm, 3.46..4.12 V), the counters
(button 2 / 3 / 500 / 5000 / 60000, charger 30, charge display 450 / 500 / 100 / 200, juice blink
50, watchdogs 500 / 30000, fire accumulator 800) need values at their limits, and the LCD ID read
needs a PB5 bit stream that spells 33 30 25.

This harness reuses equiv.py's builds / emulator / comparison and adds, per trial:
  * planted scenarios (RAM near every threshold, GPIO PID bits, float readings),
  * stubs (code hooks on entry, looked up per build by symbol) for other modules' functions and
    polling library calls: the stub logs a pseudo-write (0xFFFF0000+i, args...) so call order
    and arguments are compared, and returns a seeded value (float near the coil limits, juice
    level, PB5 ID bit, busy flag, ...). GPIO_InitPeripheral is stubbed too and logs its whole struct
    (nothing masked: stale-stack fields are planted with the pinned values by tools/stale_plant.py).
    The 15 UI screen handlers (ui_screen_table) are stubbed by address.
  * a "world" model (stubs on the main-loop callees fnm1_08007900 / fnm1_08001424) that moves
    the idle counter, PB1 (charger), screen, lock byte and heater flag, so the sleep branch runs;
    after a seeded number of passes it ends main as if returning, so the final SRAM is compared.
  * STOP entry (PWR_EnterSTOPMode) modelled as a wake with PA3 (MIC) high or low.
Under this harness args_sys_b.py's KNOWN list is empty (SYS_B_COV=1).
"""
import sys, os, random, struct, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
import stale_plant
from equiv import R, fill, RET_MAGIC, SP0, RAM_CMP
from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import *

FUNCS = ['fnm1_08006ca0', 'fnm1_08006904', 'fnm1_08004e84', 'fnm1_08005bb0', 'fnm1_08005954', 'fnm1_08005930',
         'fnm1_08006354', 'fnm1_08006eb4', 'fnm1_08005228', 'fnm1_08007618', 'fnm1_0800417c', 'fnm1_08004628',
         'fnm1_08004684', 'fnm1_0800472c', 'fnm1_0800506c', 'fnm1_08006e14', 'fnm1_0800715c', 'fnm1_08005374',
         'fnm1_08006c48', 'fnm1_080061a8', 'fnm1_080075f0', 'wdt_check_loop_stall', 'wdt_check_tick_stall',
         'fnm1_08005b84', 'fnm1_080053b0', 'meas_sample4', 'fnm1_0800470c', 'ui_ms_counter_tick']

# stub name -> (number of logged argument registers, return kind)
STUBS = {
    # heavy init / other modules
    'fnm1_08005e80': (0, 0), 'fnm1_080056b4': (0, 0), 'pwm_init': (0, 0), 'fnm1_0800324c': (0, 0),
    'adc_start': (0, 0), 'flash_spi_init': (0, 0), 'lcd_spi_init': (0, 0), 'fnm1_08002a00': (0, 0),
    'fnm1_08000f64': (0, 0), 'fnm1_08002f8c': (0, 0), 'fnm1_08003e74': (0, 0), 'flash_read': (3, 'usage'),
    'fnm1_080023a8': (0, 0), 'fnm1_08004c20': (0, 0), 'fnm1_08002224': (0, 0), 'fnm1_080013c0': (0, 0),
    'PWR_EnterSTOPMode': (1, 'stop'), 'clock_config': (2, 0), 'fnm1_08001570': (0, 0),
    'lcd_power_state_reset': (0, 0), 'batt_update_empty_flag': (0, 0), 'fnm1_08001544': (0, 0),
    'fnm1_080015dc': (0, 0), 'fnm1_08006228': (0, 0), 'fnm1_080013f4': (0, 0), 'fnm1_08001400': (0, 0),
    'fnm1_08003750': (0, 'ohm'), 'fnm1_080038bc': (0, 'ohm'), 'filter_trimmed_mean_u32': (2, 'samples'),
    'fnm1_08000eb8': (0, 0), 'fnm1_080036b0': (0, 0), 'fnm1_08003a6c': (0, 0), 'fnm1_08001418': (0, 0),
    'fnm1_08001424': (0, 'world'), 'fnm1_08007900': (0, 'world'), 'heater_is_busy': (0, 'bool'),
    'fnm1_08001338': (1, 0), 'fnm1_08001e04': (1, 0), 'fnm1_0800369c': (0, 0), 'chg_enable': (0, 0),
    'fnm1_080020ac': (1, 0), 'fnm1_08001664': (0, 'lvl'), 'fnm1_0800515c': (0, 0), 'fnm1_08001ff0': (1, 0),
    'lcd_draw_xflash': (4, 'draw'), 'fnm1_080065c4': (4, 'draw'), 'fnm1_080013cc': (0, 0),
    'spi2_xfer': (1, 0), 'xflash_dma_setup': (3, 0), 'flash_dma_read_end': (0, 0), 'fnm1_08002edc': (0, 'busy'),
    'fnm1_08001df0': (1, 0), 'fnm1_08002e90': (2, 'idbit'), 'fnm1_08003c4c': (0, 'reset'),
    # own functions that only wait (tested directly by equiv.py)
    'wait_ms': (1, 0), 'delay_loop': (1, 0),
    # struct-logging stub
    'GPIO_InitPeripheral': (2, 'gpio'),
}
NOSTUB_WHEN_TESTED = {'delay_loop', 'wait_ms'}
SYMS = {}
DIRS = {}
OHMS = [0.5, 0.59999996, 0.6, 0.60000002, 0.65, 1.0, 1.8, 3.1999998, 3.2, 3.21, 5.0, float('nan'), -1.0]


def f32(x): return struct.unpack('<I', struct.pack('<f', x))[0]
def w32(uc, a, v): uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))
def w16(uc, a, v): uc.mem_write(a, struct.pack('<H', v & 0xFFFF))
def w8(uc, a, v):  uc.mem_write(a, bytes([v & 0xFF]))
def r32(uc, a):    return struct.unpack('<I', uc.mem_read(a, 4))[0]


def near(r, lim, span=3):
    return r.choice([lim - 1, lim, lim + 1, r.randrange(max(0, lim - span), lim + span + 1), 0, 0xFFFA,
                     r.getrandbits(16)])


def volts(r):
    """battery voltage float next to one of the thresholds"""
    t = r.choice([3.46, 3.52, 3.62, 3.72, 3.78, 3.86, 3.96, 4.12, 3.5, 3.7, 3.9, 4.2, 3.0])
    v = r.choice([t, t * (1 - 1e-7), t * (1 + 1e-7), t - 0.003, t + 0.004, r.uniform(3.3, 4.3)])
    if r.random() < 0.03:
        v = float('nan')
    return f32(v)


def plant(uc, r, name):
    """scenario per function under test (applied after the random fill)"""
    if r.random() < 0.6:   # GPIOA PID: PA3 MIC (bit3), PA7 button (bit7, active low); GPIOB PB1 CHRG
        w32(uc, 0x40010810, r.choice([0, 8, 0x80, 0x88, r.getrandbits(32)]))
        w32(uc, 0x40010C10, r.choice([0, 2, 0xFFFFFFFD, 0xFFFFFFFF]))
    if r.random() < 0.7:
        w8(uc, 0x200000CD, r.choice([0, 0, 0, 1, r.getrandbits(8)]))
    if r.random() < 0.8:
        w8(uc, 0x20000006, r.choice([0, 0, 1, 2, 3, 4, 8, 9, 10, 11, 14, 15, r.getrandbits(8)]))
    if r.random() < 0.8:
        w32(uc, 0x2000012C, volts(r))
    if r.random() < 0.7:
        w8(uc, 0x20000110, r.choice([0, 1, 2, 5, 6, 6, 7, r.getrandbits(8)]))
    w8(uc, 0x20000140, r.choice([0, 1, 0, 2]))
    if name == 'fnm1_08007618':
        w16(uc, 0x200000E0, r.choice([0, 1, 2, 3, 499, 500, 501, 4999, 5000, 5001, 59999, 60000, 0xFFFF]))
        w16(uc, 0x200000E2, r.choice([0, 1, 2, 3, 59999, 60000, 0xFFFF]))
        w8(uc, 0x200000DE, r.choice([0, 1, 2, 3, 4, 5, r.getrandbits(8)]))
    if name in ('fnm1_08005954', 'fnm1_08005930'):
        w8(uc, 0x200000DB, r.choice([1, 1, 1, 0, 2]))
        w8(uc, 0x200000DA, r.choice([1, 0, 2]))
        w8(uc, 0x2000010D, r.choice([0, 1, 50, 99, 100, 101, r.getrandbits(8)]))
    if name == 'fnm1_08006354':
        w8(uc, 0x20000012, r.choice([0, 5, 6, 7, 0x80, 0xFF]))
    if name == 'fnm1_08006eb4':
        w16(uc, 0x20000014, r.choice([448, 449, 450, 0xFFFF, r.getrandbits(16)]))
        w16(uc, 0x20000016, r.choice([499, 500, 501, r.getrandbits(16)]))
        w16(uc, 0x2000000C, r.choice([99, 100, 101, 199, 200, 201, r.getrandbits(16)]))
        w8(uc, 0x20000011, r.choice([0, 1, 2]))
        w8(uc, 0x20000012, r.choice([0, 5, 6, 7]))
    if name == 'fnm1_08005228':
        w8(uc, 0x2000002D, r.choice([0, 1, 2]))
        w16(uc, 0x2000002E, r.choice([29, 30, 31, r.getrandbits(16)]))
        w8(uc, 0x2000010D, r.choice([0, 10, 11, 20, 21, 30, 31, 40, 41, 50, 51, 60, 61, 70, 71, 80, 81, 90, 91,
                                     100, 101, 0xFF]))
        w8(uc, 0x200000DE, r.choice([0, 1, 2]))
    if name == 'fnm1_0800417c':
        w8(uc, 0x2000001A, r.getrandbits(8) | (4 if r.random() < 0.8 else 0))
        w8(uc, 0x20000112, r.choice([0, 1, 2, 3, 5, 0xFF]))
        w16(uc, 0x20000032, r.choice([49, 50, 51, r.getrandbits(16)]))
        if r.random() < 0.5:
            w32(uc, 0x20000138, r32(uc, 0x20000134))
    if name in ('fnm1_08004e84', 'fnm1_08006904', 'fnm1_08006ca0'):
        w8(uc, 0x20000019, r.choice([0, 0, 0, 2, 8, 0x10, 0x20, r.getrandbits(8)]))
        w8(uc, 0x2000001A, r.choice([0, 0, 0x10, 2, r.getrandbits(8)]))
    if name == 'fnm1_08006904' and r.random() < 0.7:       # draw-to-wake path
        w8(uc, 0x20000006, r.choice([0, 0, 0, 1, 4]))
        w8(uc, 0x20000019, r.choice([0, 0, 0, 2, 8, 0x10]))
        w8(uc, 0x2000001A, r.choice([0, 0, 0x10]))
    if name == 'fnm1_08006ca0':
        w16(uc, 0x2000011A, r.choice([0, 500, 501, 1000]))
    if name == 'fnm1_080061a8':
        w16(uc, 0x20000148, r.choice([799, 800, 801, 0xFFFF, r.getrandbits(16)]))
        w8(uc, 0x20000141, r.choice([0, 1, 2]))
        w8(uc, 0x20000140, r.choice([0, 1, 2]))
    if name == 'fnm1_080075f0':
        w32(uc, 0x20000120, r.choice([0x5A54F, 0x5A550, 0x5A551, r.getrandbits(32)]))
    if name == 'wdt_check_loop_stall':
        w16(uc, 0x20000050, r.choice([499, 500, 501, 0, r.getrandbits(16)]))
    if name == 'wdt_check_tick_stall':
        w32(uc, 0x20000054, r.choice([29999, 30000, 30001, 0, r.getrandbits(32)]))
    if name in ('fnm1_08005374',):
        w8(uc, 0x20000019, r.getrandbits(8) | (0x80 if r.random() < 0.8 else 0))
        w8(uc, 0x20000006, r.choice(list(range(16)) + [0xFF]))
    if name in ('fnm1_08006c48',):
        w16(uc, 0x20000008, r.choice([1, 1, 0, 2]))
        w8(uc, 0x20000006, r.choice(list(range(16)) + [0xFF]))
    if name == 'fnm1_080053b0':
        w8(uc, 0x200000DE, r.choice([0, 1, 2]))
    if name == 'fnm1_0800470c':
        w8(uc, 0x2000001A, r.getrandbits(8))
    if name == 'ui_ms_counter_tick':
        w16(uc, 0x2000006A, r.choice([0xFFF9, 0xFFFA, 0xFFFB, 0]))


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
        # UI screen handlers (table of 15 code pointers)
        tbl = self.syms['ui_screen_table'] - 0x08000000
        for k in range(15):
            a = struct.unpack_from('<I', image, tbl + 4 * k)[0] & ~1
            self.uc.hook_add(UC_HOOK_CODE, self._stub(0x80 + k, 'screen%d' % k, 0, 0), begin=a, end=a)

    def _world(self, uc):
        rr = self.srng
        if rr.random() < 0.3:
            w16(uc, 0x2000011A, rr.choice([0, 499, 500, 501, 1000]))
        if rr.random() < 0.3:
            w32(uc, 0x40010C10, rr.choice([0, 2]))
        if rr.random() < 0.2:
            w8(uc, 0x20000006, rr.choice([0, 0, 4, 1, 2]))
        if rr.random() < 0.1:
            w8(uc, 0x200000CD, rr.choice([0, 0, 1]))
        if rr.random() < 0.2:
            w8(uc, 0x20000062, rr.choice([0, 1]))
        if rr.random() < 0.2:
            w8(uc, 0x2000001B, rr.getrandbits(8))
        if rr.random() < 0.2:
            w8(uc, 0x2000001A, rr.getrandbits(8))
        if rr.random() < 0.2:
            w8(uc, 0x20000019, rr.getrandbits(8))
        if rr.random() < 0.2:
            w16(uc, 0x20000008, rr.choice([0, 1]))
        if rr.random() < 0.2:
            w8(uc, 0x200000DA, rr.choice([0, 1]))
            w8(uc, 0x200000DB, rr.choice([0, 1]))
        if rr.random() < 0.5:
            w32(uc, 0x20000054, rr.choice([0] * 19 + [29999]))

    def _stub(self, i, nm, na, kind):
        def cb(uc, addr, size, _):
            if self.testing == nm:
                return
            regs = [uc.reg_read(x) for x in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
            self.wlog.append((0xFFFF0000 + i, 0, 0))
            if kind == 'gpio':
                pin, mode, pull, speed, cur, alt = struct.unpack('<6I', uc.mem_read(regs[1], 24))
                for v in (regs[0], pin, mode, pull, speed, cur, alt):
                    self.wlog.append((0xFFFF0000 + i, 4, v))
            elif kind == 'samples':
                for v in struct.unpack('<4I', uc.mem_read(regs[0], 16)) + (regs[1],):
                    self.wlog.append((0xFFFF0000 + i, 4, v))
            elif kind == 'draw':
                sp = uc.reg_read(UC_ARM_REG_SP)
                for v in regs[:4] + [r32(uc, sp)]:
                    self.wlog.append((0xFFFF0000 + i, 4, v))
            else:
                for k in range(na):
                    v = regs[k]
                    if self.testing == 'fnm1_08006ca0' and SP0 - 0x400 <= v < SP0:
                        v = 0x57AC0000      # stack buffer: main's gcc frame (8 bytes) vs ARMCC's (none)
                    self.wlog.append((0xFFFF0000 + i, 4, v))
            ret = self.srng.getrandbits(32)
            if kind == 'ohm':
                ret = f32(self.srng.choice(OHMS))
            elif kind == 'bool':
                ret = self.srng.choice([0, 0, 1])
            elif kind == 'busy':
                ret = 1 if self.srng.random() < 0.3 else 0
            elif kind == 'lvl':
                ret = self.srng.choice([0, 1, 2, 3, 4, 5])
            elif kind == 'idbit':
                ret = self._idbit()
            elif kind == 'usage':
                b = bytes(self.srng.getrandbits(8) for _ in range(4)) + bytes([self.srng.choice([0xBB, 0xBB, 0xBA, 0])])
                uc.mem_write(regs[0], b[:max(0, min(regs[2], 5))])
            elif kind == 'stop':
                w8(uc, 0x20000000, self.srng.choice([1, 2, 3]))
                w32(uc, 0x40010810, self.srng.choice([8, 8, 0, 0xFFFFFFFF]))
            elif kind == 'reset':
                uc.reg_write(UC_ARM_REG_R0, 0x5E5E)
                uc.reg_write(UC_ARM_REG_PC, RET_MAGIC | 1)
                return
            elif kind == 'world':
                self._world(uc)
                self.world_calls += 1
                if self.world_calls >= self.world_limit:
                    uc.reg_write(UC_ARM_REG_R0, 0)
                    uc.reg_write(UC_ARM_REG_PC, RET_MAGIC | 1)
                    return
            uc.reg_write(UC_ARM_REG_R0, ret)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        return cb

    def _idbit(self):
        """PB5 bit stream: per 8-bit read, the next byte of the planned ID (MSB first)"""
        if not self.idbits:
            ids = self.srng.choice([[0x33, 0x30, 0x25], [0x33, 0x30, 0x25], [0x33, 0x30, 0x24], [0, 0, 0],
                                    [0xFF, 0xFF, 0xFF], [0x33, 0x31, 0x25]])
            for b in ids:
                self.idbits += [(b >> (7 - k)) & 1 for k in range(8)]
        return self.idbits.pop(0) if self.srng.random() < 0.98 else self.srng.choice([0, 1, 2])

    def run(self, seed, entry, args, limit, bias):
        uc, r = self.uc, R(seed)
        self.testing = self.rev.get(entry & ~1)
        self.srng = random.Random(seed * 7 + 3)
        self.idbits = []
        self.world_calls = 0
        self.world_limit = self.srng.choice([1, 3, 10, 40, 1 << 30])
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
os.environ['SYS_B_COV'] = '1'          # args_sys_b.py: no KNOWN entries under this harness

if __name__ == '__main__':
    argv = sys.argv[1:]
    cfile = 'src/mainloop.c'
    if argv and argv[0].endswith('.c'):
        cfile = argv.pop(0)
    if not any(not a.startswith('-') and not a.isdigit() for a in argv):
        argv = FUNCS + argv
    sys.argv[1:] = [cfile] + argv
    equiv.main()
