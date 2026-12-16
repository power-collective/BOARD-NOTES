#!/usr/bin/env python3
"""ui_cov.py -- directed equivalence for src/ui.c (run from the decomp dir; V=a|g1|w).

    V=a $PY tools/ui_cov.py [-n 1500] [fn ...]

Same emulator and comparison as tools/equiv.py, with two differences:
  1. the UI state variables are planted at their real values / around every threshold the code
     tests (screen timer 1/2/10/35/1250/2000/2500/3000/3500, logo pacing 35/36, frame 28/29,
     divider 350/501/51, debounce 20/200, battery icon 0..10, usage counter vs saved, LCD state 13);
  2. a value written to a peripheral that lies in the stack window 0x20001C00..0x20001FFF is
     replaced by 'STACK' before comparing. The image blitter (lcd lcd_blit_xflash) programs a DMA
     channel memory address (0x40020064) with the address of a buffer on its own stack; gcc frames
     are 8 bytes bigger than ARMCC's in a 5-argument caller (outgoing args rounded to 8), so that
     pointer moves although the behaviour is identical. Nothing else is masked; the byte such a
     stack-sourced DMA transfer would send is logged in its place (as in lcd_cov.py).
  3. DMA INTSTS has TC3/TC5 set and SPI1/SPI2 STS say TE|RNE, not busy (90 % of trials), SPI2 DAT
     reads 0 (NOR not busy), wait_ms (blocking delay) returns at once: blits run to the end.
"""
import sys, os, random, struct, argparse, re
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
os.chdir(os.path.dirname(HERE))
import equiv as E
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_LR

CFILE = 'src/ui.c'
U8, U16, U32 = 1, 2, 4


def rr(r, *opts):
    return r.choice(opts)


def plant(r):
    return {
        0x20000016: (U16, rr(r, 0, 1, 2, 3, 10, 11, 35, 36, 37, 1249, 1250, 1251, 1749, 1750, 1751, 2000, 2001,
                              2499, 2500, 2501, 2999, 3000, 3001, 3499, 3500, 3501, r.randrange(0, 4000))),
        0x2000007f: (U8, r.getrandbits(8)),
        0x20000080: (U8, r.getrandbits(8)),
        0x20000081: (U8, r.getrandbits(8)),
        0x20000082: (U8, r.getrandbits(8)),
        0x20000008: (U8, rr(r, 0, 1, 4, 5, 6, 7, 8, 9, 10, 11, r.randrange(0, 12))),
        0x2000002c: (U16, rr(r, 0, 34, 35, 36, 37, r.randrange(0, 60))),
        0x2000002a: (U8, rr(r, 0, 1, 27, 28, 29, 30, r.randrange(0, 31))),
        0x20000028: (U8, r.randrange(0, 17)),
        0x20000029: (U8, r.randrange(0, 10)),
        0x2000001c: (U16, rr(r, 0, 348, 349, 350, 351, r.randrange(0, 400))),
        0x2000001e: (U16, rr(r, 0, 499, 500, 501, r.randrange(0, 520))),
        0x20000014: (U16, rr(r, 0, 19, 20, 21, 199, 200, 201, r.randrange(0, 210))),
        0x20000019: (U8, rr(r, 0, 1)),
        0x2000001a: (U8, r.randrange(0, 11)),
        0x20000030: (U16, rr(r, 0, 49, 50, 51, 52, r.randrange(0, 60))),
        0x20000077: (U8, rr(r, 13, 13, 12, r.randrange(0, 15))),
        0x20000078: (U16, r.randrange(0, 200)),
        0x20000138: (U8, rr(r, 0, 1, 2, 10, r.randrange(0, 11))),
        0x2000013a: (U8, r.randrange(0, 8)),
        0x20000158: (U32, rr(r, 0, 37999, 38000, 227999, 228000, 300000, r.randrange(0, 240000))),
        0x20000058: (U16, 0),                       # SPI/DMA watchdog counter: keep polls from resetting
    }


