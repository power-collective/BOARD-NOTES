#!/usr/bin/env python3
"""
fire_cov.py -- directed coverage harness for src/fire.c (complements tools/equiv.py).

    V=a python3 tools/fire_cov.py src/fire.c [fn ...] [-n 2000]

Random machine state rarely reaches the interesting firing paths: the coil check only passes
(0.6 < R < 3.0 ohm) when the coil-node ADC is 92..99 % of the battery ADC, regulation only kicks in
around Vbat = 3.4 V, the firing screen re-regulates only when coil-node volts cross 2.0 V, and the
draw/idle counters have thresholds at 1, 299, 499, 15000, 20000. This harness reuses equiv.py's
emulator but
  * plants realistic values for those RAM variables, the PA0 / PB2 input bits and flag bytes, and
  * stubs the other-module callees (delay loop, LCD blit, charger hooks, UI screen step,
    NVIC_SystemReset): each stub logs (name, r0..r3 [, 5th stack arg]) and returns.
Compared between stock asm and the C build: the stub-call log, peripheral write/read logs, SRAM
afterwards, r0 and how the call ended. The LCD blit being stubbed, ui_fire_anim_step / ui_puff_anim_step are
compared exactly here (their equiv.py difference is only the blit's stack-buffer address).
"""
import sys, os, struct, argparse, re, glob, importlib.util
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
from equiv import Emu, R, build, symbols, load_image, fill, RET_MAGIC, SP0, RAM_CMP
from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import *

STUBS = {   # name -> number of register args logged, +stack word if 5
    'delay_loop': 1, 'lcd_draw_xflash': 5, 'chg_disable': 0, 'meas_sample4': 0, 'chg_enable': 0,
    'lcd_power_on_step': 0, 'NVIC_SystemReset': 0,
}


def w32(uc, a, v): uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))
def w16(uc, a, v): uc.mem_write(a, struct.pack('<H', v & 0xFFFF))
def w8(uc, a, v):  uc.mem_write(a, bytes([v & 0xFF]))


def scenario(uc, r):
    p = lambda: r.random() < 0.8
    # battery ADC (V = raw * 0.001465; 3.4 V = 2320.8, 4.0 V = 2730.4) and Vrefint LSB (10 uV units)
    a = r.choice([r.randrange(1800, 3000), 2320, 2321, 2730, 2731, 2048, 2867, r.getrandbits(12), r.getrandbits(16)])
    lsb = r.choice([r.randrange(60, 100), 80, 81, 1, 0, r.getrandbits(16), r.getrandbits(32)])
    t = r.random()
    if t < 0.5:     # coil node consistent with a resistance (also near the 0.6 / 3.0 ohm limits)
        R_ = r.choice([r.uniform(0.2, 5.0), 0.6, 0.6001, 0.5999, 3.0, 2.9999, 3.0001, r.uniform(0.55, 0.65),
                       r.uniform(2.9, 3.1), 9.9])
        b = int(a * R_ / (R_ + 0.028))
    elif t < 0.75:  # coil-node volts * 1e5 around 200000 (firing screen re-regulation)
        b = (200000 // max(1, 2 * (lsb & 0xFFFF))) + r.randrange(-2, 3)
    else:
        b = r.choice([999, 1000, 1001, a, a + 1, r.getrandbits(12), r.getrandbits(16)])
    if p(): w16(uc, 0x20000034, a)
    if p(): w16(uc, 0x20000036, b)
    if p(): w32(uc, 0x20000144, lsb)
    # flags
    f7f = r.getrandbits(8)
    if r.random() < 0.6: f7f &= ~0x18
    w8(uc, 0x2000007F, f7f)
    w8(uc, 0x20000080, r.getrandbits(8) & (0xEF if r.random() < 0.6 else 0xFF))
    w8(uc, 0x20000081, r.getrandbits(8) & (0xBF if r.random() < 0.6 else 0xFF))
    # GPIOA / GPIOB input data (PA0 draw, PB2 USB)
    w32(uc, 0x40010810, r.getrandbits(32))
    w32(uc, 0x40010C10, r.getrandbits(32))
    # counters
    cnt = lambda: r.choice([0, 1, 2, 3, 14999, 15000, 15001, 19999, 20000, 20001, 0xFFF9, 0xFFFA, 0xFFFB,
                            r.getrandbits(16)])
    if p(): w16(uc, 0x20000164, cnt())
    if p(): w16(uc, 0x20000166, cnt())
    if p(): w16(uc, 0x20000142, r.choice([0, 298, 299, 300, 301, 302, 498, 499, 500, 501, 520, 0xFFFA,
                                          r.randrange(290, 520), r.getrandbits(16)]))
    if p(): w8(uc, 0x2000005E, r.choice([0, 1, 50, 99, 100, 101, r.randrange(0, 101), r.getrandbits(8)]))
    if p(): w8(uc, 0x2000005F, r.choice([0, 1, 50, 99, 100, 101, r.randrange(0, 101), r.getrandbits(8)]))
    if p(): w16(uc, 0x2000005A, r.choice([0, 29, 30, 31, r.getrandbits(16)]))
    if p(): w8(uc, 0x20000008, r.randrange(0, 12))
    if p(): w8(uc, 0x20000077, r.choice([13, 13, 12, 14, 0, r.getrandbits(8)]))
    if p(): w8(uc, 0x20000124, r.randrange(0, 9))
    if p(): w16(uc, 0x20000126, r.choice([0, 3, 9, 10, 30, 59999, 60000, 60001, r.getrandbits(16)]))
    if p(): w16(uc, 0x20000128, r.choice([0, 1, 2, 199, 200, 201, r.getrandbits(16)]))
    if p(): w16(uc, 0x20000154, r.choice([0, 1, 4000, 4001, 4002, r.getrandbits(16)]))
    if p(): w16(uc, 0x2000013C, r.choice([0, 1, 100, 904, 905, 906, r.randrange(0, 906), r.getrandbits(16)]))
    if p(): w16(uc, 0x20000140, r.choice([0, 1, r.getrandbits(16)]))
    if p(): w8(uc, 0x20000028, r.randrange(0, 18))
    if p(): w8(uc, 0x20000029, r.randrange(0, 11))
    if p(): w8(uc, 0x2000003A, r.randrange(0, 10))
    if p(): w16(uc, 0x20000004, r.choice([0, 10660, 10661, 10662, r.getrandbits(16)]))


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
            if n == 'delay_loop':
                args = [args[0] & 0xFFFF]
            if k == 5:
                args.append(struct.unpack('<I', bytes(uc.mem_read(uc.reg_read(UC_ARM_REG_SP), 4)))[0])
            self.calls.append((n, tuple(args)))
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        for a in self.stub_at:
            self.uc.hook_add(UC_HOOK_CODE, on_code, begin=a, end=a)

    def run2(self, seed, entry, args, limit):
        uc, r = self.uc, R(seed)
        uc.mem_write(0x08000000, self.image)
        uc.mem_write(0x20000000, fill(r, 0x2000, True))
        blob = fill(r, 0x400 * len(self.BLOCKS), True)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        rs = R(seed ^ 0x1234)
        scenario(uc, rs)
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
        print('%-26s %s %d/%d  endings %s  stub-calls %d' % (f, 'OK  ' if not fails else 'FAIL', fails, a.n,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items())), ncalls))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        bad += fails > 0
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
