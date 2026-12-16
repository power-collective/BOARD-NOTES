#!/usr/bin/env python3
"""leds_cov.py -- directed checks for src/leds.c, stock build vs C build.

    $PY tools/leds_cov.py            # coverage + PA7 waveform timing + colour-code table
    $PY tools/leds_cov.py --cov N    # coverage over N random trials per function (default 400)

1. COVERAGE: runs the equivalence states (tools/args_leds.py) on the STOCK build and lists the
   stock instructions of each leds function never executed, so untested paths are visible.
2. WAVEFORM: plants colour codes, runs the frame transmitter leds_tx_frame in both builds with a
   Cortex-M0+ cycle model (24 MHz), records every PA7 BSRR/BRR store with its cycle time and
   reports: wire bits (decoded from the high time), T0H/T1H/T0L/T1L, the gap between the 3 wire
   bytes of an LED, the gap around the mid-frame display call, total frame time, and checks that
   the decoded wire bits are identical stock vs C. Also prints, for every code 0..7, the 24 wire
   bits an LED receives.

Cycle model (ARM Cortex-M0+ TRM, zero-wait-state flash at 24 MHz): ALU/NOP 1; LDR/STR 2, but 1
to the IOPORT (0x50000000, GPIO); PUSH/LDM/STM 1+N; POP 1+N, +2 with PC; B/B<cond> taken 2,
not taken 1; BL 3; BX/BLX 2. Calls into the hidden region are stubbed and cost 0 here.
"""
import sys, os, argparse, collections
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import equiv
from equiv import Emu, R, load_image, symbols, build, LO, RET_MAGIC, SP0, REGS
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R4
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB, CS_MODE_MCLASS
import importlib.util

MHZ = 24
NS = 1000.0 / MHZ
FUNCS = ('leds_all_off leds_show_levels leds_sweep_start leds_pb0_set leds_pb0_clear leds_fill leds_tx_frame '
         'ws_tx_bit0 ws_tx_bit1 delay_loop leds_sweep_tick leds_fx_stop leds_fx_reset ws_tx_bit '
         'ws_tx_byte').split()

spec = importlib.util.spec_from_file_location('args_leds', os.path.join(HERE, 'args_leds.py'))
AL = importlib.util.module_from_spec(spec); spec.loader.exec_module(AL)
equiv.ARGC.update(AL.ARGC)
import re
INSNS = sorted(int(m.group(1), 16) for m in re.finditer(
    r'^\s+(?!\.word|\.hword|\.byte)[a-z.][^\n@]*@ (0800[0-9a-f]{4})', open(os.path.join(HERE, '..', 'src', 'fw.S')).read(), re.M))
SLOTS = {l.split()[-1]: (int(l.split()[0], 16), int(l.split()[2], 16))   # name: (start, slot end)
         for l in open(os.path.join(HERE, 'slots.txt')) if l[:2] == '08'}
CS = Cs(CS_ARCH_ARM, CS_MODE_THUMB | CS_MODE_MCLASS)


class Cyc:
    """Instruction hook with an M0+ cycle model; logs PA7 edges as (cycle, level)."""
    def __init__(self, emu):
        self.e, self.cyc, self.prev, self.edges, self.cache = emu, 0, None, [], {}
        self.iop = False
        self.pcs = collections.Counter()
        emu.uc.hook_add(UC_HOOK_CODE, self.on_code, begin=0x08000000, end=0x0800FFFF)
        emu.uc.hook_add(UC_HOOK_MEM_WRITE, self.on_w, begin=0x50000000, end=0x50001FFF)

    def dec(self, addr):
        if addr not in self.cache:
            code = bytes(self.e.uc.mem_read(addr, 4))
            i = next(CS.disasm(code, addr, 1), None)
            self.cache[addr] = (i.mnemonic, i.op_str, i.size) if i else ('?', '', 2)
        return self.cache[addr]

    def cost(self, addr, nxt):
        m, ops, size = self.dec(addr)
        taken = nxt != addr + size
        base = m.split('.')[0]
        if base in ('ldr', 'ldrb', 'ldrh', 'ldrsb', 'ldrsh', 'str', 'strb', 'strh'):
            return 1 if self.iop else 2
        if base == 'push' or base in ('ldm', 'stm', 'ldmia', 'stmia'):
            return 1 + ops.count('r') + ops.count('lr')
        if base == 'pop':
            n = ops.count('r') + ops.count('pc')
            return 1 + n + (2 if 'pc' in ops else 0)
        if base == 'bl':
            return 3
        if base in ('bx', 'blx'):
            return 2
        if base == 'b' or (base.startswith('b') and len(base) == 3 and base not in ('bic',)):
            return 2 if taken else 1
        if base in ('cbz', 'cbnz'):
            return 2 if taken else 1
        return 1

    def on_w(self, uc, acc, addr, size, value, _):
        self.iop = True
        if addr in (0x50000018, 0x50000028) and value & 0x80:
            self.edges.append((self.cyc, 1 if addr == 0x50000018 else 0))

    def on_code(self, uc, addr, size, _):
        if self.prev is not None:
            self.cyc += self.cost(self.prev, addr)
        self.iop = False
        self.prev = addr
        self.pcs[addr] += 1


