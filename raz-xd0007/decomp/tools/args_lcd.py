# argument generators for src/lcd.c (see tools/equiv.py).  Stack arguments (5th arg of lcd_blit_xflash,
# lcd_fill_rect, lcd_draw_xflash, lcd_draw_bitmap) cannot be set here: they come from random RAM at SP; the directed
# harness tools/lcd_cov.py plants them.

def _coord(r):
    return r.choice([0, 1, 5, 10, 24, 40, 79, 80, 159, 160, 0xFF, 0x100, r.getrandbits(8), r.getrandbits(32)])

def _dim(r):
    return r.choice([0, 1, 2, 8, 16, 32, 60, 72, 80, 160, r.getrandbits(8), r.getrandbits(16), r.getrandbits(32)])

ARGS = {
    'lcd_set_window': lambda r: [_coord(r), _coord(r), _dim(r), _dim(r)],
    'delay_short': lambda r: [r.choice([0, 1, 2, 10, 100, r.getrandbits(8)])],
    # mode is 0..3 at every call site; other values leave DMA_InitType size fields uninitialised in stock
    'lcd_dma_tx': lambda r: [r.getrandbits(32), r.small(), r.choice([0, 1, 2, 3])],
    'lcd_spi_config': lambda r: [r.choice([0, 1, 2, 0x100, r.getrandbits(32)])],
    'lcd_write_bytes': lambda r: [r.getrandbits(32), r.small()],
    'lcd_write_cmd': lambda r: [r.small()],
    'lcd_write_data': lambda r: [r.small()],
    'xflash_dma_setup': lambda r: [r.getrandbits(32), r.small(), r.choice([0, 1, 1, 2, r.getrandbits(32)])],
    'lcd_blit_xflash': lambda r: [_coord(r), _coord(r), _dim(r), _dim(r)],
    'lcd_fill_rect': lambda r: [_coord(r), _coord(r), _dim(r), _dim(r)],
    'lcd_draw_xflash': lambda r: [_coord(r), _coord(r), _dim(r), _dim(r)],
    'lcd_draw_bitmap': lambda r: [_coord(r), _coord(r), _dim(r), _dim(r)],
}

_STACK = ('only difference: the DMA CH5 MADDR value (0x40020064) for a command/parameter byte, which '
          'lcd_write_cmd/data send from their own stack frame; that address depends on the frame sizes of every '
          'caller (ARMCC vs gcc), not on behaviour. tools/lcd_cov.py compares these functions exactly, with that '
          'address normalised and the byte itself checked.')
KNOWN = {f: _STACK for f in ('lcd_set_window', 'lcd_blit_xflash', 'lcd_init_regs', 'lcd_fill_rect', 'lcd_draw_xflash',
                             'lcd_draw_bitmap', 'lcd_draw_version_bitmap', 'lcd_power_on_blocking', 'lcd_power_on_step', 'lcd_power_on_task')}

_PIN = 'stock reads uninitialised stack here; the C port pins the value a real boot gives (measured by tools/boottrace.py, which is identical stock vs C over 40000 ticks incl. sleep/wake). Random-state stack therefore differs by design. %s'
KNOWN['lcd_spi_shutdown'] = _PIN % 'GPIO_Pull = 0x080010B5, GPIO_Current = 1 (sleep pin parking).'
