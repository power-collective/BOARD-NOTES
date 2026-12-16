# system module: boot, main loop, clocks, sleep, ticks, interrupt entry

Everything below is read from the stock disassembly (`src/fw.S`) and verified by emulation
(`tools/equiv.py`, `tools/system_cov.py`). No hardware was touched. Addresses are stock.

## Boot sequence

```
Reset_Handler 080000D8 -> SystemInit 08007EF0 (HSI trim from 0x1FFF0F04, VTOR = 0x08000000)
  -> __main 080000C0 / __scatterload (RW 0x6F8 B decompressed to 0x20000000, ZI 0x14A0 B zeroed)
  -> main 0800020C: copy 48 vectors 0x08000000 -> 0x20000000, SCB->VTOR = 0x20000000
  -> app_main 08008D40 (never returns)
```

`app_main` init, in order:

1. `HAL_Init()` (SysTick 1 ms, priority grouping, `HAL_MspInit` empty).
2. `clocks_init()` (really the whole MX bring-up, see below).
3. `PA8 = 0`; `HAL_NVIC_DisableIRQ(9)` (DMA1_CH1: the ADC DMA IRQ is enabled again only after a
   STOP wake, so during normal boot the ADC conversion-complete interrupt never runs).
4. `g_batt_pct16 = 0`, `ram_0280 = 0`, `g_misc_flags &= ~8`, IWDG refresh, `ram_0164 = 0`,
   **`g_mode_flags |= MF_INTRO`** (bit 2: the four app tasks are held), IWDG refresh,
   `nvm_find_latest()`, IWDG refresh, `g_misc_ctr16 = 0`, 0x14 bytes at 0x200007A0 cleared
   (the boot-settle / intro counters).
5. **Warm-restore rule.** If `g_reset_flags & (1 << 29)` (RCC_CSR.IWDGRSTF, captured and
   cleared by `reset_cause_capture()` inside `clocks_init`) AND `*(u32 *)0x200010D0 == 0x55AA55AA`
   AND `*(u32 *)0x200010EC == 0x12345678` (the RAM copy of the NVM record, which `nvm_load` fills
   at 0x200010B0 + 0x20.. and which survives a watchdog reset because SRAM is not cleared), then:
   `g_batt_pct16 = g_nvm_pct (0x20000450, 16-bit)`, `g_mode = g_nvm_mode (0x20000454)`,
   `ram_0380 = g_nvm_f3`, `ram_0370 = g_nvm_f4`, and **`MF_INTRO` is cleared** (no intro, tasks run
   at once). Nothing is written to flash. A watchdog trip is therefore nearly invisible.
   Otherwise (cold boot, or stale record): `g_mode = 1`, `batt_sample_task()` (which **blocks
   until `g_boot_ticks` reaches 200 TIM16 ticks = 800 ms after the timers started**, then takes
   the first gauge reading), `g_nvm_pct = 0`, `g_batt_pct16` clamped to 100, `nvm_load(latest
   record)`, `nvm_write()` (one flash record per cold boot), `ram_043f = g_batt_pct16 / 10`.
6. `ram_033c = ram_033e = 0`, `g_batt_idx = 0`, `g_display_timeout = 7000`,
   `g_display_timeout2 = 36000`, `ram_0280 = 0`, **UI state 4** (boot screen),
   `g_sys_flags |= SF_STARTUP` (bit 5: the 50-tick startup timer in the TIM16 callback runs),
   `bl_on()` (PA4 high), `ram_0244 = 0`, `ram_0350 = 0`.

Note: the MF_INTRO bit set in step 4 is what the README called "suspended". It is the boot/intro
phase; on a cold boot something outside this module (ui_state4_boot, presumably) clears it.

## Main loop (`app_main`), exact order per iteration

1. `HAL_IWDG_Refresh(hiwdg)`.
2. If `!(g_mode_flags & MF_INTRO)`: `button_task()`, `ui_housekeeping()`, `session_task()`,
   `pod_power_task()`.
3. UI switch on `g_ui_state8` (byte at 0x20000324): 0 `ui_home`, 1 `ui_state1`, 2 `ui_state2`,
   4 `ui_state4_boot`, 7 `ui_state7`, 8 `ui_battery_screen`; 3, 5, 6 and >= 9 do nothing.
