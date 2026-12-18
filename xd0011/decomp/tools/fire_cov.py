#!/usr/bin/env python3
"""
fire_cov.py -- directed coverage harness for src/fire.c and src/power.c (complements tools/equiv.py).

    V=m1 python3 tools/fire_cov.py src/fire.c  [fn ...] [-n 3000]
    V=m1 python3 tools/fire_cov.py src/power.c [fn ...] [-n 3000]

Random machine state rarely reaches the interesting paths: the gauge thresholds need a float battery
voltage within an ulp of 3.50..4.12 V, the under-load cut-off needs a battery ADC result near
2.85..3.15 V against a resting voltage near 3.70 / 3.90 V, the charger-paused measurement has counter
thresholds at 3 and 1100, the backlight dimming at idle 299..501, the LCD power-up sequence at
5 / 20 / 50 / 10 ms, and adc_init polls RDY / PD_RDY / calibration. This harness reuses equiv.py's
emulator but
  * plants realistic values for those RAM variables, PB1 (CHRG), and the ADC status / data registers,
  * models the ADC: STS (0x54) reads RDY=1 / PD_RDY=0, CTRL2 calibration bit clears when read,
  * stubs the other-module callees: each stub logs (name, r0..r3 [, 5th stack arg]) and returns;
    fnm1_08006100 (duty for a target voltage) returns a value derived from its float argument with
    garbage in the upper half (only the low 16 bits may be used).
Compared between stock asm and the C build: the stub-call log, peripheral write/read logs, SRAM
afterwards, r0 and how the call ended. lcd_fill_rect being stubbed, fnm1_08002ab0 (LCD power-up)
is compared exactly here (its equiv.py difference is only the colour word's stack address).
"""
import sys, os, struct, argparse, re, glob, importlib.util, math
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
import stale_plant
from equiv import Emu, R, build, symbols, load_image, fill, RET_MAGIC, SP0, RAM_CMP
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UcError
from unicorn.arm_const import *

STUBS = {   # name -> number of register args logged (5 = 4 regs + stack word)
    'lcd_fill_rect': 5, 'fnm1_080034ac': 1, 'fnm1_080034cc': 1, 'fnm1_080024d8': 0, 'fnm1_08003c68': 0,
    'fnm1_08002f8c': 0, 'fnm1_08006100': 1, 'ui_enter_screen': 0, 'fnm1_08000f8c': 0, 'delay_loop': 1,
    'lcd_spi_shutdown': 0, 'flash_spi_power_down': 0,
}


def w32(uc, a, v): uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))
def w16(uc, a, v): uc.mem_write(a, struct.pack('<H', v & 0xFFFF))
def w8(uc, a, v):  uc.mem_write(a, bytes([v & 0xFF]))
def wf(uc, a, v):  uc.mem_write(a, struct.pack('<f', v))


def f32(x): return struct.unpack('<f', struct.pack('<f', x))[0]


def fnext(x, d):
    i = struct.unpack('<i', struct.pack('<f', x))[0] + d
    return struct.unpack('<f', struct.pack('<i', i))[0]


GAUGE = [3.5, 3.54, 3.6, 3.64, 3.7, 3.74, 3.76, 3.8, 3.84, 3.88, 3.94, 3.98, 4.12]


def volt(r):
    c = r.random()
    if c < 0.6:
        return fnext(f32(r.choice(GAUGE)), r.choice([-1, 0, 0, 1]))
    if c < 0.95:
        return r.uniform(3.2, 4.3)
    return r.choice([0.0, float('nan'), -1.0, 5.0, float('inf')])


