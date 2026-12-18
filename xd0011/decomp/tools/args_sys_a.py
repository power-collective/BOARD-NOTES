# args_sys_a.py -- argument generators / known artefacts for src/sys_a_tick_irq.c (see tools/equiv.py)
NUMBUF = 0x20000158       # 40 x 13 composition buffer (only destination the stock code passes)
GLYPH = 0x20000958        # glyph buffer (only source the stock code passes)

ARGS = {
    # clock_config(sysclk_hz, src): only (48 MHz, HSI) is used; src outside {0,1} reads a stale
    # register as PLL multiplier -> not generated (same as XD0007)
    'clock_config': lambda r: [r.choice([32000000, 48000000, 48000000, r.small()]), r.choice([0, 1])],
    # spi_delay(n): keep n inside the instruction limit
    'fnm1_08001df0': lambda r: [r.choice([0, 1, 2, 10, 100, r.randrange(0, 5000)])],
    # number_split_digits / draw_percent(v): battery percent 0..100 normally, any u32 allowed
    'fnm1_080018cc': lambda r: [r.choice([0, 5, 9, 10, 99, 100, 101, 999, 1000, 9999, 10000, r.getrandbits(16),
                                          r.getrandbits(32)])],
    'fnm1_08001e04': lambda r: [r.choice([0, 5, 9, 10, 99, 100, 101, 999, r.getrandbits(32)])],
    # anim_idle_tick(idx): table index (stock passes small indices)
    'fnm1_08001338': lambda r: [r.choice([0, 1, 2, 3, 4, 5, r.randrange(0, 16)])],
    # blit_rgb565(dst, x, y, h, w, src, stride): only 4 register args are set by equiv.py; the 3
    # stack args are random stack words -> loops may run until the limit, identically in both builds.
    # dst stays in low SRAM so that a runaway copy (huge random w/stride) cannot reach the stack
    # (SP = 0x20001F00) within the instruction limit: overwriting its own frame would make the
    # result depend on the compiler's frame layout, which is not stock behaviour worth comparing.
    'fnm1_080012dc': lambda r: [r.choice([NUMBUF, NUMBUF, 0x20000000 + r.randrange(0, 0x800)]),
                                r.choice([0, 6, 0x11, 0x1b, r.byte()]),
                                r.choice([0, 0, 1, r.randrange(0, 14)]), r.choice([0, 1, 13, r.randrange(0, 20)])],
}


KNOWN = {
    'fnm1_08002a00': 'lcd_power_on: the final lcd_fill_rect(0,0,128,160,0) is called 8 bytes deeper than stock '
                     '(ARMCC keeps the 5th argument in the pushed r3 slot, gcc needs a 16-byte frame), so the '
                     'stack address lcd_fill_rect hands to DMA CMAR differs by 8; the transferred data is the same. '
                     'Everything else (incl. that call\'s arguments) is verified exactly by tools/sys_a_cov.py.',
}

# Pinned real-boot values (include/stale.h): stock never writes some init-struct fields, so its library init
# call reads whatever an earlier call left on the stack. The C port writes the value a real boot gives.
_PIN = ('pinned real-boot value: stock reads uninitialised stack here; the C port pins the value a real boot '
        'gives (include/stale.h; measured by tools/boottrace.py, which is identical stock vs C over 100000 ticks '
        'x 6 seeds, idr-a 0x80/0x88, incl. sleep/wake). Random-state stack therefore differs by design. %s')
KNOWN.update({
    'draw_exti_init': _PIN % 'PA0 EXTI0: GPIO_Pull = STALE_EXTI0_PULL_BOOT (0), GPIO_Current = 1, NVIC priority byte 2 (stock 0x92 from r6 = scatter-table end).',
})
import os as _os
if _os.environ.get('SYS_A_COV'):        # tools/sys_a_cov.py checks it with that one SP excluded
    KNOWN = {}
