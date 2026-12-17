#!/usr/bin/env python3
"""
core_b_cov.py -- directed equivalence for src/mainloop.c (module core_b): the paths random state
cannot run to the end (HAL polling loops, the never-returning superloop, the STOP/wake loop, the
tick dividers and thresholds, the ms delay that needs the tick, the floating-point thresholds).

    $PY tools/core_b_cov.py [scenario ...] [-n 300] [--loops 300] [-v]

Reuses tools/equiv.py (build, emulator, comparison). Code hooks on the entry of the functions in
STUBS (looked up per build by symbol): a stubbed call returns at once with a seeded value and is
logged into the write list as a pseudo-entry (0xFFFF0000 + index, then its arguments; struct /
buffer arguments by content, function-pointer arguments by symbol name), so call order and
arguments are compared too. HAL GPIO, NVIC, memclr, division and the fplib run for real.

Special stubs / hooks:
  * reads of g_delay_ms (0x20000148) count it down by one (the 1 kHz tick), so fn_08009c20 ends.
  * HAL_PWR_EnterSTOPMode models wake-ups: with probability 0.35 the wake EXTI clears g_stop_loop
    (0x200000D4), and the draw input PA2 is re-planted (high = draw at wake).
  * fn_08008868 (UI dispatch, called once per superloop pass) is the main-loop hook: it counts
    passes, plants what the ISRs / UI would produce (idle timer, flags, UI state, backlight state,
    the two 500 Hz task requests, watchdog counters, PA2 / PA7 inputs) and stops after N passes.
  * fn_0800aacc (NOR ID read) plants one of the three known IDs or a random one.
  * NVIC_SystemReset / fn_0800727c (reset) are logged and stop the emulation.
  * Error_Handler is logged and returned from, so HAL error statuses run the error branches.

Scenarios:
  main     app_main: boot + N superloop passes (incl. sleep / wake via fn_0800a02c)
  sleep    fn_0800a02c: de-init, STOP loop with LPTIM / EXTI wakes, re-init, wake-by-draw
  tick     TIM16_IRQHandler with every divider / threshold planted near its edge
  clocks   fn_08007830 / SystemClock_Config_sleep with HAL error statuses
  board    fn_08009528 fn_08007818 fn_08008d6c fn_08007fde fn_08008288 (to the end)
  spi2off  fn_0800ab2c with the stack word stock reads as GPIO Pull planted to 0 (as on device)
  nor      fn_08007c60 with chunked lengths (fn_0800ad18 stubbed)
  coil     fn_08008694 with coil resistances around 0.6 / 3.2 ohm
  batt     fn_08009174 / fn_080091ac with voltages around the 3.5..3.96 V steps
  duty     fn_08009fb0 / fn_08009ee0 with realistic floats / doubles
  delay    fn_08009c20 (ms delay ended by the tick model)
"""
import os, sys, struct, random, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv as E
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                               UC_ARM_REG_LR, UC_ARM_REG_PC)

CFILE = 'src/mainloop.c'
REGS = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)

