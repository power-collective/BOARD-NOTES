# system module notes (src/system.c)

Everything below is read from the code (src/fw.S) and checked against
`../live_snapshot_2026-12-12.txt` where the snapshot shows it. Addresses are stock addresses.

## Boot sequence

1. `Reset_Handler` 0x080000D4 -> `SystemInit` -> ARMCC `__main`: `__scatterload` (LZ-decompresses
   `.data` to 0x20000000..0x20000763, zeroes `.bss` up to 0x200011B7).
2. `main` 0x08000210: copies the 48-word vector table from 0x08000000 to 0x20000000 and sets
   `SCB->VTOR = 0x20000000` (vendor habit; nothing patches the SRAM copy), calls app_main.
3. `app_main` (fn_08006e20, no prologue, never returns):
   - `HAL_Init` (SysTick 1 ms), `board_init`, `delay_loop(20)`;
   - `g_puff_total (0x20000114) = cfg_load()` -- the cumulative value from the 0x0800F000 record
     (word +4 if the 0x55AA55AA / 0x12345678 markers match and it is > 100000, else 0); live:
     4 034 521 (BD0073 notes: cumulative puff ms);
   - `HAL_NVIC_DisableIRQ(9)`: the ADC DMA (ch1, circular) runs without interrupts (live ISER
     0x00221000 = IRQ 12, 17, 21 only);
   - defaults: 0xEC |= bit3, &= ~bit0; `g_mode = 2`; 0x11E = 0; 0x108 = 0; `g_idle_ms = 13000`;
     heaters 0 %; 0x17D = 1;
   - 10 battery samples, 20 delay units apart: `g_vdd_mv = vdd_mv()`,
     `g_batt_pct_now = fn_08000878(mv)` (index into the 3703..4337 mV ladder x 5 = 0..100 %),
     `g_batt_pct_max` keeps the highest;
   - more defaults: 0x118 = 0x11A = 0, `g_vdd_idx = 0`, 0xF6 = 2, 0x128 = 7000, 0x130 = 36000,
     0x21A = 0, 0xE8 &= ~bit3; `pls_init`, `pls_fill(0)` (blank LED frame); 0xF0 |= bit3.
4. Superloop (below).

`board_init` 0x080065D4 (also after every wake): `reset_cause_capture` (RCC_CSR[31:24] ->
0x20000180, then RMVF; write-only, so it reads 0 after a wake) -> `SystemClock_Config` ->
`iwdg_init` -> `gpio_init` (fn_08005904) -> `delay_loop(200)` -> fn_08000874 (empty stub) ->
fn_080068b8 (TIM3 PWM, heaters) -> `tim16_init` -> fn_08000244 (ADC + DMA ch1) -> `lptim_init`.

## Clock tree

- HSI at 24 MHz (factory trim halfword 0x1FFF0F10 & 0x1FFF | HSI_FS 24 MHz) -> PLL x2 ->
  SYSCLK = HCLK = PCLK = 48 MHz, flash latency 1. Live: RCC CFGR 0x12 (SW = SWS = PLL),
  SysTick RVR 47999.
- LSI on (IWDG, and LPTIM via CCIPR.LPTIMSEL = LSI). No HSE / LSE. SYSCFG and PWR clocks on.
- TIM16: PSC 47, ARR 1000 -> 1 MHz count, update every 1.001 ms, IRQ priority 3 (live PSC 0x2F
  ARR 0x3E8, IPR prio 0xC0).
- TIM3 (other module): PSC 37, ARR 499 -> 48 MHz / 38 / 500 = 2.53 kHz heater PWM.
- IWDG: LSI / 32, reload 4000 -> ~3.9 s (live PR 3, RLR 0xFA0).
- LPTIM1: LSI / 128 = 256 Hz, IRQ priority 1 (live CFGR 0xE00, IER 2 = ARRMIE left from sleep).
- Sleep: SYSCLK switched to HSI 24 MHz, PLL off (`SystemClock_Config_sleep`); STOP with the
  low-power regulator; PWR_CR1.VOS (bit 9) set during the STOP loop, cleared after.

## g_flags (0x200000CC) tick scheme

All set in fn_08004c50 = `HAL_TIM_PeriodElapsedCallback` (TIM16 update, 1.001 ms; the handle is
not checked, TIM16 is the only timer with an update IRQ):

