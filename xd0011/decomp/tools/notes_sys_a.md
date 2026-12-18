# XD0011 (N32G031) -- module sys_a: time base, EXTI/wake, MIC fire state machine, charger debounce, coil measurement, LCD bring-up, clocks

Static analysis of `src/sys_a_tick_irq.c` (C replacement of 43 stock functions, equivalence-tested against
image m1) plus the stock functions around it that it depends on (board init, main, sleep: module sys_b).
Names = `tools/proposed_sys_a.txt`; in C the definitions keep the stock symbols (`fnm1_<addr>`) and
`include/sys_a.h` maps the descriptive names onto them. "Lnnnn" = line in `src/fw_m1.S`.

Time units (TIM6 = 24 MHz, see clock tree): **ISR** = 504 us, **tick** = 2 ISRs = 1.008 ms,
**slow tick** = 10 ticks = 10.08 ms, **task tick** = 4 ISRs = 2.02 ms.

## Boot sequence

1. `Reset_Handler` -> `SystemInit` (vendor, L-`SystemInit`): HSI on, RCC reset, PLL = HSI 8 MHz x 6 = **48 MHz**,
   FLASH latency 2 (live `RCC_CFG = 0x20034502`, `FLASH_AC = 0x32`, README) -> MicroLIB `__main` scatter-load
   (.data 0x20000000.., .bss 0x20000100..) -> main `fnm1_08006ca0` (L15686).
2. main (sys_b), in order (L15686..L15720):
   `fnm1_08005e80` board GPIO init (table below; ends with `draw_exti_init`) -> `fnm1_080056b4` TIM6 time base
   (PCLK1 = HCLK/4, ARR 0x2F44, prescaler 0, update IRQ, NVIC prio 2) -> `pwm_init` (TIM8 CH1 PB8, TIM1 CH3 PA5,
   TIM3 CH1 PA6) -> **PB4 low** -> `GPIO_SetBits(GPIOA, PA0)` (vestige: XD0007 sets PA4 = display power here;
   PA0 is an input on XD0011, the ODR bit has no effect) -> `wait_ms(255)` -> `fnm1_0800324c` (LCD pins as GPIO,
   RESET pulse) -> `fnm1_08006e14` -> `adc_start` -> `wait_ms(255)` -> `flash_spi_init` -> `lcd_spi_init` ->
   **`lcd_power_on`** (08002a00) -> **`batt_sample_volts`** (08000f64) -> `fnm1_08004628` -> flags -> `fnm1_08002f8c`
   (home screen) -> screen 0x06 = 0 -> `fnm1_08003e74` -> flags1a bit1 = 1 (software watchdogs armed) -> loop.
3. Main loop (L15722..): sleep check (below) -> `fnm1_08005930` (2 ms task: `batt_task_tick` + `vbat_low_check`
   when the ISR set 0x200000DA) -> `fnm1_08005374` -> `fnm1_08006c48` (**`mic_fire_poll`** when the 1 ms request
   0x20000008 == 1 and screen 0x06 is one of 0, 8, 9, 0x0A, 0x0B, 0x0E) -> `wdt_feed_loop_side` -> `wdt_check_tick_stall`
   -> screen/charger-dependent `fnm1_08001424` -> `fnm1_0800470c`, `fnm1_08007900`, `fnm1_080061a8`.

### Sleep (STOP) and wake (sys_b `fnm1_08006904`, my parts in bold)

Entry condition in main (L15724..L15772): 0x200000CD == 0 **and** idle 0x2000011A > 500 slow ticks (**5.04 s**)
**and** PB1 high (charger not reporting "charging") **and** `heater_is_busy() == 0` **and** screen 0x06 is 0 or 4;
idle is zeroed and PB1 re-checked just before the call. So **a plugged-in charger keeps the MCU awake**
(this is the README's "SWD drops out a second or two after boot": the idle STOP, as on XD0007 -- now
confirmed from the code; SWD pins are parked as floating inputs, see sleep pin table).

