#!/usr/bin/env python3
"""Directed equivalence for src/ui.c: equiv.py's emulator, but with the UI variables forced into
their real ranges (random SRAM rarely puts g_scr_ticks on 749/750 or the tick flag + state + a
realistic battery percentage together).

    $PY tools/ui_cov.py [N]          # after `$PY tools/equiv.py src/ui.c` has built build/eq_ui

Plants: the 250 Hz tick flag (bit 0 of 0x200001B0, set 90 %), g_scr_ticks on and around every
threshold the handlers test, UI states 0..8, battery / pod percentages 0..100 (and a few > 100),
message codes 0..8, mode 0..3, flags (pod connected, rail up, screen blank, suspended), the
animation block, the icon-fill bytes, the idle / hold counters near the sleep thresholds, and for
pod_rail_monitor realistic ch9 samples in the ADC buffer plus its drop-detector block."""
import sys, os, random, struct
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import equiv as E

ROOT = os.path.dirname(HERE)
os.chdir(ROOT)
ia = E.load_image('build/baseline'); ib = E.load_image('build/eq_ui')
sa = E.symbols('build/baseline/app.elf'); sb = E.symbols('build/eq_ui/app.elf')
rev_a = {v & ~1: k for k, v in sa.items() if E.APP <= v < 0x08010000}
rev_b = {v & ~1: k for k, v in sb.items() if E.APP <= v < 0x08010000}
ea, eb = E.Emu(ia), E.Emu(ib)

orig_fill = E.fill
OVR = {}
def fill(r, n, bias):
    b = bytearray(orig_fill(r, n, bias))
    if n == 0x4000:                      # the SRAM image (real 8 KB + emulation-only 8 KB)
        for a, (sz, v) in OVR.items():
            b[a - 0x20000000:a - 0x20000000 + sz] = (v & ((1 << (8 * sz)) - 1)).to_bytes(sz, 'little')
    return bytes(b)
E.fill = fill
U8, U16, U32 = 1, 2, 4

# the handlers increment g_scr_ticks before testing it, so a planted value v exercises v + 1:
# every threshold T appears here as T-2, T-1 and T (just below, at, just above after the increment)
TICKS = [0, 1, 2, 23, 24, 25, 49, 50, 51, 69, 70, 71, 98, 99, 100, 101, 124, 125, 126, 248, 249, 250, 251,
         298, 299, 300, 301, 498, 499, 500, 501, 748, 749, 750, 751, 798, 799, 800, 801, 998, 999, 1000,
         1001, 1898, 1899, 1900, 1901, 1998, 1999, 2000, 2001, 2050, 9999, 10000, 10001, 10002]
PCTS = [0, 1, 5, 9, 10, 19, 20, 50, 79, 80, 99, 100, 101, 120, 255]
COLOURS = [0, 0x08A6B8, 0x00D6B8, 0x1076B8, 0x19D6B8, 0x1846B8, 0x1B66B8]

def rr(r, *opts):
    return r.choice(opts)

