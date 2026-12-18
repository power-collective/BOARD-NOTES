# fire module notes (XD0011 module #1): heater, draw, cut-offs, usage, battery, charger, backlight

Ported to C: `src/fire.c` (PWM/heater gates, tick timer, backlight, LCD power-up, wake EXTI) and
`src/power.c` (ADC, battery, gauge, charger, sleep pin parking), checked against the stock asm by
`tools/equiv.py` and `tools/fire_cov.py`. The rest of the firing logic (draw poll, fire start, coil check,
regulation, firing screen, usage accounting, 10 s cut-off) lives in functions of the sys_a / sys_b / ui
modules. It was read here for these notes but **not ported**; those facts are cited by stock address
(`fw_m1.S`) and are static reading only, with no emulator check.
Names `ram_XXX` = address 0x20000XXX. Times assume an APB1 timer clock of 24 MHz (PCLK1 = HCLK/4, ×2 rule, as
measured on XD0007). This board has not been measured.

## Clocks, timers and pins

| Output | Timer | Set-up | Frequency | Meaning | Source |
|---|---|---|---|---|---|
| PB8 (AF5) | TIM8 CH1 | PWM2, OC polarity **low**, PSC 8, ARR 2660 | 48 MHz/9/2661 = **2004 Hz** | heater gate "PB8 coil", **active high**: on-fraction = CCR/2661 | `src/fire.c:173` |
| PA5 (AF3) | TIM1 CH3 | identical | **2004 Hz** | heater gate "PA5 coil", active high | `src/fire.c:159` |
| PA6 (AF2) | TIM3 CH1 | PWM2, polarity high, PSC 8, ARR 4000 (24 MHz) | **666 Hz** | backlight, active low: brightness = CCR/4001 | `src/fire.c:166` |
| — | TIM6 | PSC 0, ARR 12100, update IRQ, NVIC prio 2 | 24 MHz/12101 = **1983 Hz (504 µs)** | LPTIM_TIM6_IRQHandler | `src/fire.c:180`, `:210` |

PWM pins are AF push-pull with `GPIO_Current = 1` (`src/fire.c:239`). The init order is RCC (TIM1/TIM8 APB2, TIM3 APB1),
TIM3, TIM1, TIM8, then the pins (`src/fire.c:220`). As on XD0007, the three PWM inits leave time-base bytes
9..13 (Cap*FromCompEn) to stale stack (CTRL1 bits 11..15). On a real boot and after every wake the time-base bytes 8..15 are
the words 0x08005900 / 0x080092B4 (measured with `tools/boottrace.py`); the C writes them explicitly (`STALE_PWM_TB_W2/W3`,
`include/stale.h`, `src/fire.c:120`). The sleep park (`fnm1_08004c20`, power) never writes GPIO_Current before its first
GPIO_InitPeripheral; that word is stock stack slot 0x2000199C, the LR pushed by the last call made from a main-loop-level
function. On every measured sleep entry (100000 ticks x 6 seeds x idr-a 0x80/0x88) it was 0x08003CC7 / 0x08003CE5
(anim_fire_tick's draw, frame wrap / not) or 0x08006FE5 (charge display's `chg_enable`). The C records the stock return
address at those call sites (`STALE_PARK_MARK`, all four draws of `fnm1_08003c84` and all eight calls of `fnm1_08006eb4`)
in `g_stale_park` (C-only RAM 0x20001FF0) and the park writes it. Other main-loop-level writers of that slot (lcd_draw_home's
draws, `fnm1_0800204c` from 08007010/080070B8/08007900) were never the last before a sleep and are not marked.

Both gates are **TIM-driven**: PB8 = TIM8 CH1, PA5 = TIM1 CH3. **PB4** is not a PWM gate in this firmware. The pin
init `fnm1_08005e80` makes it an open-drain output, high. Boot and wake (`fnm1_08006ca0`, `fnm1_08006904`) then
drive it **low** right after `pwm_init`. The sleep park drives it **high** (`src/power.c:345`). So PB4 is a static
level: low while awake, high in STOP. It looks like an enable or power switch, not "COIL TV1". **PA12** is output high
at boot and on wake, and output low in sleep (`src/power.c:340`). This fits the README finding "tied to a net".

