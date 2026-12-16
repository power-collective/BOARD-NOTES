"""Argument / state generators for src/leds.c (see tools/equiv.py)."""


def _lvl(r):
    return r.choice([0, 1, 2, 3, 3, 4, 7, 0xFF, r.getrandbits(32)])


def _fill_args(r):
    if r.random() < 0.8:
        a = r.choice([0, 0, 1, 2, 3, 4, 7, 8])
        b = r.choice([0, 3, 4, 7, 7, 7, 8, a])
    else:  # odd but terminating ranges (negative start, start > end)
        a = r.choice([-3, -1, 9, 200])
        b = r.choice([-5, 0, 7, 12])
    return [a & 0xFFFFFFFF, b & 0xFFFFFFFF, r.getrandbits(32)]


ARGS = {
    'leds_show_levels': lambda r: [_lvl(r), _lvl(r)],
    'leds_fill': _fill_args,
    'ws_tx_bit': lambda r: [r.choice([0, 1, 2, 0x80000000, r.getrandbits(32)])],
    'ws_tx_byte': lambda r: [r.choice([0, 0xFF, 0xD0, 0xC0, 0x48, 0x1FF, 0x100, r.getrandbits(8), r.getrandbits(32)])],
    'delay_loop': lambda r: [r.choice([0, 1, 5, 100, 0xFFFF, 0x10005, r.getrandbits(12)])],
}


def _codes(uc, r):
    # realistic colour codes 0..7, sometimes out-of-range bytes
    uc.mem_write(0x2000014C, bytes(r.choice([0, 1, 2, 3, 4, 5, 6, 7, 7, r.getrandbits(8)]) for _ in range(8)))
    uc.mem_write(0x20000157, bytes(r.choice([1, 2, 3, 4, 5, 6, 7, 0]) for _ in range(7)))


def _fx(uc, r):
    """leds_sweep_tick: the sweep effect, in mode 6 most of the time, near a step or the end."""
    _codes(uc, r)
    w = lambda a, v: uc.mem_write(a, bytes([v & 0xFF]))
    w(0x20000140, 6 if r.random() < 0.85 else r.choice([0, 5, 7]))
    period = r.choice([10, 10, 1, 0, 30])
    w(0x2000015E, period)
    w(0x20000141, r.choice([period - 1, period - 1, 21, 20, 0, 255, r.getrandbits(8)]))
    w(0x20000155, r.choice([0, 0, 3, 5, 6, 6, 7, r.getrandbits(8)]))
    w(0x20000156, r.choice([0, 0, 1, 3, 4, 4, 5, r.getrandbits(8)]))
    w(0x2000018D, r.choice([0, 1, 2]))
    w(0x2000016D, r.choice([0, 1, 2, 5]))
    w(0x2000013C, r.choice([0, 1]))
    w(0x200007F4, r.choice([0, 1, 2, 3, 4]))
    w(0x200007F5, r.choice([0, 1, 2, 3, 4]))
    w(0x20000135, r.choice([0, 1, 2]))


def _pb0(uc, r):
    _codes(uc, r)
    uc.mem_write(0x20000135, bytes([r.choice([0, 1, 2, 3, 0x80, 0xFF])]))


SETUP = {
    'leds_tx_frame': _codes,
    'leds_all_off': _pb0,
    'leds_show_levels': _pb0,
    'leds_sweep_start': _pb0,
    'leds_pb0_clear': _pb0,
    'leds_sweep_tick': _fx,
}

KNOWN = {}

ARGC = {0x08000C00: 0}
