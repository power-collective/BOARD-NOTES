# UI / screens (src/ui.c), XD0011 module #1 image (V=m1)

Source references: `ui.c:N` = line in `src/ui.c`; `fw:N` = line in `src/fw_m1.S` (stock asm); `0x0800xxxx` =
MCU flash address. All times are derived from code, not measured on the board.

## Time bases (TIM6)

- TIM6: ARR 12100, PSC 0 (`tick_timer_base_init`, fw:12262), clocked at 24 MHz (APB1 = HCLK/4 = 12 MHz,
  timer x2; `RCC_CFG = 0x20034502`, README). Interrupt every **504 us**.
- `LPTIM_TIM6_IRQHandler` (fw:7609): every 4th interrupt (**2.016 ms**) the button sampler
  `fnm1_08007618`; every 2nd interrupt (**UI tick, 1.008 ms**): `g_ui_screen_ticks` ram_00e++
  (`fnm1_08007ae8`), `g_lcd_power_ticks` ram_06a++, `ram_019` bit7 "UI tick pending", ram_02a++, MIC
  counters (`fnm1_08003a28`). Every 10th UI tick (**slow tick, 10.08 ms**): idle timer ram_11a++, puff
  timer ram_114++ while firing, `ram_01a` bit2 (juice tick), `g_anim_pace` ram_027++
  (`fnm1_08002f6c`) and the click logic `btn_click_tick` (`fnm1_08006860`, ui.c:416).
- **Puff time-out** in the ISR (fw:7720-7766): puff ticks > 1000 (**10.08 s**) -> puff length 1000,
  usage += 1000 (normal mode; also ram_148) or += 1670 (boost), puff/idle timers 0, **screen 11**.

## Dispatcher and screen table

`fnm1_08005374` (sys module, fw:12044; proposed `ui_dispatch`): from the main loop, if `ram_019` bit7:
clear it, and if `g_ui_screen` (ram_006) <= 14 call `ui_screen_table[g_ui_screen]` (0x08007C8C,
fw:17932). Handlers do their one-time work on the first pass (`ram_019` bit6, set by `ui_enter_screen`
ui.c:81) and leave after their own timeout. A handler that changes the screen without
`ui_enter_screen` (1, 2, 5, 8-11, 12, 13, 14 -> 0) leaves bit6 as it is.

