# XD0022 module core_b (`src/mainloop.c`): boot, main loop, tick, sleep, SWD, watchdogs

Source of every statement: the stock code as ported in `src/mainloop.c` (addresses below are stock
addresses), checked against `../live_snapshot_1.txt` where a register value is quoted. Proposed
names: `tools/proposed_core_b.txt`. Nothing here was measured on hardware in this pass.

## Boot sequence (`fn_0800a518`, app_main; called by `main` after the vector copy)

1. `HAL_Init`; `fn_08007830` SystemClock_Config (below) which ends with `lptim_init`.
2. `iwdg_init` (core_a; live: IWDG PR = 3 (/32), RLR = 0xFA0 = 4000 -> 4000 / (LSI/32) ~ 3.9 s).
3. `fn_08009528` gpio_init (below), `fn_08008d6c` TIM16 2 kHz tick on, `fn_08007818` PWM timers
   (TIM1 heaters PA8/PA9, TIM3 LEDs PA5/PF3, TIM14 backlight PF1).
4. `delay_ms(200)`, PB0 low, IWDG kick, `delay_ms(100)`, PB2 high, IWDG kick, `delay_ms(200)`
   (PB0 / PB2 roles open: display / LDO enable or reset are the candidates).
5. `fn_080065dc`, `fn_0800a6e0` (TFT panel RDDID, bit-banged; not the NOR -> 0x20000154 = 0 for `33 30 23`, 1 for `33 30 25`,
   2 for `83 76 0F`), `fn_08000e58` (ADC init), `delay_ms(10)`.
6. `fn_08007fde` (SPI2 + DMA for the NOR, NOR descriptor 0x20000A8C {0, 0x3FFFFF, 3}),
   `fn_08006914` (SPI1 display), `fn_08002fbc`.
7. Read 12 bytes of the NOR at address 0 into 0x200001D4 (`fn_08007c60`, chunked by 0xFFFF);
   if the first 8 are not `XD0022V1` (table 0x0800B174) -> `NVIC_SystemReset` (boot loop without
   the right asset flash).
8. `fn_08000fd4` (battery sample + bars), `fn_08007b0c`: usage counter `g_usage_total`
   (0x2000021C) = word 1 of the config record 0x0800FF00 if word 0 is `0xBBAA55BB`, else 0
   (dump: `BB55AABB` magic, usage 0x00054261 = 344673 > 226000 = the limit, see below).
9. 0xDB bit0 cleared (not asleep), `fn_080079dc`; if UI state 0: `fn_0800638c`, `fn_080075a8`.
10. Arm the software watchdogs (0xD9 bit1), boot-done flag 0xDB bit7, idle timer = 550
    (x 10 ms; sleep threshold is 700, so 1.5 s after boot the board sleeps if nothing happens),
    `fn_08000f0c`, superloop.

## Clock tree

- Run: HSI 24 MHz (factory trim `*(u16*)0x1FFF0F10 & 0x1FFF` | 24 MHz select 0x8000) -> PLL x2 ->
  SYSCLK 48 MHz, AHB = APB = 48 MHz, flash latency 1. LSI on, selected for LPTIM
  (`PeriphClockSelection 0x200`, `LptimClockSelection 0x40000`). SYSCFG and PWR clocks on.
  Live RCC CR 0x03000500 (PLL on+ready, HSI on+ready), CFGR 0x12 (SYSCLK = PLL).
- Sleep (`SystemClock_Config_sleep`): SYSCLK back to HSI 24 MHz, then PLL off (LSI stays on).
- SysTick 1 kHz (HAL tick, RVR 47999), only `HAL_IncTick`; suspended in STOP.
- Timers: TIM16 PSC 47 / ARR 499 -> 2 kHz app tick; TIM1 ARR 999 (48 kHz heater PWM); TIM3 and
  TIM14 ARR 3999 (12 kHz LED / backlight PWM); LPTIM1 = LSI / 128 = 256 Hz.

## app_main superloop (each pass)

1. Sleep check: if `0xF9 == 0`, idle timer (0x20000200, 10 ms units) > 700 (7 s), 0xDD bit3
   clear, `fn_0800343c() == 0` and UI state (0xD6) is 0 or 4: idle = 0 and (bit3 re-checked)
   `fn_0800a02c` = sleep; returns after the wake re-init.
