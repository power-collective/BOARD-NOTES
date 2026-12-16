# modes module (BD0084): operating modes, firing, battery, charger, 7-seg battery display, config page

Source: `src/modes.c`, `src/fire.c` (equivalence-tested against stock), headers `include/modes.h`,
`include/fire.h`, tests `tools/args_modes.py`, `tools/modes_cov.py`. Addresses are stock (this
image). "ms" = TIM16 1 ms ticks. The code is BD0085's (Geekbar Pulse 2) with retuned constants,
a different UI (RGB LED + 2-digit 7-segment display instead of BD0085's PLS916H LED matrix
screens) and some simplifications. Every difference from BD0085 is listed at the end.

## What the product is

A rechargeable **dual-coil disposable vape**, **LiHV** cell, **3-position slide switch**
(OFF / single coil / dual coil "boost"), an **RGB LED** (colour per switch position) and a
**2-digit 7-segment display** (+ a "1" for 100, a dot and a boost indicator) that shows the battery %.
Liquid remaining is estimated from total heating time.

Dumped unit (`../dumps/sram_1.bin`, `../live_snapshot_1.txt`): charging (PF0 = PF3 = 0,
`g_flags` = 0x14, UI state 9), switch HIGH (PA2 = 4095), battery 4379 mV (VREFINT 1122), displayed
100 % on the 7-seg ("1", "0", "0", state 3 = charge blink), `g_usage_ms` = 2 232 953 ms -> liquid
21 %, coil counters A 997 / B 995 (alternation works). `sram_2.bin` is a capture during the boot
splash (mode 2, NT_BOOT, 7-seg state 1 showing "01").

## Pins (this module)

| pin | role | evidence |
|---|---|---|
| PA5 | **puff / airflow switch**, high while drawing | idle (start), fire (end), notify (skip), taps; TIM16 counts high time |
| PA2 (ADC ch2, slot 3) | **3-way slide switch** divider | `switch_poll` bands 300 / 1000; live 4095 = HIGH |
| PA7 (ADC ch7, slot 1) | **coil A output node** (gate PB0) | coil check + in-fire short detector, ~1088 counts at rest |
| PA6 (ADC ch6, slot 2) | **coil B output node** (gate PB1) | same, ~1100 at rest |
| VREFINT (ch12, slot 0) | supply = battery | `vdd_mv` = 4914000 / raw |
| PB0 TIM3_CH3 | coil A gate, **active low** | CCR3 = 500 - 5*pct, polarity high |
| PB1 TIM3_CH4 | coil B gate, **active low** | CCR4 = 5*pct, polarity low |
| PF3, PF0 | charger, **low = charging** (either) | `charger_poll`; live both 0 |
| PA0, PF1 | push-pull high while unplugged, floating inputs while charging | `fn_0800115c` / `fn_08002030` (same as BD0085, purpose unknown) |
| PA8, PA9, PA10 / PA1, PA3, PA4 | written by idle before/after STOP: PA8-10 high, PA1/3/4 low (display drive lines, display module) | `mode_idle` sleep path; app_main does the same at boot |

## Heater control

### TIM3 PWM (`fn_08007590`)
PSC 47, ARR 499: 48 MHz / 48 / 500 = **2.0 kHz** (BD0085 2.53 kHz; live PSC 0x2F). CH3 PWM1
polarity high, initial CCR 500; CH4 PWM1 polarity low (+N), initial CCR 0; both started -> both
gates high (off). `heaters_off` (`fn_08005d84`): CCR3 = 500, CCR4 = 0, CNT = 499. Duty setters
clamp at 100 % (signed compare; negative values pass through).

### Constant power (`fn_08000d28`)
duty % = `(111 * T^2 / B) / B` (two signed ARMCC divisions, truncated to 8 bits), 100 % when
B <= T (T = target mV, B = `g_batt_mv` low 16 bits). Coil V_rms^2 = duty * B^2 -> constant
1.11 * T^2, i.e. RMS 1.054 * T. Recomputed every 5 ms (`g_mode_ms % 5 == 1`).

