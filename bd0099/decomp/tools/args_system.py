"""Argument generators for src/system.c (see tools/equiv_args.py for the helper API).

main / app_main / board_init / SystemClock_Config(_sleep) / iwdg_init(_sleep) end at the
instruction limit in both builds (app_main never returns; the HAL RCC/IWDG calls poll status
bits with a HAL_GetTick timeout that never advances), so equiv.py compares their MMIO prefix.
enter_sleep additionally faults when a random hdma/hadc/htim handle field points nowhere.
tools/system_cov.py runs all of these to the end with the polls stubbed, the main loop for a
few hundred iterations, the full STOP/wake loop, and the 10 kHz link machine over thousands of
ticks up to the DFU erase."""
ARGS = {
    # reload; board_init passes 100
    'iwdg_init': lambda r: [r.choice([100, 0, 1, 0xFFF, 0x1000, r.small()])],
    # seconds; 125 * s capped at 0xFFF by a signed compare; enter_sleep passes 5
    'iwdg_init_sleep': lambda r: [r.choice([5, 0, 1, 32, 33, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF,
                                            r.small()])],
    # EXTI pin masks the HAL passes (PA2, PB5, PB6) plus junk
    'HAL_GPIO_EXTI_Callback': lambda r: [r.choice([0x04, 0x20, 0x40, 0x40, 0x20, 0x01, 0x80,
                                                   r.small()])],
    # link codes 0..8 and out-of-range values (the switch only knows 1..8)
    'fn_08004e38': lambda r: [r.choice([0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0x101, r.small()])],
    # HAL_TIM_PeriodElapsedCallback: htim3 (-> link tick) or another handle
    'gesture_dispatch_': lambda r: [r.choice([0x200002E4, 0x200002E4, 0x20000100, r.small()])],
    'delay_loop': lambda r: [r.choice([0, 1, 2, 5, 10, 20, 50])],
}
KNOWN = {
    'ADC_COMP_IRQHandler': 'in the 10 % of trials without handle fix-ups hadc.Instance is random; '
                           'pointing into flash (seed 1000299: 0x080040CD) HAL_ADC_IRQHandler reads '
                           '"registers" from code bytes that differ between the two images',
}
