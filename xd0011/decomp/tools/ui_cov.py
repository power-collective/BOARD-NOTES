#!/usr/bin/env python3
"""ui_cov.py -- directed equivalence for src/ui.c (run from the decomp dir; V=m1).

    V=m1 $PY tools/ui_cov.py [-n 1500] [fn ...]

Same emulator and comparison as tools/equiv.py, with these differences:
  1. the UI state is planted at real values / around every threshold the code tests: screen 0..15,
     screen timer 0..5/10/11/1249..1251/2499..2501/2999..3001, first-pass and firing flags, LCD state 13,
     battery gauge 0..7 with the battery voltage (float ram_12c) just below / at / above each of the 13
     hysteresis thresholds, click counter 0..6 / window / 48..50 ticks, power mode 0/1, coil-sense ADC
     words around the 200000 limit, puff length, usage counters;
  2. GPIOA PID (PA3 MIC, PA7 button) and GPIOB PID (PB1 charger) bits are chosen per trial;
  3. r4..r7 at entry are random per trial (equal in both builds): catches callee-saved register use,
     (draw_exti_init's once-stale GPIO_Current/GPIO_Alternate are now pinned, include/stale.h);
  4. a value written to a peripheral that lies in the stack window 0x20001C00..0x20001FFF is replaced
     by 'STACK' before comparing (the blitter programs a DMA memory address with a pointer to its own
     stack; gcc frames are 8 bytes bigger than ARMCC's in some callers). Nothing else is masked; the
     byte such a stack-sourced DMA would send is logged in its place;
  5. DMA INTSTS has every flag set and SPI1/SPI2 STS say TE|RNE, not busy (90 % of trials), SPI2 DAT
     reads 0 (NOR not busy), the SPI/DMA watchdog counter ram_05c is 0, wait_ms returns at once.
"""
import sys, os, random, struct, argparse, re
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
os.chdir(os.path.dirname(HERE))
import equiv as E
import stale_plant
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, \
    UC_ARM_REG_R7

CFILE = 'src/ui.c'
U8, U16, U32 = 1, 2, 4

VTH = [3.5, 3.54, 3.6, 3.64, 3.7, 3.74, 3.76, 3.8, 3.84, 3.88, 3.94, 3.98, 4.12]


def rr(r, *opts):
    return r.choice(opts)


def fbits(x):
    return struct.unpack('<I', struct.pack('<f', x))[0]


def volts(r):
    c = r.random()
    if c < 0.8:
        v = r.choice(VTH)
        return fbits(v + r.choice([-0.01, -1e-6, 0.0, 1e-6, 0.01]))
    if c < 0.95:
        return fbits(r.uniform(3.0, 4.3))
    return r.choice([0x7FC00000, 0xFFC00000, 0x7F800000, r.getrandbits(32)])


def plant(r):
    return {
        0x20000006: (U8, rr(r, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, r.randrange(0, 256))),
        0x2000000E: (U16, rr(r, 0, 1, 2, 3, 4, 5, 10, 11, 1249, 1250, 1251, 2499, 2500, 2501, 2999, 3000, 3001,
                              r.randrange(0, 4000))),
        0x20000019: (U8, r.getrandbits(8)),
        0x2000001B: (U8, r.getrandbits(8)),
        0x2000001C: (U8, r.getrandbits(8)),
        0x20000026: (U8, r.randrange(0, 60)),
        0x20000027: (U8, r.randrange(0, 70)),
        0x2000005C: (U16, 0),                      # SPI/DMA poll watchdog: keep polls from resetting
        0x20000069: (U8, rr(r, 13, 13, 13, 12, r.randrange(0, 15))),
        0x2000006A: (U16, r.randrange(0, 60)),
        0x20000110: (U8, rr(r, 0, 1, 2, 3, 4, 5, 6, 7, r.randrange(0, 256))),
        0x200000CC: (U8, rr(r, 0, 1, 2, 3, 4, 5, 6, 7)),
        0x2000012C: (U32, volts(r)),
        0x200000F0: (U8, rr(r, 0, 1, 2, 4, 5, 6)),
        0x200000F2: (U8, rr(r, 0, 1, 1, 1, 2)),
        0x200000F4: (U16, rr(r, 0, 1, 48, 49, 50, 51, r.randrange(0, 100))),
        0x20000140: (U8, rr(r, 0, 1, r.getrandbits(8))),
        0x20000141: (U8, rr(r, 0, 1)),
        0x20000142: (U8, rr(r, 0, 1)),
        0x20000034: (U16, r.randrange(0, 4096)),   # ADC words (coil sense / vbat)
        0x20000036: (U16, r.randrange(0, 4096)),
        0x20000038: (U16, rr(r, 0, 2048, 2253, 2560, 2867, r.randrange(0, 4096))),
        0x2000011C: (U32, rr(r, 0, 1, 24, 48, 49, 50, 100, r.randrange(0, 200))),
        0x20000114: (U16, r.randrange(0, 1100)),
        0x20000118: (U16, r.randrange(0, 1100)),
        0x20000134: (U32, r.randrange(0, 400000)),
        0x20000148: (U16, r.getrandbits(16)),
    }


