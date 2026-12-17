# XD0022 `modes` module: UI states, draw sensor, switch, heater, battery

Source: `src/ui.c`, `src/fire.c` (emulator-verified against stock, see the end), plus reading the
neighbouring stock functions named below (other modules). Addresses are stock. "ms" = the 1 kHz
TIM16 tick (TIM16 runs at 2 kHz: PSC 47, ARR 499; its handler divides by 2 for the 1 ms work,
by 4 for the 2 ms work and by 20 for the 10 ms work).

## Timing sources (TIM16_IRQHandler, core_b)

| period | what |
|---|---|
| 1 ms | `D8_UI_TICK` (UI dispatcher runs once), `g_state_ms++` (`fn_0800afcc`), `g_draw_poll = 1`, `draw_hold_count_` (PA2 high/low ms counters) |
| 2 ms | `DB` bits 3/4: switch debounce `fn_08003258`, coil alternation `fn_08009874` |
| 10 ms | `g_idle_t10++`, `DC_REG_TICK` (heater regulation), while firing `g_fire_t10++` and the 10 s cut-off, puff-rate check `fn_080027f8` |

## UI states (`g_ui_state` 0x200000D6, table 0x0800B17C, dispatcher `fn_08008868`)

The dispatcher runs the handler once per 1 ms tick; states >= 14 do nothing. `fn_0800aaac`
(`ui_enter`) zeroes `g_state_ms` and sets `D8_ENTER`; most handlers do their entry work at
`g_state_ms >= 1` or `>= 2` with `D8_ENTER` set, then wait for an animation (`g_anim_frame`
0x20000151 == 13 = last frame, advanced by the display module's `fn_08003074`) or a time.

| # | handler | screen / meaning | leaves to | trigger |
|---|---|---|---|---|
| 0 | `fn_0800a6cc` | idle: `fn_0800907c`, battery/charge logic `fn_0800a8ac`, `fn_0800791c`, `fn_080072e4` | 3 (puff), 5 (switch to middle), 7.. | draw / switch / errors |
| 1 | `fn_080063e0` | wake animation (set by the wake path `fn_0800a02c`) | 0 | frame 13 |
| 2 | `fn_0800af24` | wake animation while a puff that woke the device is already firing; re-applies the start duties (`fn_08009904`) every ms | 3 (sets `DA_LED_BUSY`) | frame 13 |
| 3 | `fn_0800ae00` | puff screen (`fn_080085c4`), regulation `fn_08009364` every 10 ms | 13 | PA2 low or heater stopped |
| 4 | `fn_0800afdc` | switched off (middle position): screen dark; after the off animation only the charge display (`fn_0800a790`) | 7 (switch moved), 12 (long draw) | switch / draw |
| 5 | `fn_0800b02c` | switching off: entry -> `fn_08006ad0`; after 10 ms: backlight off, LED mode 6, `g_idle_t10 = 200` | 4 | 10 ms |
| 6 | `fn_0800b0c8` | animation then 7 | 7 | frame 13 -- **no code writes state 6** |
| 7 | `fn_0800b09c` | switched on: clear `D8_LOCKOUT`, redraw (`fn_0800638c`) | 0 | immediately |
| 8 | `fn_08009b78` | low battery during a puff: entry (>= 2 ms) heaters off, `fn_08009ad4` | 0 (+ redraw unless `DA_NO_REDRAW`) | > 10 ms and frame 13 |
| 9 | `fn_08009b00` | as 8 without the heater stop | 0 | -- **no code writes state 9** |
| 10 | `fn_080096dc` | PVD during a puff: same flow as 8 | 0 | > 10 ms and frame 13 |
| 11 | `fn_0800aa3c` | 10 s cut-off: entry heaters off, `fn_08009ad4`, redraw | 0 | > 10 ms |
| 12 | `fn_08009d50` | draw held while switched off: entry `fn_08006ad0`, `fn_08009d38`, LEDs; after 3000 ms blank the panel (fill 0,0,80,160 black), backlight + LEDs off | 4 | > 3000 ms |
| 13 | `fn_08009dd0` | after-puff summary (`fn_08009dc8` each ms) | 0 (+ redraw, `g_fire_t10 = 0`) | > 2500 ms |

Writers of the state byte: 2 `draw_debounce_`/wake, 3 `draw_debounce_`/state 2, 4 `fn_08009128`
(middle position at wake)/5/12, 5 switch middle (`fn_08003258`, `fn_080079dc`), 7 switch moved out
of the middle in state 4, 8 `fn_080016f8`, 10 `fn_080047d8` (PVD IRQ), 11 TIM16, 12
`draw_release_`, 13 end of puff, 0 the handlers, 1/2 `fn_0800a02c` (wake from STOP).

## Draw sensor PA2

Digital, input with pull-down, high while drawing (EXTI2 only wakes). `draw_hold_count_` (1 ms)
counts `g_draw_hi_ms` (0x20000244) / `g_draw_lo_ms` (0x20000246); `draw_debounce_` runs every ms
in states 0, 8, 9, 10, 11, 13 (`fn_0800a354`); the wake path `fn_0800a02c` has its own copy
of the start sequence:

* PA2 high, held **> 20 000 ms** -> `D8_LOCKOUT` (stuck sensor). Cleared only by state 7 (switch
  moved to off and back).
* PA2 high, held **>= 2 ms** -> `g_idle_t10 = 0`, LEDs + backlight full (`fn_0800753c`); once per
  draw (`D9_DRAW_ARMED`) and unless locked out: `fn_08008694` = coil check + heater start. If it
  started (`D8_FIRING`): `g_puff_count++`, state 1 -> 2, other states -> 3 (+ `fn_080075a8`).
* PA2 low **> 2 ms** -> clear `g_draw_hi_ms`, `D8_DRAW`, `DA_LED_BUSY`, `D9_DRAW_ARMED`; if firing:
  stop, heaters off.
* In state 3 the handler itself also checks PA2 every ms and ends the puff at the first low read.
* Puff-rate lockout (`fn_080027f8`, 10 ms): `g_puff_count >= 30` -> `D8_LOCKOUT`; the count is
  cleared after PA2 low > 500 ms, so it means 30 draws without a 0.5 s pause.
* Switched off (state 4): `draw_release_` counts PA2 high; > 6000 ms -> state 12.

## Three-position switch PA0 (ADC ch0, ladder ~3863 / 2602 / 133)

`fn_08003258` (debounced, 40 consecutive 2 ms samples) and `fn_080079dc` (one sample, at wake),
both skipped while `DB_OFF`:

| raw | position | effect |
|---|---|---|
| < 300 | low (GND, 133) | `g_dual = 1`: **both coils** fire; `g_sw_prev = 0` |
| > 3200 | high (VDD, 3863) | `g_dual = 0`: **one coil at a time**; `g_sw_prev = 1` |
| 2001..3200 | middle (0.63 VDD, 2602) | `g_sw_prev = 2`; from idle -> state 5 -> 4 (**off**) |
| 300..2000 | -- | no change |

Moving low/high: LEDs + backlight wake; from state 4 -> state 7 (on); in idle, a real change
(`g_sw_prev` differs) redraws. The live unit reads **76 -> low -> dual-coil mode**.

Single-coil mode alternates the coils: `fn_08009874` swaps `g_coil_sel` (0 = A/PA8, 1 = B/PA9)
when `g_single_t10` (puff time on the current coil, 10 ms units) exceeds 800 (8 s of puffing),
not while firing or in states 2/3.

## Heater (TIM1, both channels)

* TIM1 PSC 22, ARR 999: **48 MHz / 23 / 1000 = 2.087 kHz**, PWM1 active high, CH1 = PA8 coil A,
  CH2 = PA9 coil B, CCR = duty 0..1000 (`MX_TIM1_Init` `fn_08008b50`; live CCER 0x0011, CCR 0).
* Constant RMS: `duty = 1000 * (Vt / Vbatt)^2`, clamped to 1000; `Vt >= Vbatt` gives 1000.
  - at puff start (`fn_08009904` -> `fn_080097d4`): `Vbatt = PB1_raw * 0.001465` -- i.e. 2:1
    divider with **VDD assumed to be 3.0 V**, no VREFINT;
  - every 10 ms while firing (`fn_08009364` -> `fn_08009fb0`): `Vbatt = g_batt_e5 / 1e5`
    (VREFINT-corrected, below); a coil's duty is only recomputed when its sense node
    (`2 * PA3/PA4_raw * 120000/VREFINT`, 10 uV units) reads **> 2.00 V**.
* Setpoints `Vt`:

| switch | coil state | coil A (PA8) | coil B (PA9) |
|---|---|---|---|
| high (single) | -- | selected coil only: 3.45 V if `g_boost` else 3.25 V | |
| low (dual) | fresh, `g_boost` | 3.45 V | 3.00 V |
| low (dual) | fresh, no boost | 3.25 V | 3.25 V |
| low (dual) | worn (`DD_WORN`) | 3.25 V | 3.00 V |

  `fn_0800adac`: while `g_usage_t10` < 226 000 (2260 s of puffing; dual-mode puffs count x 1.67)
  `DD_WORN = 0` and `g_boost = (g_batt_e5 > 370 000)` i.e. battery > 3.70 V; from 226 000 on
  `DD_WORN = 1`. (3.45 V is the float 0x405CCCCD.)
* Cut-offs:
  - **10 s**: TIM16, `g_fire_t10 > 1000` -> state 11 (usage += 1000 or 1670);
  - **battery sag** (`fn_080016f8`, from the DMA ISR while `D8_DRAW`): with the pre-puff battery
    `g_batt_prefire_e5` (0x2000011C, trimmed mean of 4 samples taken by `fn_08009038` at puff
    start) > 3.90 V the puff stops when `g_batt_e5 <= 3.00 V`; > 3.70 V: `<= 2.90 V`; else
    `<= 2.85 V` -> heaters off, state 8;
  - **PVD** (`fn_080047d8` from `PVD_IRQHandler`): PVD level 6 (PWR CR2 PVDT = 0x60, VDD source,
    no filter, EXTI16 rising+falling); if PVDO is set while firing -> heaters off, state 10.
    Level 6 is 3.0 V in the PY32F030 datasheet table (not measured).
* Coil check (`fn_08008694`, core_b, at puff start): heater full on, samples PB1, PA3 (coil A,
  `fn_08006b90`) / PA4 (coil B, `fn_08006dac`) and VREFINT, then
  `R = Vs / ((Vb + 0.04 V - Vs) / 0.035 ohm)` with `Vb = 2*PB1*k`, `Vs = 2*PA3*k`; if `Vb + 0.04 <= Vs`
  R = 9.9. Fires only if **0.6 ohm < R < 3.2 ohm for both coils** (boundary inclusivity not
  checked), in single-coil mode too; otherwise heaters off and no state change (no error
  screen from this path). PA3/PA4 therefore sense the coil (switched)
  side through the same 2:1 divider as PB1; 0.035 ohm is the assumed switch + wiring drop.
* Usage accounting at puff end (`fn_0800ae00`): `g_last_fire_t10 = g_fire_t10`; single mode
  `g_usage_t10 += t`, `g_single_t10 += t`; dual `g_usage_t10 += (uint16)(t * 1.67)`.

## Status LEDs (TIM3) and backlight

TIM3 PSC 17, ARR 3999 (667 Hz), CH2 = PA5, CH3 = PF3, OCPolarity low (live CCER 0x0330), both
set together (`fn_08008230`). 4001 (> ARR) = fully on. `fn_0800753c` (any draw / switch move):
LEDs and backlight (TIM14, `fn_08008244`) to 4001 unless `DA_NO_LED` or backlight already >= 4000.
`g_led_mode` (0x200001C0): 3 set while charging (`fn_0800a3ac`), 4/5 -> 2 = steady on when
charge full or charger unplugged (`fn_0800a3d0`), 6 when switched off.

## ADC, battery voltage, VDD

`MX_ADC_Init` (`fn_08000a24`): ADC reset + clock, CCSR CALSEL off / CALSMP on, calibration retried
up to 100 times while CCSR bit 30 or 31 reads set; then continuous forward scan of channels
0 (PA0), 3 (PA3), 4 (PA4), 9 (PB1), 12 (VREFINT), sample time code 6, circular DMA into
`g_adc_buf` (0x2000037C). The DMA ISR copies to `g_adc_raw` (0x200002D0) and computes

    g_vdd_k   = 120000 / VREFINT_raw            (integer!)
    g_batt_e5 = 2 * PB1_raw * g_vdd_k           (battery in 10 uV units)
    batt V    = g_batt_e5 / 100000.0            (fn_08006400 -> g_batt_v, 0x20000214)

i.e. `Vbatt = 2 * 1.2 V * PB1 / VREFINT` with VREFINT taken as 1.2 V; the integer division
truncates (up to ~1.4 % low at VREFINT ~ 1500).

**No battery-percent table** in this firmware: the display uses 0..5 bars, `fn_080091ac`:
5 if V >= 3.96, 4 >= 3.84, 3 >= 3.74, 2 >= 3.62, 1 >= 3.50, else 0 (`g_batt_level` 0x200001F8).

Low battery: in idle (not charging) 0 or 1 bar blink with a 500 ms phase (`fn_0800a8ac`); puffs
are cut by the sag thresholds above (state 8). Charging (`DD_CHARGING`, set outside this
module): the bar animates every 500 ms from the current level to 5; "full" (LEDs steady,
`DA_FULL`) needs level 5 and `g_batt_v >= 4.06 V`; charger removal is debounced 6 x 500 ms.

## The live unit (VREFINT 1623, PB1 2979, switch 76): what the firmware does

* VDD = 1.2 * 4095 / 1623 = **3.03 V**. The board's regulator is 3.00 V ±5 % (user, 2026-12-17); the
  July 3.34-3.38 V rail-sweep figure was wrong.
* `g_vdd_k = 120000 / 1623 = 73` (exact 73.94); `g_batt_e5 = 2 * 2979 * 73 = 434 934` ->
  **4.35 V** (the exact ratio gives 4.41 V). The puff-start estimate `2979 * 0.001465 = 4.36 V`.
  -> 5 bars, no blinking, `g_boost = 1` (> 3.70 V), sag cut-off at 3.00 V.
* Switch 76 < 300 -> **dual-coil mode**. Start duties: A `1000*(3.45/4.36)^2 = 625`,
  B `1000*(3.00/4.36)^2 = 473` (regulation then uses 4.35 V: A 629, B 475).
* Nothing in these three numbers is an error condition for the firmware: it shows a full
  battery and would fire both coils. What would make it misbehave:
  - **PVD**: level 6 trips at 2.90 V typ falling (2.80-3.00 V) on a 3.00 V +-5 % rail, so it
    fires when the regulator drops out under load (cell sag), by design. A low-tolerance rail
    (2.85 V) with a high-threshold part could trip with no sag: heaters off within the first ms,
    state 10, every puff. Unit 1 (3.03 V) has ~130 mV margin on a typical part.
  - The coil check refuses to fire (silently, LEDs/backlight wake only) if either coil reads
    outside 0.6..3.2 ohm -- a missing/open coil blocks firing in both switch positions.
  - If PB1 2979 is not a real 4.4 V cell (e.g. the board powered at 3.0 V from the probe with
    no battery, PB1 floating/leaking), the firmware still believes the battery is full.
  - VDD 3.03 V is the regulator's nominal 3.00 V within tolerance, not a fault.

## Open questions

* What sets `DD_CHARGING` (charger sense pin) -- outside this module (`fn_080014b0`,
  `fn_08003218`, `fn_080024f0`).
* States 6 and 9 have handlers but no writer in this image (dead code or set by a path not
  found by the store scan).
* PVD level 6 thresholds (2.90 V falling / 3.00 V rising, typ) from the datasheet table, not measured on this die.
* The meaning of the 2.00 V sense gate in the regulation (likely "sample taken while the
  switch is on"); the 0.035 ohm in the coil check.

## Verification

`$PY tools/equiv.py src/fire.c -n 2000`, `$PY tools/equiv.py src/ui.c -n 2000` (random state)
and `$PY tools/modes_cov.py src/<file>.c -n 2000` (planted state, HAL/display/core stubbed and
logged, stock instruction coverage reported: 100 % for every function). The float maths calls
the stock ARMCC helpers (fmul/fdiv/dmul/ui2d/f2d/d2f/f2uiz/d2uiz) so results are bit-identical;
the two flag-returning compares are re-implemented as `armcc_fle` / `armcc_dlt` (same ordering
of NaNs as stock). Left in asm, named only: the ARMCC runtime helpers in the list and the HAL
functions `fn_0800618c` (HAL_TIM_PWM_Init) and `heater_set_duty_` (really HAL_SPI_IRQHandler).
