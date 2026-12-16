"""Argument generators / state setup for src/main.c (main_init board init, main_loop main loop).

Neither function returns (the loop is infinite), so tools/equiv.py ends every trial at the instruction
limit and compares the logs only up to the shorter one. tools/main_cov.py is the real test: it runs
one init, or one loop pass, from planted state and compares everything including RAM.

ARGC: from the call sites in main_init / main_loop. The stock code (Keil, little optimisation)
materialises every argument right before its call, and reloads values from RAM even when a register
still holds them, so a call with no register set up just before it is counted as taking no arguments
(r0 then holds a leftover such as a just-stored counter, which is not passed on purpose).
"""
import struct

ARGC = {
    0x08001760: 0, 0x08000604: 0, 0x080003A0: 0, 0x080006B0: 0, 0x08000580: 0,  # first boot calls
    0x08001400: 2,   # (0x20000120 handle, 0x20000298 {0x0100001D, 1}) = HAL_EXTI_SetConfigLine shape
    0x080013D4: 1,   # delay, small constants (10, 2)
    0x080016E0: 1,   # (&{0x40003000, 3, 3000}) = IWDG init; r1 holds a leftover 3000
    0x080002A0: 0,   # called when the IWDG init returns non-zero
    0x08001738: 1,   # (&iwdg handle) every loop pass = watchdog refresh
    0x08000C40: 1, 0x08000CF8: 1,   # ADC channel -> raw count (12 = VREFINT, 5/4/2 = sense pins)
    0x08000718: 1,   # short delay (15 after a sense sample, 35/40 in the coil checks)
    0x08000A90: 0, 0x08000ABC: 0, 0x08000AE8: 0,   # per-coil, every slow tick while firing
    0x080009E8: 1, 0x08000A20: 1, 0x08000A58: 1,
    0x08000B40: 0,   # right after GPIOB->BRR = PB1
    0x08000750: 0, 0x08000778: 0,   # before vbat_mv (0x200000D8) is tested
    0x0800035C: 0, 0x08000378: 0,   # around the sleep (sys_sleep_until_wake)
    0x08000E60: 0, 0x08000DA8: 0, 0x08000E04: 0,   # after each coil check, before targets are tested
}


def _b(uc, a, v):
    uc.mem_write(a, bytes([v & 0xFF]))


def _handles(uc):
    """HAL handles the code (and its stock callees) dereferences: Instance pointers."""
    for a, v in ((0x200001B8, 0x40012C00), (0x200001F8, 0x40002000),   # TIM1, TIM14 handles
                 (0x20000238, 0x40012400), (0x200001A8, 0x40007C00)):  # ADC, LPTIM1 handles
        uc.mem_write(a, struct.pack('<I', v))


def _setup_init(uc, r):
    _handles(uc)


def _setup_loop(uc, r):
    """Make a pass of the main loop do some work: intro finished, tick due."""
    _handles(uc)
    _b(uc, 0x2000013C, r.choice([0, 1, 1, 1]))
    _b(uc, 0x200000CC, r.choice([99, 100, 100, 200]))


SETUP = {'main_init': _setup_init, 'main_loop': _setup_loop}
KNOWN = {
    'main_init': 'equiv.py derives a stubbed hidden call\'s return value from all of r0-r3, not just its '
                   'ARGC arguments; the IWDG init 0x080016E0(&handle) is called with leftovers in r1-r3 (stock '
                   'r1 = 3000 from the handle store), so its pseudo-random result differs and the error call '
                   '0x080002A0 happens in one build only. tools/main_cov.py keys the stub on ARGC arguments '
                   'only and compares init up to the loop, including RAM: 0 differences.',
    'main_loop': 'equiv.py derives a stubbed hidden call\'s return value from all of r0-r3, not just its '
                   'ARGC arguments; the ADC read 0x08000C40(12) is called with different leftovers in r1-r3 '
                   '(stock r1 = 2 from an earlier mask, C whatever gcc left), so it returns a different count '
                   'and the following division by it differs. tools/main_cov.py keys the stub on ARGC '
                   'arguments only and compares the same paths with RAM: 0 differences.',
}