### Setpoints (`mode_fire`, `fn_08005510`)

| switch | battery | coil A | coil B |
|---|---|---|---|
| LOW (dual) | < 3150 mV | 3000 | 3000 |
| LOW | 3150..3349 | 3050 | 3050 |
| LOW | 3350..3649, sag since puff start > 500 mV | 3500 on the selected coil only | |
| LOW | 3350..3649, sag <= 500 | 3200 | 3200 |
| LOW | >= 3650 | **3050** | **3500** |
| HIGH (single) | any | 3500 on the selected coil, the other 0 | |
| LOW, ticks with ms%5 != 1 | < 3100 | 3000 | 3000 |

No aged setpoints (BD0085 dropped B to 3300 after 1 300 s of use). Coil selection at puff
start (switch not OFF): A until it has 5 more puffs than B, then B until equal again
(`EV_COIL_B` = `g_ev` bit 6).

### Puff ends (every ms after the duty update, `fn_08001c10` + `ui_dispatch`)
1. `g_fault` bit0 (short from the ADC callbacks) -> save, notify;
2. `g_mode_ms > 9000` -> save, NT_CUTOFF, notify (**9 s cutoff**);
3. `lowv_guard` (`fn_08006840`): < 3150 mV for 9 consecutive ms -> NT_LOWBAT, save, notify;
4. PA5 low -> save; displayed % == 0 -> add to `g_flat_fire_ms`; liquid % =
   `liquid_remaining_pct(usage)`; idle with the post-puff screen timeline. **No NT_EMPTY**
   (BD0085 went to the empty screen at <= 5 %); nothing in the firmware sets fault bit 4 any more,
   so the notify EMPTY branch is dead code.

"save" = heaters off, DMA IRQ 9 off, `fn_08007990` weights the time (LOW x 420/256 = 1.64, HIGH
masked to 24 bits), `g_usage_ms += t`, `cfg_save(g_usage_ms)` (**flash page rewritten after every
puff**), `g_drain_acc += t`. Fault ends call `fn_08004f30` (home screen) after setting mode 2.

### Coil check / short detection
- **Pre-fire** (`fn_08005f44`, identical to BD0085): clears `g_fault` low byte; NT_LOWBAT if
  `g_batt_mv < 3550`, or displayed % == 0 and (`< 3650` or `g_flat_fire_ms >= 60000`). Else
  **coil check** (`fn_08000974`): both gates 100 % for `delay_loop(50)`, trimmed mean
  ((sum - max - min)/2 of 4 rounds) of PA7 / PA6, gates off. 0 if the short flag is set or a node
  < 3700, 9999 if a node > 4080, else 800. Then clears NT_CUTOFF; > 2200 -> NT_OPEN, < 300 -> NT_SHORT.
- **In-fire** (`HAL_ADC_ConvHalfCpltCallback`, DMA half transfer; IRQ 9 enabled only while
  firing): a node strictly between 400 and 3700 in 3 of the 4 rounds -> heaters off + NT_SHORT.
- **VDD sag** (`HAL_ADC_LevelOutOfWindowCallback`): AWD on VREFINT -> heaters off + NT_SHORT.
  Threshold `g_awd_thr` = 4915200 / (`g_batt_mv` - 900) (VREFINT count at battery - 900 mV),
  **clamped to 1755** (new; 1755 counts = VDD 2800 mV, so for battery readings below 3700 mV the
  trip point stays at 2800 mV instead of following mV - 900),
  computed always and stored at 0x20000224 (live 1453 = 4282 mV - 900), armed only when
  3500 < `g_batt_mv` < 4500 at `adc_init`.