4. If `g_tick_flags & TF_TICK` (bit 0, set by the TIM16 ISR at 250 Hz, so this block runs at most
   every 4 ms, not "every 8 loops"): clear it; `fn_08001bb4()`; `g_batt_cycles++`;
   `g_batt_samples[g_batt_idx] = battery_read()`; if the sample is **> 2400 mV** the index
   advances (lower samples are overwritten by the next one); when 8 samples are kept
   (`g_batt_idx >= 8`): `g_batt_avg_mv = sum / 8` (so a new average every 8 ticks = 32 ms), index
   reset, and the pod watchdog: while `g_flags` bit 1 (pod present) `g_pod_idle16++`; when it
   exceeds **60** (60 averages ~ 1.9 s without a frame; the USART2 ISR resets the counter) the pod
   is declared gone: `ram_00cc = 0`, `ram_01a0 = 0`, `g_pod_pct = 0`, `g_flags &= ~2`,
   `g_pod_idle16 = 0`, `ram_029c = 0`, `g_rx_frame` and `g_rx_buf` (0x14 B each) cleared,
   `ram_0354 = ram_0356 = 0`, `g_link_stats[0x1A] = 0`, `ram_0368 = 0` unless it is 2,
   `g_batt_mv16 = 0`, then with no charger (`g_charger_flag == 0`): `g_link_stats[0x20] = 0`,
   `ram_01e7 = 6`; with charger: `g_link_stats[0x20] = 3`, `ram_0368 = 0`, `g_batt_pct16 = 0`,
   `ram_01e7 = 8`; finally **UI state 2**, `ram_0280 = 0`, `bl_on()`.
5. If `g_wdg_flags & WF_KICK` (bit 2, set every tick): clear it, `HAL_IWDG_Refresh`.
6. `fn_080028c4()` (display rectangle-queue flush).

Periods: the loop itself is free-running (sub-millisecond when nothing draws); everything
timed hangs off the 250 Hz tick flags.

## Clock tree

`SystemClock_Config` (08007A00, byte-identical to BD0053 / XF0013MB):
- `RCC->APBENR2 |= SYSCFGEN`, `RCC->APBENR1 |= PWREN` (each followed by a read-back).
- `HAL_RCC_OscConfig`: HSI on, `HSICalibrationValue = (*(u16 *)0x1FFF0F10 & 0x1FFF) | 0x8000`
  (factory trim, 24 MHz select), HSIDiv 1, LSI on, PLL on from HSI (x2 fixed on this part).
- `delay_loop(5)` (~30 us), then `HAL_RCC_ClockConfig(SYSCLK = PLL, HPRE = /1, PPRE = /1,
  FLASH_LATENCY_1)` -> SYSCLK = HCLK = PCLK = **48 MHz**, one wait state.
- `HAL_RCCEx_PeriphCLKConfig(LPTIM <- LSI)`.
- Live registers agree: `RCC_CR = 0x03000500` (HSI + PLL ready), `SysTick RVR = 47999`.

`clock_to_hsi` (08007AE0), before STOP: `HAL_RCC_ClockConfig(SYSCLK = HSI, /1, /1, latency 1)`
first, then `HAL_RCC_OscConfig` with the same HSI trim, LSI on, **PLL off**. The core then runs
at 24 MHz until `clocks_init` is re-run after the wake (so `delay_loop` inside `enter_stop` is
twice as long as the numbers below).

`clocks_init` (08007B5C, misnamed: it is the whole bring-up, also re-run after every wake):
`reset_cause_capture` -> `SystemClock_Config` -> `iwdg_init` (LSI/32, reload 4000, ~3.9 s) ->
`gpio_init` -> `delay_loop(200)` (~1.1 ms) -> `tim16_init` -> `tim17_init` -> `adc_init` ->
`uart2_init` -> `spi1_init` -> `spi2_init` -> `fn_08006584` -> `lcd_init` ->
`g_rect_queue_ptr (0x2000042C) = 0x20000C04; fn_08006c00(0x20000C04)` (queue header
{0, 0, 0, 60}) -> `lptim_init`.

## Timers

| timer | PSC | ARR | rate | IRQ prio | role |
|---|---|---|---|---|---|
| TIM16 | 47 | 3999 | 250 Hz (4 ms) | 1 | application tick (below) |
| TIM17 | 23 | 199 | 10 kHz (100 us) | 1 | `pod_link_task()` only |
| LPTIM1 | LSI/128 (CFGR 0xE00) | 0x66 per STOP round | ~0.4 s single-shot | 1 | STOP wake-up for the IWDG refresh |
| SysTick | 47999 | | 1 ms | | `HAL_IncTick` only |
| TIM1 | | | | | clocked, IRQ vector present, never started |

Both TIM16 and TIM17 end in `HAL_TIM_PeriodElapsedCallback(htim)`, which tests `.Instance`:

