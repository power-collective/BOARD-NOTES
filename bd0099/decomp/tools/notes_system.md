# BD0099 pod -- system module notes (src/system.c)

All from the stock code ported in `src/system.c`, equivalence-tested in the emulator
(`tools/equiv.py`, `tools/system_cov.py`). Nothing here was measured on hardware in this pass.

## Corrections to ../STATIC_ANALYSIS_NOTES.md

1. **The PB6 "service gesture" is a one-wire link protocol with the base, and its counters
   run at 10 kHz, not 1 kHz.** `pb6_gesture_task` is called from
   `HAL_TIM_PeriodElapsedCallback` (`gesture_dispatch_`) for TIM3 (PSC 47, ARR 99 at 48 MHz =
   10 kHz), so every count is **0.1 ms**. The "> 400 ms hold" is really a **> 40 ms data
   pulse inside a framed message**, and the "150 ms" class is 15 ms.
2. **The app does have comms:** a pulse-width, half-duplex one-wire link on the dock contacts,
   **PB6 = sense, PB7 = open-drain drive** (the TX path only works if PB7 pulls the PB6 net
   low, i.e. the two pins share the wire, presumably through R32/R35 near the TX2 pad). The pod
   sends status codes to the base and receives power-level commands and the DFU trigger.
3. `iwdg_task` is not an IWDG task: it is the **draw guard** (event bit 2, 100 Hz); the IWDG
   refresh is the separate `HAL_IWDG_Refresh` call right after it in `app_main`.
4. **PA2 is the dock sense** (low = on the base/charging): input pull-up in run mode, falling-
   edge wake source in sleep, debounced by `input_debounce` (10 Hz).
5. `fn_0800274c` is **application code**, not HAL: it is the app's
   `HAL_ADC_LevelOutOfWindowCallback` (ADC analog watchdog on VREFINT = VDD sag), see below.

## Boot sequence

`Reset_Handler` -> ARMCC `__main` / scatter-load -> `main` (0x080011B4): copy the 48 vectors
from 0x08001000 to SRAM 0x20000000, `VTOR = 0x20000000` -> `app_main` (0x08005774):

1. `cpsie i`, `HAL_Init` (SysTick 1 kHz, NVIC grouping), `reset_cause_capture`
   (`0x200000D0 = RCC_CSR & 0xFF000000`, then `RMVF`)
2. ADC-watchdog high threshold `0x2000024E = 1694` (VREFINT raw at VDD ~2.90 V: mV = 4914000/raw)
3. `board_init`: `SystemClock_Config` -> `iwdg_init(100)` -> `gpio_init` -> `heater_tim1_init`
   -> `tim3_gpio_init` -> `adc_init` -> `pb5_exti_init` -> `pa3_enable_write(1)` (PA3 low)
4. `g_link_class (0x200002D6) = 1`, usage counter `0x200001C0 = cfg_load()`,
   `0x20000247 = usage_pct(counter)`, `0x200001BA = 3780`
5. dispatcher loop (never returns)

## Clock tree

- HSI at 24 MHz (calibration = factory trim halfword `0x1FFF0F10 & 0x1FFF` | 24 MHz select
  `0x8000`) -> PLL x2 -> **SYSCLK 48 MHz**, AHB /1, APB /1, flash latency 1.
- LSI on; `RCC_PERIPHCLK_LPTIM` = LSI. IWDG runs from LSI.
- SysTick 1 kHz (HAL). TIM1 3 kHz heater PWM (fire module). TIM3 10 kHz link tick.
- Sleep (`SystemClock_Config_sleep`): SYSCLK = HSI 24 MHz first, then oscillators re-done with
  the PLL off (LSI kept). STOP mode with the low-power regulator.

## SysTick event flags (`g_events`, 0x200001AC; divider `0x200001B6`)

`d` = divider after its increment (1..10000, then back to 1).

