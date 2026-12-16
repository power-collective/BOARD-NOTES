"""equiv.py argument generators for src/power.c"""
ARGS = {
    # batt_trimmed_mean(double *a, int n, int trim): a = 12-double buffer in scratch RAM
    'batt_trimmed_mean': lambda r: [r.ram_ptr(16 * 8), r.choice([0, 1, 2, 3, 4, 5, 6, 8, 12, 12, 12, 13]),
                              r.choice([0, 1, 2, 2, 2, 3, 4])],
    'power_tick_set': lambda r: [r.byte()],
}
KNOWN = {}
