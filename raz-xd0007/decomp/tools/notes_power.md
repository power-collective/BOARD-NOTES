# Power module: ADC, battery gauge, charger (RAZ XD0007, N32G031)

> **Timing correction (integration):** TIM6 is clocked at 24 MHz (APB1 prescaler 4 → timer ×2), so the ISR runs every 504 µs, the tick is 1.008 ms and the slow tick 11.09 ms. Times below that assume 252 µs / 0.5 ms are half the real value. **PB2** is the charger-status input (low = charging), not a button. See ../../XD0007_BOARD.md.


Source: `src/power.c`. The three builds (a, g1, w) share all of this code: none of the module's
functions differ between them.

## ADC set-up (adc_start = fn_08000e3c)
- Clocks: AHB enables DMA and ADC (`0x1001`). ADC clock is AHB mode, HCLK/6 = 8 MHz. The ADC 1 MHz
  timing clock is HSI/8.
- `ADC_Init`: scan on, continuous on, no external trigger, right aligned, regular length 3. The
  regular sequence registers are never written, so the regular group converts ch0 (PA0) three times.
  Nothing ever reads it: it only paces the conversions. Auto-injected mode (JAUTO) is on.
- Injected sequence (length 3, software start, 182.5-cycle sample time):

  | rank | ch | pin | meaning | stored at |
  |---|---|---|---|---|
  | 1 | 1 | PA1 | battery through divider | 0x20000034 `g_adc_batt_raw` |
  | 2 | 8 | PB0 | coil-node sense tap | 0x20000036 `g_adc_coil_raw` |
  | 3 | 13 | VREFINT (internal; enabled with `ADC_EnableVrefint`) | reference | 0x20000038 `g_adc_vref_raw` |

  The channel numbers match the vendor header (`ADC_CH_1_PA1`, `ADC_CH_8_PB0`, `ADC_CH_13` =
  vref buffer).
- Start-up: 200 ms delay, wait for RDY, wait for PD_RDY to clear, calibrate, wait. The JENDC
  interrupt is ADC_IRQn 21 at priority 0. The conversions then run continuously.
- **PA7 / ADC_IN7 is never converted.** `fn_080059b0` puts PA7 in analog mode and `fn_080045ac`
  (sleep) drives it low. The only ADC channel set-up in the whole image is the three
  `ADC_ConfigInjectedChannel` calls above, with no regular-channel config. The "PA7 = coil sense
  on ADC_IN7" entry in the n32g031-tools docs therefore describes a hardware tap, but the stock
  firmware does not use it. The only coil sense it reads is PB0 / ch8. This module only stores the
  PB0 value; fn_08002380 / fn_0800238c / fn_0800329c (other modules) read it.

## Battery voltage
`ADC_IRQHandler`, on every JENDC:
```
lsb  [10 uV] = 121000 / vref_raw          (signed int divide; VREFINT taken as 1.21 V)
batt [10 uV] = (batt_raw * 2) * lsb       (divider taken as exactly 2)
g_batt_v [V] = (float)((double)batt / 100000.0)     (batt_read_volts, fn_08002c94)
```
The value is ratiometric to VREFINT, so it does not depend on VDDA. The integer LSB truncates by up
to about 0.07 % at vref_raw ≈ 1500. The firmware assumes a divider of 2.000. The measured ratio of
1.9818 means the real battery voltage is **0.9909 x** the firmware value (about 35 mV lower at
4 V), as long as VREFINT is really 1.21 V. All thresholds below are firmware volts, with the
corrected value in brackets.