| # | handler (proposed name) | ui.c | entered by | does | leaves |
|---|---|---|---|---|---|
| 0 | `fnm1_08006e04` ui_screen_home | 448 | every timeout below; wake | battery part `fnm1_08006eb4`, juice part `fnm1_0800417c`, strip animation `fnm1_08003c84` (see Home) | to 1-14 by the triggers listed there |
| 1 | `fnm1_08002ff8` ui_screen_wake | 457 | `fnm1_08006904` after a STOP wake when screen was 0 and no puff (fw:15526) | LCD power-up step `fnm1_08002ab0` | LCD state 13: idle 0, **screen 0**, full home redraw `fnm1_08002f8c`, backlight on |
| 2 | `ui_state_prefire` | 470 | `fnm1_08006904` STOP wake by a puff (MIC PA3 high, coil checks passed, fw:15438); `fnm1_08003a6c` puff during screen 1 | LCD power-up step; meanwhile while firing: idle 0, heater on `fnm1_08006228` | LCD up: **screen 3**, `ram_01b` bit2 (fire screen switches backlight on) |
| 3 | `fnm1_08007770` ui_screen_fire | 486 | `fnm1_08003a6c` (MIC pressed, not in screen 2) | while firing (`ram_019` bit5): idle 0, `ram_118 = ram_114`, full-screen fire animation step `fnm1_08004df4`, `heater_regulate`, backlight if bit2 | MIC (PA3) low or firing flag cleared (ADC ISR): heater off, `batt_measure_schedule`, **screen 14** (inline enter), puff length -> ram_116, usage += length (boost: length*1.67) |
| 4 | `fnm1_08007b38` ui_screen_off | 524 | screen 5 | `ram_01c` bit5 (wake from STOP on this screen): LCD power-up only; else charge-full check `fnm1_08007af8` + charge display `fnm1_08005228` | click -> 6 (`btn_click_tick`); puff -> 3 (`fnm1_08003a6c`, see Uncertain) |
| 5 | `fnm1_08007b74` ui_screen_poweroff | 539 | `btn_clicks_eval` (5 clicks) from 0, 3, 8, 9, 10, 14 | first pass: screen ticks 0, idle 0, black | next pass (ticks >= 2): idle = 200 slow ticks (pre-ages the sleep timer; the sleep threshold lives in the sys module, not checked), charge animation off, backlight off, black, charge display off (`fnm1_080013b4`), **screen 4** |
| 6 | `fnm1_08007c60` ui_screen_poweron_wake | 557 | `btn_click_tick`: >= 1 click on screen 4 with `ram_01b` bit6 (battery dead) clear | LCD power-up step | LCD up: idle 0, **screen 7** (enter) |
| 7 | `fnm1_08007be8` ui_screen_poweron | 569 | screen 6 | first pass: screen ticks 0, animation reset, idle 0 | second pass: clear `ram_019` bit1 (MIC-stuck lockout), charge animation off, **screen 0**, black, full home redraw, animation reset, backlight on |
| 8 | `fnm1_08006470` ui_screen_abort | 591 | `ADC_IRQHandler` (6 places, fw:1957..): coil sense below its limit while firing on screen 3 -> heater off, firing flag clear | LCD power-up step; first pass (ticks >= 2): heater off, `batt_measure_schedule`, idle 0 | ticks > 10 and LCD up: idle 0, **screen 0**; if `ram_01b` bit1 (fire animation overdrew home): black, home redraw, animation reset, clear bit1. **No error picture.** |
| 9 | `fnm1_080063e4` ui_screen_abort_noheat | 612 | never (no writer of 9) | as 8 without heater-off | as 8 |
| 10 | `fnm1_08005ff4` ui_screen_abort_dup | 632 | never (no writer of 10) | same code as 8 | as 8 |
| 11 | `fnm1_080070b8` ui_screen_puff_timeout | 655 | TIM6 ISR, puff > 10.08 s | first pass (ticks >= 2): heater off, `batt_measure_schedule`, home redraw if overdrawn, idle 0 | ticks > 4: idle 0, **screen 0**, animation reset, screen ticks 0 |
| 12 | `fnm1_08006654` ui_screen_version | 677 | `fnm1_08007900`: button held 10 s (state 4) | first pass (ticks >= 1): black, version bitmap 60x32 at (34,64) from MCU flash 0x08007FD4 (`fnm1_0800663c`), backlight on | ticks > 3000 (**~3 s**): idle 0, **screen 0**, puff ticks 0, black, animation reset, home redraw |
| 13 | `fnm1_08006c28` ui_screen_redraw | 696 | `fnm1_08007900`: button held 1 s on home (state 3), battery not dead: brightness `ram_0dc` toggled | idle 0, **screen 0**, home redraw (new brightness icon), backlight at the new level | immediately |
| 14 | `fnm1_08006738` ui_screen_afterpuff | 707 | screen 3 at puff end | first pass (ticks >= 1): nothing but clearing bit6; then full-screen animation step `fnm1_080066c8`, idle 0 (the stock compare with 1250 is dead, both arms identical) | ticks > 2500 (**~2.5 s**): **screen 0**, puff ticks 0, black, animation reset, home redraw. A click here toggles the power mode and goes home at once (`fnm1_08007900`) |

Writers of `ram_006` (scan of every literal-pool store): ADC ISR (8), TIM6 ISR (11), `fnm1_08003a6c`
(2, 3), `fnm1_08003f38` (5), `fnm1_08006860` (6), `fnm1_08006904` (1, 2), `fnm1_08007900` (0, 12, 13),
`fnm1_08007770` (14), `ui_state_prefire` (3), `fnm1_08007b74` (4), `fnm1_08007c60` (7), and the
handlers returning to 0. Nothing writes 9 or 10.

