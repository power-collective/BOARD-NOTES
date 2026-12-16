"""Argument generators for src/led.c (see tools/equiv_args.py for the helper API)."""

def _colour(r):
    return r.choice([0, 1, 2, 3, 4, 5, 6, 7, 8, r.getrandbits(8), r.getrandbits(32)])

def _duty(r):
    return r.choice([0, 1, 100, 47999, 48000, 48001, 0xFFFF, 0x10000, 0x7FFFFFFF, 0x80000000,
                     0xFFFFFFFF, r.getrandbits(16), r.getrandbits(32)])

ARGS = {
    'led_set_channel': lambda r: [r.choice([0, 1, 2, 3, 4, r.getrandbits(32)]), _duty(r)],
    'led_show': lambda r: [_colour(r), r.choice([5, 5, 0, 1, 220, 0xFFFFFFFB, r.small()])],
    'led_solid': lambda r: [_colour(r)],
    'led_set_mode': lambda r: [r.choice([0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0xFF, 0x104, 0x80000004,
                                         0xFFFFFFFF, r.getrandbits(32)]),
                               r.choice([0, 1, 0x100, r.getrandbits(32)]),
                               r.choice([0, 1000, 2000, 3000, 5000, 8000, 39, 40, 41, 0xFFFFFFFF,
                                         0x80000000, r.getrandbits(16), r.getrandbits(32)])],
    'fire_state_set': lambda r: [r.getrandbits(32), r.getrandbits(32)],
}