## ADC (`fn_0800046c`)
Reset + calibrate (CALSMP = 2) until neither CCSR bit 30 nor bit 31; PCLK/2, 12 bit, backward
continuous scan, EOC = sequence, auto-wait, DMA circular, 239.5 cycles; ADC IRQ 12 enabled (AWD);
channels 6, 7, 2, 12 -> buffer order [VREFINT, PA7, PA6, PA2] x 4 at 0x200008CC.

| slot | channel | role |
|---|---|---|
| 0 | 12 VREFINT | battery voltage (`vdd_mv`) |
| 1 | 7 (PA7) | coil A node |
| 2 | 6 (PA6) | coil B node |
| 3 | 2 (PA2) | slide switch (`switch_adc_avg` = mean of 4) |

## Modes and transitions (`g_mode`, dispatched by app_main every loop; each runs on FL_TICK_1MS)

```
boot (app_main): mode NOTIFY, NT_BOOT, g_idle_ms 13000
NOTIFY --reason done--> IDLE
IDLE --PA5 high >= 5 ms, switch not OFF, not charging, no wait-release, prefire ok--> FIRE
IDLE --prefire fails (lowbat/open/short)--> NOTIFY
IDLE --switch to HIGH with tap combo pending--> NOTIFY (combo)
FIRE --PA5 released--> IDLE (+ screen timeline)
FIRE --short / 9 s / low voltage--> NOTIFY
```

### Idle (`fn_08006a00`)
1. `g_mode_ms++` (60000 wraps to 20000).
2. Switch OFF: `tap_detect`. `g_tap_combo` expires when `g_idle_ms >= 3000`.
3. `switch_poll`.
4. Switch-change event: LOW -> `fn_08004f30` (home: RGB colour + 7-seg battery); HIGH with tap
   combo -> NOTIFY (combo); HIGH otherwise -> home; OFF -> clear `ram_0156` / `ram_0154`.
5. **Puff start**: PA5 high, switch not OFF, not charging, not FL_WAIT_RELEASE,
   `g_puff_hi_ms > 4` (BD0085 > 50) -> `g_ui_17c` = 1, latch `g_batt_mv_fire`, `prefire_check`;
   pass -> liquid %, DMA IRQ 9 on, FIRE; fail -> NOTIFY. PA5 low clears FL_WAIT_RELEASE.
6. Screen timeline (FL_SCREEN_TL, not charging): switch not OFF: nothing until 2000 ms,
   `fn_08001de4` until 3100 ms, then UI state 6 + 15 s awake; switch OFF: UI state 4.
7. Displayed % (`g_batt_pct`): at ms 1 -1 % per `g_drain_step` fired ms; while charging +1 % per
   `g_charge_step` charging ms (max 100). Every 1000 ms both steps from displayed - measured %:

   | displayed vs measured | drain step (fired ms / %) | charge step (ms / %) |
   |---|---|---|
   | displayed >= measured + 20 | 2200 | 51000 |
   | >= +10 | 3100 | 35000 |
   | >= +5 | 3900 | 24000 |
   | measured >= displayed + 20 | 13000 | 7200 |
   | >= +10 | 9400 | 10000 |
   | >= +5 | 8000 | 14000 |
   | within 5 | 5900 | 12500 |
   (boot defaults 7000 / 36000; live 5900 / 12500.)
8. Charging (no timeline): UI state != 4 -> `g_ui_17c` = 1 + charging animation `fn_0800120c`,
   else `ram_0150` = 0. Not charging: `g_off_drawn` == 0 and switch not OFF -> `fn_08001950`,
   else `ram_0106` = 0.
9. `ui_dispatch(g_ui_state)` (`fn_08001fb0`).
10. **Sleep**: `g_idle_ms > 20000`, or > **1600** with the switch OFF -> `fn_08007148` (STOP);
    after wake: PA10/PA9/PA8 high, PA4/PA3/PA1 low, RGB LEDs off, 7-seg state 0 + blank,
    optional 10-sample battery re-read (SYS bit 2), EV_WOKE.

