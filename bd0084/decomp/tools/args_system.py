"""Argument generators for src/system.c (see tools/equiv_args.py for the helper API).
Most system functions take no arguments. tools/system_cov.py runs directed scenarios (HAL polls
stubbed, boot + superloop, STOP/wake, long delays)."""
ARGS = {
    # n <= 100 keeps both builds under equiv's instruction limit (the C nop loop is not
    # instruction-count identical); long waits (200, 255, 1000) run in system_cov.py 'delay'
    'delay_loop': lambda r: [r.choice([0, 1, 2, 5, 10, 20, 100, r.randrange(0, 101)])],
}
_FLASH_PTR = ('in the differing trials a random (non-fixed-up, 10 % of trials) handle pointer '
              '{h} points into the code area of flash (seen: {v}), so the HAL reads / RMW-writes '
              'code bytes, which differ between the two images; with real handles it is OK ({cov})')
KNOWN = {
    'fn_08007148': _FLASH_PTR.format(
        h='(hdma_adc.Instance, or .Instance of the never-initialised TIM handle 0x200007C8, which '
          'is 0 on hardware)', v='0x08000502, 0x08000540, 0x08002040',
        cov='tools/system_cov.py stop: 0 differing'),
    'TIM16_IRQHandler': _FLASH_PTR.format(
        h='htim16.Instance (0x20000788)', v='0x0800050C; HAL_TIM_IRQHandler then also stores a '
          'different htim16.Channel at 0x200007A4', cov='all other 1999 trials'),
}
