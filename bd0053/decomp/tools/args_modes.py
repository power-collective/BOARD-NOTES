"""Argument generators for src/modes.c (tools/equiv.py). Only charger_poll takes an argument,
and ignores it (app_main passes 1). The mode functions' inputs are SRAM state; their narrow
branches were exercised with a planted-state coverage harness (see the comments in src/modes.c)."""
ARGS = {
    'charger_poll': lambda r: [r.choice([1, 1, 0, r.getrandbits(32)])],
}