| bit | period | consumer |
|---|---|---|
| 0 (0x01) | every tick | the mode handlers / UI code (1 ms flag; boottrace uses it as the idle hook) |
| 5 (0x20) | every tick | app_main: one `vdd_mv()` sample into `g_vdd_hist[8]` (0x20000868); every 8th sample the 8 are averaged into `g_vdd_mv` (0x20000138, mV, live 4377), then fn_08001a10 (-> fn_08005698) |
| 6 (0x40) | every 20 ticks (`g_tick20_div` 0x20000146) | app_main: `HAL_IWDG_Refresh`; in mode 0 with 0x16A != 4 also `fn_080008a0(1)` |

The same callback also keeps:
- `g_idle_ms` (0x200000F8) ++ every tick, reset to 0 while PA5 is high (and the puff counter is
  not saturated). The mode-0 handler puts the board to sleep when it exceeds 20000, or 3000 when
  0xF6 == 0 (fn_08005ed0 at 0x0800636C..0x08006394). app_main starts it at 13000 (already past
  3000), so an untouched board sleeps within seconds of power-up: in the emulated boot
  (tools/boottrace.py) fn_0800660c is entered after ~2.9 s, as soon as the boot mode hands over
  to mode 0; at most ~7 s (20000 - 13000) if 0xF6 stays non-zero.
- `g_puff_ms` (0x2000010C): PA5 high -> ++ (saturates at 65000), PA5 low -> 0.
- `g_ms_e8b2` (0x20000110, u16) ++ while 0xE8 bit2 is set.

## app_main loop and mode dispatch

```
for (;;) {
    switch (g_mode /*0x200000F4*/) { 0: fn_08005ed0; 1: fn_080050f0; 2: fn_08001d6c; }
    if (g_flags & 0x20) { clear; vdd sample / 8-average; fn_08001a10(); }
    if (g_flags & 0x40) { clear; IWDG refresh; if (0x16A != 4 && g_mode == 0) fn_080008a0(1); }
}
```
Mode 2 is the boot mode; mode 0 is the idle mode (it holds the sleep trigger and calls
fn_0800660c); the handlers set `g_mode` themselves. (Meaning of modes 1/2 beyond that: modes
module.) The IWDG is refreshed only from this loop (every 20 ms) and from the STOP loop.

## gpio_init (fn_08005904) pin table

Clocks: GPIOA, GPIOB, GPIOF, ADC. One init struct is reused, so unset fields keep earlier values.

| pin | mode | level / pull | role (from the code) |
|---|---|---|---|
| PB0 | AF1 push-pull | - | TIM3_CH3 heater A PWM (sleep: output high) |
| PB1 | AF1 push-pull | - | TIM3_CH4 heater B PWM (sleep: output high) |
| PB6 | output PP | high (written second) | PLS916H line |
| PB7 | output PP | high (written first) | PLS916H line |
| PA5 | input | pull-down | puff sensor, active high (tick counts it; EXTI rising wake) |
| PF3 | input | pull-up | active-low input; STOP refused while low; EXTI falling wake |
| PF0 | input | pull-up | active-low input; STOP refused while low; EXTI falling wake |
| PA7 | analog | - | ADC ch7 |
| PA6 | analog | - | ADC ch6 |
| PA2 | analog | - | ADC ch2 (reads full scale live); EXTI both-edge wake in sleep |
| PA8 | output PP | low | unknown enable; driven HIGH in sleep (park + wake-pin config) |

Pins not touched by gpio_init but set by other code: PA0 and PF1 (fn_08001cdc makes them
inputs before STOP; fn_08001134 drives both high after a wake if 0xF0 bit3 is set), PA13/PA14
(SWD, see below).

**The outputs held low in the live snapshot are the sleep park state.** Live MODER/ODR:
PA1, PA3, PA4, PA9, PA10, PA11, PA12, PA15, PB2, PB3, PB4, PB5, PB8 are outputs driven low,
which is exactly `sleep_park_pins` (fn_0800243c) minus the pins gpio_init reconfigures; gpio_init
does not restore them after a wake, so they stay parked outputs for the rest of the power-on.
So the board had already slept and woken at least once when the snapshot was taken. Likewise the
EXTI configuration in the snapshot (RTSR 0x24 = lines 2, 5; FTSR 0x0D = lines 0, 2, 3; IMR
0x2008002D; EXTICR1 0x02000002 = lines 0 and 3 on port F) is the sleep wake set-up, left armed
(only the NVIC lines are disabled after wake, so PR bit 2 and ISPR IRQ6 pend from PA2 edges).
PF2 is parked "output low" too but reads 1: PF2 is NRST on this part, so the GPIO setting has no
effect (live MODER F = 0x10, ODR 0, IDR 1).

