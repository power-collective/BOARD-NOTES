# core_a module (src/board.c, include/board.h)

The lower half (by address) of the application code not claimed by the display/modes modules:
reset entry, interrupt glue, the ADC DMA processing, the battery monitor, the slide switch, the
wake EXTIs, the coil resistance measurement, draw-sensor counters, the TFT SPI1 MSP/DMA, IWDG,
LPTIM. 71 functions: 51 ported to C, 20 left in asm (ARMCC fplib + Puya HAL, named only).
Proposed names: `tools/proposed_core_a.txt`. Tests: `tools/equiv.py src/board.c`,
`tools/core_a_cov.py` (directed), argument generators in `tools/args_core_a.py`.

All facts below are from the code (static + emulation), not from hardware.

## ADC and the battery voltage

- ADC scan (circular DMA into `g_adc_buf` 0x2000037C): `[0]` PA0 switch ladder, `[1]` PA3 coil A
  sense, `[2]` PA4 coil B sense, `[3]` PB1 battery (halved by the divider), `[4]` VREFINT.
- `DMA1_Channel1_IRQHandler` (0x08001A98): HAL_DMA_IRQHandler(hadc.DMA_Handle), copies the five
  values to `g_adc` 0x200002D0, then
  - `g_adc_lsb_10uv` 0x20000204 = 120000 / VREFINT (VREFINT = 1.2 V -> 10 uV per ADC count;
    stock `__rt_idivmod`, so a 0 count gives -1/0xFFFFFFFF, no trap),
  - `g_vbat_10uv` 0x20000208 = PB1 x 2 x lsb (battery in 10 uV units),
  - while drawing (d8 bit4): the load cut-off `fn_080016f8(300000, 290000, 285000)`.
- Load cut-off `fn_080016f8` (0x080016F8): threshold by the resting voltage `g_vbat_rest_10uv`
  0x2000011C (mean of 4 readings 80 spins apart, written by fn_08009038 in core_b):
  resting > 3.90 V -> cut at **3.00 V**, > 3.70 V -> **2.90 V**, else **2.85 V** (all under load).
  At or below: heaters off (fn_080015f8), d8 bit5 (heater on) cleared, and if still drawing UI
  event 8 + redraw (fn_0800aaac).
- `fn_08006400` vbat_volts: float `g_vbat_10uv / 100000.0`.
- PVD (`fn_08000f0c`, 0x08000F0C): PWR clock, PVD source VDD, **level 6 (falling 2.90 V typ, 2.80–3.00; rising 3.00 V typ, 2.90–3.10; PY32F030 datasheet)**,
  interrupt on both edges, NVIC PVD enabled then priority 0, PVD on. `HAL_PWR_PVDCallback`
  (0x080047D8, app logic inside the HAL file): PWR_SR.PVDO set while the heater is on -> heaters
  off, heater flag cleared, UI event 10, redraw. (VDD is the ~3.3 V LDO rail, so this fires when
  the LDO drops out under load.)

### Battery sampler (state machine, `fn_08001218`, driven by `fn_08000f74`)

`fn_08000f74` (called from fn_08009008): while d8 bit5 (heater on) it sets `g_batt_hold`=1; after
the heater goes off it waits **1250 ticks**, then runs `fn_08001218` + `fn_0800adac` every tick.

| state (0x200000F9) | action | next |
|---|---|---|
| 0 idle | each tick: charge detect (`fn_08003218`), bar ladder with UI (`fn_08001008`) | after > 1000 ticks -> 3 (and `fn_0800154c`) |
| 3 settle | wait | after > 10 ticks -> 2 |
| 2 sample | 8 ticks: `g_batt_samples[i]` (double) = vbat_volts | then trimmed mean `fn_08009ee0(buf, 2, 8)` -> `g_vbat_avg_d` -> `g_vbat_v` (float), ladder step without UI (`fn_080017bc`), `fn_08007604` -> 1 (counter ends at 1) |
| 1 rest | wait | after > 3 ticks -> 0 |

Counter `g_batt_task_cnt` 0x200000FC (u32).

### Battery bars (0..5, `g_batt_level` 0x200001F8), hysteresis ladder

Compared as doubles (float `g_vbat_v` promoted) with the ARMCC fplib compare:

| level | up if V > | down if V < |
|---|---|---|
| 0 | 3.53 -> 1 | |
| 1 | 3.65 -> 2 | 3.47 -> 0 |
| 2 | 3.77 -> 3 | 3.59 -> 1 |
| 3 | 3.87 -> 4 | 3.71 -> 2 |
| 4 | 3.99 -> 5 | 3.81 -> 3 |
| 5 | | 3.47 -> 0 (first), else 3.93 -> 4 |