Sleep: flags1a bit1 = 0 (watchdogs disarmed) -> `fnm1_080023a8` -> `fnm1_08004c20` (sleep_park_pins) ->
**`sleep_wake_sources_init`** (L15239) -> wake reason 0x20000000 = 0 -> flags1b bit1 = 0, flags1c bit5 = 0,
flags1c bit0 = 1 (asleep), 0xCD = 0 -> **`puff_cnt_clear`** -> `PWR_EnterSTOPMode(1)` (L15267).
Wake: **`clock_config(48000000, HSI)`** (L15270) -> `fnm1_08001570` (EXTI lines 1/3/7 and NVIC 6/7/8 off) ->
`delay_loop(20)` -> asleep flag cleared -> full re-init (board GPIO, TIM6, PWM, PB4 low, PA0 set, ADC, SPI2, SPI1;
**the LCD controller init `lcd_power_on` is not repeated**) -> `lcd_power_state_reset`, `batt_update_empty_flag`
-> ~130 us later, if screen 0x06 == 0 and PA3 (MIC) still high after a further ~100 us and no draw fault / no
latch: draw-to-wake fires immediately: `fnm1_08001544`, `meas_sample4`, then **both coils are measured**
(`coil_measure_ohms_1` -> 0x20000100, `coil_measure_ohms_2` -> 0x20000104; L15368..L15444); each must lie in
(0.6, 3.2) ohm (`0x3FE3333333333333`, `0x400999999999999A`) or firing is refused (`fnm1_080015dc`); otherwise
`fnm1_08004bb8`, anim pace/frame cleared, flags19 bit5 (fire active) set, screen = 2. Power mode 0x140 selects
which of the two (identical-looking) branches runs; both measure both coils. Screen 0x06 = 1 if it was 0.
Watchdogs re-armed.

## Clock tree

| clock | value | set by |
|---|---|---|
| SYSCLK | 48 MHz = HSI 8 MHz x 6 (boot), = HSI 8 MHz / 2 x 12 (after STOP) | `SystemInit` (vendor); `clock_config(48000000, 0)` L15270 |
| FLASH | 2 wait states, prefetch | `SetSysClock` / `clock_config` |
| HCLK, PCLK2 | 48 MHz | |
| PCLK1 | 12 MHz (HCLK/4) after `tick_timer_clock_init` (`RCC_ConfigPclk1(0x500)`); `clock_config` sets HCLK/2 but the wake path re-runs `fnm1_080056b4` which sets /4 again | |
| TIM6 | 2 x PCLK1 = **24 MHz** (APB prescaler != 1), ARR 0x2F44 -> 12101 clocks = **504.2 us** | `tick_timer_base_init` |

`clock_config` is **byte-identical** to XD0007 (opcode diff empty), C copied verbatim: RCC_DeInit; HSI (src 0) or
HSE (src 1), hang if not stable; 32 MHz -> PLL x8, latency 1; 48 MHz -> PLL x12, latency 2; PLL input = src/2;
other frequencies hang; HCLK = SYSCLK, PCLK2 = HCLK, PCLK1 = HCLK/2; wait PLLRDF (RCC_CTRL bit25), switch, wait.

## GPIO configuration

Traced by running every init function of the stock image in the emulator with `GPIO_InitPeripheral` /
`Set/ResetBits` / EXTI / NVIC hooked (script kept out of the repo; method = `tools/sys_a_cov.py` stubs).
Mode codes: IN = input, PP = output push-pull, OD = output open-drain, AF = alternate push-pull, AN = analog,
IT = input + EXTI (0x10110000). "speed 1" = slew-rate bit. Live values = README (`snapshot_b1.json`).

### Run mode (boot and after every wake)

