# args_sys_b.py -- argument generators for src/mainloop.c (module sys_b; see tools/equiv.py)
import os

ARGS = {
    # delay_loop(n): keep n small enough to finish inside the instruction limit
    'delay_loop': lambda r: [r.choice([0, 1, 2, 0x14, 0x50, 200, 500, r.randrange(0, 1500)])],
    # wait_ms(n): only n == 0 returns without the tick ISR
    'wait_ms': lambda r: [r.choice([0, 0, 1, 500])],
    'flag7f_bit7_set': lambda r: [r.small()],
    'fnm1_080078e4': lambda r: [r.small()],
    'fnm1_0800620c': lambda r: [r.small()],
    'fnm1_080075bc': lambda r: [r.small()],
    'fnm1_080075c8': lambda r: [r.small()],
    'fnm1_08004bac': lambda r: [r.small()],
    'fnm1_08004bc0': lambda r: [r.small()],
    'fnm1_08005ab0': lambda r: [r.choice([4, 0xD3, r.getrandbits(8), r.getrandbits(32)])],
    'fnm1_0800715c': lambda r: [r.choice([4, 0xD3, r.getrandbits(8)])],
    # xflash_read_chunked(buf, addr, len) / xflash_dma_read(addr, buf, len)
    'fnm1_0800472c': lambda r: [r.ram_ptr(16), r.getrandbits(22),
                                r.choice([0, 1, 0x100, 0x2800, 0xFFFE, 0xFFFF, 0x10000, 0x1FFFE, 0x1FFFF,
                                          0x30000, r.getrandbits(18)])],
    'fnm1_0800506c': lambda r: [r.getrandbits(24), r.ram_ptr(16), r.choice([1, 0x100, 0xFFFF, r.getrandbits(16)])],
}

# Pinned real-boot values (include/stale.h): stock never writes some init-struct fields, so its library init
# call reads whatever an earlier call left on the stack. The C port writes the value a real boot gives.
_PIN = ('pinned real-boot value: stock reads uninitialised stack here; the C port pins the value a real boot '
        'gives (include/stale.h; measured by tools/boottrace.py, which is identical stock vs C over 100000 ticks '
        'x 6 seeds, idr-a 0x80/0x88, incl. sleep/wake). Random-state stack therefore differs by design. %s')
_SDA = 'lcd_sda_input/output (PB5): GPIO_Pull = STALE_SDA_PULL (0x080032EF), GPIO_Current = 1%s.'
KNOWN = {
    'fnm1_0800756c': _PIN % (_SDA % ''),
    'fnm1_08007594': _PIN % (_SDA % ''),
    'fnm1_0800715c': _PIN % (_SDA % ', via the LCD bit-bang command'),
    'fnm1_08006e14': _PIN % (_SDA % ', via the LCD variant detection'),
    'fnm1_08006ca0': _PIN % ('main boot: gpio_init_run -> draw_exti_init with GPIO_Pull = 0 (PA0 PUPD) and the '
                             'LCD variant detection (SDA pins as above).'),
}

if os.environ.get('SYS_B_COV'):        # tools/sys_b_cov.py neutralises the stale-stack reads
    KNOWN = {}