### Taps (`fn_08006028`, switch OFF; identical to BD0085)
PA5 press >= 5 ms after PA5 was low > 20 ms (via `g_idle_ms`) = one tap; first tap opens the
window (TIM16 counts `g_tap_gap_ms`). On release: gap 301..1499 ms with >= 3 taps ->
`g_tap_combo`; gap > 2000 -> reset. Combo + switch to HIGH within 3 s -> 2 s combo screen (7-seg
splash), then the switch is forced OFF (`g_sw_pos` = 0: must be cycled). A child-lock-style
gesture.

### Fire: see "Heater control".

### Notify (`fn_080020c0`)
Priority order; blinks at ms%1000 == 1 (off) / 500 (on) on the RGB LED in the switch colour
(`fn_0800160c`), OPEN/SHORT also put the 7-seg in battery state 2:

| reason | duration | exit |
|---|---|---|
| NT_CUTOFF (bit5) | 5000 | idle, 15 s awake, wait release, UI 10 |
| NT_OPEN (bit1) | 3000 | same |
| NT_SHORT (bit0) | 8000 | same |
| NT_LOWBAT (bit2) | 5000; RGB on at 100, 7-seg off at x001 / battery at x500 | same; displayed % forced to 0 (also at every x001) |
| NT_EMPTY (bit4) | 5000 or PA5 pressed; liquid % on the display | idle, 10 s awake, no wait-release (dead: never set) |
| EV_SW_CHANGED (tap combo) | 2000; 7-seg splash (state 1) | idle, sleep timer 0, wait release, **switch forced OFF** |
| NT_BOOT (bit3, app_main) | 2000; 7-seg splash; battery % re-read from 1000 ms | idle, `g_idle_ms` 20001, SYS bits 2 + 4, > 4200 mV -> >= 90 % |
| none | 0 | idle, sleep timer 0, wait release |

## Switch (`fn_08000dd0`, PA2)
4-sample mean `sw`. Changes need **> 50 consecutive** out-of-band reads; while debouncing the
7-seg outputs are blanked (`fn_08006174`) every ms.
- OFF -> LOW if sw < 300, -> HIGH if sw > 1000: RGB LED off, UI state 1, 13.5 s awake.
- HIGH -> LOW (sw < 300): `g_ui_17c` = `g_off_drawn` = 1, 15 s awake.
- HIGH -> OFF (300 <= sw < 1000): RGB **(100, 50, 30)** (orange), `g_off_colour` = 1, 7-seg
  battery state 2, UI state 4, sleep timer 0.
- LOW -> OFF (300 < sw < 1000): RGB **(100, 30, 60)** (pink), `g_off_colour` = 2, same.
- LOW -> HIGH (sw >= 1000): as HIGH -> LOW.
Each change sets EV_SW_CHANGED | bit 4; moving to HIGH/LOW drops a pending charge-done screen
(SYS bit5 -> `ram_015c` = 0x900B0). Coarse zone `g_sw_zone` (< 200 -> 1, 201..999 -> 3, else 2):
a change clears SYS bit5, `ram_016c`, FL_CHG_LATCH and, once after the boot splash (SYS bit4),
re-reads the battery %. The same RGB colours (switch LOW (100,30,60), HIGH (100,50,30)) are used by
`fn_0800160c` for the notify blinks.

## 7-segment battery display (`fn_08006244` + helpers, new vs BD0085)
State block at 0x20000BEC: [0] state, [1] [2] the "1" of 100 (two drivers), [3] units pattern,
[4] tens pattern, [5] dot, [6] boost indicator; `g_seg_ms` (0x20000BF4) counts ms while the state
is non-zero (wraps at 5000). Font at 0x08008049: 3F 06 5B 4F 66 6D 7D 07 7F 6F (standard
gfedcba). Runs every ms from app_main (with the battery sample); multiplexed elsewhere (TIM1 10 kHz
ISR reads it via `fn_08006634`). `fn_08006610(state, restart)` (display module) sets the state
unless the current one is >= 5.

