#!/usr/bin/env python3
"""Directed equivalence for the comms module: equiv.py's emulators, but with the link state
planted so that the deep paths are actually reached, and the three stateful routines stepped
several times on the SAME machine state (state carried over from step to step, exactly like the
real firmware would run them), comparing both builds after every step.

    $PY tools/comms_cov.py [N]

Scenarios:
  isr_frame    USART2_IRQHandler fed a 13-byte pod frame byte by byte (SR.RXNE + DR planted),
               with the surrounding app state randomised over its real range: connected or not,
               charger flag, g_pod[8] 0/0x80, previous frame identity equal/different, w910 == 150
               (zero divisor), bad trailer, bad header, restarts, veto flags.  A 14th step with a
               random SR exercises the hand-over to HAL_UART_IRQHandler after the receiver closes.
  link_task    pod_link_task stepped 10x from every link state with PA2 (GPIOA IDR bit 2),
               the TX-done / frame-done event bits and the counters planted around 20/50, 12/300
               and 300.
  power_task   pod_power_task stepped 6x with the tick flag set, g_pod[8] == 0x80, counters around
               50 / 3000 and ch9 around 2400 mV.
"""
import sys, random, struct
sys.path.insert(0, 'tools')
import equiv as E
from unicorn import UcError
from unicorn.arm_const import *

da, db = E.build('src/comms.c')
ia, ib = E.load_image(da), E.load_image(db)
sa, sb = E.symbols(da + '/app.elf'), E.symbols(db + '/app.elf')
ea, eb = E.Emu(ia), E.Emu(ib)
rev_a = {v & ~1: k for k, v in sa.items() if E.APP <= v < 0x08010000}
rev_b = {v & ~1: k for k, v in sb.items() if E.APP <= v < 0x08010000}

U8, U16, U32 = 1, 2, 4
RAM_OVR, MMIO_OVR = {}, {}
_orig_fill = E.fill


def fill(r, n, bias):
    b = bytearray(_orig_fill(r, n, bias))
    if n == 0x4000:
        for a, (sz, v) in RAM_OVR.items():
            b[a - 0x20000000:a - 0x20000000 + sz] = (v & ((1 << (8 * sz)) - 1)).to_bytes(sz, 'little')
    elif n == 0x400 * len(E.Emu.BLOCKS):
        for a, (sz, v) in MMIO_OVR.items():
            for i, base in enumerate(E.Emu.BLOCKS):
                if base <= a < base + 0x400:
                    off = i * 0x400 + (a - base)
                    b[off:off + sz] = (v & ((1 << (8 * sz)) - 1)).to_bytes(sz, 'little')
    return bytes(b)


E.fill = fill

USART2, GPIOA_IDR = 0x40004400, 0x50000010
SR, DR, CR1 = USART2 + 0, USART2 + 4, USART2 + 0xC
HUART2 = 0x200009E0


def step(emu, entry, pokes, limit=200000):
    """run entry once more on the emulator's current memory (no re-randomisation)"""
    uc = emu.uc
    for a, (sz, v) in pokes.items():
        uc.mem_write(a, (v & ((1 << (8 * sz)) - 1)).to_bytes(sz, 'little'))
    emu.wlog, emu.rlog = [], []
    for reg in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3):
        uc.reg_write(reg, 0)
    for reg in (UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R12):
        uc.reg_write(reg, 0xDEAD0000)
    uc.reg_write(UC_ARM_REG_SP, E.SP0)
    uc.reg_write(UC_ARM_REG_LR, E.RET_MAGIC | 1)
    end = 'return'
    try:
        uc.emu_start(entry | 1, E.RET_MAGIC, count=limit)
        if uc.reg_read(UC_ARM_REG_PC) & ~1 != E.RET_MAGIC:
            end = 'limit'
    except UcError as e:
        end = 'fault:%s' % e
    res = type('Result', (), {})()
    res.end, res.wlog, res.rlog = end, emu.wlog, emu.rlog
    res.r0 = uc.reg_read(UC_ARM_REG_R0)
    res.ram = bytes(uc.mem_read(E.RAM_CMP[0], E.RAM_CMP[1] - E.RAM_CMP[0]))
    return res