def run_frame(img, entry, codes, sym):
    e = Emu(img)
    c = Cyc(e)
    def setup(uc, r):
        uc.mem_write(0x2000014C, bytes(codes))
    e.run(7, entry, [], 400000, True, setup)
    return c


def bits_of(edges):
    """-> list of (bit, high_cycles, low_cycles_after) from the edge log."""
    out = []
    for i in range(0, len(edges) - 1, 2):
        (t1, l1), (t2, l2) = edges[i], edges[i + 1]
        assert l1 == 1 and l2 == 0, 'edge order'
        hi = t2 - t1
        lo = edges[i + 2][0] - t2 if i + 2 < len(edges) else None
        out.append((1 if hi > 11 else 0, hi, lo))
    return out


def waveform(da, db):
    sa, sb = symbols(da + '/app.elf'), symbols(db + '/app.elf')
    ia, ib = load_image(da), load_image(db)
    codes = [0, 1, 2, 3, 4, 5, 6, 7]
    res = {}
    for tag, img, s in (('stock', ia, sa), ('C', ib, sb)):
        c = run_frame(img, sa['leds_tx_frame'], codes, s)
        res[tag] = bits_of(c.edges)
    A, B = res['stock'], res['C']
    print('== waveform of leds_tx_frame, codes %s' % codes)
    print('wire bits: stock %d, C %d, identical sequence: %s' %
          (len(A), len(B), [b for b, _, _ in A] == [b for b, _, _ in B]))
    for tag, L in res.items():
        hi0 = sorted(set(h for b, h, _ in L if b == 0)); hi1 = sorted(set(h for b, h, _ in L if b == 1))
        # within-byte lows: bit index within byte != 7
        lo_in = collections.defaultdict(set)
        gaps = []
        for i, (b, h, lo) in enumerate(L):
            if lo is None: continue
            if i % 8 != 7: lo_in[b].add(lo)
            else: gaps.append((i // 8, lo))
        print('[%s] T0H %s cyc (%s ns)  T1H %s cyc (%s ns)' % (
            tag, hi0, ['%.0f' % (x * NS) for x in hi0], hi1, ['%.0f' % (x * NS) for x in hi1]))
        print('[%s] low inside a byte: after 0 %s cyc, after 1 %s cyc (= %s / %s ns)' % (
            tag, sorted(lo_in[0]), sorted(lo_in[1]), ['%.0f' % (x * NS) for x in sorted(lo_in[0])],
            ['%.0f' % (x * NS) for x in sorted(lo_in[1])]))
        g = collections.Counter(lo for _, lo in gaps)
        print('[%s] low between wire bytes (cycles: count): %s' % (tag, dict(sorted(g.items()))))
        mid = [lo for byte, lo in gaps if byte == 14]
        print('[%s] gap after LED 4 (incl. display step disp_scan_step, hidden calls cost 0): %s cyc = %.1f us' % (
            tag, mid, mid[0] * NS / 1000 if mid else 0))
    # bit timing must be cycle-exact: same bits, same high times, same lows inside each byte
    ok = len(A) == len(B) and all(x[0] == y[0] and x[1] == y[1] and (i % 8 == 7 or x[2] == y[2])
                                  for i, (x, y) in enumerate(zip(A, B)))
    print('bit timing stock vs C: %s' % ('IDENTICAL' if ok else 'MISMATCH'))
    WAVE_OK[0] = ok
    return A


WAVE_OK = [True]


def code_table(A):
    print('== per-LED wire data for each code (24 bits as sent; WS2812 reads MSB first)')
    by = [A[i:i + 8] for i in range(0, len(A), 8)]
    for led in range(8):
        bs = by[led * 3:led * 3 + 3]
        vals = [int(''.join(str(b) for b, _, _ in x), 2) for x in bs]
        print('  code %d: %s  bytes %s' % (led, ' '.join(''.join(str(b) for b, _, _ in x) for x in bs),
                                          ' '.join('0x%02X' % v for v in vals)))


def coverage(da, n):
    sa = symbols(da + '/app.elf')
    img = load_image(da)
    ends = sorted(v for v in sa.values() if LO <= v < 0x08005A9C)
    print('== stock coverage over %d trials per function (uncovered instruction addresses)' % n)
    for f in FUNCS:
        e = Emu(img); c = Cyc(e)
        a, b = SLOTS[f]
        gen, setup = AL.ARGS.get(f), AL.SETUP.get(f)
        for t in range(n):
            seed = 1000003 + t
            args = gen(R(seed ^ 0x5A5A)) if gen else []
            e.run(seed, a, args, 200000, t % 4 != 3, setup)
        # every stock instruction address in [a, b), from src/fw.S (data words excluded)
        allpc = [x for x in INSNS if a <= x < b]
        miss = [x for x in allpc if x not in c.pcs]
        print('  %-12s %3d insns, %s' % (f, len(allpc), 'all covered' if not miss else
                                          'not reached: ' + ' '.join('%08x' % x for x in miss[:16])))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--cov', type=int, default=400)
    a = ap.parse_args()
    da, db = build('src/leds.c')
    A = waveform(da, db)
    code_table(A)
    if a.cov:
        coverage(da, a.cov)
    sys.exit(0 if WAVE_OK[0] else 1)


if __name__ == '__main__':
    main()