| pin | mode | AF | pull | level | role | evidence (fw_m1.S) |
|---|---|---|---|---|---|---|
| PA0 | IT both edges (EXTI0) | - | **none at boot, PD after wake (stale stack, see below)** | - | unrouted (README routing test); EXTI0 only acknowledged | L13768 (IN), `draw_exti_init` L3476/L3487/L3490 |
| PA1, PA2 | AN | - | - | - | TV1 / TV2 coil sense (ADC) | L13753 |
| PA3 | IN | - | PD | - | **MIC** (high = draw) | L13860 |
| PA4 | PP | - | PU | low | not connected | L13884/L13887 |
| PA5 | AF (TIM1_CH3) | 3 | - | - | **heater gate 2** (TIM1 CCR3, `fnm1_08004c04`) | L13777 (OD, set) then `pwm_pins_init` L9103 |
| PA6 | AF (TIM3_CH1) | 2 | - | - | backlight PWM | L9126 |
| PA7 | IN | - | PU | - | button (wake source only, see EXTI) | L13875 |
| PA8 | PP, speed 1 | - | - | - | SPI NOR CS | `flash_spi_gpio_init` L16510 |
| PA9, PA10, PA11 | AF (SPI2) | 0 | - | - | SPI NOR SCK / MISO / MOSI | L16488 / L16502 / L16494 |
| PA12 | PP | - | - | **high** | tied to a net (README); set high at boot | L13802/L13806 (L13816 re-inits PA12, then sets PA4 -- copy-paste slip) |
| PA13 | AF | 0 | PU | - | SWDIO | `swd_pins_init` L10858 |
| PA14 | AF | 0 | PD | - | SWCLK | L10866 |
| PA15 | PP, speed 1 | - | - | low during transfers | LCD CS | `lcd_spi_pins_init` L7408; `lcd_power_on` resets it |
| PB0 | PP | - | PU | set/reset by `fnm1_080062f4`/`fnm1_08006324` | charger ISET | L13847, L14331, L14359 |
| PB1 | IN | - | PU | - | **charger CHRG (low = charging)** | L13829 |
| PB2 | IN (AN first) | - | PU | - | R2? (unused by this module) | L13760, L13829, L13870 |
| PB3 | AF (SPI1 SCK) | 0 | - | - | LCD SCK | L7395 |
| PB4 | OD | - | - | set at init, **driven low by main** after `pwm_init`, PP high in STOP | see finding below | L13789/L13792, main L15690 |
| PB5 | AF (SPI1 MOSI) | 0 | - | - | LCD MOSI (switched to IN / PP by `fnm1_0800756c` / `fnm1_08007594`) | L7400, L16892, L16918 |
| PB6 | PP, speed 1 | - | - | RESET pulse 10/10/10 ms | LCD RESET | `lcd_ctl_pins_init` L7360; `lcd_power_on` |
| PB7 | PP, speed 1 | - | - | - | LCD DC (RS) | L7360 |
| PB8 | AF (TIM8_CH1) | 5 | - | - | **heater gate 1** (TIM8 CCR1, `fnm1_08004be8`) | L9115 |
| PC14, PC15 | IN | - | PU | - | active-low inputs, debounced every 2 ms by `ui_event_task` (lcd.c: PC14 low -> sleep; PC15 -> coil mode `ram_140`) | L13838 |

All of PMODE/POTYPE/AF match the README live snapshot (PA0/PA3 pull-down, PA5 AF3, PA6 AF2, PB4 OD, PB8 AF5,
PA12 output reading 1, PB0 PU, PB1/PB2/PA7 input PU, PC14/15 input PU). Run-mode clocks: APB2 0x301D.

### STOP mode (sleep_park_pins `fnm1_08004c20` + `sleep_wake_sources_init`)

