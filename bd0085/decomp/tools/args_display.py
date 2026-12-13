"""equiv.py argument generators for src/display.c (PLS916H driver on PB6/PB7)."""
ARGS = {
    'fn_08000a90': lambda r: [r.choice([0, 1, 2, 0x100, 0x80000000, r.getrandbits(32)])],
    'fn_08000ab4': lambda r: [r.choice([0, 1, 2, 0x100, 0x80000000, r.getrandbits(32)])],
    'fn_080056d8': lambda r: [r.getrandbits(32)],
    'pls_send_marker': lambda r: [r.choice([1, 2, 4, r.getrandbits(32)])],
    'pls_fill': lambda r: [r.choice([0, 0xFF, r.getrandbits(32)])],
    'pls_send_chunk': lambda r: [r.ram_ptr(288)],
}