**TIM17 (10 kHz):** `pod_link_task()` and nothing else.

**TIM16 (250 Hz), in order:**
- while `g_sys_flags & SF_STARTUP` (bit 5): `g_startup_ctr++`; when **> 50** (200 ms): reset it,
  clear SF_STARTUP, set SF_STARTUP_DONE (bit 4).
- `g_tick_flags |= 0x40`; `g_tick_ctr16++`; `g_tick_seen = 1`; `g_wake_ticks++`;
  `g_hold_ticks++`; `g_up_ticks++`.
- `g_boot_ticks` (0x200007A6) counts 0..200 (800 ms after boot); once there, while MF_INTRO
  `g_intro_ticks (0x200007A2)++`, else `g_intro_ticks = g_intro_ticks2 (0x200007A4) = 0`.
- `g_hold_ticks = 0` unless `g_hold_src (0x2000035C) != 0`.
- `g_nobatt_ticks++` while `g_batt_mv16 == 0`.
- `g_ticks_a++`, `g_ticks_b++`, `g_screen_ticks (0x20000228)++`.
- flags: `g_tick_flags |= 1` (TF_TICK, the main-loop battery sampler), `g_tick_flags2 |= 1`,
  `g_sys_flags |= 1`, `g_wdg_div++`, **`g_idle_ctr++`** (the sleep timer: 1900 ticks = 7.6 s),
  `g_tick_flags3 |= 1`, `g_tick_flags |= 2`, `g_tick_flags |= 0x80`, `g_tick_flags2 |= 2`,
  `g_misc_ctr16++`.
- `g_wdg_div >= 1` is always true: `g_wdg_flags |= WF_KICK`, `g_wdg_div = 0` (so app_main
  refreshes the IWDG twice per loop whenever a tick happened; the divider is a leftover).
- **Button sampler, PA0 (pull-up, active low):** low -> `g_btn_high_ticks = 0`,
  `g_btn_low_ticks++` saturating at 65000; high -> `g_btn_low_ticks = 0`, `g_btn_high_ticks++`.
  `button_task` reads these (README: thresholds 5/10/13 ticks = 20/40/52 ms).
- while `g_tick_flags & 0x10`: `g_flag4_ticks++`.

Nothing in the callback touches a peripheral except the PA0 read.

## gpio_init pin table (run mode)