2. `fn_08009008`: the 500 Hz request 0x20000106 (set by the tick) -> `fn_08000f74`, `fn_08006ae4`.
3. `fn_08008868`: UI state dispatch through the table 0x0800B17C.
4. `fn_0800a354`, `fn_080014a4` (clears the main-loop watchdog counter 0x130), `fn_0800a758`
   (counts passes for the tick watchdog, below).
5. If `0xF9 == 0`: backlight state 2 (hold) and UI state 0 -> `fn_080014b0`; otherwise, while
   0xDD bit3 is set, idle = 498 (keeps re-arming: no sleep while bit3).
6. `fn_0800afa4`: the second 500 Hz request (0xDB bit3) -> `fn_08009e44` (PA7 debounce) and
   `fn_08003258`.
7. `fn_08009874`: with 0xDB bit4 (set at 500 Hz, never cleared), unless 0x228 == 1 / UI state
   2 or 3 / firing: toggle 0x229 whenever 0x230 > 800 (8 s).
8. `HAL_IWDG_Refresh`.

## TIM16 tick (`TIM16_IRQHandler`, 2 kHz, priority 3)

Every call: `HAL_TIM_IRQHandler(htim16)`, `fn_08001620`.

| divider (counter) | rate | work |
|---|---|---|
| 0x139 counts 0..3 | 500 Hz | 0xDB bit3 = 1 and 0x106 = 1 (the two main-loop task requests), 0xDB bit4 = 1, backlight FSM `fn_0800a410`, `fn_0800635c` |
| 0x138 counts 0..1 | 1 kHz | `draw_release_` (6 s puff cutoff), 0x12E++, `delay_ms` countdown (0x148), 0x152 sat++, 0xE0++, 0xD8 bit7 = 1, `fn_080027bc`, `draw_hold_count_`, 0xF2 = 1, `fn_08002760`, 0x13C sat++ |
| 0x13A counts 0..9 inside the 1 kHz branch | 100 Hz | 0x130++ (main-loop watchdog), idle timer sat++, firing timer (below), 0xDC bit3 = 1, `fn_080088a4` (watchdog check), `fn_080027f8`, 0xD9 bit2 = 1, `fn_08001498` (clears the pass counter 0x134), `fn_08007430`, `fn_0800633c` |

Saturating counters stop at 0xFFFA. Firing (0xD8 bit5): 0x1FA counts 10 ms units; above 1000
(10 s): 0x1FE = 1000, usage += 1000 (and 0x230 += 1000) if 0x228 == 0 else usage += 0x686, timers
cleared, UI state 0x0B (cutoff screen), `fn_0800aaac`.

`draw_release_` (1 kHz): only in UI state 4 with 0xF9 == 0 and 0xDD bit3 clear: PA2 high time in
0x162; PA2 low for more than 2 ms resets it; more than 6000 ms -> UI state 0x0C (puff cutoff).
`draw_hold_count_` (1 kHz): PA2 low -> 0x246++, > 500 ms low clears 0x248/0x24E; PA2 high -> 0x244++.

## Software watchdogs (both armed by 0xD9 bit1: set at boot and at the end of every wake,
cleared at sleep entry)

- Main-loop stall: 0x130 counts in the 100 Hz branch, the main loop clears it each pass
  (`fn_080014a4`); `fn_080088a4` resets via `fn_0800727c` (CMSIS `NVIC_SystemReset` copy) when it
  exceeds 500 (5 s).
- Tick stall: 0x134 counts main-loop passes (`fn_0800a758`), the 100 Hz branch clears it
  (`fn_08001498`); more than 30000 passes -> reset.
- Plus the IWDG (~3.9 s), refreshed once per main-loop pass, between the boot delays and once
  per LPTIM wake in STOP.

## Sleep / STOP (`fn_0800a02c`) and wake sources

Entry: watchdogs disarmed (0xD9 bit1), 0xDB bit7 cleared, `fn_0800270c` (UI off),
`fn_08008288` = de-init: DMA handles de-init, DMA1 reset + clock off, ADC de-init + clock off,
TIM16 IRQ off + de-init + clock off, SPI1 (`fn_08006888`) and SPI2 (`fn_0800ab2c`) off; pins
parked (corrected 2026-12-17: `gpio_clr` = BRR = low, `gpio_set` = BSRR = high): PA7 PA10
input, PA6 input, PF0 PB6 PB7 PB8 output **low** (NOR bus and CS), PA12 PA15 PB3 PB4 PB5 output
**low** (TFT lines), PA11 **high**, PB2 **low**, PB0 **high** (both the reverse of run state: the
display/NOR power is switched off), **PA8 PA9 (heater gates) low**, **PA14 and PA13 input (SWD
off)**, PF3 PA5 PF1 **high** (active-low LEDs and backlight off); TIM1 CH1/CH2, TIM3 CH3, TIM14 CH1 stopped, de-initialised, clocks off.
Then `fn_08001be0` (EXTI2 pending cleared, EXTI2_3 IRQ off), `exti_clear_0_2_` (misnamed: the
sleep EXTI set-up: PA1 falling with pull-up, PA2 rising with pull-down, PA0 both edges, pending
0..2 cleared, EXTI0_1 and EXTI2_3 IRQs on, priority 1), 0xD5 = 0, 0xDA bit1 / 0xDB bit5 cleared,
0xDB bit0 = 1 (asleep), `SystemClock_Config_sleep`.