### State diagram (abridged)

```
            STOP wake (button/charger)            STOP wake (puff)
                    |                                   |
                    v                                   v
     +--------> [1 wake] --LCD up--> [0 HOME] <--- [2 prefire] --LCD up--> [3 FIRE]
     |                                |  ^  ^  ^                           |  |  |
     |        1 s hold (bright.) --> [13] |  |  |   MIC released            |  |  | ADC protection
     |       10 s hold --------> [12 version 3 s]   +--> [14 after-puff 2.5 s] |  +--> [8 abort] -> 0
     |                                |        |                              +-----> [11 timeout] -> 0
     |        5 clicks (0,3,8,14) --> [5 poweroff] --> [4 OFF] --click--> [6] --LCD up--> [7] -> 0
     +-- (STOP wake on screen 4 sets ram_01c bit5: screen 4 powers the LCD up itself)
```

## Home screen (screen 0) layout, 128 x 160 portrait

Full redraw `fnm1_08002f8c` (lcd module, fw:6872) and its pieces:

| element | size | position | source | index | drawn by |
|---|---|---|---|---|---|
| battery gauge (lightning ring, 0..6 segments) | 40x38 | (84,3) | table 0x08007D30 | `g_batt_gauge` ram_110 0..6 | `ui_draw_batt_gauge` ui.c:131 |
| juice gauge (droplet ring, 0 = empty .. 6) | 40x38 | (84,45) | table 0x08007D68 | juice level `fnm1_08001664` | `fnm1_08001ff0` fw:4758 |
| power-mode picture "NORMAL Mode" / "BOOST Mode" | 75x80 | (4,3) | table 0x08007DB0 | `g_power_mode` ram_140 | `fnm1_0800204c` fw:4817 |
| power label "12w" / "24w" (gauge) | 72x36 | (52,121) | table 0x08007DC0 | ram_140 | `fnm1_0800204c` |
| brightness icon moon (60 %) / sun (100 %) | 43x36 | (4,121) | table 0x08007DA0 | `ram_0dc` | `fnm1_08002018` fw:4784 |
| flame strip animation | 120x32 | (4,86) | 0x1E4B0 (normal) / 0x54AB0 (boost) + n*0x1E00 | frame ram_026 0..28 | `fnm1_08003c84` fw:8631 |

Labels "12w"/"24w" with "NORMAL"/"BOOST": boost drives both coils (see `heater_regulate`), so the
nominal power doubles.

### Battery gauge (`batt_gauge_update` = `fnm1_08000f8c`, ui.c:187)

Called by the battery measurement `fnm1_08001224` (power module). Input: float battery voltage
ram_12c. One step per call, **up only while charging (PB1 low)**, down always:

| level | up if V > (and charging) | down if V < |
|---|---|---|
| 0 | 3.54 | - |
| 1 | 3.64 | 3.50 |
| 2 | 3.74 | 3.60 |
| 3 | 3.80 | 3.70 |
| 4 | 3.88 | 3.76 |
| 5 | 3.98 | 3.84 |
| 6 | - | 3.94 |

Compares are the stock double compares (`__aeabi_cdrcmple` / `__aeabi_cdcmple`, NaN never moves the
level). On a change (`ram_0cc` = last level) the gauge is redrawn only if the LCD is up, the charger is
**absent** and the screen is not 1, 2, 3, 4, 5, 6 or 14. Then `batt_update_empty_flag` (`ram_019` bit3 =
level 0) and a clamp to 6. (`ram_019` bit3 is computed from the unclamped value.)

Battery part of home `fnm1_08006eb4` (sys, fw:15957), per home pass, skipped while `ram_0cd`
(measurement busy) is set:
- every 450 passes: charger present -> charge animation of the battery gauge: start at the level
  (ram_012 = level, `ram_011` = 1), then `fnm1_08006354` steps ram_012 up to 6; at 6 with level 6 and
  V >= 4.12 V it stays at 6 and sets `ram_01b` bit5 (charge full); with V < 4.12 it shows 5/6 alternately;
  otherwise restarts from the level. Charger absent: animation off.