## Tick structure (LPTIM_TIM6_IRQHandler, 0x080034ec, sys_a)

* every IRQ (504 µs): `fnm1_08001608`. While no draw is handled, the battery raw `ram_038` goes into an 8-entry u16 ring at 0x20000D58.
* every 4th IRQ (**2.02 ms**): button tick `fnm1_08007618`, gauge-tick request (`ram_0da = 1`), flags `ram_01c` bits 3/4.
* every 2nd IRQ = **fast tick 1.008 ms**: draw debounce `fnm1_08003a28`, glitch window, heater-stuck watchdog,
  LCD ms counter `ram_06a`, main-loop pass request.
* every 10th fast tick = **slow tick 10.08 ms**: idle `ram_11a`++ (sat 0xFFFA). While firing (`ram_019` bit5) the
  firing time `ram_114`++. Also the 10 s cut-off, the draw-rate window, charger detect `fnm1_08003d68` and
  the click window `fnm1_08006860`.

## ADC and battery measurement (`src/power.c`)

* ADC clock HCLK/6 = 8 MHz, 1 MHz timing clock HSI/8 (`src/power.c:238`). The injected group has 4 ranks with
  120.5-cycle samples. It is software-started and auto-injected behind a continuous regular group. JENDC interrupt at
  NVIC priority 0 (`src/power.c:61`, `:144`):

  | rank | channel | pin | stored | use |
  |---|---|---|---|---|
  | 1 | ch1 | PA1 | `ram_034` | **TV1**: PB8-coil node |
  | 2 | ch2 | PA2 | `ram_036` | **TV2**: PA5-coil node |
  | 3 | ch10 | PB2 (vendor channel map) | `ram_038` | **battery /2** |
  | 4 | ch13 | VREFINT | `ram_03a` | reference, taken as 1.21 V |

* `ADC_IRQHandler` (`src/power.c:95`): `ram_11c = 121000 / vref_raw` (one LSB in 10 µV, `__aeabi_idiv`).
  `ram_120 = 2 * batt_raw * ram_11c` gives the battery in **10 µV units**, assuming a **/2 divider**. It is ratiometric to VREFINT.
  `batt_read_volts()` = `ram_120 / 100000.0` as a float (`src/power.c:246`).
* The duty calculation does **not** use the VREFINT-corrected value. `fnm1_08006100` takes **Vbat = ram_038 × 0.001465**,
  a fixed 2 × 3.0 V/4096 scale.
* Resting voltage: at every fire start `meas_sample4` (0x08005a6c) takes 4 samples of `ram_120`, 80 delay-loops
  apart, and stores their trimmed mean in `ram_044`. This happens after the charger is paused and before the heater starts.

## Battery gauge: levels 0..6 (`ram_110`)

* Cold boot (`fnm1_08005bb0`): ≥ 3.96 → 6, ≥ 3.86 → 5, ≥ 3.78 → 4, ≥ 3.72 → 3, ≥ 3.62 → 2, > 3.52 → 1, else 0.
* Hysteresis step `batt_level_step` (`src/power.c:189`), going up when V > UP and down when V < DN:

  | level | 0 | 1 | 2 | 3 | 4 | 5 | 6 |
  |---|---|---|---|---|---|---|---|
  | up at > | 3.54 | 3.64 | 3.74 | 3.80 | 3.88 | 3.98 | — |
  | down at < | — | 3.50 | 3.60 | 3.70 | 3.76 | 3.84 | 3.94 (→5), **3.50 → 0** |

  The UI copy `fnm1_08000f8c` (ui module) uses the same table. It redraws the icon on a change when PB1 is high and the
  screen is not 1–6 or 14. It sets `ram_019` bit3 (**battery empty**) at level 0 and clamps the level to 6.
