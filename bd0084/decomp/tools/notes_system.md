# system module notes (src/system.c) -- BD0084 V0.3

Read from the code (src/fw.S) and checked against `../live_snapshot_1.txt` where the snapshot
shows it. Addresses are stock BD0084 addresses. Sibling: BD0085 (`../../bd0085/decomp/tools/notes_system.md`);
every difference from it is called out ("BD0085:").

## Boot sequence

1. `Reset_Handler` 0x080000D4 -> `SystemInit` -> ARMCC `__main` / `__scatterload` (LZ `.data` to
   0x20000000..0x20000787, `.bss` zeroed up to 0x20001077).
2. `main` 0x08000438: copies the 48-word vector table to 0x20000000, `SCB->VTOR = 0x20000000`,
   calls app_main. (Same as BD0085.)
3. `app_main` (fn_08007A98, last function in the image, never returns):
   - `HAL_Init`, `board_init` (fn_08007104), `delay_loop(20)`;
   - `g_puff_total (0x20000114) = cfg_load()`; `HAL_NVIC_DisableIRQ(9)` (ADC DMA without IRQ);
   - defaults: 0xEC |= bit3, &= ~bit0; `g_mode = 2`; 0x11E = 0; 0x108 = 0; `g_idle_ms = 13000`;
     heaters 0 %; 0x17D = 1;
   - **new: both RGB LEDs dark**: PA4, PA3, PA1 written low; PA10, PA9, PA8 written high;
   - 10 battery samples, 20 delay units apart (`vdd_mv` -> fn_08000ABC, the 3703..4337 mV x 5 %
     ladder at 0x08008070, same as BD0085), `g_batt_pct_max` keeps the highest;
   - 0x118 = 0x11A = 0, `g_vdd_idx = 0`, **0xF6 = 0** (BD0085: 2), 0x128 = 7000, 0x130 = 36000,
     **0x21E** = 0 (PLS916H driver byte; BD0085 0x21A), 0xE8 &= ~bit3; `pls_init`, `pls_fill(0)`;
     0xF0 |= bit3.
4. Superloop (below).

### board_init (fn_08007104), also re-run after every wake

`reset_cause_capture` -> `SystemClock_Config` -> `iwdg_init` -> `gpio_init` (fn_08005C50) ->
`delay_loop(200)` -> fn_08000AB8 (empty stub) -> **fn_08006988 (TIM1 10 kHz time base, new)** ->
**fn_0800688C (RGB LED pins, new)** -> fn_08007590 (TIM3 heater PWM) -> `tim16_init` ->
fn_0800046C (ADC + DMA) -> `lptim_init` -> **fn_08006574 (display-bus pins, new)**.

BD0085 order: ... gpio_init, delay, stub, TIM3, TIM16, ADC, LPTIM (no TIM1, no LED / display pin
helpers).

## Clock tree (unchanged from BD0085)

- HSI 24 MHz (trim 0x1FFF0F10 & 0x1FFF | HSI_FS 24 MHz) -> PLL x2 -> SYSCLK = HCLK = PCLK = 48 MHz,
  flash latency 1. LSI on (IWDG, LPTIM via CCIPR). SYSCFG + PWR clocks on.
  Live: RCC CFGR 0x12, SysTick RVR 47999.
- TIM16: PSC 47, ARR 1000 -> 1.001 ms update, IRQ prio 3 (live PSC 0x2F ARR 0x3E8).
- **TIM1 (new, other module)**: PSC 47, ARR 99 -> **10 kHz** update IRQ 13, prio 1, handle
  0x20000C38 (live PSC 0x2F ARR 0x63, ISER bit 13).
- TIM3 (other module): heater PWM, live PSC 0x2F ARR 0x1F3 -> 48 MHz / 48 / 500 = 2 kHz
  (BD0085: PSC 37 -> 2.53 kHz).
- IWDG: LSI / 32, reload 4000 -> ~3.9 s (live PR 3, RLR 0xFA0).
- LPTIM1: LSI / 128 = 256 Hz, IRQ prio 1 (live CFGR 0xE00, ARR 0x66, IER 2).
- Sleep: SYSCLK to HSI 24 MHz, PLL off; STOP with the low-power regulator; PWR_CR1.VOS set during
  the STOP loop.