- charger absent: level <= 1 -> **low-battery blink** frames 1/0, toggled every 501 passes (`ram_01c`
  bit1 phase, ram_016 counter); level >= 2 -> gauge redrawn every pass.
- charger present: unplug debounce ram_00c = 0; backlight on unless charge full. Absent > 100 passes:
  animation off, clear charge-full, `chg_enable`.

A "pass" is one dispatch, i.e. at most one per 1.008 ms UI tick and slower when a pass draws (a 40x38
gauge is 3040 bytes over SPI).

### Juice gauge (`fnm1_0800417c` sys fw:9354, `fnm1_08001664` fw:3430)

- level = `usage >= 340000 ? 0 : 6 - usage / 60000` (usage = `g_usage_total` ram_134).
- usage counts puff time in slow ticks (10.08 ms): + puff length at the end of each puff (normal mode;
  also into the u16 ram_148), + (u16)(length * 1.67) in boost mode, + 1000 / 1670 on a 10 s time-out.
  60000 units = **605 s of normal-mode puffing per step**, 0 at 340000 (57 min).
- once per slow tick (`ram_01a` bit2): a level **drop** saves the usage record (`fnm1_0800515c`), copies
  usage to ram_138 and redraws the juice gauge at (84,45); otherwise the record is saved whenever usage
  != ram_138. Only drops redraw (`ram_112` = level shown).
- level <= 1: **low-juice blink** frames 1/0, toggled every 51 slow ticks (**~0.51 s**), `ram_01b` bit7.

### Strip animation (`fnm1_08003c84`)

Every time `g_anim_pace` > 4 (5 slow ticks = **50.4 ms**): pace 0, draw frame ram_026 (120x32 at
(4,86)) and advance; after frame 28 the counter wraps to 0 and frame 0 is drawn again, so one cycle is 30
steps (~1.5 s plus drawing time). Base by power mode: 0x1E4B0 (pink/purple flames) or 0x54AB0 (orange).

## Fire / after-puff animation (full screen)

`fnm1_08004df4` (fire screen, also sets `ram_01b` bit1 "home overdrawn") and `fnm1_080066c8`
(after-puff): every 5 slow ticks (50.4 ms) a **128x160** frame from 0x124710 + n*0xA000, n = 0..53
(54 frames, wrap as above). A 40 KB frame takes most of the 50 ms at the SPI rates, so the real frame
rate is lower than 20 fps.

## Off screen (4): charge display (`fnm1_08005228` sys fw:11870)

- charger present (PB1 low) for > 30 dispatches (`ram_02e`): display on (`ram_02d` = 1), pace preset 60
  so the first frame comes at once, frame 0.
- while on and not charge-full: **charge animation** k = battery percent `ram_10d` bucket (<= 10 -> 0,
  <= 20 -> 1, ... <= 100 -> 9) through `fnm1_08001338`: every 61 slow ticks (**~615 ms**) frame ram_026
  0..10 of 42x68 at (43,33) from `ui_charge_anims[k]` + n*0x1650 (after frame 10 one blank step); then the
  **percentage readout** `fnm1_08001e04`: digits composed in RAM (0x20000158, 40x13) from the SPI-NOR
  font (0x08007CC8: '1' narrow glyph when >= 100, tens at x=6, units at x=17, '%' at x=27) and pushed to
  (42,114) 40x13; backlight on.
- charge full (`ram_01b` bit5): only a button press (state 1) clears the flag (`fnm1_080053b0`).
- charger removed with the display on: display off, backlight off, black.

## Button (PA7, active low)

