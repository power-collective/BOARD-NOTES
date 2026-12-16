"""Argument generators and state setup for the system module (src/system.c), used by tools/equiv.py."""
import struct

TIM1, TIM14, ADC1, LPTIM = 0x40012C00, 0x40002000, 0x40012400, 0x40007C00
H_HIWDG, H_LPTIM, H_TIM1, H_TIM14, H_ADC = 0x2000019C, 0x200001A8, 0x200001B8, 0x200001F8, 0x20000238


def w32(uc, a, v):
    uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))


def w8(uc, a, v):
    uc.mem_write(a, bytes([v & 0xFF]))


def _tim_cb_args(r):
    return [r.choice([H_TIM1, H_TIM1, H_TIM14, H_TIM14, 0x20000300])]


def _tim_cb_setup(uc, r):
    # plant the two TIM handles' Instance (sometimes swapped or bogus) and the flags the callback tests
    w32(uc, H_TIM1, r.choice([TIM1, TIM1, TIM1, TIM14, 0x40000400]))
    w32(uc, H_TIM14, r.choice([TIM14, TIM14, TIM14, TIM1, 0x40000400]))
    w32(uc, 0x20000300, r.choice([TIM1, TIM14, 0]))
    for a in (0x200000F2, 0x200000F3, 0x200000F4, 0x200000F6, 0x200000CF):
        w8(uc, a, r.choice([0, 1, 1, 2, 0xFF]))
    w8(uc, 0x200007F9, r.getrandbits(3) | (r.getrandbits(8) & 0xF8 if r.random() < 0.2 else 0))
    w32(uc, 0x50000010, r.getrandbits(16))          # GPIOA IDR: PA2/PA4/PA5 sense pins


def _sleep_setup(uc, r):
    w32(uc, H_ADC, ADC1)
    w32(uc, H_LPTIM, LPTIM)
    w32(uc, 0x50001410, r.getrandbits(4))           # GPIOF IDR: PF1 / PF2 / PF3
    w8(uc, 0x200000E2, r.choice([0, 1, 2]))
    w8(uc, 0x20000128, r.choice([0, 1, 2]))


ARGS = {
    'HAL_TIM_PeriodElapsedCallback': _tim_cb_args,
}

def _tim_irq_setup(uc, r):
    _tim_cb_setup(uc, r)
    w32(uc, H_TIM1, r.choice([TIM1, TIM1, TIM1, 0x20000400]))
    w32(uc, H_TIM14, r.choice([TIM14, TIM14, TIM14, 0x20000400]))


SETUP = {
    'HAL_TIM_PeriodElapsedCallback': _tim_cb_setup,
    'TIM14_IRQHandler': _tim_irq_setup,
    'TIM1_BRK_UP_TRG_COM_IRQHandler': _tim_irq_setup,
    'sys_sleep_until_wake': _sleep_setup,
}

KNOWN = {
    'adc_init': 'equiv.py seeds the stub return of hidden 0x08000E88 with r0-r3; r2/r3 at that call are '
                   'caller scratch in stock and different scratch in C, so the two builds get different '
                   'pseudo-random status values and take different branches. tools/system_cov.py forces the '
                   'return (0/1/3/-1) and both paths match.',
}

# hidden entry points called by this module: argument registers compared by equiv.py.
# 0x080005AC and 0x080010DC / 0x08000E88 keep 2: the C passes stock's leftover r1 (and r0) on purpose.
ARGC = {
    0x080017DE: 1,   # LPTIM IRQ body (&hlptim)
    0x08001738: 1,   # IWDG refresh (&hiwdg)
    0x080002A4: 0,
    0x080005AC: 2,
    0x08000E88: 2,
    0x080010DC: 2,
    0x080002A0: 0,
}
