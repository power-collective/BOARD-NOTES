"""equiv.py argument generators for src/display.c (PLS916H leftovers, charlieplex panel, RGB PWM,
TIM16 tick callback)."""

def _htim(r):   # handle pointer: htim16 (TIM16 -> real work), htim1, htim3, or a random RAM word
    return r.choice([0x20000788, 0x20000788, 0x20000788, 0x20000C38, 0x20000808, r.ram_ptr(4)])

ARGS = {
    'fn_08000cd0': lambda r: [r.choice([0, 1, 2, 0x100, 0x80000000, r.getrandbits(32)])],
    'fn_08000cf4': lambda r: [r.choice([0, 1, 2, 0x100, 0x80000000, r.getrandbits(32)])],
    'fn_08005a24': lambda r: [r.getrandbits(32)],
    'pls_send_marker': lambda r: [r.choice([1, 2, 4, r.getrandbits(32)])],
    'pls_fill': lambda r: [r.choice([0, 0xFF, r.getrandbits(32)])],
    'pls_send_chunk': lambda r: [r.ram_ptr(288)],
    # pin index 1..5 only: anything else reads past the 5-entry ROM pin table into bytes that
    # differ between the two builds (rodata moves when code is replaced)
    'fn_08005e5c': lambda r: [r.randrange(1, 6), r.choice([0, 1, 2, 3, 0xFF, r.getrandbits(32)])],
    'fn_08006610': lambda r: [r.choice([0, 1, 2, 3, 4, 5, 6, r.getrandbits(32)]),
                              r.choice([0, 0, 1, 0x100, r.getrandbits(32)])],
    'fn_08006220': lambda r: [r.choice([0, 0, 1, 0xFF, 0x100, r.getrandbits(32)])],
    'fn_080065e4': lambda r: [r.choice([0, 1, 0xFF, 0x80000000, 0xFFFFFFFF, r.getrandbits(32)])],
    'fn_08006190': lambda r: [r.choice([0, 1, 9, 10, 11, 42, 99, 100, 101, 199, 255, r.randrange(0, 1000),
                                        r.getrandbits(32)]),
                              r.choice([0, 1, 0xFF, 0x80000000, 0xFFFFFFFF, r.getrandbits(32)])],
    'fn_080054f4': lambda r: [r.getrandbits(32), r.getrandbits(32), r.getrandbits(32)],
    'fn_08006120': lambda r: [r.getrandbits(32), r.getrandbits(32), r.getrandbits(32)],
    'fn_08004ccc': lambda r: [_htim(r)],
}