| state | shows |
|---|---|
| 0 | all off |
| 1 | splash: "01" at 1 ms, blank at 500, "04" at 1000, blank at 1500, off (state 0) after 2000 ms; used by boot and tap combo (a version / model code?) |
| 2 | battery % (`fn_08006190(pct)`: "1" when >= 100, tens only when >= 10) + dot + boost indicator when switch = LOW |
| 3 | battery % with the dot blinking 1 Hz (on at 1, off at 1000 of a 2 s cycle): charging (live state) |
| 4 | boot animation: all "8" + dots 0.5 s, then 0x7E / 0x5C / 0x1C / 0x08 patterns 100 ms each, dot only, blank, off after 1.6 s |
| 5+ | nothing (locked) |

## Battery
- `vdd_mv`: 4914000 / mean(VREFINT); mean > 4095 -> previous `g_batt_mv`; raw 0 -> 0xFFFFFFFF.
  app_main samples it every ms into an 8-entry ring (0x2000088C, index 0x2000013C), mean = `g_batt_mv`.
- `fn_08000abc` (%): first ladder entry >= mV, x5. Ladder at 0x08008070 (**same as BD0085**,
  LiHV): 3703 3727 3742 3772 3800 3821 3833 3844 3861 3880 3906 3936 3971 4004 4038 4097 4138
  4184 4233 4284 [4337 unused]. <= 3703 mV = 0 %, > 4284 mV = 100 %.
- Re-read block (charger attach + SYS bit3, zone change + SYS bit4, wake + SYS bit2):
  10 x (`delay_loop(20)`, `vdd_mv`, %), displayed % only moves up; > 4200 mV -> >= 90 %.
- Low-voltage thresholds: pre-fire 3550 (3650 at 0 %), firing 3150 x 9 ms, setpoint bands
  3100 / 3150 / 3350 / 3650; AWD sag ~900 mV.

## Charger (`fn_08000ae4`, app_main every 20 ms in idle unless UI state 4)
Charging = PF3 low **or** PF0 low.
- attach edge: optional re-read (SYS bit3), clear SYS bit5, PA0/PF1 to inputs, clear EV bit4;
  switch OFF -> UI state 0, else UI state 9 (charging screen), timeline stopped, `ram_0178` = 0.
- every charging poll: displayed % > 1 -> `g_flat_fire_ms` = 0; FL_CHG_LATCH | FL_CHARGING,
  `g_idle_ms` = 0 (never sleeps while charging), `g_charge_acc += 10`.
- detach edge: PA0/PF1 driven high; SYS bit5 -> 30 s charge-done screen, else `g_off_drawn` /
  `ram_0160` cleared; `ram_0150` = 0; then latch/charging flags and `ram_0102` / `ram_0104` cleared
  on every not-charging poll.
The only difference from BD0085's `charger_poll`: the attach edge no longer clears `ram_0150`.

## Config page (0x0800F000, 128 B; identical code to BD0085, RAM image at 0x200009F4)

| word | content |
|---|---|
| 0 | 0x55AA55AA |
| 1 | `g_usage_ms` lifetime heating ms (dual-coil puffs x1.64) |
| 2 | 0x12345678 |
| 3..5 | words 0..2 as read at the last boot |
| 6..31 | 0 |

Saved after every puff (unlock, erase, blank check, program (retried), lock, verify; mismatch ->
Error_Handler hang). `cfg_load` returns word 1 only if both magics match and it is > 100000.
Dumped page: 55AA55AA, 2232953, 12345678, 55AA55AA, 1266409, 12345678 -> 1266 s of heating at
the last boot, 2233 s now. Liquid %: `liquid_remaining_pct` = 100 - (usage - 80000) / 27000
(0 from 2 780 000 ms; BD0085 /23000).