def scenario(uc, r):
    p = lambda: r.random() < 0.85
    # ---- power.c state -------------------------------------------------------------------------
    w8(uc, 0x20000019, r.getrandbits(8) | (0x10 if r.random() < 0.6 else 0))
    if p(): w8(uc, 0x20000140, r.choice([0, 0, 1, 2, r.getrandbits(8)]))
    rest = r.choice([369999, 370000, 370001, 389999, 390000, 390001, r.randrange(300000, 430000)])
    if p(): w32(uc, 0x20000044, rest)
    if p(): w8(uc, 0x20000006, r.choice([3, 3, 0, 1, 2, 8, r.randrange(0, 12)]))
    if p(): w8(uc, 0x20000110, r.choice([0, 1, 2, 3, 4, 5, 6, 6, 7, r.getrandbits(8)]))
    if p(): wf(uc, 0x2000012C, volt(r))
    if p(): w8(uc, 0x200000CD, r.choice([0, 1, 1, 2, r.getrandbits(8)]))
    if p(): w32(uc, 0x200000D0, r.choice([0, 1, 2, 3, 4, 5, 1099, 1100, 1101, r.randrange(1200)]))
    for k in range(4):
        if p(): wf(uc, 0x2000157C + 4 * k, volt(r))
    if p(): w8(uc, 0x2000006C, r.choice([0, 1, 1, 2]))
    if p(): w32(uc, 0x20000120, r.choice([r.randrange(300000, 430000), 0, 412000, r.getrandbits(32)]))
    # ADC: JENDC pending + enabled, injected data realistic, battery near the cut-off limits
    if r.random() < 0.85:
        w32(uc, 0x40020800, r.getrandbits(32) | 4)
        w32(uc, 0x40020804, r.getrandbits(32) | 0x80)
    vref = r.choice([2420, 2420, 1210, 1500, 1650, 1489, r.randrange(1, 4096), 0])   # 2420 / 1210: LSB 50 / 100 exactly
    lsb = 121000 // vref if vref else 0
    target = r.choice([284999, 285000, 285001, 289999, 290000, 290001, 299999, 300000, 300001, 309999, 310000,
                       310001, 314999, 315000, 315001, r.randrange(250000, 430000)])
    raw = max(0, min(4095, target // (2 * lsb) + r.choice([-1, 0, 1]))) if lsb else r.randrange(4096)
    w32(uc, 0x40020840, r.randrange(4096)); w32(uc, 0x40020844, r.randrange(4096))
    w32(uc, 0x40020848, raw); w32(uc, 0x4002084C, vref)
    # GPIOB PID (PB1 = CHRG)
    w32(uc, 0x40010C10, r.choice([0, 2, 0xFFFFFFFD, 0xFFFFFFFF, r.getrandbits(32)]))
    # ---- fire.c state --------------------------------------------------------------------------
    w8(uc, 0x2000001C, r.getrandbits(8) | (0x40 if r.random() < 0.6 else 0))
    w8(uc, 0x2000001B, r.getrandbits(8) & (0xBF if r.random() < 0.6 else 0xFF))
    if p(): w8(uc, 0x200000DC, r.choice([0, 0, 1, 1, 2, r.getrandbits(8)]))
    if p(): w16(uc, 0x2000011A, r.choice([0, 298, 299, 300, 301, 302, 379, 380, 381, 498, 499, 500, 501, 520,
                                          r.randrange(290, 520), r.getrandbits(16)]))
    if p(): w8(uc, 0x20000062, r.choice([0, 1, 59, 60, 61, 99, 100, 101, r.randrange(0, 101), r.getrandbits(8)]))
    if p(): w8(uc, 0x20000063, r.choice([0, 1, 59, 60, 61, 99, 100, 101, r.randrange(0, 101), r.getrandbits(8)]))
    if p(): w8(uc, 0x20000069, r.choice(list(range(15)) + [r.getrandbits(8)]))
    if p(): w16(uc, 0x2000006A, r.choice([0, 4, 5, 6, 10, 11, 19, 20, 21, 49, 50, 51, r.getrandbits(16)]))
    if p(): w8(uc, 0x20000000, r.choice([0, 1, 1, 2]))
    if p(): w8(uc, 0x200000F6, r.choice([0, 1, 2, 3, r.getrandbits(8)]))
    if p(): w8(uc, 0x20000141, r.choice([0, 0, 1, r.getrandbits(8)]))
    if p(): w8(uc, 0x20000142, r.choice([0, 0, 1, r.getrandbits(8)]))


class CovEmu(Emu):
    def __init__(self, image, syms, under_test):
        super().__init__(image)
        self.calls = []
        self.stub_at = {syms[n] & ~1: n for n in STUBS if n in syms and n != under_test}

        def on_code(uc, addr, size, _):
            n = self.stub_at.get(addr)
            if n is None:
                return
            k = STUBS[n]
            args = [uc.reg_read(rg) for rg in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)[:min(k, 4)]]
            if n in ('delay_loop', 'fnm1_080034ac', 'fnm1_080034cc'):
                args = [args[0] & (0xFFFF if n == 'delay_loop' else 0xFF)]
            if k == 5:
                args.append(struct.unpack('<I', bytes(uc.mem_read(uc.reg_read(UC_ARM_REG_SP), 4)))[0])
            self.calls.append((n, tuple(args)))
            if n == 'fnm1_08006100':
                a = args[0]
                uc.reg_write(UC_ARM_REG_R0, 0xA5A50000 | ((a >> 7) ^ (a >> 19)) & 0xFFFF)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        for a in self.stub_at:
            self.uc.hook_add(UC_HOOK_CODE, on_code, begin=a, end=a)

        def on_adc(uc, acc, addr, size, value, _):     # ADC model for adc_init's polls
            if addr == 0x40020854:
                w32(uc, 0x40020854, 0x20)
            elif addr == 0x40020808:
                v = struct.unpack('<I', bytes(uc.mem_read(0x40020808, 4)))[0]
                self.cal_reads += 1
                if self.cal_reads > 2:
                    w32(uc, 0x40020808, v & ~4)
        self.uc.hook_add(UC_HOOK_MEM_READ, on_adc, begin=0x40020808, end=0x4002080B)
        self.uc.hook_add(UC_HOOK_MEM_READ, on_adc, begin=0x40020854, end=0x40020857)

    def run2(self, seed, entry, args, limit):
        uc, r = self.uc, R(seed)
        uc.mem_write(0x08000000, self.image)
        uc.mem_write(0x20000000, fill(r, 0x2000, True))
        blob = fill(r, 0x400 * len(self.BLOCKS), True)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        rs = R(seed ^ 0x1234)
        scenario(uc, rs)
        self.calls, self.wlog, self.rlog, self.cal_reads = [], [], [], 0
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


def stock_insns(image, lo, hi):
    """addresses of real instructions in [lo, hi): capstone linear sweep, stopping at literal pools
    (the first instruction after an unconditional return/branch that nothing targets is not counted:
    approximated by excluding words that are loaded as literals by ldr pc-relative)."""
    from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    code = image[lo - 0x08000000:hi - 0x08000000]
    lits, ins = set(), []
    for i in md.disasm(code, lo):
        ins.append(i)
        if i.mnemonic == 'ldr' and '[pc' in i.op_str:
            off = int(i.op_str.split('#')[-1].rstrip(']'), 0)
            la = ((i.address + 4) & ~3) + off
            lits.update((la, la + 2))
    end = max(lits) + 2 if lits else hi
    first_lit = min(lits) if lits else hi
    return set(i.address for i in ins if i.address < first_lit and i.address not in lits)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cfile'); ap.add_argument('funcs', nargs='*')
    ap.add_argument('-n', type=int, default=3000); ap.add_argument('-v', action='store_true'); ap.add_argument('--limit', type=int, default=200000)
    a = ap.parse_args()
    src = open(os.path.join(equiv.ROOT, a.cfile)).read()
    replaced = re.search(r'REPLACES:(.*?)\*/', src, re.S).group(1).split()
    funcs = a.funcs or replaced
    voids = set(n for n in replaced if re.search(r'^\s*(__attribute__\(\([^)]*\)\)\s*)?void\s+' + n + r'\s*\(', src, re.M))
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
        if f not in sa or f not in sb:
            print('%-26s SKIP (symbol missing)' % f)
            continue
        ea, eb = CovEmu(ia, sa, f), CovEmu(ib, sb, f)
        stale_plant.install_build(ea.uc, da); stale_plant.install_build(eb.uc, db)   # pinned values, stale.h
        # instruction coverage of the stock function (its body up to the next symbol, literals excluded)
        lo = sa[f] & ~1
        hi = min(v & ~1 for k, v in sa.items() if (v & ~1) > lo and v < 0x08010000 and not k.startswith(('Lm1_', '$')))
        body = set(i for i in range(lo, hi, 2))
        seen = set()
        ea.uc.hook_add(UC_HOOK_CODE, lambda uc, ad, sz, _: seen.add(ad), begin=lo, end=hi - 1)
        fails, ends, first, ncalls = 0, {}, None, 0
        for t in range(a.n):
            seed = 777 * 1000003 + t
            gen = argsmod.get(f)
            args = gen(R(seed ^ 0x5A5A)) if gen else []
            A = ea.run2(seed, sa[f], args, a.limit)
            B = eb.run2(seed, sb[f], args, a.limit)
            ends[A[0]] = ends.get(A[0], 0) + 1
            ncalls += len(A[2])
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
        insns = stock_insns(ia, lo, hi)
        print('%-26s %s %d/%d  endings %s  stub-calls %d  stock insns hit %d/%d' % (f, 'OK  ' if not fails else 'FAIL',
              fails, a.n, ' '.join('%s=%d' % kv for kv in sorted(ends.items())), ncalls, len(seen & insns), len(insns)))
        if a.v and insns - seen:
            print('   not reached: ' + ' '.join('%08x' % x for x in sorted(insns - seen)))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        bad += fails > 0
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
