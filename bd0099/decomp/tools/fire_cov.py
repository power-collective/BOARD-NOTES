#!/usr/bin/env python3
"""
fire_cov.py -- directed coverage harness for src/fire.c (complements tools/equiv.py).

    $PY tools/fire_cov.py src/fire.c [fn ...] [-n 2000]

Random machine state rarely reaches the interesting paths here: PB5 held/edge combined with an
armed state and a battery in the 3600 mV window, the 6000 ms cut-off and the 500 ms re-arm need
exact counter values, the coil check needs PA0 samples around 3780 / 4029, adc_init spins
forever on plain-memory CCSR, battery_mv's cut-off needs VREFINT ~1724. This harness reuses
equiv.py's emulator but
  * plants per-trial scenario values (RAM state, DMA samples, GPIO IDR, TIM1 CNT, flash page,
    a realistic stack slot for fn_080046fc), and can make a register read change after N reads
    (CCSR calibration flags that clear on the 2nd/3rd pass);
  * stubs HAL / other-module functions: the stub logs (name, args) -- pointer args into SRAM are
    logged as the bytes they point at (GPIO init structs masked to the fields HAL_GPIO_Init
    actually reads for that mode) -- and returns a per-trial status.
Compared between stock asm and the C build: stub call log, peripheral write/read logs, SRAM
afterwards, r0 and how the call ended. Every trial must match.
"""
import sys, os, struct, argparse, re, glob, importlib.util
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
from equiv import Emu, R, build, symbols, load_image, fill, HANDLE_FIXUPS, RET_MAGIC, SP0, RAM_CMP
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UcError
from unicorn.arm_const import *


def gpio_struct(uc, p):
    """GPIO_InitTypeDef as HAL_GPIO_Init consumes it: Speed only for output/AF, Alternate only AF"""
    if not (0x20000000 <= p < 0x20002000):
        return p
    pin, mode, pull, speed, alt = struct.unpack('<5I', bytes(uc.mem_read(p, 20)))
    if mode not in (0x01, 0x11, 0x02, 0x12):
        speed = None
    if mode not in (0x02, 0x12):
        alt = None
    if mode == 0x03:
        pull = None
    return (pin, mode, pull, speed, alt)


def ptr(n):
    def f(uc, v):
        return bytes(uc.mem_read(v, n)) if 0x20000000 <= v < 0x20002000 else v
    return f


V = 'v'
ARITY = {
    'HAL_ADCEx_Calibration_Start': [V], 'HAL_ADC_Init': [V], 'HAL_NVIC_SetPriority': [V, V, V],
    'HAL_NVIC_EnableIRQ': [V], 'HAL_ADC_AnalogWDGConfig': [V, ptr(20)],
    'HAL_ADC_ConfigChannel': [V, ptr(12)], 'HAL_ADC_Start_DMA': [V, V, V],
    'HAL_TIM_PWM_Init': [V], 'HAL_TIM_PWM_ConfigChannel': [V, ptr(28), V],
    'HAL_TIM_PWM_Start': [V, V], 'HAL_TIM_PWM_Stop': [V, V], 'HAL_TIM_PWM_DeInit': [V],
    'HAL_GPIO_Init': [V, gpio_struct], 'HAL_GPIO_WritePin': [V, V, V], 'Error_Handler': [],
    'delay_loop': [V], 'fn_08004e38': [V], 'fn_08005614': [], 'gpio_park_b_': [],
    'fn_08001ffa': [V], 'usage_pct': [V], 'coil_check': [], 'heater_compute_duty': [],
    'heater_off': [], 'battery_mv': [],
}
STUBS = ['HAL_ADCEx_Calibration_Start', 'HAL_ADC_Init', 'HAL_NVIC_SetPriority', 'HAL_NVIC_EnableIRQ',
         'HAL_ADC_AnalogWDGConfig', 'HAL_ADC_ConfigChannel', 'HAL_ADC_Start_DMA', 'HAL_TIM_PWM_Init',
         'HAL_TIM_PWM_ConfigChannel', 'HAL_TIM_PWM_Start', 'HAL_TIM_PWM_Stop', 'HAL_TIM_PWM_DeInit',
         'HAL_GPIO_Init', 'HAL_GPIO_WritePin', 'Error_Handler', 'delay_loop', 'fn_08004e38',
         'gpio_park_b_', 'fn_08001ffa']
