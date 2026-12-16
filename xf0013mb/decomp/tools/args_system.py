"""Argument generators for src/system.c (see tools/equiv_args.py for the helper API)."""
ARGS = {
    # reload value; boot passes 100
    'iwdg_init': lambda r: [r.choice([100, 0, 1, 0xFFF, 0x1000, r.small()])],
    # seconds; 125 * s is capped at 0xFFF (signed compare), enter_sleep passes 5
    'iwdg_init_sleep': lambda r: [r.choice([5, 0, 1, 32, 33, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF,
                                            r.small()])],
    # EXTI pin masks the HAL passes (PF1, PA2, PB7/line 7, PA12) plus junk
    'HAL_GPIO_EXTI_Callback': lambda r: [r.choice([0x0001, 0x0002, 0x0004, 0x0080, 0x1000,
                                                   0x1000, r.small()])],
}
