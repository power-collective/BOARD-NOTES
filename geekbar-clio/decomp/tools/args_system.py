"""Argument generators for src/system.c (see tools/equiv_args.py for the helper API).

Most system functions take no arguments. HAL_TIM_PeriodElapsedCallback gets a real handle most
of the time (htim16 / htim17, whose .Instance is kept valid by equiv.py's HANDLE_FIXUPS) so both
timer paths are reached.

app_main (superloop), main (calls it), enter_stop / clocks_init / SystemClock_Config /
clock_to_hsi (HAL polling loops on random hardware: HAL_RCC_OscConfig waits for HSIRDY/PLLRDY
with a HAL_GetTick timeout that never advances) end at the instruction limit in both builds, so
equiv.py only compares their MMIO prefix. tools/system_cov.py runs them to the end with the HAL
polls stubbed, the main loop for a few hundred iterations, and the full STOP/wake path."""
ARGS = {
    'HAL_TIM_PeriodElapsedCallback': lambda r: [r.choice([0x20000960, 0x200009A0, 0x20000960,
                                                           0x200009A0, r.ram_ptr(4)])],
    'delay_loop': lambda r: [r.choice([0, 1, 2, 5, 10, 20, 50])],
}
KNOWN = {
    'enter_stop': 'the three DMA handles it de-inits (0x200012C0, 0x200015C8, 0x2000160C) are not in '
                  'HANDLE_FIXUPS, so .Instance is random; when it points into flash, HAL_DMA_DeInit '
                  'read-modify-writes flash words that differ between the two images (code moved). '
                  'All trials fault there anyway; tools/system_cov.py runs the whole STOP/wake path '
                  'with valid handles and passes',
    'DMA1_Channel1_IRQHandler': 'in the 10 % of trials without handle fix-ups hadc.DMA_Handle '
                  '(0x20000B50) is random; pointing into flash it reads a "handle" from code that '
                  'differs between the images (seed 1000701: 0x08000200)',
    'ADC_COMP_IRQHandler': 'in the 10 % of trials without handle fix-ups hadc.Instance is random; '
                  'pointing into flash, HAL_ADC_IRQHandler reads "registers" from code that differs '
                  'between the images (seed 1001407: 0x080002B4)',
}
