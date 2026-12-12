# modes module: operating modes, firing, battery, charger, config page

Source: `src/modes.c`, `src/fire.c` (equivalence-tested against stock), headers
`include/modes.h`, `include/fire.h`. Addresses are stock (this image). "ms" = TIM16 1 ms ticks.

## What the product probably is

A rechargeable **dual-coil disposable vape** with a **3-position slide switch** and an RGB LED
display (PLS916H, 27-LED colour fill helper `fn_08001494`, % digits/bars):

- switch OFF: no firing, OFF screen, STOP after 3 s; puffs are counted as taps (unlock combo);
- switch HIGH (PA2 > 1000, live 4095): **single coil**, coils A and B alternate in runs of
  5 puffs (wear levelling), ~3.5 V RMS;
- switch LOW (PA2 < 300): **both coils** ("boost"), puff time is credited x1.8 against the
  liquid estimate.

Battery is a **LiHV** cell (ladder up to 4.28/4.34 V, live 4377 mV). Liquid remaining is
estimated from total heating time (empty after 2 380 s). The dumped unit has
`g_usage_ms = 4 034 521` (config page and RAM agree) -> the firmware considers it **empty**: every
puff now ends in the NT_EMPTY screen.

## Pins

| pin | role | evidence |
|---|---|---|
| PA5 | **puff / airflow switch**, high while drawing (input) | read in idle (fire start), fire (end), notify (skip), TIM16 counts high-time; live low |
| PA2 (ADC ch2, slot 3) | **3-way slide switch** divider | `switch_adc_avg` -> `switch_poll` bands 300 / 1000; live 4095 = HIGH, `g_sw_pos` = 1 |
| PA7 (ADC ch7, slot 1) | **coil A output node** (PB0 / TIM3_CH3 gate) | coil check + in-fire short detector, ~1085 counts at rest |
| PA6 (ADC ch6, slot 2) | **coil B output node** (PB1 / TIM3_CH4 gate) | same, ~1029 at rest |
| ADC ch12 VREFINT (slot 0) | supply = battery voltage | `vdd_mv` = 4914000 / raw; live 1124 -> 4372 mV |
| PB0 TIM3_CH3 | coil A gate, **active low** | CCR3 = 500 - 5*pct, polarity high: 100 % -> CCR 0 -> pin low |
| PB1 TIM3_CH4 | coil B gate, **active low** | CCR4 = 5*pct, polarity low: 100 % -> pin low |
| PF3, PF0 | charger inputs, **low = charging** (either) | `charger_poll`; live PF0 = 0, PF3 = 1 and RAM shows the charging path running |
| PA0, PF1 | driven high (push-pull) when the charger is unplugged, floating inputs while plugged | `fn_08001134` / `fn_08001cdc`; purpose unknown (LED-driver / charger enable?) |

## TIM3 heater PWM (`fn_080068b8`)

PSC 37, ARR 499: 48 MHz / 38 / 500 = **2.53 kHz**. CH3 PWM1 polarity high, initial CCR 500;
CH4 PWM1 polarity low (OCNPolarity low too), initial CCR 0; both started -> both gates high
(off). `heaters_off` (`fn_08005a98`): CCR3 = 500, CCR4 = 0, CNT = 499 (restart period).
Duty helpers clamp at 100 % (signed compare).

## Firing (`fn_080050f0`, mode 1)

Constant **RMS voltage** regulation: `fn_08000b3c(target, batt)` = 107 * target^2 / batt^2 %
(100 % when batt <= target), recomputed when `g_mode_ms % 5 == 1` (every 5 ms) from the 8 ms
battery mean `g_batt_mv`.

| switch | battery | coil A | coil B |
|---|---|---|---|
| LOW (dual) | < 3150 mV | 3000 | 3000 |
| LOW | 3150..3349 | 3050 | 3050 |
| LOW | 3350..3649, sag since puff start > 500 mV | 3500 on the selected coil only | |
| LOW | 3350..3649, sag <= 500 | 3200 | 3200 |
| LOW | >= 3650 | **2950** | 3450 (3300 once usage >= 1 300 000 ms) |
| HIGH (single) | any | 3500 (3300 aged) on the selected coil, other 0 | |
| LOW, ticks with ms%5 != 1 | < 3100 | 3000 | 3000 |