def common(r):
    """state shared by every screen handler"""
    tf = r.getrandbits(32) & ~1
    if r.random() < 0.9:
        tf |= 1
    if r.random() < 0.5:
        tf &= ~0x20
    o = {
        0x200001B0: (U32, tf),
        0x20000280: (U32, rr(r, *TICKS, r.randrange(0, 2200), r.randrange(0, 12000))),
        0x20000324: (U32, rr(r, 0, 1, 2, 4, 7, 8, r.randrange(0, 9))),
        0x2000034C: (U32, rr(r, *PCTS, r.randrange(0, 101))),
        0x20000352: (U32, rr(r, *PCTS, r.randrange(0, 101))),
        0x200001CC: (U32, r.getrandbits(32)),
        0x2000070C: (U8, rr(r, 0, 0, 0, 0x80, 1, r.getrandbits(8))),       # g_pod[8]
        0x200007CE: (U8, rr(r, 0, 16, 16, r.getrandbits(8))),               # g_link_status
        0x200007D4: (U8, rr(r, 0, 0, 3, r.getrandbits(8))),                 # g_link_mode
        0x200001A0: (U32, rr(r, 0, 1, 2, 3, 4, 5, 8, 9, 0x10, 0x11, 0x20, 0x21, 0x3F, r.getrandbits(8), r.getrandbits(32))),
        0x200001A4: (U32, rr(r, 0, 1, r.getrandbits(32))),
        0x20000198: (U32, rr(r, 0, 1, 4, 5, r.getrandbits(8))),
        0x200001D4: (U32, rr(r, 0, 4, r.getrandbits(8))),
        0x2000036C: (U16, rr(r, 0, 0, 1, 1, 2, 3800, 4100, r.getrandbits(16))),
        0x200001E7: (U8, rr(r, *range(9), r.getrandbits(8))),
        0x200001FD: (U8, rr(r, 0, 1, 2, 3, r.getrandbits(8))),
        0x200001E3: (U8, rr(r, 0, 5, 10, 11, 12, r.randrange(0, 20))),
        0x200002C0: (U32, rr(r, 0, 1, 1899, 1900, 1901, 2000, 5000, r.randrange(0, 2500))),
        0x200001E5: (U8, rr(r, 0, 1, 1, r.getrandbits(8))),
        0x20001024: (U32, rr(r, *COLOURS, r.getrandbits(24))),
        0x20001028: (U32, rr(r, 0, 1, 2, 3, 4, 18, 19, 20, r.randrange(0, 20))),
        0x20001030: (U8, rr(r, 0, 1, 1, 2, 2, r.getrandbits(8))),
        0x20001032: (U8, r.getrandbits(8)),
        0x20000441: (U8, rr(r, 0, 20, 40, 60, 80, 99, 100, 120, r.getrandbits(8))),
        0x20000442: (U8, rr(r, 0, 20, 40, 60, 80, 99, 100, 120, r.getrandbits(8))),
        0x20000354: (U16, rr(r, *PCTS, r.getrandbits(16))),
        0x20000356: (U16, rr(r, *PCTS, r.getrandbits(16))),
        # pointers the callees dereference, so the draw / sleep / gauge paths run to the end:
        0x2000042C: (U32, 0x20000C04),              # g_rect_count: -> the rectangle queue (lcd_fill_dma)
        0x20000C04: (U32, r.randrange(0, 8)),       #   queue head
        0x20000C08: (U32, r.randrange(0, 8)),       #   queue tail
        0x20000C0C: (U32, rr(r, 0, 0, 1)),          #   queue full flag
        0x20000C10: (U32, 8),                       #   queue capacity (divisor)
        0x200004E8: (U32, 0x0800D080 + 128 * r.randrange(0, 94)),   # g_nvm_slot -> a real NVM slot (nvm_load)
        0x200012C0: (U32, 0x4002001C),              # hdma (ADC msp / enter_stop) .Instance -> DMA1_Channel2
        0x200015C8: (U32, 0x4002001C),              # hdma_spi_b_
        0x2000160C: (U32, 0x40020030),              # hdma_spi_a_ -> DMA1_Channel3
        0x20001578: (U32, 0x40003800),              # h_spi2_or_dma_ -> SPI2
    }
    return o

def rail(r):
    """pod_rail_monitor: ch9 samples (odd slots of the ADC buffer) and the drop-detector block"""
    o = common(r)
    mv = rr(r, 0, 1000, 1799, 1800, 1801, 2400, 2699, 2700, 2701, 2799, 2800, 2801, 3300, 4095,
            r.randrange(0, 4096))
    for i in range(4):
        o[0x20000AD0 + 2 * (2 * i + 1)] = (U16, mv + rr(r, 0, 0, -1, 1, 2))
    last = rr(r, 0, mv, mv + 49, mv + 50, mv + 51, mv + 200, max(0, mv - 49), max(0, mv - 51), max(0, mv - 300), r.randrange(0, 4200))
    o[0x200006F8] = (U32, rr(r, 0, 1, 3, 4, 8, 9, 10, r.getrandbits(8)))
    o[0x200006FC] = (U32, last)
    o[0x20000700] = (U32, rr(r, mv, last, r.randrange(0, 4200)))
    o[0x20000166] = (U8, rr(r, 0, 1, 19, 20, 21, r.getrandbits(8)))
    o[0x20000168] = (U16, rr(r, 0, 1, 28, 29, 30, 31, r.getrandbits(16)))
    return o

