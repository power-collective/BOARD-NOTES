#!/usr/bin/env python3
"""Directed equivalence for src/display.c: equiv.py's emulator with realistic state planted, so the
paths that random RAM cannot reach are compared between the stock asm and the C build:

  * the rectangle queue really exists (RECT_QUEUE_PTR -> 0x20000C04, cap 60, consistent indices),
    so fill_rect / draw_* / fn_08002840 / fn_080028c4 queue and dequeue real jobs and the final
    queue contents (= the exact rectangle sequence) are compared;
  * hspi1 / hspi2 are initialised handles in READY state and SPI1->SR reads TXE, so the blocking
    byte path, HAL_SPI_Transmit and the state polls terminate (lcd_init runs to the end);
  * the two SPI2 DMA HAL entry points (fn_08004ea8 = HAL_SPI_TransmitReceive_DMA, fn_08004b38 =
    HAL_SPI_Receive_DMA) are stubbed to "complete at once" in BOTH builds: their arguments are
    logged and compared, hspi2->State is set READY and they return HAL_OK. Nothing else could
    bring the DMA to completion in the emulator.

Run after `tools/equiv.py src/display.c` has built build/baseline and build/eq_display:
    $PY tools/display_cov.py [N]
"""
import sys, os, random, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv as E
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import *
import args_display

ROOT = E.ROOT
ia = E.load_image('build/baseline'); ib = E.load_image('build/eq_display')
sa = E.symbols(os.path.join(ROOT, 'build/baseline/app.elf'))
sb = E.symbols(os.path.join(ROOT, 'build/eq_display/app.elf'))
ea, eb = E.Emu(ia), E.Emu(ib)

# ---- planted state: RAM words/bytes and MMIO bytes, applied inside equiv's fill() ---------------
RAM_OVR = {}     # addr -> (size, value)
MMIO_OVR = {}    # addr -> (size, value)
orig_fill = E.fill
MMIO_BLOB = 0x400 * len(E.Emu.BLOCKS)

def blob_off(addr):
    for i, base in enumerate(E.Emu.BLOCKS):
        if base <= addr < base + 0x400:
            return i * 0x400 + (addr - base)
    raise KeyError(hex(addr))

def fill(r, n, bias):
    b = bytearray(orig_fill(r, n, bias))
    if n == 0x4000:
        for a, (sz, v) in RAM_OVR.items():
            b[a - 0x20000000:a - 0x20000000 + sz] = (v & ((1 << (8 * sz)) - 1)).to_bytes(sz, 'little')
    elif n == MMIO_BLOB:
        for a, (sz, v) in MMIO_OVR.items():
            o = blob_off(a)
            b[o:o + sz] = v.to_bytes(sz, 'little')
    return bytes(b)
E.fill = fill

# ---- HAL DMA stubs ------------------------------------------------------------------------------
HSPI2, HSPI2_STATE = 0x20001578, 0x200015C1
STUBS = ['fn_08004ea8', 'fn_08004b38']

def install_stubs(emu, syms):
    emu.hallog = []
    def mk(name):
        def cb(uc, addr, size, _):
            args = tuple(uc.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3))
            emu.hallog.append((name, args))
            uc.mem_write(HSPI2_STATE, b'\x01')            # transfer "completed"
            uc.reg_write(UC_ARM_REG_R0, 0)                # HAL_OK
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
        return cb
    for n in STUBS:
        emu.uc.hook_add(UC_HOOK_CODE, mk(n), begin=syms[n], end=syms[n])
install_stubs(ea, sa); install_stubs(eb, sb)

# ---- planted state -------------------------------------------------------------------------------
U8, U16, U32 = 1, 2, 4
SPI1, SPI2 = 0x40013000, 0x40003800
QUEUE = 0x20000C04

def spi_handle(base, inst, state, prescaler):
    d = {base: (U32, inst), base + 0x04: (U32, 0x104), base + 0x08: (U32, 0), base + 0x0C: (U32, 0x700),
         base + 0x10: (U32, 0), base + 0x14: (U32, 0), base + 0x18: (U32, 0x200), base + 0x1C: (U32, prescaler),
         base + 0x20: (U32, 0), base + 0x24: (U32, 0), base + 0x48: (U8, 0), base + 0x49: (U8, state),
         base + 0x4C: (U32, 0)}
    return d

def queue(r, empty_ok=True):
    head = r.randrange(0, 60)
    tail = r.choice([head, head, (head + r.randrange(1, 60)) % 60, (head + 1) % 60, (head + 59) % 60])
    full = r.choice([0, 1]) if tail == head else 0
    if not empty_ok and tail == head and not full:
        full = 1
    return {0x2000042C: (U32, QUEUE), QUEUE: (U32, head), QUEUE + 4: (U32, tail), QUEUE + 8: (U32, full),
            QUEUE + 12: (U32, 60)}

