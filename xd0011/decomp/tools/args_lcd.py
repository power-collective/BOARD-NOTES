# args_lcd.py -- argument generators and KNOWN entries for src/lcd.c and src/spiflash.c (see tools/equiv.py).
# Stack arguments (5th arg of lcd_blit_xflash, lcd_fill_rect, lcd_draw_xflash, fnm1_080065c4/fnm1_08006600) cannot be
# set here: they come from random RAM at SP; the directed harness tools/lcd_cov.py plants them.
# Arguments are passed already narrowed (AAPCS: the caller extends u8/u16 arguments).

def _coord(r):
    return r.choice([0, 1, 4, 0x22, 0x34, 0x54, 0x79, 127, 128, 159, 160, 0xFF, 0x100, r.getrandbits(8), r.getrandbits(32)])


def _dim(r):
    return r.choice([0, 1, 2, 8, 16, 32, 36, 40, 60, 72, 120, 128, 160, r.getrandbits(8), r.getrandbits(16), r.getrandbits(32)])


def _addr(r):
    return r.choice([0, 0x3FF000, 0x3FFF00, 0x80, 0xFF, 0x100, 0x1234, 0x124710, r.getrandbits(22), r.getrandbits(24),
                     r.getrandbits(24) & ~0xFF, r.getrandbits(32)])


def _len(r):
    return r.choice([0, 1, 5, 0x80, 0xFF, 0x100, 0x101, 0x1FF, 0x200, 0x2FF, r.randrange(0, 0x300)])


def _a24(r):
    # also hit every page-split edge: n = room-in-first-page + k*256 + {-1,0,1,2}
    a = _addr(r)
    if r.random() < 0.5:
        a = (a & ~0xFF) | r.choice([0, 1, 0x80, 0xFB, 0xFF, r.getrandbits(8)])
        room = 0x100 - (a & 0xFF)
        n = max(0, room + 0x100 * r.randrange(0, 3) + r.choice([-1, 0, 1, 2, r.randrange(-8, 8)]))
    else:
        n = _len(r)
    return [r.ram_ptr(0x400), a, n & 0xFFFF]


ARGS = {
    # lcd.c
    'fnm1_08001938': lambda r: [_coord(r), _coord(r), _dim(r), _dim(r)],
    'fnm1_08001dfa': lambda r: [r.choice([0, 1, 2, 10, 100, r.getrandbits(8)])],
    'fnm1_08001ff0': lambda r: [r.choice([0, 1, 2, 3, 4, 5, 6, 7, r.getrandbits(8)])],
    # mode is 0..3 at every call site; other values leave DMA_InitType size fields uninitialised in stock
    'lcd_dma_tx': lambda r: [r.getrandbits(32), r.small(), r.choice([0, 1, 2, 3])],
    'lcd_spi_config': lambda r: [r.choice([0, 1, 2, 0x100, r.getrandbits(32)])],
    'lcd_write_bytes': lambda r: [r.getrandbits(32), r.small()],
    'fnm1_080034ac': lambda r: [r.small()],
    'fnm1_080034cc': lambda r: [r.small()],
    'xflash_dma_setup': lambda r: [r.getrandbits(32), r.small(), r.choice([0, 1, 1, 2, r.getrandbits(32)])],
    'lcd_blit_xflash': lambda r: [_coord(r), _coord(r), _dim(r), _dim(r)],
    'lcd_fill_rect': lambda r: [_coord(r), _coord(r), _dim(r), _dim(r)],
    'lcd_draw_xflash': lambda r: [_coord(r), _coord(r), _dim(r), _dim(r)],
    'fnm1_080065c4': lambda r: [_coord(r), _coord(r), _dim(r), _dim(r)],
    'fnm1_08006600': lambda r: [_coord(r), _coord(r), _dim(r), _dim(r)],
    # spiflash.c
    'spi2_xfer': lambda r: [r.byte()],
    'flash_sector_erase': lambda r: [_addr(r)],
    # reads are capped at 0x140 bytes so a full read stays well inside equiv.py's 50000-instruction budget
    'flash_read': lambda r: [r.ram_ptr(0x300), _addr(r), min(_len(r), 0x140)],
    'flash_page_program': lambda r: [r.ram_ptr(0x300), _addr(r), _len(r)],
    'flash_write': lambda r: _a24(r),
}

_STACK = ('only difference: the DMA CH5 MADDR value (0x40020064) for a command/parameter byte, which '
          'lcd_write_cmd/data (fnm1_080034ac/cc) send from their own stack frame; that address depends on the frame '
          'sizes of every caller (ARMCC vs gcc), not on behaviour. tools/lcd_cov.py compares these functions exactly, '
          'with that address normalised and the byte itself checked.')
# only the functions that actually show it at -n 2000 (a planted bug in a KNOWN function would be masked here)
KNOWN = {f: _STACK for f in ('fnm1_08001938', 'lcd_blit_xflash', 'fnm1_08001ff0', 'fnm1_08002f8c', 'lcd_fill_rect',
                             'lcd_draw_xflash', 'fnm1_080065c4', 'fnm1_08006600', 'fnm1_0800663c', 'fnm1_08007900')}

# Pinned real-boot values (include/stale.h): stock never writes some init-struct fields, so its library init
# call reads whatever an earlier call left on the stack. The C port writes the value a real boot gives.
_PIN = ('pinned real-boot value: stock reads uninitialised stack here; the C port pins the value a real boot '
        'gives (include/stale.h; measured by tools/boottrace.py, which is identical stock vs C over 100000 ticks '
        'x 6 seeds, idr-a 0x80/0x88, incl. sleep/wake). Random-state stack therefore differs by design. %s')
KNOWN.update({
    'lcd_spi_shutdown': _PIN % 'GPIO_Pull/Speed/Current = the last lcd_draw_xflash call (g_xflash_last: h<<16|w, addr, x).',
    'flash_spi_power_down': _PIN % 'GPIO_Pull/Speed/Current = the last lcd_draw_xflash call (g_xflash_last: h<<16|w, addr, x).',
})