* Measurement cadence `batt_measure_tick` (`src/power.c:158`) runs on the gauge tick, every 2.02 ms. State `ram_0cd`:
  state 0 counts `ram_0d0`. After **> 1100 ticks (2.2 s)** it calls `chg_disable` and moves to state 1. State 1 takes ticks 0..3:
  `batt_read_volts` → `[0x2000157C + 4·cnt]`. At tick 4: **V = (s[2] + s[3]) / 2** (MicroLIB fadd/fdiv) → `ram_12c`,
  then a level step, `chg_enable`, and back to state 0. In state 0 the UI gauge update runs.
  This runs **always**. The charger pause only does something while charging.
* Gauge tick `fnm1_08000eb8`: while firing it sets the hold flag `ram_0d4`. **1000 ticks (2.0 s) after the puff** it forces an
  immediate measurement (`ram_0d0 = 1100`, state 0). `ram_0d8` counts idle ticks up to 10000, then
  `ram_111 = ram_110`.
* `fnm1_080075f0`: `ram_142 = (ram_120 > 370000)`, i.e. **battery > 3.70 V**. This selects the higher heater targets.
* Percentage `ram_10d` (`fnm1_08005954`): > 3.96 V → 100. Above 3.46 V: (V − 3.46)/0.005, which gives 0..100.
  At or below 3.46 V it is not updated. While not charging it only goes down. While charging it only goes up,
  with a one-time down step via `ram_01d` bit1.
* Battery full `batt_full_check` (`src/power.c:295`): level 6 and V ≥ 4.12 V sets `ram_01b` bit5. The charge animation
  `fnm1_08006354` does the same at its step 6.
* Battery dead `fnm1_080036b0`: V ≤ 2.4 V sets `ram_01b` bit6, which also blocks `backlight_wake`. V ≥ 2.5 V clears it and
  redraws the main screen.

## Charger (PB0 ISET, PB1 CHRG)

* **PB1 = CHRG input, pull-up, low = charging.** It is debounced in the slow tick (`fnm1_08003d68`, only while `ram_0cd == 0`):
  3 consecutive lows set `ram_01b` bit0 (charging) and clear the draw lock `ram_019` bit1. 3 highs clear bit0.
  5 plug-ins within 1000 slow ticks (10 s) set `ram_01a` bit5 (consumer not traced).
* **PB0 = ISET, push-pull output: low = charging on, high = charging off** (`src/power.c:271`, `:283`). `ram_06c` = 1 while low.
  `chg_enable` drives it low once (`src/power.c:253`). It runs on every heater-off through `heater_all_off`
  (`src/fire.c:35`) and at the end of each paused measurement. `chg_disable` drives PB0 high only if it is low **and PB1 is low**
  (`src/power.c:262`). It runs at fire start and at the start of each paused measurement.
* PB1 is also a STOP wake source (EXTI line 1, falling edge; `ram_000 = 2`). The device never sleeps while PB1 is low.

## Draw detection: MIC on PA3

* **PA3 input with pull-down. High = drawing.** It is polled, not edge-triggered. `fnm1_08003a28` runs every fast tick (1.008 ms):
  PA3 high increments `ram_14a`, low increments `ram_14c`. Both saturate at 0xFFFA.
* `draw_poll` (`fnm1_08003a6c`, main loop):
  * PA3 high: clear `ram_14c`. If held **> 20000 ticks (20.2 s)**, set lock `ram_019` bit1. Otherwise at **≥ 2 ticks (2 ms)**:
    idle = 0. Then, unless locked or already handled (`ram_01a` bit4): set bit4, count the draw `ram_154++`, and call
    **fire_start** (`fnm1_08004e84`). After that, if firing started, the screen goes 1 → 2, or to 3 plus a backlight wake.
  * PA3 low for **≥ 2 ticks**: both counters cleared, `ram_019` bit4, `ram_01b` bit2 and `ram_01a` bit4 cleared. If firing:
    clear bit5 and call `heater_all_off`.
