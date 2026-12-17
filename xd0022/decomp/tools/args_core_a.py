"""Argument generators for src/board.c (core_a module) in tools/equiv.py.

fn_08001330 / fn_08001378 get RET_MAGIC as the callback: calling it ends the emulated call at
the callback with r0 = the value passed, in both builds alike (callback addresses cannot be
shared otherwise, because code moves between the two images)."""
RET_CB = 0x0800FFF0 | 1


def _cmp_args(r):
    a = r.ram_ptr(64)
    b = a if r.random() < 0.3 else r.ram_ptr(64)
    if r.random() < 0.3:                       # stock SRAM (random content) instead of scratch
        a = 0x20000000 + r.randrange(0, 0x1000)
    return [a, b, r.choice([0, 1, 2, 4, 8, 16, 32, r.byte()])]


ARGS = {
    'fn_08001330': lambda r: [r.choice([0, 1, 2, 3, 5, 10, 20, 0xFFFFFFFF, r.small()]), RET_CB],
    'fn_08001378': lambda r: [r.choice([0, 1, 2, 3, 5, 10, 20, 0xFFFFFFFF, r.small()]), RET_CB],
    'fn_080013c0': _cmp_args,
    'HAL_GPIO_EXTI_Callback': lambda r: [r.choice([0, 1, 2, 4, 8, 3, r.small()])],
    'fn_08006448': lambda r: [r.small(), r.small(), r.choice([0, 1, 2, 3, 4, 0xFF, r.small()])],
    'fn_080016f8': lambda r: [r.choice([300000, 0, 0xFFFFFFFF, r.getrandbits(20)]),
                              r.choice([290000, 0, 0xFFFFFFFF, r.getrandbits(20)]),
                              r.choice([285000, 0, 0xFFFFFFFF, r.getrandbits(20)])],
    'delay_loop': lambda r: [r.choice([0, 1, 2, 5, 20, 100])],
}

_DMA_FLASH = ('hdma_spi1_tx (0x200009B4) has no handle fix-up in equiv.py, so its random .Instance '
              'sometimes points into flash and HAL_DMA_DeInit read-modify-writes flash bytes that '
              'differ between the two images (~3 in 2000 trials); with a valid handle '
              'tools/core_a_cov.py passes')
KNOWN = {'fn_08006448': _DMA_FLASH, 'fn_08006888': _DMA_FLASH}