def differences(A, B):
    why = []
    if A.end != B.end and not (A.end.startswith('fault') and B.end.startswith('fault')):
        why.append('end %s vs %s' % (A.end, B.end))
    wa, wb = list(A.wlog), list(B.wlog)
    for i in range(min(len(wa), len(wb))):          # code addresses of the same function are equal
        (xa, na, va), (xb, nb, vb) = wa[i], wb[i]
        if xa == xb and na == nb and va != vb and rev_a.get(va & ~1) is not None and \
                rev_a.get(va & ~1) == rev_b.get(vb & ~1):
            wb[i] = wa[i]
    if wa != wb:
        k = next((i for i in range(min(len(wa), len(wb))) if wa[i] != wb[i]), min(len(wa), len(wb)))
        why.append('MMIO write #%d: %s vs %s (of %d/%d)' % (
            k, ('%08x/%d=%x' % wa[k]) if k < len(wa) else '-', ('%08x/%d=%x' % wb[k]) if k < len(wb) else '-',
            len(wa), len(wb)))
    if A.rlog != B.rlog:
        ra, rb = A.rlog, B.rlog
        k = next((i for i in range(min(len(ra), len(rb))) if ra[i] != rb[i]), min(len(ra), len(rb)))
        why.append('MMIO read #%d: %s vs %s (of %d/%d)' % (
            k, ('%08x/%d' % ra[k]) if k < len(ra) else '-', ('%08x/%d' % rb[k]) if k < len(rb) else '-',
            len(ra), len(rb)))
    if A.ram != B.ram and A.end == B.end == 'return':
        diffs = []
        for off in range(0, len(A.ram), 4):
            x, y = A.ram[off:off + 4], B.ram[off:off + 4]
            if x != y:
                va, vb = struct.unpack('<I', x)[0], struct.unpack('<I', y)[0]
                if not E.same_symbol(va, vb, sa, rev_b, rev_a):
                    diffs.append('%08x: %08x vs %08x' % (E.RAM_CMP[0] + off, va, vb))
        if diffs:
            why.append('RAM ' + '; '.join(diffs[:4]) + (' (+%d)' % (len(diffs) - 4) if len(diffs) > 4 else ''))
    return why


def run_pair(seed, fn, first_ram, first_mmio, steps):
    """first call through Emu.run (random state + overrides), then `steps` more calls carrying
    state; steps is a list of poke dicts.  Returns the first difference or None."""
    RAM_OVR.clear(); RAM_OVR.update(first_ram)
    MMIO_OVR.clear(); MMIO_OVR.update(first_mmio)
    RAM_OVR[HUART2] = (U32, USART2)
    bias = seed % 4 != 3
    A = ea.run(seed, sa[fn], [], 200000, bias)
    B = eb.run(seed, sb[fn], [], 200000, bias)
    why = differences(A, B)
    if why:
        return 'step 0: ' + ' | '.join(why)
    for i, pokes in enumerate(steps):
        if A.end != 'return':                        # a fault/limit ends the walk in both builds
            break
        A = step(ea, sa[fn], pokes)
        B = step(eb, sb[fn], pokes)
        why = differences(A, B)
        if why:
            return 'step %d: %s' % (i + 1, ' | '.join(why))
    return None


def rr(r, *opts):
    return r.choice(opts)


# ---- scenario: USART2_IRQHandler fed a frame byte by byte -------------------------------------
def isr_frame(r, seed):
    w910 = rr(r, 150, 150, 151, 160, 200, 1000, 0x1234, r.getrandbits(16))
    old_id = r.getrandbits(32)
    old_frame = bytes([0x5C, r.getrandbits(8), r.getrandbits(8), r.getrandbits(8), r.getrandbits(8)]) + \
        old_id.to_bytes(4, 'big') + w910.to_bytes(2, 'big') + bytes([r.getrandbits(8), 0x33])
    ram = {
        0x2000016E: (U16, rr(r, 1, 1, 1, 1, 0, 2, 0x101)),      # rx_enable16 (1 = listening)
        0x20000188: (U32, rr(r, 0, 0, 0, 0, 1, 5, 12)),         # rx_count
        0x20000164: (U8, rr(r, 2, 2, 2, 0, 1, 3)),              # link state
        0x200001CC: (U32, (r.getrandbits(32) & ~2) | (rr(r, 0, 2, 2))),   # g_flags bit1 = connected
        0x200001E5: (U8, rr(r, 0, 1, 1, 2)),                    # charger flag
        0x200001E7: (U8, rr(r, 0, 0, 0, 5, 8, 1)),
        0x2000070C: (U8, rr(r, 0, 0, 0x80, 0x80, 7)),           # g_pod[8]
        0x200007CE: (U8, rr(r, 0, 0, 3, 0x80)),                 # g_link_stats[26]
        0x2000036C: (U16, rr(r, 0, 0, 3700, 4100)),             # batt_mv16
        0x20000352: (U16, rr(r, 0, 50, 99, 100, 101, 150)),     # pod_pct16
        0x20000258: (U32, rr(r, 0, 0, 0, 0, 1)),
        0x20000254: (U32, rr(r, 0, 0, 0, 0, 1)),
        0x20000374: (U32, rr(r, old_id, old_id, old_id + 1, r.getrandbits(32))),  # g_pod_id
    }
    for i, b in enumerate(old_frame):
        ram[0x20000818 + i] = (U8, b)
    # the frame to feed
    pct = rr(r, 0, 7, 50, 99, 100, 101, 255, r.getrandbits(8))
    frame = [rr(r, 0x5C, 0x5C, 0x5C, 0x5C, 0x5C, 0x5C, 0x00, 0x33), pct] + \
            [r.getrandbits(8) for _ in range(10)] + [rr(r, 0x33, 0x33, 0x33, 0x33, 0x32, 0x5C)]
    if r.random() < 0.15:
        frame[r.randrange(1, 12)] = 0x5C                       # a header byte mid-frame
    sr_bits = lambda: 0x20 | (r.getrandbits(10) & ~0x20 if r.random() < 0.3 else 0)
    mmio = {SR: (U32, sr_bits()), DR: (U32, frame[0] | (r.getrandbits(1) << 8))}
    steps = []
    for b in frame[1:]:
        steps.append({SR: (U32, sr_bits()), DR: (U32, b | (r.getrandbits(1) << 8))})
    # after the frame: a random interrupt cause (RXNEIE now off -> mostly the HAL path)
    steps.append({SR: (U32, r.getrandbits(10)), DR: (U32, r.getrandbits(9))})
    if r.random() < 0.3:                                       # ... or a fresh listen cycle
        steps.append({0x2000016E: (U16, 1), SR: (U32, 0x20), DR: (U32, 0x5C)})
        steps.append({SR: (U32, 0x20), DR: (U32, 0x42)})
    return 'USART2_IRQHandler', ram, mmio, steps