| pin | mode | pull | speed | role |
|---|---|---|---|---|
| PA4 | input | none | high | load unknown, not the backlight (bench 2026-12-02); `bl_on()` makes it output high ([decomp/src/display.c:633](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/display.c#L633)) |
| PA13 | AF0 | none | high | SWDIO (kept) |
| PA14 | AF0 | none | high | SWCLK (kept) |
| PA0 | input | **pull-up** | high | button, active low |
| PA11 | input | **pull-up** | high | charger status, active low (STOP is gated on it) |
| PA5 | analog | none | | battery sense, ADC ch5 |
| PA6 | output PP | none | high | pod power switch (`pod_power_off()` right after: low) |
| PB4, PB5, PA15 | output PP | none | very high | LCD control lines (DC/CS/RESET class) |
| PB3 | AF0 | none | high | SPI1_SCK |
| PA12 | AF0 | none | high | SPI1_MOSI (the README's "PB6/PB7" is wrong for this image) |
| PF1 | output PP, **driven low** | none | high | |
| PB0 | output PP, **driven low** | none | high | |

Clocks enabled first: GPIOA, GPIOB, GPIOF (IOPENR 0x23) and ADC (APBENR2 bit 20).
`PA8` is driven low by app_main right after `clocks_init` (it is set up as an output inside
`lcd_init`/display code, not here).

## STOP entry / exit (`enter_stop`, called by `ui_home`)

Entry conditions live in `ui_home` (README): `g_idle_ctr >= 1900` (7.6 s) or `g_hold_ctr >= 11`,
unless `g_flags` bit 6 (sleep inhibit).

1. `delay_loop(50)` (~0.3 ms).
2. `HAL_DMA_DeInit` x3 (0x200012C0 ADC DMA, 0x200015C8 SPI RX DMA, 0x2000160C SPI TX DMA);
   `RCC->AHBRSTR` DMARST pulse; `AHBENR.DMAEN = 0`; `delay_loop(10)`.
3. `HAL_ADC_DeInit(hadc)` (-> ADC_ConversionStop 08000454 / ADC_Disable 08000572, both with a
   2 ms HAL_GetTick timeout); `APBENR2.ADCEN = 0`.
4. `HAL_SPI_DeInit(hspi2 0x20001578)`, `HAL_SPI_DeInit(hspi1)`; `APBENR2.SPI1EN = 0`;
   `APBENR1.SPI2EN = 0`.
5. `HAL_NVIC_DisableIRQ(28)`, `HAL_UART_DeInit(huart2)`, `APBRSTR1.USART2RST` pulse,
   `delay_loop(5)`, `APBENR1.USART2EN = 0`.
6. `HAL_NVIC_DisableIRQ(21)`, `HAL_TIM_Base_DeInit(htim16)`, `APBENR2.TIM16EN = 0`;
   `HAL_NVIC_DisableIRQ(22)`, `HAL_TIM_Base_DeInit(htim17)`, `APBENR2.TIM17EN = 0`.
   (TIM16 off means g_idle_ctr and every other tick counter freezes while asleep.)
7. `clock_to_hsi()` (24 MHz, PLL off).
8. `gpio_lowpower_exti()`, park states and wake sources, in order:
   - PA8 output **high** (then, a few lines later, re-made input pull-down: the high is
     transient); `bl_on()` (PA4 high, so whatever PA4 drives stays powered in STOP; it is not the backlight); `pod_power_off()`
     (PA6 low, pod struct [6..7] = 0);
   - PA2 input no pull (pod UART line, so the pod can pull it);
   - inputs pull-down: PF3, PA1, PA5 (battery sense), PA7, PA8, PA9, PA10, PB2;
   - outputs, very high speed: **PB0 high**, PA15 low, PB4 low, PB5 low, PB3 low (SPI1 SCK),
     PA12 low (SPI1 MOSI), **PF1 high** (PB0/PF1 were low in run mode);
   - inputs pull-down: PB8, PB6, PB7, PF0;
   - `EXTI->PR = 0x800, 8, 1` (stale pending lines 11, 3, 0 cleared);
   - **PA11 EXTI falling, pull-up** (charger plugged in);
   - **PA0 EXTI falling, pull-up** (button press);
   - **PA3 EXTI** no pull: **rising** only if a pod is present (`g_flags` bit 1), else **both
     edges** (pod line activity / pod insertion);
   - `EXTI2_3` IRQ enabled + priority 1 **only if `g_hold_ctr < 11`** (i.e. not when the sleep
     was forced by a long button hold: a held pod cannot wake it then); `EXTI0_1` and `EXTI4_15`
     IRQs enabled, priority 1.
9. `g_sys_flags |= SF_IN_STOP`; `delay_loop(50)`; `fn_08006d20()` = **SWD pins PA14/PA13 to
   floating inputs** (no debugger attach while asleep); `HAL_ResumeTick()`.
10. Loop while `g_sys_flags & SF_IN_STOP`:
    - `APBENR1.PWREN = 1` (+ read-back); `PWR->CR1 |= VOS (bit 9)`;
    - LPTIM1: `CR.ENABLE = 0`, `CR.ENABLE = 1`, `delay_loop(20)`, `CR.SNGSTRT = 1`,
      `IER.ARRMIE = 1`, `ARR = 0x66` (102 / 256 Hz = 0.4 s; note ARR is written after the start,
      which the HAL would not do, and no ARROK wait);
    - **if PA11 reads 1 (no charger): `HAL_PWR_EnterSTOPMode(LOWPOWERREGULATOR_ON, WFI)`**
      (SLEEPDEEP, WFI); **else clear SF_IN_STOP** (charger present: never actually sleeps);
    - `HAL_IWDG_Refresh` twice (the second one's status goes to Error_Handler).
    So an LPTIM wake every ~0.4 s just refreshes the ~3.9 s watchdog and sleeps again; only an
    EXTI handler (or a charger on PA11) ends the loop. The README's "won't sleep while PA0 is
    held" is not in this function: the gate is PA11, the button is only an EXTI wake source.
11. After the loop: `HAL_SuspendTick`; `PWR->CR1 &= ~VOS`; `HAL_NVIC_DisableIRQ(5, 6, 7)`;
    **`clocks_init()`** (full re-init incl. 48 MHz, IWDG, all peripherals, LCD);
    `HAL_NVIC_EnableIRQ(9)` (ADC DMA, see boot step 3); `bl_on()`; `g_sys_flags &= ~4`;
    `ram_0320 = ram_03c4 = g_wake_ticks = ram_0180 = g_idle_ctr = 0`; if `g_pod[8] == 0x80`
    clear 8 bytes at 0x2000010A (pod_power_task state); `g_link_flags &= ~8`; `fn_08006cd0()` =
    SWD pins back to AF0.
12. Post-wake UI: if `SF_WOKE` (bit 7, set by every EXTI handler): `g_screen_ticks = 500`
    (2 s) if PA11 is low (charger) else `30000` (120 s). Otherwise (woke only because PA11 was
    low in the loop): `g_screen_ticks = 0` and `ram_07d4 = 3` if `g_charger_flag` else 0.
    Then **UI state 0** (home), `ram_0280 = 0`, and if SF_WOKE: `SF_STARTUP | SF_STARTUP_DONE`,
    `g_startup_ctr = 0`.

### Wake handlers' side effects

| IRQ | line | actions |
|---|---|---|
| EXTI0_1 | PA0 button | `SF_IN_STOP` off, `g_tick_flags |= 4` (button wake), `SF_WOKE`, then `HAL_GPIO_EXTI_IRQHandler(1)` (clears PR, empty callback) |
| EXTI2_3 | PA3 pod line | `HAL_GPIO_EXTI_IRQHandler(8)`, `(4)`; `SF_IN_STOP` off; `g_tick_flags &= ~4`; **`uart_rearm_rx()`** (PA2 back to the UART, RX restarted); `SF_WOKE`; `SF_STARTUP` |
| EXTI4_15 | PA11 charger | `HAL_GPIO_EXTI_IRQHandler(0x800)`; `g_charger_flag = 0`; `g_tick_flags &= ~4`; `g_hold_ctr = 0`; `SF_IN_STOP` off; `g_tick_flags &= ~4` again; `SF_WOKE` |

The EXTI IRQs are enabled only inside `enter_stop`, which is why they looked unconfigured live.

## delay_loop calibration

`delay_inner` (08008BAA): `for (u8 i = 0; i < 44; i++) nop;` -- per iteration nop(1) + adds(1) +
uxtb(1) + cmp(1) + blt taken(2) = 6 cycles, 44 iterations + entry/exit ~ 270 cycles.
`delay_loop(n)` adds ~8 cycles of call overhead per iteration: **~278 cycles = 5.8 us per count
at 48 MHz** (11.6 us at 24 MHz inside enter_stop). Zero-wait-state assumption; with the one
flash wait state at 48 MHz the real figure is somewhat longer (~7 us). Uses:

| call | where | ~time @48 MHz |
|---|---|---|
| 5 | SystemClock_Config (PLL settle), USART2 reset pulse | 29 us |
| 10 | DMA clock off | 58 us |
| 20 | LPTIM enable sync (at 24 MHz: 0.23 ms) | 0.12 ms |
| 50 | enter_stop start and before SWD-off (at 24 MHz: 0.58 ms) | 0.29 ms |
| 200 | clocks_init after gpio_init | 1.16 ms |

(lcd_init and pod_link_task also call it; not this module.)

## HAL-internal functions identified (not ported)

- `fn_08000454` = **ADC_ConversionStop**: if `CR.ADSTART`, set `CR.ADSTP` (when ADEN), poll
  `ADSTART` clear with a 2 ms `HAL_GetTick` timeout -> `State |= 0x10`, `ErrorCode |= 1`,
  return HAL_ERROR.
- `fn_08000572` = **ADC_Disable**: if `CR.ADEN` and `(CR & 5) == 1` (enabled, not converting):
  clear `ADEN`, `ISR = 2`, poll `ADEN` clear with a 2 ms timeout; `(CR & 5) != 1` -> error at once.

## Open questions / oddities

- `g_wdg_div >= 1` fires every tick: the divider is dead weight (or the threshold was reduced).
- PA8 is driven high and immediately re-made an input (pull-down) in `gpio_lowpower_exti`.
- `bl_on()` (PA4 high) is called on the way into STOP ([decomp/src/system.c:537](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/system.c#L537)), so whatever
  PA4 powers stays on while asleep (unless it is active-low). Nothing switches a backlight off
  before STOP. PA4 is not the backlight (bench 2026-12-02); its load is unknown.
- `EXTI2_3` is left disabled when sleep was forced by a long hold (`g_hold_ctr >= 11`): a pod
  cannot wake the unit then, only the button or the charger.
- `batt_sample_task` (cold boot only) busy-waits for 200 ticks: the first NVM write happens
  >= 0.8 s after power-up, with IWDG refreshes before and after.
- `DMA1_Channel2_3_IRQHandler` services `hspi2`'s handles, not SPI1's; the display DMA
  (SPI1) must therefore use channel 1 or be polled -- to be checked by the display module.
- Stock `main` has an unreachable `movs r0, #0; pop {pc}` after `app_main`; GCC drops it.
