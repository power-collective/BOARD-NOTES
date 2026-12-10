"""Directed equivalence for src/power.c: equiv.py's emulator with realistic state planted.

    $PY tools/power_cov.py [N]           (after `$PY tools/equiv.py src/power.c` has built both images)

What random state cannot reach:
  * the NVM store: a header + records image is planted in flash (0x0800D000..0x0800FFFF) per trial
    (valid/invalid header, zero, one or two records, bad magic/trailer, random slot 1..93), and
    g_nvm_slot / the slot index point at it;
  * flash programming: FLASH SR/CR = 0 and the HAL's pFlash lock cleared, so erase/program/verify
    run to completion and the programmed words are compared; the HAL's erase trigger (a dummy 0xFF
    word write with CR.PER/SER set) is turned into a real page/sector blanking by a pair of hooks,
    so nvm_format's blank check and header programming run too;
  * the ADC bring-up: ADC CR/ISR/CCSR = 0, hadc/hdma Lock+State sane, SystemCoreClock = 48 MHz,
    and a read hook that clears CR.ADCAL (calibration "finishes"), so adc_init returns;
  * IWDG SR = 0 so HAL_IWDG_Init returns;
  * the gauge: pct 0..100, measured mV around the ladder steps, accumulators around their periods,
    charge state 0/1/2, so every hysteresis branch and the NVM re-write path run;
  * batt_sample_task: the settle counter is advanced by a read hook (the TIM16 ISR does not run),
    mostly even ticks (odd ticks wait for the ISR forever: limit in both), sample counts around 18.
Both builds see the same planted state; return / fault / limit ending, MMIO write values, MMIO
read addresses and the final SRAM (when both return) must match. RAM words that hold the address
of the same function in each build count as equal (code moves when functions are replaced)."""
import sys, random, struct
sys.path.insert(0, 'tools')
import equiv as E
from unicorn import UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE

ia = E.load_image('build/baseline'); ib = E.load_image('build/eq_power')
sa = E.symbols('build/baseline/app.elf'); sb = E.symbols('build/eq_power/app.elf')
rev_a = {v & ~1: k for k, v in sa.items() if 0x08000000 <= v < 0x08010000}
rev_b = {v & ~1: k for k, v in sb.items() if 0x08000000 <= v < 0x08010000}
ea, eb = E.Emu(ia), E.Emu(ib)

NVM, SLOT, HADC = 0x0800D000, 0x80, 0x20000B20
WR_IMAGE, RD_IMAGE, HDR_IMAGE = 0x200010B0, 0x200010D0, 0x200004EC
U8, U16, U32 = 1, 2, 4

# the real DMA handle of the ADC is 0x200012C0 (fw_ram.h's "hdma_adc" 0x20000B60 is the channel config)
FIX = dict(E.HANDLE_FIXUPS)
FIX[0x20000B50] = 0x200012C0; FIX[0x200012C0] = 0x40020008; FIX[0x200012FC] = 0x40020000
E.HANDLE_FIXUPS = FIX


def adc_cr_hook(uc, acc, addr, size, value, _):
    """a read of ADC_CR with ADCAL set clears it first: the HAL's calibration poll terminates"""
    v = struct.unpack('<I', uc.mem_read(0x40012408, 4))[0]
    if v & 0x80000000:
        uc.mem_write(0x40012408, struct.pack('<I', v & 0x7FFFFFFF))


def settle_hook(uc, acc, addr, size, value, _):
    """the TIM16 ISR never runs here: each read of the sampler's settle counter advances it by one,
    saturating at 200, so batt_sample_task's 800 ms wait ends with the same state in both builds"""
    v = struct.unpack('<H', uc.mem_read(0x200007A6, 2))[0]
    if v < 200:
        uc.mem_write(0x200007A6, struct.pack('<H', v + 1))


PENDING_ERASE = {}      # per emulator: list of (start, size) regions erased but not yet blanked


def flush_erase(uc):
    if PENDING_ERASE[uc]:
        for start, n in PENDING_ERASE[uc]:
            uc.mem_write(start, b'\xFF' * n)
        PENDING_ERASE[uc].clear()


