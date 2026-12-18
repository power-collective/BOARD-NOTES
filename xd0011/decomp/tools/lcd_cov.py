#!/usr/bin/env python3
"""lcd_cov.py -- directed equivalence for src/lcd.c and src/spiflash.c (XD0011 m1).

    V=m1 $PY tools/lcd_cov.py [N] [part ...] [fn ...]      part = lcd | flash (default both)

Builds build/m1/baseline (all asm) and build/m1/eq_lcdcov (lcd.c + spiflash.c), then compares stock and C per
function, with what random state cannot provide.

Part "lcd" (equiv.py's emulator, plus):
  * the 5th (stack) argument: sprite descriptor pointer / colour / bitmap pointer / flash address, planted at SP;
  * DMA INTSTS with TC3/TC5 set and SPI1/SPI2 STS with TE/RNE set, BUSY clear (mostly), so the blit and fill
    loops run to the end instead of spinning at the first poll (10 % of trials keep random flags);
  * sprite sizes that give 1..~14 ping-pong chunks, fill sizes that cross the 0xFFFF split;
  * wait_ms (blocking ms delay, waits for the tick ISR) stubbed to return (its argument is logged);
  * SPI2 DAT reads 0 (the NOR status register says "not busy" at the end of a blit);
  * animation counters at their thresholds, the event task's flags / event codes / screen numbers / GPIO inputs,
    the PC14/PC15 debounce counters around 2/5 and 60000.
  Comparison as in equiv.py (end, r0, ordered MMIO writes and read addresses, SRAM), except that a write of a
  *stack* address (0x20001000..0x20001FFF) to DMA CH5 MADDR (0x40020064) counts as equal: lcd_write_cmd/data DMA
  their byte from the stack and that address depends on every caller's frame size (ARMCC vs gcc). The byte at
  that address is logged and compared instead.

Part "flash": a SPI NOR model sits on SPI2 (CS# = GPIO_Set/ResetBits(GPIOA, PA8), MOSI = SPI_I2S_TransmitData,
  MISO = SPI_I2S_ReceiveData stubbed). It implements 03 READ, 05 RDSR (WIP busy for a random number of polls),
  06 WREN, 02 PAGE PROGRAM (needs WEL, wraps in the page, ANDs), 20 SECTOR ERASE (needs WEL), 4 MB address wrap.
  The usage record at 0x3FF000 is planted (valid 0xBB tag in ~70 % of trials) and g_usage (0x20000134) is random.
  Compared: CS-framed command log, final NOR contents, MMIO logs, SRAM, r0 and how the call ended.
"""
import sys, os, random, struct
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
os.chdir(os.path.dirname(HERE))
import equiv as E
import stale_plant
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UcError
from unicorn.arm_const import *

V = E.VNAME
args = sys.argv[1:]
N = int(args.pop(0)) if args and args[0].isdigit() else 1000
parts = [a for a in args if a in ('lcd', 'flash')] or ['lcd', 'flash']
only = [a for a in args if a not in ('lcd', 'flash')]

base = 'build/%s/baseline' % V
E.sh('make --no-print-directory V=%s BASELINE=1 BUILD=%s %s/app.bin' % (V, base, base))
cb = 'build/%s/eq_lcdcov' % V
E.sh('make --no-print-directory V=%s CSRC="src/rt.c src/lcd.c src/spiflash.c" BUILD=%s %s/app.bin' % (V, cb, cb))
da, db = base, cb
ia, ib = E.load_image(da), E.load_image(db)
sa, sb = E.symbols(da + '/app.elf'), E.symbols(db + '/app.elf')
rev_a = {v & ~1: k for k, v in sa.items() if E.APP <= v < 0x08010000}
rev_b = {v & ~1: k for k, v in sb.items() if E.APP <= v < 0x08010000}

# stock coverage: instructions of the function under test executed at least once (from the asm listing)
import re as _re
_LIST = {}
_cur = None
for _ln in open('src/fw_%s.S' % V):
    _m = _re.match(r'#ifndef C_(\S+)', _ln)
    if _m: _cur = _m.group(1); _LIST[_cur] = set()
    elif _ln.startswith('#endif'): _cur = None
    elif _cur:
        _m = _re.search(r'@ (08[0-9a-f]{6})  [0-9a-f]', _ln) or _re.search(r'@ (08[0-9a-f]{6})  $', _ln.rstrip('\n') + '  ')
        if _m and not _ln.strip().startswith('.'): _LIST[_cur].add(int(_m.group(1), 16))
