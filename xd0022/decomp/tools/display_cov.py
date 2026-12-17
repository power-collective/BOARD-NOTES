#!/usr/bin/env python3
"""Directed equivalence for src/display.c: equiv.py's emulator with realistic state planted, so the
paths random RAM cannot reach are compared between the stock asm (build/baseline) and the C build
(build/eq_display):

  * hspi1 / hspi2 are initialised Puya HAL handles (READY, unlocked, Init fields as the firmware
    sets them, hspi2->hdmarx = hdma_spi2 with a valid channel) and SPI1/SPI2 SR read TXE with BSY
    and the FIFO levels clear, so the blocking HAL_SPI_Transmit byte path really runs and every
    command / parameter byte, window and NOR header byte is compared as an SPI DR write;
  * the two DMA entry points that would wait for an interrupt (HAL_SPI_Transmit_DMA = HAL_SPI_Transmit_DMA,
    HAL_SPI_Receive_DMA = HAL_SPI_Receive_DMA) are stubbed to "complete at once" in BOTH builds: their
    arguments are logged and compared (that includes the fill colour's stack address, which stock
    hands to DMA1 ch3 as CMAR), the handle goes READY and they return HAL_OK;
  * fn_08009c20 (the TIM16-driven ms delay) is stubbed the same way (argument logged, counter 0);
  * g_panel_type covers 0 / 1 / 2 and an unknown value (-> reset path);
  * for the config-record functions the page at 0x0800FF00 is blank (0xFF) and FLASH->SR idle, so
    erase / blank check / page program / verify all run (the program writes land in the
    emulated flash and are compared as flash writes);
  * the LCD bring-up state machine fn_08003074 is run through every state with the ms counter on
    both sides of each threshold.

Run after `tools/equiv.py src/display.c` has built build/baseline and build/eq_display:
    $PY tools/display_cov.py [scale] [fn ...]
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


def blank_cfg(img):
    b = bytearray(img)
    b[0xFF00:0xFF80] = b'\xff' * 0x80
    return bytes(b)


ea, eb = E.Emu(ia), E.Emu(ib)
ea_blank, eb_blank = blank_cfg(ia), blank_cfg(ib)

# ---- planted state: RAM and MMIO, applied inside equiv's fill() ---------------------------------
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
    if n == 0x2000:
        for a, (sz, v) in RAM_OVR.items():
            b[a - 0x20000000:a - 0x20000000 + sz] = (v & ((1 << (8 * sz)) - 1)).to_bytes(sz, 'little')
    elif n == MMIO_BLOB:
        for a, (sz, v) in MMIO_OVR.items():
            o = blob_off(a)
            b[o:o + sz] = v.to_bytes(sz, 'little')
    return bytes(b)


E.fill = fill

# ---- stubs ----------------------------------------------------------------------------------------
STUBS = ['HAL_SPI_Transmit_DMA', 'HAL_SPI_Receive_DMA', 'fn_08009c20', 'HAL_FLASHEx_Erase']
STUB_ERASE = [False]     # HAL_FLASHEx_Erase stubbed only for the config-record specs


# flash addresses (code / ROM data such as the 0x0800C000 image) move when code is replaced:
# compare them as symbol + offset
def symoff_table(syms):
    t = sorted((v & ~1, k) for k, v in syms.items() if 0x08000000 <= v < 0x08010000)
    return t


SYMA, SYMB = symoff_table(sa), symoff_table(sb)


def norm(v, table):
    if not (0x08000000 <= v < 0x08010000):
        return v
    lo, hi = 0, len(table)
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if table[mid][0] <= v: lo = mid
        else: hi = mid
    return '%s+%x' % (table[lo][1], v - table[lo][0])


class Arg:
    """a logged argument: equal if the raw values are equal, or both name the same symbol+offset"""
    def __init__(self, raw, sym):
        self.raw, self.sym = raw, sym
    def __eq__(self, o):
        return self.raw == o.raw or (isinstance(self.sym, str) and self.sym == o.sym)
    def __repr__(self):
        return self.sym if isinstance(self.sym, str) else hex(self.raw)


def install_stubs(emu, syms):
    emu.hallog = []
    table = SYMA if emu is ea else SYMB

    def mk(name):
        nargs = 1 if name == 'fn_08009c20' else 3
        def cb(uc, addr, size, _):
            if name == 'HAL_FLASHEx_Erase':
                # the emulator's flash is plain memory (the erase trigger store would leave
                # 0x000000FF): log the erase request, blank the page, PageError = 0xFFFFFFFF, OK
                if not STUB_ERASE[0]:
                    return
                e = struct.unpack('<3I', uc.mem_read(uc.reg_read(UC_ARM_REG_R0), 12))
                emu.hallog.append((name, tuple(Arg(v, v) for v in e)))
                uc.mem_write(e[1], b'\xff' * 0x80 * max(1, min(e[2], 4)))
                uc.mem_write(uc.reg_read(UC_ARM_REG_R1), b'\xff\xff\xff\xff')
                uc.reg_write(UC_ARM_REG_R0, 0)
                uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
                return
            args = tuple(uc.reg_read(r) for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2))[:nargs]
            emu.hallog.append((name, tuple(Arg(a, norm(a, table)) for a in args)))
            if name == 'fn_08009c20':
                uc.mem_write(0x20000148, b'\0\0\0\0')               # delay counter ran down
            elif 0x20000000 <= args[0] < 0x20001F00:
                # what the HAL call leaves in the handle: buffer pointer, then READY (completed)
                uc.mem_write(args[0] + (0x28 if name == 'HAL_SPI_Transmit_DMA' else 0x30), struct.pack('<I', args[1]))
                uc.mem_write(args[0] + 0x49, b'\x01')
            uc.reg_write(UC_ARM_REG_R0, 0)                           # HAL_OK
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))
        return cb
    for n in STUBS:
        emu.uc.hook_add(UC_HOOK_CODE, mk(n), begin=sa[n] if emu is ea else sb[n],
                        end=sa[n] if emu is ea else sb[n])


install_stubs(ea, sa); install_stubs(eb, sb)

# ---- state -----------------------------------------------------------------------------------------
U8, U16, U32 = 1, 2, 4
SPI1, SPI2 = 0x40013000, 0x40003800
HSPI1, HSPI2, HDMA_SPI1, HDMA_SPI2 = 0x20000964, 0x200009F8, 0x200009B4, 0x20000A48


def dma_handle(base, inst):
    return {base: (U32, inst), base + 0x20: (U8, 0), base + 0x21: (U8, 1),
            base + 0x3C: (U32, 0x40020000), base + 0x40: (U32, 4 if inst == 0x4002001C else 8)}


def spi_handle(r, base, inst, prescaler, hdmatx, hdmarx):
    d = {base: (U32, inst), base + 0x04: (U32, 0x104), base + 0x08: (U32, 0), base + 0x0C: (U32, 0x700),
         base + 0x10: (U32, 0), base + 0x14: (U32, 0), base + 0x18: (U32, 0x200), base + 0x1C: (U32, prescaler),
         base + 0x20: (U32, 0), base + 0x24: (U32, 0), base + 0x40: (U32, hdmatx), base + 0x44: (U32, hdmarx),
         base + 0x48: (U8, 0), base + 0x49: (U8, r.choice([1, 1, 1, 1, 1, 0, 2])), base + 0x4C: (U32, 0)}
    return d


def base_state(r):
    d = {}
    d.update(spi_handle(r, HSPI1, SPI1, 0, HDMA_SPI1, 0))
    d.update(spi_handle(r, HSPI2, SPI2, 8, 0, HDMA_SPI2))
    d.update(dma_handle(HDMA_SPI1, 0x40020030))
    d.update(dma_handle(HDMA_SPI2, 0x4002001C))
    d[0x20000154] = (U8, r.choice([0, 0, 1, 1, 2, 2, 3]))            # g_panel_type
    d[0x20000228] = (U8, r.choice([0, 0, 1, r.getrandbits(8)]))       # g_theme
    return d


def cfg_ram_state(r):
    """RAM image equal to the blank page (verify passes) or differing in one word"""
    d = base_state(r)
    bad = r.choice([None, None, r.randrange(32)])
    for i in range(32):
        d[0x20000CB0 + 4 * i] = (U32, 0xFFFFFFFF if i != bad else r.getrandbits(32))
    return d


def lcd_sm_state(r):
    d = base_state(r)
    st = r.choice(list(range(15)) + [r.getrandbits(8)])
    d[0x20000151] = (U8, st)
    d[0x20000152] = (U16, r.choice([0, 0x14, 0x15, 0x77, 0x78, 0xA0, 0xA1, 0x28, 0x29, 0x200, r.getrandbits(16)]))
    d[0x200000D6] = (U8, r.choice([0, 1, 1, 2]))
    d[0x200000D5] = (U8, r.choice([0, 1, 1, 2]))
    return d


def anim_state(r):
    d = base_state(r)
    d[0x20000108] = (U8, r.choice([0, 5, 22, 23, 24, 0xFF]))        # full-screen frame
    d[0x20000109] = (U8, r.choice([0, 4, 5, 6, 0xFF]))             # divider
    d[0x2000010A] = (U8, r.choice([0, 1, 10, 0xFF]))                # puff slow-down
    d[0x2000010B] = (U8, r.choice([0, 1, 2, 0xFF]))
    d[0x2000010C] = (U8, r.choice([0, 22, 23, 24, 0xFF]))
    d[0x2000010D] = (U8, r.choice([0, 20, 21, 22, 40, 0xFF]))
    return d


def juice_state(r):
    d = base_state(r)
    d[0x200000D9] = (U8, r.choice([0, 4, 0xFF, r.getrandbits(8)]))
    d[0x200001F9] = (U8, r.choice([0, 1, 2, 5, 6]))
    usage = r.choice([0, 1, 0x11F1C, 0x23E38 + 5, 0x50910 - 1, 0x50910, r.getrandbits(20)])
    d[0x2000021C] = (U32, usage)
    d[0x20000220] = (U32, r.choice([usage, usage, usage + 1]))
    d[0x20000110] = (U16, r.choice([0, 50, 51, 0xFFFF]))
    d[0x200000DA] = (U8, r.choice([0, 0x80, 0xFF, r.getrandbits(8)]))
    return d


def home_state(r):
    d = juice_state(r)
    d[0x200000DD] = (U8, r.choice([0, 2, 4, 6, 0xFF, r.getrandbits(8)]))
    d[0x200001F8] = (U8, r.choice([0, 3, 5, 9]))
    d[0x20000142] = (U8, r.choice([0, 50, 99, 100, 0xFF]))
    return d


A = args_display.ARGS
coord = lambda r: r.choice([0, 5, 0x10, 0x43, 79, r.randrange(0, 256)])
size = lambda r: r.choice([1, 8, 0x14, 0x50, 0xA0, r.randrange(1, 161)])
noargs = lambda r: []
MMIO_IDLE = {SPI1 + 8: (U32, 0x0002), SPI2 + 8: (U32, 0x0002), 0x40022010: (U32, 0)}

# name -> (args generator, RAM plant, instruction limit, trials, blank config page)
SPEC = {
    'fn_080069c4':   (A['fn_080069c4'], base_state, 200000, 600, False),
    'fn_08006a10':   (A['fn_08006a10'], base_state, 200000, 600, False),
    'fn_08001960':   (lambda r: [coord(r), coord(r), size(r), size(r)], base_state, 400000, 600, False),
    'fn_08002854':   (noargs, base_state, 4000000, 120, False),
    'fn_08002fbc':   (noargs, base_state, 4000000, 120, False),
    'fn_08003074':   (noargs, lcd_sm_state, 4000000, 600, False),
    'fn_080013e0':   (lambda r: [coord(r), coord(r), size(r), size(r)], base_state, 600000, 400, False),
    'fn_08006428':   (lambda r: [coord(r), coord(r), size(r), size(r)], base_state, 600000, 400, False),
    'fn_08006ad0':   (noargs, base_state, 600000, 300, False),
    'fn_08009cc8':   (lambda r: [coord(r), coord(r), size(r), size(r)], base_state, 600000, 300, False),
    'fn_08009d38':   (noargs, base_state, 600000, 300, False),
    'nor_read':      (lambda r: [0x4001300C, r.getrandbits(24), r.choice([2, 0x160, 0x6400, r.getrandbits(16)])],
                      base_state, 600000, 400, False),
    'fn_08007648':   (A['fn_08007648'], base_state, 600000, 400, False),
    'fn_0800ad18':   (A['fn_0800ad18'], base_state, 600000, 400, False),
    'blit_rect':     (lambda r: [coord(r), coord(r), size(r), size(r)], base_state, 800000, 400, False),
    'fn_08001bf4':   (A['fn_08001bf4'], base_state, 800000, 300, False),
    'fn_0800636c':   (A['fn_0800636c'], base_state, 1600000, 300, False),
    'fn_08001c14':   (A['fn_08001c14'], base_state, 4000000, 300, False),
    'fn_08002090':   (A['fn_08002090'], base_state, 4000000, 300, False),
    'fn_080024f0':   (noargs, base_state, 800000, 300, False),
    'fn_080072e4':   (noargs, anim_state, 800000, 400, False),
    'fn_080085c4':   (noargs, anim_state, 800000, 400, False),
    'fn_08009dc8':   (noargs, anim_state, 800000, 200, False),
    'fn_0800638c':   (noargs, home_state, 6000000, 300, True),
    'fn_0800907c':   (noargs, home_state, 6000000, 300, True),
    'fn_0800791c':   (noargs, juice_state, 6000000, 400, True),
    'fn_08006914':   (noargs, base_state, 600000, 300, False),
    'spi_init_variant_': (A['spi_init_variant_'], base_state, 600000, 300, False),
    'fn_08007b8c':   (noargs, base_state, 600000, 300, False),
    'fn_08007bec':   (noargs, base_state, 600000, 300, False),
    'fn_080054c4':   (lambda r: [HSPI2], base_state, 600000, 300, False),
    'fn_080065dc':   (noargs, base_state, 600000, 200, False),
    'cfg_blank_check': (noargs, base_state, 200000, 100, True),
    'cfg_erase_page': (noargs, base_state, 400000, 200, True),
    'cfg_program':   (noargs, base_state, 400000, 200, True),
    'cfg_verify':    (noargs, cfg_ram_state, 200000, 100, True),
    'fn_08007ab0':   (noargs, base_state, 2000000, 200, True),
    'fn_08008798':   (noargs, juice_state, 2000000, 200, True),
    'fn_080088d4':   (noargs, base_state, 600000, 300, False),
    'fn_0800aacc':   (A['fn_0800aacc'], base_state, 200000, 300, False),
}


def main():
    scale = float(sys.argv[1]) if len(sys.argv) > 1 else 1.0
    only = sys.argv[2:]
    any_bad = 0
    for f, (gen, plant, limit, n, blank) in SPEC.items():
        if only and f not in only:
            continue
        ea.image, eb.image = (ea_blank, eb_blank) if blank else (ia, ib)
        STUB_ERASE[0] = blank
        n = max(1, int(n * scale))
        bad, ends, first = 0, {}, None
        for t in range(n):
            seed = 4242000 + t
            r = random.Random(seed)
            RAM_OVR.clear(); RAM_OVR.update(plant(r))
            MMIO_OVR.clear(); MMIO_OVR.update(MMIO_IDLE)
            args = gen(E.R(seed ^ 0x5A5A))
            ea.hallog, eb.hallog = [], []
            A_ = ea.run(seed, sa[f], args, limit, t % 4 != 3)
            B_ = eb.run(seed, sb[f], args, limit, t % 4 != 3)
            ends[A_.end.split(':')[0]] = ends.get(A_.end.split(':')[0], 0) + 1
            why = []
            if A_.end != B_.end: why.append('end %s vs %s' % (A_.end, B_.end))
            wa, wb, ra, rb = A_.wlog, B_.wlog, A_.rlog, B_.rlog
            if A_.end == 'limit' or B_.end == 'limit':
                k = min(len(wa), len(wb)); wa, wb = wa[:k], wb[:k]
                k = min(len(ra), len(rb)); ra, rb = ra[:k], rb[:k]
            if wa != wb:
                k = next((i for i in range(min(len(wa), len(wb))) if wa[i] != wb[i]), min(len(wa), len(wb)))
                why.append('MMIO write #%d of %d/%d: %s vs %s' % (k, len(wa), len(wb),
                           wa[k] if k < len(wa) else '-', wb[k] if k < len(wb) else '-'))
            if ra != rb: why.append('MMIO reads (%d vs %d)' % (len(ra), len(rb)))
            ha, hb = ea.hallog, eb.hallog
            if A_.end == 'limit' or B_.end == 'limit':
                k = min(len(ha), len(hb)); ha, hb = ha[:k], hb[:k]
            if ha != hb:
                k = next((i for i in range(min(len(ha), len(hb))) if ha[i] != hb[i]), min(len(ha), len(hb)))
                why.append('stub call #%d of %d/%d: %s vs %s' % (k, len(ha), len(hb),
                           ha[k] if k < len(ha) else '-', hb[k] if k < len(hb) else '-'))
            if A_.end == 'return' and B_.end == 'return' and A_.ram != B_.ram:
                d = [i for i in range(0, len(A_.ram), 4) if A_.ram[i:i + 4] != B_.ram[i:i + 4] and
                     not isinstance(norm(struct.unpack_from('<I', A_.ram, i)[0], SYMA), str) or
                     A_.ram[i:i + 4] != B_.ram[i:i + 4] and
                     norm(struct.unpack_from('<I', A_.ram, i)[0], SYMA) != norm(struct.unpack_from('<I', B_.ram, i)[0], SYMB)]
                if d:
                    why.append('RAM %s' % ' '.join('%08x' % (0x20000000 + i) for i in d[:6]))
            if why:
                bad += 1
                if first is None: first = (t, why, args)
        print('%-18s %s %d/%d   endings %s' % (f, 'OK  ' if not bad else 'FAIL', bad, n,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        if first:
            print('   first: trial %d args %s: %s' % (first[0], [hex(a & 0xFFFFFFFF) for a in first[2]], ' | '.join(first[1])))
        any_bad += bad > 0
    sys.exit(1 if any_bad else 0)


if __name__ == '__main__':
    main()
