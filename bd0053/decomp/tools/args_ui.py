"""Argument generators for src/ui.c (tools/equiv.py). r: random.Random with small()/byte()."""
import random

def _val(r):    # value shown on a readout
    return r.choice([0, 1, 5, 9, 10, 11, 42, 99, 100, 101, 119, 255, r.randrange(0, 256), r.small()])

def _lvl(r):    # brightness argument (signed compare > 0 in the stock code)
    return r.choice([0, 1, 100, 150, 255, 0x80000000, 0xFFFFFFFF, r.getrandbits(8)])

# rodata channel lists are referenced by symbol in both builds, so tests of ui_fill use small
# RAM-backed lists instead (any list byte = channel index, writes stay in frame + 255).
def _fill(r):
    return [r.byte(), r.ram_ptr(64), r.choice([0, 1, 2, 12, 14, 30, 48, r.randrange(0, 64)])]

ARGS = {
    'bcd_split': lambda r: [r.choice([r.small(), r.getrandbits(32), r.randrange(0, 100000)])],
    'show_batt_pct': lambda r: [_val(r), _lvl(r)],
    'show_code_1': lambda r: [_val(r), _lvl(r)],
    'show_liquid_pct': lambda r: [_val(r), _lvl(r)],
    'show_code_2': lambda r: [_val(r), _lvl(r)],
    'ui_fill': _fill,
    'ui_fill_copy': _fill,
    'show_switch_gauge': lambda r: [r.choice([0, 1, 2, 3, 0x102, r.small()]), _lvl(r)],
    'ui_digit': lambda r: [r.choice([0, 8, 0x28, 0x30, 0x88, 0x89, 0x90, r.randrange(0, 0x89)]),
                              r.randrange(0, 10), r.byte()],
    'liquid_remaining_pct': lambda r: [r.choice([0, 79999, 80000, 80001, 80000 + 27000 * r.randrange(0, 110) + r.choice([-1, 0, 1]),
                                        r.randrange(0, 3000000), r.getrandbits(32)])],
    'ui_tick': lambda r: [r.choice(list(range(14)) + [0xFF, 0x100, r.getrandbits(32)])],
}