| pin | sleep state | evidence |
|---|---|---|
| PA0, PA4 | PP low, PD | L11131/L11134 |
| PA1, PA2 | PP low, PD | L11262/L11265 |
| PA3 | **IN PD, EXTI3 rising = wake (only if screen 0x06 == 0)** | `sleep_wake_sources_init` L-08002224 |
| PA5 | PP low, PD (gate 2 off) | L11223/L11226 |
| PA6 | OD set (backlight off) | L11246/L11249 |
| PA7 | **IN PU, EXTI7 falling = wake** | 08002224 |
| PA8..PA11 | PP low, PD (SPI NOR bus and CS low) | L11140/L11144 |
| PA12 | PP low | L11180/L11184 |
| PA13, PA14 | **IN, no pull: SWD disconnected while asleep** | L11236 |
| PA15 | PP low, PD | L11150 |
| PB0 | PP low, PD | L11167 |
| PB1 | **IN PU, EXTI1 falling = wake (charger plugged)** | 08002224 |
| PB2 | PP low, PD | L11274 |
| PB3, PB5, PB6, PB7 | PP low, PD | L11159 |
| PB4 | **PP high**, no pull | L11193/L11196 |
| PB8 | PP low, PD (gate 1 off) | L11208/L11212 |
| PC14, PC15 | PP low, PD | L11122 |

As on XD0007, `sleep_park_pins` never writes `GPIO_Current` (stale stack word ORed into DS) and the SPI deinit
helpers it calls leave `GPIO_Pull` stale; not this module's code.

### Finding: PB4 is not used as a heater gate by this firmware

The README (from the reference pinout) calls PB4 "COIL TV1, open-drain heater gate". The firmware drives
PB4 exactly like XD0007's display-control pin: OD output set during board init, **driven low by main right
after `pwm_init`** (L15690, and again after every wake), **driven push-pull high in STOP**. It is never
touched by the fire code; the two outputs the coil measurement and the fire code switch are **TIM8 CH1 =
PB8 (gate 1)** and **TIM1 CH3 = PA5 (gate 2)**. An N-channel gate driven high all through STOP would heat the
coil while asleep, so PB4 is most likely a power switch (P-channel high side: low = on), as on XD0007.
Not verified on hardware.

## EXTI / wake sources

| line | source | trigger | when | NVIC (prio) | handler action |
|---|---|---|---|---|---|
| EXTI0 | PA0 | rising + falling | run mode (`draw_exti_init`) | EXTI0_1 (2, stale stack byte pinned) | **acknowledged only** (XD0007 draw-sensor vestige; PA0 is unrouted) |
| EXTI1 | PB1 CHRG | falling | STOP only | EXTI0_1 (1) | wake reason = 2 (also if awake) |
| EXTI3 | PA3 MIC | rising | STOP only, and only if screen 0x06 == 0 | EXTI2_3 (1) | asleep: wake reason = 1; awake: `mic_glitch_sample` |
| EXTI7 | PA7 button | falling | STOP only | EXTI4_15 (1) | wake reason = 3 (`EXTI4_15_IRQHandler`, not in this module) |

After wake `fnm1_08001570` disables lines 1/3/7 (`EXTI_Init` lines 0x8A, cmd 0) and NVIC 6/7/8 **before** the
asleep flag is cleared; `draw_exti_init` (board init) then re-enables NVIC EXTI0_1 for PA0 only. Consequence:
**the awake path of EXTI2_3 (`mic_glitch_sample`) is unreachable**, so the glitch counter 0x20000152 stays 0
and the 120 ms glitch-window fault in `draw_glitch_window_tick` never fires (dead XD0007 heritage, where the
draw sensor was a run-mode EXTI0 source). The puff-count fault (`draw_event_window_tick`) is live.

