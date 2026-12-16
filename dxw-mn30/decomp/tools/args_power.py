"""Argument generators / setup for the power module (src/power.c). All functions take no arguments.

ARGC: hidden entry points called by this module, with the argument count seen at every call site.
"""
import struct

ARGC = {
    0x080013D4: 1,   # hid_delay_ms(n): 2 (button debounce), 5/10/2 (before a coil check), 10 (init)
    0x08000718: 1,   # hid_delay_us(n): 35 / 40 in the coil check, 15 in the firing loop
    0x08000C40: 1,   # hid_adc_read(ch) -> raw (stored u16): ch 12 = VREFINT, 2/4/5 = sense pins
    0x08000CF8: 1,   # hid_adc_read_b(ch): same channels, used only during firing (main loop)
    0x08000120: 2,   # __aeabi_uidiv
    0x080009E8: 1,   # indication with a code (0x10 low battery / power-on, 4 in main)
    0x08000A58: 1,   # indication with a code (0x10 on coil error / puff timeout)
}

ARGS = {}
KNOWN = {}


def _w8(uc, a, v):
    uc.mem_write(a, bytes([v & 0xFF]))


def _setup_button(uc, r):
    # PF2 level and the debounced level 0x128: make level changes, 0/1 states and hold counts common
    idr = uc.mem_read(0x50001410, 4)
    v = struct.unpack('<I', bytes(idr))[0]
    v = (v & ~4) | (r.choice([0, 4]))
    uc.mem_write(0x50001410, struct.pack('<I', v))
    _w8(uc, 0x20000128, r.choice([0, 1, 0, 1, 2]))
    _w8(uc, 0x2000012D, r.choice([0, 1, 2]))
    _w8(uc, 0x2000012A, r.choice([0, 1, 3]))


def _setup_hold(uc, r):
    _w8(uc, 0x20000129, r.choice([1, 1, 1, 0]))
    _w8(uc, 0x2000012C, r.choice([27, 27, 26, 99, 100, 0, r.getrandbits(8)]))
    _w8(uc, 0x2000011F, r.choice([0, 1, 2]))


def _setup_draw(uc, r):
    idr = struct.unpack('<I', bytes(uc.mem_read(0x50001410, 4)))[0]
    uc.mem_write(0x50001410, struct.pack('<I', (idr & ~8) | r.choice([0, 8])))
    _w8(uc, 0x2000015F, r.choice([49, 50, 249, 250, 0, r.getrandbits(8)]))
    _w8(uc, 0x20000160, r.choice([49, 50, 199, 200, 249, 250, 0, r.getrandbits(8)]))
    for a in (0x200000F0, 0x200000EF, 0x200000E2, 0x200000EB):
        _w8(uc, a, r.choice([0, 0, 0, 1, 2]))


def _setup_pwm(cnt, latch, flag, sub):
    def f(uc, r):
        c = r.choice([0, 50, 98, 99, 100, 255, r.getrandbits(8)])
        _w8(uc, cnt, c)
        _w8(uc, latch, r.choice([c, (c + 1) & 0xFF, c - 1 if c else 0, 95, r.getrandbits(8)]))
        _w8(uc, flag, r.choice([0, 0, 1, 2]))
        _w8(uc, sub, r.choice([3, 4, 5, 0, 255]))
    return f


def _setup_check(sense_bit):
    # the IDR of GPIOA is sampled twice; random IDR gives each branch, but bias the sense bit
    def f(uc, r):
        idr = struct.unpack('<I', bytes(uc.mem_read(0x50000010, 4)))[0]
        uc.mem_write(0x50000010, struct.pack('<I', (idr & ~sense_bit) | r.choice([0, sense_bit])))
        _w8(uc, 0x2000014B, r.choice([0, 1]))
    return f


SETUP = {
    'button_debounce': _setup_button,
    'button_hold_tick': _setup_hold,
    'draw_sensor_tick': _setup_draw,
    'coilB_pwm_tick': _setup_pwm(0x2000010D, 0x2000010A, 0x2000010C, 0x2000010E),
    'coilC_pwm_tick': _setup_pwm(0x20000119, 0x20000116, 0x20000118, 0x2000011A),
    'coilA_pwm_tick': _setup_pwm(0x200000F7, 0x200000F8, 0x200000FA, 0x200000FB),
    'coilB_check': _setup_check(1 << 4),
    'coilC_check': _setup_check(1 << 2),
    'coilA_check': _setup_check(1 << 5),
    'coil_error_indicate': lambda uc, r: _w8(uc, 0x2000014B, r.choice([0, 1])),
}
