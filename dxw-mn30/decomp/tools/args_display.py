"""Argument / state generators for src/display.c (see tools/equiv.py).

The random RAM fill rarely produces a valid scan step, a 0/1 mode flag or a level near a
threshold, so SETUP plants realistic display state on top of it."""

LEVELS = [0, 1, 10, 11, 24, 25, 26, 50, 51, 75, 76, 100, 0xBC, 0xFF]


def _w(uc, a, v):
    uc.mem_write(a, bytes([v & 0xFF]))


def _groups(uc, r):
    """LED group bytes, raw-mode flag and the levels they display."""
    for a in range(0x20000177, 0x20000187):
        _w(uc, a, r.choice([0, 0, 1, 0x1F, 0x7F, 0xFF, 1 << r.randrange(8), r.getrandbits(8)]))
    _w(uc, 0x2000018A, r.choice([0, 0, 1, 1, 2]))
    for a in (0x200007F6, 0x200007F7, 0x200007F8, 0x200000DA):
        _w(uc, a, r.choice(LEVELS) if r.random() < 0.9 else r.getrandbits(8))
    for a in (0x200007F4, 0x200007F5):
        _w(uc, a, r.choice([0, 1, 2, 3, 3, 4, 0xFF]))


def _scan(uc, r):
    _groups(uc, r)
    _w(uc, 0x20000161, r.choice(list(range(15)) + [r.getrandbits(8)]))
    _w(uc, 0x20000162, r.choice([0, 1, 1, 1, 0x80]))
    _w(uc, 0x20000135, r.choice([0, 0, 1, 2, 0xFF]))


def _states(uc, r):
    """disp_slow_tick / disp_status_tick: state, tick counters near the timeouts, animation runners,
    and the conditions of the battery-row blink start."""
    _groups(uc, r)
    _w(uc, 0x2000016D, r.choice([0, 0, 1, 1, 3, 3, 5, 5, 5, 2, r.getrandbits(8)]))
    to = r.choice([100, 100, 50, 200, 0x46, 0x45, 0, 255, r.getrandbits(8)])
    _w(uc, 0x2000016F, to)
    _w(uc, 0x2000016E, r.choice([to - 1, to - 0x47, to - 0x46, to, 0, 29, r.getrandbits(8)]))
    _w(uc, 0x20000171, r.choice([0, 1, 2, 2, 3, 4]))
    run = [0, 1, 2, 4, 8, 15, 16, 17, 32, 0x80, 0xFF]
    _w(uc, 0x20000178, r.choice(run))
    _w(uc, 0x2000017B, r.choice(run))
    _w(uc, 0x200000DA, r.choice([0xBC, 0xBC, 10, 11, 50]))
    for a in (0x200000D2, 0x20000187, 0x20000188, 0x20000189):
        _w(uc, a, r.choice([0, 0, 0, 0, 1]))
    _w(uc, 0x20000140, r.choice([0, 0, 0, 6, 5]))
    _w(uc, 0x200000E2, r.choice([1, 1, 1, 0, 2]))
    _w(uc, 0x200000E3, r.choice([0, 1, 2]))
    _w(uc, 0x200000E4, r.choice([0, 0, 1, 100, 0xFF]))
    _w(uc, 0x20000135, r.choice([0, 1, 2]))


def _boot(uc, r):
    """disp_poweron_tick: the u16 power-on tick counter around 6 and 720."""
    _states(uc, r)
    t = r.choice([4, 5, 5, 6, 0x2CE, 0x2CF, 0x2D0, 0xFFFF, r.getrandbits(16)])
    uc.mem_write(0x2000013E, bytes([t & 0xFF, t >> 8]))


def _plain(uc, r):
    _states(uc, r)


ARGS = {
    'disp_show_status': lambda r: [r.choice([0xC8, 0xC8, 0, 1, 0x1C8, r.getrandbits(32)])],
}

SETUP = {'disp_scan_step': _scan, 'disp_slow_tick': _states, 'disp_status_tick': _states,
         'disp_poweron_tick': _boot}
for _f in ('disp_show_levels', 'disp_boot_anim_start', 'disp_show_status', 'disp_off', 'disp_clear_groups',
           'disp_lamp_test'):
    SETUP[_f] = _plain

# 0x08000750 / 0x08000778: void(void) -- r0/r1 at every call site are leftovers of the flag test
# just before the call (disp_slow_tick: r0 = 0xBC, r1 = &0x2000018A; main: the tested flag and its
# address), and r0 is never used afterwards.
ARGC = {0x08000750: 0, 0x08000778: 0}

KNOWN = {}