| bit | set when | period | app_main action |
|---|---|---|---|
| 0 | every tick | 1 ms | cleared only |
| 1 | d % 5 == 0 | 5 ms | `fire_state_machine()` |
| 2 | d % 10 == 2 | 10 ms | `iwdg_task()` (draw guard) then `HAL_IWDG_Refresh` |
| 3 | d % 40 == 3 | 40 ms | cleared only |
| 4 | d % 100 == 5 | 100 ms | `input_debounce()` (dock sense + heartbeat) |
| 5 | d % 1000 == 999 | 1 s | `g_idle_secs (0x200001B8)++`; > 5 -> 0, set bit 7, `enter_sleep()` |
| 6 | d reaches 10000 (d = 1) | 9.999 s | cleared only while docked (`0x20000244` bit 1) |
| 7 | -- | -- | "stay in STOP" flag of `enter_sleep`, cleared by the EXTI callback |

So the pod sleeps after **6 s** with nothing resetting `g_idle_secs` (draw, dock events,
an incoming link frame, `fire_state_machine`).

## input_debounce (10 Hz) -- PA2 dock sense

- PA2 low (on the base): low counter `0x20000245` (saturates 5). < 3: clear docked bit
  (`0x20000244` bit 1). == 4: **docked**: set the bit, clear the high counter, the draw
  lockout `0x20000239` and the PB5 edge count. Clears `0x200001AD` bit 1. Heartbeat:
  `0x200002DC` hold-off counts down; at 0 it is reset to 10, idle seconds zeroed and **link
  code 1** is sent (so ~every 1 s; `link_send` itself also reloads the hold-off per code).
- PA2 high: high counter `0x20000246` (sat. 6). The 5th tick after having been docked:
  low counter = 0, idle = 0; battery > **4270 mV** -> **link code 8** (full) and clear
  `LF_LINE_DEAD`; else set `LF_LINE_DEAD`. Clears the docked bit.

## iwdg_task (100 Hz) -- draw guard

Skipped entirely while locked out (`0x20000239 != 0`). Window counter `0x200001B2` += 1
each 10 ms; **> 30 PB5 rising edges (counted in EXTI4_15) with the window in (4 s, 7 s]
-> lockout**; window > 7 s -> edge count and window restart.
PB5 high (drawing): idle = 0, hold `0x200001B4` += 1 (sat. 1500); at **1400 = 14 s of
continuous draw -> lockout + enter_sleep()**. PB5 low for **50 ticks = 0.5 s** resets edges,
hold and window. Lockout is cleared only by docking (input_debounce). While locked out PB5 is
not a wake source and does not clear EV_SLEEP.

## PB6/PB7 one-wire link (TIM3 10 kHz, `pb6_gesture_task`, state at 0x200002D4)

Per tick: sample PB6 into flags bit 2; high counter `0x2DE` / low counter `0x2E0` count
0.1 ms ticks (saturate at 5005 = 500.5 ms).
- Line high >= 500 ms: low counter = 0, state = 1 (every tick while saturated); if
  `LF_LINE_DEAD` and `0x20000240 > 0` -> send **code 7**, clear `LF_LINE_DEAD`.
- Line low >= 500 ms (off the base): state 0, `LF_LINE_DEAD`, long count 0, `LF_LINK_UP` off.

**Receive (base -> pod)**, while not transmitting:

| state | waits for | then |
|---|---|---|
| 0 | high > 10 ms | 1 |
| 1 (and >= 7) | PB6 low | 2, counters 0, idle seconds 0 |
| 2 | PB6 high with low in (2, 4) ms | 3 |
| 3 | PB6 low with high in (2.5, 3.5) ms | 4 |
| 4 | PB6 high (data low ended) | 5; data low > 40 ms: long count++ (5 -> DFU); else long count 0, class = 15 ms < low ? 2 : 1 |
| 5 | high >= 1.2 ms | PB7 low (ack), 6 |
| 6 | low > 2 ms | PB7 released, 1 |

Class change (only when `0x2000023C != 0` and `0x20000238 != 0`) calls `fn_08005614`, the
power-level selector: class 2 with the link up -> 3350 (usage counter <= 20000) or 3100
(worn), otherwise 3000; written to `0x200000DE` and `g_setpoint`.