STOP loop (while `g_stop_loop` 0x200000D4 != 0): `HAL_ResumeTick`; PWR clock on; PWR_CR1 |= 0x200;
LPTIM1 CR disable/enable, `delay_loop(16)`, CR |= SNGSTRT, IER |= ARRMIE, ARR = 0x66 (102 / 256 Hz
= 0.4 s); `HAL_PWR_EnterSTOPMode(low-power regulator 0x4000, WFI)`; `HAL_SuspendTick`; IWDG kick
(`Error_Handler` on failure). So the MCU wakes every 0.4 s only to kick the IWDG.

Wake sources: the LPTIM ARR match (loop continues) and the EXTI lines PA0 (switch, any edge),
PA1 (falling), PA2 (draw, rising): `HAL_GPIO_EXTI_Callback` (`fn_08004260`) clears g_stop_loop and
records the source in 0xD5 (2 = PA1, 1 = PA2 while asleep, 3 = PA0).

Wake: `fn_08007830` (48 MHz), `fn_08001580` (EXTI IRQs off, PA0 / PA1 / PA2 plain inputs),
`fn_08009c34(20)`,
0xDB bit0 cleared, full GPIO bring-up (its `fn_080016ac` re-arms the run-mode EXTI: PA2 rising
only, EXTI2_3 IRQ), TIM16 / PWM bring-up, PB0 low, PB2 high, `fn_08000e58` (ADC),
NOR, SPI1, idle = 0, `fn_08009174` (battery sample + bars), `fn_0800347c`, `fn_0800af74`,
`fn_08009128`, `fn_08000f0c`, 0xDB bit5 (awake). If the UI was in state 0: state 1, 500-pass
delay, and if PA2 is high, and still high 200 passes later, and not already latched (0xD8 bit1,
0xD9 bit4): latch 0xD9 bit4 and run the same puff start as `fn_08008694` (coil check, firing
state 2). Finally the watchdogs are re-armed.

## SWD pin handling (why the board goes silent on SWD while idle)

`swd_pins_on` (0x080081CA) sets PA13 / PA14 to AF0 (SWCLK / SWDIO); it runs at the top of every
`gpio_init` (boot and every wake). `fn_08008288` turns PA14 and then PA13 into plain inputs (no
pull) just before STOP. With the 1.5 s boot idle (idle timer starts at 550, threshold 700, 10 ms
units) and 7 s idle afterwards, the board enters STOP with the debug pins disconnected from the
DAP: SWD goes silent "seconds after boot" (matches the bring-up note in `../../UNIT0_2026-07.md`)
and comes back when a wake source (puff / switch / PA1) re-runs `gpio_init`. While 0xDD bit3 is
set (PA6 high and PA1 low, see `fn_08003218`; probably the charger) the idle timer is re-armed
and the board never sleeps. Connect-under-reset or holding a wake source keeps SWD alive.

## LPTIM

`lptim_init` (core_a) via `fn_08007830`: LSI clock, prescaler /128 (live CFGR 0x0E00) = 256 Hz.
Used only in STOP: single-shot, ARR 0x66 (live ARR 0x66) -> 0.398 s, ARRM interrupt wakes the CPU.

## Draw start: coil check (`fn_08008694`, from `draw_debounce_`)

If the fault latch 0xD8 bit3 is set: `fn_080075a8` only. If a puff is already requested (bit4):
nothing. Else bit4, `fn_0800154c`, `fn_08009038` (4-sample trimmed mean of 0x208 -> 0x11C), 0x13E
= 0, coil A / B resistance (`fn_08006b90` / `fn_08006dac`, float ohms) -> 0x234 / 0x238; both must
satisfy 0.6 < R < 3.2 (ARMCC double compares), else `fn_080015f8` (fault path). In range:
`fn_08008228` (-> `fn_08009904`), firing timer 0, `fn_08001480`, `fn_0800148c`, 0xDA bit1 cleared,
firing 0xD8 bit5, UI state 2.

