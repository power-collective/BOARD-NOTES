# Display module: BD0084 V0.3 LED outputs

Sources: `src/display.c`, `src/ui.c`, `include/display.h`, `include/ui.h`. Tests:
`tools/args_display.py`, `tools/args_ui.py`, `tools/ui_cov.py`. All 31 display and 14 UI
functions are emulator-equivalent to stock (equiv.py random state + directed harness with 100 %
stock instruction coverage).

**Main finding: this board has no working PLS916H.** The display is a 5-pin charlieplexed
matrix (19 LEDs: two 7-segment digits, "1" of 100, an icon, a 2-LED marker) plus two RGB LEDs
dimmed by a software PWM in the TIM1 10 kHz interrupt, of which only one is ever lit.

## Pins

| pin | role | driven by |
|---|---|---|
| PA15 | charlieplex line 1 | `cp_drive` (fn_08005E5C): MODER + BSRR/BRR |
| PB3  | charlieplex line 2 | |
| PB4  | charlieplex line 3 | |
| PB5  | charlieplex line 4 | |
| PB6  | charlieplex line 5 (**this is why PB6 reads as an input**: idle charlieplex lines are inputs) | |
| PA4 / PA3 / PA1 | RGB LED A, channels 0/1/2, **active high** | TIM1 IRQ via `HAL_GPIO_WritePin` |
| PA10 / PA9 / PA8 | RGB LED B, channels 0/1/2, **active low** | TIM1 IRQ (always off, see below) |
| PB6 / PB7 | PLS916H CLK / DIN of the inherited driver | only at boot (`pls_init`, `pls_fill(0)`) |
| PA5 | **puff / airflow switch**, high while drawing ([modes.c:524](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0084/decomp/src/modes.c#L524), see `notes_modes.md`); also read every 1 ms in the TIM16 callback (high resets the idle timer) | |

- The charlieplex pin table is ROM `0x080080D0`: 5 x `{GPIO port, u16 pin, u16 pad}`. `cp_init`
  (fn_08006574) ORs it into `g_cp_mask_a` (0x20000774 = 0x8000) and `g_cp_mask_b` (0x20000776 =
  0x0078).
- Live snapshot fits a scan in progress: PA15/PB3/PB5 outputs, PB4/PB6 inputs, PB5 high (phase 4,
  PA15 and PB3 low = ones-digit segments e, f). GPIOA ODR 0x701: PA8/9/10 high (LED B off),
  PA1/3/4 low (LED A off).
- `cp_drive` sets the MODER field with the pin-mask-squared trick: `pin*pin` is bit 2n,
  `3*pin*pin` the 2-bit field.

## Charlieplexed panel

State `CP` at 0x20000BEC (`cp_panel_t`):

| byte | content |
|---|---|
| +0 | screen id (fn_08006244), set by `cp_set_screen` (fn_08006610) unless it is >= 5 |
| +1 / +2 | bit0: the two segments of the "1" of 100 |
| +3 | ones digit, bits 0..6 = segments a..g |
| +4 | tens digit |
| +5 | bit0: icon |
| +6 | != 0: two LEDs (mode-2 marker), lit when `g_mode == 2` |
| +8 (u16) | screen timer in ms |

Scan (`cp_scan` fn_08006634, called from the TIM16 1 ms callback): release every line
(`cp_all_inputs` fn_0800651C: input, no pull, ODR low), advance the phase 1..5
(`g_cp_phase` 0x20000778), pull the cathodes of the lit LEDs low, drive the phase line high.

| phase (anode, high) | cathodes (low) |
|---|---|
| 1 PA15 | tens a -> PB3, b -> PB4, c -> PB5, d -> PB6 |
| 2 PB3 | tens e -> PA15, f -> PB4, g -> PB5 |
| 3 PB4 | ones a -> PA15, b -> PB3, c -> PB5, d -> PB6 |
| 4 PB5 | ones e -> PA15, f -> PB3, g -> PB4, marker -> PB6 |
| 5 PB6 | "1" upper -> PA15, "1" lower -> PB3, icon -> PB4, marker -> PB5 |

19 of the 20 possible LEDs are used (PB3 -> PB6 is not). Refresh: 5 ms frame (**200 Hz**), 1/5
duty, no PWM dimming. The 7-segment font is ROM `0x08008049`: `3F 06 5B 4F 66 6D 7D 07 7F 6F`
(the same font as BD0085). Before STOP the lines are made inputs with pull-down
(`cp_pins_sleep` fn_080067FC).

Panel screens (`cp_screen_tick` fn_08006244, main loop, 1 ms; the timer wraps at 5000):

| id | shows | set by |
|---|---|---|
| 0 | everything off | shutdown end, home in g_mode 0, charge-done |
| 1 | "01" at 1 ms, blank at 500, "04" at 1000, blank at 1500, then screen 0 after 2 s | fn_080020C0 when 0x200000E8 bit7 is set (meaning unknown: an error/status code) |
| 2 | battery % (`cp_show_pct`: "1" + two digits for 100, tens blank below 10) + icon + mode-2 marker | home screen, boot, firing |
| 3 | battery % with the icon blinking 1 s on / 1 s off | charging |
| 4 | shutdown sweep: "188" with icon + marker for 0.5 s, marker off at 0.5 s, then segments drop every 100 ms (0x7E, 0x5C, 0x1C, 0x08), icon alone 1.0-1.1 s, blank to 1.6 s, then screen 0 | `shutdown_fade_tick` |
| 5, >5 | nothing; `cp_set_screen` never replaces a screen >= 5 | |

`cp_show_pct` reads the **low byte** of g_batt_pct (0x2000011E).

## RGB LEDs: what TIM1 at 10 kHz does

TIM1: PSC 47, ARR 99, 48 MHz -> 1 MHz -> **10 kHz update interrupt**, IRQ 13 priority 1
(`tim1_init` fn_08006988). The handler calls `HAL_TIM_IRQHandler(&htim1)` (its period-elapsed
callback fn_08004CCC acts only on TIM16), then runs a **software PWM, 100 steps -> 100 Hz**, for
two RGB LEDs:

- LED A: counter `0x2000077A` 0..99; channel i is high while counter < `g_rgb_a[i]`
  (0x20000782..84, duty in %), low otherwise. PA4, PA3, PA1, active high.
- LED B: counter `0x2000077E`; PA10, PA9, PA8 driven **low** while counter < `g_rgb_b[i]`
  (0x20000785..87), active low.
- Enable masks 0x2000077C / 0x20000780 are rewritten with 7 on every interrupt, so all channels
  are always enabled.
- Every pin is written through `HAL_GPIO_WritePin` on every interrupt: 6 HAL calls at 10 kHz.

**LED B never lights**: its setter `rgb_b_set` (fn_08006120) stores 0 in all three duties and
ignores its arguments, and nothing else writes them. The callers still compute LED-B colours
(e.g. intro: (g, g*0.5, g*0.3) and (g, g*0.1, 0)), so the vendor seems to have disabled it.

Which channel is red/green/blue is not confirmed. With channel 0 = red, theme 1 = (100, 50, 30)
is orange and theme 2 = (100, 30, 60) is pink/magenta.

## Floating-point maths

ARMCC fplib routines (stay in asm; only the UI calls them):

| address | name | what |
|---|---|---|
| 0x0800018C | `__aeabi_dmul` | double multiply (16x16 partial products, then `_dnorm`) |
| 0x0800025C | `__aeabi_ui2d` | unsigned int -> double (r1 forced to 0, exponent 0x433, `_dnorm`) |
| 0x08000278 | `__aeabi_d2uiz` | double -> unsigned int, truncating; ignores the sign, no saturation |
| 0x080002B4 | `_ll_ushift_r` | 64-bit logical shift right (`__aeabi_llsr`) |
| 0x080002D6 | `_dround` | round-to-nearest-even step used by `_dnorm` |
| 0x080002F0 | `_dnorm` | normalise + round + pack a 64-bit mantissa into a double |
| 0x080003B8 | `_ll_shift_l` | 64-bit shift left (`__aeabi_llsl`) |
| 0x08007A30 | `__ARM_clz` | count leading zeros |

There is no add/divide/compare. All the floating point in the image is one pattern in the six
fade functions: `duty = (uint8_t)(uint32_t)((double)GAMMA[level] * k)` with k in
{0.1, 0.3, 0.5, 0.6, 1.0}. It splits a perceptual brightness g = GAMMA[level] into the three
channels of a theme colour:

- theme 1: (g * 1.0, g * 0.5, g * 0.3);
- theme 2: (g * 1.0, g * 0.3, g * 0.6).

At level 100 this gives the full theme colours (100, 50, 30) / (100, 30, 60) that other code
writes as integers. GAMMA is ROM `0x08007E97`, 101 bytes, 0..100 % -> 0..100 % duty:
0 0 0 0 0 0 0 0 0 1 1 1 1 1 1 2 2 2 2 3 3 3 4 4 4 5 5 6 6 7 7 8 8 9 10 10 11 11 12 13 14 14 15
16 17 18 19 19 20 21 22 23 24 25 26 27 29 30 31 32 33 34 36 37 38 40 41 42 44 45 47 48 50 51 53
54 56 58 59 61 63 64 66 68 70 72 73 75 77 79 81 83 85 87 89 91 93 96 98 100 100.
(The fire ramp can reach level 101, which reads the next ROM byte, 0.)

The C uses plain doubles (libgcc). `tools/ui_cov.py` checks all 256 bytes x 5 constants: stock
chain, libgcc chain and Python IEEE give the same double bits and integers. libgcc adds about
2.2 KB of code.

## Animations (all on LED A; counters are ms)

| function | when | what |
|---|---|---|
| `boot_breath_tick` fn_08001950 | after power-up until `g_boot_done` (0x2000017D) | panel screen 2; off 1 s, fade up 1.0-2.5 s, down 2.5-4.0 s (15 ms steps, theme by g_mode), then done, `g_idle_ms` = 30000 |
| `intro_tick` fn_08004F70 (g_ui_state 1) | power-on / mode change | full colour 0-0.5 s, down 0.5-1.5 s, up 1.5-2.5 s, down 2.5-3.5 s (10 ms steps), then `g_intro_done` |
| `fire_ramp_tick` fn_08001C10 | while firing | panel screen 2; fade up over 1 s (10 ms steps; level kept in 0x2000022B), full colour to 9 s, then (cut-off) LEDs off and pins forced off |
| `fire_release_tick` fn_08001DE4 | after the puff | fade down from the reached level over <= 1 s, off to 1.1 s, pins forced off |
| `charging_tick` fn_0800120C | charger connected | panel screen 3; 7.2 s cycle: off 0.3 s, theme 1 up 1.5 s, hold 0.3 s, down 1.5 s, off 0.3 s, theme 2 up, hold, down. At 100 % `g_full_ms` (0x2000015C) counts; after 600 s, g_sys_flags (0x200000F0) bit5 is set and LEDs + panel go dark. g_mode 0: LED off |
| `shutdown_fade_tick` fn_08001678 (g_ui_state 4) | switch-off | panel screen 4; LED A full colour of `0x20000230` fading out (15 ms steps) over 1.6 s; then g_ui_state 6, panel off, `g_idle_ms` = 30000 |
| `ui_home` fn_08004F30 | home | g_mode 1/2: LED A full theme colour + panel screen 2; g_mode 0: all off |

## ROM tables 0x08007D10..0x080080F7

| address | content | used |
|---|---|---|
| 0x08007D10, 0x08007D70, 0x0800809C, 0x080080B0 | HAL clock / flash tables | not display |
| 0x08007E97 [101] | GAMMA 0..100 -> 0..100 % | fades |
| 0x08007EFC..0x08008048 | BD0085-style PLS916H channel lists (RGB triplets 0x00-0x8A, segment lists 0x4B-0x8F, a 64-entry sweep list, group sizes) | **not referenced**: leftovers |
| 0x08008049 [10] | 7-segment font `3F 06 5B 4F 66 6D 7D 07 7F 6F` | panel + PLS digits |
| 0x08008053 [28] | PLS frame digit map: tens a-g 2F 2E 2D 2C 2B 27 26, ones 3F 3E 3D 3C 3B 37 36, then 0F..06, 1F..16 (unused) | `pls_digit` |
| 0x08008070 [21] | battery ladder (mV) | not display |
| 0x080080D0 [5] | charlieplex pin table | `cp_drive`, `cp_init` |

## PLS916H driver (vestigial)

Same code and wire protocol as BD0085 (`5A FF 01 5A | 24 21 3D 01 83 | 5A FF 02 5B |
data[144] | sum8 | 5A FF 04 5D | latch`, 162 bytes per frame, bits MSB first, CLK = PB6,
DIN = PB7). State moved: config 0x20000A74, frame 0x20000A89..0x20000B18, tx_pos 0x2000021E,
tx_sum 0x2000021F, packed config 0x2000074C.

But there is no `pls_tick` and no refresh hook: app_main calls `pls_init()` and `pls_fill(0)`
once, which sends the CONFIG block, the DATA marker and 16 zero bytes, and the frame is never
finished or latched. The UI helpers `pls_digit` (fn_08001850) and `pls_show_pct` (fn_080018CC,
called by fn_080020C0 with the liquid %) still write digits into the frame buffer, but it is
never sent. PB6 is then used as charlieplex line 5.

## Differences from BD0085

| | BD0085 | BD0084 |
|---|---|---|
| main display | PLS916H, 144 PWM outputs: 27 RGB LEDs + 63 segments, streamed 16 bytes/ms (frame every 9 ms) | 5-line charlieplex, 19 on/off LEDs, 200 Hz scan from the TIM16 tick |
| digits | two 2-digit readouts (battery, liquid) + bars | one 2-digit readout + "1" (battery %), icon, mode marker |
| RGB | 27-LED ring, rainbow wheel, 0x00RRGGBB colours x level / 255 | one RGB LED (LED B is wired but disabled) via a 100-step software PWM in a TIM1 10 kHz IRQ |
| brightness | gamma 2..255 (PLS PWM) | gamma 0..100 (% duty), channel mix by double-precision multiply |
| PB6 | PLS CLK | charlieplex line (PLS CLK only at boot) |
| TIM1 | unused | 10 kHz software-PWM interrupt |
| float | none | ARMCC fplib (dmul, ui2d, d2uiz) |
| liquid % | 100 - (usage - 80000) / 23000 | 100 - (usage - 80000) / 27000 (shown only in the unsent PLS frame) |

## TIM16 1 ms callback (fn_08004CCC = HAL_TIM_PeriodElapsedCallback)

Only for `htim->Instance == TIM16`: sets g_flags (0x200000CC) bit5 and bit0, bit6 every 20 ms
(divider 0x20000146); `g_idle_ms` (0x200000F8) +1; PA5 high counts 0x2000010C up to 65000 and
keeps `g_idle_ms` at 0, PA5 low clears it; 0x20000110 +1 while 0x200000E8 bit2; one `cp_scan`
step.

## Open questions

- RGB channel colours (is PA4 red?) and whether LED B is populated.
- What the "01"/"04" code screen means (fn_080020C0, 0x200000E8 bit7).
- The physical arrangement of the icon and of the 2-LED marker.
