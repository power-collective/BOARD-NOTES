"""Per-function argument generators for tools/equiv.py.  r is a random.Random with helpers:
r.small() (interesting ints), r.byte(), r.ram_ptr(n) (pointer into scratch SRAM 0x20000800+)."""
ARGS = {
    'checksum8': lambda r: [r.ram_ptr(32), r.choice([0, 1, 5, 6, 9, 10, 31, r.getrandbits(8)])],
}
ARGS['usage_pct'] = lambda r: [r.choice([r.randrange(0, 30000), 800 + 212 * r.randrange(0, 105), 799, 800, 21999, 22000, r.getrandbits(32)])]
ARGS['batt_pct_from_mv'] = lambda r: [r.choice([r.randrange(3000, 4500), r.randrange(0, 0x10000), 3580, 4270, 4271])]