# fn_08005614 (setpoint pick) and the module's own callees run for real

def w32(uc, a, v): uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))
def w16(uc, a, v): uc.mem_write(a, struct.pack('<H', v & 0xFFFF))
def w8(uc, a, v):  uc.mem_write(a, bytes([v & 0xFF]))


def mv(r):
    return r.choice([r.randrange(2500, 4400), r.randrange(3500, 3700), r.randrange(3050, 3250),
                     0, 2849, 2850, 3099, 3100, 3101, 3199, 3200, 3201, 3599, 3600, 4299, 4300,
                     r.getrandbits(16)])


def pa0(r):
    return r.choice([r.randrange(3700, 4096), r.randrange(0, 0x1000), 3779, 3780, 3781, 4029, 4030,
                     4095, 0, r.getrandbits(16)])


def plant_adc(uc, r, snap=0x200001D4):
    """[VREFINT, PA0] x 4 into the snapshot (coil check / sort) and the DMA buffer (battery_mv)"""
    mode = r.random()
    base = pa0(r)
    for i in range(4):
        p = base if mode < 0.5 else pa0(r)
        if mode < 0.3:
            p = max(0, min(0xFFFF, base + r.randrange(-3, 4)))
        w16(uc, snap + 4 * i + 2, p)
        w16(uc, snap + 4 * i, vref(r))


def vref(r):
    return r.choice([1162, 1724, 1725, 1723, 1365, 1584, r.randrange(1100, 2000), 0, 1, 4095,
                     r.getrandbits(16)])


def sc_fire(uc, r):
    w8(uc, 0x20000239, r.choice([0, 0, 0, 0, 1, r.getrandbits(8)]))       # draw inhibit
    w32(uc, 0x50000410, r.getrandbits(32))                                # GPIOB IDR (PB5)
    w32(uc, 0x50000010, r.getrandbits(32))                                # GPIOA IDR (PA2)
    w8(uc, 0x2000023B, r.choice([0, 2, 2, r.getrandbits(8)]))             # prev inputs
    w8(uc, 0x20000238, r.choice([0, 1, 1, 1, r.getrandbits(8)]))          # armed
    w16(uc, 0x20000248, mv(r))
    w16(uc, 0x2000024C, mv(r))
    w16(uc, 0x200000E0, r.choice([1800, 2000, 2001, 2200, 3000, 3100, 3350, r.getrandbits(16)]))
    w16(uc, 0x200000DA, r.choice([16000, 16000, 8000, 0, 1, r.getrandbits(16)]))
    w16(uc, 0x2000023C, r.choice([0, 5, 15, 55, 95, 100, 595, 600, 5995, 6000, 20005, 20010, 20015,
                                  20 * r.randrange(0, 300) - 5, 20 * r.randrange(0, 300),
                                  r.randrange(0, 21000), r.getrandbits(16)]) & 0xFFFF)
    w16(uc, 0x20000240, r.choice([0, 490, 495, 500, 505, 4010, 4015, 4020, 4025, r.getrandbits(16)]))
    w8(uc, 0x200002D4, r.getrandbits(8))
    w8(uc, 0x200002D6, r.getrandbits(8))
    w16(uc, 0x200001BA, r.choice([3780, 3780, 0, r.getrandbits(16)]))
    w32(uc, 0x200001C0, r.choice([0, 799, 800, 21999, 22000, r.randrange(0, 30000), r.getrandbits(32)]))
    w32(uc, 0x20000250, r.getrandbits(32))
    plant_adc(uc, r)
    if r.random() < 0.25:                      # a clean draw start: armed, good cell, good coil
        w8(uc, 0x20000239, 0)
        w32(uc, 0x50000410, r.getrandbits(32) | 0x20)
        w8(uc, 0x2000023B, r.getrandbits(8) & ~2)
        w8(uc, 0x20000238, 1)
        w16(uc, 0x20000248, r.randrange(3590, 4300))
        w16(uc, 0x200001BA, 3780)
        for i in range(4):
            w16(uc, 0x200001D4 + 4 * i + 2, r.randrange(3770, 4040))


