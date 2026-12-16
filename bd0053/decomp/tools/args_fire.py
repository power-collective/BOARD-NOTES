"""Argument generators for src/fire.c and src/power.c (see tools/equiv_args.py for the helper API)."""

HADC = 0x200003B8


def _mv(r):
    # realistic millivolts, regulation thresholds, raw u16 values
    return r.choice([r.randrange(2500, 4400), r.randrange(0, 0x10000), 0, 1, 2950, 3000, 3100, 3130,
                     3180, 3330, 3350, 3430, 3450, 3630, 3650, 4200, 0xFFFF])


def _duty_args(r):
    t = r.random()
    if t < 0.15:                                   # tiny ratio: walks past the end of the LUT
        v = r.randrange(1000, 0x10000)
        return [r.randrange(0, max(1, v // 10)), v]
    return [_mv(r), _mv(r)]


def _pct(r):
    return [r.choice([0, 1, 50, 99, 100, 101, 255, -1, -100, r.randrange(-200, 300), r.getrandbits(32)])]


ARGS = {
    'heater_duty_from_ratio': _duty_args,
    'heater_a_set_pct': _pct,
    'heater_b_set_pct': _pct,
    'adc_trimmed_mean': lambda r: [r.choice([0, 1, 2, 3])],
    'batt_pct_from_mv': lambda r: [_mv(r)],
    'HAL_ADC_MspInit': lambda r: [HADC],
    'HAL_ADC_ConvHalfCpltCallback': lambda r: [HADC],
    'HAL_ADC_LevelOutOfWindowCallback': lambda r: [HADC],
    'HAL_ADC_ConvCpltCallback': lambda r: [HADC],
    'HAL_ADC_ErrorCallback': lambda r: [HADC],
    'cfg_save': lambda r: [r.choice([0, 100000, 4419085, r.getrandbits(32)])],
}