- `fnm1_08007618` (2.016 ms): press time ram_0e0; > 1 sample: state 1 (pressed, idle 0); > 2 and state 1:
  state 2, click counted (`g_btn_clicks`++), click window opened; > 500 samples (**1.0 s**): state 3;
  > 5000 (**10 s**): state 4. Release (debounce 3 samples): state 0, edge flags cleared.
- `fnm1_08007900` (main loop, on `ram_01c` bit3): state 2 (click, once per press): on home toggle the
  power mode and redraw the mode pictures; on screen 14 toggle the mode and go home (black + redraw); on
  home, or screen 4 while charging, backlight on + idle 0. State 3 (once): on home with the battery not
  dead, toggle brightness (`ram_0dc`) -> screen 13. State 4 (once): screen 12. State 1: backlight + idle 0
  on home / charging off-screen.
- `btn_click_tick` (ui.c:416, 10.08 ms): window = 50 slow ticks (**~0.5 s**) after a click. Window over:
  button released -> `btn_clicks_eval` (ui.c:397); still held -> clicks dropped. 5 clicks -> evaluate at
  once. **5 clicks -> screen 5 (off)**, only from screens 0, 3, 8, 9, 10, 14. **1 click on screen 4 ->
  screen 6 (on)** unless the battery is dead (`ram_01b` bit6).

## Backlight (`fnm1_08003e74` fire fw:8898)

TIM3 CH1 (PA6): brightness 0 -> compare 1200 (ram_062 = 60), 1 -> 4001 (100); only when `ram_01b` bit6
(battery dead, set by `fnm1_080036b0` at V <= 2.4 V) is clear; sets `ram_01c` bit6. Off: `fnm1_080023a8`.

## Heater helpers in ui.c

- `heater_duty_for_volts(V)` (ui.c:248): Vbat = ADC word ram_038 * 0.001465 V; compare value (2661 =
  100 %) = 2661 if Vbat < V, else trunc(2661 * (float)(1.04 * V^2 / Vbat^2)), clamped to 2661: a
  constant-RMS-voltage drive (+4 %). The float divide is the stock MicroLIB `fnm1_08000274`
  (= `__aeabi_fdiv`, called by name).
- `heater_regulate` (ui.c:273, fire screen): sense words ram_124/ram_128 = ADC word * 2 * ram_11c; while
  > 200000: normal mode -> `fnm1_08006228` (one coil, `ram_141` picks the sense channel); boost ->
  coil 1 TIM8 CH1 (PB8) at 3.0 V (`ram_142` = 1) or 3.3 V, coil 2 TIM1 CH3 at 3.5 V or 3.3 V.

## gpio_init_run (`fnm1_08005e80`, ui.c:320)

Boot and every STOP wake: APB2 clocks 0x301D, SWD pins, PA1/PA2 analog, PB2 analog, PA0 input, PA5 and
PB4 open-drain driven high (a static enable, not a heater gate: see notes_sys_a.md), PA12 output high, PA4 latch high (the stock code configures
PA12 twice; the second `SetBits` targets PA4), PB1/PB2 input pull-up, PC14/PC15 input, PB0 output
(charger ISET), `chg_enable`, PA3 input pull-down (MIC), PB2 pull-up, PA7 input pull-up (button), PA4
output low, MIC EXTI (`draw_exti_init`).
**Stock quirk:** `draw_exti_init` leaves `GPIO_Pull`, `GPIO_Current` and `GPIO_Alternate` of its
init struct unset; they are stack words left by earlier calls. On a real boot they are Pull 0,
Current 1 (Pull 2 after a STOP wake); the C pins those values (`include/stale.h`,
`board_gpio_init_pull`), so `ui.c` no longer reserves r5/r6. In the ui.c-only build `draw_exti_init` is
still the stock asm; `ui_cov.py` (like every directed harness) plants the pinned values into it through
`tools/stale_plant.py`, in both images. Under random state (equiv.py)
`gpio_init_run` therefore differs by design (KNOWN, "pinned real-boot value"). PA0 is unrouted, so it
has no visible effect.

## Asset geometry tables (rodata 0x08007CC8..) and the SPI NOR map