def sc_duty(uc, r):
    w8(uc, 0x20000238, r.choice([0, 1, 1, 1]))
    w16(uc, 0x2000024C, mv(r))
    w16(uc, 0x200000E0, r.choice([1800, 1900, 2000, 2001, 2200, 3000, 3100, 3249, 3250, 3350, 3351,
                                  r.getrandbits(16)]))
    w16(uc, 0x200000DE, r.choice([3000, 3100, 3350, r.getrandbits(16)]))
    w16(uc, 0x200000DA, r.choice([16000, 16000, 8000, 99, 100, r.getrandbits(16)]))


def sc_batt(uc, r):
    for i in range(8):
        w16(uc, 0x200001C4 + 2 * i, vref(r) if i % 2 == 0 else pa0(r))
    w8(uc, 0x20000244, r.getrandbits(8))
    w8(uc, 0x200001AD, r.choice([0, 0, 2, r.getrandbits(8)]))
    w8(uc, 0x200000D9, r.choice([0, 0, 1, 0xFF, r.getrandbits(8)]))
    w32(uc, 0x40012C24, r.choice([0, 14999, 15000, 15001, 15999, r.getrandbits(32)]))   # TIM1 CNT


def sc_coil(uc, r):
    w16(uc, 0x200001BA, r.choice([3780, 3780, 3780, 0, r.getrandbits(16)]))
    w16(uc, 0x200000DA, r.choice([16000, r.getrandbits(16)]))
    w8(uc, 0x200001AD, r.getrandbits(8))
    plant_adc(uc, r)


def sc_sort(uc, r):
    plant_adc(uc, r)


def sc_tim1(uc, r):
    w32(uc, 0x200000CC, r.choice([48000000, 48000000, 24000000, 8000000, 64000000, 72000000,
                                  48999999, 49000000, 999999, 0, r.getrandbits(32)]))


def sc_adc(uc, r):
    w16(uc, 0x2000024E, r.choice([0x69E, r.getrandbits(16)]))
    v = r.getrandbits(32) & 0x3FFFFFFF                  # CALFAIL / CALON clear ...
    w32(uc, 0x40012444, v)
    k = r.choice([0, 0, 1, 2, 3, 4, 5])                  # ... except for the first k reads
    bits = r.choice([0x40000000, 0x80000000, 0xC0000000])
    return {0x40012444: (k, bits)}


def sc_cfg(uc, r):
    page = [0x55AA55AA, r.choice([0, 1000, 1001, 4000, r.getrandbits(32)]), 0x12345678]
    t = r.random()
    if t < 0.3:
        page = [0xFFFFFFFF] * 3
    elif t < 0.6:
        page[r.randrange(0, 3)] = r.getrandbits(32)
    uc.mem_write(0x0800F000, struct.pack('<3I', *page))


def sc_pb5_sleep(uc, r):
    # realistic stack: fn_08001f48 ran just before at the same SP, leaving its GPIO struct
    # {Pin=PB7, Mode=0, Pull=0, Speed=0, Alt=0} at SP-24..SP-5
    uc.mem_write(SP0 - 24, struct.pack('<5I', 0x80, 0, 0, 0, 0))
    w8(uc, 0x20000239, r.choice([0, 1, r.getrandbits(8)]))