- Live clock enables: IOPENR 0x23 (A, B, F), APBENR1 0x90000002 (TIM3, PWR, LPTIM),
  APBENR2 0x00120801 (SYSCFG, **TIM1**, TIM16, ADC). NVIC ISER 0x00223000 = IRQ 12 ADC, 13 TIM1,
  17 LPTIM1, 21 TIM16.

## g_flags (0x200000CC) tick scheme

Set in fn_08004CCC = `HAL_TIM_PeriodElapsedCallback` (owned by the display/TIM1 module). **New:
it checks `htim->Instance == TIM16`** first (TIM1 now also has an update interrupt and calls the
same callback), and at the end calls **fn_08006634** every ms (display module). Otherwise the
same as BD0085:

| bit | period | consumer |
|---|---|---|
| 0 (0x01) | every tick | mode handlers / UI (boottrace idle hook) |
| 5 (0x20) | every tick | app_main: one `vdd_mv()` sample into `g_vdd_hist[8]` (**0x2000088C**); every 8th sample the average goes to `g_vdd_mv` (0x20000138, word); then fn_08006244 (every sample) |
| 6 (0x40) | every 20 ticks (`g_tick20_div` 0x20000146) | app_main: `HAL_IWDG_Refresh`; in mode 0 with **0x164** != 4 also `fn_08000AE4(1)` |

Also: `g_idle_ms` (0xF8) ++ per tick, 0 while PA5 is high; `g_puff_ms` (0x10C) PA5-high ms,
saturating at 65000; 0x110 ++ while 0xE8 bit2.

## app_main loop and mode dispatch

```
for (;;) {
    switch (g_mode /*0x200000F4*/) { 0: fn_08006A00; 1: fn_08005510; 2: fn_080020C0; }
    if (g_flags & 0x20) { clear; vdd sample / 8-average; fn_08006244(); }
    if (g_flags & 0x40) { clear; IWDG refresh; if (0x164 != 4 && g_mode == 0) fn_08000AE4(1); }
}
```
Structurally identical to BD0085's fn_08006E20; only the callee and variable addresses moved
(BD0085: fn_08005ED0 / fn_080050F0 / fn_08001D6C, fn_08001A10, fn_080008A0, 0x16A, hist 0x868).
What is new is in the boot part (RGB LEDs dark, 0xF6 = 0) and in board_init. Mode 0
(fn_08006A00) is again the idle mode that calls enter_sleep (fn_08007148). In the emulated boot
(boottrace, IDR random) enter_sleep is reached after ~3.8 s (BD0085: ~2.9 s).

## Pin table

### gpio_init (fn_08005C50)

Clocks GPIOA, GPIOB, GPIOF, ADC. One init struct reused.

| pin | mode | pull | role |
|---|---|---|---|
| PB0 | AF1 PP | - | TIM3_CH3 heater A PWM (sleep: output high) |
| PB1 | AF1 PP | - | TIM3_CH4 heater B PWM (sleep: output high) |
| PA5 | input | pull-down | puff sensor, active high (EXTI rising wake) |
| PF3 | input | pull-up | active-low input, STOP refused while low, EXTI falling wake |
| PF0 | input | pull-up | same |
| PA7, PA6, PA2 | analog | - | ADC ch7, ch6, ch2 (PA2 also EXTI both-edge wake in sleep) |

**BD0085 differences:** gpio_init no longer makes PB6/PB7 outputs driven high, nor PA8 an output
driven low. PB6 is part of the display bus (below) and is an **input** whenever the bus is idle;
PA8 is an RGB-LED line.

### RGB LED pins (fn_0800688C, new)

PA1, PA3, PA4, PA8, PA9, PA10 push-pull outputs (one HAL call, mask 0x071A), then
fn_080054F4(0,0,0) (LED 1 duties 0x20000782..784 = 0) and fn_08006120 (LED 2 duties
0x20000785..787 = 0; it ignores its arguments). The TIM1 10 kHz ISR soft-PWMs them with a
0..99 counter (100 Hz PWM):
- **LED 1: PA4 / PA3 / PA1, active high** (duty bytes 0x782 / 0x783 / 0x784, enable mask 0x77C);
- **LED 2: PA10 / PA9 / PA8, active low** (duty bytes 0x785 / 0x786 / 0x787, mask 0x780).
Which colour is which pin: display module. This is why **PA8..PA10 read high live** (LED 2 off:
live ODR A 0x0701, IDR A 0x4700) and why app_main writes PA4/3/1 low, PA10/9/8 high at boot.