Records are `{u16 w, u16 h, u32 nor_addr}` (8 bytes), raw big-endian RGB565, `w*h*2` bytes, no header.
Rendered from `../ext_spiflash.bin` and checked by eye (every entry below is a coherent picture).

| rodata | entries | w x h | SPI NOR | content | used by |
|---|---|---|---|---|---|
| 0x08007C8C | 15 | - | - | screen handler table | dispatcher |
| 0x08007CC8 | 13 | 10x13 | [0] 0x3408CA, [1..9] 0x340A50 + (n-1)*0x104 | digits 0..9 | `fnm1_08001e04` (via `Lm1_08007d08` = entry 8) |
| | [10] | 5x13 | 0x3409CE | narrow '1' (hundreds) | same |
| | [11] | 13x13 | 0x340710 | '%' | same |
| | [12] | 4x13 | 0x340862 | '.' | unreferenced |
| 0x08007D30 | 7 | 40x38 | 0x00A000 + n*0xBE0 | battery gauge 0..6 | `ui_draw_batt_gauge` |
| 0x08007D68 | 7 | 40x38 | 0x00F320 + n*0xBE0 | juice gauge 0..6 | `fnm1_08001ff0` |
| 0x08007DA0 | 2 | 43x36 | 0x01A400, 0x01B018 | brightness moon / sun | `fnm1_08002018` |
| 0x08007DB0 | 2 | 75x80 | 0x014640, 0x017520 | NORMAL / BOOST mode picture | `fnm1_0800204c` |
| 0x08007DC0 | 2 | 72x36 | 0x01BC30, 0x01D070 | "12w" / "24w" | `fnm1_0800204c` |
| 0x08007DD0 | 10 x u32 | (42x68) | 0x08B0B0 + k*0xF570 | charge animation k, 11 frames of 0x1650 | `fnm1_08001338` |
| 0x08007DF8 | 11 | 72x72 | 0x006400 + n*0x2880 | XD0007 battery icons (leftover) | nothing |
| 0x08007E50 | 7 | 72x72 | 0x022180 + n*0x2880 | XD0007 juice icons (leftover) | `fnm1_08004684` only |
| 0x08007E88 | 4 | 80x160 | 0x0, 0x097D00, 0x0D53E2, 0x0 | XD0007 backgrounds (leftover) | `fnm1_08004684` ([0]) |
| 0x08007EA8 | - | 10x15 1-bit | MCU flash | XD0007 digit font (leftover) | nothing |
| 0x08007FD4 | - | 60x32 | MCU flash, RGB565 | version bitmap | `fnm1_0800663c` -> (34,64) |
| 0x08008ED4, 0x080090B4 | - | 16x15 | MCU flash, RGB565 | two small icons | `fnm1_08004684` -> (96,73) |

Literal addresses in code: strip 0x1E4B0 / 0x54AB0 (+n*0x1E00, 120x32, 29 frames); full-screen fire
0x124710 (+n*0xA000, 128x160, 54 frames).

Resulting map of `../OFFSET_MAP.md`'s "image data" region (it is contiguous, each block ends where the
next begins):

| SPI NOR | size | content |
|---|---|---|
| 0x000000-0x009FFF | 40960 | 128x160 solid 0x0003 (near-black); its only reader is `fnm1_08004684` with XD0007 geometry 80x160 (the "flat fill" of OFFSET_MAP) |
| 0x00A000-0x00F31F | 7 x 3040 | battery gauge 40x38 |
| 0x00F320-0x01463F | 7 x 3040 | juice gauge 40x38 |
| 0x014640-0x01A3FF | 2 x 12000 | mode pictures 75x80 |
| 0x01A400-0x01BC2F | 2 x 3096 | brightness icons 43x36 |
| 0x01BC30-0x01E4AF | 2 x 5184 | power labels 72x36 |
| 0x01E4B0-0x054AAF | 29 x 7680 | strip animation 120x32, normal mode |
| 0x054AB0-0x08B0AF | 29 x 7680 | strip animation 120x32, boost mode |
| 0x08B0B0-0x12470F | 10 x 11 x 5712 | charge animations 42x68 (10 % buckets) |
| 0x124710-0x34070F | 54 x 40960 | full-screen fire animation 128x160 |
| 0x340710-0x341373 | 3172 | font: '%', '.', 0, narrow '1', 1..9 (13 px high) |
| 0x341374-0x344253 | 12000 | a third 75x80 "BOOST Mode" picture (differs from 0x017520 in 3441 bytes); not referenced by this firmware |

