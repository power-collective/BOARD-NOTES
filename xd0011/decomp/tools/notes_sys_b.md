# XD0011 (N32G031) -- main loop, time base, STOP sleep, watchdogs, button, charger / battery polls (module `sys_b`)

Static analysis of `src/mainloop.c` (C replacement of the 47 functions in `build/list_sys_b.txt`,
equivalence-tested against the stock image m1). Names: `tools/proposed_sys_b.txt` (the C keeps the
stock symbol names `fnm1_<addr>`; `include/sys_b.h` maps the descriptive names onto them).
"S.nnnn" = line nnnn of `src/fw_m1.S`.

There is **no serial / upload protocol** in this image: no USART or LPUART register is touched
anywhere in `fw_m1.S` (unlike XD0007's USART2 flash-upload link). The only external buses are SPI1
(LCD), SPI2 (SPI NOR) and the bit-banged 3-wire LCD read described below.

## Time base (TIM6, `LPTIM_TIM6_IRQHandler`, sys_a module, S.7610)

TIM6: prescaler 0, ARR 0x2F44 (12101 clocks per update) (`tick_timer_base_init` S.12263), update
interrupt, NVIC IRQ 20 priority 2 (`tick_timer_nvic_init` S.12922). `tick_timer_clock_init` (S.12359)
sets APB1 = HCLK/4 (`RCC_ConfigPclk1(0x500)`, matching the live `RCC_CFG = 0x20034502`), so
TIMCLK = 2 x 12 MHz = 24 MHz and the ISR runs every **504.2 us** (assumes the usual "x2 when the APB
prescaler is not 1" timer clock rule; if TIMCLK were 12 MHz every time below doubles).

| level | divider (RAM) | period | work (source) |
|---|---|---|---|
| ISR | -- | 504 us | `fnm1_08001608`: ADC sample 0x20000034 into the 8-entry ring 0x20000D58 (S.7622) |
| "btn tick" | 0x20000059 counts to 4 (S.7622) | 2.017 ms | `button_debounce_tick`, flags1c bit3 = 1, flags1c bit4 = 1, `batt_req_set(1)` (0xDA) |
| tick | 0x20000058 counts to 2 (S.7638) | 1.008 ms | 0x2000004E++, `wait_ms_tick` (0x70--), `ui_ms_counter_tick` (0x6A sat. 0xFFFA), `anim_tick_count` (0x0E++), `flag7f_bit7_set(1)` (flags19 bit7 = run screen handler), `draw_glitch_window_tick`, `fnm1_08003a28`, `tick_req_set(1)` (0x08), `fnm1_080023f4`, `fnm1_08002f7c`, `pct_req_set(1)` (0xDB), busy-wait timer 0x2000005C++ (sat. 0xFFFA) (S.7646-7676) |
| slow tick | 0x2000005A counts to 10 ticks (S.7677) | 10.08 ms | 0x20000050++ (loop-stall watchdog), idle 0x2000011A++ (sat. 0xFFFA), 10 s fire cutoff, `wdt_check_loop_stall`, `draw_event_window_tick`, flags1a bit2 = 1 (usage_save_poll request), `fnm1_0800140c` (0x54 = 0, tick-stall feed), `fnm1_08003d68`, `fnm1_08002f6c`, `fnm1_08006860` (S.7685-7782) |

10 s fire cutoff (S.7703-7768): while flags19 bit5 (firing) is set, 0x20000114 counts slow ticks
(sat. 0xFFFA); at > 1000 (10.08 s): 0x118 = 1000, mode 0x140 == 0 -> usage 0x20000134 += 1000 and
fire accumulator 0x148 += 1000, else usage += 0x686 (1670); 0x114 = 0, idle = 0, screen 0x006 = 11,
`ui_enter_screen`.

Delays: `wait_ms(n)` (S.14655) sets 0x20000070 = n and spins until the tick has counted it down:
n x 1.008 ms, hangs if TIM6 is off. `delay_loop(n)` (S.14675) is a CPU loop of (n+1) x (19 NOPs +
5 instructions), ~0.5 us per count at 48 MHz (n is reduced mod 2^16 after the first pass).

Consumers of the tick requests (all in this module, main loop): `ui_dispatch` runs
`ui_screen_table[screen]` once per tick (S.12045; screens 0..14, larger values ignored),
`tick_req_poll` runs the draw / fire poll `fnm1_08003a6c` once per tick on screens 0, 8, 9, 10, 11,
14 (S.15634), `batt_poll` runs the battery ADC poll every 2 ms and `batt_percent_update` every tick.

## Main (`fnm1_08006ca0`, S.15686)

Init: `fnm1_08005e80` (board GPIO, incl. `swd_pins_init`), `fnm1_080056b4` (TIM6), `pwm_init`, PB4 low,
PA12 high, wait_ms(500), `fnm1_0800324c` (LCD power-up), `lcd_detect_variant`, `adc_start`,
wait_ms(500), `flash_spi_init`, `lcd_spi_init`, `fnm1_08002a00` (LCD controller init),
`fnm1_08000f64` (battery), `usage_load`, flags1c bit0 = 0, 0x140 = 1, 0xDC = 1, `fnm1_08002f8c`
(home screen), idle = 0, `fnm1_08003e74`, flags1a bit1 = 1 (watchdogs armed).

Loop (S.15735-15832), every pass:
1. **sleep check**: lock byte 0xCD == 0 **and** idle 0x11A > 500 slow ticks (**5.04 s**) **and** PB1
   (CHRG) high = not charging **and** `heater_is_busy()` == 0 (reads 0x62; the XD0007-derived name may be wrong here: 0x62 is cleared together with the TIM3 CH1 = backlight compare by `fnm1_080023a8`) **and** screen 0x006 is 0 or 4
   -> idle = 0, PB1 re-read, still high -> `sys_sleep()`.
2. `batt_poll`, `ui_dispatch`, `tick_req_poll`, `fnm1_08001418` (0x50 = 0: loop-side watchdog feed),
   `wdt_check_tick_stall`.
3. not locked: (PB1 high, or PB1 low with flags1b bit5 = charge full) and screen 0 or 4 ->
   `fnm1_08001424` (backlight TIM3 CH1 fade once idle > 299 slow ticks).
4. `flag1a_bit5_clear`, `fnm1_08007900` (LCD / UI poll), `fire_accum_toggle_poll`.

Idle is reset by: button state 1 and 3 (S.17040, S.17092), the fire cutoff, wake, main init. Nothing
else in this module.

## Sleep (`sys_sleep` = `fnm1_08006904`, S.15230) -- STOP mode

Entry: flags1a bit1 = 0 (watchdogs disarmed), `fnm1_080023a8` (TIM3 CH1 compare = 0, i.e. backlight PA6 off; 0x62 = 0, flags1c bit6 = 0),
`fnm1_08004c20` (park pins, below), `fnm1_08002224` (wake sources, below), wake reason 0x20000000 = 0,
flags1b bit1 = 0, flags1c bit5 = 0, 0xCD = 0, **flags1c bit0 = 1 (asleep)**, `fnm1_080013c0`,
`PWR_EnterSTOPMode(1)` (WFI, S.15267).

Pin parking (`fnm1_08004c20`, S.11103): ADC, TIM6, SPI1 (LCD), SPI2 (flash) off; PC14/PC15, PA0, PA4,
PA8-PA11, PA15, PB3, PB5-PB7, PB0, PB8, PA5, PA1/PA2, PB2 = output low (pull-down where set);
PA12 output low; **PB4 output high**; **PA6 open-drain high** (backlight off);
**PA13/PA14 (SWD) = input floating, no pull (S.11227)**; TIM3, TIM1, TIM8 de-initialised.
PA3 / PA7 / PB1 are left to the wake-source set-up.

Wake sources (`fnm1_08002224`, S.5117; NVIC priority 1):

| screen at sleep | source | EXTI | ISR -> wake reason 0x20000000 |
|---|---|---|---|
| 0 | PA3 MIC, input pull-down, **rising** | EXTI3 (EXTI2_3) | 1 (S.4949; awake: `fnm1_0800371c`) |
| 0 and 4 | PB1 CHRG, input pull-up, **falling** (charger connected) | EXTI1 (EXTI0_1) | 2 (S.4913) |
| 0 and 4 | PA7 button, input pull-up, **falling** | EXTI7 (EXTI4_15) | 3 (S.4977) |

(Screen 4 = the charger screen: there the MIC cannot wake the device, S.5204.) The wake reason is
written but not read by this module.

Wake (S.15268-15526): `clock_config(48000000, HSI)`, `fnm1_08001570` (EXTI 1/3/7 and their NVIC lines
off), delay_loop(20), flags1c bit0 = 0, **full re-init** = `fnm1_08005e80` (board GPIO, so PA13/PA14
are SWD again), TIM6, PWM, PB4 low / PA12 high, ADC, SPI2, SPI1; idle = 0,
`lcd_power_state_reset`, `batt_update_empty_flag`, delay_loop(500) (~250 us). LCD power-up,
controller init and wait_ms are **not** repeated. Then:
* screen 0 (woken from home): if PA3 (MIC) is high, again ~100 us later, no fault (flags19 bit1),
  not already handled (flags1a bit4, then set) and not firing (flags19 bits 3/4, then bit4 set):
  `fnm1_08001544`, `meas_sample4`, 0x5E = 0, coil check (below) -> fail: `fnm1_080015dc`; pass:
  `fire_power_setup`, [mode 0x140 != 0: flags1d bit1], 0x118 = 0x114 = 0, 0x27 = 0x26 = 0,
  flags1b bit1 = 0, **flags19 bit5 = firing, screen 2** (**draw-to-wake fires at once**).
* other screen: flags1c bit5 = 1.
* screen still 0 -> 1. flags1a bit1 = 1 (watchdogs re-armed).

### What SWD sees

While asleep the core is in STOP and PA13/PA14 are floating inputs, so SWD is gone until a wake
(MIC draw on screen 0, charger plug, button). The wake re-runs `swd_pins_init` (PA13 AF0 pull-up,
PA14 AF0 pull-down). By the firmware the first sleep comes **500 slow ticks (5.04 s) after the end
of main's init**, i.e. ~6+ s after reset (init has 2 x wait_ms(500) plus the LCD init), and never
while PB1 (CHRG) is low (charging), the heater is on, the screen is not 0/4, or 0xCD != 0. The README
reports SWD dropping ~1-2 s after boot: that does not match these numbers unless TIMCLK is half of
what is assumed above or something else (not in this module) is involved -- open.

## Watchdogs (software; all reset via `fnm1_08003c4c` = inlined NVIC_SystemReset, S.8592)

Armed by flags1a bit1 (main init end, after every wake; cleared at sleep entry). The IWDG / WWDG are
not used.
* **loop stall** (`wdt_check_loop_stall`, slow tick, S.12114): 0x20000050 counts slow ticks, the main
  loop clears it every pass (`fnm1_08001418`); > 500 (**5.04 s** without a main-loop pass) -> reset.
  (Unlike XD0007 a/g1 this one is live.)
* **tick stall** (`wdt_check_tick_stall`, main loop, S.15923): 0x20000054 counts main-loop passes, the
  slow tick clears it (`fnm1_0800140c`); > 30000 passes without a slow tick (TIM6 dead) -> reset.
* **busy-wait timeout** (lcd module, S.4380 / S.10691): the SPI / DMA wait loops reset when the tick
  counter 0x2000005C exceeds 80 (**> 80.6 ms** in one wait).

## Button (PA7, active low) -- `button_debounce_tick` (S.17008), every 2.017 ms

Counters: press 0x200000E0, release 0x200000E2 (both saturate at 60000); state 0x200000DE.

| from | condition (pressed sample, 0xCD == 0) | to | side effects |
|---|---|---|---|
| 0 | press > 1 (2 samples, ~4 ms) | 1 | idle = 0 |
| 1 | press > 2 | 2 (click) | click count 0xF0++, 0xF2 = 1, 0xF4 = 0, release = 0 |
| any (not the two above) | press > 5000 (10.1 s) | 4 | -- |
| any (not the above) | press > 500 (1.01 s) | 3 | idle = 0 (repeats every sample while held) |
| 1..4 | released sample with release > 2 (~6 ms) | 0 | press = release = 0, flags1c bits 2/7 and flags1d bits 2/0 cleared |

A press while 0xCD != 0 (locked) is not counted at all; the release path ignores 0xCD. `btn_cancel_flag1b5`
(from `charger_poll`): state 1 clears flags1b bit5 (charge-full display).

## Battery and charger

* `batt_level_from_volts` (S.13321, called by battery init): 0x20000110 = 6 (V >= 3.96), 5 (>= 3.86),
  4 (>= 3.78), 3 (>= 3.72), 2 (>= 3.62), 1 (> 3.52), 0 (<= 3.52), V = float 0x2000012C; NaN leaves it.
* `batt_percent_update` (S.12983, every tick): percent 0x2000010D = 100 if V > 3.96, unchanged if
  V <= 3.46, else (u8)((V - 3.46) / 0.005). Applied only if 0xCD == 0: charging (PB1 low) -> may
  rise; a drop is taken once when flags1d bit1 is set (set when firing starts in mode != 0), which
  clears it. Not charging -> may fall; one rise is accepted, then flags1a bit7 blocks rises.
* `batt_charge_display_poll` (S.15958, from the screen-0 handler, i.e. once per tick on screen 0):
  - every 450 calls (~454 ms), not locked: charging -> first call shows level 0x12 = battery level
    (0x11 = 1), later calls `chg_level_step` + battery icon (charging animation); not charging -> 0x11 = 0.
  - not locked and not charging: battery level <= 1 -> every 501 calls (~505 ms) toggle flags1c bit1
    and draw the battery icon 1/0 (low-battery blink); level > 1 -> battery icon of the level.
  - not locked: charging -> 0x0C = 0 and, unless full (flags1b bit5), `fnm1_08003e74`; not charging
    -> 0x0C counts to 200; > 100 calls (~101 ms) -> 0x11 = 0, flags1b bit5 = 0, `chg_enable()`.
* `chg_level_step` (S.14375): 0x12 < 6 -> ++; at 6 with battery level 6: V >= 4.12 -> stays 6 and
  **flags1b bit5 = charge full**, else back to 5 (animation cycles 5 <-> 6 until 4.12 V); battery level
  < 6 -> 0x12 = battery level.
* `charger_poll` (S.11871, from the screen-4 handler `fnm1_08007b38`, once per tick there), not
  locked: CHRG PB1 low for > 30 calls (~31 ms) -> 0x2D = 1 (charging), 0x27 = 60, 0x26 = 0. While
  charging: full (flags1b bit5) -> `btn_cancel_flag1b5`; else charge icon `fnm1_08001338(n)` with
  n = 0..9 for percent <= 10, 20, ..., 100 (none above 100), percent display `fnm1_08001e04(pct)`,
  `fnm1_08003e74`. PB1 high -> debounce 0, leaving charging: `fnm1_080023a8` (backlight off), `fnm1_0800369c`.
* `mode142_update`: 0x142 = (0x20000120 > 370000).

## Usage record (SPI NOR 0x3FF000)

`usage_load` (S.10183): `flash_read(buf, 0x3FF000, 5)`; byte 4 == 0xBB -> 0x20000134 =
b0 | b1<<8 | b2<<16 | b3<<24 (little endian, confirms COUNTER_NOTES), else 0.
`usage_save_poll` (S.9355, from the screen-0 handler `fnm1_08006e04`; request flags1a bit2 set every
slow tick): juice level = `fnm1_08001664()`; if it dropped below 0x112: `fnm1_0800515c` (erase + write
the record), 0x112 = level, 0x138 = 0x134, juice icon `fnm1_08001ff0(level)`; else if 0x138 != 0x134:
copy and write the record. So the record is rewritten at most every slow tick, whenever the usage
counter changed. Level <= 1: every 51 requests (~0.5 s) toggle flags1b bit7 and blink the juice icon.
Usage increments seen here: + 1000 (mode 0) / + 1670 (mode != 0) per 10 s cutoff (ISR, above).

## Firing start (`fire_try_start` = `fnm1_08004e84`, S.11390; from `fnm1_08003a6c`)

flags19 bit3 set -> just `fnm1_08003e74`; bit4 set -> nothing (already started). Else bit4 = 1,
0xD0 = 0, 0x5E = 0, `fnm1_08001544`, `meas_sample4`, coil check, then as in the wake path but
without the screen change and with flags1b bit3 = 0 at the end; a failed check also calls
`fnm1_08003e74`.
**Coil check**: R1 = `fnm1_08003750()` -> 0x100, R2 = `fnm1_080038bc()` -> 0x104 (floats, ohm); fire only
if R1 > 0.6 and R2 > 0.6 and R1 < 3.2 and R2 < 3.2 (compared as doubles; NaN passes all four).

`fire_accum_toggle_poll` (S.14139): mode 0x140 == 1 -> 0x148 = 0. Otherwise, outside screens 2/3 and
not firing, once the fire-time accumulator 0x148 exceeds 800: toggle 0x141 (read by the power
calculation `fnm1_08006228`) and clear 0x148. Since 0x148 only grows by 1000 per 10 s cutoff, the
toggle happens after every cutoff in mode 0.

## LCD controller detection (bit-banged, S.15863 / S.16330)

`lcd_sw_write_cmd(cmd)`: PA15 (CS) high, PB5/PB3/PB7 high, CS low, PB7 (D/C) low, 8 bits MSB first on
PB5 (SDA), each clocked by a PB3 low->high pulse. `lcd_sw_read_id(cmd)`: write cmd, PB5 input,
one dummy clock, 3 bytes (8 x PB3 low, sample PB5, PB3 high) -> 0xF7..0xF9, CS high, PB5 output.
`lcd_detect_variant` (boot only): ID (04h) == 33 30 25 -> clear, ID4 (D3h); 0xF6 = 0 if that is also
33 30 25, else 1. If 04h does not return 33 30 25, 0xF6 keeps its .data value. 0xF6 selects the LCD
init / drawing variant in `fnm1_08002a00` and `fnm1_080024d8`.

## SPI NOR DMA read

`xflash_dma_read(addr, buf, len)` (S.11617): PA8 low, `xflash_dma_setup(buf, len, 0)`, 03h + 24-bit
address via `spi2_xfer`, SPI2 RX DMA on, DMA channel 3 on, SPI2 re-initialised from the struct at
0x20000D68 with DataDirection 0x400 (RX only); `flash_dma_read_end` finishes it.
`xflash_read_chunked(buf, addr, len)` (S.10330): 0xFFFF-byte chunks (q = len / 0xFFFF in 0x8C,
chunk 0x94, rest 0x98, addr 0xA8), each preceded by `xflash_wait_idle` (up to 20 polls of SPI2 busy).

## Stock quirks kept

* `lcd_sda_input` / `lcd_sda_output` never write GPIO_Pull, GPIO_Current, GPIO_Alternate: stale stack
  words are ORed into GPIOB PUPD / DS for PB5. On the real boot path (their only caller is the boot-time
  LCD variant detection) they are Pull = 0x080032EF, Current = 1 (measured with `tools/boottrace.py`); the C
  writes these values (`include/stale.h`), no stack-frame imitation.
* `swd_pins_init`: plain C. Its PA14 pull-down (2) is what stock `draw_exti_init` later reads as stale
  GPIO_Pull after a wake; that is pinned at the reading site: `sys_sleep` calls
  `board_gpio_init_pull(STALE_EXTI0_PULL_WAKE)` (ui.c) instead of `gpio_init_run` (a weak fallback in
  mainloop.c keeps builds without ui.c linking).
* Frames: the C makes every fixed address and some constants opaque to gcc (`sb_addr`, `K`) so
  it, like ARMCC, reloads them instead of parking them in callee-saved registers; together with
  explicit register clobbers in `sys_sleep` / `fire_try_start` every function that calls code with
  stale-stack reads or stack DMA buffers has the stock frame size. `main` drops gcc's dead
  `push {r4, lr}` frame (`add sp, #8`) because ARMCC's main has none.
* `batt_level_from_volts`: the final "V <= 3.52 -> 0" test is reached only when V <= 3.52, so its
  else branch is dead (stock too).

## Testing

* `V=m1 $PY tools/equiv.py src/mainloop.c -n 2000`: all 47 functions OK (no KNOWN entries).
* `V=m1 $PY tools/sys_b_cov.py -n 2000`: 28 directed targets OK (main via a world model that ends the
  loop and with the stack-buffer pointer / stale PB5 GPIO fields masked for main only; sleep with
  draw-to-wake; float coil / battery values at the thresholds; counters at every limit; LCD ID bit
  streams). Instruction coverage of the C under both harnesses: all instructions except NOP padding
  and the dead branch above.
* Whole-image boot trace (`tools/boottrace.py`, all-C build, 40000 TIM6 ISRs, 3 seeds, boot -> idle ->
  STOP -> wake, `--idr-a 0x80` and `0x88`): identical event streams, no masks; only DMA CH5 MADDR
  (0x40020064, a stack-buffer address) is ignored. All stale-stack init-struct fields are pinned to
  their real-boot values, see `include/stale.h`.
* Planted bugs (tools/sys_b_cov.py, 300 trials each, then reverted): loop-stall 500->501 (23 diffs),
  button 5000->4999 (2), sleep without flags1c bit5 (172), main idle 500->499 (3), coil max 3.2->3.3 (11),
  charger debounce 30->31 (3), LCD ID 0x25->0x24 (97), percent divisor 0.005->0.0051 (23), usage tag
  0xBB->0xBA (221) all caught; battery level 3.86->3.85 needed 2000 trials (79 diffs).
