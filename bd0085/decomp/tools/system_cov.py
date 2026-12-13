#!/usr/bin/env python3
"""
system_cov.py -- directed equivalence for src/system.c: the paths random state cannot run to the
end (HAL polling loops, the never-returning superloop, the STOP/wake loop, the tick thresholds,
long busy waits).

    $PY tools/system_cov.py [scenario ...] [-n 300] [--loops 300] [-v]

Reuses tools/equiv.py (build, emulator, comparison). Code hooks on the entry of the functions
in STUBS (looked up per build by symbol): a stubbed call returns at once with a seeded status
(mostly HAL_OK) and is logged into the write list as a pseudo-entry (0xFFFF0000 + index, then
its arguments; struct arguments by content), so call order and arguments are compared too.

Special stubs:
  * HAL_PWR_EnterSTOPMode models the wake-up: with probability 1/2 it "returns into" one of the
    three EXTI handlers (PC = handler, LR unchanged), so the handler's side effects (clearing
    SLP_IN_STOP, HAL_GPIO_EXTI_IRQHandler's EXTI->PR writes) are in the trace; otherwise it just
    returns (an LPTIM wake) and the loop stops again. The GPIO inputs (PA5, PF3, PF0) are
    re-planted on every STOP so both the "stop" and the "refuse to stop" branches are hit.
  * The three mode handlers (fn_08005ed0 / fn_080050f0 / fn_08001d6c) are the main-loop hook:
    they count iterations, plant what the ISRs and the mode code would produce (g_flags bits 5
    and 6, g_mode, g_016a, ADC buffer samples for vdd_mv) and stop the emulation after N loops.
  * fn_08006e20 (app_main), only when main() is under test: logged, then the emulation stops.
  * Error_Handler ('b .' in stock) is logged and returned from, so the seeded HAL error statuses
    exercise the error branches.
  * HAL_TIM_PWM_Stop / fn_08004990 (HAL_TIM_PWM_DeInit) are stubbed: the sleep path calls them on
    the never-initialised handle 0x200007A4 (Instance = 0), which the emulator does not map.

Scenarios (compared on ending, MMIO writes + pseudo-entries, MMIO read addresses, whole real
SRAM; words that hold the address of the same function in each build count as equal):
  init       main(): vector copy, VTOR, app_main (stubbed)
  mainloop   app_main() boot + N superloop iterations (RAM compared at that common point)
  stop       fn_0800660c(): de-init, STOP loop with EXTI/LPTIM wakes, re-init, post-wake
  tick       fn_08004c50(htim16) with counters planted at their thresholds
  clocks     SystemClock_Config / SystemClock_Config_sleep / iwdg_init / lptim_init / tim16_init
             / board_init to the end (with error statuses)
  delay      delay_loop(n) for long n (200, 255, 1000, ...) with a large instruction limit
"""
import os, sys, struct, random, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv as E
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_LR, UC_ARM_REG_PC

STUBS = {
    'HAL_RCC_OscConfig': [('s', 0x2c)], 'HAL_RCC_ClockConfig': [('s', 0x10), 'v'],
    'HAL_RCCEx_PeriphCLKConfig': [('s', 0x18)], 'HAL_IWDG_Init': ['v'], 'HAL_LPTIM_Init': ['v'],
    'HAL_ADC_DeInit': ['v'], 'HAL_DMA_DeInit': ['v'], 'HAL_IWDG_Refresh': ['v'],
    'HAL_TIM_PWM_Stop': ['v', 'v'], 'fn_08004990': ['v'],
    'HAL_PWR_EnterSTOPMode': ['v', 'b'],
    # other modules' functions (polling, bit-banging, or not this module's business)
    'fn_08000244': [], 'pls_init': [], 'pls_fill': ['b'], 'fn_08001a10': [], 'fn_080008a0': ['b'],
    'fn_08005ed0': [], 'fn_080050f0': [], 'fn_08001d6c': [],
    'Error_Handler': [],
    'fn_08006e20': [],        # only when main() is under test
}
MODE_HANDLERS = ('fn_08005ed0', 'fn_080050f0', 'fn_08001d6c')
WAKE_HANDLERS = ['EXTI0_1_IRQHandler', 'EXTI2_3_IRQHandler', 'EXTI4_15_IRQHandler']
SYMS = {}

