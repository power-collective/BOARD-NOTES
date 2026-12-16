"""Directed equivalence for src/power.c: equiv.py's emulator with battery voltage, gauge level,
charger pin (PB2) and counters planted in their real ranges (random RAM never lands a float
battery voltage between 3.38 and 4.06 V).

    V=a python tools/power_cov.py [N]
"""
import sys, os, random, struct
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
os.chdir(os.path.dirname(HERE))
import equiv as E
da, db = E.build('src/power.c')
ia, ib = E.load_image(da), E.load_image(db)
sa, sb = E.symbols(da + '/app.elf'), E.symbols(db + '/app.elf')
ea, eb = E.Emu(ia), E.Emu(ib)
# wait_ms(n) = delay: writes n to 0x200000B8 and spins until an ISR counts it to 0.
# Model the ISR: every read of that word sees 0.
from unicorn import UC_HOOK_MEM_READ
def _tick(uc, acc, addr, size, value, _):
    uc.mem_write(0x200000B8, b'\0\0\0\0')
for _e in (ea, eb):
    _e.uc.hook_add(UC_HOOK_MEM_READ, _tick, begin=0x200000B8, end=0x200000BB)
orig_fill = E.fill
OVR, MOVR = {}, {}
NBLK = 0x400 * len(E.Emu.BLOCKS)
def fill(r, n, bias):
    b = bytearray(orig_fill(r, n, bias))
    if n == 0x2000:
        for a, v in OVR.items():
            b[a - 0x20000000:a - 0x20000000 + len(v)] = v
    elif n == NBLK:
        for a, v in MOVR.items():
            i = E.Emu.BLOCKS.index(a & ~0x3FF) * 0x400 + (a & 0x3FF)
            b[i:i + len(v)] = v
    return bytes(b)
E.fill = fill

TH = [2.4, 2.5, 3.38, 3.4, 3.42, 3.48, 3.5, 3.52, 3.58, 3.6, 3.62, 3.63, 3.65, 3.67, 3.68, 3.7, 3.72,
      3.73, 3.75, 3.77, 3.78, 3.8, 3.82, 3.83, 3.85, 3.87, 3.88, 3.9, 3.92, 3.93, 3.95, 3.97, 4.06]
def f32(x): return struct.unpack('<f', struct.pack('<f', x))[0]
def fnext(x, d):
    i = struct.unpack('<i', struct.pack('<f', x))[0] + d
    return struct.unpack('<f', struct.pack('<i', i))[0]
def volt(r):
    c = r.random()
    if c < 0.6:
        t = f32(r.choice(TH)); return fnext(t, r.choice([-1, 0, 1]))
    if c < 0.95:
        return r.uniform(2.2, 4.3)
    return r.choice([0.0, float('nan'), -1.0, 5.0])
def u8(v): return bytes([v & 0xFF])
def u16(v): return struct.pack('<H', v & 0xFFFF)
def u32(v): return struct.pack('<I', v & 0xFFFFFFFF)
def fl(v): return struct.pack('<f', v)
def db_(v): return struct.pack('<d', v)

UP = [3.42, 3.52, 3.62, 3.67, 3.72, 3.77, 3.82, 3.87, 3.92, 3.97]
DN = [None, 3.38, 3.48, 3.58, 3.63, 3.68, 3.73, 3.78, 3.83, 3.88, 3.93]
def volt_for(r, lvl):
    # half the time: a voltage within 1 float ulp of a threshold that matters at this level
    if r.random() < 0.5 and lvl <= 10:
        c = [UP[lvl]] if lvl < 10 else [3.38, 3.93, 4.06]
        if DN[lvl]: c.append(DN[lvl])
        return fnext(f32(r.choice(c)), r.choice([-1, 0, 1]))
    return volt(r)
