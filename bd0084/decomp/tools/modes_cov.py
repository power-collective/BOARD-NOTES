#!/usr/bin/env python3
"""
modes_cov.py -- directed coverage harness for src/modes.c and src/fire.c (complements equiv.py).

    $PY tools/modes_cov.py src/modes.c [fn ...] [-n 2000]
    $PY tools/modes_cov.py src/fire.c  [fn ...] [-n 2000]

Random RAM rarely reaches the deep paths: a puff starts only with PA5 high, g_puff_hi_ms > 4,
switch not OFF, not charging, no wait-release; notify reasons end at exact ms counts; the 1 s
battery-rate table needs g_mode_ms % 1000 == 0; fire setpoints sit in narrow battery bands;
coil check / short detector need node samples around 400 / 3700 / 4080; the 7-seg state machine
needs its state byte 0..5 and its timer at the 500 / 1000 / 2000 edges; adc_init polls the
calibration flags. This harness reuses equiv.py's emulator but
  * plants realistic state per trial: mode/switch/flag words, ms counters at their edges, battery
    mV around every threshold, ladder-consistent VREFINT samples, PA2 switch levels, coil-node
    samples, PA5 / PF0 / PF3 input levels, 7-seg state, config page contents;
  * stubs HAL calls and the other modules' functions (UI, RGB LED, 7-seg state setter, sleep,
    liquid %, delay_loop, Error_Handler): each stub logs (name, args) -- pointer args as the
    bytes they point at -- and returns a per-trial value.
Compared between stock asm and the C build: stub call log (incl. every heater/UI argument),
peripheral write/read logs, SRAM afterwards, r0, and how the call ended.
"""
import sys, os, re, glob, struct, argparse, importlib.util
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
from equiv import Emu, R, build, symbols, load_image, fill, HANDLE_FIXUPS, RET_MAGIC, SP0, RAM_CMP
from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import *

# stub name -> logged args: 'v' value, 'b' byte value (8-bit parameter), N = pointer to N bytes
ARITY = {
    'HAL_ADCEx_Calibration_Start': 'v', 'HAL_ADC_Init': [0x34], 'HAL_NVIC_SetPriority': 'vvv',
    'HAL_NVIC_EnableIRQ': 'v', 'HAL_NVIC_DisableIRQ': 'v', 'HAL_ADC_AnalogWDGConfig': ['v', 20],
    'HAL_ADC_ConfigChannel': ['v', 12], 'HAL_ADC_Start_DMA': 'vvv', 'fn_08004b84': [0x1C],
    'HAL_TIM_PWM_ConfigChannel': ['v', 0x1C, 'v'], 'HAL_TIM_PWM_Start': 'vv',
    'HAL_FLASH_Unlock': '', 'HAL_FLASH_Lock': '', 'HAL_FLASH_Program': 'vvv',
    'HAL_FLASHEx_Erase': [12, 4], 'Error_Handler': '', 'delay_loop': 'v',
    'liquid_remaining_pct': 'v', 'fn_08001fb0': 'b', 'fn_08004f30': '', 'fn_08001c10': '',
    'fn_08001de4': '', 'fn_0800120c': '', 'fn_08001950': '', 'fn_08007148': '',
    'fn_080054f4': 'bbb', 'fn_08006120': 'bbb', 'fn_08006610': 'bv', 'fn_08006174': '',
    'fn_080011fe': '', 'fn_0800160c': 'bv', 'fn_08001fec': 'bv', 'fn_080018cc': 'bv',
    # own functions, stubbed only when testing their callers
    'cfg_save': 'v', 'cfg_erase_page': '', 'cfg_blank_check': '', 'cfg_program': '', 'cfg_verify': '',
}
OWN = {'cfg_save', 'cfg_erase_page', 'cfg_blank_check', 'cfg_program', 'cfg_verify'}

ADC_BUF = 0x200008CC
CFG_RAM = 0x200009F4


def w32(uc, a, v): uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))
def w16(uc, a, v): uc.mem_write(a, struct.pack('<H', v & 0xFFFF))
def w8(uc, a, v):  uc.mem_write(a, bytes([v & 0xFF]))

LADDER = [3703, 3727, 3742, 3772, 3800, 3821, 3833, 3844, 3861, 3880, 3906, 3936, 3971, 4004,
          4038, 4097, 4138, 4184, 4233, 4284, 4337]

def batt_mv(r):
    l = r.choice(LADDER)
    return r.choice([l - 1, l, l + 1, 3099, 3100, 3149, 3150, 3151, 3349, 3350, 3501, 3549, 3550,
                     3649, 3650, 4199, 4200, 4201, 4499, 4500, 3500, 899, 900, 901, 0,
                     r.randrange(2800, 4500), r.getrandbits(16), r.getrandbits(32)])