# name -> argument descriptors: 'v' word, 'b' byte, ('s', n) n bytes at pointer, 'f' code pointer
STUBS = {
    'HAL_Init': [], 'HAL_RCC_OscConfig': [('s', 0x2c)], 'HAL_RCC_ClockConfig': [('s', 0x10), 'v'],
    'HAL_RCCEx_PeriphCLKConfig': [('s', 0x18)], 'HAL_IWDG_Refresh': ['v'], 'HAL_DMA_DeInit': ['v'],
    'HAL_ADC_DeInit': ['v'], 'HAL_SPI_DeInit': ['v'], 'HAL_TIM_PWM_Stop': ['v', 'v'],
    'HAL_TIM_Base_Start_IT': ['v'], 'HAL_TIM_IRQHandler': ['v'], 'HAL_IncTick': [],
    'HAL_ResumeTick': [], 'HAL_SuspendTick': [], 'HAL_PWR_EnterSTOPMode': ['v', 'v'],
    'HAL_TIM_Base_Init': ['v'], 'HAL_TIM_Base_DeInit': ['v'], 'HAL_TIM_PWM_DeInit': ['v'], 'fn_0800482c': [],
    'iwdg_init': [], 'lptim_init': [], 'delay_loop': ['v'], 'exti_sleep_config': [],
    'Error_Handler': [], 'NVIC_SystemReset': [], 'fn_0800727c': [],
    # other modules
    'fn_08000e58': [], 'fn_08000f0c': [], 'fn_08000f74': [], 'fn_08000fd4': [],
    'fn_08001330': ['v', 'f'], 'fn_08001378': ['v', 'f'], 'fn_080013c0': [('s', 8), ('s', 8), 'v'],
    'fn_08001480': [], 'fn_0800148c': [], 'fn_08001498': [], 'fn_080014a4': [], 'fn_080014b0': [],
    'fn_0800154c': [], 'fn_08001580': [], 'fn_080015f8': [], 'fn_08001620': [], 'fn_0800167c': [],
    'fn_080016ac': [], 'fn_08001be0': [], 'fn_08001c14': ['v'], 'fn_08002074': ['b'],
    'fn_080024f0': [], 'fn_0800270c': [], 'fn_08002760': [], 'fn_080027bc': [], 'fn_080027f8': [],
    'fn_08002fbc': [], 'fn_08003218': [], 'fn_08003258': [], 'fn_0800343c': [], 'fn_08003450': [],
    'fn_0800347c': [], 'fn_0800633c': [], 'fn_0800635c': [], 'fn_0800638c': [], 'fn_08006400': [],
    'fn_080065dc': [], 'fn_08006914': [], 'fn_08006ae4': [], 'fn_08006b90': [],
    'fn_08006dac': [], 'fn_080075a8': [], 'fn_080079dc': [], 'fn_08007b8c': [], 'fn_08008230': ['v'],
    'fn_08008868': [], 'fn_080088d4': [], 'fn_08008b50': [], 'fn_08008be8': [], 'fn_08009904': [],
    'fn_0800a354': [], 'fn_0800aaac': [], 'fn_0800aacc': ['v'], 'fn_0800ad18': ['v', 'v', 'v'],
}
STOPPERS = ('NVIC_SystemReset', 'fn_0800727c')
SYMS = {}

# coverage probes: stock addresses (baseline == stock), counted on the baseline emulator
COV = {
    0x0800a59c: 'main_hdr_reset', 0x0800a5c0: 'main_ui0_init', 0x0800a610: 'main_idle_check',
    0x0800a628: 'main_sleep', 0x0800a63a: 'main_sleep_call', 0x0800a66c: 'main_bl_hold',
    0x0800a67e: 'main_chg_idle', 0x0800a08c: 'stop_pass', 0x0800a10a: 'stop_iwdg_err',
    0x0800a116: 'wake', 0x0800a190: 'wake_ui0', 0x0800a1b2: 'wake_pa2_1', 0x0800a1c6: 'wake_pa2_2',
    0x0800a212: 'wake_coil', 0x0800a256: 'wake_coil_lo', 0x0800a284: 'wake_coil_hi',
    0x0800a28c: 'wake_fire', 0x0800a2c0: 'wake_busy',
    0x080089bc: 'tick_500hz', 0x080089ea: 'tick_1khz', 0x08008a44: 'tick_100hz',
    0x08008a72: 'tick_firing', 0x08008a92: 'tick_cutoff', 0x08008aa0: 'tick_use_1000',
    0x08008abe: 'tick_use_686', 0x080088be: 'wdog_main_reset', 0x0800a776: 'wdog_loop_reset',
    0x0800707a: 'puff_6s_cutoff', 0x0800705c: 'puff_low_reset', 0x0800708c: 'puff_not_state4',
    0x080074b8: 'pa_fall', 0x08007482: 'pa_edge', 0x080074fe: 'pa_5edges',
    0x0800a428: 'bl_1', 0x0800a444: 'bl_2_end', 0x0800a44c: 'bl_3', 0x0800a46e: 'bl_4_end',
    0x0800a48c: 'bl_5_end', 0x0800a49a: 'bl_6',
    0x08008702: 'coil_lo', 0x08008730: 'coil_hi', 0x08008736: 'coil_ok', 0x0800876a: 'coil_fault',
    0x080091c2: 'batt5', 0x080091de: 'batt4', 0x080091fa: 'batt3', 0x08009216: 'batt2',
    0x08009232: 'batt1', 0x0800924e: 'batt0',
    0x08009fc8: 'duty_full', 0x0800a01c: 'duty_clip',
    0x080078c6: 'osc_err', 0x080078ea: 'clk_err', 0x08007902: 'pclk_err',
    0x080087e6: 'sleep_clk_err', 0x08008826: 'sleep_osc_err',
    0x08009e78: 'pa7_low', 0x08009ec6: 'pa7_release',
    0x080098c0: 'toggle_on', 0x080098cc: 'toggle_off',
}

