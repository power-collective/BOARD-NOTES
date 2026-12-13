"""Directed equivalence for src/ui.c: equiv.py's emulator with the UI state forced into its real
ranges (counters at and around every threshold, each g_mode / screen id, battery % around the
bar thresholds, the full-charge timer near 600 s) and the callee-saved r4..r7 randomised, so the
stale-register colour of fn_08001890 / fn_0800190c / fn_08001998 / fn_08004f00 is exercised.

    $PY tools/equiv.py src/ui.c -n 1      # builds build/eq_ui
    $PY tools/ui_cov.py [N]
"""
import sys, random, struct
sys.path.insert(0, 'tools')
import equiv as E
from unicorn import UcError
from unicorn.arm_const import *

ia = E.load_image('build/baseline'); ib = E.load_image('build/eq_ui')
sa = E.symbols('build/baseline/app.elf'); sb = E.symbols('build/eq_ui/app.elf')
ea, eb = E.Emu(ia), E.Emu(ib)

U8, U16, U32 = 1, 2, 4
MODE, FLAGS, USAGE, BATT = 0x200000F6, 0x200000F0, 0x20000114, 0x2000011E


def run(emu, seed, entry, args, ovr, regs, limit=400000):
    """equiv.Emu.run with RAM overrides and chosen r4..r7"""
    uc, r = emu.uc, E.R(seed)
    uc.mem_write(E.FLASH[0], emu.image)
    uc.mem_write(0x1FFF0000, E.fill(r, 0x1000, False))
    ram = bytearray(E.fill(r, 0x2000, True))
    for a, (sz, v) in ovr.items():
        ram[a - 0x20000000:a - 0x20000000 + sz] = (v & ((1 << 8 * sz) - 1)).to_bytes(sz, 'little')
    uc.mem_write(0x20000000, bytes(ram))
    blob = E.fill(r, 0x400 * len(emu.BLOCKS), True)
    for i, base in enumerate(emu.BLOCKS):
        uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
    emu.wlog, emu.rlog = [], []
    for i, reg in enumerate([UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]):
        uc.reg_write(reg, args[i] if i < len(args) else 0)
    for reg, v in zip((UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7), regs):
        uc.reg_write(reg, v)
    uc.reg_write(UC_ARM_REG_SP, E.SP0)
    uc.reg_write(UC_ARM_REG_LR, E.RET_MAGIC | 1)
    end = 'return'
    try:
        uc.emu_start(entry | 1, E.RET_MAGIC, count=limit)
        if uc.reg_read(UC_ARM_REG_PC) & ~1 != E.RET_MAGIC:
            end = 'limit'
    except UcError as e:
        end = 'fault'
    return (end, emu.wlog, emu.rlog, bytes(uc.mem_read(*E.RAM_CMP[:1], E.RAM_CMP[1] - E.RAM_CMP[0])),
            uc.reg_read(UC_ARM_REG_R0), [uc.reg_read(x) for x in (UC_ARM_REG_R4, UC_ARM_REG_R5,
                                                                    UC_ARM_REG_R6, UC_ARM_REG_R7)])


def pick(r, *opts):
    return r.choice(opts)

def batt(r):
    return pick(r, 0, 1, 19, 20, 21, 39, 40, 41, 59, 60, 61, 79, 80, 81, 99, 100, 101, 150, r.randrange(0, 102))

def usage(r):
    return pick(r, 0, 80000, 80001, 80000 + 23000 * r.randrange(0, 105) + pick(r, -1, 0, 1), r.randrange(0, 3000000))

def mode(r):
    return pick(r, 0, 1, 2, 3, 0xFF, 1, 2)

def around(r, *pts):
    p = r.choice(pts)
    return max(0, p + r.choice([-1, 0, 1]))

def merge(a, b):
    a.update(b)
    return a

def common(r):
    return {MODE: (U8, mode(r)), BATT: (U16, batt(r)), USAGE: (U32, usage(r)), FLAGS: (U32, r.getrandbits(32))}

