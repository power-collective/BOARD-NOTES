"""Argument generators for src/fire.c (see tools/equiv.py header)."""
import os
import subprocess

_HERE = os.path.dirname(os.path.abspath(__file__))
_ROOT = os.path.dirname(_HERE)
_cache = {}


def _sym(name):
    """address of a stock symbol that sits below every replaced function, so it is the same in the
    baseline and the C build (used as the fade callback: harmless, returns)"""
    v = os.environ.get('V', 'a')
    if v not in _cache:
        out = subprocess.run(['arm-none-eabi-nm', os.path.join(_ROOT, 'build', v, 'baseline', 'app.elf')],
                             capture_output=True, text=True).stdout
        _cache[v] = {p[2]: int(p[0], 16) for p in (ln.split() for ln in out.splitlines()) if len(p) == 3}
    return _cache[v][name] | 1


def _fade(r):
    n = r.choice([1, 2, 3, 3, 10, 10, 7, r.randrange(1, 300)])
    return [n, _sym('__aeabi_llsl')]


def _duty(r):
    return [r.choice([0, 0, 1, 10660, 10661, 10662, r.getrandbits(16), r.getrandbits(32), 0x10000])]


_STACK = ('stack layout only: ARMCC calls the 5-argument LCD blit lcd_draw_xflash with an 8-byte frame '
          '(push {r3,lr}, r3 slot reused for arg 5); gcc needs 16 bytes. The blit keeps a DMA buffer on the '
          'stack and writes its address to DMA CH MADDR (0x40020064), so that word is 8 lower in the C build. '
          'Everything else (all blit arguments incl. the flash address, RAM, other MMIO) is checked equal by '
          'tools/fire_cov.py, which stubs lcd_draw_xflash.')
KNOWN = {'ui_fire_anim_step': _STACK, 'ui_puff_anim_step': _STACK,
         'ui_state_firing': 'calls ui_fire_anim_step (see there): the only differences are trials where the animation blit '
                        'runs and its stack DMA-buffer address (0x40020064) shifts by the frame-size difference; '
                        'fully compared with the blit stubbed by tools/fire_cov.py.'}

ARGS = {
    'led_fade_up_step': _fade,
    'led_fade_down_step': _fade,
    'heater_set_duty': _duty,
    'led_set_pwm': lambda r: [r.choice([0, 4001, r.getrandbits(16), r.getrandbits(32)])],
}

_PIN = 'stock reads uninitialised stack here; the C port pins the value a real boot gives (measured by tools/boottrace.py, which is identical stock vs C over 40000 ticks incl. sleep/wake). Random-state stack therefore differs by design. %s'
for _f in ('led_pwm_init', 'backlight_pwm_init', 'heater_pwm_init', 'pwm_init'):
    KNOWN[_f] = _PIN % 'TIM time-base Cap* bytes 9..13 (CTRL1 bits 11..15, PWM_TB_STALE7/8).'
