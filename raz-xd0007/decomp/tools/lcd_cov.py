#!/usr/bin/env python3
"""lcd_cov.py -- directed equivalence for src/lcd.c (run tools/equiv.py src/lcd.c first: it builds the images).

    V=a $PY tools/lcd_cov.py [N]          (V = a | g1 | w)

equiv.py's emulator, plus what random state cannot provide:
  * the 5th (stack) argument: sprite descriptor pointer / colour / bitmap pointer / flash address, planted at SP;
  * DMA INTSTS with TC3/TC5 set and SPI1/SPI2 STS with TE/RNE set, BUSY clear (mostly), so the blit and fill
    loops run to the end instead of spinning at the first poll;
  * sprite sizes that give 1..~12 ping-pong chunks, fill sizes that cross the 0xFFFF split;
  * wait_ms (blocking ms delay, waits for the tick ISR) stubbed to return, so lcd_power_on_blocking runs through;
  * power-up state machine variables (g_lcd_power_state state, g_lcd_power_ms ms, g_ui_screen, g_wake_reason) in their real ranges.
Comparison as in equiv.py (end, r0, ordered MMIO writes and read addresses, SRAM), except that a write of a
*stack* address (0x20001000..0x20001FFF) to DMA CH5 MADDR (0x40020064) counts as equal: lcd_write_cmd/data
DMA their byte from the stack, and that address depends on every caller's frame size (ARMCC vs gcc).
"""
import sys, os, random
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
os.chdir(os.path.dirname(HERE))
import equiv as E
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_LR, UC_ARM_REG_R0

V = E.VNAME
da, db = 'build/%s/baseline' % V, 'build/%s/eq_lcd' % V
ia, ib = E.load_image(da), E.load_image(db)
sa, sb = E.symbols(da + '/app.elf'), E.symbols(db + '/app.elf')
ea, eb = E.Emu(ia), E.Emu(ib)

def stub(emu, addr):                       # make a function return at once (its argument is logged)
    def cb(uc, a, size, _):
        emu.wlog.append(('delay', 4, uc.reg_read(UC_ARM_REG_R0)))
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
    emu.uc.hook_add(UC_HOOK_CODE, cb, begin=addr & ~1, end=addr & ~1)
stub(ea, sa['wait_ms']); stub(eb, sb['wait_ms'])

def flash_idle(emu):                       # SPI2 DAT reads 0: the NOR status register says "not busy"
    def cb(uc, acc, addr, size, value, _):
        uc.mem_write(0x4001440C, b'\0\0')
    emu.uc.hook_add(UC_HOOK_MEM_READ, cb, begin=0x4001440C, end=0x4001440D)
flash_idle(ea); flash_idle(eb)

def dma_byte(emu):                         # log the byte a stack-sourced CH5 transfer will send
    def cb(uc, acc, addr, size, value, _):
        if 0x20001000 <= value < 0x20002000:
            emu.wlog.append(('byte', 1, uc.mem_read(value, 1)[0]))
    emu.uc.hook_add(UC_HOOK_MEM_WRITE, cb, begin=0x40020064, end=0x40020067)
dma_byte(ea); dma_byte(eb)

orig_fill = E.fill
RAM, PER = {}, {}                          # addr -> bytes
NPER = 0x400 * len(E.Emu.BLOCKS)
def fill(r, n, bias):
    b = bytearray(orig_fill(r, n, bias))
    if n == 0x2000:
        for a, v in RAM.items():
            b[a - 0x20000000:a - 0x20000000 + len(v)] = v
    elif n == NPER:
        for a, v in PER.items():
            o = E.Emu.BLOCKS.index(a & ~0x3FF) * 0x400 + (a & 0x3FF)
            b[o:o + len(v)] = v
    return bytes(b)
E.fill = fill

def u8(v): return bytes([v & 0xFF])
def u16(v): return (v & 0xFFFF).to_bytes(2, 'little')
def u32(v): return (v & 0xFFFFFFFF).to_bytes(4, 'little')
SP0 = E.SP0
SPR = 0x20001800                           # planted sprite descriptor {u16 w, u16 h, u32 addr}

def flags(r):
    """DMA/SPI status: usually 'everything done', sometimes random (exercises the stuck paths too)"""
    p = {}
    if r.random() < 0.9:
        isr = (1 << 9) | (1 << 17) | (r.getrandbits(32) & ~((1 << 9) | (1 << 17)) if r.random() < 0.5 else (1 << 9) | (1 << 17))
        p[0x40020000] = u32(isr)
    for spi in (0x40012008, 0x40014408):
        if r.random() < 0.9:
            p[spi] = u16(0x0003)           # TE | RNE, not BUSY
    return p

def small_dim(r): return r.choice([1, 2, 8, 10, 16, 20, 32, 40, 60, 72, 80, r.randrange(1, 81)])

def sprite_args(r):
    w, h = small_dim(r), r.choice([1, 2, 3, 7, 8, 16, 32, 40, r.randrange(1, 41)])
    RAM[SPR] = u16(w) + u16(h) + u32(r.getrandbits(24))
    RAM[SP0] = u32(SPR)
    RAM[0x200000FC] = u32(r.choice([0, 1]))
    return [r.randrange(0, 80), r.randrange(0, 160), small_dim(r), small_dim(r)]

