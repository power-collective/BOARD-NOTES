#!/usr/bin/env python3
"""main_cov.py -- directed equivalence test for src/main.c (board init + one main-loop pass).

    $PY tools/main_cov.py [-n 4000] [--init 1000] [--seed 1] [-v] [--missed]

Neither stock function returns: main_init ends by branching into the loop and the loop body ends in
"bl main_loop" (a far branch to its own top). So this harness cuts them at that point:
  init:  stock 0x080047a8 .. PC == 0x080057fa     C: 0x080047a8 (jump stub) .. PC == main_step
  pass:  stock 0x0800493a .. PC == 0x080057fa     C: main_step() .. return
Each trial starts both builds from the same state: the random fill of equiv.py, then planted values for
every state variable the loop branches on (counters at and around their thresholds, modes, button /
draw / charger flags, GPIO input bits). Compared: peripheral writes and read addresses in order, hidden
calls with their ARGC arguments, SRAM 0x20000000..0x200007FF afterwards, and how the run ended.

Hidden calls: like equiv.py (division / memcpy emulated, others return a pseudo-random r0), except
  * the return value is keyed only on the ARGC arguments (equiv.py hashes r0-r3, so leftovers in
    unused registers change it -- a test artefact for calls whose result is used);
  * ADC reads (0x08000C40 / 0x08000CF8) return realistic counts: VREFINT 1100..1800, else 0..4095.
Coverage: every stock instruction address in 0x080047a8..0x0800584f executed in any trial, against
all instruction addresses there (from src/fw.S).
"""
import os, sys, re, struct, hashlib, argparse
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import equiv
from equiv import Emu, R, fill, load_image, symbols, build, first_diff, HIDDEN, ARGC
from unicorn import UcError, UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.arm_const import *

import importlib.util, glob
for fn in sorted(glob.glob(os.path.join(HERE, 'args_*.py'))):
    spec = importlib.util.spec_from_file_location(os.path.basename(fn)[:-3], fn)
    mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(mod)
    ARGC.update(getattr(mod, 'ARGC', {}))
import args_main
ARGC.update(args_main.ARGC)          # this module's view of its own call sites wins

LOOP_END = 0x080057FA
COND = set()                  # conditional branch addresses in the stock functions (filled by stock_insns)
MAIN_LO, MAIN_HI = 0x080047A8, 0x08005850
M = 0x5555AAAA