Stale stack in `draw_exti_init` (same as XD0007): GPIO_Pull, GPIO_Current, GPIO_Alternate and the NVIC
priority are never written. Measured on the real boot path with `tools/boottrace.py` (3 seeds, 40000 ticks,
every sleep/wake): GPIO_Pull = **0 at boot** (board init from main) but **2 after every STOP wake** (PA14's
pull-down left by `swd_pins_init` at that depth), GPIO_Current = 1, NVIC priority byte 0x92 (r6 = scatter-table
end 0x080092B4 left by `__scatterload`, saved by GPIO_InitPeripheral) = level 2. The C pins these values
(`include/stale.h`): `draw_exti_init_pull(pull)` takes the path's pull, `board_gpio_init_pull()` (ui) passes it,
boot `gpio_init_run` passes 0, `sys_sleep` (sys_b) passes 2. Alternate is not read (IT mode).

## Interrupts

| vector | IRQ | NVIC prio | enabled by | purpose |
|---|---|---|---|---|
| HardFault | - | - | - | inlined `NVIC_SystemReset` (any fault reboots) |
| NMI, PendSV, SVC, SysTick | - | - | - | empty (SysTick unused) |
| EXTI0_1 | 6 | 2 (run, stale byte pinned) / 1 (STOP) | `draw_exti_init`, `sleep_wake_sources_init` | PB1 wake |
| EXTI2_3 | 7 | 1 | `sleep_wake_sources_init` | PA3 MIC wake |
| EXTI4_15 | 8 | 1 | `sleep_wake_sources_init` | PA7 button wake |
| LPTIM_TIM6 | 20 | 2 | `tick_timer_nvic_init` | time base |
| ADC | 21 | 0 | `adc_nvic_init` | ADC samples (power module) |
| DMA_Channel3_4 | 15 | - | no `NVIC_Init` call found | LCD module handler present |

## Time base (`LPTIM_TIM6_IRQHandler`)

| level | rate | work |
|---|---|---|
| every ISR | 504 us | `adc_ring_push` (ADC 0x38 -> u16 ring[8] at 0x20000D58, not while heater on) |
| task tick (ISR/4, 0x59) | 2.02 ms | `fnm1_08007618`, `fnm1_080078e4(1)`, `fnm1_0800620c(1)`, `fnm1_080075bc(1)` (sets 0xDA -> main runs `batt_task_tick`/`vbat_low_check`) |
| tick (ISR/2, 0x58) | 1.008 ms | 0x4E++, `wait_ms_tick`, `ui_ms_counter_tick`, `fnm1_08007ae8`, `flag7f_bit7_set(1)`, `draw_glitch_window_tick`, `mic_count_tick`, `fnm1_08004bac(1)` (0x08 = 1: main runs `mic_fire_poll`), `gate_stuck_watchdog`, 0x2A++, `fnm1_080075c8(1)`, busy-wait timer 0x5C++ (sat. 0xFFFA) |
| slow tick (tick/10, 0x5A) | 10.08 ms | loop-stall counter 0x50++, idle 0x11A++ (sat.), **10 s fire cutoff**, `wdt_check_loop_stall`, `draw_event_window_tick`, flags1a bit2, `wdt_feed_tick_side`, **`chg_debounce_tick`**, `anim_pace_tick` (0x27++), `fnm1_08006860` |

**10 s fire cutoff** (slow tick, while flags19 bit5 = fire active): 0x114 counts (sat. 0xFFFA); at > 1000 slow
ticks (**10.09 s**): 0x118 = 1000; usage 0x134 += 1000 and 0x148 += 1000 if power mode 0x140 == 0, else usage +=
1670 (0x686); 0x114 = 0, idle = 0, screen 0x06 = 0x0B, `ui_enter_screen()`.

**Usage / juice gauge**: `juice_bars()` = 6 - usage/60000 (0 at >= 340000): 6 bars, one per 60000 units. The only
usage increment in this module is the 10 s cutoff above (the per-puff accumulation is elsewhere); the two power
modes are weighted 1000 vs 1670 per 10 s, i.e. mode != 0 consumes 1.67x faster.

## State machines

### Puff (MIC PA3, active high): `mic_count_tick` (1 ms) + `mic_fire_poll` (main loop, 1 ms request)