def periph(r):
    p = {}
    if r.random() < 0.9:
        isr = (1 << 9) | (1 << 17)
        if r.random() < 0.5:
            isr |= r.getrandbits(32)
        p[0x40020000] = (U32, isr)
    for spi in (0x40012008, 0x40014408):
        if r.random() < 0.9:
            p[spi] = (U16, 0x0003)
    return p


def hooks(emu, syms):
    def delay(uc, a, size, _):
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
    emu.uc.hook_add(UC_HOOK_CODE, delay, begin=syms['wait_ms'] & ~1, end=syms['wait_ms'] & ~1)

    def flash_idle(uc, acc, addr, size, value, _):
        uc.mem_write(0x4001440C, b'\0\0')
    emu.uc.hook_add(UC_HOOK_MEM_READ, flash_idle, begin=0x4001440C, end=0x4001440D)

    def dma_byte(uc, acc, addr, size, value, _):
        if 0x20001C00 <= value < 0x20002000:
            emu.wlog.append(('byte', 1, uc.mem_read(value, 1)[0]))
    emu.uc.hook_add(UC_HOOK_MEM_WRITE, dma_byte, begin=0x40020000, end=0x400200FF)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('funcs', nargs='*')
    ap.add_argument('-n', type=int, default=1500)
    ap.add_argument('--limit', type=int, default=200000)
    a = ap.parse_args()
    src = open(CFILE).read()
    replaced = re.search(r'REPLACES:(.*?)\*/', src, re.S).group(1).split()
    voids = set(n for n in replaced if re.search(r'^\s*void\s+' + n + r'\s*\(', src, re.M))
    funcs = a.funcs or replaced
    da, db = E.build(CFILE)
    sa, sb = E.symbols(da + '/app.elf'), E.symbols(db + '/app.elf')
    ea, eb = E.Emu(E.load_image(da)), E.Emu(E.load_image(db))
    hooks(ea, sa); hooks(eb, sb)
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
            u = struct.unpack_from('<I', b, 0x158)[0]       # saved counter: often equal to the live one
            if r.random() < 0.5:
                struct.pack_into('<I', b, 0x15c, u)
        elif n == nper:
            for ad, (sz, v) in pov.items():
                o = E.Emu.BLOCKS.index(ad & ~0x3FF) * 0x400 + (ad & 0x3FF)
                b[o:o + sz] = v.to_bytes(sz, 'little')
        return bytes(b)
    E.fill = fill

    def norm(wlog, rev):
        out = []
        for (x, n, v) in wlog:
            if x == 'byte':
                pass
            elif 0x20001C00 <= v < 0x20002000:
                v = 'STACK'
            elif isinstance(v, int) and E.APP <= v < 0x08010000 and rev.get(v & ~1):
                v = rev[v & ~1]
            out.append((x, n, v))
        return out

    bad_total = 0
    for f in funcs:
        fails, first, ends = 0, None, {}
        for t in range(a.n):
            seed = 4242000 + t
            r = random.Random(seed)
            ovr.clear(); ovr.update(plant(r))
            pov.clear(); pov.update(periph(r))
            gen = args_ui.ARGS.get(f)
            args = gen(E.R(seed ^ 0x5A5A)) if gen else []
            bias = t % 4 != 3
            A = ea.run(seed, sa[f], args, a.limit, bias)
            B = eb.run(seed, sb[f], args, a.limit, bias)
            ends[A.end.split(':')[0]] = ends.get(A.end.split(':')[0], 0) + 1
            why = []
            if A.end != B.end and not (A.end.startswith('fault') and B.end.startswith('fault')):
                why.append('end %s vs %s' % (A.end, B.end))
            if A.end == B.end == 'return' and f not in voids and A.r0 != B.r0:
                why.append('r0 %x vs %x' % (A.r0, B.r0))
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
                    first = (t, why, {hex(k): v[1] for k, v in ovr.items()})
        print('%-14s %s %d/%d   endings %s' % (f, 'OK  ' if not fails else 'FAIL', fails, a.n,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        bad_total += fails > 0
    sys.exit(1 if bad_total else 0)


if __name__ == '__main__':
    main()