# coverage probes: stock addresses (baseline == stock), counted on the baseline emulator
COV = {
    0x08006f24: 'mode0', 0x08006f2a: 'mode1', 0x08006f30: 'mode2', 0x08006f7e: 'vdd_avg',
    0x08006fb4: 'task_a10', 0x08006fd2: 'iwdg_kick', 0x08006fe8: 'mode0_20ms_task',
    0x080066ba: 'stop_loop', 0x0800674c: 'stop_entered', 0x08006752: 'stop_refused',
    0x0800677c: 'stop_loop_exit', 0x080067c6: 'wake_pa0_pf1_high', 0x0800676c: 'iwdg_err',
    0x08001d14: 'EXTI0_1', 0x08001d30: 'EXTI2_3', 0x08001d50: 'EXTI4_15',
    0x08004c8a: 'tick_20ms', 0x08004cac: 'puff_clear', 0x08004cbc: 'puff_inc', 0x08004cd8: 'e8_count',
    0x0800650a: 'osc_err', 0x0800652e: 'clk_err', 0x08006546: 'pclk_err',
    0x08006586: 'sleep_clk_err', 0x080065c6: 'sleep_osc_err',
}

GPIOA_IDR, GPIOF_IDR = 0x50000010, 0x50001410


def u32(uc, a):
    return struct.unpack('<I', uc.mem_read(a, 4))[0]


def w32(uc, a, v):
    uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))


def w16(uc, a, v):
    uc.mem_write(a, struct.pack('<H', v & 0xFFFF))


def w8(uc, a, v):
    uc.mem_write(a, bytes([v & 0xFF]))


def plant_inputs(uc, r):
    """PA5 (puff, active high), PF3 / PF0 (active low): mostly 'quiet' so STOP is entered"""
    a, f = u32(uc, GPIOA_IDR), u32(uc, GPIOF_IDR)
    quiet = r.random() < 0.7
    a = (a & ~0x20) if (quiet or r.random() < 0.5) else (a | 0x20)
    f = (f | 0x09) if quiet else (f & ~r.choice([0x01, 0x08, 0x09]))
    w32(uc, GPIOA_IDR, a)
    w32(uc, GPIOF_IDR, f)


class StubEmu(E.Emu):
    def __init__(self, image):
        super().__init__(image)
        self.srng = random.Random(0)
        self.syms = SYMS[image]
        self.loops, self.max_loops, self.stub_app_main = 0, 0, False
        self.cov = {}
        self._plant = None
        if self.syms.get('fn_08006e20', 0) & ~1 == 0x08006e20:      # baseline image
            for addr, label in COV.items():
                self.uc.hook_add(UC_HOOK_CODE, self._probe(label), begin=addr, end=addr)
        for i, (name, desc) in enumerate(STUBS.items()):
            if name in self.syms:
                a = self.syms[name] & ~1
                self.uc.hook_add(UC_HOOK_CODE, self._stub(i, name, desc), begin=a, end=a)

    def _probe(self, label):
        def cb(uc, addr, size, _):
            self.cov[label] = self.cov.get(label, 0) + 1
        return cb

    def _log(self, i, size, v):
        self.wlog.append((0xFFFF0000 + i, size, v))

    def _stub(self, i, name, desc):
        def cb(uc, addr, size, _):
            if name == 'fn_08006e20':
                if not self.stub_app_main:
                    return
                self._log(i, 0, 0)
                uc.emu_stop()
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
            r = self.srng
            ret = 0
            if name == 'HAL_PWR_EnterSTOPMode':
                plant_inputs(uc, r)                    # inputs as seen at the next loop pass
                if r.random() < 0.5:
                    uc.reg_write(UC_ARM_REG_PC, self.syms[r.choice(WAKE_HANDLERS)] | 1)
                    return
            elif name in MODE_HANDLERS:
                self.loops += 1
                if r.random() < 0.6:
                    w32(uc, 0x200000CC, u32(uc, 0x200000CC) | 0x20)
                if r.random() < 0.3:
                    w32(uc, 0x200000CC, u32(uc, 0x200000CC) | 0x40)
                if r.random() < 0.2:
                    w8(uc, 0x200000F4, r.choice([0, 0, 1, 2]))
                if r.random() < 0.2:
                    w8(uc, 0x2000016A, r.choice([0, 1, 4, 4, 5]))
                if r.random() < 0.3:                   # new VREFINT samples for vdd_mv
                    for k in range(4):
                        w16(uc, 0x200008A8 + 8 * k, r.choice([1000, 1124, 1200, 1500, 4095, 4096,
                                                              r.randrange(900, 1600)]))
                if self.loops >= self.max_loops:
                    uc.emu_stop()
                    return
            else:
                ret = 0 if r.random() < 0.95 else r.choice([1, 2, 3])
            uc.reg_write(UC_ARM_REG_R0, ret)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        return cb

    def run(self, seed, entry, args, limit, bias, plant=None, max_loops=10**9, stub_app_main=False):
        self.srng = random.Random(seed * 7 + 3)
        self.loops, self.max_loops, self.stub_app_main = 0, max_loops, stub_app_main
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
            return E.Emu.run(self, seed, entry, args, limit, bias)
        finally:
            uc.mem_write = orig


