#!/usr/bin/env python3
"""power_cov.py -- directed equivalence harness for src/power.c.

equiv.py holds every peripheral register constant during a call, so paths that need a pin to
change between two reads are unreachable there:
  * the coil check (coilB_check / coilC_check / coilA_check): sense HIGH with the gate on, then LOW
    with the pull-up -> the ADC measurement and the 93.5 % decision;
  * the button debounce (button_debounce): the level changing during the 2 ms wait (bounce path).
Here each read of the GPIO IDR returns the next value of a scripted sequence, and the ADC
read (hidden 0x08000C40) returns chosen raw values so that both sides of the 935 per-mille
threshold, and a zero VREFINT reading, are hit.

    $PY tools/power_cov.py [-n 3000]
"""
import sys, os, struct, argparse
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import equiv
from equiv import Emu, R, build, symbols, load_image, first_diff

GPIOA_IDR, GPIOF_IDR = 0x50000010, 0x50001410


class Script:
    """per-run state: IDR sequences and ADC values"""
    def __init__(self):
        self.seq, self.adc = {}, []


S = Script()


def h_adc(uc, a):
    from unicorn.arm_const import UC_ARM_REG_R0
    v = S.adc.pop(0) if S.adc else 0x800
    uc.reg_write(UC_ARM_REG_R0, v)
    return True


equiv.HIDDEN[0x08000C40] = ('adc', h_adc)
for k, v in {0x080013D4: 1, 0x08000718: 1, 0x08000C40: 1, 0x08000120: 2,
             0x080009E8: 1, 0x08000A58: 1}.items():
    equiv.ARGC[k] = v


def add_idr_hook(emu):
    from unicorn import UC_HOOK_MEM_READ
    def on_r(uc, acc, addr, size, value, _):
        q = S.seq.get(addr)
        if q:
            cur = struct.unpack('<I', bytes(uc.mem_read(addr, 4)))[0]
            bit, lvl = q.pop(0)
            uc.mem_write(addr, struct.pack('<I', (cur & ~bit) | (bit if lvl else 0)))
    for a in (GPIOA_IDR, GPIOF_IDR):
        emu.uc.hook_add(UC_HOOK_MEM_READ, on_r, begin=a, end=a + 3)


def plan_check(bit):
    def f(r):
        a = r.choice([0, 1, 1, 1])          # gate on: sense high (no short) mostly
        b = r.choice([0, 0, 0, 1])          # pull-up: sense low (coil present) mostly
        vref = r.choice([1489, 1500, 1600, 0, 1, 4095, r.getrandbits(12)])
        sense = r.choice([3830, 3831, 3832, 3833, 3900, 4095, 3000, 0, r.getrandbits(12), r.getrandbits(16)])
        return {GPIOA_IDR: [(bit, a), (bit, b)]}, [vref, sense]
    return f


def plan_button(r):
    lv = [r.choice([0, 1]) for _ in range(6)]
    return {GPIOF_IDR: [(4, x) for x in lv]}, []


def setup_button(uc, r):
    for a, ch in ((0x20000128, [0, 1, 2]), (0x2000012D, [0, 1, 2]), (0x2000012A, [0, 1, 5]),
                  (0x2000012C, [0, 27, 99])):
        uc.mem_write(a, bytes([r.choice(ch)]))


TESTS = [   # (function, plan, setup, RAM byte whose final value is tallied as the outcome)
    ('coilB_check', plan_check(1 << 4), None, 0x107),
    ('coilC_check', plan_check(1 << 2), None, 0x110),
    ('coilA_check', plan_check(1 << 5), None, 0x0FC),
    ('button_debounce', plan_button, setup_button, 0x128),
]


def run(emu, seed, entry, plan, setup):
    seq, adc = plan(R(seed ^ 0x77))
    S.seq = {k: list(v) for k, v in seq.items()}
    S.adc = list(adc)
    return emu.run(seed, entry, [], 50000, True, setup)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-n', type=int, default=3000)
    ap.add_argument('--src', default='src/power.c')
    a = ap.parse_args()
    da, db = build(a.src)
    sa = symbols(da + '/app.elf')
    ea, eb = Emu(load_image(da)), Emu(load_image(db))
    add_idr_hook(ea); add_idr_hook(eb)
    bad = 0
    for f, plan, setup, out in TESTS:
        fails, first, paths, outs = 0, None, set(), {}
        for t in range(a.n):
            seed = 7000001 * 31 + t
            A = run(ea, seed, sa[f], plan, setup)
            B = run(eb, seed, sa[f], plan, setup)
            why = []
            if A.end != B.end:
                why.append('end %s vs %s' % (A.end, B.end))
            for nm, xa, xb in (('MMIO write', A.wlog, B.wlog), ('MMIO read', A.rlog, B.rlog),
                               ('hidden call', A.hlog, B.hlog)):
                if xa != xb:
                    k = first_diff(xa, xb)
                    why.append('%s #%d: %r vs %r' % (nm, k, xa[k] if k < len(xa) else '-',
                                                     xb[k] if k < len(xb) else '-'))
            if A.ram != B.ram:
                o = first_diff(A.ram, B.ram)
                why.append('RAM %08x' % (0x20000000 + o))
            paths.add((len(A.hlog), len(A.rlog)))
            outs[A.ram[out]] = outs.get(A.ram[out], 0) + 1
            if why:
                fails += 1
                first = first or (t, why)
        print('%-14s %s %d/%d differ   paths (hidden calls, reads): %d   outcome[0x%03x]: %s'
              % (f, 'OK  ' if not fails else 'FAIL', fails, a.n, len(paths), out,
                 ' '.join('%d=%d' % kv for kv in sorted(outs.items()) if kv[1] > a.n // 100)))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        bad += fails > 0
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
