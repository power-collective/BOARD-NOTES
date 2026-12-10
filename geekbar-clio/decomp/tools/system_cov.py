#!/usr/bin/env python3
"""
system_cov.py -- directed equivalence for src/system.c: the functions that random state cannot
run to the end (HAL polling loops, the never-returning superloop, the STOP/wake loop).

    $PY tools/system_cov.py [-n 300] [-v]

Reuses tools/equiv.py (build, emulator, comparison) and adds code hooks on the entry of the
functions in STUBS (looked up per build by symbol). A stubbed call returns at once with a seeded
status (mostly HAL_OK) and is logged into the write list as a pseudo-entry (0xFFFF0000 + index,
then its arguments; struct arguments by content), so call order and arguments are compared too.

Special stubs:
  * HAL_PWR_EnterSTOPMode models the wake-up: with probability 1/2 it "returns into" one of the
    three EXTI handlers (PC = handler, LR unchanged), so the handler's side effects (SF_IN_STOP
    off, flags, HAL_GPIO_EXTI_IRQHandler's EXTI->PR write, uart_rearm_rx) are part of the trace;
    otherwise it just returns (an LPTIM wake), and the loop goes round again (PA11 decides).
  * fn_080028c4 (last call of every main-loop iteration) counts iterations, plants the events
    the ISRs would produce (TF_TICK, WF_KICK, UI state, intro flag, pod present / pod silence,
    charger flag, battery samples) from the seeded RNG, and stops the emulation after N loops.
  * battery_read returns a seeded millivolt value (2000..4400) so the keep/discard rule and the
    8-sample average are exercised.
  * app_main, when main() is the function under test, logs its call and stops the emulation
    (GCC infers that app_main never returns and drops main's epilogue, as it may).
  * Error_Handler ('b .' in stock) is logged and returned from, so the ~3-5 % seeded HAL error
    statuses exercise the error branches without ending the trial at the instruction limit.
  * batt_sample_task (not this module) waits for the TIM16 ISR to count 200 ticks; stubbed.

Four directed scenarios, each compared on: ending, MMIO writes + pseudo-entries, MMIO read
addresses, and the whole real SRAM afterwards (words that hold the address of the same function
in each build count as equal; code moves when functions are replaced):
  init      main() -> vector copy, VTOR, app_main (stubbed)
  mainloop  app_main() with handles valid, warm-restore record planted in half the trials,
            stopped after N loop iterations (RAM compared at that common point)
  stop      enter_stop() with handles valid: the de-init sequence, the STOP loop with EXTI/LPTIM
            wakes, the re-init and the post-wake state
  tick      HAL_TIM_PeriodElapsedCallback(htim16) with the counters planted at their thresholds
            (49/50/51, 199/200/201, 64999/65000, ...), which the biased random fill never hits
  clocks    clocks_init / SystemClock_Config / clock_to_hsi to the end
"""
import os, sys, struct, random, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv as E
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_LR, UC_ARM_REG_PC

# name -> argument description: 'v' = plain value, 'b' = byte value, ('s', n) = pointer to an
# n-byte struct (logged by content, since stack addresses differ between the builds)
STUBS = {
    # HAL functions that poll a status flag with a HAL_GetTick timeout (never advances here)
    'HAL_RCC_OscConfig': [('s', 0x2c)], 'HAL_RCC_ClockConfig': [('s', 0x10), 'v'],
    'HAL_RCCEx_PeriphCLKConfig': [('s', 0x18)], 'HAL_IWDG_Init': ['v'],
    'HAL_ADC_DeInit': ['v'], 'HAL_DMA_DeInit': ['v'], 'HAL_SPI_DeInit': ['v'],
    'HAL_UART_DeInit': ['v'], 'HAL_TIM_Base_DeInit': ['v'],
    'HAL_PWR_EnterSTOPMode': ['v', 'b'],
    # application callees that poll (flash, SPI, DMA) or are not this module's business
    'adc_init': [], 'lcd_init': [], 'nvm_write': [],
    'button_task': [], 'ui_housekeeping': [], 'session_task': [], 'pod_power_task': [],
    'ui_home': [], 'ui_state1': [], 'ui_state2': [], 'ui_state4_boot': [], 'ui_state7': [],
    'ui_battery_screen': [], 'fn_08001bb4': [], 'fn_080028c4': [], 'battery_read': [],
    'batt_sample_task': [],   # spins until the TIM16 ISR has counted 200 ticks (g_boot_ticks)
    'Error_Handler': [],      # 'b .' in stock; logged and returned so a HAL error status does not end the trial
    'app_main': [],           # only when main() is under test: logged, then the emulation stops
}
WAKE_HANDLERS = ['EXTI0_1_IRQHandler', 'EXTI2_3_IRQHandler', 'EXTI4_15_IRQHandler']
SYMS = {}          # image bytes -> symbol table