- `mic_count_tick`: PA3 high -> high counter 0x14A++, low -> low counter 0x14C++ (both saturate at 0xFFFA; neither
  is cleared here).
- `mic_fire_poll`, PA3 high: low counter = 0, then
  - high > 20000 ticks (**20.2 s continuous draw**) -> flags19 bit1 = **draw fault** (stuck sensor); nothing else.
  - high >= 2 ticks: idle = 0; if no draw fault and not latched (flags1a bit4): **latch**, puff counter 0x154++,
    **fire start** `fnm1_08004e84()`; if fire start set flags19 bit5 (fire active): screen 1 -> 2, screen 2 stays,
    anything else -> screen 3 + `fnm1_08003e74()`.
- PA3 low for >= 2 ticks: both counters = 0, flags19 bit4, flags1b bit2, latch cleared; if fire active: flags19
  bit5 = 0 and **fire stop** `fnm1_080015dc()`.
- Fault sources (flags19 bit1, blocks fire start): stuck MIC (20.2 s), >= 50 puffs in a 2000-slow-tick (20.2 s)
  window (`draw_event_window_tick`), >= 30 glitches in 120 ms (dead, see EXTI). Cleared by a debounced PB1
  charger edge (`chg_debounce_tick`) -- i.e. **plugging the charger in clears a draw fault**.

States: IDLE (PA3 low) -> [2 ticks high] FIRING (latched, fire active) -> [2 ticks low] IDLE; FIRING -> [10.09 s]
cutoff screen 0x0B (fire active stays until release); any -> [20.2 s high or 50 puffs/20 s] FAULT (no fire
start until a charger edge).

XD0007 differences: XD0007 drew from PA0 with EXTI0 glitch sampling live and a 20000 fast-tick (20.2 s) lock;
here the sensor is PA3 (polled), the EXTI glitch path is dead, the window base moved to 0x2000014A.

### Charger status debounce (`chg_debounce_tick`, slow tick, only while 0xCD == 0)