**DFU trigger:** **5 consecutive well-formed frames** (sync low 2..4 ms, gap high 2.5..3.5 ms)
whose data-low phase is **> 40 ms** (and < 500 ms, else the line counts as dead). A frame with
a data pulse <= 40 ms resets the count; malformed frames neither count nor reset. On the 5th:
`dfu_erase_boot_marker` erases **one 128-byte page at 0x08000F80** (`TypeErase = 2` page,
`NbPages = 1`; unlock/erase/lock, `Error_Handler` on any HAL error or `page_error !=
0xFFFFFFFF`), then `HAL_NVIC_SystemReset`. With the 0xA5 marker gone the stock bootloader stays
in AN3155 (115200 8E1 half duplex) on PB6. Verified in emulation: `system_cov.py dfu`.

**Transmit (pod -> base)**, `link_send(code)` = `fn_08004e38`: sets code, state 1, TX flag,
PB7 PUPDR = pull-up, hold-off (code 1:10, 2:70, 3:50, 4:30, 5:50, 6:50, 7:10, 8:10 in
100 ms units; other codes: unchanged).

| state | action |
|---|---|
| 1 (and 0, >= 7) | PB7 low, 2 |
| 2 | low >= 3 ms: PB7 release, 3 |
| 3 | high >= 3 ms: PB7 low for code x 10 ms (code 7: 70 ms), 4 |
| 4 | low >= length: release, `0x2D5 = 1`, 5 |
| 5 | PB7 pull removed; base ack = PB6 low within 0.8..3 ms -> 6; no ack in 100 ms -> link down, back to RX |
| 6 | ack low 0.8..3 ms then high -> link up (`LF_LINK_UP`), back to RX |

Codes seen: 1 docked heartbeat (input_debounce; also fire_state_machine @0800462e),
2 / 4 / 7 fire_state_machine (@08004516 / @08004594 / @080046c2), 3 low battery
(fire @080044f4, AWD callback), 5 short / VDD sag (coil_check @08001e7e, AWD callback),
6 open coil (coil_check @08001eac), 7 hello after line-up, 8 battery full on undock.

## ADC analog-watchdog callback fn_0800274c (application, not ported here)

`HAL_ADC_LevelOutOfWindowCallback`: `heater_off()`; battery (`0x20000248`) > 3900 mV ->
`0x200001AE |= 1`, `0x200001AD` bit 2, link code 5 unless already flagged (VDD sagged with a
good battery = short / overload); else `0x200001AE |= 4`, `0x200001AD` bit 1, code 3 (low
battery). `0x20000238` is zeroed when the code is sent. The AWD high threshold on VREFINT is
1694 (2.90 V) at boot and `4914000 / (battery mV - 1050)` (max 1694) from each sleep entry, i.e.
VDD more than 1.05 V below the last resting battery voltage.

## Sleep: enter_sleep (0x0800512C)

Called from app_main (6 idle seconds) or the draw guard (14 s draw).
1. clear `0x200001AD` bit 2; AWD threshold as above.
2. `fn_080047c0`: PA3 input then `pa3_enable_write(1)` (PA3 open-drain low), `gpio_park_b_`
   (PA14, PA13 input pull-down: SWD lost), `EXTI_PR = 4`, **PA2 falling-edge EXTI, pull-up**,
   EXTI2_3 on (prio 1).
3. `HAL_DMA_DeInit`, DMA reset pulse, DMA clock off, `delay_loop(10)`, `HAL_ADC_DeInit`, ADC
   clock off.
4. `fn_08004ba8`: TIM1 CH4 stop + de-init, TIM1 clock off, PA1 push-pull high (coil off).
5. `fn_08001f48`: TIM3 Stop_IT + de-init, IRQ off, clock off; `EXTI_PR = 0x40`; **PB6
   both-edge EXTI**; PB7 plain input (released); EXTI4_15 on.