def periph(r):
    p = {}
    if r.random() < 0.9:
        p[0x40020000] = (U32, 0x0FFFFFFF)
    for spi in (0x40012008, 0x40014408, 0x40013008, 0x40003808):
        if r.random() < 0.9:
            p[spi] = (U16, 0x0003)
    p[0x40010810] = (U32, r.getrandbits(32))          # GPIOA PID: PA3 MIC, PA7 button
    p[0x40010C10] = (U32, r.getrandbits(32))          # GPIOB PID: PB1 charger
    return p


def hooks(emu, syms, regs):
    def delay(uc, a, size, _):
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
    w = syms['wait_ms'] & ~1
    emu.uc.hook_add(UC_HOOK_CODE, delay, begin=w, end=w)

    def flash_idle(uc, acc, addr, size, value, _):
        uc.mem_write(0x4001440C, b'\0\0')
    emu.uc.hook_add(UC_HOOK_MEM_READ, flash_idle, begin=0x4001440C, end=0x4001440D)

    def dma_byte(uc, acc, addr, size, value, _):
        if 0x20001C00 <= value < 0x20002000:
            emu.wlog.append(('byte', 1, uc.mem_read(value, 1)[0]))
    emu.uc.hook_add(UC_HOOK_MEM_WRITE, dma_byte, begin=0x40020000, end=0x400200FF)

    def at_entry(uc, a, size, _):
        if emu.first:
            emu.first = False
            for reg, v in zip((UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7), regs):
                uc.reg_write(reg, v)
    emu.at_entry = at_entry


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('funcs', nargs='*')
    ap.add_argument('-n', type=int, default=1500)
    ap.add_argument('--limit', type=int, default=300000)
    a = ap.parse_args()
    src = open(CFILE).read()
    replaced = re.search(r'REPLACES:(.*?)\*/', src, re.S).group(1).split()
    voids = set(n for n in replaced if re.search(r'^\s*(__attribute__\(\(\w+\)\)\s*)?void\s+' + n + r'\s*\(',
                                                  src, re.M))
    funcs = a.funcs or replaced
    da, db = E.build(CFILE)
    sa, sb = E.symbols(da + '/app.elf'), E.symbols(db + '/app.elf')
    ea, eb = E.Emu(E.load_image(da)), E.Emu(E.load_image(db))
    stale_plant.install_build(ea.uc, da); stale_plant.install_build(eb.uc, db)   # pinned values, stale.h
    regs = [0, 0, 0, 0]
    hooks(ea, sa, regs); hooks(eb, sb, regs)
    rev_a = {v & ~1: k for k, v in sa.items() if E.APP <= v < 0x08010000}
    rev_b = {v & ~1: k for k, v in sb.items() if E.APP <= v < 0x08010000}
    import args_ui
    ovr, pov = {}, {}
    orig_fill = E.fill
    nper = 0x400 * len(E.Emu.BLOCKS)

    def fill(r, n, bias):
        b = bytearray(orig_fill(r, n, bias))
        if n == 0x2000:
            for ad, (sz, v) in ovr.items():
                b[ad - 0x20000000:ad - 0x20000000 + sz] = v.to_bytes(sz, 'little')
        elif n == nper:
            for ad, (sz, v) in pov.items():
                o = E.Emu.BLOCKS.index(ad & ~0x3FF) * 0x400 + (ad & 0x3FF)
                b[o:o + sz] = v.to_bytes(sz, 'little')
        return bytes(b)
    E.fill = fill

    def norm(wlog, rev):
        # rev=None: only mask stack values (raw comparison); else also name code addresses
        out = []
        for (x, n, v) in wlog:
            if x == 'byte':
                pass
            elif 0x20001C00 <= v < 0x20002000:
                v = 'STACK'
            elif rev and isinstance(v, int) and E.APP <= v < 0x08010000 and rev.get(v & ~1):
                v = rev[v & ~1]
            out.append((x, n, v))
        return out

    bad_total = 0
    for f in funcs:
        fails, first, ends = 0, None, {}
        hk = [(emu, emu.uc.hook_add(UC_HOOK_CODE, emu.at_entry, begin=syms[f] & ~1, end=syms[f] & ~1))
              for emu, syms in ((ea, sa), (eb, sb))]
        for t in range(a.n):
            seed = 7311000 + t
            r = random.Random(seed)
            ovr.clear(); ovr.update(plant(r))
            pov.clear(); pov.update(periph(r))
            regs[:] = [r.getrandbits(32) for _ in range(4)]
            gen = args_ui.ARGS.get(f)
            args = gen(E.R(seed ^ 0x5A5A)) if gen else []
            bias = t % 4 != 3
            res = []
            for emu, syms in ((ea, sa), (eb, sb)):
                emu.first = True
                res.append(emu.run(seed, syms[f], args, a.limit, bias))
            A, B = res
            ends[A.end.split(':')[0]] = ends.get(A.end.split(':')[0], 0) + 1
            why = []
            if A.end != B.end and not (A.end.startswith('fault') and B.end.startswith('fault')):
                why.append('end %s vs %s' % (A.end, B.end))
            if A.end == B.end == 'return' and f not in voids and A.r0 != B.r0:
                why.append('r0 %x vs %x' % (A.r0, B.r0))
            wa, wb = norm(A.wlog, None), norm(B.wlog, None)
            if wa != wb:                   # equal raw values are equal; otherwise allow moved code addresses
                wa, wb = norm(A.wlog, rev_a), norm(B.wlog, rev_b)
            ra, rb = A.rlog, B.rlog
            if 'limit' in (A.end, B.end):
                k = min(len(wa), len(wb)); wa, wb = wa[:k], wb[:k]
                k = min(len(ra), len(rb)); ra, rb = ra[:k], rb[:k]
            if wa != wb:
                k = next((i for i in range(min(len(wa), len(wb))) if wa[i] != wb[i]), min(len(wa), len(wb)))
                why.append('MMIO write #%d: %s vs %s' % (k, wa[k] if k < len(wa) else '-', wb[k] if k < len(wb) else '-'))
            if ra != rb:
                why.append('MMIO reads differ')
            if A.end == B.end == 'return' and A.ram != B.ram:
                d = [o for o in range(0, len(A.ram), 4) if A.ram[o:o + 4] != B.ram[o:o + 4]]
                why.append('RAM ' + ' '.join('%08x' % (0x20000000 + o) for o in d[:4]))
            if why:
                fails += 1
                if first is None:
                    first = (t, why)
        for emu, h in hk:
            emu.uc.hook_del(h)
        print('%-24s %s %d/%d   endings %s' % (f, 'OK  ' if not fails else 'FAIL', fails, a.n,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        bad_total += fails > 0
    print('ui_cov: %d/%d functions OK' % (len(funcs) - bad_total, len(funcs)))
    sys.exit(1 if bad_total else 0)


if __name__ == '__main__':
    main()