(`fire_single` picks coil B when `g_ev` bit 6 is set.) Coil selection at puff start (HIGH and LOW):
A is used until it has 5 more puffs than B, then B until the counts are equal again.

Puff ends (checked every ms after the duty update, UI calls `fn_08001890`, `ui_dispatch`):
1. `g_fault` bit0 (short, set by the ADC callbacks) -> save, notify;
2. `g_mode_ms > 9000` -> save, NT_CUTOFF, notify (**9 s cutoff**);
3. `lowv_guard`: battery < 3150 mV for 9 consecutive ms -> NT_LOWBAT, save, notify;
4. PA5 low -> save; if displayed % == 0 add the puff to `g_flat_fire_ms`; liquid % =
   `fn_08001670(usage)`; <= 5 % -> NT_EMPTY notify, else idle with the post-puff screen timeline.
"save" = heaters off, DMA IRQ 9 off, weight the time (`fn_08006cb8`: dual x460/256, single x1),
`g_usage_ms += t`, `cfg_save(g_usage_ms)` (**flash page written after every puff**),
`g_drain_acc += t`.

### Short / open detection

- **Pre-fire** (`fn_08005c74`): clears the low byte of `g_fault`; low battery if
  `g_batt_mv < 3550`, or displayed % == 0 and (`g_batt_mv < 3650` or `g_flat_fire_ms >= 60000`)
  -> NT_LOWBAT. Else **coil check** (`fn_08000730`): both gates 100 % for `delay_loop(50)`, read the
  trimmed mean ((sum - max - min) / 2 of the 4 rounds) of PA7 and PA6, gates off. Result:
  0 if the short flag is already set or either node < 3700 counts; 9999 if either node > 4080
  (= open, nothing loaded); else 800. 800 passes (300..2200), 9999 -> NT_OPEN, 0 -> NT_SHORT.
- **In-fire** (`HAL_ADC_ConvHalfCpltCallback`, DMA half transfer, IRQ enabled only while
  firing): a node reading strictly between 400 and 3700 counts in 3 of the 4 rounds -> heaters
  off + NT_SHORT. (While driven, a healthy coil node sits near a rail; mid-scale means the FET
  is fighting a short / sagging.)
- **VDD sag watchdog** (`HAL_ADC_LevelOutOfWindowCallback`): ADC AWD on VREFINT, high threshold
  4915200 / (g_batt_mv - 900) -> trips when VDD falls ~900 mV below the battery reading at init
  -> heaters off + NT_SHORT. Armed only if 3500 < g_batt_mv < 4500 at `adc_init`; `g_batt_mv` is
  0 at power-on, so it is armed from the first wake from STOP on (board_init runs again there).

## Idle (`fn_08005ed0`, mode 0, one step per ms)

1. `g_mode_ms++` (wraps 60000 -> 20000).
2. Switch OFF: `tap_detect`. `g_tap_combo` expires once `g_idle_ms >= 3000`.
3. `switch_poll` (below).
4. Switch-change event: switch to LOW -> home screen; to HIGH with the tap combo pending ->
   **notify mode** (combo screen, then the switch is forced OFF); to HIGH otherwise -> home screen.
5. **Puff start**: PA5 high, switch not OFF, not charging, not waiting for release, PA5 high
   > 50 ms (`g_puff_hi_ms`, counted by TIM16) -> home screen, LEDs off, latch battery mV,
   `prefire_check`; pass -> liquid %, enable DMA IRQ 9, mode FIRE; fail -> mode NOTIFY.
   PA5 low clears FL_WAIT_RELEASE.
6. Post-puff screen timeline (FL_SCREEN_TL, not charging): <= 2100 ms `fn_08001890`
   (skipped if `ram_017e` == 1), <= 4000 `fn_08001998`, <= 5100 `fn_0800190c`, then UI state 6 and
   15 s awake. In OFF: UI state 4.