6. `fn_080046fc`: `EXTI_PR = 0x20`; **PB5 rising-edge EXTI** unless locked out (then plain
   input); EXTI4_15 on.
7. `SystemClock_Config_sleep`, **`iwdg_init_sleep(5)`** (LSI/256, reload 625 = **4.88 s**),
   `lptim_wake_init` (LPTIM1 = LSI/128 = 256 Hz, IRQ 17 prio 1, clock on).
8. EV_SLEEP = PB5 low || locked out (a draw in progress skips STOP and re-inits at once).
9. While EV_SLEEP: `HAL_ResumeTick`, `fn_08004768(4)` (LPTIM single shot, ARR = 4 << 8 =
   1024 ticks = **4 s**), `HAL_PWR_EnterSTOPMode(LPR, WFI)`, `HAL_SuspendTick`, IWDG refresh.
   (Resume before / suspend after the STOP is the stock order.) Wake sources: **PB6 edge (link
   line), PA2 falling (docked), PB5 rising (draw, unless locked)** clear EV_SLEEP in
   `HAL_GPIO_EXTI_Callback` (pin mask kept in `0x200000E4`); the LPTIM 4 s wake only refreshes
   the 4.88 s IWDG and goes back to STOP.
10. LPTIM IRQ + clock off, `PWR_CR1` bit 9 cleared, EXTI0_1 / EXTI2_3 IRQs off (EXTI4_15 stays
    on: PB5 edge counting), `board_init()`, `gpio_park_a_` (PA13/PA14 back to SWD AF0).

## gpio_init pin table (0x08004BFC)

Clocks: GPIOA, GPIOB, GPIOF, ADC, DMA, SYSCFG (each set then read back).

| pins | mode | pull | role |
|---|---|---|---|
| PB6, PB7 | input | none | link sense / drive (PB7 re-done as OD high by tim3_gpio_init) |
| PA4..PA7, PA12 | input | down | unused |
| PF0, PF1, PF4 | input | down | unused |
| PA2 | input | up | dock sense (low = docked) |
| PA0 | analog | none | ADC ch0 |

Then `tim3_gpio_init`: PB6 input, PB7 = 1 then open-drain output (released); `pb5_exti_init`:
PB5 rising EXTI no pull; `pa3_enable_write(1)`: PA3 open-drain low. PA1 = TIM1 CH4 (fire).
The init struct in gpio_init is never cleared (`Alternate` never written); none of these modes
reads it.

## Interrupt handlers

EXTI0_1: empty. EXTI2_3: line 2 (PA2). EXTI4_15: line 6 (PB6) then line 5 (PB5, `0x200001AF++`
first). TIM1 update: HAL, then `0x20000244` bit 2 (a PWM period passed). TIM3: HAL -> link
tick. LPTIM1, DMA1_Ch1 (`hadc.DMA_Handle`), ADC_COMP: HAL with their handles. RTC vector:
`hal_irq2_irqhandler(0x20000140)`.

## HAL identifications

- `fn_08003ebc` = `HAL_TIM_Base_Start_IT` (DIER.UIE; CEN unless SMCR.SMS == trigger).
- `fn_08003ee8` = `HAL_TIM_Base_Stop_IT` (DIER.UIE off; CEN off if no CCxE/CCxNE).
- `gesture_dispatch_` = `HAL_TIM_PeriodElapsedCallback` (app override: TIM3 -> link tick).
- `fn_0800274c` = app `HAL_ADC_LevelOutOfWindowCallback` (above).

## Open questions

- PB6/PB7 sharing one wire is inferred from the TX state machine (it measures its own PB7
  pulses on PB6); confirm on the board (continuity PB6-PB7 via R32/R35).
- The base side of the link (what it does with codes 1..8, when it sends class 1/2) is unknown.
- `0x20000240` / `0x2000023C` (fire module) gate the "hello" and the class-change re-tune.
- `PWR_CR1` bit 9 cleared after wake: VOS/LPR-related, not decoded.
