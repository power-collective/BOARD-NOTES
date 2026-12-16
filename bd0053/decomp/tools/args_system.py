"""Argument generators for src/system.c (see tools/equiv_args.py for the helper API).
Most system functions take no arguments; the weak callbacks ignore theirs.
tools/stubeq_system.py runs the same comparison with HAL polling functions stubbed, so that
the clock / IWDG / sleep paths are exercised to the end."""
ARGS = {
    # EXTI line masks passed by HAL_GPIO_EXTI_IRQHandler (PF0, PA2, PA3) plus junk
    'HAL_GPIO_EXTI_Callback': lambda r: [r.choice([0x0001, 0x0004, 0x0008, r.small()])],
    'HAL_TIM_PeriodElapsedCallback': lambda r: [r.choice([0x20000224, r.small()])],
}