# (address, width, interesting values)
B, H, W = 1, 2, 4
VARS = [
    (0x200000CC, B, [0, 99, 100, 100, 100, 101]),            # tick
    (0x2000013C, B, [0, 1, 1, 1, 1]),                         # ready
    (0x20000133, B, [0, 1, 2]),                               # vbat_ok
    (0x200000CD, B, [0, 8, 9, 9, 9, 10, 255]),                # div10
    (0x200000CE, B, [0, 3, 4, 4, 5]),                         # div5
    (0x20000134, B, [0, 5, 6, 7, 255]),                       # spin
    (0x20000176, B, [0, 0, 1, 2]), (0x20000187, B, [0, 0, 1]), (0x20000188, B, [0, 0, 1]),
    (0x20000189, B, [0, 0, 1]), (0x2000018B, B, [0, 0, 1]),   # blink modes
    (0x20000173, B, [0, 2, 3, 9]), (0x20000174, B, [0, 1, 3, 4]),
    (0x20000172, B, [0, 1, 1, 2, 20, 255]),                   # blink count
    (0x20000177, B, [0, 1, 31]), (0x20000178, B, [0, 0, 31]), (0x20000179, B, [0, 1]),
    (0x2000017A, B, [0, 127]), (0x2000017B, B, [0, 31]), (0x2000017C, B, [0, 1]),
    (0x2000017D, B, [0, 31]), (0x2000017E, B, [0, 31]), (0x2000017F, B, [0, 1]),
    (0x20000181, B, [0, 1]), (0x20000182, B, [0, 31]), (0x20000183, B, [0, 31]),
    (0x20000184, B, [0, 1]), (0x20000186, B, [0, 1]),
    (0x200007FA, B, [0, 1, 2, 4, 7, 8, 0x55]),                # faults
    (0x2000011C, B, [0, 0, 1, 2, 3]), (0x2000011D, B, [0, 48, 49]),
    (0x200000DA, B, [0, 10, 11, 188, 188]),                   # batt level
    (0x200007F6, B, [0, 100, 100]), (0x200007F7, B, [0, 100, 100]), (0x200007F8, B, [0, 100, 100]),
    (0x200000F6, B, [0, 1, 1, 2]),                            # firing
    (0x200000EB, B, [0, 0, 1, 2, 2, 2]),                      # draw
    (0x200000ED, B, [0, 79, 80, 80, 149, 150]),               # puff len
    (0x200007F9, B, [0, 1, 2, 3, 4, 5, 6, 7, 8]),             # coil mask
    (0x200000F0, B, [0, 0, 1, 5]),                            # err hold
    (0x2000012B, B, [0, 33, 34]), (0x2000012E, B, [0, 1, 1]), (0x2000012F, B, [0, 1, 2, 2]),
    (0x2000011F, B, [0, 0, 1]), (0x2000011E, B, [0, 0, 1, 2]),
    (0x2000012A, B, [0, 1, 2, 3, 4]), (0x20000129, B, [0, 0, 1]),
    (0x2000016D, B, [0, 0, 1, 2, 3, 5]), (0x20000135, B, [0, 1, 2]),
    (0x200007F4, B, [0, 1, 2, 3, 4]), (0x200007F5, B, [0, 1, 2, 3, 4]),
    (0x200000F1, B, [0, 0, 1, 5]), (0x200000F5, B, [0, 0, 1, 2, 3]),
    (0x200000EA, B, [0, 39, 40]), (0x200000E1, B, [0, 39, 40]),
    (0x200000EC, B, [0, 1, 2, 2]), (0x200000E9, B, [0, 1]),
    (0x200000E2, B, [0, 0, 1, 2]), (0x200000E3, B, [0, 1]), (0x200000E4, B, [0, 0, 1]),
    (0x20000140, B, [0, 0, 6]), (0x2000016F, B, [0, 50]),
    (0x200000FE, H, [0, 100, 3000]), (0x20000108, H, [0, 100, 3000]), (0x20000112, H, [0, 100, 3000]),
    (0x200000FC, B, [5, 10, 10, 30]), (0x20000107, B, [5, 10, 10, 30]), (0x20000110, B, [5, 10, 10, 30]),
    (0x200000D2, B, [0, 0, 1]), (0x2000014B, B, [0, 0, 1]),
    (0x200000FA, B, [0, 1, 1, 2, 3]), (0x2000010C, B, [0, 1, 2, 3]), (0x20000118, B, [0, 1, 2, 3]),
    (0x20000106, B, [0, 1, 1]), (0x2000010F, B, [0, 1, 1]), (0x2000011B, B, [0, 1, 1]),
    (0x200000D8, H, [2000, 2550, 2551, 3179, 3180, 3199, 3200, 4000, 4000]),
    (0x200007F0, W, [M, M, 0, 0x12345678]), (0x200007FC, W, [~M & 0xFFFFFFFF, ~M & 0xFFFFFFFF, 0, M]),
]
# GPIO input data registers: PA (sense pins), PF (charger PF1, button PF2, draw PF3)
GPIO = [(0x50000010, [0x00, 0x10, 0x20, 0x30, 0xFFFF]), (0x50001410, list(range(16)) + [0x8, 0xA, 0xE, 0xF])]


def put(uc, a, v, w=1):
    uc.mem_write(a, struct.pack({1: '<B', 2: '<H', 4: '<I'}[w], v & ((1 << (8 * w)) - 1)))


# scenarios: plant a consistent state that reaches one part of the state machine
def sc_sleep(uc, r):           # idle, nothing pending -> sleep entry
    put(uc, 0x2000013C, 1); put(uc, 0x200000EB, 0); put(uc, 0x200000EC, r.choice([0, 0, 0, 2]))
    if r.random() < 0.5:
        put(uc, 0x200000E2, 0)
    else:
        put(uc, 0x200000E2, 1); put(uc, 0x200000E3, r.choice([1, 1, 0])); put(uc, 0x200000E4, r.choice([0, 0, 5]))
    for a in (0x20000140, 0x200000F1, 0x2000012A, 0x20000129, 0x2000011C, 0x200000F5, 0x2000016D, 0x20000172,
              0x200000F0):
        put(uc, a, 0 if r.random() < 0.93 else 1)


