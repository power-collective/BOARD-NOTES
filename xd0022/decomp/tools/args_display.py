"""equiv.py argument generators for src/display.c (TFT / asset NOR / backlight / config record).

Stack arguments (5th and later: blit_rect's NOR address, the fill colour, fn_08009cc8's image
pointer) are not generated: they come from the random emulation-only stack, identically in both
builds. Directed coverage with READY SPI handles, completing DMA, panel types, blank config page
and so on is in tools/display_cov.py."""

SPI1, SPI2 = 0x40013000, 0x40003800
GPIOA, GPIOB, GPIOF = 0x50000000, 0x50000400, 0x50001400


def _coord(r):
    return r.choice([0, 1, 5, 0x10, 0x18, 0x1A, 0x20, 0x43, 79, 80, 159, 160, 0xFF, 0x100,
                     r.randrange(0, 200), r.getrandbits(16), r.getrandbits(32)])


def _size(r):
    return r.choice([1, 2, 8, 0x0D, 0x10, 0x14, 0x20, 0x36, 0x3E, 0x50, 0x7C, 0xA0,
                     r.randrange(0, 161), r.getrandbits(32)])


def _level(r):
    return r.choice([0, 1, 2, 3, 4, 5, 6, 7, 0xFF, -1, -5, 0x7FFFFFFF, r.getrandbits(32)])


def _nor_addr(r):
    return r.choice([0x8, 0x6408, 0xF460, 0xA5460, 0x141160, 0x141820, 0x18FFA0, 0x13B460,
                     r.getrandbits(24), r.getrandbits(32)])


ARGS = {
    'fn_08000f70':    lambda r: [r.choice([0x40002000, 0x40000400, 0x40012C00]), r.getrandbits(32)],
    'gpio_clr': lambda r: [r.choice([GPIOA, GPIOB, GPIOF]), r.getrandbits(16)],
    'gpio_set':  lambda r: [r.choice([GPIOA, GPIOB, GPIOF]), r.getrandbits(16)],
    'fn_08008244':    lambda r: [r.choice([0, 1, 0xFA0, 0xFA1, r.getrandbits(16), r.getrandbits(32)])],
    'fn_080054c4':    lambda r: [r.choice([0x200009F8, 0x200009F8, 0x20000964, r.ram_ptr(0x50)])],
    'spi_init_variant_': lambda r: [r.choice([0, 1, 2, r.getrandbits(32)])],
    'fn_080069c4':    lambda r: [r.choice([0x2A, 0x2B, 0x2C, 0x11, 0x29, r.byte(), r.getrandbits(32)])],
    'fn_08006a10':    lambda r: [r.choice([0, 0x84, 0x9F, r.byte(), r.getrandbits(32)])],
    'fn_08001960':    lambda r: [_coord(r), _coord(r), _size(r), _size(r)],
    'fn_080013e0':    lambda r: [_coord(r), _coord(r), _size(r), _size(r)],
    'fn_08006428':    lambda r: [_coord(r), _coord(r), _size(r), _size(r)],
    'blit_rect':      lambda r: [_coord(r), _coord(r), _size(r), _size(r)],
    'fn_08009cc8':    lambda r: [_coord(r), _coord(r), _size(r), _size(r)],
    'nor_read':       lambda r: [r.choice([0x4001300C, r.ram_ptr(64)]), _nor_addr(r),
                                 r.choice([2, 0x160, 0x6400, r.getrandbits(16), r.getrandbits(32)])],
    'fn_08007648':    lambda r: [r.ram_ptr(64), _nor_addr(r), r.choice([0, 1, 4, 16, 64, r.getrandbits(16)])],
    'fn_0800ad18':    lambda r: [r.ram_ptr(64), _nor_addr(r), r.choice([0, 1, 4, 16, 64, r.getrandbits(16)])],
    # sprite index: callers pass 0..4; beyond the table stock and C read different bytes (the table
    # moves when code is replaced), so stay within the table and the 5x8-byte table after it
    'fn_08001bf4':    lambda r: [r.randrange(0, 5)],
    'fn_0800636c':    lambda r: [r.randrange(0, 5)],
    'fn_08001c14':    lambda r: [_level(r)],
    'fn_08002090':    lambda r: [_level(r)],
    'fn_080090a0':    lambda r: [r.choice([4, 0x04, 0xDA, 0xDB, 0xDC, r.byte(), r.getrandbits(32)])],
    'fn_0800aacc':    lambda r: [r.choice([4, 4, 0xDA, r.byte(), r.getrandbits(32)])],
}

KNOWN = {
    'fn_08006914': 'random-state artefact (3/2000): with random DMA/SPI handle contents, HAL_SPI_DeInit/'
                   'Init and fn_08006448 (HAL_DMA_DeInit/Init) write through random pointers and can leave '
                   'hspi1.Instance pointing into the code area; the final Instance->CR1 |= SPE then '
                   'reads and writes back a flash word whose content differs because the code moved '
                   '(same address in both builds, value = old code word | 0x40). With initialised '
                   'handles (tools/display_cov.py) the function is OK.',
}