7. Displayed battery % (`g_batt_pct`) never jumps: at ms 1 after a puff it drops 1 % per
   `g_drain_step` fired ms; while charging it rises 1 % per `g_charge_step` charging ms (charger
   poll adds 10 ms per 20 ms poll), max 100. Every 1000 ms both steps are chosen from
   displayed - measured % (`fn_08000878(g_batt_mv)`):

   | displayed vs measured | drain step (fired ms / %) | charge step (ms / %) |
   |---|---|---|
   | displayed >= measured + 20 | 1900 | 57000 |
   | >= +10 | 2600 | 39000 |
   | >= +5 | 3300 | 27000 |
   | measured >= displayed + 20 | 11000 | 8000 |
   | >= +10 | 7400 | 11000 |
   | >= +5 | 6500 | 16000 |
   | within 5 | 4800 | 19000 |
   (boot defaults 7000 / 36000; live 4800 / 19000.)
8. Not charging: draw the OFF screen once (switch OFF, `fn_08005ab8(0xFF)`) or the home
   animation `fn_08001818`; charging: `fn_0800131c` unless UI state 4.
9. `ui_dispatch(g_ui_state)`.
10. **Sleep**: `g_idle_ms > 20000`, or > 3000 with the switch OFF -> `fn_0800660c` (STOP);
    after wake: optional 10-sample battery re-read, EV_WOKE, LED driver re-init, LEDs off.
    `g_idle_ms` is cleared by TIM16 while PA5 is high and by the charger poll while charging.

### Taps with the switch OFF (`fn_08005d58`)

A PA5 press > 5 ms after PA5 has been low > 20 ms counts one tap (first tap opens the window,
TIM16 counts `g_tap_gap_ms`). On release: gap 301..1499 ms with >= 3 taps -> `g_tap_combo = 1`;
gap > 2000 ms -> count reset. Combo + moving the switch to HIGH within 3 s -> 5 s combo screen
(notify, EV_SW_CHANGED), after which `g_sw_pos` is forced to OFF (the switch must be cycled).
Probably a child-lock / unlock gesture.

## Switch (`fn_08000ddc`, PA2)

4-sample mean `sw` (12-bit). Position changes need **> 50 consecutive** out-of-band reads (51+ ms;
`g_sw_debounce`):
- OFF -> LOW if sw < 300, -> HIGH if sw > 1000 (LEDs off, UI state 1, 15 s awake);
- HIGH -> LOW if sw < 300, -> OFF if 300 <= sw < 1000 (UI state 4, sleep timer 0);
- LOW -> OFF if 300 < sw < 1000, -> HIGH if sw >= 1000.
Each change sets EV_SW_CHANGED | bit 4. A pending "charge done" screen (SYS bit5) is dropped
(`ram_015c` = 0x900B0). A second coarse zone (`g_sw_zone`: < 200 -> 1, 201..999 -> 3, else 2)
change clears SYS bit5 / `ram_0172` / FL_CHG_LATCH and, once after the boot splash
(SYS bit4), re-reads the battery %.

## Notify (`fn_08001d6c`, mode 2)

Priority order and durations (ms since entry; screens toggle at ms%1000 == 1 / 500):

| reason | duration | exit |
|---|---|---|
| NT_CUTOFF (bit5) 9 s puff | 3000 | idle, 10 s awake, wait release |
| NT_OPEN (bit1) | 3000 | same |
| NT_SHORT (bit0) | 8000 | same |
| NT_LOWBAT (bit2) | 5000 | same + displayed % forced to 0, no screen timeline |
| NT_EMPTY (bit4) | 5000 or PA5 pressed | idle, 10 s awake, no wait-release |
| EV_SW_CHANGED (tap combo) | 5000 | idle, sleep timer 0, wait release, **switch forced OFF** |
| NT_BOOT (bit3, app_main) | 1500 (battery % re-read from 1000 ms) | idle, 20 s awake; sets SYS bits 2 and 4 (re-read on next wake / switch zone change); >4200 mV shows >= 90 % |
| none | 0 | idle immediately |

## Battery

- `vdd_mv`: 4914000 / mean(VREFINT); mean > 4095 returns the old `g_batt_mv`; raw 0 -> 0xFFFFFFFF.
  app_main samples it every ms (TIM16 sets FL_ADC_DUE) into an 8-entry ring, `g_batt_mv` = mean.
