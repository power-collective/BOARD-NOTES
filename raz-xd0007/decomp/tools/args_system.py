# args_system.py -- argument generators for src/system.c (see tools/equiv.py)
import os
BUF = 0x20000194          # USART2 RX frame buffer (the only buffer the stock code passes)

ARGS = {
    # clock_config(sysclk_hz, src): only (48 MHz, HSI) is used by the firmware; src outside {0,1}
    # would read a stale register (r5 of the caller) as PLL multiplier -> not generated
    'clock_config': lambda r: [r.choice([32000000, 48000000, 48000000, r.small()]), r.choice([0, 1])],
    # delay_loop(n): keep n small enough to finish inside the instruction limit
    'delay_loop': lambda r: [r.choice([0, 1, 2, 0x14, 0x50, 200, 500, r.randrange(0, 1500)])],
    # wait_ms(n): only n == 0 returns without the tick ISR
    'wait_ms': lambda r: [r.choice([0, 0, 1, 500])],
    'ui_ram010_set': lambda r: [r.small()],
    'flag7f_bit7_set': lambda r: [r.small()],
    'uart_cmd_exit_upload': lambda r: [r.choice([BUF, BUF, BUF, r.ram_ptr(8)])],
    'uart_upload_block': lambda r: [r.choice([BUF, BUF, BUF, r.ram_ptr(0x100)])],
    'uart_send3': lambda r: [r.choice([0x20000061, r.ram_ptr(4)])],
}

# The stock code reads stale stack words as GPIO_Pull / GPIO_Current / NVIC priority (draw_exti_init,
# sleep_park_pins, and the SPI deinit functions lcd_spi_shutdown / flash_spi_power_down called by sleep_park_pins). Their
# value is whatever earlier callees pushed there, i.e. the caller's register allocation (ARMCC vs gcc),
# so callers of those functions cannot match in a random-state test. draw_exti_init and sleep_park_pins
# themselves reproduce the stock frame (naked shims) and draw_exti_init passes here; everything else in
# these functions is verified by tools/system_cov.py, which logs the GPIO/NVIC init structs with the
# stale fields masked (and stubs the WFI, which halts the emulator).
_STALE = ('stale-stack GPIO_Pull/GPIO_Current/NVIC prio read through %s (stock UB, depends on the '
          'caller\'s register allocation); verified with tools/system_cov.py')
KNOWN = {
    'sleep_park_pins': _STALE % 'lcd_spi_shutdown/flash_spi_power_down called at a deeper stack level',
    'board_gpio_init': _STALE % 'draw_exti_init',
    'sys_sleep': _STALE % 'sleep_park_pins and board_gpio_init',
    'main': _STALE % 'board_gpio_init',
    'draw_exti_init': 'EXTI0_1 NVIC priority pinned to the real-boot value (3 in a/g1, 2 in w); stock reads a stale '
                   'stack byte. Measured by tools/boottrace.py (identical stock vs C).',
}

if os.environ.get('SYSTEM_COV'):        # tools/system_cov.py neutralises the stale-stack reads
    KNOWN = {}