GPIOA_IDR = 0x50000010
F = lambda x: struct.unpack('<I', struct.pack('<f', x))[0]
D = lambda x: struct.unpack('<Q', struct.pack('<d', x))[0]


def u32(uc, a):
    return struct.unpack('<I', uc.mem_read(a, 4))[0]


def w32(uc, a, v):
    uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))


def w16(uc, a, v):
    uc.mem_write(a, struct.pack('<H', v & 0xFFFF))


def w8(uc, a, v):
    uc.mem_write(a, bytes([v & 0xFF]))


def coil(r):
    return F(r.choice([0.3, 0.6, 0.6000001, 0.59, 0.8, 1.2, 1.5, 2.0, 3.19, 3.2, 3.21, 5.0,
                       r.uniform(0.2, 4.0)]))


def volts(r):
    return F(r.choice([3.0, 3.49, 3.5, 3.51, 3.62, 3.621, 3.65, 3.7, 3.74, 3.75, 3.84, 3.85, 3.96, 3.959,
                       4.1, 4.2, r.uniform(3.0, 4.3)]))


def set_pin(uc, mask, high):
    a = u32(uc, GPIOA_IDR)
    w32(uc, GPIOA_IDR, (a | mask) if high else (a & ~mask))


class StubEmu(E.Emu):
    def __init__(self, image):
        super().__init__(image)
        self.srng = random.Random(0)
        self.syms = SYMS[image]
        self.rev = {v & ~1: k for k, v in self.syms.items() if E.APP <= v < 0x08010000}
        self.loops, self.max_loops = 0, 0
        self.cov = {}
        self._plant = None
        self.uc.hook_add(UC_HOOK_MEM_READ, self._delay_tick, begin=0x20000148, end=0x2000014B)
        if self.syms.get('fn_0800a518', 0) & ~1 == 0x0800a518:          # baseline image
            for addr, label in COV.items():
                self.uc.hook_add(UC_HOOK_CODE, self._probe(label), begin=addr, end=addr)
        for i, (name, desc) in enumerate(STUBS.items()):
            if name in self.syms:
                a = self.syms[name] & ~1
                self.uc.hook_add(UC_HOOK_CODE, self._stub(i, name, desc), begin=a, end=a)

    def _delay_tick(self, uc, acc, addr, size, value, _):
        if addr == 0x20000148 and size == 4:
            v = u32(uc, 0x20000148)
            if v:
                w32(uc, 0x20000148, v - 1 if v < 5000 else 0)

    def _probe(self, label):
        def cb(uc, addr, size, _):
            self.cov[label] = self.cov.get(label, 0) + 1
        return cb

    def _log(self, i, size, v):
        self.wlog.append((0xFFFF0000 + i, size, v))

    def _stub(self, i, name, desc):
        def cb(uc, addr, size, _):
            self._log(i, 0, 0)
            for k, d in enumerate(desc):
                v = uc.reg_read(REGS[k])
                if d == 'b':
                    self._log(i, 1, v & 0xFF)
                elif d == 'v':
                    self._log(i, 4, v)
                elif d == 'f':
                    self._log(i, 2, hash(self.rev.get(v & ~1, '?%x' % v)) & 0xFFFFFFFF)
                else:
                    blob = bytes(uc.mem_read(v, d[1]))
                    for o in range(0, d[1], 4):
                        self._log(i, 4, struct.unpack('<I', blob[o:o + 4].ljust(4, b'\0'))[0])
            if name in STOPPERS:
                self.reset = True
                uc.emu_stop()
                return
            r = self.srng
            ret = 0
            if name.startswith('HAL_') and name not in ('HAL_PWR_EnterSTOPMode',):
                ret = 0 if r.random() < 0.93 else r.choice([1, 2, 3])
            elif name in ('HAL_TIM_Base_Init', 'HAL_TIM_Base_DeInit', 'HAL_TIM_PWM_DeInit'):
                ret = 0 if r.random() < 0.9 else 1
            if name == 'HAL_PWR_EnterSTOPMode':
                set_pin(uc, 0x04, r.random() < 0.5)            # PA2 draw at wake
                if r.random() < 0.35:
                    w8(uc, 0x200000D4, 0)                       # wake EXTI callback
            elif name == 'fn_08008868':
                self.loops += 1
                self.plant_loop(uc, r)
                if self.loops >= self.max_loops:
                    uc.emu_stop()
                    return
            elif name == 'fn_0800343c':
                ret = r.choice([0, 0, 0, 1])
            elif name == 'fn_080013c0':
                ret = 0 if r.random() < 0.9 else 1
            elif name == 'fn_0800167c':
                ret = r.choice([0, 3, 5, 6, 100, r.getrandbits(32)])
            elif name == 'fn_08003450':
                ret = r.getrandbits(16)
            elif name == 'fn_08006400':
                ret = volts(r)
            elif name in ('fn_08006b90', 'fn_08006dac'):
                ret = coil(r)
            elif name == 'fn_0800aacc':
                ids = [(0x33, 0x30, 0x23), (0x33, 0x30, 0x25), (0x83, 0x76, 0x0F),
                       (0x33, 0x30, 0x24), (0x83, 0x30, 0x0F), (0x33, 0x76, 0x23),
                       tuple(r.getrandbits(8) for _ in range(3))]
                for k, b in enumerate(r.choice(ids)):
                    w8(uc, 0x20000155 + k, b)
            uc.reg_write(UC_ARM_REG_R0, ret)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        return cb

    @staticmethod
    def plant_loop(uc, r):
        """what the tick, the EXTIs and the UI code would have changed since the last pass"""
        if r.random() < 0.5:
            w8(uc, 0x200000F9, r.choice([0, 0, 0, 1]))
        if r.random() < 0.4:
            w16(uc, 0x20000200, r.choice([0, 699, 700, 701, 702, 0xFFFA, r.getrandbits(16)]))
        if r.random() < 0.3:
            dd = uc.mem_read(0x200000DD, 1)[0]
            w8(uc, 0x200000DD, (dd | 0x08) if r.random() < 0.3 else (dd & ~0x08))
        if r.random() < 0.3:
            w8(uc, 0x200000D6, r.choice([0, 0, 4, 4, 1, 2, 3, 0x0B, 0x0C]))
        if r.random() < 0.3:
            w8(uc, 0x200001C0, r.choice([0, 2, 2, 1, 4]))
        if r.random() < 0.4:
            w8(uc, 0x20000106, r.choice([0, 1, 1, 2]))
        if r.random() < 0.4:
            w8(uc, 0x200000DB, r.getrandbits(8))
        if r.random() < 0.3:
            w8(uc, 0x200000D9, r.getrandbits(8))
        if r.random() < 0.004:
            w32(uc, 0x20000134, r.choice([29999, 30000, 30001]))
        if r.random() < 0.3:
            w8(uc, 0x20000228, r.choice([0, 1, 2]))
            w8(uc, 0x20000229, r.choice([0, 1]))
            w16(uc, 0x20000230, r.choice([0, 799, 800, 801, 2000]))
        if r.random() < 0.3:
            w8(uc, 0x200000D8, r.getrandbits(8))
        if r.random() < 0.3:
            set_pin(uc, 0x80, r.random() < 0.5)                 # PA7
            w8(uc, 0x2000016A, r.choice([0, 1, 2, 3, 4]))
            w16(uc, 0x2000016C, r.choice([0, 5, 6, 59999, 60000]))
            w16(uc, 0x2000016E, r.choice([0, 2, 3, 59999, 60000]))
        if r.random() < 0.3:
            set_pin(uc, 0x04, r.random() < 0.5)                 # PA2

    def run(self, seed, entry, args, limit, bias, plant=None, max_loops=10**9):
        self.srng = random.Random(seed * 7 + 3)
        self.loops, self.max_loops = 0, max_loops
        self.reset = False
        self._plant = plant
        uc = self.uc
        orig = uc.mem_write
        last = E.Emu.BLOCKS[-1]

        def mem_write(addr, data):
            orig(addr, data)
            if addr == last and len(data) == 0x400:      # last write of the random fill
                for a_, v_ in E.HANDLE_FIXUPS.items():
                    orig(a_, struct.pack('<I', v_))
                if self._plant:
                    self._plant(uc, random.Random(seed ^ 0x3C3C))
        uc.mem_write = mem_write
        try:
            res = E.Emu.run(self, seed, entry, args, limit, bias)
            if self.reset:
                res.end = 'reset'               # stopped at NVIC_SystemReset / fn_0800727c
            return res
        finally:
            uc.mem_write = orig