* Glitch filters:
  * PA3 EXTI (EXTI2_3, falling edge). When awake (`fnm1_0800371c`): if PA3 still reads low after `delay_loop(2)`,
    `ram_152++`. **≥ 30 such edges in a 121-tick (122 ms) window** set the lock (`draw_glitch_window_tick`, 0x08002440).
  * **≥ 50 fire starts (`ram_154`) in a 2000-slow-tick (20.2 s) window** set the lock (`draw_event_window_tick`, 0x0800247c).
  * The lock (`ram_019` bit1) is cleared by **charger plug-in** (`fnm1_08003d68`) and by **entering sleep** (`fnm1_08006904`).
    Releasing the draw does not clear it.
* PA0 is configured as an EXTI rising/falling input (`draw_exti_init`, an XD0007 leftover: PA0 was the draw sensor there).
  On this board PA0 is unrouted, so the leftover has no effect.

## Button PA7

* Input with pull-up, **low = pressed**. It is also a STOP wake source (EXTI line 7; `ram_000 = 3`).
  `fnm1_08007618` runs every 2.02 ms and is skipped while a charger-paused measurement runs. `ram_0e0` counts held ticks
  (sat 60000), `ram_0e2` counts released ticks. State `ram_0de`:
  0 → 1 at > 1 tick (idle = 0). 1 → 2 at > 2 ticks: a click, `ram_0f0++`, opens the click window `ram_0f2`.
  **> 500 ticks (1.0 s) → 3. > 5000 ticks (10 s) → 4.** On release (> 2 ticks) states 1..4 → 0.
* `fnm1_08006860` (slow tick) closes the click window after 50 slow ticks (504 ms). **5 clicks** → `fnm1_08003f38` → screen 5
  from screens 0/3/8/9/10/14. One click on screen 4 → screen 6.
* `fnm1_08007900` (lcd module): **one click on screen 0 or 14 toggles the coil mode `ram_140`** (single ↔ dual) and redraws
  the mode icon. **A 1 s hold on screen 0 toggles the brightness setting `ram_0dc`** (dim ↔ full), then screen 13.

## Fire start and coil check (`fnm1_08004e84`, `fnm1_08003750`, `fnm1_080038bc`)

1. If the battery is empty (`ram_019` bit3, level 0), only the backlight wakes. **No firing.**
2. Otherwise: `ram_019` bit4, `ram_0d0 = 0`, stuck-watchdog count `ram_05e = 0`, `chg_disable`, resting-voltage sample.
3. **Coil check, both coils in both modes.** Each check puts its gate at 100 % (CCR 2661), waits `delay_loop(500)`, then
   takes 4 samples of (battery raw, TV raw, LSB) 110 loops apart, uses trimmed means (min and max dropped), waits 200 loops
   and turns the gate off (`heater_off_quiet` / `heater_pa5_off_quiet`, no charger hook).
   Vb = batt·2·LSB/1e5, Vt = TV·2·LSB/1e5, **R = 0.025 · Vt / (Vb − Vt)**: a 25 mΩ sense element between the battery
   and the coil node. If Vt ≥ Vb, R = **9.9** (open).
   Results go to `ram_100` (PB8 coil) and `ram_104` (PA5 coil) as floats.
4. **Limits: R ≤ 0.6 Ω = short, R ≥ 3.2 Ω = open, for either coil.** On a fault: `heater_all_off`, backlight wake, no firing.
   No error state is set here.
5. Otherwise: **heater_apply_power** (`src/fire.c:77`). `ram_118 = ram_114 = 0`. In dual mode `ram_01d` bit1 is set.
   `ram_01b` bits 1 and 3 are cleared. **`ram_019` bit5 (heater on)** is set.

## Heater control

* **Gate ↔ coil ↔ sense:** **PB8 (TIM8 CH1) ↔ TV1 (PA1)** and **PA5 (TIM1 CH3) ↔ TV2 (PA2)**. The pairing comes from the coil
  check (`fnm1_08003750` drives TIM8 and reads `ram_034`; `fnm1_080038bc` drives TIM1 and reads `ram_036`) and from the
  regulation.