def flash_write_hook(uc, acc, addr, size, value, _):
    """lazy flash erase: the HAL triggers a page/sector erase with a dummy 0xFF word write to the
    page while FLASH_CR.PER / .SER is set; remember the region and blank it before the next flash
    access (read or program write), so the dummy word itself disappears as on real silicon"""
    flush_erase(uc)
    cr = struct.unpack('<I', uc.mem_read(0x40022014, 4))[0]
    if size == 4 and value == 0xFF:
        if cr & 0x002:
            PENDING_ERASE[uc].append((addr & ~0x7F, 0x80))
        elif cr & 0x800:
            PENDING_ERASE[uc].append((addr & ~0xFFF, 0x1000))


def flash_read_hook(uc, acc, addr, size, value, _):
    flush_erase(uc)


for e in (ea, eb):
    PENDING_ERASE[e.uc] = []
    e.uc.hook_add(UC_HOOK_MEM_READ, adc_cr_hook, begin=0x40012408, end=0x4001240B)
    e.uc.hook_add(UC_HOOK_MEM_READ, settle_hook, begin=0x200007A6, end=0x200007A7)
    e.uc.hook_add(UC_HOOK_MEM_WRITE, flash_write_hook, begin=NVM, end=0x0800FFFF)
    e.uc.hook_add(UC_HOOK_MEM_READ, flash_read_hook, begin=NVM, end=0x0800FFFF)

orig_fill = E.fill
OVR, PER = {}, {}        # RAM / peripheral overrides: addr -> (size, value)


def fill(r, n, bias):
    b = bytearray(orig_fill(r, n, bias))
    if n == 0x4000:
        for a, (sz, v) in OVR.items():
            b[a - 0x20000000:a - 0x20000000 + sz] = (v & ((1 << (8 * sz)) - 1)).to_bytes(sz, 'little')
        for a, v in FIX.items():
            b[a - 0x20000000:a - 0x20000000 + 4] = v.to_bytes(4, 'little')
    elif n == 0x400 * len(E.Emu.BLOCKS):
        for a, (sz, v) in PER.items():
            off = E.Emu.BLOCKS.index(a & ~0x3FF) * 0x400 + (a & 0x3FF)
            b[off:off + sz] = v.to_bytes(sz, 'little')
    return bytes(b)


E.fill = fill

PER_DEFAULT = {
    # ADC1 registers ISR..CCSR (0x00..0x44) at their reset value 0: ADEN/ADSTART/ADCAL clear, CFGR1
    # clean (HAL_ADC_Init reads CFGR1 back and fails on stray bits), CALON/CALFAIL clear
    **{0x40012400 + o: (U32, 0) for o in range(0, 0x48, 4)},
    0x40022010: (U32, 0),          # FLASH SR: not BSY, no errors
    0x40022014: (U32, 0),          # FLASH CR: unlocked
    0x4000300C: (U32, 0),          # IWDG SR
}
RAM_DEFAULT = {
    0x200000C0: (U32, 48000000),   # SystemCoreClock (ADC_Enable delay loop)
    0x20000B54: (U8, 0),           # hadc.Lock
    0x20000B58: (U32, 1),          # hadc.State = READY (random below for adc_init)
    0x20000B5C: (U32, 0),          # hadc.ErrorCode
    0x200012E0: (U8, 0),           # hdma.Lock
    0x200012E1: (U8, 1),           # hdma.State = READY
    0x2000177C: (U32, 0), 0x20001780: (U32, 0), 0x20001784: (U32, 0),   # pFlash (HAL FLASH process)
    0x20001788: (U32, 0), 0x2000178C: (U32, 0), 0x20001790: (U32, 0),
}


def rr(r, *opts):
    return r.choice(opts)


def pct(r):
    return rr(r, 0, 1, 2, 29, 30, 31, 50, 99, 100, r.randrange(0, 101))


def mv(r):
    return rr(r, 0, 1, 2400, 3000, 3519, 3520, 3521, 3570, 3571, 3600, 4000, 4100, 4219, 4220, 4221,
              4269, 4270, 4271, 4320, 5000, r.randrange(2500, 4600), r.randrange(0, 0x10000))