def base_state(r, spi2_state=None):
    d = {}
    d.update(spi_handle(0x20000FD4, SPI1, 1, 0))
    d.update(spi_handle(HSPI2, SPI2, spi2_state if spi2_state is not None else r.choice([1, 1, 1, 1, 0, 3, 5]), 8))
    d.update(queue(r))
    d[0x200001FD] = (U8, r.choice([0, 1, 2, 3, 3, r.getrandbits(8)]))       # g_mode
    d[0x20001658] = (U8, r.choice([3, 3, 3, 0, 1, 2, 4]))                   # NOR address bytes
    return d

A = args_display.ARGS

# name -> (args generator, RAM plant, instruction limit, trials)
SPEC = {
    'fill_rect':     (A['fill_rect'],    base_state, 20000, 1500),
    'lcd_fill_dma':  (lambda r: [QUEUE, r.getrandbits(32), r.getrandbits(32), r.getrandbits(32)], base_state, 20000, 1500),
    'fn_08006c44':   (lambda r: [QUEUE, 0x20000BF4], base_state, 20000, 1500),
    'fn_08006c00':   (lambda r: [QUEUE], base_state, 2000, 200),
    'fn_08002840':   (A['fn_08002840'],  base_state, 20000, 1500),
    'draw_icon':     (A['draw_icon'],    base_state, 50000, 1500),
    'draw_digit':    (A['draw_digit'],   base_state, 50000, 1500),
    'draw_number':   (A['draw_number'],  base_state, 50000, 1500),
    'fn_080028c4':   (lambda r: [],      base_state, 300000, 1000),
    'fn_0800278c':   (A['fn_0800278c'],  base_state, 300000, 1000),
    'fn_080065ac':   (A['fn_080065ac'],  base_state, 300000, 1000),
    'fn_080065e4':   (A['fn_080065e4'],  base_state, 300000, 1000),
    'lcd_write_cmd': (lambda r: [r.byte(), 0x20001768, r.choice([0, 1, 4, 4, 4, 8])], base_state, 300000, 1000),
    'lcd_write_data': (A['lcd_write_data'], base_state, 300000, 1000),
    'lcd_cmd':       (A['lcd_cmd'],      base_state, 300000, 1000),
    'lcd_data':      (A['lcd_data'],     base_state, 300000, 1000),
    'lcd_clear':     (A['lcd_clear'],    base_state, 3000000, 60),
    'lcd_init':      (lambda r: [],      base_state, 3000000, 60),
}

# RAM words to ignore in the comparison (none: the hspi1.pTxBuffPtr frame-offset artefact was removed
# by giving lcd_cmd/lcd_data the same stack layout as ARMCC)
MASK = set()

def masked(ram):
    if not MASK:
        return ram
    b = bytearray(ram)
    for a in MASK:
        b[a - 0x20000000:a - 0x20000000 + 4] = b'\0\0\0\0'
    return bytes(b)

def main():
    scale = float(sys.argv[1]) if len(sys.argv) > 1 else 1.0
    only = sys.argv[2:]
    any_bad = 0
    for f, (gen, plant, limit, n) in SPEC.items():
        if only and f not in only:
            continue
        n = max(1, int(n * scale))
        bad, ends, first = 0, {}, None
        for t in range(n):
            seed = 4242000 + t
            r = random.Random(seed)
            RAM_OVR.clear(); RAM_OVR.update(plant(r))
            MMIO_OVR.clear(); MMIO_OVR[SPI1 + 8] = (U32, 0x0002)      # TXE set, BSY clear
            args = gen(E.R(seed ^ 0x5A5A))
            A_ = ea.run(seed, sa[f], args, limit, t % 4 != 3)
            B_ = eb.run(seed, sb[f], args, limit, t % 4 != 3)
            ends[A_.end.split(':')[0]] = ends.get(A_.end.split(':')[0], 0) + 1
            why = []
            if A_.end != B_.end: why.append('end %s vs %s' % (A_.end, B_.end))
            if A_.wlog != B_.wlog: why.append('MMIO writes (%d vs %d)' % (len(A_.wlog), len(B_.wlog)))
            if A_.rlog != B_.rlog: why.append('MMIO reads (%d vs %d)' % (len(A_.rlog), len(B_.rlog)))
            if ea.hallog != eb.hallog: why.append('HAL args %s vs %s' % (ea.hallog, eb.hallog))
            if masked(A_.ram) != masked(B_.ram):
                d = [i for i in range(0, 0x2000, 4) if A_.ram[i:i + 4] != B_.ram[i:i + 4]]
                why.append('RAM %s' % ' '.join('%08x' % (0x20000000 + i) for i in d[:6]))
            if f in ('lcd_fill_dma', 'fn_08006c44') and A_.end == 'return' and A_.r0 != B_.r0:
                why.append('r0 %x vs %x' % (A_.r0, B_.r0))
            if why:
                bad += 1
                if first is None: first = (t, why, args, ea.hallog)
        print('%-14s %s %d/%d   endings %s' % (f, 'OK  ' if not bad else 'FAIL', bad, n,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        if first:
            print('   first: trial %d args %s: %s' % (first[0], [hex(a) for a in first[2]], ' | '.join(first[1])))
        any_bad += bad > 0
    sys.exit(1 if any_bad else 0)

if __name__ == '__main__':
    main()