- `fn_08000878` (battery %): index of the first ladder entry >= mV, x5. Ladder at 0x0800731E
  (mV): 3703 3727 3742 3772 3800 3821 3833 3844 3861 3880 3906 3936 3971 4004 4038 4097 4138
  4184 4233 4284 [4337 - 21st entry, never reached: the loop stops at 20]. So <= 3703 mV = 0 %,
  > 4284 mV = 100 %. Compare signed (int).
- Re-read block (charger attach with SYS bit3, switch-zone change with SYS bit4, wake with
  SYS bit2): 10 x (delay_loop(20), vdd_mv, %); displayed % only moves up; then
  > 4200 mV -> at least 90 %.
- Low-battery cut-offs: 3550 mV pre-fire (3650 at 0 %), 3150 mV for 9 ms while firing, setpoint
  bands 3100 / 3150 / 3350 / 3650; AWD ~900 mV sag.

## Charger (`fn_080008a0`, app_main every 20 ms in idle unless UI state 4)

Charging = PF3 low **or** PF0 low.
- attach edge (FL_CHG_LATCH clear): optional re-read (SYS bit3), clear SYS bit5, PA0/PF1 to
  inputs, clear EV bit4, `ram_0150` = 0; switch OFF -> UI state 0, else UI state 9 (charging
  screen) and the screen timeline is stopped.
- every poll while charging: displayed % > 1 -> `g_flat_fire_ms` = 0; FL_CHG_LATCH | FL_CHARGING,
  `g_idle_ms` = 0 (never sleeps while charging), `g_charge_acc += 10`.
- detach edge: PA0/PF1 driven high; SYS bit5 set -> 30 s "charge done" screen (g_idle_ms = 30000),
  else `ram_017d` / `ram_0160` cleared; then FL_CHG_LATCH / FL_CHARGING / `ram_0102` / `ram_0104`
  cleared on every not-charging poll.
Live snapshot: PF0 = 0 -> charging path running (g_flags = 0x14, `g_idle_ms` 0..19, `g_charge_acc`
+2120 in 4 s = 10 per 20 ms).

## Config page (0x0800F000, 128 B, `cfg_save` / `cfg_load`)

| word | content |
|---|---|
| 0 | 0x55AA55AA |
| 1 | `g_usage_ms`: lifetime heating ms (dual-coil puffs x1.8) |
| 2 | 0x12345678 |
| 3..5 | copy of words 0..2 as read at the last boot (cfg_load keeps them in the RAM image 0x200009D0) |
| 6..31 | RAM image tail (0) |

Written by `cfg_save` at the end of **every** puff (normal end, short, 9 s cutoff, low voltage):
unlock, erase page, blank check, program (retried until HAL_OK), lock, verify (Error_Handler =
hang on mismatch). `cfg_load` at boot returns word 1 only if both magics match and it is
> 100 000 ms. Dumped page: words 0..5 = 55AA55AA, 4034521, 12345678, 55AA55AA, 2995, 12345678
(usage at the last boot was 2995 ms -> loaded as 0; the unit has not been reset since).

Liquid %: `fn_08001670` = 100 - (usage - 80000) / 23000, 0 from 2 380 000 ms; NT_EMPTY at <= 5 %.

## ADC (`fn_08000244`)

Reset + calibrate (CALSMP = 2) until neither CALFAIL nor CALON; PCLK/2, 12 bit, backward
continuous scan, EOC = sequence, auto-wait, DMA circular, 239.5 cycles; ADC IRQ 12 enabled
(AWD); channels configured 6, 7, 2, 12 (rank "channel number") -> DMA order 12, 7, 6, 2;
`HAL_ADC_Start_DMA(g_adc_buf, 16)`. The DMA IRQ (9) is enabled only from puff start to puff end.

## Open questions

- PA0 / PF1 (driven high only while unplugged): LED-driver supply enable, charger CE, or a
  pull-up for PF0/PF3? Needs the board.
- Which of PF0 / PF3 is VBUS-detect vs charger status (both active low here).
- `ram_017e` gates the first 2.1 s post-puff screen; `ram_0172`, `ram_015c` = 0x900B0 belong to
  the UI module.
- `fn_08006cb8` masks single-coil puff time to 24 bits (no visible purpose).
- The coil-check result 800 / 9999 / 0 is compared against 300 / 2200 as if it were a resistance
  in mOhm (BD00xx heritage), but here it is only a 3-way classification.