def ms(r):
    k = r.randrange(0, 25) * 1000
    return r.choice([0, 0, 1, 2, 499, 500, 998, 999, 1000, 1499, 1500, 1999, 2000, 2001, 2999,
                     3000, 3099, 3100, 3101, 3999, 4000, 4001, 4999, 5000, 5001, 7999, 8000, 8999,
                     9000, 9001, 59998, 59999, 60000, k - 1, k, k + 1, k + 499, k + 999,
                     5 * r.randrange(0, 2000), 5 * r.randrange(0, 2000) + 1, r.randrange(0, 70000),
                     r.getrandbits(32)])

def pct(r):
    return r.choice([0, 0, 1, 2, 5, 9, 10, 89, 90, 99, 100, 101, r.randrange(0, 101), r.getrandbits(16)])

def sw_level(r):
    return r.choice([0, 199, 200, 201, 299, 300, 301, 600, 999, 1000, 1001, 4095,
                     r.randrange(0, 4096)])

def coil(r):
    return r.choice([0, 399, 400, 401, 1000, 3699, 3700, 3701, 4079, 4080, 4081, 4095,
                     r.randrange(0, 4096), r.getrandbits(16)])

def plant_adc(uc, r):
    vref_mv = batt_mv(r) & 0xFFFF or 1
    raw = r.choice([4914000 // max(vref_mv, 1), 1124, 0, 4095, 4096, r.getrandbits(16)])
    sw, ca, cb = sw_level(r), coil(r), coil(r)
    same = r.random() < 0.6
    for i in range(4):
        b = ADC_BUF + 8 * i
        w16(uc, b + 0, raw if same else raw + r.randrange(-3, 4))
        w16(uc, b + 2, ca if same else coil(r))
        w16(uc, b + 4, cb if same else coil(r))
        w16(uc, b + 6, sw if same else sw + r.randrange(-2, 3))

def plant_seg(uc, r):
    w8(uc, 0x20000BEC, r.choice([0, 1, 2, 3, 4, 5, 1, 3, 4, r.getrandbits(8)]))
    w16(uc, 0x20000BF4, r.choice([0, 1, 2, 499, 500, 501, 599, 600, 699, 700, 799, 800, 899, 900,
                                  999, 1000, 1001, 1099, 1100, 1499, 1500, 1599, 1600, 1999, 2000,
                                  2001, 2500, 3999, 4000, 4001, 4499, 4500, 4999, 5000,
                                  r.randrange(0, 5000), r.getrandbits(16)]))

def plant_state(uc, r):
    w32(uc, 0x200000CC, r.getrandbits(32) | (1 if r.random() < 0.92 else 0))       # g_flags
    if r.random() < 0.5:                                                        # not charging,
        w8(uc, 0x200000CC, (r.getrandbits(8) | (1 if r.random() < 0.92 else 0)) & ~0x06)  # no wait
    w32(uc, 0x200000E8, r.getrandbits(32))                                      # g_ev
    one = r.choice([0x20, 0x02, 0x01, 0x04, 0x10, 0x08, 0, 0])
    w32(uc, 0x200000EC, one if r.random() < 0.7 else r.getrandbits(32))          # g_fault
    w32(uc, 0x200000F0, r.getrandbits(32))                                      # g_sys
    w8(uc, 0x200000F4, r.choice([0, 1, 2]))
    w8(uc, 0x200000F5, r.choice([0, 49, 50, 51, 52, r.getrandbits(8)]))
    w8(uc, 0x200000F6, r.choice([0, 1, 2, 0, 1, 2, r.getrandbits(8)]))
    w32(uc, 0x200000F8, r.choice([0, 20, 21, 1599, 1600, 1601, 2999, 3000, 3001, 14999, 19999,
                                  20000, 20001, r.randrange(0, 40000), r.getrandbits(32)]))
    w32(uc, 0x20000108, ms(r))
    w32(uc, 0x2000010C, r.choice([0, 4, 5, 6, 50, 51, 52, r.randrange(0, 2000), r.getrandbits(32)]))
    w16(uc, 0x20000110, r.choice([0, 300, 301, 1499, 1500, 2000, 2001, r.randrange(0, 3000)]))
    w8(uc, 0x20000112, r.choice([0, 1, 2, 3, 4, r.getrandbits(8)]))
    w8(uc, 0x20000113, r.choice([0, 1, 1, 2]))
    w32(uc, 0x20000114, r.choice([0, 80000, 1299999, 1300000, 2780000, r.randrange(0, 3000000),
                                  r.getrandbits(32)]))
    a = r.randrange(0, 40)
    w16(uc, 0x20000118, a)
    w16(uc, 0x2000011A, max(0, a + r.choice([-6, -5, -4, -1, 0, 1, 2])))
    w8(uc, 0x2000011C, r.randrange(0, 12))
    p = pct(r)
    w16(uc, 0x2000011E, p)
    w16(uc, 0x20000120, max(0, p + r.choice([-21, -20, -19, -11, -10, -9, -6, -5, -4, 0, 4, 5, 6,
                                             9, 10, 11, 19, 20, 21])))
    st = r.choice([2200, 3100, 3900, 5900, 7000, 8000, 9400, 13000, 7200, 10000, 12500, 14000,
                   24000, 35000, 36000, 51000])
    w32(uc, 0x20000128, st)
    w32(uc, 0x20000124, r.choice([st - 1, st, st + 1, 0, r.getrandbits(32)]))
    st = r.choice([7200, 10000, 12500, 14000, 24000, 35000, 36000, 51000])
    w32(uc, 0x20000130, st)
    w32(uc, 0x2000012C, r.choice([st - 1, st, st + 1, 0, r.getrandbits(32)]))
    mv = batt_mv(r)
    w32(uc, 0x20000138, mv)
    w32(uc, 0x20000170, (mv + r.choice([0, 100, 500, 501, 800, -1])) & 0xFFFFFFFF)   # g_batt_mv_fire
    w8(uc, 0x20000164, r.choice([0, 1, 4, 4, 6, 9, 10, 11, r.getrandbits(8)]))         # g_ui_state
    w8(uc, 0x2000017D, r.choice([0, 0, 1]))
    w32(uc, 0x2000022C, r.choice([0, 59999, 60000, 60001, r.getrandbits(32)]))         # g_flat_fire_ms
    z = r.choice([1, 2, 3])
    w8(uc, 0x20000231, z)
    w8(uc, 0x20000232, z if r.random() < 0.5 else r.choice([1, 2, 3]))
    plant_adc(uc, r)
    plant_seg(uc, r)
    w32(uc, 0x50000010, r.getrandbits(32))                       # GPIOA IDR (PA5 puff)
    w32(uc, 0x50001410, r.getrandbits(32))                       # GPIOF IDR (PF0 / PF3 charger)
    w32(uc, 0x40012444, r.getrandbits(32) & (0x3FFFFFFF if r.random() < 0.9 else 0xFFFFFFFF))  # ADC CCSR

def plant_scenario(uc, r):
    """force one of the hard-to-reach situations on top of plant_state"""
    t = r.random()
    fl = r.getrandbits(32) | 1
    if t < 0.25:                                     # puff start in idle / puff held in fire
        w32(uc, 0x200000CC, fl & ~0x06)
        w32(uc, 0x50000010, r.getrandbits(32) | 0x20)
        w8(uc, 0x200000F6, r.choice([1, 2]))
        w32(uc, 0x2000010C, r.choice([4, 5, 6, 51, 500]))
        w32(uc, 0x200000EC, r.getrandbits(32) & ~0xFF)
        mv = r.choice([3550, 3650, 3700, 3900, 4100, 4300, r.randrange(3550, 4400)])
        w32(uc, 0x20000138, mv)
        w32(uc, 0x20000170, mv + r.choice([0, 100, 500, 501]))
        c = r.choice([3700, 3800, 4000, 4080, 4081, 3699, 401])
        for i in range(4):
            w16(uc, ADC_BUF + 8 * i + 2, c)
            w16(uc, ADC_BUF + 8 * i + 4, r.choice([c, c, 3700, 4081]))
    elif t < 0.40:                                   # idle screen timeline / charge display
        w32(uc, 0x200000CC, (fl | 0x80) & ~(0x04 if r.random() < 0.7 else 0))
        w32(uc, 0x20000108, r.choice([0, 1, 1999, 2000, 2001, 3099, 3100, 3101,
                                      r.randrange(0, 6000)]))
    elif t < 0.50:                                   # fire mode ending: PA5 released
        w32(uc, 0x50000010, r.getrandbits(32) & ~0x20)
        w32(uc, 0x200000EC, r.getrandbits(32) & ~0x01)
        w8(uc, 0x2000011C, 0)
        w32(uc, 0x20000138, r.randrange(3200, 4400))
        w32(uc, 0x20000108, r.randrange(0, 8999))
    elif t < 0.60:                                   # charger present / unplugged
        w32(uc, 0x50001410, r.getrandbits(32) & ~r.choice([0x1, 0x8, 0x9, 0]))
    elif t < 0.70:                                   # notify: single reason, edge ms
        w32(uc, 0x200000CC, fl)
        w32(uc, 0x200000EC, r.choice([0x20, 0x02, 0x01, 0x04, 0x10, 0x08, 0]))
        w32(uc, 0x200000E8, r.getrandbits(32) & ~0x80 | r.choice([0, 0x80]))
        w32(uc, 0x20000108, r.choice([0, 999, 1000, 1499, 1999, 2000, 2999, 3000, 4999, 5000,
                                      7999, 8000, r.randrange(0, 9000)]))
    return t


def plant_cfg(uc, r):
    page = [0x55AA55AA, r.getrandbits(32), 0x12345678] + [0xFFFFFFFF] * 29
    t = r.random()
    if t < 0.3:
        page = [0xFFFFFFFF] * 32
    elif t < 0.5:
        page[r.randrange(0, 3)] = r.getrandbits(32)
    page[1] = r.choice([page[1], 100000, 100001, 0, 4419085])
    if r.random() < 0.1:
        page[r.randrange(0, 32)] = r.getrandbits(32)
    uc.mem_write(0x0800F000, struct.pack('<32I', *page))
    t = r.random()
    if t < 0.8:
        uc.mem_write(CFG_RAM, struct.pack('<32I', *page))
        if t < 0.4:
            w32(uc, CFG_RAM + 4 * r.randrange(0, 32), r.getrandbits(32))

def plant_all(uc, r):
    plant_state(uc, r)
    plant_scenario(uc, r)
    plant_cfg(uc, r)


class CovEmu(Emu):
    def __init__(self, image, syms, under_test, same_file):
        super().__init__(image)
        self.calls, self.ret = [], {}
        names = [n for n in ARITY if n != under_test and not (n in OWN and n in same_file and False)]
        self.stub_at = {syms[n] & ~1: n for n in names if n in syms and n != under_test}

        def on_code(uc, addr, size, _):
            n = self.stub_at.get(addr)
            if n is None:
                return
            args = []
            for reg, kind in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), ARITY[n]):
                v = uc.reg_read(reg)
                if kind == 'b':
                    v &= 0xFF
                elif kind != 'v':
                    v = bytes(uc.mem_read(v, kind)) if 0x20000000 <= v < 0x20002000 - kind else v
                args.append(v)
            self.calls.append((n, tuple(args)))
            uc.reg_write(UC_ARM_REG_R0, self.ret.get(n, 0))
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        for a_ in self.stub_at:
            self.uc.hook_add(UC_HOOK_CODE, on_code, begin=a_, end=a_)

    def run2(self, seed, entry, args, limit):
        uc, r = self.uc, R(seed)
        uc.mem_write(0x08000000, self.image)
        uc.mem_write(0x20000000, fill(r, 0x2000, True))
        for a_, v_ in HANDLE_FIXUPS.items():
            w32(uc, a_, v_)
        blob = fill(r, 0x400 * len(self.BLOCKS), True)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        rs = R(seed ^ 0x1234)
        plant_all(uc, rs)
        self.ret = {n: rs.choice([0, 0, 0, 0, 1]) for n in self.stub_at.values()}
        self.ret['liquid_remaining_pct'] = rs.choice([0, 4, 5, 6, 50, 100])
        self.ret['HAL_FLASH_Program'] = rs.choice([0, 0, 0, 1])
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
    ap.add_argument('-n', type=int, default=2000); ap.add_argument('--limit', type=int, default=400000)
    ap.add_argument('--seed', type=int, default=777)
    a = ap.parse_args()
    src = open(os.path.join(equiv.ROOT, a.cfile)).read()
    replaced = re.search(r'REPLACES:(.*?)\*/', src, re.S).group(1).split()
    funcs = a.funcs or replaced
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
        ea, eb = CovEmu(ia, sa, f, replaced), CovEmu(ib, sb, f, replaced)
        fails, ends, first, ncalls = 0, {}, None, {}
        for t in range(a.n):
            seed = a.seed * 1000003 + t
            gen = argsmod.get(f)
            args = gen(R(seed ^ 0x5A5A)) if gen else []
            A = ea.run2(seed, sa[f], args, a.limit)
            B = eb.run2(seed, sb[f], args, a.limit)
            ends[A[0]] = ends.get(A[0], 0) + 1
            for c in A[2]:
                ncalls[c[0]] = ncalls.get(c[0], 0) + 1
            why = []
            if A[0] != B[0]:
                why.append('end %s/%s' % (A[0], B[0]))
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
                d = [i for i in range(0, len(A[5]), 4) if A[5][i:i + 4] != B[5][i:i + 4]]
                why.append('RAM ' + ' '.join('%08x' % (RAM_CMP[0] + i) for i in d[:6]))
            if why:
                fails += 1
                first = first or (t, why)
        print('%-32s %s %d/%d  endings %s' % (f, 'OK  ' if not fails else 'FAIL', fails, a.n,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        if ncalls and os.environ.get('COV_CALLS'):
            print('   calls: ' + ' '.join('%s=%d' % kv for kv in sorted(ncalls.items())))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        bad += fails > 0
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