# coverage probes: stock addresses (the baseline image is byte-identical to stock) of the
# interesting branches, counted on the baseline emulator and printed per scenario
COV = {
    0x08008dcc: 'warm_restore', 0x08008dfa: 'cold_boot', 0x08008f2e: 'batt_average',
    0x08008f9a: 'pod_timeout', 0x08008ffc: 'pod_timeout_nochg', 0x0800900c: 'pod_timeout_chg',
    0x08008e88: 'tasks_run', 0x08008eae: 'ui4', 0x08008eb4: 'ui0', 0x08008eba: 'ui1',
    0x08008ec0: 'ui8', 0x08008ec6: 'ui7', 0x08008ecc: 'ui2', 0x08009052: 'loop_end',
    0x08007d4c: 'stop_entered', 0x08007d56: 'pa11_low_exit', 0x08007e02: 'woke_by_exti',
    0x08007e24: 'woke_not_exti', 0x08007e12: 'screen_500', 0x08007e1c: 'screen_30000',
    0x08007e32: 'ram07d4_3', 0x08007e3a: 'ram07d4_0', 0x08007de0: 'pod_rec_clear',
    0x08005e14: 'exti23_armed', 0x08005dec: 'pa3_both_edges', 0x08005df2: 'pa3_rising',
    0x0800239c: 'EXTI0_1', 0x080023d8: 'EXTI2_3', 0x08002428: 'EXTI4_15',
    0x08007a92: 'osc_err', 0x08007ab6: 'clk_err', 0x08007ace: 'pclk_err',
    0x08007b0e: 'hsi_clk_err', 0x08007b4e: 'hsi_osc_err',
    0x0800544a: 'startup_done', 0x080054ac: 'boot_ticks_inc', 0x080054c6: 'intro_ticks_inc',
    0x080054d2: 'intro_ticks_clr', 0x080054e6: 'hold_ticks_clr', 0x080054f2: 'nobatt_inc',
    0x080055a6: 'wdg_kick', 0x080055c8: 'pa0_low', 0x080055d6: 'btn_low_inc', 0x080055e2: 'pa0_high',
    0x080055fe: 'flag4_inc',
}


def u32(uc, a):
    return struct.unpack('<I', uc.mem_read(a, 4))[0]


def w32(uc, a, v):
    uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))


def w8(uc, a, v):
    uc.mem_write(a, bytes([v & 0xFF]))