# ---- scenario: pod_link_task stepped from every state ----------------------------------------
def link_task(r, seed):
    evt = r.getrandbits(32)
    ram = {
        0x20000164: (U8, rr(r, 0, 0, 0, 1, 1, 2, 2, 3)),
        0x200009E0 + 0x44: (U8, 0),                              # huart2.Lock
        0x200009E0 + 0x45: (U8, rr(r, 0x20, 0x20, 0x20, 0x21, 0x24)),   # gState: READY mostly
        0x200009E0 + 0x46: (U8, rr(r, 0x20, 0x22)),              # RxState
        0x200001B0: (U32, (r.getrandbits(32) & ~0x10) | rr(r, 0, 0x10, 0x10)),   # evt bit4
        0x20000190: (U32, (evt & ~3) | rr(r, 0, 1, 2, 3, 0, 1)), # link events
        0x20000178: (U32, rr(r, 0, 1, 5, 19, 20, 21, 30, 48, 49, 50, 51, 60, 0x10000)),
        0x20000170: (U16, rr(r, 0, 5, 10, 11, 12, 13, 100, 298, 299, 300, 301, 0x8000, 0xFFFF)),
        0x2000017C: (U32, rr(r, 0, 100, 298, 299, 300, 301, 0x80000000)),
        0x200001CC: (U32, (r.getrandbits(32) & ~2) | rr(r, 0, 2)),
        0x2000070C: (U8, rr(r, 0, 0x80, 7)),
    }
    mmio = {GPIOA_IDR: (U32, (r.getrandbits(16) & ~4) | rr(r, 4, 4, 4, 0))}
    steps = []
    for _ in range(10):
        p = {GPIOA_IDR: (U32, (r.getrandbits(16) & ~4) | rr(r, 4, 4, 4, 4, 0))}
        x = r.random()
        if x < 0.15:
            p[0x20000190] = (U32, (evt & ~3) | 1)              # pretend HAL_UART_TxCpltCallback
        elif x < 0.25:
            p[0x20000190] = (U32, (evt & ~3) | 2)              # pretend frame done
        elif x < 0.35:
            p[0x200001B0] = (U32, (r.getrandbits(32) | 0x10))  # 250 Hz tick asks for a reply
        if r.random() < 0.3:
            p[0x20000170] = (U16, rr(r, 11, 12, 299, 300))
        if r.random() < 0.3:
            p[0x2000017C] = (U32, rr(r, 299, 300, 301))
        if r.random() < 0.3:
            p[0x20000178] = (U32, rr(r, 20, 21, 48, 49, 50))
        steps.append(p)
    return 'pod_link_task', ram, mmio, steps