# ---- planters ----------------------------------------------------------------------------------
def plant_main(uc, r):
    StubEmu.plant_loop(uc, r)
    w8(uc, 0x200000D4, 1)
    w32(uc, 0x20000134, 0)


def plant_sleep(uc, r):
    StubEmu.plant_loop(uc, r)
    w8(uc, 0x200000D6, r.choice([0, 0, 0, 1, 4]))
    w8(uc, 0x200000D8, r.getrandbits(8) & r.choice([0xFF, 0xE5, 0xE5, 0x00]))
    w8(uc, 0x200000D9, r.getrandbits(8) & r.choice([0xFF, 0xEF, 0xEF]))
    set_pin(uc, 0x04, r.random() < 0.6)


def plant_tick(uc, r):
    w8(uc, 0x20000139, r.choice([0, 2, 3, 4, 255, r.getrandbits(8)]))
    w8(uc, 0x20000138, r.choice([0, 1, 1, 2, 255]))
    w8(uc, 0x2000013A, r.choice([8, 9, 9, 10, 255, r.getrandbits(8)]))
    w16(uc, 0x2000013C, r.choice([0, 0xFFF9, 0xFFFA, 0xFFFB]))
    w16(uc, 0x20000200, r.choice([0, 0xFFF9, 0xFFFA, 0xFFFB, 700]))
    w16(uc, 0x200001FA, r.choice([999, 1000, 1001, 0xFFF9, 0xFFFA, 0xFFFB, r.getrandbits(16)]))
    w8(uc, 0x200000D8, r.getrandbits(8) | (0x20 if r.random() < 0.6 else 0))
    w8(uc, 0x20000228, r.choice([0, 0, 1, 2]))
    w16(uc, 0x20000130, r.choice([0, 499, 500, 501, 0xFFFF]))
    w8(uc, 0x200000D9, r.getrandbits(8))
    w8(uc, 0x200000F9, r.choice([0, 0, 1]))
    w8(uc, 0x200000D6, r.choice([4, 4, 0, 2]))
    w8(uc, 0x200000DD, r.getrandbits(8))
    w16(uc, 0x20000160, r.choice([0, 1, 2, 3, 0xFFFF]))
    w16(uc, 0x20000162, r.choice([0, 5999, 6000, 6001, 0xFFFF]))
    set_pin(uc, 0x04, r.random() < 0.5)
    for a_ in (0x200000EA, 0x200000EC):
        w16(uc, a_, r.choice([0, 1, 2, 3, 0xFFFF]))
    w16(uc, 0x200000EE, r.choice([0, 0, 1, 4, 5, 6, 0xFFFF]))
    w16(uc, 0x200000F0, r.choice([0, 999, 1000, 1001, 0xFFFF]))
    w8(uc, 0x200001C0, r.choice([0, 1, 2, 3, 4, 5, 6, 7, 255]))
    w16(uc, 0x2000021A, r.choice([0, 1, 4001]))
    w16(uc, 0x200001C4, r.choice([0, 1, 199, 200, 201]))
    w32(uc, 0x20000148, r.choice([0, 1, 2, 0xFFFFFFFF]))
    w16(uc, 0x20000152, r.choice([0, 0xFFF9, 0xFFFA]))
    w16(uc, 0x20000244, r.choice([0, 0xFFF9, 0xFFFA]))
    w16(uc, 0x20000246, r.choice([0, 499, 500, 501, 0xFFF9, 0xFFFA]))


