# args_ui.py -- argument generators for src/ui.c (see tools/equiv.py header)


def _n(r):
    return r.choice([0, 1, 2, 3, 4, 5, 8, 8, 8, 10, 16, r.randrange(0, 20)])


ARGS = {
    'ui_draw_battery_icon': lambda r: [r.choice([0, 1, 2, 5, 9, 10, r.randrange(0, 11)])],
    'filter_trimmed_mean_u16': lambda r: [r.ram_ptr(64), _n(r)],
    'filter_trimmed_mean_u32': lambda r: [r.ram_ptr(96), _n(r)],
}

# Stack-address artefact: these functions reach the image blitter (lcd lcd_blit_xflash / lcd_fill_rect), which
# programs DMA CH5 MADDR (0x40020064) with the address of a byte on its own stack. A gcc caller of a
# 5-argument function has a 16-byte frame where ARMCC uses 8 (gcc rounds the outgoing-argument area to 8),
# so that one written pointer is 8 bytes lower; every other write/read/RAM byte is identical.
# tools/ui_cov.py masks exactly such stack-window values (and logs the byte the DMA would send instead)
# and reports these functions OK in all three variants, with planted thresholds and DMA/SPI flags.
_STACK = 'DMA CH5 MADDR = blitter stack address, shifted by the gcc frame size; verified by tools/ui_cov.py'
KNOWN = {f: _STACK for f in ('ui_screen_plugin', 'ui_plugin_logo_step', 'ui_plugin_start', 'ui_dispatch', 'ui_screen_version',
                             'ui_screen_afterpuff', 'ui_home_battery', 'ui_screen_home')}