# ---- scenario: pod_power_task stepped ----------------------------------------------------------
def power_task(r, seed):
    mv = rr(r, 0, 2399, 2400, 2401, 2402, 3000, 5000, 0xFFF)
    ram = {
        0x2000019C: (U32, r.getrandbits(32) | rr(r, 2, 2, 2, 0)),
        0x2000070C: (U8, rr(r, 0x80, 0x80, 0x80, 0x80, 0, 1)),
        0x2000010A: (U8, rr(r, 0, 1, 1, 1, 1, 2, 3, 9)),
        0x2000070B: (U8, rr(r, 0, 1, 1, 1, 2)),
        0x20000706: (U16, rr(r, 0, 10, 49, 50, 51, 100, 2998, 2999, 3000, 5999, 6000, 0xFFFF)),
        0x20000708: (U16, rr(r, 0, 1, 48, 49, 50, 51, 0x7FFF, 0x8000)),
        0x200001E5: (U8, rr(r, 0, 1, 2)),
    }
    for i in range(4):
        ram[0x20000AD0 + 2 * (2 * i + 1)] = (U16, mv + rr(r, 0, 0, 0, 1, -1) if 0 < mv < 0xFFF else mv)
    steps = []
    for _ in range(6):
        p = {0x2000019C: (U32, r.getrandbits(32) | 2)}
        if r.random() < 0.2:
            p[0x2000070B] = (U8, rr(r, 0, 1))
        if r.random() < 0.2:
            p[0x20000706] = (U16, rr(r, 49, 50, 2999))
        if r.random() < 0.2:
            p[0x20000708] = (U16, rr(r, 49, 50))
        steps.append(p)
    return 'pod_power_task', ram, {}, steps


SCENARIOS = [('isr_frame', isr_frame), ('link_task', link_task), ('power_task', power_task)]

# --cov: count how often the stock build passes through the interesting basic blocks, so an OK
# verdict can be checked against actual path coverage (addresses from the stock listing).
PROBES = {
    0x08008ae4: 'isr: hand-over to HAL_UART_IRQHandler',
    0x0800885c: 'isr: header 5C accepted at count 0',
    0x08008ad8: 'isr: byte stored, count++',
    0x080088a4: 'isr: trailer 33 ok -> frame_complete',
    0x08008aaa: 'isr: frame end (rx_enable=0, RXNEIE off)',
    0x080088b4: 'isr: idle reset via pod[8]==0 && lvl_off',
    0x080088dc: 'isr: idle reset via the else chain',
    0x08008900: 'isr: header ok, identity block',
    0x08008952: 'isr: identity changed -> level division',
    0x080089e2: 'isr: first frame (pod connected) block',
    0x08008a48: 'isr: first frame, charger branch (ui 2, 01e7=8)',
    0x08008a68: 'isr: first frame, normal branch (01e7=5)',
    0x08008a82: 'isr: frame copied to g_rx_frame',
    0x08008ac8: 'isr: frame-done flag to link task',
    0x08008184: 'link: idle, 250 Hz reply (head 80)',
    0x08008222: 'link: idle, PA2 high 50 ticks -> reply (head 00)',
    0x080082b2: 'link: idle, turn ctr > 50 reset',
    0x080082e0: 'link: TX done -> RX (rx_enable=1, RXNEIE on)',
    0x08008336: 'link: TX timeout 300 -> idle',
    0x0800839c: 'link: RX frame done -> idle',
    0x08008370: 'link: RX timeout 300 -> idle, fail++',
    0x08000f5c: 'pwr: assert PA6',
    0x08000f78: 'pwr: re-assert (pod[7]==0)',
    0x08000f9a: 'pwr: 3000-tick wrap -> assert again',
    0x08000fbe: 'pwr: ch9 > 2400',
    0x08000fd0: 'pwr: rail good 50 ticks -> pending cleared',
    0x08000ffa: 'pwr: ch9 <= 2400 -> rail ctr reset',
}
HITS = {}
COV = '--cov' in sys.argv
if COV:
    sys.argv.remove('--cov')
    def _probe(uc, addr, size, _):
        HITS[addr] = HITS.get(addr, 0) + 1
    from unicorn import UC_HOOK_CODE
    for a in PROBES:
        ea.uc.hook_add(UC_HOOK_CODE, _probe, begin=a, end=a)

N = int(sys.argv[1]) if len(sys.argv) > 1 else 1000
any_bad = 0
for name, gen in SCENARIOS:
    bad, first = 0, None
    for t in range(N):
        seed = 424242 + t
        r = random.Random(seed)
        fn, ram, mmio, steps = gen(r, seed)
        why = run_pair(seed, fn, ram, mmio, steps)
        if why:
            bad += 1
            if first is None:
                first = (t, why)
    print('%-12s %-18s %s %d/%d walks differ' % (name, fn, 'OK  ' if not bad else 'FAIL', bad, N))
    if first:
        print('   first: walk %d: %s' % first)
    any_bad += bad > 0
if COV:
    print('path coverage (stock build hits):')
    for a, what in PROBES.items():
        print('   %08x %6d  %s' % (a, HITS.get(a, 0), what))
sys.exit(1 if any_bad else 0)
