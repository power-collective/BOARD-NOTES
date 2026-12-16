# XF0013MB — MCU pinout

PY32F030x8-class (Cortex-M0+, 48 MHz from the HSI×2 PLL). The pinout comes from the application at
`0x08001000` in `pod.bin` (md5 `bf993a31…`). This is an **MCU-pin** map. The board pads and
connector have not been traced to these pins.

Confidence key: **L** = confirmed on a live register read (2026-07-30 snapshot in
`STATIC_ANALYSIS_NOTES.md`); **S** = static (from disassembly) only.

## Summary

| Pin | Run-mode config | Function | Active level | Sleep config | Conf. |
|-----|-----------------|----------|--------------|--------------|-------|
| PA0 | Analog, ADC ch0 | Coil voltage sense (one coil) | — | Analog | L (mode), S (role) |
| PA1 | AF13, TIM1_CH4 PWM | Coil **A** P-FET gate | Low = heating | Output PP, driven high | L |
| PA2 | AF1 USART1, open-drain, pull-up, half-duplex | Dock single-wire data | Idle high | EXTI rising (wake), no pull | L (mode), S (rest) |
| PA3 | Input, no pull | Unused / parked | — | Input, no pull | L |
| PA4 | AF13, TIM3_CH1 PWM | LED channel ch3 (colour 3, probably blue) | Low = lit | Output PP, driven high | L (mode), S (colour) |
| PA5 | AF13, TIM3_CH2 PWM | LED channel ch2 (colour 2, probably green) | Low = lit | Output PP, driven high | L (mode), S (colour) |
| PA6 | AF1, TIM3_CH3 PWM | LED channel ch1 (colour 1, probably red; fault blink) | Low = lit | Output PP, driven high | L (mode), S (colour) |
| PA7 | Analog, ADC ch7 | Coil voltage sense (other coil) | — | Analog | L (mode), S (role) |
| PA12 | Input, no pull ([system.c:410](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/system.c#L410)) | **Draw (puff) sensor** | High = drawing | EXTI rising, no pull (only when not charging) | S |
| PA13 | AF0 SWDIO | Debug | — | Input, pull-down (SWD is lost in sleep) | S |
| PA14 | AF0 SWCLK | Debug | — | Input, pull-down | S |
| PB5 | Output PP, no pull ([comms.c:74](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/comms.c#L74)), driven **low** | Unknown. Asserted at boot, before sleep, and on each dock link-up; never released | Low | Stays low | S |
| PB6 | AF1, TIM1_CH3 PWM | Coil **B** P-FET gate | Low = heating | Output PP, driven high | L |
| PB7 | Input, pull-down | Unused / parked | — | Input, pull-down | L |
| PF0 | Input, pull-down | Unused / parked | — | Input, pull-down | L |
| PF1 | Input, pull-up | **Charge / external-power detect** | Low = charging | EXTI falling, pull-up (wake) | L (idle-high), S (role) |
| PF2 | Analog | Unused | — | — | L |

Never configured: PB0–PB4, PB8, PF3, PF4. **Battery voltage has no pin.** VDD is the raw cell,
measured ratiometrically against the internal reference (ADC ch12, `mV = 4 914 000 / raw`),
confirmed against a meter to within 1 %.

## Details by function

### Heater (TIM1, advanced timer, `MOE` set)

- Target PWM frequency is **2 kHz** (`fcn.08005814`); `ARR` is cached at `0x200000DA`. Both channels have
  `CCxP = 0`. CH3 runs in PWM2 and CH4 in PWM1 with its CCR written as `ARR − duty`. Both pins
  therefore **idle high = FET off** and pull **low to heat**. Live IDR: PA1 = 1, PB6 = 1 at idle.
- Setters: `fcn.080057d8` = coil A (PA1, CH4, setpoint `0x200000E2`); `fcn.080057f8` = coil B
  (PB6, CH3, setpoint `0x200000E4`). `fcn.080057a8` turns both off.
- Duty = `(ARR/100) × LUT⁻¹(1000·Vset/Vbat)`, using the `1000·√(1−i/100)` table at
  `0x08006A2C`. This gives constant RMS voltage, recomputed every 20 ms while drawing.
- In sleep both pins are taken off TIM1 and driven high as GPIO (`fcn.08005988`).
- ⚠ Never drive these channels blind. Both coils fire only through the P-FETs on these two pins.

### Coil sense (PA0 / PA7)

- ADC: 12-bit, 239.5-cycle sampling, continuous, circular DMA into `0x200001DC`
  (4 rounds × 3 channels). The PY32 scans **backwards**, so each round is
  `[Vref (ch12), PA7 (ch7), PA0 (ch0)]`.
- Pre-fire check (`fcn.08002044`): both FETs are switched fully on for a moment, then 4 samples
  of each sense channel are averaged as a fraction of full scale (≈ VDD):
  - `< 3780` counts (≈ 92 %) on either channel → **short**
  - `> 4060` counts (≈ 99 %) on either channel → **open / no coil**
- Which sense pin belongs to which coil is **not determinable from the code**: both are checked
  with the same thresholds. A per-coil test on the bench would settle it.
- During firing, an ADC analog watchdog on the Vref channel trips when VDD sags 1.05 V below the
  resting voltage seeded by the gauge (threshold `4914000 / (mV − 1050)`,
  [power.c:401](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/power.c#L401)); that is ≈ 3.1 V only for a 4.15 V cell (`fcn.08002a70`).

### LED (TIM3, 1 kHz, `ARR = 48000`)

- Common-anode: each pin is pulled low to light its channel, and all three are driven high in sleep.
- The firmware uses a colour index of 0–7 that is **not a bit mask**: 0 off, 1 ch1 (PA6),
  2 ch2 (PA5), 3 ch3 (PA4), 4 ch1+ch2, 5 ch2+ch3, 6 ch1+ch3, 7 all, ≥ 8 off
  ([include/led.h:18](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/include/led.h#L18); channel → pin in
  [src/led.c:89](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/led.c#L89)).
- The physical colours are **not verified**. From usage, PA6 is probably red (battery below 30 %
  and every fault blink), PA4 probably blue (below 60 %) and PA5 probably green (otherwise).

### Draw sensor (PA12)

- Polled at 200 Hz in the main state machine (`fcn.08004ac8`, `IDR & (1<<12)`). A draw starts on a
  rising edge unless the dock has inhibited firing (see `PROTOCOL.md`)
  ([fire.c:434](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/fire.c#L434)); whether charging also blocks it is open (see PF1 below).
- It is likely a digital-output puff sensor. The pin has no internal pull, so the sensor must
  drive it both ways.

### Charge detect (PF1)

- Polled at 10 Hz (`fcn.08001d14`, [power.c:435](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/power.c#L435)). It asserts after 3 low
  samples and releases after 5 high ones (cumulative counters, not consecutive). While it is
  asserted the LED breathes in the battery colour; status bit `0x40` follows the raw PF1 level.
- Whether charging blocks a draw is open: the state machine's only charge gate tests a byte that
  is only ever written with 0 (see the corrections below).
- The notes previously called PF1 "the button". This firmware has no button.

### Dock line (PA2)

- See `PROTOCOL.md`. It is a single-wire open-drain bus shared by the app protocol
  (57600 8E1) and the AN3155 bootloader (115200 8E1).
- At init the pin is first set to open-drain GPIO and its ODR toggled 4 times with no delay
  between toggles (a sub-µs glitch burst). Only then is it handed to USART1.

### PB5

- `fcn.08001c48(1)` sets it to push-pull output with no pull and writes it low
  ([comms.c:69](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/comms.c#L69)). The only argument
  ever passed is 1, so the pin is never released. Call sites: board init, sleep entry
  (`fcn.08005468`), and the first valid dock frame after a link loss. Its purpose is unknown.
  It could be an enable line or a charge-control line. Ring it out on the board.

## Sleep / wake summary

Sleep entry (`fcn.08005f08`, after 2–3 s idle):
1. The usage counter is saved to flash.
2. The pins are parked as in the table above, and ADC, TIM1, TIM3 and USART are stopped.
3. The IWDG window is stretched to about 4.9 s and an LPTIM wake timer is armed; the timer fires
   only after ≈ 256 s, so it cannot refresh the watchdog in time (see the corrections below).
4. The core enters STOP.

Wake sources: **PA12 rising** (only when not charging), **PF1 falling**, and **PA2 rising** (dock
activity). On wake the device re-runs full board init and restores SWD on PA13/PA14.

## Corrections from the C port (`decomp/`, 2026-12-04)

The C port was checked function by function against the stock code in an emulator. These points
overturned the first static reading; the table and sections above have been corrected to match:

- **PA12** is a plain input with **no pull** in run mode, and EXTI rising with no pull in sleep.
  It is not pull-down.
- **PB5**: `pb5_drive(1)` sets push-pull output, **no pull**, driven low.
- **LED colour index is not a bit mask.** The values are 0 off, 1 ch1 (PA6), 2 ch2 (PA5),
  3 ch3 (PA4), 4 ch1+ch2, 5 ch2+ch3, 6 ch1+ch3, 7 all, ≥ 8 off.
  - Battery colour: ch1 below 30 %, ch3 below 60 %, ch2 otherwise.
  - Modes 4–7 are 1 Hz ch1 blinks of 2, 3, 5 and 8 s (10 s timeout, open coil, low battery,
    short). The full table is in `decomp/include/led.h`.
- **ADC watchdog threshold** is `4914000 / (mV_at_gauge_seed − 1050)`, i.e. it trips when VDD falls
  1.05 V below the seeded resting voltage. It is ≈ 3.1 V only for a 4.15 V cell.
- **Idle low-voltage cut-off.** Any DMA round below 2850 mV, while not already flagged, turns the
  heater off and forces 0 %, the low-battery flag and LED mode 6.
- **Charge detect (PF1).**
  - Debouncing: the low and high sample counters are cumulative, not consecutive. 3 low samples
    assert charging; 5 high samples release it.
  - Status bit 0x40 simply follows the raw PF1 level.
  - Firing while charging: the state machine's only charge gate tests a byte that is only ever
    written with 0, so **charging may not block a draw**. Confirm on the bench.
- **Clocks.** Run: HSI 24 MHz (trim 0x1FFF0F10) × 2 PLL = 48 MHz, 1 wait state; LSI clocks the
  LPTIM. Sleep: switches to HSI and turns the PLL off before STOP (low-power regulator, WFI).
- **Watchdog.** About 98 ms in run mode (LSI/32, reload 100), refreshed at 100 Hz. In sleep it is
  LSI/256 with reload 625, about 4.9 s.
  - The LPTIM wake timer is LSI/128, ARR 0xFFFF, single shot, so it fires after ≈ 256 s.
  - **It cannot refresh the 4.9 s watchdog in time.** Unless an option bit freezes the IWDG in
    STOP, the pod probably resets about every 4.9 s while asleep. Check `g_reset_cause`
    (0x200000D0) after a sleep.
- **Sleep entry.**
  - Idle time is 2–3 s.
  - The STOP loop is skipped if a draw is in progress and the pod is not charging.
  - Wake pins: PA2 (0x4), PF1 (0x2) and PA12 (0x1000, only when not charging). Any other wake
    just refreshes the watchdog and goes back to STOP.
- **Stock bug, `uart_init`.** It leaves `GPIO_InitTypeDef.Speed` unset, so stack garbage is ORed
  into `GPIOA->OSPEEDR` (in stock this sets PA8/PA15 speed bits; harmless).