HIT = set()
def cov_hook(emu, f):                      # hook only the stock function's own address range
    ins = _LIST.get(f)
    if not ins:
        return None
    def cb(uc, addr, size, _):
        HIT.add(addr)
    return emu.uc.hook_add(UC_HOOK_CODE, cb, begin=min(ins), end=max(ins))
def missed(f):
    return sorted(_LIST.get(f, set()) - HIT)
def cov(f):
    ins = _LIST.get(f, set())
    return '%3d%%' % (100 * len(ins & HIT) // max(1, len(ins))) if ins else '  - '


def u8(v): return bytes([v & 0xFF])
def u16(v): return (v & 0xFFFF).to_bytes(2, 'little')
def u32(v): return (v & 0xFFFFFFFF).to_bytes(4, 'little')
SP0 = E.SP0
SPR = 0x20001800                           # planted sprite descriptor {u16 w, u16 h, u32 addr}

RAM, PER = {}, {}                          # addr -> bytes, planted over the random state
NPER = 0x400 * len(E.Emu.BLOCKS)
orig_fill = E.fill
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


def compare(A, B, wa, wb, ra, rb, extra=()):
    why = []
    if A.end != B.end: why.append('end %s/%s' % (A.end, B.end))
    if A.end == 'limit' or B.end == 'limit':
        k = min(len(wa), len(wb)); wa, wb = wa[:k], wb[:k]
        k = min(len(ra), len(rb)); ra, rb = ra[:k], rb[:k]
    if wa != wb:
        k = next((i for i in range(min(len(wa), len(wb))) if wa[i] != wb[i]), min(len(wa), len(wb)))
        why.append('write #%d %s vs %s (%d/%d)' % (k, wa[k] if k < len(wa) else '-', wb[k] if k < len(wb) else '-', len(wa), len(wb)))
    if ra != rb: why.append('reads differ')
    if A.end == B.end == 'return' and A.ram != B.ram:
        d = [i for i in range(len(A.ram)) if A.ram[i] != B.ram[i]]
        why.append('RAM %08x..' % (0x20000000 + d[0]))
    return why + list(extra)


# ------------------------------------------------------------------------------------------------ part lcd
def lcd_part():
    ea, eb = E.Emu(ia), E.Emu(ib)
    stale_plant.install_build(ea.uc, da); stale_plant.install_build(eb.uc, db)   # pinned values, stale.h

    def stub(emu, addr):                   # make a function return at once (its argument is logged)
        def cb(uc, a, size, _):
            emu.wlog.append(('delay', 4, uc.reg_read(UC_ARM_REG_R0)))
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
        emu.uc.hook_add(UC_HOOK_CODE, cb, begin=addr & ~1, end=addr & ~1)
    stub(ea, sa['wait_ms']); stub(eb, sb['wait_ms'])

    def flash_idle(emu):                   # SPI2 DAT reads 0: NOR status "not busy"
        def cb(uc, acc, addr, size, value, _):
            uc.mem_write(0x4001440C, b'\0\0')
        emu.uc.hook_add(UC_HOOK_MEM_READ, cb, begin=0x4001440C, end=0x4001440D)
    flash_idle(ea); flash_idle(eb)

    def dma_byte(emu):                     # log the byte a stack-sourced CH5 transfer will send
        def cb(uc, acc, addr, size, value, _):
            if 0x20001000 <= value < 0x20002000:
                emu.wlog.append(('byte', 1, uc.mem_read(value, 1)[0]))
        emu.uc.hook_add(UC_HOOK_MEM_WRITE, cb, begin=0x40020064, end=0x40020067)
    dma_byte(ea); dma_byte(eb)

    def flags(r):
        p = {}
        if r.random() < 0.9:
            done = (1 << 9) | (1 << 17)
            p[0x40020000] = u32(done | (r.getrandbits(32) if r.random() < 0.5 else 0))
        for spi in (0x40012008, 0x40014408):
            if r.random() < 0.9:
                p[spi] = u16(0x0003)       # TE | RNE, not BUSY
        return p

    def small_dim(r): return r.choice([1, 2, 8, 10, 16, 20, 32, 40, 60, 72, 80, 128, r.randrange(1, 129)])

    def sprite_args(r):
        w, h = small_dim(r), r.choice([1, 2, 3, 7, 8, 16, 32, 40, r.randrange(1, 41)])
        RAM[SPR] = u16(w) + u16(h) + u32(r.getrandbits(24))
        RAM[SP0] = u32(SPR)
        RAM[0x200000B4] = u32(r.choice([0, 1]))
        return [r.randrange(0, 128), r.randrange(0, 160), small_dim(r), small_dim(r)]

    def fill_args(r):
        RAM[SP0] = u32(r.getrandbits(16))
        w, h = r.choice([(128, 160), (80, 160), (1, 1), (10, 10), (0, 5), (200, 200), (256, 128),
                         (r.randrange(0, 300), r.randrange(0, 300))])
        return [r.randrange(0, 128), r.randrange(0, 160), w, h]

    def xflash_args(r):
        RAM[SP0] = u32(r.getrandbits(24))
        return [r.randrange(0, 128), r.randrange(0, 160), small_dim(r), r.choice([1, 2, 8, 16, 40])]

    def bitmap_args(r):
        RAM[SP0] = u32(r.getrandbits(32))
        return [r.randrange(0, 128), r.randrange(0, 160), small_dim(r), small_dim(r)]

    def anim(r):
        RAM[0x20000027] = u8(r.choice([3, 4, 5, 6, 0xFF, r.getrandbits(8)]))
        RAM[0x20000026] = u8(r.choice([0, 1, 0x34, 0x35, 0x36, 0x80, r.getrandbits(8)]))
        RAM[0x2000001B] = u8(r.getrandbits(8))
        return []

    def deb(state, low, high, pin):
        def g(r):
            RAM[state] = u8(r.choice([0, 1, 2, 3, 4, r.getrandbits(8)]))
            RAM[low] = u16(r.choice([0, 4, 5, 6, 59999, 60000, 0xFFFF, r.getrandbits(16)]))
            RAM[high] = u16(r.choice([0, 1, 2, 3, 59999, 60000, 0xFFFF, r.getrandbits(16)]))
            PER[0x40011010] = u32(r.getrandbits(32) & ~pin if r.random() < 0.5 else r.getrandbits(32) | pin)
            RAM[0x20000140] = u8(r.choice([0, 1]))
            return []
        return g

    def event(r):
        RAM[0x2000001C] = u8(r.getrandbits(8) | (8 if r.random() < 0.85 else 0))
        RAM[0x200000DE] = u8(r.choice([0, 1, 2, 2, 3, 4, 5, r.getrandbits(8)]))
        RAM[0x20000006] = u8(r.choice([0, 0, 4, 4, 12, 13, 14, 14, r.getrandbits(8)]))
        RAM[0x2000001D] = u8(r.getrandbits(8))
        RAM[0x2000001B] = u8(r.getrandbits(8))
        RAM[0x200000DC] = u8(r.choice([0, 1, 2]))
        RAM[0x20000140] = u8(r.choice([0, 1, 2]))
        RAM[0x20000110] = u8(r.choice([0, 1, 2, 3, 4, 5, 6]))
        RAM[0x20000134] = u32(r.choice([0, 60000, 339999, 340000, r.getrandbits(20)]))
        PER[0x40010C10] = u32(r.getrandbits(32))
        PER[0x40011010] = u32(r.getrandbits(32))
        for a in (0x200000E6, 0x200000E8, 0x200000EC, 0x200000EE):
            RAM[a] = u16(r.choice([0, 2, 3, 5, 6, r.getrandbits(16)]))
        return []

    def home(r):
        RAM[0x20000110] = u8(r.choice([0, 1, 2, 3, 4, 5, 6]))
        RAM[0x20000134] = u32(r.choice([0, 1, 59999, 60000, 300000, 339999, 340000, r.getrandbits(20)]))
        RAM[0x20000140] = u8(r.choice([0, 1]))
        RAM[0x200000DC] = u8(r.choice([0, 1]))
        return []

    SPEC = {
        'lcd_blit_xflash': sprite_args,
        'lcd_draw_xflash': xflash_args,
        'lcd_fill_rect': fill_args,
        'fnm1_080065c4': bitmap_args,
        'fnm1_08006600': bitmap_args,
        'fnm1_0800663c': lambda r: [],
        'fnm1_08001938': lambda r: [r.randrange(0, 300), r.randrange(0, 300), r.randrange(0, 300), r.randrange(0, 300)],
        'fnm1_08001ff0': lambda r: [r.randrange(0, 7)],
        'fnm1_08002018': lambda r: (RAM.__setitem__(0x200000DC, u8(r.choice([0, 1]))), [])[1],
        'fnm1_0800204c': lambda r: (RAM.__setitem__(0x20000140, u8(r.choice([0, 1]))), [])[1],
        'fnm1_08002f8c': home,
        'fnm1_08004df4': anim,
        'fnm1_080066c8': anim,
        'fnm1_080067c4': deb(0x200000E4, 0x200000E6, 0x200000E8, 1 << 14),
        'fnm1_08007010': deb(0x200000EA, 0x200000EC, 0x200000EE, 1 << 15),
        'fnm1_08007900': event,
        'fnm1_0800324c': lambda r: [],
        'lcd_dma_wait': lambda r: [],
        'lcd_write_bytes': lambda r: [r.getrandbits(32), r.randrange(0, 0x20000)],
        'fnm1_080034ac': lambda r: [r.getrandbits(8)],
        'fnm1_080034cc': lambda r: [r.getrandbits(8)],
        'lcd_dma_tx': lambda r: [r.getrandbits(32), r.getrandbits(16), r.choice([0, 1, 2, 3])],
        'fnm1_08005b2c': lambda r: [],
    }

    def norm(wlog):
        out = []
        for a, n, v in wlog:
            if a == 0x40020064 and isinstance(v, int) and 0x20001000 <= v < 0x20002000:
                v = 'stack'
            out.append((a, n, v))
        return out

    def same_code(wa, wb):                 # a written code address counts as equal if it names the same symbol
        wb = list(wb)
        for i in range(min(len(wa), len(wb))):
            (xa, na, va), (xb, nb, vb) = wa[i], wb[i]
            if xa == xb and na == nb and va != vb and isinstance(va, int) and isinstance(vb, int) and \
                    E.APP <= va < 0x08010000 and rev_a.get(va & ~1) is not None and rev_a.get(va & ~1) == rev_b.get(vb & ~1):
                wb[i] = wa[i]
        return wb

    bad_total = 0
    for f, gen in SPEC.items():
        if only and f not in only:
            continue
        bad, ends, first = 0, {}, None
        HIT.clear()
        hk = cov_hook(ea, f)
        for t in range(N):
            seed = 424200 + t
            r = random.Random(seed)
            RAM.clear(); PER.clear()
            PER.update(flags(r))
            a = gen(r)
            A = ea.run(seed, sa[f], a, 400000, t % 4 != 3)
            B = eb.run(seed, sb[f], a, 400000, t % 4 != 3)
            ends[A.end.split(':')[0]] = ends.get(A.end.split(':')[0], 0) + 1
            wa = norm(A.wlog)
            why = compare(A, B, wa, same_code(wa, norm(B.wlog)), A.rlog, B.rlog)
            if why:
                bad += 1
                if first is None: first = (t, why)
        print('lcd   %-26s %s %d/%d  cov %s  endings %s' % (f, 'OK  ' if not bad else 'FAIL', bad, N, cov(f),
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        if first: print('   first: trial %d: %s' % first)
        if hk is not None:
            ea.uc.hook_del(hk)
            if missed(f): print('   not executed: ' + ' '.join('%08x' % a for a in missed(f)))
        bad_total += bad > 0
    return bad_total


# ------------------------------------------------------------------------------------------------ part flash
GPIOA, SPI2, DMA = 0x40010800, 0x40014400, 0x40020000
CS = 0x100
MASK = 0x3FFFFF                                  # 4 MB part, 24-bit addresses wrap at 4 MB


class Flash:
    def __init__(self, r):
        self.mem = {}
        self.salt = r.getrandbits(32)
        self.blank = r.random() < 0.3
        self.busy = r.choice([0, 0, 1, 3, 7])
        self.wel = r.random() < 0.3
        self.cs = False
        self.cur = []
        self.log = []
        self.r = r
        rec = [r.getrandbits(8) for _ in range(4)] + [0xBB if r.random() < 0.7 else r.choice([0xFF, 0, 0xBA])]
        for i, b in enumerate(rec):
            self.mem[0x3FF000 + i] = b

    def get(self, a):
        a &= MASK
        if a in self.mem:
            return self.mem[a]
        if self.blank:
            return 0xFF
        return (a * 2654435761 ^ self.salt) >> 13 & 0xFF

    def select(self, low):
        if low and not self.cs:
            self.cs, self.cur = True, []
        elif not low and self.cs:
            self.cs = False
            self.finish()

    def xfer(self, b):
        if not self.cs:
            self.log.append(('nocs', b))
            return 0xFF
        self.cur.append(b)
        c = self.cur
        if c[0] == 0x05 and len(c) > 1:
            s = (1 if self.busy else 0) | (2 if self.wel else 0)
            if self.busy:
                self.busy -= 1
            return s
        if c[0] == 0x03 and len(c) > 4:
            return self.get((c[1] << 16 | c[2] << 8 | c[3]) + len(c) - 5)
        return 0x00

    def finish(self):
        c = self.cur
        if not c:
            return
        cmd = c[0]
        self.log.append(tuple(c) if cmd != 0x03 else (0x03, tuple(c[1:4]), len(c) - 4))
        if cmd == 0x06:
            self.wel = True
        elif cmd == 0x02 and len(c) >= 4:
            if self.wel and not self.busy:
                a = c[1] << 16 | c[2] << 8 | c[3]
                for i, d in enumerate(c[4:]):
                    p = (a & ~0xFF) | ((a + i) & 0xFF)
                    self.mem[p & MASK] = self.get(p) & d
                self.busy = self.r.randrange(0, 6)
            self.wel = False
        elif cmd == 0x20 and len(c) == 4:
            if self.wel and not self.busy:
                a = (c[1] << 16 | c[2] << 8 | c[3]) & MASK & ~0xFFF
                for i in range(0x1000):
                    self.mem[a + i] = 0xFF
                self.busy = self.r.randrange(0, 10)
            self.wel = False


class CovEmu(E.Emu):
    def __init__(self, image, syms):
        super().__init__(image)
        self.fl = None
        self.miso = 0
        hooks = {syms['GPIO_SetBits'] & ~1: 'set', syms['GPIO_ResetBits'] & ~1: 'reset',
                 syms['SPI_I2S_TransmitData'] & ~1: 'tx', syms['SPI_I2S_ReceiveData'] & ~1: 'rx'}

        def on_code(uc, addr, size, _):
            k = hooks.get(addr)
            if k is None or self.fl is None:
                return
            r0, r1 = uc.reg_read(UC_ARM_REG_R0), uc.reg_read(UC_ARM_REG_R1)
            if k in ('set', 'reset'):
                if r0 == GPIOA and r1 & CS:
                    self.fl.select(k == 'reset')
            elif k == 'tx':
                if r0 == SPI2:
                    self.miso = self.fl.xfer(r1 & 0xFF)
            elif k == 'rx' and r0 == SPI2:
                uc.reg_write(UC_ARM_REG_R0, self.miso)
                uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        for a in hooks:
            self.uc.hook_add(UC_HOOK_CODE, on_code, begin=a, end=a)

    def run2(self, seed, entry, args, limit):
        uc, r = self.uc, E.R(seed)
        uc.mem_write(0x08000000, self.image)
        uc.mem_write(0x20000000, orig_fill(r, 0x2000, True))
        blob = orig_fill(r, 0x400 * len(self.BLOCKS), True)
        for i, b in enumerate(self.BLOCKS):
            uc.mem_write(b, blob[i * 0x400:(i + 1) * 0x400])
        rs = E.R(seed ^ 0x1234)
        uc.mem_write(SPI2 + 8, struct.pack('<H', 0x0003))
        uc.mem_write(DMA, struct.pack('<I', 0x200 | rs.getrandbits(32)))
        uc.mem_write(0x20000134, struct.pack('<I', rs.choice([0, 366901, 365518, 0xFFFFFFFF, rs.getrandbits(32)])))
        self.fl = Flash(E.R(seed ^ 0x777))
        self.miso = 0
        self.wlog, self.rlog = [], []
        for i, reg in enumerate([UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]):
            uc.reg_write(reg, args[i] if i < len(args) else rs.small())
        for reg in (UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R12):
            uc.reg_write(reg, 0xDEAD0000)
        uc.reg_write(UC_ARM_REG_SP, SP0)
        uc.reg_write(UC_ARM_REG_LR, E.RET_MAGIC | 1)
        end = 'return'
        try:
            uc.emu_start(entry | 1, E.RET_MAGIC, count=limit)
            if uc.reg_read(UC_ARM_REG_PC) & ~1 != E.RET_MAGIC:
                end = 'limit'
        except UcError:
            end = 'fault'
        res = type('Result', (), {})()
        res.end, res.r0 = end, uc.reg_read(UC_ARM_REG_R0)
        res.ram = bytes(uc.mem_read(E.RAM_CMP[0], E.RAM_CMP[1] - E.RAM_CMP[0]))
        res.cmds, res.mem = list(self.fl.log), sorted(self.fl.mem.items())
        res.wlog, res.rlog = list(self.wlog), list(self.rlog)
        self.fl = None
        return res


def flash_part():
    import importlib.util
    spec = importlib.util.spec_from_file_location('args_lcd', os.path.join(HERE, 'args_lcd.py'))
    am = importlib.util.module_from_spec(spec); spec.loader.exec_module(am)
    ea, eb = CovEmu(ia, sa), CovEmu(ib, sb)
    stale_plant.install_build(ea.uc, da); stale_plant.install_build(eb.uc, db)   # pinned values, stale.h
    funcs = ['spi2_xfer', 'flash_write_enable', 'flash_wait_busy', 'flash_read', 'flash_page_program',
             'flash_sector_erase', 'flash_write', 'fnm1_0800515c', 'flash_dma_read_end', 'flash_spi_init']
    bad_total = 0
    for f in funcs:
        if only and f not in only:
            continue
        fails, ends, first, ncmd = 0, {}, None, 0
        for t in range(N):
            seed = 4242 * 1000003 + t
            gen = am.ARGS.get(f)
            a = gen(E.R(seed ^ 0x5A5A)) if gen else []
            A = ea.run2(seed, sa[f], a, 400000)
            B = eb.run2(seed, sb[f], a, 400000)
            ends[A.end] = ends.get(A.end, 0) + 1
            ncmd += len(A.cmds)
            extra = []
            if A.end == B.end == 'return' and A.r0 != B.r0 and f == 'spi2_xfer':
                extra.append('r0 %x/%x' % (A.r0, B.r0))
            ca, cb_ = A.cmds, B.cmds
            if 'limit' in (A.end, B.end):
                k = min(len(ca), len(cb_)); ca, cb_ = ca[:k], cb_[:k]
            if ca != cb_:
                extra.append('flash cmds differ')
            if A.end == B.end == 'return' and A.mem != B.mem:
                extra.append('flash contents differ')
            why = compare(A, B, A.wlog, B.wlog, A.rlog, B.rlog, extra)
            if why:
                fails += 1
                first = first or (t, why)
        print('flash %-26s %s %d/%d   endings %s  (%.1f NOR cmds/trial)' % (
            f, 'OK  ' if not fails else 'FAIL', fails, N, ' '.join('%s=%d' % kv for kv in sorted(ends.items())),
            ncmd / max(1, N)))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        bad_total += fails > 0
    return bad_total


bad = 0
if 'lcd' in parts: bad += lcd_part()
if 'flash' in parts: bad += flash_part()
sys.exit(1 if bad else 0)