PB1 low 3 slow ticks (30 ms) -> charging (flags1b bit0); if a debounced "high" preceded it (flags1a bit6):
edge counter 0x22++, flags1a bit6 = 0, **draw fault cleared**. PB1 high 3 slow ticks -> flags1a bit6 = 1,
flags1b bit0 = 0. Window: while 0x22 > 0, 0x24 counts slow ticks; at > 1000 (10.1 s): >= 5 edges -> flags1a bit5
("5 plug cycles" flag, consumer elsewhere); counters cleared. This is XD0007's `button_debounce_tick` moved
from PB2 to PB1 (XD0007's integration note already found its PB2 "button" to be the charger status line).

### Post-puff battery task (`batt_task_tick`, 2 ms task)

While firing: hold-off armed (0xD4 = 1), counters 0xD6/0xD8 and idle cleared. After release: 1000 passes
(**~2 s**) of hold-off, then 0xCD = 0, 0xD0 = 1100, idle = 0. Otherwise 0xD8 counts to 10000 (~20 s) then copies
0x110 -> 0x111 every pass; and runs the battery update `fnm1_08001224` + `fnm1_080075f0` (so the battery is
re-evaluated only once the coil has been off for 2 s).

### Low-voltage flag (`vbat_low_check`, 2 ms task): hysteresis on 0x2000012C (float, `batt_read_volts`)

<= 2.4 -> flags1b bit6 = 1; >= 2.5 with bit6 set -> bit6 = 0 and `fnm1_08004684()` (home-screen redraw). The
value is (double)u32@0x20000120 / 100000; whether that is the cell voltage or a divided node is not settled in
this module (2.4/2.5 V would be very low for a Li cell at the pin).

### Gate-stuck watchdog (`gate_stuck_watchdog`, 1 ms tick)

While the heater is off (flags19 bit4 = 0): ADC 0x34 (TV1) or 0x36 (TV2) > 1000 counts increments 0x5E; > 30
such ticks -> `NVIC_SystemReset`. The counter is never decremented here (cleared by fire start/sleep code), so
30 cumulative ticks of coil voltage while off, not 30 consecutive, reset the chip.

### Software watchdogs (all `NVIC_SystemReset`)

- loop stall: the slow tick increments 0x50 (**live in this image**, XD0007 a/g1 never incremented it); the main
  loop clears it (`wdt_feed_loop_side`); `wdt_check_loop_stall` (sys_b) resets when armed and over its limit.
- tick stall: `wdt_feed_tick_side` (slow tick) clears 0x54; `wdt_check_tick_stall` (main loop) counts passes.
- busy-wait timeout 0x5C (1 ms, sat. 0xFFFA), used by the SPI/DMA waits (as XD0007 0x58).
- gate-stuck (above); HardFault.

### Animations (slow-tick pace 0x27, frame 0x26)

- `anim_fire_tick`: every > 4 slow ticks (**50 ms**) next of **29** frames 120 x 32 at (4, 86), 0x1E00 bytes each,
  SPI NOR base 0x1E4B0 (power mode 0) / 0x54AB0 (mode != 0). Frame > 28 -> 0 (drawn, not advanced).
- `anim_charge_tick(idx)`: charging screen; every > 60 slow ticks (**0.6 s**) next of **11** frames 42 x 68 at
  (43, 33), 0x1650 bytes each, base = table 0x08007DD0[idx], idx = battery-percent decade (fnm1_08005228).
- `draw_percent(v)`: battery percentage: digits via `number_split_digits`, glyphs from the SPI NOR (table
  0x08007CC8: {u16 w, u16 h, u32 addr} x 12: 0..9, narrow "1" for 100, "%"), composed into a 40 x 13 RGB565
  buffer at 0x20000158 by `blit_rgb565`, sent to (42, 114).

### LCD bring-up (`lcd_power_on`)

PB6 RESET high 10 ms / low 10 ms / high 10 ms, PA15 CS low, SLPOUT (0x11), 120 ms, `lcd_panel_regs_init`, MADCTL
(0x36) = 0x80, DISPON (0x29), 10 ms, RAMWR (0x2C), fill 128 x 160 black, 0x69 = 0x0D. The register set starts
`FF A5` and ends `FF 00` (vendor unlock/lock, consistent with NV3023-family controllers; part not confirmed),
53 pairs incl. 0x3A = 0x65 (pixel format) and two gamma blocks 0x70..0x7F / 0xA0..0xAF. **Two panel variants**
selected by 0x200000F6 differ only in registers 0x87..0x89 (`16 25 2F` vs `19 2F 36`); 0xF6 == 2 skips the init,
any other value resets the chip. 128 x 160 panel.

### Coil measurement (`coil_measure_ohms_1/2`)

Gate on at duty 0xA65 (gate 1: TIM8 CCR1 / PB8; gate 2: TIM1 CCR3 / PA5), ~250 us, 4 samples ~55 us apart of
A = ADC 0x38, B = gate's sense ADC (0x34 / 0x36), C = ADC LSB (u16 at 0x2000011C, 10 uV units), trimmed means,
~100 us, gate off. Va = A*2*C/1e5, Vb = B*2*C/1e5 [V]; **R = Vb / ((Va - Vb) / 0.025)**, i.e. a 25 mOhm series
reference (XD0007: 28 mOhm); 9.9 if Vb >= Va (open coil). Used on draw-to-wake with the (0.6, 3.2) ohm window
and by `fnm1_08004e84` (fire start, L11422/L11500).

## Port notes (how C matches ARMCC)

- Stack depth is observable here: the LCD primitives (`fnm1_080034ac`/`cc`, `lcd_fill_rect`, `lcd_draw_xflash`)
  put their byte/arguments on the stack and give that address to DMA CMAR. Every caller in this module keeps
  the stock depth: `lcd_panel_regs_init` loops with one callee-saved register (stock push {r4, lr});
  `draw_percent` calls a 2-argument glyph blitter so gcc's frame is the stock 24 bytes; `lcd_clear` is a naked
  stub with the stock frame; `anim_fire_tick` is a naked stock-frame shim around a C body. The one exception is
  `lcd_power_on`'s final `lcd_fill_rect` (8 bytes deeper; ARMCC keeps the 5th argument in a pushed-r3 slot).
- `draw_exti_init`: stale fields pinned to the measured real-boot values (see EXTI section, `include/stale.h`).
- Floats: compares through the stock MicroLIB `__aeabi_cdcmple` / `__aeabi_cdrcmple` / `__aeabi_cfrcmple`
  (inline asm, as XD0007), `fa - fb` -> stock `__aeabi_fsub`, division through the unnamed stock fdiv
  `fnm1_08000274` called explicitly (gcc's `__aeabi_fdiv` would pull libgcc and clash with stock `__aeabi_fmul`).
- Divisions through the stock `__aeabi_uidivmod` (declared as returning quotient:remainder in r0:r1).
- Rodata tables are reached through their global labels (`Lm1_08007d08`, `Lm1_08007dd0`): they move in C builds.

## Testing

- `make verify`: OK (37812 bytes, 0 differing). `make V=m1`: builds.
- `V=m1 $PY tools/equiv.py src/sys_a_tick_irq.c -n 2000`: all 43 functions OK (exit 0). `fnm1_08002a00` is
  listed KNOWN (final fill 8 bytes deeper) but its random trials all end in the `wait_ms` poll, so it shows OK.
  `blit_rgb565` args keep dst in low SRAM so a runaway copy cannot overwrite the function's own stack frame.
- `V=m1 $PY tools/sys_a_cov.py -n 2000`: directed harness, 30 functions, stubs log call arguments, init structs
  and the **stack pointer + stack arguments at every LCD/SPI-NOR primitive**; reset paths end the trial so SRAM
  is compared; thresholds planted.
  Result: 30/30 OK at 2000 trials.
- Planted bugs (18, all detected by sys_a_cov.py, file restored): fire cutoff 1000->999, usage +1670->+1671,
  slow-tick divider, stuck-MIC 20000->20001, fire-start screen 3->4, PB1 mask, 5-edge threshold, wake EXTI lines
  0x82->0x80, PA3 wake pull PD->PU, panel register 0x88, coil reference 0.025->0.028, gate-stuck 30->31,
  fire animation frame count, percent glyph x, Vbat 2.4->2.45, draw_percent frame +8 bytes (stack-depth check),
  EXTI3 wake reason, juice-bars limit.

## Comparison with XD0007 (raz-xd0007/decomp/src/system.c)

| item | XD0007 | XD0011 |
|---|---|---|
| draw sensor | PA0, EXTI0 run + wake | PA3 MIC, polled; EXTI3 wake only |
| wake sources | PA0 rise, PB2 fall | PA3 rise (if screen 0), PB1 fall (charger), PA7 fall (button) |
| tick divider | ISR/2 -> tick, tick/11 -> 11.09 ms | ISR/2 -> tick, tick/10 -> 10.08 ms, plus ISR/4 task tick |
| fire cutoff | > 905 slow ticks (10.04 s), +1000 | > 1000 slow ticks (10.09 s), +1000 / +1670 by power mode |
| loop-stall watchdog | counted only in variant w | counted (live) |
| idle sleep | > 500 slow ticks (5.5 s), PB2 high | > 500 slow ticks (5.04 s), PB1 high (not charging) |
| UART upload link | USART2 PA2/PA3 | **none** (PA2 is analog TV2 sense, PA3 the MIC) |
| `clock_config` | | byte-identical |
| coil reference | 28 mOhm | 25 mOhm, two gates measured |
| button debounce | PB2 | same code on PB1 (charger status) |