So the per-asset offsets OFFSET_MAP lists as "not established" are exactly these tables (the earlier
scan looked for ascending page-aligned u32 runs; these records are 8 bytes, w/h first, mostly not
page-aligned).

## Flags and RAM (ui-relevant; full list in proposed_ui.txt)

- `ram_019`: bit7 UI tick, bit6 screen first pass, bit5 firing, bit3 battery level 0, bit1 MIC held
  > 20000 UI ticks (~20 s, `fnm1_08003a6c`) lockout, cleared by screen 7.
- `ram_01b`: bit7 low-juice blink phase, bit6 battery dead (<= 2.4 V; >= 2.5 V clears it and calls
  `fnm1_08004684`), bit5 charge full, bit2 LCD woken by a puff, bit1 home overdrawn by the fire animation.
- `ram_01c`: bit7 / bit2 click edges, bit6 backlight on, bit5 LCD power-up pending on screen 4, bit3
  button event, bit1 low-battery blink phase.
- `g_idle_ticks` ram_11a: every handler that shows something clears it; screen 5 sets 200.

## Differences from the XD0007 ui.c

Different screen numbering (15 screens instead of 11), 128x160 panel instead of 80x160, ring gauges
40x38 at the right instead of 72x72 icons, power modes, brightness toggle, button click/hold gestures,
off screen with charge display, full-screen fire animation. Same helpers: `ui_enter_screen`,
`lcd_is_ready`, `batt_update_empty_flag`, `lcd_power_state_reset`, the trimmed-mean filters (byte
identical).

## Uncertain

- What `fnm1_08004684` (XD0007-style home redraw after battery revival, called from `fnm1_080036b0`)
  shows on this panel: it draws with XD0007 geometry (80x160 background, 72x72 juice icon at (4,82) from
  0x22180.., which here is inside the strip animation). Looks like a latent leftover; not exercised on
  hardware.
- Whether a puff while awake on screen 4 fires: `fnm1_08003a6c` does not check the screen and would
  switch to screen 3. From STOP the wake path only fires from screen 0.
- `ram_141` / `ram_142` meaning (coil/channel select and voltage pair) is inferred from their use here
  only; set in the fire / power modules.
- The 0x341374-0x344253 block (a 75x80 BOOST picture variant) has no reader in this image; perhaps used by another firmware build sharing the asset set.
- `fnm1_08007010` / `fnm1_080067c4` (lcd) poll GPIOC PID (PC14/PC15) and redraw the mode pictures: a
  second input not covered here.

## Verification (2026-12-17)

- `make verify` OK (all-asm == stock); `make V=m1` builds with ui.c.
- `V=m1 tools/equiv.py src/ui.c -n 2000`: 22 OK, 9 KNOWN (fnm1_08000f8c, 08005ff4, 080063e4, 08006470,
  08006654, 08006738, 080070b8, 08007770, 08007b38). Every KNOWN difference is the DMA memory-address
  register 0x40020064 being written with a blitter stack address 8 bytes off (gcc frame 16 vs ARMCC 8).
- `V=m1 tools/ui_cov.py -n 1500`: 31/31 OK (stack-window values masked, thresholds planted, random r4..r7).
- Planted bugs, all caught by ui_cov and reverted: battery threshold 3.64 -> 3.65 (equiv.py missed it),
  after-puff timeout 2500 -> 2501 (the r5/r6-reservation check is obsolete: draw_exti_init's fields are pinned now).
