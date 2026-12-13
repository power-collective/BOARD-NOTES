"""Argument generators for src/ui.c (tools/equiv.py). r: equiv.R with small()/byte()/ram_ptr().

Pointer/index arguments are kept in the ranges the firmware uses: an index far outside a ROM
table would read code/scatter-table bytes that legitimately differ between the two images, and
the stack buffers of the wipe routines are indexed by table bytes (an out-of-range step count
corrupts the stack differently in each build)."""

def _val(r):    # value shown on a readout
    return r.choice([0, 1, 5, 9, 10, 11, 42, 99, 100, 101, 119, 255, r.randrange(0, 256), r.small()])

def _lvl(r):    # brightness argument (signed compare > 0 in the stock code)
    return r.choice([0, 1, 100, 150, 255, 0x80000000, 0xFFFFFFFF, r.getrandbits(8)])

def _color(r):
    return r.choice([0, 0x00FF1500, 0x0000FF00, 0x00FFFFFF, r.getrandbits(24), r.getrandbits(32)])

def _fill(r):   # RAM-backed list: every list byte is a channel index (writes stay inside RAM)
    return [r.byte(), r.ram_ptr(64), r.choice([0, 1, 2, 4, 12, 19, 64, r.randrange(0, 64)])]

def _wipe(r, hi):
    return [_color(r), r.choice([0, 1, 99, 100, 101, hi - 1, hi, hi + 1, 0xFFFF, 0x7FFFFFFF,
                                 r.randrange(0, hi + 50)])]

ARGS = {
    'bcd_split': lambda r: [r.choice([r.small(), r.getrandbits(32), r.randrange(0, 100000)])],
    'fn_08000ae8': lambda r: [r.choice([1, 0, 2, 135, r.randrange(0, 266)]),
                              r.choice([0x87, 1, 0, 265, r.randrange(0, 266)])],
    'fn_08000b3c': lambda r: [r.choice([0, 1, 100, 3000, r.randrange(0, 4000), r.getrandbits(32)]),
                              r.choice([0, 1, 100, 3000, 3200, r.randrange(0, 4000), r.getrandbits(32)])],
    'fn_080011f0': lambda r: [_val(r), _lvl(r)],
    'fn_08001270': lambda r: [_val(r), _lvl(r)],
    'fn_080016a4': lambda r: [_val(r), _lvl(r)],
    'fn_08001734': lambda r: [_val(r), _lvl(r)],
    'fn_080012d4': lambda r: [r.choice([0, 7, 0x88, 0x89, 0x90, 0xFFFFFFF0, r.randrange(0, 0x70)]),
                              r.choice([r.randrange(0, 10), r.randrange(0, 0x60)]), r.getrandbits(32)],
    'fn_08001628': lambda r: [r.choice([0, 7, 0x88, 0x89, 0x90, 0xFFFFFFF0, r.randrange(0, 0x89)]),
                              r.choice([r.randrange(0, 10), r.randrange(0, 0x60)]), r.getrandbits(32)],
    'fn_08001494': lambda r: [_color(r)],
    'fn_080014d4': _fill,
    'fn_080014f0': lambda r: [r.choice([0, 1, 2, 3, 0x102, r.small()]), _lvl(r)],
    'fn_08001670': lambda r: [r.choice([0, 79999, 80000, 80001, 80000 + 23000 * r.randrange(0, 110) + r.choice([-1, 0, 1]),
                                        r.randrange(0, 3000000), r.getrandbits(32)])],
    'fn_080017c0': lambda r: [r.choice([0, 7, 25, 26, r.randrange(0, 27)]), _color(r),
                              r.choice([0, 0xFF, r.getrandbits(8), r.getrandbits(32)])],
    'fn_080019c4': lambda r: [r.choice(list(range(9)) + [0xFF, 0x100, r.getrandbits(32)])],
    'fn_08001a18': lambda r: _wipe(r, 700),
    'fn_08001b10': lambda r: _wipe(r, 700),
    'fn_08001c2c': lambda r: _wipe(r, 1300),
    'fn_0800507c': lambda r: [_lvl(r)],
    'fn_08005ab8': lambda r: [_lvl(r)],
    'fn_08007054': lambda r: [r.ram_ptr(1100), r.choice([0, 1, 2, 27, 266, r.randrange(0, 266)])],
    'fn_0800707c': lambda r: [r.choice([0, 50, 99, 100, 101, 102, 0xFFFF, r.randrange(0, 101), r.getrandbits(32)])],
}