class StubEmu(E.Emu):
    def __init__(self, image):
        super().__init__(image)
        self.srng = random.Random(0)
        self.syms = SYMS[image]
        self.loops = 0
        self.max_loops = 0
        self.stub_app_main = False
        self.hooks = {}
        self.cov = {}
        if self.is_baseline(image):
            for addr, label in COV.items():
                self.uc.hook_add(UC_HOOK_CODE, self._probe(label), begin=addr, end=addr)
        for i, (name, desc) in enumerate(STUBS.items()):
            if name in self.syms:
                a = self.syms[name] & ~1
                self.hooks[name] = self.uc.hook_add(UC_HOOK_CODE, self._stub(i, name, desc), begin=a, end=a)

    @staticmethod
    def is_baseline(image):
        return SYMS[image].get('main') == 0x0800020C or SYMS[image].get('main') == 0x0800020D

    def _probe(self, label):
        def cb(uc, addr, size, _):
            self.cov[label] = self.cov.get(label, 0) + 1
        return cb

    def _log(self, i, size, v):
        self.wlog.append((0xFFFF0000 + i, size, v))

    def _stub(self, i, name, desc):
        def cb(uc, addr, size, _):
            if name == 'app_main':
                if not self.stub_app_main:
                    return
                self._log(i, 0, 0)
                uc.emu_stop()           # stock main() never gets past this call either
                return
            self._log(i, 0, 0)
            for k, d in enumerate(desc):
                v = uc.reg_read((UC_ARM_REG_R0, UC_ARM_REG_R1)[k])
                if d == 'b':
                    self._log(i, 1, v & 0xFF)
                elif d == 'v':
                    self._log(i, 4, v)
                else:
                    blob = bytes(uc.mem_read(v, d[1]))
                    for o in range(0, d[1], 4):
                        self._log(i, 4, struct.unpack('<I', blob[o:o + 4])[0])
            ret = 0
            if name == 'HAL_PWR_EnterSTOPMode':
                if self.srng.random() < 0.5:
                    h = self.srng.choice(WAKE_HANDLERS)
                    uc.reg_write(UC_ARM_REG_PC, self.syms[h] | 1)       # "return into" the wake ISR
                    return
            elif name == 'battery_read':
                ret = self.srng.choice([0, 1000, 2399, 2400, 2401, 3000, 3700, 4200, 4400,
                                        self.srng.randrange(2000, 4500)])
            elif name == 'fn_080028c4':
                self.loops += 1
                r = self.srng
                if r.random() < 0.7:
                    w32(uc, 0x20000198, u32(uc, 0x20000198) | 0x01)     # TF_TICK: battery sample due
                if r.random() < 0.5:
                    w32(uc, 0x200001AC, u32(uc, 0x200001AC) | 0x04)     # WF_KICK
                if r.random() < 0.2:
                    w32(uc, 0x200001D4, u32(uc, 0x200001D4) ^ 0x04)     # MF_INTRO toggles
                if r.random() < 0.3:
                    w8(uc, 0x20000324, r.choice([0, 1, 2, 3, 4, 5, 6, 7, 8, 9, r.getrandbits(8)]))
                if r.random() < 0.3:
                    w32(uc, 0x200001CC, u32(uc, 0x200001CC) ^ 0x02)     # pod present toggles
                if r.random() < 0.3:
                    uc.mem_write(0x200000CA, struct.pack('<H', r.choice([0, 1, 58, 59, 60, 61, 100])))
                if r.random() < 0.3:
                    w8(uc, 0x200001E5, r.choice([0, 0, 1, 2]))            # charger flag
                if r.random() < 0.2:
                    w8(uc, 0x20000368, r.choice([0, 1, 2, 3]))
                if self.loops >= self.max_loops:
                    uc.emu_stop()
                    return
            elif name in ('HAL_RCC_OscConfig', 'HAL_RCC_ClockConfig', 'HAL_RCCEx_PeriphCLKConfig',
                          'HAL_IWDG_Init'):
                ret = 0 if self.srng.random() < 0.97 else self.srng.choice([1, 2, 3])
            else:
                ret = 0 if self.srng.random() < 0.95 else self.srng.choice([1, 2, 3])
            uc.reg_write(UC_ARM_REG_R0, ret)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        return cb

    def run(self, seed, entry, args, limit, bias, plant=None, max_loops=10**9, stub_app_main=False):
        """like Emu.run, but with a planting hook applied after the random fill"""
        self.srng = random.Random(seed * 7 + 3)
        self.loops = 0
        self.max_loops = max_loops
        self.stub_app_main = stub_app_main
        self._plant = plant
        return super().run(seed, entry, args, limit, bias)


# planting: equiv.Emu.run fills RAM then (90 %) applies HANDLE_FIXUPS; we always want valid
# handles plus scenario state, so wrap mem_write of the RAM block
_orig_run = E.Emu.run


def planted_run(self, seed, entry, args, limit, bias):
    uc = self.uc
    orig_mem_write = uc.mem_write
    state = {'ram_done': False}

    def mem_write(addr, data):
        orig_mem_write(addr, data)
        if addr == 0x20000000 and len(data) == 0x4000 and not state['ram_done']:
            state['ram_done'] = True
            for a_, v_ in E.HANDLE_FIXUPS.items():
                orig_mem_write(a_, struct.pack('<I', v_))
            for a_, v_ in EXTRA_FIXUPS.items():
                orig_mem_write(a_, struct.pack('<I', v_))
            if self._plant:
                self._plant(uc, random.Random(seed ^ 0x3C3C))
    uc.mem_write = mem_write
    try:
        return _orig_run(self, seed, entry, args, limit, bias)
    finally:
        uc.mem_write = orig_mem_write


