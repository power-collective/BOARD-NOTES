"""Argument generators for the modes module (src/modes.c, src/fire.c) -- see tools/equiv.py.

Deep paths (puff start, every notify reason, the 1 s rate table, charger attach/detach, coil
check results, fire setpoints per battery band) are driven by tools/modes_cov.py, which plants
realistic state; equiv.py here only adds argument shapes.
"""

ARGS = {
    # hdma handle: the real one (Parent at +0x24 = &hadc) or scratch RAM
    'fn_08000618': lambda r: [r.choice([0x20000AF8, r.ram_ptr(0x28)])],
    # ADC slot index 0..3 (stock never passes more), sometimes a wild one
    'fn_08000478': lambda r: [r.choice([0, 1, 2, 3, 1, 2, r.small()])],
    # battery mV around the ladder 3703..4337
    'fn_08000878': lambda r: [r.choice([r.randrange(3600, 4400), 3703, 3704, 4284, 4285,
                                        4337, 0, r.small()])],
    # percentages incl. > 100 and negative (signed clamp)
    'heater_a_set_pct': lambda r: [r.choice([0, 1, 50, 99, 100, 101, 255, -1, r.small()])],
    'heater_b_set_pct': lambda r: [r.choice([0, 1, 50, 99, 100, 101, 255, -1, r.small()])],
    'fn_080023c8': lambda r: [12, r.small(), r.small(), r.small()],
    'cfg_save': lambda r: [r.choice([0, 100000, 100001, 4419085, r.getrandbits(32)])],
}

# Stock code in these functions polls HAL status loops, runs 10 x delay_loop(20) battery
# re-reads or reaches Error_Handler's `b .`; the C is shorter in instructions, so under the
# default 50 000-instruction budget stock can end 'limit' while C has already returned. With
# --limit 2000000 they are all 0-differ (see the report / tools/notes_modes.md).
_BUDGET = ('instruction-budget artefact: with the default --limit 50000 stock (longer code) can '
           'still be inside its 10x delay_loop(20) battery re-read / HAL wait when the C has '
           'returned; rerun with --limit 2000000 gives 0 differing trials')

KNOWN = {
    'fn_08005ed0': _BUDGET,
    'fn_08000ddc': _BUDGET,
    'fn_080008a0': _BUDGET,
    'fn_080023c8': 'when the random state skips the handle fix-ups (10 %), hadc.Instance can point '
                   'into flash and HAL_ADC_AnalogWDGConfig read-modify-writes flash words that '
                   'differ between the two images (code moved); tools/modes_cov.py with a valid '
                   'handle passes',
}
