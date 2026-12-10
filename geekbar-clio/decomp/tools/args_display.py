"""equiv.py argument generators for src/display.c (TFT drawing path).

Stack arguments (5th and later) are not generated: they come from the random emulation-only
stack, identically in both builds. Directed coverage with a planted rectangle queue, READY SPI
handles and completing HAL DMA calls is in tools/display_cov.py."""

def _flag(r):
    return r.choice([0, 1, 1, 1, 2, r.getrandbits(32)])

def _coord(r):
    return r.choice([0, 3, 17, 0x11, 0x35, 0x86, 28, 50, 79, 80, 159, 160, 0xFFFF, -1, -5,
                     r.randrange(0, 200), r.getrandbits(32) & 0x7FFFFFFF, r.getrandbits(32)])

def _value(r):
    return r.choice([0, 1, 5, 9, 10, 11, 19, 20, 42, 99, 100, 101, 255, -1, -42,
                     r.randrange(0, 120), r.getrandbits(32)])

ARGS = {
    'spi_enable':    lambda r: [0x40013000],
    'spi_busy':      lambda r: [0x40013000],
    'spi_txe':       lambda r: [0x40013000],
    'spi_send':      lambda r: [0x40013000, r.getrandbits(32)],
    'fn_08005b24':   lambda r: [r.choice([1 << 12, 1 << 14, 1, r.getrandbits(32)])],
    'lcd_write_cmd': lambda r: [r.byte(), r.ram_ptr(16), r.choice([0, 1, 2, 4, 4, 4, 8])],
    'lcd_write_data': lambda r: [r.getrandbits(32)],
    'lcd_cmd':       lambda r: [r.getrandbits(32)],
    'lcd_data':      lambda r: [r.getrandbits(32)],
    'rgb888_to_565': lambda r: [r.getrandbits(32), r.getrandbits(32), r.getrandbits(32), r.getrandbits(32)],
    'fill_rect':     lambda r: [_coord(r), _coord(r), _coord(r), _coord(r)],
    'lcd_fill_dma':  lambda r: [r.ram_ptr(1024), r.getrandbits(32), r.getrandbits(32), r.getrandbits(32)],
    'fn_08006c00':   lambda r: [r.ram_ptr(16)],
    'fn_08006c10':   lambda r: [r.ram_ptr(16)],
    'fn_08006c2a':   lambda r: [r.ram_ptr(16)],
    'fn_08006c44':   lambda r: [r.ram_ptr(1024), r.ram_ptr(16)],
    'fn_0800278c':   lambda r: [_coord(r), _coord(r), _coord(r), _coord(r)],
    'fn_080065ac':   lambda r: [0x4001300C, r.getrandbits(24), r.choice([2, 260, 1760, 25600, r.getrandbits(16)])],
    'fn_080065e4':   lambda r: [r.choice([3, 5, 6, 0x9F, r.byte()]), r.getrandbits(32),
                                r.choice([0, 1, 2, 3, 3, 3, 4, r.byte()]), r.choice([0, 1, 1, 2])],
    'lcd_clear':     lambda r: [_coord(r), _coord(r), _coord(r), _coord(r)],
    'draw_icon':     lambda r: [_coord(r), r.choice([0x35, 0x86, _coord(r)]), _value(r), _flag(r)],
    'draw_digit':    lambda r: [_coord(r), _coord(r), _value(r), _flag(r)],
    'draw_number':   lambda r: [_coord(r), r.choice([0x11, 0x11, _coord(r)]), _value(r), _flag(r)],
    'fn_08002840':   lambda r: [r.getrandbits(32)],
}

KNOWN = {}