def sc_fire(uc, r):            # draw just detected -> coil checks -> PWM start
    put(uc, 0x2000013C, 1); put(uc, 0x200000EB, 2); put(uc, 0x200000EC, r.choice([0, 0, 0, 1]))
    put(uc, 0x200000E1, r.choice([0, 40]))
    for a in (0x2000011E, 0x2000011F, 0x200000D2, 0x2000014B):
        put(uc, a, 0 if r.random() < 0.9 else 1)
    put(uc, 0x200000D8, r.choice([4000, 4000, 3179, 3180]), 2); put(uc, 0x200000DA, r.choice([188, 188, 10, 0]))
    put(uc, 0x200007F9, r.choice([1, 2, 3, 4, 5, 6, 7, 7, 0, 9]))
    for a in (0x200000FE, 0x20000108, 0x20000112):
        put(uc, a, r.choice([100, 100, 100, 0]), 2)
    for a in (0x200000FC, 0x20000107, 0x20000110):
        put(uc, a, r.choice([10, 10, 10, 30]))
    for a in (0x200007F6, 0x200007F7, 0x200007F8):
        put(uc, a, r.choice([100, 100, 100, 0]))
    return 'toggle'             # coil checks need the sense pin high, then low


def sc_firing(uc, r):          # PWM running: sense sampling, duty updates, cut-off
    put(uc, 0x2000013C, 1); put(uc, 0x200000EB, 2); put(uc, 0x200000EC, 2)
    for a in (0x200000FA, 0x2000010C, 0x20000118):
        put(uc, a, r.choice([0, 1, 1, 2, 3]))
    for a in (0x20000106, 0x2000010F, 0x2000011B):
        put(uc, a, r.choice([0, 1, 1]))
    put(uc, 0x200000ED, r.choice([0, 80, 80, 79])); put(uc, 0x200000F6, r.choice([0, 1, 1]))
    put(uc, 0x200000D8, r.choice([4000, 2550, 2551]), 2)


def sc_click(uc, r):           # slow tick with a decoded click sequence
    put(uc, 0x2000013C, 1); put(uc, 0x200000CC, 100); put(uc, 0x200000CD, 9)
    put(uc, 0x2000012E, 1); put(uc, 0x2000012F, 2); put(uc, 0x2000012B, r.choice([0, 5, 34]))
    put(uc, 0x2000011F, 0 if r.random() < 0.9 else 1); put(uc, 0x2000012A, r.choice([1, 2, 3, 4]))
    put(uc, 0x2000016D, r.choice([1, 3, 0, 2])); put(uc, 0x20000189, r.choice([0, 1]))
    put(uc, 0x20000135, r.choice([0, 1])); put(uc, 0x200007F4, r.choice([0, 2, 3])); put(uc, 0x200007F5, r.choice([0, 2, 3]))


def sc_blink(uc, r):           # blink engine step
    put(uc, 0x2000013C, 1); put(uc, 0x200000CC, 100); put(uc, 0x200000CE, 4)
    put(uc, 0x20000173, 2); put(uc, 0x20000174, 3); put(uc, 0x20000172, r.choice([1, 2, 20]))
    for a in (0x20000176, 0x20000187, 0x20000188, 0x20000189, 0x2000018B):
        put(uc, a, r.choice([0, 1]))
    put(uc, 0x2000011C, r.choice([2, 3, 0])); put(uc, 0x200007FA, r.choice([1, 2, 4, 7, 0]))
    for a in (0x200007F6, 0x200007F7, 0x200007F8):
        put(uc, a, r.choice([100, 0]))
    put(uc, 0x200000DA, r.choice([188, 10]))


def sc_intro(uc, r):           # power-on intro
    put(uc, 0x2000013C, 0); put(uc, 0x200000CC, 100); put(uc, 0x20000133, r.choice([0, 0, 1]))
    put(uc, 0x200000CD, r.choice([9, 3]))


SCEN = [(0.35, None), (0.12, sc_sleep), (0.18, sc_fire), (0.12, sc_firing), (0.10, sc_click),
        (0.08, sc_blink), (0.05, sc_intro)]


def plant(uc, r, init=False):
    for a, w, vals in VARS:
        if r.random() < 0.85:
            put(uc, a, r.choice(vals), w)
    for a, vals in GPIO:
        put(uc, a, r.choice(vals), 4)
    put(uc, 0x200001B8, 0x40012C00, 4)       # timer handles: Instance (TIM1, TIM14)
    put(uc, 0x200001F8, 0x40002000, 4)
    put(uc, 0x20000238, 0x40012400, 4)       # ADC handle Instance (sleep code dereferences it)
    put(uc, 0x200001A8, 0x40007C00, 4)       # LPTIM1 handle Instance (likewise)
    mode = None
    if not init:
        x = r.random()
        for p, f in SCEN:
            if x < p:
                if f:
                    mode = f(uc, r)
                break
            x -= p
    return mode


