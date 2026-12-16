"""Argument generators for src/fire.c (see tools/equiv_args.py for the helper API)."""


def _mv(r):
    # realistic millivolts, edge cases around the regulation thresholds, and raw u16 values
    return r.choice([r.randrange(400, 4400), r.randrange(0, 0x10000), 0, 1, 100, 501, 1000,
                     3250, 3350, 3500, 3600, 4200, 0xFFFF])


def _duty_args(r):
    t = r.random()
    if t < 0.15:                                   # tiny ratio: walks past the end of the LUT
        v = r.randrange(1000, 0x10000)
        return [r.randrange(0, max(1, v // 10)), v]
    return [_mv(r), _mv(r)]


ARGS = {
    'heater_duty_from_ratio': _duty_args,
    'HAL_ADC_LevelOutOfWindowCallback': lambda r: [0x20000178],   # &hadc
}
