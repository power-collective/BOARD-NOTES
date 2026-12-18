"""equiv.py argument generators and known test artefacts for src/fire.c and src/power.c."""


def _duty(r):
    return [r.choice([0, 0, 1, 2660, 2661, 2662, 0xFFFF, 0x10000, r.getrandbits(16), r.getrandbits(32)])]


ARGS = {
    'fnm1_08004be8': _duty,      # heater_pb8_set_duty(duty)
    'fnm1_08004c04': _duty,      # heater_pa5_set_duty(duty)
}

KNOWN = {
    'fnm1_08002ab0': 'stack layout only (state 11): ARMCC calls the 5-argument lcd_fill_rect with an 8-byte '
                     'frame (push {r3,lr}, colour word at entry SP - 8); gcc needs a 16-byte frame. lcd_fill_rect '
                     'hands the address of that colour word to the DMA (CH MADDR 0x40020064), so that one value is '
                     '16 lower in the C build. All lcd_fill_rect arguments, RAM and the other MMIO are compared '
                     'equal by tools/fire_cov.py, which stubs lcd_fill_rect.',
}

# Pinned real-boot values (include/stale.h): stock never writes some init-struct fields, so its library init
# call reads whatever an earlier call left on the stack. The C port writes the value a real boot gives.
_PIN = ('pinned real-boot value: stock reads uninitialised stack here; the C port pins the value a real boot '
        'gives (include/stale.h; measured by tools/boottrace.py, which is identical stock vs C over 100000 ticks '
        'x 6 seeds, idr-a 0x80/0x88, incl. sleep/wake). Random-state stack therefore differs by design. %s')
KNOWN.update({
    'pwm_init': _PIN % 'Calls the three PWM inits below (TIM time-base bytes 9..15 = STALE_PWM_TB_W2/W3).',
    'backlight_pwm_init': _PIN % 'TIM3 time-base bytes 9..15 (CTRL1 bits 11..15) = STALE_PWM_TB_W2/W3.',
    'fnm1_0800540c': _PIN % 'TIM1 time-base bytes 9..15 (CTRL1 bits 11..13, 15) = STALE_PWM_TB_W2/W3.',
    'fnm1_08005530': _PIN % 'TIM8 time-base bytes 9..15 (CTRL1 bits 11..13, 15) = STALE_PWM_TB_W2/W3.',
    'fnm1_08004c20': _PIN % 'sleep_pins_park: GPIO_Current = g_stale_park, the stock return address of the last main-loop-level call (STALE_PARK_MARK sites).',
})