* **Modes (`ram_140`):** 0 = single coil, ≠0 = dual (both gates). Boot sets dual (`fnm1_08006ca0`). A click toggles it.
  In single mode `ram_141` selects the coil (0 = PB8, else PA5). **`fnm1_080061a8` swaps the coil** once `ram_148` > 800
  usage ticks (about 8 s of firing), only when idle (screen not 2/3, not firing). Dual mode keeps `ram_148 = 0`.
* **Setpoints** (`heater_apply_power`, `src/fire.c:77`), as "equivalent DC volts":

  | | Vbat ≤ 3.70 V (`ram_142 = 0`) | Vbat > 3.70 V |
  |---|---|---|
  | single, PB8 or PA5 | 3.3 V | 3.5 V |
  | dual: PB8 / PA5 | 3.3 V / 3.3 V | **3.0 V / 3.5 V** |

* **Power formula** (`fnm1_08006100`): Vbat = ADC_ch10 × 0.001465.
  **duty = 2661 × k**, where k = 1 if Vbat < target, else **k = 1.04 · (target/Vbat)²**. The result is truncated to u16 and
  clamped to 2661. This is constant power: P ≈ 1.04·target²/R. Examples for 3.3 V: 4.2 V → 64.2 %, 3.9 V → 74.5 %,
  3.7 V → 82.7 %. For 3.5 V at 4.0 V → 79.6 %.
* Duties are stored in `ram_144` (PB8) and `ram_146` (PA5) and applied with `heater_pb8_set_duty` / `heater_pa5_set_duty`
  (`src/fire.c:44`, `:51`), which also clear `ram_118`.
* **Regulation during firing** (`fnm1_08005d8c`, called from the firing screen `fnm1_08007770` on each UI tick):
  for each active coil, if TV·2·LSB (10 µV) > **200000 (2.0 V)**, re-apply that coil's duty from the present battery
  ADC. The pre-fire screen (`ui_state_prefire`) re-applies power on its tick while firing.
* All heater-off paths: `heater_all_off` (`src/fire.c:35`): both CCRs 0, `chg_enable`, `ram_118 = 0`.

## Cut-offs

| Cut-off | Condition | Action | Where |
|---|---|---|---|
| release | PA3 low ≥ 2 fast ticks | heaters off, flags clear | `fnm1_08003a6c` |
| release (firing screen) | PA3 low or bit5 clear | heaters off, `ram_0d0 = 2990` (measure soon), puff accounted, screen 14 | `fnm1_08007770` |
| **max puff** | `ram_114` > **1000 slow ticks = 10.08 s** | shown time 1000, usage += 1000 (single) / **1670** (dual), `ram_148 += 1000` (single), screen **11** | TIM6 ISR 0x080035c2 |
| **under-load battery** | while a draw is handled: `ram_120` ≤ limit | `heater_all_off`, bit5 clear, screen 3 → **8** | `ADC_IRQHandler`, `src/power.c:95` |
| long draw | PA3 held > 20000 fast ticks (20.2 s) | lock bit1 (no new fire) | `fnm1_08003a6c` |
| sensor glitch | ≥ 30 PA3 edges / 122 ms | lock | `draw_glitch_window_tick` |
| puff rate | ≥ 50 fire starts / 20.2 s | lock | `draw_event_window_tick` |
| coil short / open | R ≤ 0.6 Ω or ≥ 3.2 Ω (either coil) | no fire | `fnm1_08004e84` |
| battery empty | level 0 (< 3.50 V by the gauge) | no fire, wake only | `fnm1_08004e84` |
| heater stuck | not drawing, TV1 or TV2 raw > **1000** on > **30** fast ticks (cumulative, reset at fire start) | **NVIC_SystemReset** | `fnm1_080023f4` |

Under-load limits (`src/power.c:111`, as the 10 µV value), chosen by the resting voltage `ram_044`:

| resting | single coil | dual coil |
|---|---|---|
| > 3.90 V | 3.10 V | 3.15 V |
| > 3.70 V | 3.00 V | 2.90 V |
| else | 2.90 V | 2.85 V |

