"""Directed equivalence for src/display.c + src/ui.c (BD0084).

equiv.py's emulator with the display/UI state forced into its real ranges: every animation
counter at, around and between its thresholds (and on the 10/15 ms step grid), fade levels
0..101 and random, each g_mode / screen id / scan phase, battery % around 100, the full-charge
timer around 600 s / 1e6, PWM counters around the wrap. Both C files are linked together
(build/eq_dispui), so C calls C. For every function it also reports the stock instruction
coverage reached by the directed trials (in the baseline image).

Two extra checks:
  * fplib: for every byte 0..255 and every constant the UI uses (0.1 0.3 0.5 0.6 1.0), the stock
    ARMCC chain ui2d -> dmul -> d2uiz (fn_0800025c, fn_0800018c, fn_08000278) gives the same
    double bits and the same integer as libgcc's __aeabi_i2d -> __aeabi_dmul -> __aeabi_d2uiz in
    the C build;
  * sweep: every fade function run with every level 1..255 on a step tick, g_mode 1 and 2.

    $PY tools/equiv.py src/ui.c -n 1        # builds build/baseline
    $PY tools/ui_cov.py [N]
"""
import sys, os, re, random, struct, subprocess
sys.path.insert(0, 'tools')
import equiv as E
from unicorn import UcError, UC_HOOK_CODE
from unicorn.arm_const import *

subprocess.run('make --no-print-directory BASELINE=1 BUILD=build/baseline build/baseline/app.bin',
               shell=True, check=True, capture_output=True)
subprocess.run('make --no-print-directory CSRC="src/rt.c src/display.c src/ui.c" BUILD=build/eq_dispui '
               'build/eq_dispui/app.bin', shell=True, check=True, capture_output=True)
ia = E.load_image('build/baseline'); ib = E.load_image('build/eq_dispui')
sa = E.symbols('build/baseline/app.elf'); sb = E.symbols('build/eq_dispui/app.elf')
ea, eb = E.Emu(ia), E.Emu(ib)

U8, U16, U32 = 1, 2, 4
MODE, SYSF, BATT, IDLE = 0x200000F6, 0x200000F0, 0x2000011E, 0x200000F8
CP, CP_MS, PHASE = 0x20000BEC, 0x20000BF4, 0x20000778


def stock_insns():
    """instruction addresses of every stock function, from the '@ 0800xxxx  hhhh' comments"""
    out, cur = {}, None
    for ln in open('src/fw.S'):
        m = re.match(r'^(\w+):\s*$', ln)
        if m and not m.group(1).startswith('L_'):
            cur = m.group(1); out[cur] = set(); continue
        if ln.startswith('#endif'):
            cur = None; continue
        m = re.search(r'@ (0800[0-9a-f]{4})\s+[0-9a-f]{4}', ln)
        if cur and m and not re.match(r'\s*\.(word|byte|hword)', ln):
            out[cur].add(int(m.group(1), 16))
    return out

INSNS = stock_insns()


def run(emu, seed, entry, args, ovr, cover=None, limit=600000):
    uc, r = emu.uc, E.R(seed)
    uc.mem_write(E.FLASH[0], emu.image)
    uc.mem_write(0x1FFF0000, E.fill(r, 0x1000, False))
    ram = bytearray(E.fill(r, 0x2000, True))
    for a_, v_ in E.HANDLE_FIXUPS.items():
        ram[a_ - 0x20000000:a_ - 0x20000000 + 4] = struct.pack('<I', v_)
    for a, (sz, v) in ovr.items():
        ram[a - 0x20000000:a - 0x20000000 + sz] = (v & ((1 << 8 * sz) - 1)).to_bytes(sz, 'little')
    uc.mem_write(0x20000000, bytes(ram))
    blob = E.fill(r, 0x400 * len(emu.BLOCKS), True)
    for i, base in enumerate(emu.BLOCKS):
        uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
    emu.wlog, emu.rlog = [], []
    for i, reg in enumerate([UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]):
        uc.reg_write(reg, args[i] if i < len(args) else 0)
    for reg in (UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7):
        uc.reg_write(reg, 0xDEAD0000)
    uc.reg_write(UC_ARM_REG_SP, E.SP0)
    uc.reg_write(UC_ARM_REG_LR, E.RET_MAGIC | 1)
    h = None
    if cover is not None:
        h = uc.hook_add(UC_HOOK_CODE, lambda u, a, s, d: cover.add(a), begin=min(INSNS_F), end=max(INSNS_F))
    end = 'return'
    try:
        uc.emu_start(entry | 1, E.RET_MAGIC, count=limit)
        if uc.reg_read(UC_ARM_REG_PC) & ~1 != E.RET_MAGIC:
            end = 'limit'
    except UcError:
        end = 'fault'
    if h is not None:
        uc.hook_del(h)
    return (end, list(emu.wlog), list(emu.rlog),
            bytes(uc.mem_read(E.RAM_CMP[0], E.RAM_CMP[1] - E.RAM_CMP[0])), uc.reg_read(UC_ARM_REG_R0))