## Differences from BD0085 (all verified in the asm)
- TIM3 prescaler 47 -> 2.0 kHz heater PWM (BD0085 37 / 2.53 kHz).
- Constant-power factor **111** (BD0085 107).
- Setpoints: LOW >= 3650 mV: A 3050 / B 3500 (BD0085 A 2950 / B 3450, 3300 when aged); HIGH
  always 3500 (no aged 3300 after 1 300 000 ms).
- Dual-coil usage weight 420/256 = 1.64 (BD0085 460/256 = 1.80); liquid divisor 27000 (23000).
- No NT_EMPTY at puff end (no "empty" lockout screen).
- Puff start after PA5 high > 4 ms (BD0085 > 50 ms); no home-screen / LED-off call at puff start.
- Post-puff timeline: one screen 2.0..3.1 s (BD0085: three, 2.1 / 4.0 / 5.1 s).
- Battery-% rate table retuned (see table; BD0085 1900/57000 ... 4800/19000).
- Sleep after 1.6 s with the switch OFF (BD0085 3 s); after wake the display lines are reset and
  the RGB LED / 7-seg cleared instead of `pls_init` + `pls_fill(0)` + LEDs off.
- Notify: CUTOFF 5 s (3 s), tap-combo 2 s (5 s), BOOT 2 s (1.5 s) and `g_idle_ms` 20001 after
  boot, exits give 15 s awake (10 s). Notify screens use the RGB LED + 7-seg state machine.
- Switch: debounce blanks the 7-seg every read; OFF -> HIGH/LOW gives 13.5 s awake (15 s);
  HIGH <-> LOW sets `g_off_drawn` and no longer sets UI state 1 on LOW -> HIGH; moving to OFF
  shows the RGB colour of the position left and the 7-seg battery, recording `g_off_colour`.
- `adc_init`: AWD threshold clamped to 1755 and kept in RAM (0x20000224).
- `charger_poll` (`fn_08000ae4`): adds nothing; the attach edge just no longer clears `ram_0150`.
- `fn_08006244` (new): the 7-segment battery display state machine (above); helpers
  `fn_08006190` / `fn_08006220` / `fn_080065e4` (new).
- Identical: pre-fire check, coil check, trimmed mean, in-fire short detector, AWD callback,
  low-voltage guard, tap detection, battery ladder, `vdd_mv`, config page, charge pins.

## Testing notes
- `equiv.py` (default 50 000-instruction budget) reports `fn_08006a00`, `fn_08000dd0`,
  `fn_08000ae4` as KNOWN: stock (longer code) can still be inside the 10 x `delay_loop(20)`
  battery re-read when the C has returned. With `--limit 2000000` all three are 0/2000.
- `fn_080026bc` KNOWN: with the 10 % un-fixed handles, `hadc.Instance` can point into flash
  (seen 0x08002000) and the HAL RMWs differing flash words; `modes_cov.py` (valid handle) passes.
- `fn_0800046c` only returns in `modes_cov.py` (HAL stubbed, calibration flags mostly clear).

- `modes_cov.py` line coverage of the C (800 trials): every line of `fn_08005510`, `fn_0800046c`,
  `fn_08006a00`, `fn_08006244`, `fn_08000dd0`, `fn_08000ae4` runs; in `fn_080020c0` only the
  boot-exit "> 4200 mV -> 90 %" clamp never runs (practically unreachable: the re-read just before
  already lifts the % to >= 95 at > 4200 mV).
- Planted bugs: fire A setpoint 3050 -> 3000 (equiv 1/2000, modes_cov 137/2000 caught); 7-seg
  animation edge 600 -> 601 (equiv 0/2000 missed, modes_cov 9/2000 caught). Reverted.

## Open questions
- What the "01" / "04" splash means (firmware or model code?).
- PA0 / PF1 role; which of PF0 / PF3 is VBUS vs charger status.
- `fn_08006120` (2nd RGB LED?) ignores its arguments and always writes 0: dead or a bug.
- `g_ui_17c` / `g_off_drawn` / `ram_0150` / `ram_0154`..`015a` belong to the display module.
