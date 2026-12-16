"""equiv.py argument generators for src/ui.c. Index arguments are kept in the ranges the firmware
uses: a digit index far outside the font would read bytes that differ between the two builds."""

def _val(r):
    return r.choice([0, 1, 5, 9, 10, 11, 42, 99, 100, 101, 119, 255, r.randrange(0, 256), r.small()])

def _lvl(r):
    return r.choice([0, 1, 100, 150, 255, 0x80000000, 0xFFFFFFFF, r.getrandbits(8)])

ARGS = {
    'bcd_split': lambda r: [r.choice([r.small(), r.getrandbits(32), r.randrange(0, 100000)])],
    'fn_08001850': lambda r: [r.choice([0, 7, 0x88, 0x89, 0x90, 0xFFFFFFF0, r.randrange(0, 0x89)]),
                              r.choice([r.randrange(0, 10), r.randrange(0, 0x40)]), r.getrandbits(32)],
    'fn_080018cc': lambda r: [_val(r), _lvl(r)],
    'liquid_remaining_pct': lambda r: [r.choice([0, 79999, 80000, 80001,
                                                 80000 + 27000 * r.randrange(0, 110) + r.choice([-1, 0, 1]),
                                                 r.randrange(0, 4000000), r.getrandbits(32)])],
    'fn_08001fb0': lambda r: [r.choice([0, 1, 2, 3, 4, 5, 6, 7, 0x100, 0xFFFFFFFF, r.getrandbits(32)])],
    'fn_0800160c': lambda r: [r.choice([0, 1, 2, 3, 0x101, r.getrandbits(32)]), _lvl(r)],
    'fn_08001fec': lambda r: [r.choice([0, 1, 2, 3, 0x101, r.getrandbits(32)]), _lvl(r)],
}
