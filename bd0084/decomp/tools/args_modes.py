"""Argument generators for the modes module (src/modes.c, src/fire.c) -- see tools/equiv.py.

Deep paths (puff start, every notify reason, the 1 s rate table, charger attach/detach, coil
check results, fire setpoints per battery band, 7-seg states, adc_init past the calibration
poll) are driven by tools/modes_cov.py, which plants realistic state and stubs HAL / UI calls;
equiv.py here only adds argument shapes.
"""

ARGS = {
    # hdma handle: the real one (Parent at +0x24 = &hadc) or scratch RAM
    'fn_0800085c': lambda r: [r.choice([0x20000B1C, 0x20000B1C, r.ram_ptr(0x28)])],
    # ADC slot index 0..3 (stock never passes more), sometimes a wild one
    'fn_080006bc': lambda r: [r.choice([0, 1, 2, 3, 1, 2, r.small()])],
    # battery mV around the ladder 3703..4337
    'fn_08000abc': lambda r: [r.choice([r.randrange(3600, 4400), 3703, 3704, 4284, 4285,
                                        4337, 0, r.small()])],
    # constant-power duty: real targets / battery levels, plus edges (batt <= target, 0, negative)
    'fn_08000d28': lambda r: [r.choice([3000, 3050, 3200, 3500, 3050, r.small(), -5, 0]),
                              r.choice([r.randrange(2800, 4500), 3000, 3500, 3501, 0, 1, -1,
                                        r.small(), r.getrandbits(32)])],
    # percentages incl. > 100 and negative (signed clamp)
    'heater_a_set_pct': lambda r: [r.choice([0, 1, 50, 99, 100, 101, 255, -1, r.small()])],
    'heater_b_set_pct': lambda r: [r.choice([0, 1, 50, 99, 100, 101, 255, -1, r.small()])],
    'fn_080026bc': lambda r: [12, r.small(), r.small(), r.small()],
    'cfg_save': lambda r: [r.choice([0, 100000, 100001, 4419085, r.getrandbits(32)])],
    # 7-seg number: battery % (0..100) and the edges of the 10 / 100 branches; on flag signed
    'fn_08006190': lambda r: [r.choice([0, 5, 9, 10, 55, 99, 100, 101, 255, r.small()]),
                              r.choice([0xFF, 1, 0, -1, r.small()])],
    'fn_08006220': lambda r: [r.choice([0, 1, 0xFF, r.small()])],
    'fn_080065e4': lambda r: [r.choice([0, 1, 0xFF, -1, r.small()])],
}

# Stock code in these functions runs 10 x delay_loop(20) battery re-reads (or polls HAL status);
# the C is shorter in instructions, so under the default 50 000-instruction budget stock can end
# 'limit' while the C has already returned.
_BUDGET = ('instruction-budget artefact: with the default --limit 50000 stock (longer code) can '
           'still be inside its 10x delay_loop(20) battery re-read when the C has returned; '
           'rerun with --limit 2000000 gives 0 differing trials (see notes_modes.md)')

KNOWN = {
    'fn_08006a00': _BUDGET,
    'fn_08000dd0': _BUDGET,
    'fn_08000ae4': _BUDGET,
    'fn_080026bc': 'when the random state skips the handle fix-ups (10 %), hadc.Instance can point '
                   'into flash (seen: 0x08002000) and HAL_ADC_AnalogWDGConfig read-modify-writes '
                   'flash words that differ between the two images (code moved); '
                   'tools/modes_cov.py with a valid handle passes',
}
