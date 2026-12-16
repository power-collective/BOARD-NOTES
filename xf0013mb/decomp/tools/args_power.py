"""Argument generators for src/power.c (see tools/equiv_args.py)."""
ARGS = {
    # slot 0..2 (Vref, PA7, PA0); occasionally anything
    'adc_median4': lambda r: [r.choice([0, 0, 1, 2, r.small()])],
    # the hadc handle (the real caller), sometimes a scratch RAM handle
    'HAL_ADC_MspInit': lambda r: [r.choice([0x20000178, 0x20000178, 0x20000178, r.ram_ptr(0x40)])],
    'HAL_ADC_ConvCpltCallback': lambda r: [0x20000178],
    'cfg_save': lambda r: [r.choice([0, 1000, 1001, 25762, r.small(), r.getrandbits(32)])],
}