class CovEmu(Emu):
    def __init__(self, image, cover=False):
        # the sleep code (stock HAL_PWR_EnterSTOPMode, both builds) executes wfi/sev/wfe, which stop unicorn:
        # turn them into nops so a trial can run through a sleep and its wake-up
        img = bytearray(image)
        for o in range(0x18C0, 0x1914, 2):
            if img[o + 1] == 0xBF and img[o] in (0x20, 0x30, 0x40):
                img[o] = 0x00
        super().__init__(bytes(img))
        self.cov = set()
        self.toggle = None
        self.edges, self.last = set(), 0
        if cover:
            def on_code(uc, a, s, _):
                self.cov.add(a)
                if self.last in COND:
                    self.edges.add((self.last, a))
                self.last = a
            self.uc.hook_add(UC_HOOK_CODE, on_code, begin=MAIN_LO, end=MAIN_HI - 1)
        def on_pa(uc, acc, addr, size, value, _):
            if self.toggle is not None:          # sense pins: high, low, high, low ...
                uc.mem_write(0x50000010, struct.pack('<I', 0xFFFF if self.toggle % 2 == 0 else 0))
                self.toggle += 1
        self.uc.hook_add(UC_HOOK_MEM_READ, on_pa, begin=0x50000010, end=0x50000013)

    def on_hidden(self, uc, addr, size, _):
        a = [uc.reg_read(x) for x in equiv.REGS]
        n = ARGC.get(addr, 4)
        self.hlog.append((addr,) + tuple(self.argrepr(x) for x in a[:n]))
        h = HIDDEN.get(addr)
        if h is None or not h[1](uc, a):
            self.ncall[addr] = self.ncall.get(addr, 0) + 1
            key = [x if not equiv.STACK[0] <= x < equiv.STACK[1] else 0 for x in a[:n]] + [0] * (4 - n)
            d = hashlib.blake2b(struct.pack('<QIIIIII', self.seed, addr, *key, self.ncall[addr]),
                                digest_size=4).digest()
            v = struct.unpack('<I', d)[0]
            if addr in (0x08000C40, 0x08000CF8):
                v = 1100 + v % 700 if a[0] == 12 else (3900 + v % 196 if v & 0x10000 else v % 4096)
            elif addr == 0x080016E0:
                v = 1 if v % 8 == 0 else 0
            else:
                v = (v & 0xFF if v & 0x300 else v & 0xFFF) if v & 0x1000 else v & 1
            uc.reg_write(UC_ARM_REG_R0, v)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)

    def go(self, seed, entry, until, limit, bias, init=False):
        uc, r = self.uc, R(seed)
        self.seed, self.ncall = seed, {}
        uc.mem_write(equiv.FLASH[0], self.image)
        uc.mem_write(0x1FFF0000, fill(r, 0x1000, False))
        uc.mem_write(0x20000000, fill(r, 0x2000, bias))
        blob = fill(r, 0x400 * len(self.BLOCKS), bias)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        self.toggle = 0 if plant(uc, R(seed ^ 0x77), init) == 'toggle' else None
        self.wlog, self.rlog, self.hlog = [], [], []
        for reg in equiv.REGS + [UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R12]:
            uc.reg_write(reg, 0xDEAD0000)
        uc.reg_write(UC_ARM_REG_SP, equiv.SP0)
        uc.reg_write(UC_ARM_REG_LR, equiv.RET_MAGIC | 1)
        end = 'return'
        try:
            uc.emu_start(entry | 1, until, count=limit)
            if uc.reg_read(UC_ARM_REG_PC) & ~1 != until:
                end = 'limit'
        except UcError as e:
            end = 'fault:%s@%08x' % (e, uc.reg_read(UC_ARM_REG_PC))
        return end, self.wlog, self.rlog, self.hlog, bytes(uc.mem_read(0x20000000, 0x800))