def record(r, slot, good=True):
    magic = 0x55AA55AA if good or r.random() < 0.5 else rr(r, 0xFFFFFFFF, 0x55AA55AB, 0)
    trailer = 0x12345678 if good or magic != 0x55AA55AA else rr(r, 0xFFFFFFFF, 0x12345679)
    return struct.pack('<8I', magic, rr(r, pct(r), 101, 200, 0xFFFFFFFF), rr(r, 0, 1, 2, 3, 4, 5, 255),
                       r.randrange(0, 70000), r.randrange(0, 70000), slot, rr(r, 0x444, 0x666),
                       trailer) + b'\xFF' * 96


def nvm_image(r, kind):
    """returns (12 KB image, address of the planted record or a plausible stale slot)"""
    img = bytearray(b'\xFF' * 0x3000)
    if kind == 'blank':
        return bytes(img), NVM + SLOT
    if kind == 'nohdr':
        img[0:8] = struct.pack('<II', rr(r, 0xFFFFFFFF, 0x12344320, 0), 0x0800D080)
    else:
        img[0:8] = struct.pack('<II', 0x12344321, 0x0800D080)
    slot = rr(r, 1, 2, 68, 92, 93, r.randrange(1, 94))
    if kind in ('one', 'two', 'badrec'):
        img[slot * SLOT:slot * SLOT + SLOT] = record(r, slot, good=(kind != 'badrec'))
    if kind == 'two' and slot < 93:
        s2 = r.randrange(slot + 1, 94)
        img[s2 * SLOT:s2 * SLOT + SLOT] = record(r, s2)
    return bytes(img), NVM + slot * SLOT


def gauge_ram(r):
    p = pct(r)
    dec_per, inc_per = r.randrange(1, 60000), r.randrange(1, 60000)
    return {0x2000034C: (U16, p), 0x2000034E: (U16, pct(r)),
            0x200002D0: (U32, mv(r)), 0x2000036C: (U16, rr(r, 0, 1, 2, 0, 1)),
            0x2000037C: (U32, dec_per), 0x20000370: (U32, rr(r, dec_per, dec_per - 1, dec_per + 1, r.randrange(0, 70000))),
            0x20000384: (U32, inc_per), 0x20000380: (U32, rr(r, inc_per, inc_per - 1, inc_per + 1, r.randrange(0, 70000))),
            0x20000450: (U32, rr(r, p, p, p + 1, max(p - 1, 0), r.randrange(0, 101))),
            0x20000460: (U32, rr(r, 0, 1, 67, 92, 93, 94, r.randrange(0, 100))),
            0x200001FD: (U8, rr(r, 0, 1, 2, 3)), 0x200001E3: (U8, rr(r, 0, 5, 10, 11, 12)),
            0x200002C0: (U32, rr(r, 0, 100, 1899, 1900, 1901, 5000))}


def gauge2_ram(r):
    p = pct(r)
    dec_per, inc_per = r.randrange(1, 40000), r.randrange(1, 40000)
    return {0x20000344: (U16, p), 0x20000346: (U16, pct(r)), 0x200002CC: (U16, mv(r)),
            0x2000036C: (U16, rr(r, 0, 1, 2, 1, 1)),
            0x200000D4: (U32, dec_per), 0x200000D0: (U32, rr(r, dec_per, dec_per - 1, dec_per + 1, r.randrange(0, 50000))),
            0x200000DC: (U32, inc_per), 0x200000D8: (U32, rr(r, inc_per, inc_per - 1, inc_per + 1, r.randrange(0, 50000)))}


def adc_buf(r):
    d = {}
    for i in range(12):
        d[0x20000AD0 + 2 * i] = (U16, rr(r, r.randrange(1900, 3100), r.randrange(0, 0x1000), 0x0FFF, 0xFFFF, r.randrange(0, 0x10000)))
    return d