### Display bus pins (fn_08006574, new)

A 5-entry {port, pin} table at 0x080080D0: **PA15, PB3, PB4, PB5, PB6**. fn_08006574 ORs them
into a GPIOA mask (0x20000774 = 0x8000) and a GPIOB mask (0x20000776 = 0x0078), then fn_0800651C
(display module) makes them inputs with no pull and clears their ODR bits. In sleep
fn_080067FC makes them **inputs with pull-down**. The live snapshot (taken in mode 0) shows PA15,
PB3, PB5 outputs and PB4, PB6 inputs, i.e. the bus is driven pin-by-pin at runtime (MODER changes
-> charlieplexed segments / LEDs, scanned from the TIM1 / 1 ms path; see the display notes).

### Not set by gpio_init

PA0 / PF1 (fn_08002030 inputs before STOP; fn_0800115C outputs high after wake if 0xF0 bit3),
PA13/PA14 (SWD), PB7 (PLS916H driver, display module; live output), PB2 / PB8 / PA11 / PA12 / PF2
(only touched by the sleep park: they stay parked outputs low after the first sleep, as on BD0085;
live MODER shows PA11, PA12, PB2, PB8, PF2 as outputs).

## Sleep: fn_08007148 (enter_sleep)

Called from the mode-0 handler fn_08006A00.

1. `HAL_DMA_DeInit(hdma_adc)`, DMA clock off, `delay_loop(10)`, DMA reset pulse;
   `HAL_ADC_DeInit(hadc)`, ADC clock off.
