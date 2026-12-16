# fire module notes: PWM outputs, tick timer, draw/fire, heater regulation, LED/backlight

> **Checked against `../../XD0007_BOARD.md` (2026-12-16):** the times in this note already use the 24 MHz TIM6
> clock (504 µs ISR, 1.008 ms fast tick, 11.09 ms slow tick), so no ×2 correction applies here. **PB2** is the
> charger-status input, **low = charging** (open-drain ~CHRG with pull-up, [decomp/src/power.c:16](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/power.c#L16)), not a
> "charger present = high" line; the PB2 remark under "Differences" has been corrected. The `src/fire.c` header
> comment still says "high = USB/charger present"; `XD0007_BOARD.md` wins.

All from the static code (src/fire.c, checked against the stock asm by tools/equiv.py and tools/fire_cov.py).
Clocks: SYSCLK = HCLK = 48 MHz (HSI 8 MHz x 6). PCLK2 = 48 MHz. PCLK1 starts at HCLK/2, and the tick init
(fn_08004c54) sets it to HCLK/4 = 12 MHz, so the APB1 timer clock is 24 MHz (x2 rule, as on STM32; the
rates below for TIM3/TIM6 assume this).

## Timers and pins

| Output | Timer | Setup | Frequency | Polarity / meaning |
|---|---|---|---|---|
| PA5 (AF3) | TIM1 CH3 | PWM2, OC high, PSC 8, ARR 4000 | 48 MHz/9/4001 = **1333 Hz** | pin high while CNT >= CCR. CCR 0 = always high, CCR 4001 = always low. Firmware treats 0 = off and 4001 = full on, so the load is **active low** (on-fraction = CCR/4001) |
| PA6 (AF2) | TIM3 CH1 | the same | 24 MHz/9/4001 = **666 Hz** | backlight, active low: brightness = CCR/4001. 4001 = 100 %, 0 = off |
| PB8 (AF5) | TIM8 CH1 | PWM2, OC **low**, PSC 8, ARR 10660 | 48 MHz/9/10661 = **500.3 Hz** | pin **high** while CNT < CCR: heater gate is **active high**. Duty = CCR/10661 (0 = off, 10661 = 100 %) |
| (none) | TIM6 | PSC 0, ARR 12100, update IRQ, NVIC prio 2 | 24 MHz/12101 = **1983 Hz** (504 us) | LPTIM_TIM6_IRQHandler |

Pins are AF push-pull with GPIO_DC_LOW (low drive current). Init order (fn_08003858): RCC (TIM1/TIM8 on APB2, TIM3 on
APB1), TIM3, TIM1, TIM8, then the pins. The three PWM inits leave the time-base struct's CapCh1/2/3FromCompEn,
CapEtrClrFromCompEn and CapEtrSelFromTscEn bytes uninitialised, so TIM_InitTimeBase sets CTRL1 bits 11..15 from stale
stack. That is harmless: those bits only route capture inputs and OCREF clear, which these outputs do not use.

**Tick structure (TIM6 IRQ):** every IRQ (504 us): battery ring sample. Every 2nd IRQ = **fast tick 1.008 ms**:
draw debounce, LED fade tick, heater-stuck watchdog, and it requests one main-loop pass of fire_draw_poll
(via 0x20000010). Every 11th fast tick = **slow tick 11.09 ms**: idle counter ram_142++, firing timer ram_13c++,
animation counter ram_029++, 10 s cutoff.

## Draw -> fire -> stop

* **Draw sensor PA0: high = drawing.** It is polled, not edge-driven: draw_debounce_tick counts fast ticks high
  (ram_164) or low (ram_166). Both counters saturate at 0xFFFA.
* fire_draw_poll (main loop, once per fast tick): held **>= 2 ticks (~2 ms)** clears the release counter and the idle
  timer, then (once per draw, flag 0x80 bit4) does puff counter ram_16e++ and runs **fire_start**.
* **fire_start** (fn_08004830):
  1. If the battery is empty (0x7F bit3, set by fn_08002ad8 when level ram_138 == 0), only the backlight wakes. No firing.
  2. Coil check fn_0800329c: PB8 at 100 % for about 1 ms. The delay loop fn_08005f00 runs 500 + 3x110 + 200 iterations
     of ~25 instructions each. During the pulse it takes 4 samples each of battery ADC A (PA1), coil-node ADC B (PB0)
     and the LSB value C, and averages the middle two of each (the min and max are dropped).
     Va = A*2*C/1e5 V, Vb = B*2*C/1e5 V, **R = 0.028 * Vb / (Va - Vb)** (a 28 mOhm series element between the
     battery node and the coil node). If Va <= Vb the result is **9.9** (= open).
  3. **Short: R <= 0.6 ohm. Open: R >= 3.0 ohm.** Either way the heater goes off and the backlight wakes. No error state is
     set here (the UI shows it elsewhere).
  4. LED solid on (only if PB2 is low), duty computed, heater on, ram_13c / ram_140 cleared, 0x7F bit5 (firing) set.
     UI state: 1->2, 4->3, 2 stays, anything else -> 3 + backlight wake.
* **Power regulation** (fn_08004474 / 5708 / 5800 / 5bfc, float/double as stock):
  Vbat = ADC_PA1 * **0.001465** V. That is a fixed 2 x 3.0 V / 4096 scale and does **not** use the Vrefint-corrected LSB.
  duty = 10661 * k, where **k = 1 if Vbat < 3.4 V, else 1.011 * (3.4 / Vbat)^2**, clamped to 10661.
  So the heater gets constant power, equal to **3.42 V DC** across the coil (P = 11.69 V^2 / R).
  Examples: 4.2 V -> 66.3 %, 3.9 V -> 76.8 %, 3.7 V -> 85.4 %, <= 3.42 V -> 100 %.
  ram_009 = (Vbat > 4.0 V) is computed, but both branches use the same 3.4 V target (a dead variant switch).
* **During firing** (UI state 3 = fn_08006bfc, each UI tick): the shown time ram_140 = ram_13c. Next animation frame.
  Coil-node volts x 1e5 go to ram_14c. If that is **> 200000 (2.0 V)**, the duty is recomputed from the present
  battery ADC. With 0x81 bit2 (firing started from UI state 2) it uses fn_08005800 plus backlight wake / LED solid.
* **Stop:**
  * release: PA0 low **>= 2 ticks**. Flags clear, heater off.
  * the firing screen sees PA0 low or firing cleared: heater off, screen-timeout reload (fn_08005da4), LED breathe
    (only if PB2 is low), 0x7F bit6, UI state 10.
  * **max puff: ram_13c > 905 slow ticks = 10.04 s** (LPTIM_TIM6_IRQHandler). Shown time = 1000, usage += 1000,
    LED breathe, UI state 8 (whose handler switches the heater off).
  * **draw held > 20000 fast ticks = 20.2 s (g1: 15000 = 15.1 s)**: sets lockout flag 0x7F bit1 (no new firing).
    The heater has already stopped at 10 s. fire_draw_poll does not clear bit1 on release (it is cleared elsewhere).
  * low battery during firing: ADC_IRQHandler compares Vbat x 1e5 against limits that depend on ram_040, then heater
    off and UI state 5 (outside this module).
* **Usage accounting:** puff time ram_13e = ram_13c * 1.1 (slow ticks -> **1/100 s**, 1.1 x 11.09 ms ~ 10 ms per
  count), added to the **total ram_158 (u32, centiseconds)**. Draw count ram_16e.
* **Heater-stuck watchdog** (fn_0800238c, fast tick): when no draw is being handled, each tick with the coil-node ADC
  **> 1000** raw (about 0.8 V at PB0 = 1.6 V at the coil node, with a 3.3 V reference) adds 1 to ram_05a. The count never decays and is reset only at fire start.
  **More than 30** such ticks -> NVIC_SystemReset.
* Heater-off paths also run fn_080037c0 (once: re-configure PC14, the charger control). fire_start calls fn_080017ac
  (the reverse, only when PB2 is low). The coil measurement ends with fn_08005ec4, which does not run that hook.

## LED (PA5) and backlight (PA6)

* Backlight level ram_05e (0..100 %). **Idle dimming** (fn_0800172c, main loop): idle = slow ticks since the last draw.
  At idle > 299 (**3.3 s**) the level is 100 - (idle-299)/2 and reaches **0 at idle 499 (5.5 s)**. TIM3 CCR1 and TIM1
  CCR3 both get 4000 - 40*(100 - level). The level only ever goes down until the next wake.
* backlight_wake: if level < 100 % and 0x81 bit6 is clear: level 100 %, CCR1 4001, LED wake (state 0 -> 1).
* **LED state machine** ram_124 (fast tick, 1.008 ms): 1 -> full on (state 2). State 2 holds until idle dimming drives
  ram_154 to 0 (-> off). 3 -> **breathing**: ramp up 0..4000 in 200 steps every 10 ticks (**2.0 s**), ramp down every
  3 ticks (**0.6 s**), repeat. 6 -> off. Fire start forces breathing -> solid. Puff end and the 10 s cutoff move solid ->
  breathing. Both happen only while PB2 is low.

## Other

* Firing animation: 16 full-screen 80x160 RGB565 frames in SPI flash from **0x033D00, stride 0x6400**. The next frame
  is drawn once ram_029 > 4 (g1 > 8) slow ticks. Frame 0 is shown twice per loop (wrap quirk).
* Battery ring: while no draw is handled, every TIM6 IRQ stores ADC_PA1 into u16[8] at 0x20000172. When the index
  passes 7 it restarts at 0.
* UI states (ram_008, table 0x08006de8): 2 = fn_08006d34 pre-fire screen, 3 = fn_08006bfc firing screen,
  8 = cutoff, 10 = post-puff screen. A screen step result ram_077 == 13 moves state 2 -> 3 and sets 0x81 bit2.

## Differences from the n32g031-tools docs

* PB8 heater gate is **active high**: 0 = off. TIM8 uses PWM2 with low OC polarity, which is PWM1 active-high.
* PA5 "indicator LED" is driven **active low** like the backlight: 0 = off, 4001 = full. It is dimmed together with the
  backlight and also breathes.
* PA0 is polled at 1 kHz with a 2-tick debounce. EXTI0 is not the firing trigger.
* PB2: firmware only changes the LED on puff start/end, and only moves the charger pin at fire start, when PB2 is
  **low** ([decomp/src/fire.c:660](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/fire.c#L660)). PB2 is the charger status, low = charging (see `../../XD0007_BOARD.md`), so these LED and
  charger-pin actions happen only while charging.
* "PA6 near-100 % duty" = CCR 4001 = backlight fully on (pin low all the time).

## Variants

* g1: draw lockout at 15000 fast ticks (15.1 s) instead of 20000 (20.2 s). The animation advances after > 8 instead of
  > 4 slow ticks (fn_080047c0 and fn_08006038).
* w: no difference in this module.