`fn_08001008` (UI variant): on a level change stores `g_batt_level_prev` 0x200000F8 and, if UI
screen 0x20000151 == 13, not charging and UI event not 1/2/3/13, calls fn_08002074(level). Then
`fn_0800347c`: d8 bit3 (battery empty) = level 0; levels > 5 are clamped to 5.

Dead battery (`fn_08006ae4`, from fn_08009008): da bit6 set at V <= **2.4 V**, cleared at
V >= **2.5 V** (then, with no UI event pending, fn_08007b3c).

Idle PB1 history (`fn_08001620`, TIM16 tick): not drawing -> raw PB1 count into the 8-entry ring
`g_batt_hist` 0x200002DC (index 0x20000114). `fn_08003450`: its trimmed mean (fn_080092e8 sorts
the array in place and averages the middle n-4 values). `fn_08000fd4` (boot): 1 ms wait, mean
(result unused), volts into `g_vbat_v` and `g_vbat_last_d`, then fn_080091ac.

Charging (`fn_08003218`): **PA6 high and PA1 low** -> dd bit3. (PA6 = charger/USB present,
PA1 = charger status, by behaviour; pins not measured.) `fn_0800154c`: entering a measurement
while charging with 0x20000144 == 1: fn_08009a04 (PA10 output high), state 3.

## Coil resistance (`fn_08006b90` coil A, `fn_08006dac` coil B)

Heater A (TIM1 CH1, fn_08008258) or B (TIM1 CH2, fn_08008274) at duty 1000 (ARR 999 = 100 %),
spin `fn_08009c34(1000)` (A) / `(800)` (B), then 8 samples of (PB1, PA3 or PA4, 120000/VREFINT)
with `fn_08009c34(100)` between them (none between samples 4 and 5), trimmed means, spin 200,
heater off. With lsb = mean(120000/VREFINT):
`Vb = 2*mean(PB1)*lsb + 4000` (10 uV, i.e. +40 mV), `Vc = 2*mean(sense)*lsb`,
`I = (Vb - Vc)/0.035` (a **35 mOhm** shunt between battery and coil sense), `R = Vc / I` in ohms.
If `Vb <= Vc` the result is **9.9** (no current: open coil / no pod). Returned as float.

`fn_08009c34(n)` is a 20-nop spin (~26 cycles per n, ~0.5 us at 48 MHz), so "1000" is about
0.5 ms, not 1 s.

## Slide switch (`fn_08003258`, from fn_0800afa4)

Skipped while db bit5. PA0 count: **< 300 low**, **> 3200 high**, **2001..3200 mid**, 300..2000
ignored. Counters 0x20000124/126/128 (capped at 60000); a position is taken after **> 40** (low,
high) or **> 20** (mid) consecutive ticks.
- low: latch dc bit6 once (clear 0x20000200 unless db bit7, fn_0800753c), `0x20000228` = 1,
  UI event 4 -> 7 + redraw, else with no event and previous position high -> fn_0800638c;
  `g_switch_pos` 0x20000218 = 0.
- high: same with dc bit7, `0x228` = 0, previous low -> fn_0800638c; position 1.
- mid: position 2; with no UI event -> event 5 + redraw.
Live values for the three positions (README): 3863 / 2602 / 133.

## Draw sensor (PA2) and coil sense

- `fn_08004260` = HAL_GPIO_EXTI_Callback (app code in the HAL file): 0x200000D4 = 0; PA1 ->
  `g_wake_src` 0x200000D5 = 2, PA0 -> 3, PA2 -> 1 if db bit0 (armed for wake) else
  `fn_08006b5c`: PA2 high, spin 2, still high -> ++0x2000024C (pulse count).
- `fn_080027bc` (TIM16): 120-tick window, >= 50 pulses -> d8 bit1. `fn_080027f8`: 700-tick window
  on 0x2000024E (>= 30 -> d8 bit1; also checked every tick).
- `fn_08002760` (TIM16): not drawing, d9 bit1 armed, PA3 or PA4 > 1000 counts for > 30 ticks ->
  NVIC_SystemReset (fn_0800727c). A coil-sense voltage with the heaters off means a shorted
  MOSFET or a fault: the firmware resets.

## Wake EXTIs (STOP mode)

- `exti_clear_0_2_` (0x08002554, arm): PR lines 0..2 cleared before and after; **PA1 falling with
  pull-up, PA2 rising with pull-down, PA0 both edges**; EXTI0_1 and EXTI2_3 enabled, priority 1.
- `fn_08001580` (disarm): both IRQs off, PA1 input pull-up, PA0 input, PA2 input pull-down.
- `fn_080016ac` / `fn_08001be0`: arm / disarm the PA2 EXTI only.
- `EXTI0_1_IRQHandler` -> HAL for pins 0 and 1, `EXTI2_3_IRQHandler` -> pin 2.

## TFT SPI1 support (called by the display module)

