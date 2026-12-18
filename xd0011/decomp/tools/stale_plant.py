"""stale_plant.py -- make the STOCK image read the pinned real-boot values where it reads uninitialised stack.

Stock never writes some init-struct fields (include/stale.h); the C port writes the value a real boot gives.
In a random-state harness the stock code would read random stack there, so the directed harnesses call
install_build(emu.uc, build_dir) for BOTH emulators: in every function of PLANTS that is still assembly in
that build (all of them in the stock/baseline build; the not-replaced ones in a single-file C build), a code
hook on the init call (the `bl`, struct pointer in r0/r1) writes the pinned value into the struct just
before the call. Every field then compares exactly, so the harness also checks that the C writes exactly the
pinned value (nothing is masked). Sites are function symbol + offset of the `bl` (stock layout, checked).
"""
import re
import struct
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_SP

# include/stale.h
PWM_TB_W2, PWM_TB_W3 = 0x08005900, 0x080092B4
EXTI0_PULL_BOOT, EXTI0_PULL_WAKE, EXTI0_CURRENT, EXTI0_NVIC_PRIO = 0, 2, 1, 2
SDA_PULL, SDA_CURRENT = 0x080032EF, 1
STALE_PARK = 0x20001FF0          # g_stale_park
XFLASH_LAST = 0x20001FF4         # g_xflash_last {x, wh, addr}
SLEEP_RET_OFF = 0x79              # sys_sleep (08006904) + 0x79 = return address of its gpio_init_run call


def _r32(uc, a):
    return struct.unpack('<I', uc.mem_read(a, 4))[0]


def _w32(uc, a, v):
    uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))


def _gpio(pull=None, speed=None, cur=None, alt=None):
    """GPIO_InitType at r1: Pin 0, Mode 4, Pull 8, Speed 12, Current 16, Alternate 20"""
    def f(uc, ctx=None):
        s = uc.reg_read(UC_ARM_REG_R1)
        for off, v in ((8, pull), (12, speed), (16, cur), (20, alt)):
            if v is not None:
                _w32(uc, s + off, v(uc) if callable(v) else v)
    return f


def _tim_tb(uc, ctx):
    """TIM_TimeBaseInitType at r1: bytes 8..15 (byte 8 = RepetCnt = 0, written by stock too)"""
    s = uc.reg_read(UC_ARM_REG_R1)
    _w32(uc, s + 8, PWM_TB_W2)
    _w32(uc, s + 12, PWM_TB_W3)


def _exti0_gpio(uc, ctx):
    """draw_exti_init (08001694): GPIO_Pull by call path (sys_sleep's gpio_init_run = wake), Current, Alt.
    At the bl, draw_exti_init's frame is 0x28 bytes and (asm) gpio_init_run's 0x20, so gpio_init_run's
    saved LR is at sp + 0x44. Wake is only detectable when sys_sleep and gpio_init_run are both asm."""
    sp = uc.reg_read(UC_ARM_REG_SP)
    wake = ctx.get('sleep_ret') is not None and _r32(uc, sp + 0x44) == ctx['sleep_ret']
    _gpio(EXTI0_PULL_WAKE if wake else EXTI0_PULL_BOOT, None, EXTI0_CURRENT, 0)(uc, ctx)


def _exti0_nvic(uc, ctx):
    """draw_exti_init: NVIC_InitType at r0 = sp, byte 1 = priority (stock 0x92 on a real boot, same IPR
    value as the C's 2: NVIC_SetPriority keeps bits 1:0)"""
    uc.mem_write(uc.reg_read(UC_ARM_REG_R0) + 1, bytes([EXTI0_NVIC_PRIO]))


def _park(uc, ctx):
    """sleep_pins_park (08004c20), first GPIO_InitPeripheral: Current = g_stale_park, Alternate 0"""
    _gpio(None, None, _r32(uc, STALE_PARK), 0)(uc, ctx)


def _xflash(uc, ctx):
    """lcd_spi_shutdown / flash_spi_power_down: Pull/Speed/Current = g_xflash_last wh/addr/x, Alternate 0"""
    _gpio(_r32(uc, XFLASH_LAST + 4), _r32(uc, XFLASH_LAST + 8), _r32(uc, XFLASH_LAST), 0)(uc, ctx)


PLANTS = [   # (function, offset of the bl, planter); stock addresses in the comments
    ('backlight_pwm_init',   0x28, _tim_tb),                               # 080054A8 TIM_InitTimeBase (TIM3)
    ('fnm1_0800540c',        0x26, _tim_tb),                               # 08005432 TIM_InitTimeBase (TIM1)
    ('fnm1_08005530',        0x26, _tim_tb),                               # 08005556 TIM_InitTimeBase (TIM8)
    ('draw_exti_init',       0x16, _exti0_gpio),                           # 080016AA GPIO_InitPeripheral
    ('draw_exti_init',       0x44, _exti0_nvic),                           # 080016D8 NVIC_Init
    ('fnm1_0800756c',        0x1A, _gpio(SDA_PULL, None, SDA_CURRENT, 0)), # 08007586 lcd_sda_input
    ('fnm1_08007594',        0x1C, _gpio(SDA_PULL, None, SDA_CURRENT, 0)), # 080075B0 lcd_sda_output
    ('fnm1_08004c20',        0x2E, _park),                                 # 08004C4E sleep park, first GPIO init
    ('lcd_spi_shutdown',     0x28, _xflash),                               # 080033DC first GPIO init
    ('flash_spi_power_down', 0x2A, _xflash),                               # 08007236 first GPIO init
]


def c_functions(d):
    """names compiled from C in build dir d (-ffunction-sections: input sections .text.<name> in app.map)"""
    return set(re.findall(r'^ \.text\.(\S+)', open(d + '/app.map').read(), re.M))


def install_build(uc, d):
    """hook every plant site of build dir d whose function is still assembly there; returns the count"""
    import equiv
    image, syms, cf = equiv.load_image(d), equiv.symbols(d + '/app.elf'), c_functions(d)
    ctx = {'sleep_ret': None}
    if not {'fnm1_08006904', 'fnm1_08005e80'} & cf and 'fnm1_08006904' in syms:
        ctx['sleep_ret'] = (syms['fnm1_08006904'] & ~1) + SLEEP_RET_OFF
    n = 0
    for fn, off, plant in PLANTS:
        if fn in cf or fn not in syms:
            continue
        a = (syms[fn] & ~1) + off
        hw = struct.unpack('<H', image[a - 0x08000000:a - 0x08000000 + 2])[0]
        assert hw & 0xF800 == 0xF000, 'stale_plant: %s+%x (%08x) is not a bl in %s' % (fn, off, a, d)
        uc.hook_add(UC_HOOK_CODE, lambda uc_, ad, sz, _, p=plant: p(uc_, ctx), begin=a, end=a)
        n += 1
    return n
