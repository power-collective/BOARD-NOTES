"""Directed equivalence: equiv.py's emulator, but with UI state variables forced into their
real ranges (random RAM rarely hits e.g. g_ui_ramp_ms == 1599)."""
import sys, random, struct
sys.path.insert(0, 'tools')
import equiv as E
ia = E.load_image('build/baseline'); ib = E.load_image('build/eq_ui')
sa = E.symbols('build/baseline/app.elf'); sb = E.symbols('build/eq_ui/app.elf')
ea, eb = E.Emu(ia), E.Emu(ib)
orig_fill = E.fill
OVR = {}
def fill(r, n, bias):
    b = bytearray(orig_fill(r, n, bias))
    if n == 0x2000:
        for a, (sz, v) in OVR.items():
            b[a - 0x20000000:a - 0x20000000 + sz] = v.to_bytes(sz, 'little')
    return bytes(b)
E.fill = fill
U8, U16 = 1, 2
def rr(r, *opts): return r.choice(opts)
SPEC = {
 'power_off_tick': lambda r: {0x20000142: (U16, rr(r, 0, 1, 2, 199, 200, 201, 399, 400, 599, 600, 799, 800, 999, 1000, 1199, 1200, 1399, 1400, 1598, 1599, 1600, 65535, r.randrange(0, 1700)))},
 'wave_b_tick': lambda r: {0x2000014E: (U16, rr(r, 6, 7, 8)), 0x20000150: (U16, r.randrange(0, 52)), 0x20000152: (U8, r.randrange(0, 10))},
 'wave_a_tick': lambda r: {0x2000014E: (U16, rr(r, 4, 5, 14, 15, 16)), 0x20000150: (U16, r.randrange(0, 102)), 0x20000152: (U8, r.randrange(0, 6)),
                           0x200000F0: (U8, rr(r, 0, 1, 2)), 0x200000CC: (U8, r.getrandbits(8))},
 'graphic_fade_in_tick': lambda r: {0x2000014E: (U16, rr(r, 9, 10, 11)), 0x20000150: (U16, r.randrange(0, 102))},
 'boost_intro_tick': lambda r: {0x20000154: (U16, rr(r, 0, 1, 2)), 0x20000142: (U16, r.randrange(0, 1700)), 0x20000156: (U16, rr(r, 99, 100, 101, r.randrange(0, 102))),
                           0x20000158: (U16, r.randrange(0, 18)), 0x200000CC: (U8, r.getrandbits(8))},
 'icon_retract_tick': lambda r: {0x20000156: (U16, rr(r, 99, 100, 101, r.randrange(0, 102))), 0x20000158: (U16, r.randrange(0, 10))},
 'boost_fire_tick': lambda r: {0x20000142: (U16, r.randrange(0, 2100)), 0x20000154: (U16, rr(r, 0, 1, 2)), 0x20000156: (U16, rr(r, 97, 98, 99, 100, 101, r.randrange(0, 102))),
                           0x20000158: (U16, r.randrange(0, 16)), 0x200000E8: (U8, r.getrandbits(8))},
 'fire_bar_tick': lambda r: {0x20000144: (U16, rr(r, 99, 100, 101, r.randrange(0, 102))), 0x20000148: (U8, r.randrange(0, 16))},
 'charging_screen_tick': lambda r: {0x20000146: (U16, rr(r, 0, 1, 2, 999, 1000, 1001, 1999, 2000, 2001, r.randrange(0, 2100))), 0x2000011A: (U16, r.randrange(0, 120))},
 'show_status': lambda r: {0x200000F2: (U8, rr(r, 0, 1, 2, 3)), 0x2000011A: (U16, r.randrange(0, 120)), 0x20000110: (4, r.randrange(0, 3000000))},
}
N = int(sys.argv[1]) if len(sys.argv) > 1 else 2000
any_bad = 0
for f, spec in SPEC.items():
    bad = 0
    for t in range(N):
        seed = 777000 + t
        r = random.Random(seed)
        OVR.clear(); OVR.update(spec(r))
        A = ea.run(seed, sa[f], [], 200000, t % 4 != 3)
        B = eb.run(seed, sb[f], [], 200000, t % 4 != 3)
        if A.end != B.end or A.wlog != B.wlog or A.rlog != B.rlog or A.ram != B.ram:
            bad += 1
            if bad == 1: print('  first fail', f, t, dict((hex(k), v) for k, v in OVR.items()), A.end, B.end)
    print('%-14s %s %d/%d' % (f, 'OK  ' if not bad else 'FAIL', bad, N))
    any_bad += bad > 0
sys.exit(1 if any_bad else 0)