def pick(r, *o):
    return r.choice(o)

def near(r, *pts):
    return max(0, r.choice(pts) + r.choice([-1, 0, 1]))

def grid(r, step, hi):            # one tick before a step: the call makes it a multiple of step
    return step * r.randrange(0, hi // step + 2) - 1

def lvl(r):
    return pick(r, 0, 1, 2, 99, 100, 101, 102, 255, r.randrange(0, 102), r.getrandbits(8))

def mode(r):
    return pick(r, 0, 1, 2, 1, 2, 3, 0xFF)

def batt(r):
    return pick(r, 0, 9, 10, 99, 100, 100, 101, 150, r.randrange(0, 102))

def M(*parts):
    d = {}
    for p in parts:
        d.update(p)
    return d

def common(r):
    return {MODE: (U8, mode(r)), BATT: (U16, batt(r)), SYSF: (U32, r.getrandbits(32) & ~0x20 | pick(r, 0, 0x20))}

def ctr(r, addr, step, hi, *pts):
    return {addr: (U16, pick(r, grid(r, step, hi), grid(r, step, hi), near(r, *pts), near(r, *pts),
                            near(r, *pts), r.randrange(0, hi + 5), 0xFFFF))}

def cp_state(r):
    return {CP: (U8, pick(r, 0, 1, 2, 3, 4, 5, 6, r.getrandbits(8))),
            CP_MS: (U16, pick(r, near(r, 0, 1, 499, 500, 1000, 1500, 2000, 2001, 4999, 5000),
                              2000 * r.randrange(0, 3) + pick(r, 0, 499, 999, 1499),
                              100 * r.randrange(0, 17) - 1, r.randrange(0, 5100)))}

SPEC = {
    # ---- display.c
    'fn_08006244': (lambda r: M(common(r), cp_state(r)), None),
    'fn_08006634': (lambda r: {PHASE: (U8, pick(r, 0, 1, 2, 3, 4, 5, 6, 0xFF)),
                               0x20000774: (U16, pick(r, 0x8000, 0x8000, r.getrandbits(16))),
                               0x20000776: (U16, pick(r, 0x0078, 0x0078, r.getrandbits(16)))}, None),
    'fn_08006574': (lambda r: {}, None),
    'fn_08004ccc': (lambda r: {0x20000146: (U8, pick(r, 18, 19, 20, 21, 0xFF, r.getrandbits(8))),
                               0x2000010C: (U32, pick(r, 0, 1, 64999, 65000, 65001, r.getrandbits(32))),
                               PHASE: (U8, r.randrange(0, 7))},
                    lambda r: [pick(r, 0x20000788, 0x20000788, 0x20000C38)]),
    'TIM1_BRK_UP_TRG_COM_IRQHandler': (lambda r: {
        0x2000077A: (U8, pick(r, 0, 1, 98, 99, 100, 0xFF, r.getrandbits(8))),
        0x2000077E: (U8, pick(r, 0, 1, 98, 99, 100, 0xFF, r.getrandbits(8))),
        **{0x20000782 + i: (U8, pick(r, 0, 1, 50, 99, 100, 101, r.getrandbits(8))) for i in range(6)}}, None),
    'fn_08006190': (lambda r: {}, lambda r: [pick(r, 0, 5, 9, 10, 42, 99, 100, 101), pick(r, 0, 1, 0xFF, 0xFFFFFFFF)]),
    # ---- ui.c
    'fn_0800120c': (lambda r: M(common(r), ctr(r, 0x20000150, 15, 7200, 0, 1, 300, 1800, 2000, 2100, 3600,
                                                  3900, 5400, 5700, 7200),
                                {BATT: (U16, pick(r, 99, 100, 100, 101, batt(r))),
                                 SYSF: (U32, r.getrandbits(32) & ~0x20 | pick(r, 0, 0, 0, 0x20)),
                                 MODE: (U8, pick(r, 0, 1, 2, 1, 2, 1, 2, 3)),
                                 0x20000748: (U8, lvl(r)),
                                 0x2000015C: (U32, pick(r, 0, 599999, 600000, 600001, 999999, 1000000,
                                                        r.randrange(0, 1000002)))}), None),
    'fn_08001678': (lambda r: M(common(r), ctr(r, 0x2000014A, 15, 1600, 0, 1599, 1600),
                                {0x20000749: (U8, lvl(r)), 0x20000230: (U8, mode(r))}), None),
    'fn_08001950': (lambda r: M(common(r), ctr(r, 0x20000160, 15, 4001, 0, 1000, 2500, 4000, 4001),
                                {0x2000017D: (U8, pick(r, 0, 0, 0, 1)), 0x20000747: (U8, lvl(r))}), None),
    'fn_08001c10': (lambda r: M(common(r), ctr(r, 0x2000014A, 10, 1000, 0, 1000, 9000),
                                {0x2000074A: (U8, lvl(r))}), None),
    'fn_08001de4': (lambda r: M(common(r), ctr(r, 0x2000014A, 10, 1000, 0, 1000, 1100),
                                {0x2000074B: (U8, lvl(r)), 0x2000022B: (U8, lvl(r))}), None),
    'fn_08004f70': (lambda r: M(common(r), ctr(r, 0x2000015A, 10, 3500, 0, 500, 1500, 2500, 3500),
                                {0x2000017C: (U8, pick(r, 0, 0, 0, 1)), 0x20000746: (U8, lvl(r))}), None),
    'fn_08001fb0': (lambda r: M(common(r), cp_state(r),
                                ctr(r, 0x2000015A, 10, 3500, 0, 500, 1500, 2500, 3500),
                                {0x2000017C: (U8, pick(r, 0, 0, 1)), 0x20000746: (U8, lvl(r)),
                                 0x2000014A: (U16, pick(r, 0, grid(r, 15, 1600), 1600)),
                                 0x20000749: (U8, lvl(r)), 0x20000230: (U8, mode(r))}),
                    lambda r: [pick(r, 0, 1, 1, 4, 4, 2, 6, 7)]),
    'fn_08004f30': (lambda r: M(common(r), cp_state(r)), None),
    'fn_080018cc': (lambda r: {}, lambda r: [pick(r, 0, 5, 9, 10, 42, 99, 100, 101), pick(r, 0, 1, 0xFF, 0xFFFFFFFF)]),
}

# deterministic sweeps: every fade level on a step tick, both themes
SWEEP = {
    'fn_0800120c': lambda k, m: {MODE: (U8, m), BATT: (U16, 50), SYSF: (U32, 0),
                                 0x20000150: (U16, pick(random.Random(k), 1799, 3599, 5399, 7199)),
                                 0x20000748: (U8, k)},
    'fn_08001678': lambda k, m: {0x20000230: (U8, m), 0x2000014A: (U16, 14), 0x20000749: (U8, k)},
    'fn_08001950': lambda k, m: {MODE: (U8, m), 0x2000017D: (U8, 0),
                                 0x20000160: (U16, 1499 if k < 128 else 2999), 0x20000747: (U8, k)},
    'fn_08001c10': lambda k, m: {MODE: (U8, m), 0x2000014A: (U16, 9), 0x2000074A: (U8, k & 0x7F)},
    'fn_08001de4': lambda k, m: {MODE: (U8, m), 0x2000014A: (U16, 9), 0x2000074B: (U8, k)},
    'fn_08004f70': lambda k, m: {MODE: (U8, m), 0x2000017C: (U8, 0),
                                 0x2000015A: (U16, (999, 1999, 2999)[k % 3]), 0x20000746: (U8, k % 102)},
}


def same(A, B):
    return A[:4] == B[:4]


N = int(sys.argv[1]) if len(sys.argv) > 1 else 1500
any_bad = 0

# ---- fplib check
def call(emu, addr, args):
    uc = emu.uc
    for i, a in enumerate(args):
        uc.reg_write([UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3][i], a & 0xFFFFFFFF)
    uc.reg_write(UC_ARM_REG_SP, E.SP0); uc.reg_write(UC_ARM_REG_LR, E.RET_MAGIC | 1)
    uc.emu_start(addr | 1, E.RET_MAGIC, count=100000)
    return uc.reg_read(UC_ARM_REG_R0), uc.reg_read(UC_ARM_REG_R1)

ea.uc.mem_write(E.FLASH[0], ia); eb.uc.mem_write(E.FLASH[0], ib)
fbad = 0
for k in (0.1, 0.3, 0.5, 0.6, 1.0):
    kb = struct.unpack('<Q', struct.pack('<d', k))[0]
    for b in range(256):
        x = call(ea, sa['fn_0800025c'], [b, 0, 0, 0]); p = call(ea, sa['fn_0800018c'], [x[0], x[1], kb, kb >> 32])
        ia_ = call(ea, sa['fn_08000278'], [p[0], p[1]])[0]
        y = call(eb, sb['__aeabi_i2d'], [b]); q = call(eb, sb['__aeabi_dmul'], [y[0], y[1], kb, kb >> 32])
        ib_ = call(eb, sb['__aeabi_d2uiz'], [q[0], q[1]])[0]
        if x != y or p != q or ia_ != ib_ or ia_ != int(b * k):
            fbad += 1
print('%-30s %s %d/1280 (byte x {0.1,0.3,0.5,0.6,1.0}: stock fplib vs libgcc vs IEEE)' % (
    'fplib', 'OK  ' if not fbad else 'FAIL', fbad))
any_bad += fbad > 0

for f, (spec, argf) in SPEC.items():
    INSNS_F = INSNS[f]
    cov, bad, ends = set(), 0, {}
    for t in range(N):
        seed = 515100 + t
        r = random.Random(seed)
        ovr = spec(r)
        args = argf(r) if argf else []
        A = run(ea, seed, sa[f], args, ovr, cov)
        B = run(eb, seed, sb[f], args, ovr)
        ends[A[0]] = ends.get(A[0], 0) + 1
        if not same(A, B):
            bad += 1
            if bad == 1:
                why = [n for n, x, y in zip(('end', 'wlog', 'rlog', 'ram'), A[:4], B[:4]) if x != y]
                print('  first fail %s trial %d: %s  %s' % (f, t, why, {hex(k): v for k, v in ovr.items()}))
    nsw = 0
    if f in SWEEP:
        for m in (1, 2):
            for k in range(1, 256):
                ovr = SWEEP[f](k, m)
                A = run(ea, 7 * k + m, sa[f], [], ovr, cov)
                B = run(eb, 7 * k + m, sb[f], [], ovr)
                nsw += 1
                if not same(A, B):
                    bad += 1
                    if bad == 1:
                        print('  first sweep fail %s level %d mode %d' % (f, k, m))
    pct = 100.0 * len(cov & INSNS_F) / max(1, len(INSNS_F))
    print('%-30s %s %d/%d differ   stock coverage %5.1f%%   endings %s' % (
        f, 'OK  ' if not bad else 'FAIL', bad, N + nsw, pct, ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
    any_bad += bad > 0
sys.exit(1 if any_bad else 0)