2. TIM16 IRQ 21 off, `HAL_TIM_Base_DeInit(htim16)` (fn_080047A0), TIM16 clock off.
3. `HAL_TIM_PWM_Stop(CH3/CH4)` and `HAL_TIM_PWM_DeInit` (fn_08004B34) on **0x200007C8**, a TIM
   handle that is never initialised (BD0053 leftover, as BD0085's 0x200007A4), then **TIM1 clock
   off**. On this board that last step matters: it stops the real TIM1 10 kHz interrupt (handle
   0x20000C38 is not de-initialised; the IRQ stays enabled in NVIC; board_init re-inits TIM1).
4. `SystemClock_Config_sleep`; **pin park** fn_08002730 (push-pull, one at a time):
   PB8, PB7, PB2 low; PA12, PA11 low; **PA10, PA9, PA8 high** (LED 2 off); PA4, PA3, PA1 low
   (LED 1 off); LED duty bytes zeroed (fn_080054F4 / fn_08006120); PA0 low; PF2 low.
   BD0085 parked PB8..PB2, PA15, PA12..PA9 low, PA8 high, PA4/3/1/0 low, PF2: here PB3..PB6 and
   PA15 (display bus) are left out, and PA9/PA10 go high instead of low.
5. **Wake pins** fn_08004E2C: PA0/PF1 inputs (fn_08002030); PB0/PB1 outputs high (heater gates
   off); EXTI PR cleared for lines 3, 0, 5, 2; PF3, PF0 EXTI falling + pull-up; PA5 EXTI rising +
   pull-down; **fn_080068D0**: PA4/PA3/PA1 out low, PA10/PA9/PA8 out high again; **fn_080067FC**:
   display bus pins inputs pull-down; PA2 EXTI both edges, no pull; NVIC 5/6/7 enabled, prio 1.
   BD0085 differences: no "PA8 high" write right after fn_08001CDC (the LED helper does it), and
   the two new helpers.
6. `0xE4 |= SLP_IN_STOP (bit4)`, `swd_pins_off` (PA14, PA13 floating inputs).
7. STOP loop while bit4 (same as BD0085): `HAL_ResumeTick`; PWR clock; PWR_CR1.VOS; LPTIM
   disable/enable, `delay_loop(10)`, SNGSTRT, ARRMIE, ARR 0x66 (**0.398 s**); STOP (LPR, WFI) only
   if PA5 == 0 and PF3 == 1 and PF0 == 1, else clear bit4; `HAL_SuspendTick`; IWDG refresh
   (Error_Handler on failure). EXTI handlers clear bit4 (real wake); an LPTIM wake does not
   (watchdog-refresh wake every 0.4 s).
8. Exit: VOS off; EXTI IRQs 5/6/7 off; `board_init`; 0xE4 &= ~bit3; 0x200000E0 = 0 and
   **0x200001B0** = 0 (BD0085 0x1AC; both write-only); `swd_pins_on`; if 0xF0 bit3: fn_0800115C
   (PA0, PF1 outputs high).

Wake sources: PF0 (EXTI0_1, line 0), PA2 both edges and PF3 (EXTI2_3, lines 2/3), PA5 puff
(EXTI4_15, line 5). Live EXTI (RTSR 0x24, FTSR 0x0D, EXTICR1 0x02000002, IMR 0x2008002D) is this
set-up left armed after a wake, exactly as on BD0085.

**SWD float:** as on BD0085, PA13/PA14 are floating inputs for the whole sleep and come back
(AF0) only at the end of an EXTI wake; LPTIM wakes do not restore them. Attach within the first
few seconds after power-up (or keep PA5 / PF0 / PF3 active).

**Live observation:** PF0 and PF3 both read 0 in the snapshot (IDR F = 0, pull-ups on), which
would make every STOP attempt fall through ("refused") while they stay low. Their meaning
(button vs charger status) is for the modes module.

## Other handlers (unchanged)

SysTick: `HAL_IncTick`. TIM16: `HAL_TIM_IRQHandler(htim16 0x20000788)`. EXTI0_1 / 2_3 / 4_15: clear
SLP_IN_STOP, `HAL_GPIO_EXTI_IRQHandler` for lines 0 / 2+3 / 5. DMA1_Channel1:
`HAL_DMA_IRQHandler(hadc.DMA_Handle)` (IRQ disabled). ADC_COMP: `HAL_ADC_IRQHandler(hadc 0x2000091C)`.
LPTIM1: `HAL_LPTIM_IRQHandler(hlptim 0x20000BB0)`. RTC: `HAL_RTC_IRQHandler_(hrtc 0x200008AC)`
(dead; RTC never initialised). BD0085's DMA1_Channel2_3 handler and the dead WS2812 TIM1-CH2 DMA
MSP code (fn_08004670 / fn_08006D58 / fn_08004A1C) have no counterpart in my function list (the
vector for IRQ 10 is Default_Handler here).

## Delays

`delay_loop(n)` = n x `delay_unit` (44-iteration nop loop, a few us at 48 MHz). Same as BD0085.

## Testing

- `tools/equiv.py src/system.c -n 2000`: all OK except two KNOWN (random handle pointers into
  flash, see args_system.py).
- `tools/system_cov.py`: init, boot + 300 superloop passes (all three modes, vdd averaging,
  20 ms task), full STOP/wake (EXTI and LPTIM wakes, refused STOP, IWDG error, post-wake PA0/PF1),
  clocks with HAL error statuses, board_init, long delays: all 0 differing.
- `tools/boottrace.py build/x_sys --csrc "src/rt.c src/system.c"`: identical traces. With
  --ticks 15000 both builds reach enter_sleep at ~3.8 s and then fault identically in
  HAL_DMA_DeInit (hdma_adc set up from random ADC/DMA reads: a harness artefact); seeds 2 and 4
  fault identically in HAL_ADC_Start_DMA during boot.

## Open questions

- Colour assignment of the RGB LED pins and the display-bus segment map (display module).
- PF0 / PF3 roles; why both read low live.
- What fn_08006244 (per-ms after a vdd sample) and fn_08000AE4 (20 ms, mode 0) do (modes module).
- 0xF6 = 0 at boot here vs 2 on BD0085: the mode-0 sleep timeout depends on 0xF6 (BD0085:
  3000 ms when 0xF6 == 0, else 20000), so this board likely uses the short timeout after boot.