def sc_awd(uc, r):
    # AWD callback: latched rest voltage around the 3900 mV split, each flag combination
    w16(uc, 0x2000024A, r.choice([0, 3000, 3899, 3900, 3901, 3902, 4200, r.getrandbits(16)]))
    w8(uc, 0x200001AD, r.getrandbits(8))
    w8(uc, 0x200001AE, r.getrandbits(8))
    w8(uc, 0x20000238, r.choice([0, 1]))


SCEN = {
    'fire_state_machine': sc_fire, 'heater_compute_duty': sc_duty, 'battery_mv': sc_batt,
    'fn_08001ff0': sc_batt, 'coil_check': sc_coil, 'adc_sort_average': sc_sort,
    'heater_tim1_init': sc_tim1, 'adc_init': sc_adc, 'cfg_load': sc_cfg, 'fn_080046fc': sc_pb5_sleep,
    'heater_off': sc_duty, 'HAL_ADC_LevelOutOfWindowCallback': sc_awd,
}


class CovEmu(Emu):
    def __init__(self, image, syms, under_test):
        super().__init__(image)
        self.calls, self.ret, self.rfix, self.rcount = [], {}, {}, {}
        self.stub_at = {syms[n] & ~1: n for n in STUBS if n in syms and n != under_test}
        def on_code(uc, addr, size, _):
            n = self.stub_at.get(addr)
            if n is None:
                return
            args = []
            for reg, kind in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), ARITY[n]):
                v = uc.reg_read(reg)
                args.append(v if kind == V else kind(uc, v))
            self.calls.append((n, tuple(args)))
            uc.reg_write(UC_ARM_REG_R0, self.ret.get(n, 0))
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        for a in self.stub_at:
            self.uc.hook_add(UC_HOOK_CODE, on_code, begin=a, end=a)
        def on_read(uc, acc, addr, size, value, _):
            fx = self.rfix.get(addr)
            if fx is None:
                return
            c = self.rcount.get(addr, 0)
            self.rcount[addr] = c + 1
            cur = struct.unpack('<I', bytes(uc.mem_read(addr, 4)))[0]
            w32(uc, addr, (cur | fx[1]) if c < fx[0] else (cur & ~fx[1]))
        self.uc.hook_add(UC_HOOK_MEM_READ, on_read, begin=0x40012444, end=0x40012447)

    def run2(self, seed, entry, args, limit, scen):
        uc, r = self.uc, R(seed)
        uc.mem_write(0x08000000, self.image)
        uc.mem_write(0x20000000, fill(r, 0x2000, True))
        for a_, v_ in HANDLE_FIXUPS.items():
            w32(uc, a_, v_)
        blob = fill(r, 0x400 * len(self.BLOCKS), True)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        rs = R(seed ^ 0x1234)
        self.rfix, self.rcount = {}, {}
        if scen:
            self.rfix = scen(uc, rs) or {}
        self.ret = {n: rs.choice([0, 0, 0, 0, 0, 1]) for n in self.stub_at.values()}
        self.calls, self.wlog, self.rlog = [], [], []
        for i, reg in enumerate([UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]):
            uc.reg_write(reg, args[i] if i < len(args) else rs.small())
        for reg in (UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R12):
            uc.reg_write(reg, 0xDEAD0000)
        uc.reg_write(UC_ARM_REG_SP, SP0)
        uc.reg_write(UC_ARM_REG_LR, RET_MAGIC | 1)
        end = 'return'
        try:
            uc.emu_start(entry | 1, RET_MAGIC, count=limit)
            if uc.reg_read(UC_ARM_REG_PC) & ~1 != RET_MAGIC:
                end = 'limit'
        except UcError:
            end = 'fault'
        ram = bytes(uc.mem_read(RAM_CMP[0], RAM_CMP[1] - RAM_CMP[0]))
        return end, uc.reg_read(UC_ARM_REG_R0), list(self.calls), list(self.wlog), list(self.rlog), ram


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cfile'); ap.add_argument('funcs', nargs='*')
    ap.add_argument('-n', type=int, default=2000); ap.add_argument('--limit', type=int, default=200000)
    a = ap.parse_args()
    src = open(os.path.join(equiv.ROOT, a.cfile)).read()
    replaced = re.search(r'REPLACES:(.*?)\*/', src, re.S).group(1).split()
    funcs = a.funcs or [f for f in replaced if f in SCEN]
    voids = set(n for n in replaced if re.search(r'^\s*void\s+' + n + r'\s*\(', src, re.M))
    argsmod = {}
    for fn in sorted(glob.glob(os.path.join(equiv.HERE, 'args_*.py'))):
        spec = importlib.util.spec_from_file_location(os.path.basename(fn)[:-3], fn)
        mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(mod)
        argsmod.update(getattr(mod, 'ARGS', {}))
    da, db = build(a.cfile)
    sa, sb = symbols(da + '/app.elf'), symbols(db + '/app.elf')
    ia, ib = load_image(da), load_image(db)
    bad = 0
    for f in funcs:
        ea, eb = CovEmu(ia, sa, f), CovEmu(ib, sb, f)
        fails, ends, first, ncalls = 0, {}, None, {}
        for t in range(a.n):
            seed = 777 * 1000003 + t
            gen = argsmod.get(f)
            args = gen(R(seed ^ 0x5A5A)) if gen else []
            A = ea.run2(seed, sa[f], args, a.limit, SCEN.get(f))
            B = eb.run2(seed, sb[f], args, a.limit, SCEN.get(f))
            ends[A[0]] = ends.get(A[0], 0) + 1
            for c in A[2]:
                key = c[0] if c[0] != 'fn_08004e38' else 'sig%d' % c[1][0]
                ncalls[key] = ncalls.get(key, 0) + 1
            why = []
            if A[0] != B[0]: why.append('end %s/%s' % (A[0], B[0]))
            if A[0] == B[0] == 'return' and A[1] != B[1] and f not in voids:
                why.append('r0 %x/%x' % (A[1], B[1]))
            ca, cb = A[2], B[2]
            if 'limit' in (A[0], B[0]):
                k = min(len(ca), len(cb)); ca, cb = ca[:k], cb[:k]
            if ca != cb:
                k = next((i for i in range(min(len(ca), len(cb))) if ca[i] != cb[i]), min(len(ca), len(cb)))
                why.append('call #%d %s / %s' % (k, ca[k] if k < len(ca) else '-', cb[k] if k < len(cb) else '-'))
            for idx, nm in ((3, 'wr'), (4, 'rd')):
                xa, xb = A[idx], B[idx]
                if 'limit' in (A[0], B[0]):
                    k = min(len(xa), len(xb)); xa, xb = xa[:k], xb[:k]
                if xa != xb:
                    k = next((i for i in range(min(len(xa), len(xb))) if xa[i] != xb[i]), min(len(xa), len(xb)))
                    why.append('mmio %s #%d %s / %s' % (nm, k, xa[k] if k < len(xa) else '-', xb[k] if k < len(xb) else '-'))
            if A[0] == B[0] == 'return' and A[5] != B[5]:
                d = [i for i in range(0, len(A[5]), 4) if A[5][i:i+4] != B[5][i:i+4]]
                why.append('RAM ' + ' '.join('%08x' % (RAM_CMP[0] + i) for i in d[:6]))
            if why:
                fails += 1
                first = first or (t, why)
        print('%-22s %s %d/%d  endings %s' % (f, 'OK  ' if not fails else 'FAIL', fails, a.n,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        print('   stock calls: ' + ' '.join('%s=%d' % kv for kv in sorted(ncalls.items())))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        bad += fails > 0
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