- `spi1_enable_` (0x080067D0): GPIOA/GPIOB/SPI1/DMA clocks, **PB3 (SCK) and PA12 (MOSI) AF0**.
- `fn_080066bc`: **PB4, PB5, PA15** push-pull outputs (TFT control lines: reset / DC / CS, exact
  roles in the display module).
- `fn_08006448(_, _, kind)`: SPI1 TX DMA on **DMA1 channel 3** (handle 0x200009B4), memory to
  peripheral, very high priority; kind 0 = bytes from a fixed address (fill), 1 = halfwords fixed
  (fill), 2 and 3 = bytes, incrementing (identical); SYSCFG CFGR3 = (CFGR3 & 0xFF000000) + 0x10400
  (ch1 ADC, ch2 SPI2_RX, ch3 SPI1_TX), hspi1.hdmatx linked, DMA1_Channel2_3 IRQ on, priority 0.
  Other kinds: channel de-initialised only. The first two arguments are unused.
- `fn_08006888`: sleep: DMA + SPI de-init, SPI1 reset pulse, clock off, PB3/PA12/PA15 inputs.

## Small items

- `main` (0x080009F0): vectors to SRAM 0x20000000, VTOR, fn_0800a518 (app main, core_b).
- `fn_08000e58`: calls fn_08000a24 (ADC init). `fn_0800461c` = HAL_MspInit (SYSCFG, PWR clocks).
- `iwdg_init`: LSI / 32, reload 4000 (~3.9 s). `lptim_init`: LSI / 128, IRQ priority 1.
- `fn_08001330` / `fn_08001378` (from fn_0800a410): every `div`-th value of 0x200001C2,
  0x200001C4 +1 (max 200) / -1 (min 0), 0x200001C6 = level * 20, then `cb(0x1C6)`; a fade.
- `fn_080013c0(a, b, n)`: 1 if the n bytes differ (memcmp != 0).
- Counter helpers: fn_08001480 (0x109 = 0), fn_08001498 (0x134 = 0), fn_080014a4 (0x130 = 0),
  fn_0800633c (++0x109, ++0x10D), fn_0800635c (++0x10D), fn_0800343c (0x142 != 0),
  fn_08003468 (0x151 == 13).

## Left in asm (named only)

ARMCC fplib/runtime: 0x08000570 `__aeabi_ddiv`, 0x08000660 `__aeabi_i2d`, 0x08000730
`__aeabi_cdrcmple`, 0x0800080E `__aeabi_lasr`, 0x08000844 float normalise/round (fadd internal).
Puya HAL: ADC_ConversionStop 0x08000C30, ADC_DMAHalfConvCplt 0x08000D40, ADC_Disable 0x08000D4E,
ADC_Enable 0x08000DDC, HAL_ADC_ErrorCallback 0x080037D8, HAL_ADC_MspDeInit 0x0800397C,
HAL_LPTIM_MspInit 0x08004618, HAL_PWR_ConfigPVD 0x080046A4, HAL_PWR_EnablePVD 0x08004770,
HAL_PWR_PVD_IRQHandler 0x0800482C, HAL_SPI_MspDeInit 0x080054C0, HAL_TIM_Base_DeInit 0x08005DA8,
HAL_TIM_Base_Init 0x08005DF8, HAL_TIM_PWM_DeInit 0x0800613C, HAL_TIM_PWM_PulseFinishedCallback
0x080061C8 (names from the HAL's alphabetical file layout and the callers).

## Porting notes

- Floating point: the stock fplib has no NaN/denormal handling and compares doubles as integers
  (`key(x) = x >= 0 ? 0x8000000000000000 - x : x`, larger key = smaller value). The C calls the
  stock conversion/arithmetic routines (fn_08000708 f2d, fn_08000780 d2f, fn_08000688 ui2d,
  fn_08000570 ddiv, fn_08000232 fsub, fn_080002bc fdiv) and reproduces the compare ordering, so
  NaN / Inf / -0 / denormal battery values behave exactly as stock. Do not replace these with C
  `double` arithmetic (libgcc differs on those inputs).
- Divisions by RAM values use the stock `__rt_idivmod` (x / 0 gives quotient -1 or 1, remainder
  x; libgcc's `__aeabi_idiv0` differs).
- fn_080017bc and fn_08003468 are only called from this file; they are `noinline` in the header so
  their symbols survive `--gc-sections` (equiv.py needs them; the image does not).
- The ARMCC literal pools share a constant: 3.47 is loaded as `-(low word of 3.53)`.

## Open questions

- 0x20000144 / fn_08009a04 (PA10 high) in the charging measurement path: role of PA10.
- PA6 / PA1 roles in charge detect are inferred from the logic only.
- d8 bit1 (draw-window hit) consumer and the 0x24E counter writer are outside this module.