def sampler_ram(r):
    d = adc_buf(r)
    d.update({0x200007A6: (U16, rr(r, 200, 200, 201, 65535, 199)),
              0x200007A2: (U16, rr(r, 0, 2, 4, 50, 108, 110, 111, 1000, 2 * r.randrange(0, 55), 2 * r.randrange(0, 55),
                                   2 * r.randrange(0, 55), 2 * r.randrange(0, 55) + 1)),   # odd < 110 waits for the ISR: limit
              0x200007A4: (U16, rr(r, 0, 0, 1, 5, 16, 17, 18, 30)),
              0x200007A8: (U32, r.randrange(0, 60000)), 0x200007AC: (U16, mv(r)), 0x200007AE: (U16, mv(r)),
              0x2000036C: (U16, rr(r, 0, 1, 2)), 0x200002D0: (U32, mv(r))})
    return d


def nvm_ram(r, slot_addr):
    return {0x200004E8: (U32, slot_addr), 0x20000460: (U32, rr(r, (slot_addr - NVM) // SLOT, 0, 93, r.randrange(0, 95))),
            0x2000034C: (U16, pct(r)), 0x200001FD: (U8, rr(r, 0, 1, 2, 3)), 0x200001E3: (U8, rr(r, 0, 10, 11)),
            0x200002C0: (U32, rr(r, 0, 1899, 1900)), 0x20000370: (U32, r.randrange(0, 70000)), 0x20000380: (U32, r.randrange(0, 70000))}


KINDS = ('one', 'one', 'one', 'two', 'badrec', 'none', 'nohdr', 'blank')

# name -> (nvm kinds, ram(r, slot_addr) -> overrides, args(r, slot_addr) -> [r0..], limit)
SPEC = {
    'adc_init':        (('one',), lambda r, s: {0x20000B58: (U32, rr(r, 0, 1))}, lambda r, s: [], 400000),
    'adc_calibrate':   (('one',), lambda r, s: {}, lambda r, s: [HADC], 200000),
    'iwdg_init':       (('one',), lambda r, s: {}, lambda r, s: [], 50000),
    'battery_read':    (('one',), lambda r, s: {**adc_buf(r), 0x200002D0: (U32, mv(r))}, lambda r, s: [], 50000),
    'batt_pct_from_mv': (('one',), lambda r, s: {0x2000036C: (U16, rr(r, 0, 1, 2))}, lambda r, s: [mv(r)], 50000),
    'batt_sample_task': (('one',), lambda r, s: sampler_ram(r), lambda r, s: [], 200000),
    'batt_gauge_update': (('one', 'one', 'two', 'badrec', 'none'), lambda r, s: {**gauge_ram(r), 0x200004E8: (U32, s)}, lambda r, s: [], 400000),
    'fn_08002104':     (('one',), lambda r, s: gauge2_ram(r), lambda r, s: [], 50000),
    'HAL_ADC_ConvCpltCallback': (('one',), lambda r, s: {**adc_buf(r), 0x200001D8: (U8, rr(r, 0, 1, 6, 7, 8, 255))}, lambda r, s: [HADC], 50000),
    'nvm_find_latest': (KINDS, lambda r, s: {0x200004E8: (U32, rr(r, s, 0x0800D080, 0x0800F200))}, lambda r, s: [], 400000),
    'nvm_load':        (('one', 'badrec', 'none'), lambda r, s: {}, lambda r, s: [rr(r, s, s, NVM, RD_IMAGE, WR_IMAGE)], 50000),
    'nvm_write':       (('one', 'two', 'none'), lambda r, s: nvm_ram(r, s), lambda r, s: [], 400000),
    'nvm_format':      (('blank', 'blank', 'one'), lambda r, s: {}, lambda r, s: [], 400000),
    'nvm_program_page': (('one', 'blank'), lambda r, s: {}, lambda r, s: [rr(r, WR_IMAGE, HDR_IMAGE), s], 200000),
    'fn_080006ba':     (('one',), lambda r, s: {}, lambda r, s: [s], 200000),
    'fn_0800070c':     (('one',), lambda r, s: {}, lambda r, s: [], 200000),
    'fn_0800073c':     (('blank', 'blank', 'one'), lambda r, s: {}, lambda r, s: [NVM], 200000),
    'fn_0800075e':     (('one',), lambda r, s: {}, lambda r, s: [rr(r, WR_IMAGE, s), rr(r, s, WR_IMAGE)], 50000),
    'fn_0800067c':     (('one',), lambda r, s: {}, lambda r, s: [r.ram_ptr(64), rr(r, 0, 1, 2, 5, 5, 8)], 50000),
    'reset_cause_capture': (('one',), lambda r, s: {}, lambda r, s: [], 50000),
}


VOIDS = {'adc_init', 'fn_0800067c', 'batt_sample_task', 'batt_gauge_update', 'fn_08002104',
         'HAL_ADC_ConvCpltCallback', 'nvm_find_latest', 'nvm_write', 'nvm_format', 'nvm_program_page',
         'fn_080006ba', 'fn_0800070c', 'fn_0800073c', 'fn_0800075e', 'iwdg_init', 'reset_cause_capture'}


def ram_equal(A, B):
    if A.ram == B.ram:
        return True
    for off in range(0, len(A.ram), 4):
        x, y = A.ram[off:off + 4], B.ram[off:off + 4]
        if x != y:
            va, vb = struct.unpack('<I', x)[0], struct.unpack('<I', y)[0]
            if not (rev_a.get(va & ~1) is not None and rev_a.get(va & ~1) == rev_b.get(vb & ~1)):
                return False
    return True


def main():
    N = int(sys.argv[1]) if len(sys.argv) > 1 else 1000
    only = sys.argv[2:]
    any_bad = 0
    for f, (kinds, ram, args, limit) in SPEC.items():
        if only and f not in only:
            continue
        bad, ends = 0, {}
        for t in range(N):
            seed = 424242 + t
            r = E.R(seed)
            img, slot_addr = nvm_image(r, r.choice(kinds))
            for e, base in ((ea, ia), (eb, ib)):
                e.image = base[:0xD000] + img
            OVR.clear(); OVR.update(RAM_DEFAULT); OVR.update(ram(r, slot_addr))
            PER.clear(); PER.update(PER_DEFAULT)
            for e in (ea, eb):
                PENDING_ERASE[e.uc].clear()
            a = args(r, slot_addr)
            A = ea.run(seed, sa[f], a, limit, t % 4 != 3)
            B = eb.run(seed, sb[f], a, limit, t % 4 != 3)
            ends[A.end.split(':')[0]] = ends.get(A.end.split(':')[0], 0) + 1
            why = []
            if A.end != B.end and not (A.end.startswith('fault') and B.end.startswith('fault')):
                why.append('end %s vs %s' % (A.end, B.end))
            wa, wb, ra, rb = A.wlog, B.wlog, A.rlog, B.rlog
            if A.end == 'limit' or B.end == 'limit':
                k = min(len(wa), len(wb)); wa, wb = wa[:k], wb[:k]
                k = min(len(ra), len(rb)); ra, rb = ra[:k], rb[:k]
            if wa != wb:
                k = next((i for i in range(min(len(wa), len(wb))) if wa[i] != wb[i]), min(len(wa), len(wb)))
                why.append('MMIO write #%d: %s vs %s (of %d/%d)' % (
                    k, ('%08x/%d=%x' % wa[k]) if k < len(wa) else '-', ('%08x/%d=%x' % wb[k]) if k < len(wb) else '-',
                    len(wa), len(wb)))
            if ra != rb:
                why.append('MMIO reads differ (%d/%d)' % (len(ra), len(rb)))
            if A.end == B.end == 'return':
                if A.r0 != B.r0 and f not in VOIDS:
                    why.append('r0 %08x vs %08x' % (A.r0, B.r0))
                if not ram_equal(A, B):
                    diffs = ['%08x: %08x vs %08x' % (0x20000000 + o, struct.unpack('<I', A.ram[o:o + 4])[0],
                                                      struct.unpack('<I', B.ram[o:o + 4])[0])
                             for o in range(0, len(A.ram), 4) if A.ram[o:o + 4] != B.ram[o:o + 4]]
                    why.append('RAM ' + '; '.join(diffs[:4]))
            if why:
                bad += 1
                if bad == 1:
                    print('   first fail %s trial %d: %s' % (f, t, ' | '.join(why)))
        print('%-26s %s %d/%d trials differ   endings %s' % (f, 'OK  ' if not bad else 'FAIL', bad, N,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        any_bad += bad > 0
    sys.exit(1 if any_bad else 0)


if __name__ == '__main__':
    main()