def plant_common(uc, r):
    # the 4-entry VREFINT samples vdd_mv() averages; realistic LiHV values most of the time
    for k in range(4):
        w16(uc, 0x200008A8 + 8 * k, r.choice([1124, 1124, 1085, 1300, 4095, r.randrange(900, 1700)]))
    # config page record is in flash (image), left as stock; RCC_CSR reset flags random
    w32(uc, 0x40021060, r.getrandbits(8) << 24)


def plant_mainloop(uc, r):
    plant_common(uc, r)
    w32(uc, 0x200000CC, r.getrandbits(32) & ~0x60)


def plant_stop(uc, r):
    plant_common(uc, r)
    plant_inputs(uc, r)
    w32(uc, 0x200000E4, r.getrandbits(32))
    w32(uc, 0x200000F0, r.getrandbits(32))
    w32(uc, 0x2000089C, 0x40003000)


def plant_tick(uc, r):
    w8(uc, 0x20000146, r.choice([0, 18, 19, 20, 21, 255, r.getrandbits(8)]))
    w32(uc, 0x2000010C, r.choice([0, 1, 64998, 64999, 65000, 65001, 0xFFFFFFFF, r.getrandbits(32)]))
    w32(uc, 0x200000F8, r.getrandbits(32))
    w32(uc, 0x200000E8, r.getrandbits(32))
    w16(uc, 0x20000110, r.choice([0, 0xFFFF, r.getrandbits(16)]))
    a = u32(uc, GPIOA_IDR)
    w32(uc, GPIOA_IDR, (a | 0x20) if r.random() < 0.5 else (a & ~0x20))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-n', type=int, default=300)
    ap.add_argument('--loops', type=int, default=300, help='main-loop iterations per trial')
    ap.add_argument('--limit', type=int, default=6_000_000)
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

    # scenario -> list of (function, plant, run kwargs, acceptable endings, arg generator)
    rnd = lambda r: []
    SCEN = {
        'init':     [('main', plant_common, dict(stub_app_main=True), ('limit',), rnd)],
        'mainloop': [('fn_08006e20', plant_mainloop, dict(max_loops=a.loops), ('limit',), rnd)],
        'stop':     [('fn_0800660c', plant_stop, {}, ('return',), rnd)],
        'tick':     [('fn_08004c50', plant_tick, {}, ('return',), lambda r: [0x20000764])],
        'clocks':   [(f, plant_common, {}, ('return',), rnd) for f in (
                        'SystemClock_Config', 'SystemClock_Config_sleep', 'iwdg_init',
                        'lptim_init', 'tim16_init', 'board_init')],
        'delay':    [('delay_loop', None, {}, ('return',),
                      lambda r: [r.choice([20, 100, 199, 200, 201, 255, 1000, r.getrandbits(10)])])],
    }
    scens = a.scen or list(SCEN)
    bad_total = 0
    for sc in scens:
        for f, plant, kw, okends, argf in SCEN[sc]:
            fails, ends, first, loops = 0, {}, None, 0
            ea.cov = {}
            n = a.n if sc != 'mainloop' else max(1, a.n // 3)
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
                if ea.loops != eb.loops:
                    why.append('loops %d vs %d' % (ea.loops, eb.loops))
                if why:
                    fails += 1
                    if first is None:
                        first = (t, seed, why)
                    if a.v:
                        print('   trial %d: %s' % (t, ' | '.join(why)))
            extra = ('   loops/trial %.0f' % (loops / n)) if sc == 'mainloop' else ''
            print('%-9s %-26s %s %d/%d trials differ   endings %s%s' % (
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