## Sleep: fn_0800660c (enter_sleep)

Called from the mode-0 handler after it zeroes `g_idle_ms`.

1. ADC DMA de-init, DMA clock off, `delay_loop(10)`, DMA reset pulse; ADC de-init, ADC clock off.
2. TIM16 IRQ off, `HAL_TIM_Base_DeInit(htim16)`, TIM16 clock off.
3. `HAL_TIM_PWM_Stop(CH3)`, `(CH4)`, `HAL_TIM_PWM_DeInit` on the handle at **0x200007A4**, then
   TIM1 clock off. That handle is never initialised (all zero live: Instance = NULL), and the
   heaters are on TIM3 (handle 0x200007E4), which is left running. This is a BD0053 leftover
   (BD0053's heaters are TIM1 CH3/CH4). With Instance = 0 the HAL reads and writes
   addresses 0x00..0x44 (the flash alias). That is harmless on hardware (the board evidently
   wakes up fine), but the emulator does not map it. TIM3 stops anyway in STOP, and PB0/PB1 are
   taken over as GPIO outputs driven high next.
4. `SystemClock_Config_sleep`; **pin park** (fn_0800243c): push-pull outputs, one at a time,
   PB8 PB7 PB6 PB5 PB4 PB3 PB2, PA15 PA12 PA11 PA10 PA9 low, **PA8 high**, PA4 PA3 PA1 PA0 low,
   PF2 low; **wake pins** (fn_08004da0): PA0/PF1 to inputs (fn_08001cdc), PA8 high, PB0/PB1
   outputs high, EXTI PR cleared for lines 3, 0, 5, 2, then
   - PF3 EXTI **falling**, pull-up (line 3, EXTI2_3 IRQ)
   - PF0 EXTI **falling**, pull-up (line 0, EXTI0_1 IRQ)
   - PA5 EXTI **rising**, pull-down (line 5, EXTI4_15 IRQ) -- puff
   - PA2 EXTI **both edges**, no pull (line 2, EXTI2_3 IRQ)
   - NVIC IRQ 5, 6, 7 enabled, priority 1.
   Then `0xE4 |= SLP_IN_STOP (bit4)` and `swd_pins_off` (PA14, PA13 -> floating inputs).
5. STOP loop, while bit4 is set:
   `HAL_ResumeTick`; PWR clock on; PWR_CR1 |= VOS; LPTIM: CR.ENABLE off/on, `delay_loop(10)`,
   CR.SNGSTRT, IER.ARRMIE, ARR = 0x66 (102 / 256 Hz = **0.398 s** single shot);
   if PA5 == 0 and PF3 == 1 and PF0 == 1: `HAL_PWR_EnterSTOPMode(LPR, WFI)`, else clear bit4
   (an input is active: do not sleep); `HAL_SuspendTick`; `HAL_IWDG_Refresh` (Error_Handler on
   failure).
   - An EXTI interrupt (any of the four wake pins) clears bit4 in its handler, so the loop ends.
   - An LPTIM wake (IRQ17 -> HAL_LPTIM_IRQHandler clears ARRM, empty callback) leaves bit4 set:
     the loop just refreshes the watchdog and stops again. This is the **IWDG-in-sleep**
     scheme: the IWDG keeps running in STOP (~3.9 s), and the core wakes every 0.4 s to refresh it.
6. After the loop: VOS off, EXTI IRQs 5/6/7 off (EXTI lines stay armed), `board_init` (full
   clock / IWDG / GPIO / TIM / ADC / LPTIM re-init), clear 0xE4 bit3, zero 0x200000E0 and
   0x200001AC (both write-only in this image), `swd_pins_on` (PA13/PA14 back to AF0), and if
   0xF0 bit3 is set: fn_08001134 (PA0 and PF1 outputs high).

**RTC role: none.** `hrtc` (0x20000888) is never initialised (zero live, RCC BDCR 0, RTC IRQ not
enabled); `RTC_IRQHandler` is dead vendor code. The only sleep timer is LPTIM1.

## SWD: why the board was silent until power-cycled

`swd_pins_off` turns PA13 (SWDIO) and PA14 (SWCLK) into plain floating inputs just before the
STOP loop, and only `swd_pins_on` at the very end of the wake path gives them back to the
debug port (AF0). While the board sleeps (the normal state of an idle device: a few seconds after
power-up, and 3..20 s of inactivity after each use), there is no SWD at all. The core also wakes every 0.4 s
on LPTIM to refresh the watchdog, but that wake does not restore the pins. Even if it did, it
would be awake for only a few microseconds, and DBGMCU_CR is 0 (no DBG_STOP).
Only an EXTI wake (PF0/PF3 low, PA5 high = puff, or a PA2 edge) restores SWD, and it stays only until the next
idle timeout. Cutting the supply resets the chip: PA13/PA14 come up in their SWD reset function,
and the board stays awake only for the boot mode plus the idle timeout (~3 s in emulation, at
most ~7 s), so a probe has a short window after power-up (longer while the board is kept busy). To debug for longer: attach under reset / within that window and halt, or
keep PA5/PF0/PF3 active. (The IWDG keeps running while halted unless DBGMCU freezes it.)

## The TIM16 MSP / DMA1 channel 2 mystery

- fn_08004634 = `HAL_TIM_Base_Init`; it calls fn_08004670 = `HAL_TIM_Base_MspInit` (user MSP),
  which compares the **handle address** with 0x20000BC8 and only then calls fn_08006d58. tim16_init
  passes htim16 = 0x20000764, so **for TIM16 the MSP does nothing.**
- fn_08006d58 (application MSP body) sets up DMA for a TIM handle at 0x20000BC8: DMA + SYSCFG
  clocks on; DMA handle 0x20000C08 = DMA1 channel 2, memory -> peripheral, memory increment,
  peripheral half-word, memory byte, **circular**, very high priority; fn_08002f64 =
  `HAL_DMA_ChannelMap(hdma, 0x0C)` = request **TIM1_CH2** (SYSCFG_CFGR3 bits 12:8); linked
  as `htim->hdma[TIM_DMA_ID_CC2]` (+0x28) with `hdma->Parent = htim`; `HAL_DMA_Init`.
- fn_08004a1c = `HAL_TIM_PWM_PulseFinishedCallback` (user override, called from
  HAL_TIM_IRQHandler): for that same handle, `TIM->CCR2 = 0` and fn_08004b44 =
  `HAL_TIM_PWM_Stop_DMA(htim, TIM_CHANNEL_2)`.
- `DMA1_Channel2_3_IRQHandler` -> `HAL_DMA_IRQHandler(htim_ws.hdma[2])` (0x20000BF0).

That is the standard **WS2812-style LED strip driver on TIM1 CH2 + DMA** (byte pattern ->
CCR2 per bit, stop and zero CCR2 at end of frame). In this image, nothing initialises the handle
at 0x20000BC8 (no TIM1 init exists, and it is all zero in both SRAM dumps). So the MSP never
matches, the callback never fires, DMA ch2 is never configured (live DMA ISR shows only ch1), and
`DMA1_Channel2_3_IRQ` is never enabled. It is dead code from the vendor's shared code base. This
board drives its LEDs with the PLS916H on PB6/PB7 instead. `fw_ram.h` calls 0x20000BC8 a "DMA1
channel 2 handle": it is the TIM handle, and the DMA handle is 0x20000C08.

## Other handlers

- SysTick: `HAL_IncTick` only. TIM16: `HAL_TIM_IRQHandler(htim16)` -> fn_08004c50.
- EXTI0_1: clear SLP_IN_STOP, `HAL_GPIO_EXTI_IRQHandler(line 0)`. EXTI2_3: same, lines 2 and 3.
  EXTI4_15: same, line 5. (HAL clears PR; the callback is the empty weak one.)
- DMA1_Channel1: `HAL_DMA_IRQHandler(hadc.DMA_Handle)`, disabled in NVIC by app_main.
- ADC_COMP: `HAL_ADC_IRQHandler(hadc)` (IRQ12 enabled live; ADC IER 0x90 = AWD | OVR).
- LPTIM1: `HAL_LPTIM_IRQHandler(hlptim)`. RTC: `HAL_RTC_IRQHandler_(hrtc)` (dead).

## Delays

`delay_loop(n)` = n x `delay_unit` (44 iterations of a 5-instruction nop loop: roughly 300 CPU
cycles with branch and flash wait-state cost, i.e. ~6 us at 48 MHz, ~12 us at 24 MHz during the
sleep sequence; not measured). `delay_loop(200)` in board_init is therefore on the order of 1 ms,
not 200 ms as BD0073's notes call it.

## Open questions

- PA8's function (low awake, high asleep), PF3 vs PF0 (which is the button, and is either one a
  charger-status line?), PA0/PF1 (driven high after wake when 0xF0 bit3 is set): other modules.
- What 0x128 = 7000 and 0x130 = 36000 limit (set at boot, used by the mode-0 handler).