E.Emu.run = planted_run

EXTRA_FIXUPS = {
    0x200012C0: 0x40020008,   # hdma_adc_msp_ -> DMA1_Channel1
    0x200012FC: 0x40020000,   # .DmaBaseAddress
    0x200015C8: 0x4002001C,   # hdma_spi_b_ -> DMA1_Channel2
    0x20001604: 0x40020000,
    0x2000160C: 0x40020030,   # hdma_spi_a_ -> DMA1_Channel3
    0x20001648: 0x40020000,
    0x20001578: 0x40003800,   # hspi2 -> SPI2
    0x200015B8: 0x2000160C,   # hspi2.hdmatx
    0x200015BC: 0x200015C8,   # hspi2.hdmarx
}


def plant_mainloop(uc, r):
    if r.random() < 0.5:                       # warm-restore record present
        w32(uc, 0x200010B0 + 0x20, 0x55AA55AA)
        w32(uc, 0x200010B0 + 0x3C, 0x12345678)
    if r.random() < 0.5:                       # RCC_CSR.IWDGRSTF (reset_cause_capture copies it)
        w32(uc, 0x40021020, u32(uc, 0x40021020) | (1 << 29))
    else:
        w32(uc, 0x40021020, u32(uc, 0x40021020) & ~(1 << 29))
    uc.mem_write(0x2000034C, struct.pack('<H', r.choice([0, 1, 50, 99, 100, 101, 255, 0xFFFF])))
    w8(uc, 0x2000038B, r.choice([0, 0, 3, 7, 8, 9, 200]))


def plant_stop(uc, r):
    w32(uc, 0x200001B0, r.getrandbits(32))
    w8(uc, 0x200001E3, r.choice([0, 5, 10, 11, 12, 255]))
    w8(uc, 0x200001E5, r.choice([0, 0, 1, 5]))
    w8(uc, 0x20000704 + 8, r.choice([0x80, 0x80, 0, 1]))
    # PA11 (charger status, read in the STOP loop and after it): mostly high = no charger
    idr = u32(uc, 0x50000010)
    w32(uc, 0x50000010, (idr | 0x800) if r.random() < 0.7 else (idr & ~0x800))


