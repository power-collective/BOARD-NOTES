# DXW-MN30 B V1.3: board, pinout and behaviour from the full decompilation

This document comes from the 2026-12 decompilation in `decomp/`. Every function in the readable
firmware has been ported to C and checked against stock in an emulator.

**Scope.** Everything below is read from the readable code, `0x08001800..0x08005A9B`. The first 6 KB
is SDK read-protected. It is treated as a black box (see `SDK_PROTECTION.md`): its routines are named
only from how the readable code calls them.

**Status.** The decompilation itself has not been run on hardware. The timer rate, the WS2812 colour order, chain order and palette, PB0 and the physical charlieplex map were checked on a live board on 2026-12-08: see `live/LIVE_CHECKS.md`.

**Supersedes.** This document supersedes the pin and LED sections of `README.md`; see the
corrections below. Details are in `decomp/tools/notes_<module>.md`.

## Summary

- **Chip.** PY32F030-class (DEV_ID 0x1000), Cortex-M0+.
  - SystemInit sets HSI 8 MHz with factory trim. The HAL clock code later switches to 24 MHz; the
    README read ICSCR live, and the WS2812 timing fits 24 MHz.
  - **RAM is 2 KB.** That was measured, and the firmware's own layout ends at 0x200007FF.
  - **Flash is 24 KB, not 64 KB.** Every dump reads erased `0xFF` up to 0x08005FFF and bus-zero
    `0x00` from 0x08006000 up, the boundary that marks the end of the flash array. There is a stock
    word at 0x08005FF0, in the last 16 bytes of 24 KB. The build stays below 0x08005FF0
    ([decomp/link.ld:13](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/link.ld#L13)). The flash-size register has not been read.
- **Three heater outputs ("coils" A, B, C).** Each is an active-low gate with its own sense pin. That
  pin doubles as the output's ADC channel.
  - Coil A always fires.
  - B and C are added by the user with the button, levels 0–3 each.
- **Two light systems:**
  - a **9-pin charlieplexed matrix of 68 single LEDs**, with no 7-segment digits;
  - a chain of **8 WS2812-type RGB LEDs on PA7**.
- **Inputs:**
  - a **button on PF2** (active low);
  - a **draw sensor on PF3** (active high);
  - **PF1**, probably charger present.
- **Battery voltage.** It is measured only through VREFINT: Vdd = 4914000 / raw mV, with
  4914000 = 1200 mV × 4095. There is no divider.
- **Watchdog.** IWDG /32, reload 3000, about 2.9 s.
- **Sleep.** STOP mode with WFI. It wakes on a draw, a button press or a change on PF1. LPTIM1 (EXTI
  line 29) is armed and is probably the periodic wake that keeps the watchdog fed.

## Pinout

| Pin | Use | Notes |
|---|---|---|
| PA1 | **Coil C gate**, active low | Software PWM from the TIM1 tick. Mask bit 2 |
| PA2 | Coil C sense / ADC ch 2 | Analog for measuring, input + pull-up for the open check |
| PA3 | **Coil B gate**, active low | Mask bit 1 |
| PA4 | Coil B sense / ADC ch 4 | |
| PA5 | Coil A sense / ADC ch 5 | |
| PA6 | **Coil A gate**, active low | Mask bit 0, always enabled |
| PA7 | **WS2812 data**, 8 LEDs | Bit-banged, NOP-timed, IRQs off during a frame |
| PA8, PA9, PA11, PA15 | Charlieplex lines 9, 8, 7, 6 | Analog (high-Z) with latch high when idle |
| PB3, PB4, PB5, PB6, PB8 | Charlieplex lines 5, 4, 3, 2, 1 | The README's "PB0/PB1 literal pool" is these |
| PB0 | Driven low before each WS2812 frame, high when the effect stops, idle high | **Active-low LED power switch** (checked live). Low powers the WS2812 chain *and* an 11-LED white block at the left edge, which the firmware never addresses directly |
| PB1 | Driven high when drawing on the charger, low after 40 idle fast ticks, then hidden call 0x08000B40 | Unknown: power hold, or a charger-related line |
| PF1 | Input, compared with RAM 0xE2; a change wakes the chip | Probably charger / USB present. While it is high, the intro waits for Vdd ≥ 3200 mV |
| PF2 | **Button**, active low, pull-up | |
| PF3 | **Draw sensor**, active high, no pull | Also gates warm-reset restore (below) |
| PA13/PA14 | SWD | |
| PA0, PA10, PA12, PB2, PF0 | Not used by the readable code | |

## Timers and time base

| Timer | Use |
|---|---|
| TIM1 update IRQ | The tick T. It increments `g_tick` and runs the software PWM for each enabled coil while firing. Every 2nd update it runs one charlieplex scan step and the draw-sensor debounce |
| TIM14 IRQ | Short watch while firing: if a coil is on and its sense pin reads low, all outputs go off, the fault bit is set and the state becomes 5 (short) |
| SysTick | Standard HAL 1 ms tick, priority 3 |
| LPTIM1 | Wake source in STOP (EXTI 29), priority 0 |

**The TIM1 rate is set in hidden code. Read live, it is T = 100 µs (10 kHz):** SYSCLK = HSI at
24 MHz, TIM1 PSC = 23, ARR = 99. Also measured: TIM14 period 30 µs, SysTick 1 ms, flash 0 wait states.
So:

| Quantity | Value |
|---|---|
| Fast tick F = 100 T | 10 ms |
| Slow tick S = 1000 T | 100 ms |
| PWM | 100 steps per period, 100 Hz |
| Display frame (28 T) | 2.8 ms (357 Hz) |

Every time in seconds below rests on this measured rate.

## Behaviour

- **Boot:**
  1. HAL and clock setup, mostly hidden.
  2. EXTI 29 / LPTIM1 interrupt.
  3. TIM1 and TIM14 interrupts started.
  4. ADC: 12-bit, 71.5-cycle sampling, calibrated.
  5. Display idle.
  6. Draws are ignored for 0.7 s; a draw already held at power-on is ignored until released.
  7. IWDG starts.
  8. The **intro** runs for 720 F (about 7.2 s): a runner animation over the four bars, then the real
     levels. During the intro there is no firing and no button handling. On the charger, the intro
     first waits for Vdd ≥ 3200 mV.
- **Warm-reset RAM, 0x200007F0..FF.** It holds:
  - the magic word 0x5555AAAA and its inverse;
  - the levels of coils B and C;
  - three per-coil values, 100 at a cold boot, probably coil life in %;
  - the coil mask;
  - the fault bits.

  These are restored **only if the reset happens while PF3 (draw) is high**: a brown-out or watchdog
  reset mid-puff. That path skips the intro and shows the fault display. Every other boot resets them
  to their defaults: mask = A only, levels 0, values 100.
- **Draw detection** (PF3, checked every 2nd T):
  - 50 counts high → puff request;
  - 50 counts low → release;
  - the counters saturate at 250;
  - while `0xE2` is set (on the charger), 200 counts are needed instead and PB1 goes high.
- **Fire start.** Nothing happens if locked. Otherwise:
  1. If Vdd < 3180 mV, or the battery level byte is 0, take the low-battery path (indication 0x10,
     everything off).
  2. Check each enabled coil (B and C at 10 ms settle, A at 5 ms):

     | Step | Test | Result if it fails |
     |---|---|---|
     | 1 | Gate on for 35 µs; the sense pin must not read low | **short** (5) |
     | 2 | Gate off, pull-up on, 40 µs; the sense pin must not stay high | **open / absent** (30) |
     | 3 | Gate on for 40 µs, measure VREFINT and the sense channel: Vsense / Vdd × 1000 must be above 935 (93.5 %) | 5, otherwise **OK** (10) |

     There is no ohms value in the readable code; the decision is that ratio alone.
  3. Any fault → fault display (that output's icon blinks, its bit set in 0x7FA).
  4. Otherwise the PWM starts at 95 % on all enabled coils.
- **While firing:**
  - Each coil runs a 100-step software PWM. The duty is latched once per period.
  - After 5 on-steps, the main loop samples the coil's sense voltage. It recomputes duty =
    target mV × 100 / sense mV, clamped to 50–100 %. This is **constant voltage** regulation.
  - The per-coil target mV is written by hidden code after the coil check, so its value is not known
    from the readable code.
  - Vdd under load ≤ 2550 mV → cut-off.
  - **Puff cut-off at 80 S (about 8 s).**
  - TIM14 short watch (see Timers).
- **Button gestures**, decoded 3 S after the last release; click state is dropped 35 S after the first
  press:

  | Gesture | Effect |
  |---|---|
  | Hold 28 S (about 2.8 s) | Toggles the **lock**, and resets to coil A only with levels 0 |
  | 3 clicks | Toggles **stealth**: the charlieplex scan is suppressed and the WS2812 enable (PB0) is left alone |
  | 1 click while the level bars are shown | Coil C level +1, wrapping 3 → 0. Level 0 removes C from the mask |
  | 2 clicks while the level bars are shown | Coil B level +1, likewise |
  | Any click with the bars not shown | Shows the levels (about 10 s) |

  From the readable code, a level only enables its coil; any effect on power would be in hidden code.
- **Sleep.** It is entered when nothing is pending: no draw, no display or blink, no clicks, and the
  charge display finished. Each round:
  1. ADC and LPTIM off.
  2. Two hidden prep calls.
  3. Tick suspended; STOP mode with the low-power regulator and WFI; tick resumed.
  4. IWDG refreshed.

  It loops until PF3 is high, PF1 changes or PF2 changes.

## Charlieplexed display

The physical position of every LED, labelled with its RAM bit and group, is in `live/led_map.png`
(measured live). The groups are physical clusters: the coil A arc on the right, the coil B fan lower
middle, the coil C fan upper middle, the battery arcs in the centre, and the selector column with two
2×2 blocks on the left.

- **9 lines, 68 LEDs.**
  - Each scan step lights one cathode row, with at most 4 anodes on at once.
  - There are 14 steps per frame, so each LED's duty is at most 1/14.
  - Idle state: all 9 lines analog (high-Z) with their latch high.
- **Map.** The full table from (anode, cathode) to LED/RAM bit is in `decomp/tools/notes_display.md`.
  - Anodes in slot order: PB8 PB6 PB5 PB4 PB3 PA15 PA11 PA9 PA8.
  - 4 pairs are unused: PA8 → PB8, PB5, PB4 and PB3.

| Group | LEDs | Shows |
|---|---|---|
| Coil A icon + 5-LED bar | 15 | Bar = per-coil value 0x7F6. Blinks on fault bit 0 |
| Coil B icon + 5-LED bar | 12 | 0x7F7, fault bit 1 |
| Coil C icon + 5-LED bar | 12 | 0x7F8, fault bit 2 |
| Battery: 5 + 5-LED bar + 3 | 13 | Battery level byte 0xDA (thresholds 10/25/50/75) |
| Selector B: 4 fixed + 1 of 4 | 8 | Coil B level 0..3 |
| Selector C: 4 fixed + 1 of 4 | 8 | Coil C level 0..3 |

- **Bar modes.** A bar normally lights **one** LED chosen by its level (≤0 or ≤10, ≤25, ≤50, ≤75,
  above). In raw mode (0x18A = 1) each bar byte is a direct LED mask, used by the intro animation.
- **Display states (0x16D):**

  | State | Name |
  |---|---|
  | 0 | off |
  | 1 | levels, 10 s or 5 s |
  | 2 | firing |
  | 3 | status after the puff, 100 s, with low/empty blink |
  | 5 | intro animation |

  Blink half-period is 5 × `0x174` F. The blinks cover: the battery row (possibly the charging
  animation), faults, the selected level, and empty bars.
- **Unused font.** The bytes `3f 06 5b 4f …` that the README took for a 7-segment font sit in the
  compressed .data image, and **nothing in the readable code reads them**.

## WS2812 LEDs (PA7)

- **Wire timing.** Each LED gets **24 bits** (3 wire bytes). The bit value is encoded in the high time.

  | Time | Cycles | ns at 24 MHz |
  |---|---|---|
  | T0H | 7 | 292 |
  | T1H | 16 | 667 |
  | Low inside a byte | 11–15 | 458–625 |

  The gap between bytes is about 4–5 µs, and a frame takes about 280 µs. One charlieplex scan step
  runs after LED 4. There is no explicit latch gap; frames are at least a tick apart.
- **Colour codes.** RAM holds a **3-bit colour code** per LED (buffer 0x2000014C, 8 bytes). Code bit k
  selects whether wire byte k is 0x1B (about 10.6 % brightness) or 0x00; code 7 is special.

  | Code | Wire bytes | Colour if GRB (WS2812B) |
  |---|---|---|
  | 1 | `1B 00 00` | green |
  | 2 | `00 1B 00` | red |
  | 3 | `1B 1B 00` | yellow |
  | 4 | `00 00 1B` | blue |
  | 5 | `1B 00 1B` | cyan |
  | 6 | `00 1B 1B` | magenta |
  | 7 | `00 1B 0B` | pink/violet |

  **Checked live: the byte order is GRB (WS2812B),** so the right-hand column is the real colour.
- **Chain order** (checked live): the top row, left to right, is LEDs 0–3, and the bottom row is LEDs 4–7. LED k sits directly above LED k+4.
- **Uses:**
  - **Level bars:** LEDs 4–7 (bottom row) show coil B's level, LEDs 0–3 (top row) show coil C's, in palette colour 5 = **cyan**.
  - **Colour sweep:** while firing, 7 palette colours, 10 S per step, pairs (0,4), (1,5), (2,6),
    (3,7); 350 S per sweep. It repeats while the display is in the firing state.
  - A long press also plays one sweep, then the bars.
- **Palette.** The palette (0x20000157) lives in the compressed .data, whose decompressor is hidden.
  Read live, it is `02 04 01 06 03 05 07`, so the sweep runs **red, blue, green, magenta, yellow,
  cyan, pink**.

## Corrections to README.md

What the 2026-09 README said, before it was corrected in place on 2026-12-16:

| README said | Decompilation shows |
|---|---|
| Charlieplex on 4 pins, 12 LEDs | **9 pins, 68 LEDs** (adds PB3, PB4, PB5, PB6, PB8) |
| PB0 and PB1 are "unidentified outputs" at the 0x080026A4 pool | That pool belongs to the PB3–PB8 display helpers. PB0 and PB1 are driven elsewhere (see the pinout) |
| 7-segment font in use, tables at 0x2000016D and 0x20000177 | No font is read. 0x16D is the display state and 0x177 one LED group |
| WS2812 LSB-first, "0xFF → 0xD8" | Wire bytes are MSB-first hand-unrolled patterns: 0xFF sends 0x1B, 0xD0 sends 0x0B. Only an unreachable fallback sends bit 0 first |
| 3 bits per LED on the wire | 3-bit code in RAM, **24 bits per LED** on the wire |
| T0H 333 ns, T1H 708 ns | **292 / 667 ns** (7 / 16 cycles; single-cycle IOPORT stores) |
| `send_0` at 0x080030CA | 0x080030CC |
| "led == 4 special case" | That is the charlieplex scan step run during the transmit |
| Flash 64 KB | 24 KB, measured by the `0xFF` → `0x00` boundary (see the summary) |
| WS2812 colours unknown | GRB order; the palette is measured (see the WS2812 section) |
| ADC: only channel 12 | Channel 12 (VREFINT) for the supply, plus channels 2, 4 and 5 (the coil sense pins) |

## Open questions (need the board)

- ~~TIM1 rate~~, ~~WS2812 order and palette~~, ~~PB0~~ and ~~the physical charlieplex map~~ are
  answered in `live/LIVE_CHECKS.md`; the map is `live/led_map.png`.
- What PB1 and PF1 are wired to.
- Values written only by the hidden region:
  - per-coil target mV (0xFE/0x108/0x112);
  - battery level byte 0xDA;
  - per-coil values 0x7F6–7F8;
  - blink requests 0x187–189.