SPEC = {
    'ui_home': common,
    'ui_state1': common,
    'ui_state2': common,
    'ui_state4_boot': common,
    'ui_state7': common,
    'ui_battery_screen': common,
    'fn_08001bb4': rail,
}

def same_symbol(va, vb):
    na = rev_a.get(va & ~1); nb = rev_b.get(vb & ~1)
    return na is not None and na == nb

def compare(A, B):
    why = []
    if A.end != B.end and not (A.end.startswith('fault') and B.end.startswith('fault')):
        why.append('end %s vs %s' % (A.end, B.end))
    wa, wb, ra, rb = list(A.wlog), list(B.wlog), list(A.rlog), list(B.rlog)
    if A.end == 'limit' or B.end == 'limit':
        k = min(len(wa), len(wb)); wa, wb = wa[:k], wb[:k]
        k = min(len(ra), len(rb)); ra, rb = ra[:k], rb[:k]
    if wa != wb:
        k = next((i for i in range(min(len(wa), len(wb))) if wa[i] != wb[i]), min(len(wa), len(wb)))
        why.append('MMIO write #%d: %s vs %s (of %d/%d)' % (k, wa[k] if k < len(wa) else '-', wb[k] if k < len(wb) else '-', len(wa), len(wb)))
    if ra != rb:
        k = next((i for i in range(min(len(ra), len(rb))) if ra[i] != rb[i]), min(len(ra), len(rb)))
        why.append('MMIO read #%d: %s vs %s (of %d/%d)' % (k, ra[k] if k < len(ra) else '-', rb[k] if k < len(rb) else '-', len(ra), len(rb)))
    if A.ram != B.ram and A.end == B.end == 'return':
        diffs = []
        for off in range(0, len(A.ram), 4):
            x, y = A.ram[off:off + 4], B.ram[off:off + 4]
            if x != y:
                va, vb = struct.unpack('<I', x)[0], struct.unpack('<I', y)[0]
                if not same_symbol(va, vb):
                    diffs.append('%08x: %08x vs %08x' % (0x20000000 + off, va, vb))
        if diffs:
            why.append('RAM ' + '; '.join(diffs[:4]))
    return why

def main():
    N = int(sys.argv[1]) if len(sys.argv) > 1 else 2000
    only = sys.argv[2:]
    any_bad = 0
    for f, spec in SPEC.items():
        if only and f not in only:
            continue
        bad, ends = 0, {}
        for t in range(N):
            seed = 424200 + t
            r = random.Random(seed)
            OVR.clear(); OVR.update(spec(r))
            bias = t % 4 != 3
            A = ea.run(seed, sa[f], [], 200000, bias)
            B = eb.run(seed, sb[f], [], 200000, bias)
            ends[A.end.split(':')[0]] = ends.get(A.end.split(':')[0], 0) + 1
            why = compare(A, B)
            if why:
                bad += 1
                if bad <= 3:
                    print('   trial %d: %s' % (t, ' | '.join(why)))
                    print('      planted: ticks=%d state=%d code=%d flags=%08x ev=%08x' % (
                        OVR[0x20000280][1], OVR[0x20000324][1], OVR[0x200001E7][1], OVR[0x200001CC][1], OVR[0x200001A0][1]))
        print('%-20s %s %d/%d trials differ   endings %s' % (f, 'OK  ' if not bad else 'FAIL', bad, N,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        any_bad += bad > 0
    sys.exit(1 if any_bad else 0)

if __name__ == '__main__':
    main()
