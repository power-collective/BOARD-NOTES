"""Argument generators for src/system.c (see tools/equiv_args.py for the helper API).
Most system functions take no arguments. The handle-taking ones get the real handle most of the
time (the MSP / PWM-finished callbacks compare the handle address against 0x20000BC8).
tools/system_cov.py runs directed scenarios (HAL polls stubbed, superloop, STOP/wake, tick
thresholds, long delays)."""
ARGS = {
    'fn_08004c50': lambda r: [r.choice([0x20000764, r.small()])],
    'fn_08004670': lambda r: [r.choice([0x20000BC8, 0x20000BC8, 0x20000764, r.small()])],
    'fn_08006d58': lambda r: [r.choice([0x20000BC8, 0x20000BC8, r.ram_ptr(0x40)])],
    'fn_08004a1c': lambda r: [r.choice([0x20000BC8, 0x20000BC8, 0x20000764, r.small()])],
    # n <= 100 keeps both builds under equiv's 50000-instruction limit (the C nop loop is not
    # instruction-count identical); long waits (200, 255, 1000) run in system_cov.py 'delay'
    'delay_loop': lambda r: [r.choice([0, 1, 2, 5, 10, 20, 100, r.randrange(0, 101)])],
}
_FLASH_PTR = ('in the differing trials a random (non-fixed-up) handle pointer {h} points into '
              'the code area of flash (seen: {v}), so the HAL reads/RMW-writes code bytes that '
              'differ between the two images; with real handles it is OK ({cov})')
KNOWN = {
    'fn_0800660c': _FLASH_PTR.format(h='0x200007A4 (.Instance of the never-initialised TIM '
                                       'handle; 0 on hardware)', v='0x080000AA',
                                     cov='tools/system_cov.py stop'),
    'DMA1_Channel2_3_IRQHandler': _FLASH_PTR.format(h='htim_ws.hdma[2] (0x20000BF0)',
                                                    v='0x08000204', cov='all other trials'),
    'RTC_IRQHandler': _FLASH_PTR.format(h='hrtc.Instance (0x20000888, 10 % of trials not '
                                          'fixed up)', v='0x080008A1', cov='all other trials'),
}