SPEC = {
    'fn_08000b68': lambda r: {BATT: (U16, batt(r)), 0x20000168: (U16, pick(r, around(r, 0, 1000, 2000), r.randrange(0, 2100), 0xFFFF))},
    'fn_0800131c': lambda r: merge(common(r), {
        0x20000150: (U16, pick(r, around(r, 19, 39), r.randrange(0, 20))),
        BATT: (U16, pick(r, 100, 100, 100, batt(r))),
        0x2000015C: (U32, pick(r, 599999, 600000, 600001, 999999, 1000000, 0, r.randrange(0, 1000001))),
        0x20000168: (U16, r.randrange(0, 2100)),
        FLAGS: (U32, r.getrandbits(32) & ~0x20 | pick(r, 0, 0x20))}),
    'fn_08001818': lambda r: merge(common(r), {
        0x2000017D: (U8, pick(r, 0, 0, 0, 1)),
        0x20000160: (U16, pick(r, around(r, 0, 19, 3999, 4000), 20 * r.randrange(0, 201) - 1, r.randrange(0, 4100)))}),
    'fn_08001890': lambda r: merge(common(r), {
        0x2000014A: (U16, pick(r, around(r, 0, 1, 2099, 2100), r.randrange(0, 2101)))}),
    'fn_0800190c': lambda r: merge(common(r), {
        0x2000014C: (U16, pick(r, around(r, 0, 999, 1000, 1099, 1100), r.randrange(0, 1102)))}),
    'fn_08001998': lambda r: common(r),
    'fn_08004f00': lambda r: merge(common(r), {
        0x2000017C: (U8, pick(r, 0, 0, 0, 1)),
        0x2000015A: (U16, pick(r, around(r, 0, 99, 100, 599, 600, 699, 700, 1499, 1500), r.randrange(0, 1502)))}),
    'fn_080015ac': lambda r: merge(common(r), {
        0x2000014A: (U16, pick(r, 100 * r.randrange(0, 32), around(r, 0, 2900, 3000), r.randrange(0, 3200)))}),
    'fn_080019c4': lambda r: merge(common(r), {
        0x2000014A: (U16, pick(r, 100 * r.randrange(0, 32), r.randrange(0, 3200))),
        0x2000017C: (U8, pick(r, 0, 0, 1)),
        0x2000015A: (U16, r.randrange(0, 1502))}),
    'fn_08004ea8': lambda r: common(r),
    'fn_08005ab8': lambda r: common(r),
    'fn_0800507c': lambda r: common(r),
    'fn_080016a4': lambda r: common(r),
}
ARGS = {
    'fn_080019c4': lambda r: [pick(r, 0, 1, 1, 1, 4, 4, 4, 2, 3, 5, 6, 7, 8)],
    'fn_08005ab8': lambda r: [pick(r, 0, 0xFF, 100)],
    'fn_0800507c': lambda r: [pick(r, 0, 0xFF, 100)],
    'fn_080016a4': lambda r: [pick(r, 0, 9, 10, 99, 100), pick(r, 0, 0xFF)],
}

N = int(sys.argv[1]) if len(sys.argv) > 1 else 2000
any_bad = 0
for f, spec in SPEC.items():
    bad, ends = 0, {}
    for t in range(N):
        seed = 424200 + t
        r = random.Random(seed)
        ovr = spec(r)
        args = ARGS[f](r) if f in ARGS else []
        regs = [pick(r, 0, 1, 2, 0x00FF1500, 0xFF00, r.getrandbits(32)) for _ in range(4)]
        A = run(ea, seed, sa[f], args, ovr, regs)
        B = run(eb, seed, sb[f], args, ovr, regs)
        ends[A[0]] = ends.get(A[0], 0) + 1
        if A[:4] != B[:4] or A[5] != B[5]:
            bad += 1
            if bad == 1:
                why = [n for n, x, y in zip(('end', 'wlog', 'rlog', 'ram'), A[:4], B[:4]) if x != y]
                if A[5] != B[5]: why.append('callee-saved regs')
                print('  first fail %s trial %d: %s  %s' % (f, t, why, {hex(k): v for k, v in ovr.items()}))
    print('%-14s %s %d/%d   endings %s' % (f, 'OK  ' if not bad else 'FAIL', bad, N,
                                          ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
    any_bad += bad > 0
sys.exit(1 if any_bad else 0)
