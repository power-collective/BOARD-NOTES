"""Argument generators for src/fire.c (see tools/equiv.py for the helper API)."""


def _mv(r):
    # realistic millivolts, edges of the regulation thresholds, and raw values
    return r.choice([r.randrange(1500, 4400), r.randrange(0, 0x10000), 0, 1, 100, 1800, 2000,
                     3000, 3100, 3200, 3350, 4200, 0xFFFF, r.getrandbits(32)])


def _duty_args(r):
    if r.random() < 0.15:                          # tiny ratio: walks past the end of the LUT
        v = r.randrange(1000, 0x10000)
        return [r.randrange(0, max(1, v // 10)), v]
    return [_mv(r), _mv(r)]


ARGS = {
    'heater_duty_from_ratio': _duty_args,
    'heater_set_duty': lambda r: [r.choice([0, 1, 159, 160, 15999, 16000, 16001, r.randrange(0, 17000),
                                            r.getrandbits(32)])],
    'adc_sort_average': lambda r: [r.choice([0, 0, 1, 1, 2, r.getrandbits(8)])],
    'pa3_enable_write': lambda r: [r.choice([0, 1, 2, r.getrandbits(32)])],
    'fn_08004768': lambda r: [r.choice([0, 1, 10, 128, 0xFF, r.getrandbits(32)])],
    'fn_0800130c': lambda r: [0x200001E4],          # &hdma_adc (.Parent at +0x24)
    'fn_08001ff0': lambda r: [0x20000160],          # &hadc
    'fn_08001ffe': lambda r: [0x20000160],
}

# Differences that are artefacts of the random-state test, not of behaviour.
KNOWN = {
    'fn_080046fc': 'stock never writes Pull in the draw-inhibited branch, so HAL_GPIO_Init reads a '
                   'stale stack word; equiv.py fills the stack with random bytes, the C port '
                   'writes the value the real caller leaves there (0 = NOPULL, from fn_08001f48\'s '
                   'identically shaped frame immediately before). tools/fire_cov.py plants that '
                   'realistic stack and compares OK.',
}