def compare(A, B):
    why = []
    ea, eb = A[0], B[0]
    if ea != eb and not (ea.startswith('fault') and eb.startswith('fault')):
        why.append('end %s vs %s' % (ea, eb))
    lim = 'limit' in (ea, eb)
    for nm, xa, xb in (('MMIO write', A[1], B[1]), ('MMIO read', A[2], B[2]), ('hidden call', A[3], B[3])):
        if lim:
            k = min(len(xa), len(xb)); xa, xb = xa[:k], xb[:k]
        if xa != xb:
            k = first_diff(xa, xb)
            show = lambda L: repr(L[k]) if k < len(L) else '-'
            why.append('%s #%d: %s vs %s' % (nm, k, show(xa), show(xb)))
    if not lim and A[4] != B[4]:
        d = [0x20000000 + i for i in range(0x800) if A[4][i] != B[4][i]]
        why.append('RAM ' + ' '.join('%08x:%02x/%02x' % (x, A[4][x - 0x20000000], B[4][x - 0x20000000]) for x in d[:6]))
    return why


def stock_insns(cond=None):
    src = open(os.path.join(equiv.ROOT, 'src', 'fw.S')).read().splitlines()
    out = set()
    on = False
    for ln in src:
        if ln.startswith('main_init:'): on = True
        if ln.startswith('draw_release:'): break
        if not on: continue
        s = ln.strip()
        m = re.search(r'@ (0800[0-9a-f]{4})', s)
        if m and not s.startswith(('.word', '.hword', '@')):
            out.add(int(m.group(1), 16))
            if cond is not None and re.match(r'b(eq|ne|lt|ge|le|gt|cc|cs|hi|ls|mi|pl|lo|hs) ', s):
                cond.add(int(m.group(1), 16))
    out.discard(0x080057FE)       # "movs r0, r0" = 0x0000 padding after the final bl, never executed
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-n', type=int, default=4000, help='main-loop pass trials')
    ap.add_argument('--init', type=int, default=1000, help='init trials')
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--limit', type=int, default=300000)
    ap.add_argument('--make', default='')
    ap.add_argument('-v', action='store_true')
    ap.add_argument('--missed', action='store_true', help='list stock instructions never executed')
    a = ap.parse_args()
    stock_insns(COND)
    da, db = build('src/main.c', a.make)
    sb = symbols(db + '/app.elf')
    step = sb['main_step']
    ea, eb = CovEmu(load_image(da), cover=True), CovEmu(load_image(db))
    bad = 0
    for name, n, sa_, sa_until, sb_, sb_until in (
            ('init', a.init, 0x080047A8, LOOP_END, 0x080047A8, step),
            ('pass', a.n, 0x0800493A, LOOP_END, step, equiv.RET_MAGIC)):
        fails, ends, first = 0, {}, None
        for t in range(n):
            seed = a.seed * 7919 + t + (0 if name == 'pass' else 10 ** 6)
            bias = t % 4 != 3
            A = ea.go(seed, sa_, sa_until, a.limit, bias, name == 'init')
            Bres = eb.go(seed, sb_, sb_until, a.limit, bias, name == 'init')
            ends[A[0].split(':')[0]] = ends.get(A[0].split(':')[0], 0) + 1
            if A[0] == 'return':
                ea.cov.add(LOOP_END)
            why = compare(A, Bres)
            if A[0].startswith('fault') or Bres[0].startswith('fault'):
                why.append('fault: %s / %s' % (A[0], Bres[0]))
            if why:
                fails += 1
                first = first or (t, seed, why)
                if a.v:
                    print('   %s trial %d: %s' % (name, t, ' | '.join(why)))
        print('%-5s %s %d/%d trials differ   endings %s' % (name, 'OK  ' if not fails else 'FAIL', fails, n,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        if first:
            print('   first: trial %d (seed %d): %s' % (first[0], first[1], ' | '.join(first[2])))
        bad += fails
    ins = stock_insns()
    hit = ins & ea.cov
    print('coverage: %d of %d stock instructions in main_init + main_loop executed (%.1f%%)'
          % (len(hit), len(ins), 100.0 * len(hit) / len(ins)))
    taken = {}
    for x, y in ea.edges:
        taken.setdefault(x, set()).add(y == x + 2)
    both = sum(1 for x in COND if len(taken.get(x, ())) == 2)
    print('branches: %d of %d conditional branches went both ways (%.1f%%)'
          % (both, len(COND), 100.0 * both / len(COND)))
    if a.missed:
        print('one-way branches:', ' '.join('%08x%s' % (x, '' if x in taken else '(never)')
                                            for x in sorted(COND) if len(taken.get(x, ())) < 2))
        print('never executed:', ' '.join('%08x' % x for x in sorted(ins - hit)))
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