## Battery and power

- `fn_08009174`: `delay_ms(1)`, `fn_08003450`, battery voltage `fn_08006400` (float) -> 0x214
  and as double at 0x2B8, `fn_08003218` (PA6 / PA1 -> 0xDD bit3), bars.
- `fn_080091ac` bars (0x1F8): >= 3.96 V 5, >= 3.84 4, >= 3.74 3, >= 3.62 2, > 3.5 1, else 0.
- `fn_08009fb0` constant-power duty (per mille): target v (float) vs battery Vb: v > Vb -> 1000,
  else 1000 * (v / Vb)^2 (an x1.0 calibration step in double), truncated, capped at 1000.
- `fn_0800adac` usage limit: `g_usage_total` >= 226000 -> 0xDD bit0 (end-of-life); else
  0x22A = (0x208 > 370000).

## Floating point

All float/double maths goes through the ARMCC fplib in the image (f2d flushes denormals and has no
NaN/Inf handling; compares map operands to an order-reversing integer key and return in the
flags). The C calls the fplib by symbol and reproduces the three flag-returning compares
(`fn_08000730` cdcmple, `fn_08000758` cdrcmple, `fn_080007b8` cfcmple) with the same integer key,
so results are bit-identical including -0 / NaN / denormal cases.

## Helpers

- `fn_08009758` / `fn_080092e8` / `fn_08009ee0`: bubble sort (8-bit indices) + trimmed mean:
  u32 drop 1 each end (/ (n-2)), u16 drop 2 each end (/ (n-4)), double drop k each end. Division
  is the ARMCC `__rt_uidivmod` (divide by 0 -> 0xFFFFFFFF), called by name.
- `fn_08009c20` delay_ms: spins on 0x148, which only the 1 kHz tick decrements (TIM16 must run;
  never call it with interrupts off). `fn_08009c34(n)`: n+1 passes of 19 NOPs (~0.5 us each).

## RAM variables

See `tools/proposed_core_b.txt` (functions and RAM). The bytes 0xD8 / 0xD9 / 0xDA / 0xDB / 0xDD
are ARMCC bit-field flag bytes; bit meanings as far as this module shows them are listed there.
0x200001F8 is the base of an app struct accessed with offsets (+0 bars, +2 firing timer, +6,
+8 idle timer, +0x10 0x208 sample, +0x1C battery voltage, +0x22 backlight hold, +0x24 usage).

## Test notes

- `fn_0800ab2c` (SPI2 off) never sets `GPIO_InitTypeDef.Pull`: stock writes PUPDR of PF0 / PB6 /
  PB7 / PB8 from a stale stack word. Its only caller runs `fn_08006888` first, whose struct puts
  Pull = 0 at that exact address, so on the device it is always "no pull"; the C sets it.
- Whole-image boottrace (`tools/boottrace.py`): the ms delay was a pure RAM spin and stalled the
  emulated time base; a `DELAY_ADDR` hook now makes every non-zero poll of 0x20000148 a tick (same
  for both images). Boot then runs ~1550 emulated ms, identical, until both images fault inside
  `fn_08000e58`'s ADC start (`HAL_ADC_Start_DMA` / `HAL_DMA_DeInit` on a DMA handle that was never
  linked because the random-hardware ADC calibration "failed" and skipped `HAL_ADC_MspInit`): a
  core_a / HAL-model limit, before the superloop.

## Open questions

- Settled 2026-12-17: PB0 (active low) / PB2 (active high) are display/NOR power enables
  (run: PB0 low, PB2 high; sleep: the reverse, with every TFT/NOR bus line driven low). PA11 is
  driven low (`fn_08009a04`) only while charging, before a battery sample or puff coil check, and
  high again (`fn_08009a30`) after: a charger pause. PA10 is never read.
- PA7 (input pull-up; low for > 10 ms sets the idle timer to 695 -> sleep 50 ms later): what is
  wired to it is a board question.
- 0xDD bit3 = PA6 high and PA1 low: charger detect (no sleep while set)?
- 0x228 / 0x229 / 0x230: a second mode that changes the usage increment (1000 vs 0x686) and
  toggles 0x229 every 8 s.
- `fn_08009128`: what 0x2D0 in (2000, 3200] after wake means (sets 0x218 = 2 and UI state 4).