def plant_wdog(uc, r):
    w8(uc, 0x200000D9, r.getrandbits(8))
    w32(uc, 0x20000134, r.choice([0, 29999, 30000, 30001, 0xFFFFFFFF]))
    w16(uc, 0x20000130, r.choice([0, 499, 500, 501, 0xFFFF]))


def plant_stack0(uc, r):
    uc.mem_write(0x20001C00, b'\0' * 0x300)          # stack below SP0: the slot fn_08006888 zeroes


def plant_coil(uc, r):
    w8(uc, 0x200000D8, r.choice([0, 0, 0x08, 0x10, 0x18, r.getrandbits(8)]))


def plant_batt(uc, r):
    w32(uc, 0x20000214, volts(r))


def plant_delay(uc, r):
    pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-n', type=int, default=300)
    ap.add_argument('--loops', type=int, default=300, help='main-loop passes per trial')
    ap.add_argument('--limit', type=int, default=8_000_000)
    ap.add_argument('--seed', type=int, default=11)
    ap.add_argument('-v', action='store_true')
    ap.add_argument('scen', nargs='*')
    a = ap.parse_args()

    da, db = E.build(CFILE)
    sa, sb = E.symbols(da + '/app.elf'), E.symbols(db + '/app.elf')
    ia, ib = E.load_image(da), E.load_image(db)
    SYMS[ia], SYMS[ib] = sa, sb
    ea, eb = StubEmu(ia), StubEmu(ib)
    rev_a = {v & ~1: k for k, v in sa.items() if E.APP <= v < 0x08010000}
    rev_b = {v & ~1: k for k, v in sb.items() if E.APP <= v < 0x08010000}

    def ram_diff(A, B):
        if A.ram == B.ram:
            return None
        for off in range(0, len(A.ram), 4):
            x, y = A.ram[off:off + 4], B.ram[off:off + 4]
            if x != y:
                va, vb = struct.unpack('<I', x)[0], struct.unpack('<I', y)[0]
                if not E.same_symbol(va, vb, sa, rev_b, rev_a):
                    return 'RAM %08x: %08x vs %08x' % (0x20000000 + off, va, vb)
        return None

    def log_diff(A, B):
        wa, wb = list(A.wlog), list(B.wlog)
        for i in range(min(len(wa), len(wb))):        # code addresses of the same function
            (xa, na, va), (xb, nb, vb) = wa[i], wb[i]
            if xa == xb and na == nb and va != vb and rev_a.get(va & ~1) is not None and \
                    rev_a.get(va & ~1) == rev_b.get(vb & ~1):
                wb[i] = wa[i]
        if wa != wb:
            k = next((i for i in range(min(len(wa), len(wb))) if wa[i] != wb[i]), min(len(wa), len(wb)))
            return 'MMIO write #%d: %s vs %s (of %d/%d)' % (
                k, ('%08x/%d=%x' % wa[k]) if k < len(wa) else '-',
                ('%08x/%d=%x' % wb[k]) if k < len(wb) else '-', len(wa), len(wb))
        ra, rb = A.rlog, B.rlog
        if ra != rb:
            k = next((i for i in range(min(len(ra), len(rb))) if ra[i] != rb[i]), min(len(ra), len(rb)))
            return 'MMIO read #%d: %s vs %s (of %d/%d)' % (
                k, ('%08x/%d' % ra[k]) if k < len(ra) else '-',
                ('%08x/%d' % rb[k]) if k < len(rb) else '-', len(ra), len(rb))
        return None

    rnd = lambda r: []
    dblarr = 0x20001200

    def duty_args(r):
        return [volts(r) if r.random() < 0.7 else F(r.uniform(0, 5))]

    def ee_args(r):
        n = r.choice([3, 4, 5, 6, 8, 10])
        return [dblarr, r.choice([0, 1, 2]), n]

    def plant_ee(uc, r):
        for k in range(10):
            uc.mem_write(dblarr + 8 * k, struct.pack('<d', r.choice(
                [r.uniform(-5, 5), r.uniform(0.5, 4), 0.0, -0.0, 1.5, 1e-310, 1e300])))

    SCEN = {
        'main':    [('fn_0800a518', plant_main, dict(max_loops=a.loops), ('limit', 'reset'), rnd)],
        'sleep':   [('fn_0800a02c', plant_sleep, {}, ('return',), rnd)],
        'wdog':    [(f, plant_wdog, {}, ('return', 'reset'), rnd) for f in ('fn_0800a758', 'fn_080088a4')],
        'tick':    [('TIM16_IRQHandler', plant_tick, {}, ('return', 'reset'), rnd)],
        'clocks':  [(f, None, {}, ('return',), rnd) for f in ('fn_08007830', 'SystemClock_Config_sleep')],
        'board':   [(f, None, {}, ('return',), rnd) for f in (
                       'fn_08009528', 'fn_08007818', 'fn_08008d6c', 'fn_08007fde', 'fn_08008288')],
        'spi2off': [('fn_0800ab2c', plant_stack0, {}, ('return',), rnd)],
        'nor':     [('fn_08007c60', None, {}, ('return', 'limit'),
                     lambda r: [0x20001200 + r.randrange(0, 64), r.getrandbits(24),
                                r.choice([0, 1, 12, 0xFFFE, 0xFFFF, 0x10000, 0x1FFFE, 0x1FFFF,
                                          0x2FFFD, 0x30000, r.getrandbits(18)])])],
        'coil':    [('fn_08008694', plant_coil, {}, ('return',), rnd)],
        'batt':    [('fn_08009174', plant_batt, {}, ('return',), rnd),
                    ('fn_080091ac', plant_batt, {}, ('return',), rnd)],
        'duty':    [('fn_08009fb0', None, {}, ('return',), duty_args),
                    ('fn_08009ee0', plant_ee, {}, ('return',), ee_args)],
        'delay':   [('fn_08009c20', plant_delay, {}, ('return',),
                     lambda r: [r.choice([0, 1, 10, 100, 200, r.getrandbits(10)])])],
    }
    scens = a.scen or list(SCEN)
    bad_total = 0
    for sc in scens:
        for f, plant, kw, okends, argf in SCEN[sc]:
            fails, ends, first, loops = 0, {}, None, 0
            ea.cov = {}
            n = a.n if sc != 'main' else max(1, a.n // 3)
            for t in range(n):
                seed = a.seed * 1000003 + t
                bias = t % 4 != 3
                args = argf(random.Random(seed))
                A = ea.run(seed, sa[f], args, a.limit, bias, plant=plant, **kw)
                B = eb.run(seed, sb[f], args, a.limit, bias, plant=plant, **kw)
                loops += ea.loops
                ends[A.end.split(':')[0]] = ends.get(A.end.split(':')[0], 0) + 1
                why = []
                if A.end != B.end:
                    why.append('end %s vs %s' % (A.end, B.end))
                if A.end.split(':')[0] not in okends:
                    why.append('unexpected ending %s' % A.end)
                d = log_diff(A, B)
                if d:
                    why.append(d)
                d = ram_diff(A, B)
                if d:
                    why.append(d)
                if A.end == 'return' and B.end == 'return' and A.r0 != B.r0 and \
                        f in ('fn_08009fb0', 'fn_08009ee0'):
                    why.append('r0 %08x vs %08x' % (A.r0, B.r0))
                if ea.loops != eb.loops:
                    why.append('loops %d vs %d' % (ea.loops, eb.loops))
                if why:
                    fails += 1
                    if first is None:
                        first = (t, seed, why)
                    if a.v:
                        print('   trial %d: %s' % (t, ' | '.join(why)))
            extra = ('   loops/trial %.0f' % (loops / n)) if sc == 'main' else ''
            print('%-8s %-26s %s %d/%d trials differ   endings %s%s' % (
                sc, f, 'OK  ' if not fails else 'FAIL', fails, n,
                ' '.join('%s=%d' % kv for kv in sorted(ends.items())), extra))
            if first:
                print('   first: trial %d (seed %d): %s' % (first[0], first[1], ' | '.join(first[2])))
            if ea.cov:
                print('   coverage: ' + ' '.join('%s=%d' % kv for kv in sorted(ea.cov.items())))
            bad_total += fails > 0
    sys.exit(1 if bad_total else 0)


if __name__ == '__main__':
    main()