### Filtering (batt_measure = fn_080013ec, called every power tick)
- **Not charging (PB2 high):** each tick stores one sample (double) in a 12-entry history. When the
  history is full, it is bubble-sorted, the 2 lowest and 2 highest samples are dropped and the
  middle 8 are averaged. The result goes to `g_batt_filtered` and 0x2000007F bit2 ("filtered
  valid") is set. That gives one new filtered value every 13 ticks.
- **Charging (PB2 low):** the charger stays on for 3000 ticks. Then PC14 is floated (charger off)
  and samples are taken on the next 4 ticks into hist[0..3]. On the 5th tick the firmware sets
  `g_batt_filtered = (hist[2] + hist[3]) / 2` (the two samples after the battery has settled),
  runs one level step and re-enables the charger. `chg_measure_soon` (fn_08005da4, 5 callers) sets
  the counter to 2990, which forces a measurement 10 ticks later.
- `g_batt_v` = the filtered value if bit2 is set, otherwise the latest single sample. The level
  state machine then runs.
- After a draw (0x2000007F bit5) the gauge freezes for 1250 ticks so the cell can recover
  (`batt_tick`, fn_08000fcc).
- Tick: `power_poll` (fn_08004fe0, main loop) runs when the TIM6 ISR has set 0x20000122. TIM6 has
  prescaler 0 and period 12100. The ISR acts on every 2nd interrupt, so the nominal rate is about
  2 kHz (about 0.5 ms) if the timer clock is 48 MHz. On that basis, 3000 ticks ≈ 1.5 s and
  1250 ≈ 0.6 s. I did not confirm the timer clock. Ticks are also lost when the main loop is late.

## Battery level 0..10 (≈10 % per bar)
### Hysteresis (batt_level_step = fn_08001928; batt_level_update = fn_08001088)
batt_level_update runs the same step, then does three more things:
- On a level change, it redraws the battery icon (`fn_080020ec(level)`) if the UI is on the main
  screen (0x20000077 == 13), PB2 is high (not charging) and the UI mode at 0x20000008 is not
  1/2/3/10.
- It updates 0x2000007F bit3 (set = level 0, "empty").
- It clamps the level to 10.

| level | goes up when | goes down when |
|---|---|---|
| 0 | V > 3.42 (3.389) **and charging (PB2 low)** -> 1 | - |
| 1 | V > 3.52 (3.488) -> 2 | V < 3.38 (3.349) -> 0 |
| 2 | V > 3.62 (3.587) -> 3 | V < 3.48 (3.448) -> 1 |
| 3 | V > 3.67 (3.637) -> 4 | V < 3.58 (3.547) -> 2 |
| 4 | V > 3.72 (3.686) -> 5 | V < 3.63 (3.597) -> 3 |
| 5 | V > 3.77 (3.736) -> 6 | V < 3.68 (3.647) -> 4 |
| 6 | V > 3.82 (3.785) -> 7 | V < 3.73 (3.696) -> 5 |
| 7 | V > 3.87 (3.835) -> 8 | V < 3.78 (3.746) -> 6 |
| 8 | V > 3.92 (3.884) -> 9 | V < 3.83 (3.795) -> 7 |
| 9 | V > 3.97 (3.934) -> 10 | V < 3.88 (3.845) -> 8 |
| 10 | - | V < 3.38 (3.349) -> **0**; else V < 3.93 (3.894) -> 9 |

- The level moves by at most one bar per evaluation. The exception is level 10, which falls
  straight to 0 below 3.38 V.
- Once at 0, the gauge only rises again while charging.
- Values above 10 are left alone by the step and clamped to 10 by batt_level_update.

### Seeding without hysteresis (batt_level_from_volts = fn_08005598)
Used at power-up (fn_08001054). At wake-up (fn_08005564 -> fn_08005538) it is used only if the
level is not 0 or the device is charging.

| V (firmware) | (real) | level |
|---|---|---|
| >= 3.95 | 3.914 | 10 |
| >= 3.90 | 3.865 | 9 |
| >= 3.85 | 3.815 | 8 |
| >= 3.80 | 3.765 | 7 |
| >= 3.75 | 3.716 | 6 |
| >= 3.70 | 3.666 | 5 |
| >= 3.65 | 3.617 | 4 |
| >= 3.60 | 3.567 | 3 |
| >= 3.50 | 3.468 | 2 |
| > 3.40 | 3.369 | 1 |
| <= 3.40 | | 0 |

### Other battery thresholds
- **Under-load cut-off** (ADC_IRQHandler, only while firing, i.e. 0x2000007F bit4). The limit
  depends on the resting voltage before the draw (`g_batt_rest_10uv`, 0x20000040), which
  fn_0800539c takes as 4 readings 80 ms apart:

  | resting voltage | cut-off when loaded V <= |
  |---|---|
  | > 3.90 V (3.865) | 3.05 V (3.022) |
  | > 3.70 V (3.666) | 2.90 V (2.874) |
  | otherwise | 2.85 V (2.824) |

  The check runs on every conversion. When it trips:
  - `fn_08001828` stops the heater (TIM8 CCR1 = 0) and re-enables the charger (PC14 low).
  - 0x2000007F bit5 is cleared.
  - `fn_0800646c` is called if PB2 is low.
  - The UI mode is set to 5 (low battery), then `fn_08006808` runs.
- **Battery dead flag** (0x20000081 bit6, batt_dead_check = fn_080031cc). It is set at V <= 2.4 V
  (2.378) and cleared at V >= 2.5 V (2.477). Clearing it redraws the main screen: background, the
  battery icon and the juice-level icon from `juice_level_index`.
- **Charge full** (chg_anim_step = fn_08005d2c, charging animation). The bar count at 0x2000001A
  climbs from the current level to 10, then restarts from the level, or from 9 when at level 10.
  At level 10 with V > 4.06 V (4.023) the battery counts as full: 0x20000081 bit5 is set and
  `fn_08006380` runs.

## Charger pins
- **PB2** is an input with pull-up. **Low = charging** (USB power present / charger status). It
  gates every charge-related path. I believe it is the LP4068 ~CHRG open-drain output, but the
  code only shows that low means charging.
- **PC14** switches between two modes:
  - driven low, push-pull (`chg_pin_drive_low`, fn_08005cf8): charger enabled;
  - floating input, no pull (`chg_pin_float`, fn_08005cd0): charger disabled. An external pull-up
    is needed for this, which fits the ~CHG/CE active-low description in the docs.

  0x2000007A tracks the state (1 = driven low). The charger is turned off:
  - during the battery measurement while charging (every ~3000 ticks, for 4 ticks);
  - by fn_08004830 and fn_0800611c (other modules; probably draw start and sleep entry).

  `chg_disable` only floats PC14 while PB2 is low. The charger is turned back on by:
  - the end of the measurement;
  - heater off (`fn_08001828`);
  - fn_08004588.

  So the firmware stops charge current while firing and while taking the rested battery reading.
  This agrees with the docs' "PC14 = ~CHG active-low". The docs list PC14 as an output only; it
  is really tri-stated to switch charging off.

## Juice gauge index (juice_level_index = fn_080018a4)
`idx = (usage >= 228000) ? 0 : 6 - usage/38000`, where usage is the u32 at 0x20000158 (counted by
LPTIM_TIM6_IRQHandler; units not settled here). The index selects one of the seven 72x72 images in
`L_08006e6c`, drawn at (4, 82).

## Shared flag bits touched here
- 0x2000007F: bit2 filtered battery valid, bit3 battery empty (level 0), bit4 firing (enables the
  cut-off check), bit5 draw in progress (freezes the gauge; cleared by the cut-off).
- 0x20000080: bit0 is set the first time charging is seen, which resets the measurement counter.
- 0x20000081: bit5 charge full, bit6 battery dead (< 2.4 V).

## Port notes
- Floating point is mirrored exactly. The voltage is stored as a float; gauge compares promote it
  to double against double constants; the history and means are doubles. Compares call the stock
  `__aeabi_cdcmple` through inline asm, because libgcc's `__aeabi_dcmp*` would link a second copy
  of `__aeabi_cdcmple`/`cdrcmple` and clash. Every compare is false for NaN, as in stock.
- Signed/unsigned divides call the stock `__aeabi_idivmod` / `__aeabi_uidivmod` directly, so x/0
  behaves as in stock.
- ARMCC lays out FunctionalState/IRQn_Type enums as bytes, so `ADC_InitType` and `NVIC_InitType`
  are re-declared with the stock layout in `include/power.h`.
- fn_08001088, fn_080013ec and fn_080031cc pad their stack frames to the stock size. The display
  code they reach passes stack-buffer addresses to the DMA, which the equivalence test compares.