## Usage counter (settles the COUNTER_NOTES questions)

* The live counter is **`ram_134`** (u32, the record at SPI NOR 0x3FF000, little-endian + 0xBB tag). **It accumulates
  heater-on time in slow ticks of 10.08 ms**, i.e. roughly **centiseconds of firing**:
  * The firing time `ram_114` is cleared at fire start and incremented by the slow tick while `ram_019` bit5 is set
    (TIM6 ISR 0x080035ce). At puff end `ram_116 = ram_114` (firing screen 0x0800780c).
  * **single coil:** `ram_134 += ram_116` and **`ram_148 += ram_116`** (0x0800781e–0x08007832).
  * **dual coil:** `ram_134 += (u16)(ram_116 × 1.67)` (0x08007836–0x08007858). The time is weighted ×1.67 because two coils draw
    more liquid. The `+8` accumulator is not touched.
  * the 10 s cut-off adds exactly 1000 (single, also to `ram_148`) or 1670 (dual) (0x080035fa–0x08003628).
* **Unit:** 1 count = 1 slow tick = 12101 × 20 / 24 MHz = **10.08 ms** of single-coil-equivalent heater-on time.
  Module #1's 366 901 ≈ **3 700 s = 61.7 min**, module #2's 365 518 ≈ 61.4 min. The 0.1 s hypothesis is wrong by ×10. The
  "milliseconds" guess was off only by the 10.08 factor.
* **The `+8` accumulator is `ram_148`** (u16, 0x20000140 + 8): **the per-coil usage subtotal for single-coil
  alternation**. `fnm1_080061a8` swaps `ram_141` and clears it once it exceeds **800** (8.1 s). In dual mode it is held at 0.
  It is RAM only, not in the record.
* **Juice gauge** (`fnm1_08001664`): index = 6 − usage/60000 (one step per 60000 counts = 10.1 min). It is **0 (empty) at
  ≥ 340000 (57.1 min)**. Both dumped modules are past empty, which fits spent disposables. At index ≤ 1 the juice icon blinks
  (`fnm1_0800417c`).
* **Is it a fire lockout?** No lockout reads `ram_134`. It drives the juice icon and the record write only
  (`fnm1_0800417c` rewrites 0x3FF000 whenever `ram_134` changed or the index dropped). It does not gate firing.

## Backlight (PA6, TIM3 CH1)

* Brightness setting `ram_0dc`: boot = 1 (full), toggled by the 1 s button hold.
  `backlight_wake` (`src/fire.c:342`): unless the battery is dead (`ram_01b` bit6): dim → level 60, CCR **1200 (30 %)**;
  full → level 100, CCR **4001 (100 %)**. It sets the on-flag `ram_01c` bit6.
* **Idle dim** (`src/fire.c:297`, main loop): when not in a charger pause, on screen 0/4, either not charging or charged full,
  and with the on-flag set:
  for idle `ram_11a` > 299 slow ticks (**3.0 s**), x = min(100, (idle − 299)/2), level = 100 − x, duty = 1200 − 12x
  (dim) or 4000 − 40x (full). It only ever lowers `ram_063`. **Duty 0 at idle 499 (5.0 s)** clears the on-flag.
  In dim mode nothing changes until x > 40 (idle ≈ 381), because the wake level is 60. The duty then steps from 1200 to about 700.
* `backlight_off` (`src/fire.c:332`): flag clear, level 0, CCR 0.

## Sleep and wake (`fnm1_08006ca0` main loop, `fnm1_08006904`)

* Sleep when not in a charger pause, idle > **500 slow ticks (5.04 s)**, PB1 high (not charging), backlight level `ram_062`
  = 0 (the stock name `heater_is_busy` is the XD0007 name; here it reads the backlight level), and screen 0 or 4.
* Sleep entry clears the draw lock, turns the backlight off, then **parks the pins** (`sleep_pins_park`, `src/power.c:391`):
  ADC and TIM6 reset, LCD SPI and NOR shut down, every pin to a low-power level (PB4 high, PA6 open-drain high, both gates
  low with pull-down, SWD floating). It then enables the wake EXTIs (`fnm1_08002224`) and enters STOP.