def base(r):
    lvl = r.choice(list(range(12)) + [r.randrange(256)])
    o = {0x200000B8: u32(0), 0x20000150: fl(volt_for(r, lvl)), 0x20000138: u8(lvl),
         0x20000077: u8(r.choice([13, 13, 0, 12])), 0x20000008: u8(r.choice([0, 1, 2, 3, 4, 5, 10, 11])),
         0x2000007F: u8(r.getrandbits(8)), 0x20000080: u8(r.getrandbits(8)), 0x20000081: u8(r.getrandbits(8)),
         0x20000114: u8(r.choice([0, 1, 5, 10, r.randrange(12)])),
         0x20000115: u8(r.choice([0, 1, 1, 2])), 0x20000118: u32(r.choice([0, 1, 2, 3, 4, 5, 2999, 3000, 3001, r.randrange(3100)])),
         0x2000011C: u8(r.choice([0, 1, 1, 2])), 0x2000011E: u16(r.choice([0, 1249, 1250, 1251, r.randrange(1300)])),
         0x20000120: u16(r.choice([0, 9999, 10000, 10001, r.randrange(10100)])),
         0x20000122: u8(r.choice([0, 1, 1, 2])), 0x2000007A: u8(r.choice([0, 1, 2])),
         0x2000001A: u8(r.choice([0, 5, 9, 10, 11, r.randrange(12)])),
         0x20000AA0: u8(r.choice([0, 5, 11, 11, 12, 12, 13])),
         0x20000158: u32(r.choice([0, 37999, 38000, 227999, 228000, 228001, r.randrange(240000)])),
         0x20000040: u32(r.choice([369999, 370000, 370001, 389999, 390000, 390001, r.randrange(300000, 430000)])),
         }
    for k in range(14):      # history + latest sample + filtered value: realistic volts
        o[0x20000A30 + 8 * k] = db_(r.choice([volt(r), r.uniform(3.3, 4.2)]))
    return o

def mbase(r):
    m = {0x40010C10: u32(r.choice([0, 4, 0xFFFFFFFB, 0xFFFFFFFF, r.getrandbits(32)]))}   # GPIOB PID (PB2)
    if r.random() < 0.8:         # ADC: JENDC pending+enabled, injected data in range
        m[0x40020800] = u32(0xFF); m[0x40020804] = u32(0xFFFF)
        vref = r.choice([1500, 1650, r.randrange(1, 4096)])
        lsb = 121000 // vref
        target = r.choice([284999, 285000, 289999, 290000, 304999, 305000, r.randrange(250000, 430000)])
        raw = max(0, min(4095, target // (2 * lsb) + r.choice([-1, 0, 1])))
        m[0x40020840] = u32(raw); m[0x40020844] = u32(r.randrange(4096)); m[0x40020848] = u32(vref)
    return m

FUNCS = sys.argv[2:] or ['batt_level_update', 'batt_level_step', 'batt_level_from_volts', 'batt_dead_check', 'chg_anim_step', 'batt_measure',
         'batt_tick', 'power_poll', 'batt_hist_push', 'ADC_IRQHandler', 'juice_level_index', 'batt_level_reseed',
         'chg_disable', 'chg_enable', 'chg_measure_soon', 'batt_init_wake', 'batt_init_cold', 'batt_revive_redraw']
N = int(sys.argv[1]) if len(sys.argv) > 1 else 3000
any_bad = 0
for f in FUNCS:
    bad = 0; ends = {}
    for t in range(N):
        seed = 424200 + t
        r = random.Random(seed)
        OVR.clear(); OVR.update(base(r)); MOVR.clear(); MOVR.update(mbase(r))
        A = ea.run(seed, sa[f], [], 200000, t % 4 != 3)
        B = eb.run(seed, sb[f], [], 200000, t % 4 != 3)
        ends[A.end.split(':')[0]] = ends.get(A.end.split(':')[0], 0) + 1
        wa, wb, ra_, rb_ = A.wlog, B.wlog, A.rlog, B.rlog
        if A.end == 'limit' or B.end == 'limit':
            k = min(len(wa), len(wb)); wa, wb = wa[:k], wb[:k]
            k = min(len(ra_), len(rb_)); ra_, rb_ = ra_[:k], rb_[:k]
        ok = A.end == B.end and wa == wb and ra_ == rb_ and (A.ram == B.ram or A.end != 'return') \
             and (A.r0 == B.r0 or A.end != 'return' or f != 'juice_level_index')
        if not ok:
            bad += 1
            if bad == 1:
                print('  first fail %s trial %d: end %s/%s w %d/%d ram %s' % (f, t, A.end, B.end, len(A.wlog), len(B.wlog), A.ram == B.ram))
    print('%-16s %s %d/%d  %s' % (f, 'OK  ' if not bad else 'FAIL', bad, N, ends))
    any_bad += bad > 0
sys.exit(1 if any_bad else 0)