def fill_args(r):
    RAM[SP0] = u32(r.getrandbits(16))
    w, h = r.choice([(80, 160), (1, 1), (10, 10), (0, 5), (200, 200), (256, 128), (r.randrange(0, 300), r.randrange(0, 300))])
    return [r.randrange(0, 80), r.randrange(0, 160), w, h]

def xflash_args(r):
    RAM[SP0] = u32(r.getrandbits(24))
    return [r.randrange(0, 80), r.randrange(0, 160), small_dim(r), r.choice([1, 2, 8, 16, 40])]

def bitmap_args(r):
    RAM[SP0] = u32(r.getrandbits(32))
    return [r.randrange(0, 80), r.randrange(0, 160), small_dim(r), small_dim(r)]

TH = {1: 20, 3: 120, 5: 20, 7: 160, 10: 40, 12: 40}    # state -> ms threshold
def psm(r):
    st = r.choice(list(range(15)) + [12, 12, 3, 7, 0xFF])
    RAM[0x20000077] = u8(st)
    if st in TH and r.random() < 0.7:
        t = TH[st] + r.choice([-1, 0, 1])
    else:
        t = r.choice([0, 0xFFFF, r.getrandbits(8), r.getrandbits(16)])
    RAM[0x20000078] = u16(t)
    RAM[0x20000008] = u8(r.choice([0, 1, 2, 3, 4]))
    RAM[0x20000000] = u8(r.choice([0, 1, 2, 3]))
    return []

SPEC = {
    'lcd_blit_xflash': sprite_args,
    'lcd_draw_xflash': xflash_args,
    'lcd_fill_rect': fill_args,
    'lcd_draw_bitmap': bitmap_args,
    'lcd_set_window': lambda r: [r.randrange(0, 300), r.randrange(0, 300), r.randrange(0, 300), r.randrange(0, 300)],
    'lcd_init_regs': lambda r: [],
    'lcd_draw_version_bitmap': lambda r: [],
    'lcd_power_on_blocking': lambda r: [],
    'lcd_power_on_step': psm,
    'lcd_power_on_task': psm,
    'lcd_dma_wait': lambda r: [],
    'lcd_write_bytes': lambda r: [r.getrandbits(32), r.randrange(0, 0x20000)],
    'lcd_write_cmd': lambda r: [r.getrandbits(8)],
    'lcd_dma_tx': lambda r: [r.getrandbits(32), r.getrandbits(16), r.choice([0, 1, 2, 3])],
    'lcd_wait_idle': lambda r: [],
}

rev_a = {v & ~1: k for k, v in sa.items() if E.APP <= v < 0x08010000}
rev_b = {v & ~1: k for k, v in sb.items() if E.APP <= v < 0x08010000}
def norm(wlog, rev):
    out = []
    for a, n, v in wlog:
        if a == 0x40020064 and isinstance(v, int) and 0x20001000 <= v < 0x20002000:
            v = 'stack'                    # caller-frame-dependent address of the cmd/data byte
        elif isinstance(v, int) and E.APP <= v < 0x08010000 and (v & ~1) in rev:
            v = rev[v & ~1]                # same symbol (code/rodata moves when functions are replaced)
        out.append((a, n, v))
    return out

N = int(sys.argv[1]) if len(sys.argv) > 1 else 1000
only = sys.argv[2:]
bad_total = 0
for f, gen in SPEC.items():
    if only and f not in only:
        continue
    bad, ends, first = 0, {}, None
    for t in range(N):
        seed = 424200 + t
        r = random.Random(seed)
        RAM.clear(); PER.clear()
        PER.update(flags(r))
        args = gen(r)
        A = ea.run(seed, sa[f], args, 400000, t % 4 != 3)
        B = eb.run(seed, sb[f], args, 400000, t % 4 != 3)
        ends[A.end.split(':')[0]] = ends.get(A.end.split(':')[0], 0) + 1
        wa, wb, ra, rb = norm(A.wlog, rev_a), norm(B.wlog, rev_b), A.rlog, B.rlog
        if A.end == 'limit' or B.end == 'limit':
            k = min(len(wa), len(wb)); wa, wb = wa[:k], wb[:k]
            k = min(len(ra), len(rb)); ra, rb = ra[:k], rb[:k]
        why = []
        if A.end != B.end: why.append('end %s/%s' % (A.end, B.end))
        if wa != wb:
            k = next((i for i in range(min(len(wa), len(wb))) if wa[i] != wb[i]), min(len(wa), len(wb)))
            why.append('write #%d %s vs %s (%d/%d)' % (k, wa[k] if k < len(wa) else '-', wb[k] if k < len(wb) else '-', len(wa), len(wb)))
        if ra != rb: why.append('reads differ')
        if A.end == B.end == 'return' and A.ram != B.ram:
            d = [i for i in range(len(A.ram)) if A.ram[i] != B.ram[i]]
            why.append('RAM %08x..' % (0x20000000 + d[0]))
        if why:
            bad += 1
            if first is None: first = (t, why)
    print('%-14s %s %d/%d   endings %s' % (f, 'OK  ' if not bad else 'FAIL', bad, N,
          ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
    if first: print('   first: trial %d: %s' % first)
    bad_total += bad > 0
sys.exit(1 if bad_total else 0)