* Wake sources: **PA3 MIC** (`ram_000 = 1`), **PB1 CHRG** (= 2), **PA7 button** (= 3). After STOP: clock, then
  `wake_exti_disable` (`src/fire.c:263`: lines 1/3/7 and NVIC 6/7/8 off), then re-init. If PA3 is still high it runs an
  inline copy of fire start.

## LCD power-up sequence (`lcd_power_step`, `src/fire.c:373`)

State `ram_069`, ms counter `ram_06a` (ui_ms_counter_tick, fast tick):
0 RST (PB6) high → 1, wait > 5 → 2, RST low → 3, wait ≥ 20 → 4, RST high → 5, wait ≥ 5 → 6, CS (PA15) low + SLPOUT (0x11) → 7,
wait > 50 → 9 (state 8 unused), panel init + MADCTL (0x36: data 0x80 for panel `ram_0f6` 0/1, none for 2, `fnm1_08003c68` else) +
DISPON (0x29) → 10, wait > 10 → 11, clear 128×160 black → 12, wait > 10 → redraw (screen 1 woken by MIC) / backlight
wake (screens 1–3), idle = 0 → **13 = ready** (`lcd_is_ready`).

## State machines (summary)

| Variable | States | Where |
|---|---|---|
| `ram_069` LCD power | 0..13 (above) | `src/fire.c:373` |
| `ram_0cd` battery measure | 0 counting / 1 charger paused (4 samples) | `src/power.c:158` |
| `ram_0d4` post-puff hold | 0 / 1 (1000 ticks) | `fnm1_08000eb8` |
| `ram_110` gauge level | 0..6 hysteresis | `src/power.c:189` |
| `ram_0de` button | 0 idle, 1 pressed, 2 click, 3 ≥ 1 s, 4 ≥ 10 s | `fnm1_08007618` |
| `ram_019` bits | 1 lock, 3 battery empty, 4 draw handled, 5 heater on, 6 puff done | various |
| `ram_140/141` | coil mode / single-mode coil | `fnm1_08007900`, `fnm1_080061a8` |

## RAM used by src/fire.c and src/power.c

`ram_000` wake source; `ram_006` UI screen; `ram_019`/`01b`/`01c` flags; `ram_034..03a` ADC results;
`ram_044` resting battery; `ram_060` last PWM ARR; `ram_062/063` backlight level / minimum; `ram_069/06a` LCD power-up;
`ram_06c` ISET-low flag; `ram_0cd/0d0` measure state/count; `ram_0dc` brightness; `ram_0f6` panel type;
`ram_10a` TIM3 CCR1 copy; `ram_110` level; `ram_118` shown puff time; `ram_11a` idle; `ram_11c` LSB (10 µV);
`ram_120` battery (10 µV); `ram_12c` battery V (float); `ram_130` CCR copy; `ram_140/141/142` coil mode / coil /
Vbat > 3.7 V; `ram_144/146` duties; 0x2000157C..0x200015B3 paused-measurement samples (float).

## Uncertain

* **Battery ADC pin.** ch10 is PB2 in the vendor channel map. `fnm1_08005e80` first sets PB2 analog, then **input with
  pull-up**, which matches the live snapshot ("PB2 IN, PU"). A pull-up on the divider node would bias the reading. So either
  this die's ch10 is not PB2, or the pull-up is tolerated. The /2 divider is the firmware's assumption, not a measurement.
* The 24 MHz APB1 timer clock (all slow/fast tick times) comes from XD0007. If APB1 timers ran at 12 MHz here, every tick time
  doubles (usage unit 20.2 ms).
* What PB4 and PA12 switch. The firmware only shows the levels listed above.
* The consumers of `ram_01a` bit5 (5 plug-ins in 10 s) and of button state 4 (10 s hold) were not traced.
* `delay_loop` units (coil-check pulse length) were not timed.