def plant_tick(uc, r):
    # the tick callback's thresholds: 50 (startup), 200 (boot settle), 65000 (button saturation),
    # the g_wdg_div >= 1 test, the g_batt_mv16 == 0 and g_hold_src == 0 tests, PA0 level
    uc.mem_write(0x200001C6, struct.pack('<H', r.choice([0, 48, 49, 50, 51, 52, 0xFFFF, r.getrandbits(16)])))
    uc.mem_write(0x200007A6, struct.pack('<H', r.choice([0, 198, 199, 200, 201, 0xFFFF, r.getrandbits(16)])))
    w32(uc, 0x200002AC, r.choice([0, 64998, 64999, 65000, 65001, 0xFFFFFFFF, r.getrandbits(32)]))
    w8(uc, 0x20000390, r.choice([0, 0, 1, 2, 254, 255]))
    uc.mem_write(0x2000036C, struct.pack('<H', r.choice([0, 0, 1, 3700, r.getrandbits(16)])))
    w8(uc, 0x2000035C, r.choice([0, 0, 1, 5]))
    w32(uc, 0x200001B0, r.getrandbits(32))
    w32(uc, 0x200001D4, r.getrandbits(32))
    w32(uc, 0x20000198, r.getrandbits(32))
    idr = u32(uc, 0x50000010)
    w32(uc, 0x50000010, (idr | 1) if r.random() < 0.5 else (idr & ~1))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-n', type=int, default=300)
    ap.add_argument('--loops', type=int, default=300, help='main-loop iterations per trial')
    ap.add_argument('--limit', type=int, default=4_000_000)
    ap.add_argument('--seed', type=int, default=11)
    ap.add_argument('-v', action='store_true')
    ap.add_argument('scen', nargs='*')
    a = ap.parse_args()

    da, db = E.build('src/system.c')
    sa, sb = E.symbols(da + '/app.elf'), E.symbols(db + '/app.elf')
    ia, ib = E.load_image(da), E.load_image(db)
    SYMS[ia], SYMS[ib] = sa, sb
    ea, eb = StubEmu(ia), StubEmu(ib)
    rev_a = {v & ~1: k for k, v in sa.items() if E.APP <= v < 0x08010000}
    rev_b = {v & ~1: k for k, v in sb.items() if E.APP <= v < 0x08010000}

    def ram_same(A, B):
        if A.ram == B.ram:
            return None
        for off in range(0, len(A.ram), 4):
            x, y = A.ram[off:off + 4], B.ram[off:off + 4]
            if x != y:
                va, vb = struct.unpack('<I', x)[0], struct.unpack('<I', y)[0]
                if not E.same_symbol(va, vb, sa, rev_b, rev_a):
                    return 'RAM %08x: %08x vs %08x' % (0x20000000 + off, va, vb)
        return None

    def logs_same(A, B):
        wa, wb = A.wlog, B.wlog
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

    # scenario -> (function, plant, run kwargs, acceptable endings, arguments)
    SCEN = {
        'init':     ('main', None, dict(stub_app_main=True), ('limit',), []),
        'mainloop': ('app_main', plant_mainloop, dict(max_loops=a.loops), ('limit',), []),
        'stop':     ('enter_stop', plant_stop, {}, ('return',), []),
        'tick':     ('HAL_TIM_PeriodElapsedCallback', plant_tick, {}, ('return',), [0x20000960]),
        'clocks_init':        ('clocks_init', None, {}, ('return',), []),
        'SystemClock_Config': ('SystemClock_Config', None, {}, ('return',), []),
        'clock_to_hsi':       ('clock_to_hsi', None, {}, ('return',), []),
    }
    scens = a.scen or list(SCEN)
    bad_total = 0
    for sc in scens:
        f, plant, kw, okends, args = SCEN[sc]
        fails, ends, first, loops = 0, {}, None, 0
        ea.cov = {}
        for t in range(a.n):
            seed = a.seed * 1000003 + t
            bias = t % 4 != 3
            A = ea.run(seed, sa[f], args, a.limit, bias, plant=plant, **kw)
            B = eb.run(seed, sb[f], args, a.limit, bias, plant=plant, **kw)
            loops += ea.loops
            ends[A.end.split(':')[0]] = ends.get(A.end.split(':')[0], 0) + 1
            why = []
            if A.end != B.end:
                why.append('end %s vs %s' % (A.end, B.end))
            if A.end.split(':')[0] not in okends:
                why.append('unexpected ending %s' % A.end)
            if f == 'main' and A.end == 'return' and B.end == 'return' and A.r0 != B.r0:
                why.append('r0 %08x vs %08x' % (A.r0, B.r0))
            d = logs_same(A, B)
            if d:
                why.append(d)
            d = ram_same(A, B)
            if d:
                why.append(d)
            if ea.loops != eb.loops:
                why.append('loops %d vs %d' % (ea.loops, eb.loops))
            if why:
                fails += 1
                if first is None:
                    first = (t, seed, why)
                if a.v:
                    print('   trial %d: %s' % (t, ' | '.join(why)))
        extra = ('   loops/trial %.0f' % (loops / a.n)) if sc == 'mainloop' else ''
        print('%-20s %-28s %s %d/%d trials differ   endings %s%s' % (
            sc, f, 'OK  ' if not fails else 'FAIL', fails, a.n,
            ' '.join('%s=%d' % kv for kv in sorted(ends.items())), extra))
        if first:
            print('   first: trial %d (seed %d): %s' % (first[0], first[1], ' | '.join(first[2])))
        if ea.cov:
            print('   coverage: ' + ' '.join('%s=%d' % kv for kv in sorted(ea.cov.items())))
        bad_total += fails > 0
    sys.exit(1 if bad_total else 0)


if __name__ == '__main__':
    main()
