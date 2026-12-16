# RAZ TN9000 / KRAZE controller board (XD0007): hardware and firmware behaviour

Everything here comes from static analysis of the three stock images (`rz_a.bin`, `rz_g1.bin`, `rz_w.bin`).
The analysis was checked by emulation: the rebuilt C behaves the same as stock (see `decomp/README.md`).
Nothing in this pass was measured on hardware. Detailed per-module notes are in `decomp/tools/notes_*.md`.
Where this file and those notes disagree, this file wins: timings and the role of PB2 were reconciled here.

## Summary

- **Parts:**
  - MCU: Nations N32G031 (Cortex-M0, QFN32), 48 MHz from HSI.
  - Display: 0.96" 80×160 TFT on SPI1, write-only.
  - External flash: 1 MB SPI NOR on SPI2, holding the UI bitmaps and the usage record.
  - Charger: LP4068 linear charger.
  - Heater: MOSFET gate on PB8.
  - Draw sensor: on PA0.
- **No buttons.** The only inputs are the draw sensor (PA0) and the charger-status line (PB2).
- **Panel controllers:**
  - Images a and g1 drive an **ST7735S**.
  - Image w drives a different controller, very likely an **NV3023**.
  - The pinout is the same in all three images; only the panel init differs.
  - This is the "incompatible" part. A firmware with the ST7735 init gives a white screen on a w board.
- **Firmware is one code base, three builds:**

  | Image | Version string / source | Differences from a |
  |---|---|---|
  | a | XD0007_MB_V0.6B (`n32g031-tools/stock_firmware.bin`), board YK656-XD0007-A-V2.0 | reference |
  | g1 | XD0007_MB_V0.6G1 | Timing and animation tweaks only (below) |
  | w | repaired `stock_firmware_v2.bin`, FLASH_FLAG `0xffffffff` board | NV3023 panel init, a different version bitmap, a live main-loop watchdog |

## Pinout (identical in a, g1, w)

| Pin | Function (run mode) | Configuration | Asleep (STOP) |
|---|---|---|---|
| PA0 | **Draw sensor**, high = drawing | input pull-down; EXTI0 on both edges (glitch counter) | input pull-down, EXTI0 rising = **wake** |
| PA1 | Battery voltage, divider ÷2 | analog, ADC ch1 (injected rank 1) | out low |
| PA2 | USART2 TX | AF4 | open-drain released |
| PA3 | USART2 RX | AF4 | open-drain released |
| PA4 | Panel power-rail enable, high = on | out PP | out low |
| PA5 | Indicator LED, TIM1_CH3 PWM 1333 Hz, **active low** | AF3 | out high (off) |
| PA6 | Backlight, TIM3_CH1 PWM 666 Hz, **active low** | AF2 | open-drain high (off) |
| PA7 | Hardware coil-sense tap. **Never sampled by stock** | analog | out low |
| PA8 | Flash CS# | out PP | out low |
| PA9 / PA10 / PA11 | Flash SCK / MISO / MOSI (SPI2) | AF0 | out low |
| PA12 | Bare pad | out low | out low |
| PA13 / PA14 | SWDIO / SWCLK | AF0 (pull-up / pull-down) | **floating input: SWD drops out while asleep** |
| PA15 | LCD CS | out PP | out low |
| PB0 | Coil-node sense | analog, ADC ch8 (injected rank 2) | out low |
| PB1 | Bare pad | out low | out low |
| PB2 | **Charger / USB-present status, low = charging** (LP4068 ~CHRG-style, open drain) | input pull-up | input pull-up, EXTI2 falling = **wake** |
| PB3 / PB5 | LCD SCK / MOSI (SPI1) | AF0 | out low |
| PB4 | Panel power sequencing | open-drain high at init, then driven low by main | out high |
| PB6 | LCD RESET (active low) | out PP | out low |
| PB7 | LCD D/C (low = command) | out PP | out low |
| PB8 | **Heater gate**, TIM8_CH1 PWM 500.3 Hz, **active high** | AF5 | out low |
| PC14 | Charger enable: driven low = charge, floating = charge off | out PP low / input | out low (charging allowed) |
| PC15 | Unused | input | out low |
| (internal) | VREFINT, ADC ch13 (injected rank 3) | | |

Uninitialised stack fields in several stock `GPIO_InitPeripheral` calls (pull/current) give odd but deterministic pull bits in the stock image. This matters only if you compare register dumps (see `decomp/tools/notes_system.md`).

## Clocks and time base

- **Clocks:**
  - SYSCLK = HCLK = PCLK2 = 48 MHz.
  - PCLK1 = 12 MHz. APB1 timers run at 24 MHz, because the prescaler is not 1 and the manual's ×2 rule applies.
- **TIM6** (PSC 0, ARR 12100) interrupts every **504 µs**. The ISR does three levels of work:

  | Level | Period | Work |
  |---|---|---|
  | Every ISR | 504 µs | UART frame-gap timer; battery sample ring |
  | Fast tick (every 2nd ISR) | **1.008 ms** | draw debounce, LED fade, heater-stuck watchdog, UI tick, `wait_ms` countdown, bus-timeout counter |
  | Slow tick (every 11th fast tick) | **11.09 ms** | idle counter, puff timer, animation pacing, 10 s cut-off |

- **Cross-checks:** this rate matches the firmware's own constants. A puff is capped at 905 slow ticks ≈ 10.04 s, and the usage counter is credited 1000 centiseconds at that point.
- **Correction:** the `notes_ui.md` and `notes_power.md` drafts assumed 252 µs. Double their times.

## Behaviour

### Boot
1. **Bring-up:** GPIO, timers, PWM pins, panel power (PB4 low, PA4 high), ADC (200 ms settling), `wait_ms(500)`.
2. **Peripherals:** SPI2 flash, SPI1 LCD with a blocking panel init, USART2.
3. **State:** reads the usage record from flash, seeds the battery level, draws the home screen, arms the software watchdogs.

### Draw → fire
- **Draw detection:** PA0 is polled at 1 kHz. It must be high for ≥ 2 ticks.
- **Draw blocked:**
  - If the battery is at level 0, the draw only wakes the backlight.
  - A "glitch" lockout (≥ 30 PA0 bounces in 120 ms) also blocks firing until the charger is plugged in again.
- **Coil check:** about 1 ms of full PWM, then R = 0.028·Vb/(Va−Vb), with Va = battery and Vb = coil node.
  - Short if R ≤ 0.6 Ω; open if R ≥ 3.0 Ω or not measurable.
  - Either result just refuses to fire. No error screen is shown.
- **Power:** constant power equivalent to 3.42 V DC.
  - duty = min(1, 1.011·(3.4/Vbat)²) × 10661, with Vbat = raw·0.001465 (fixed scale, no VREFINT correction).
  - The duty is recomputed whenever the coil node reads above 2.0 V.
- **Stops:**
  - Release: PA0 low for 2 ticks.
  - **10.04 s** maximum puff.
  - Under-load battery cut-off: 3.05 / 2.90 / 2.85 V, chosen by resting voltage (> 3.90 / > 3.70 / otherwise). This shows screen 5 and returns home.
  - Heater-stuck watchdog: > 30 ticks with the coil-node ADC > 1000 and no draw resets the MCU.
- **Draw lockout:** holding a draw > 20.2 s (g1: 15.1 s) sets a flag that blocks the next firing. It is cleared by a charger edge.
- **Usage:**
  - Each puff adds its length × 1.1 (in centiseconds) to the u32 at 0x20000158. A 10 s cut-off adds 1000.
  - On any change the value is saved to flash at 0xF8000 as a 4-byte little-endian value plus a 0xBB tag. The save is one 4 KB erase plus a 5-byte program.

### Battery and charger
- **Voltage:** V = 2·raw·(1.21 V / VREFINT raw). The firmware assumes an exact ÷2 divider. The bench board measured 1.9818, so real ≈ 0.991 × firmware.
- **Gauge:** 11 levels (0–10) with hysteresis. Rising thresholds are 3.42–3.97 V, falling 3.38–3.93 V.
  - Level 0 rises again only while charging.
  - Seeding at boot uses 3.40–3.95 V.
  - Full tables are in `notes_power.md`.
- **Filtering:** 12 samples; the 4 extremes are dropped and the middle 8 averaged. The gauge freezes for 1.26 s after a puff.
- **Charging (PB2 low):**
  - Every ~3.0 s the charger is switched off (PC14 floated) for ~4 ms to take a rested reading.
  - PC14 is also floated while firing and released at heater-off.
  - Charge is "full" at level 10 and above 4.06 V.
  - Battery-dead flag: set at ≤ 2.4 V, cleared at ≥ 2.5 V.
- **Display:** no percentage is ever shown, only icons.

### Screens (80×160 portrait; images are raw RGB565 big-endian in the SPI NOR)

| # | Screen | Entered by | Content / duration |
|---|---|---|---|
| 0 | Home | default | background @0x0, battery icon frame 0–10 (72×72 at 4,6), juice icon 0–6 (72×72 at 4,82). Each icon blinks at its lowest level. While charging, the battery icon animates every ~350 passes |
| 1 / 2 | Panel power-up after wake (2 = woken by a draw, goes on to fire) | wake from STOP | reset 120 ms, SLPOUT 160 ms, init, DISPON |
| 3 | Firing | draw | 16-frame 80×160 animation @0x33D00, stride 0x6400 |
| 4 | Charger plugged | PB2 falling edge | plug-in background @0x97D00 + 29-frame 35×87 logo wipe @0x9E100, then home after ~3 s |
| 5 | Puff aborted (battery cut-off) | ADC ISR | heater off, home after 10 ticks. No error picture |
| 8 | 10 s cut-off | TIM6 ISR | heater off, home |
| 9 | Version bitmap (in MCU flash) | **5 charger plug-ins within ~11 s** | ~2 s, then home |
| 10 | After-puff | puff end | the animation continues 2.5 s (g1: 3.5 s) |

- **Juice icon:** index = 0 if usage ≥ 228000, else 6 − usage/38000.
  - Units are centiseconds, so each step is ~6.3 min of heating and empty is ~38 min.
- **Backlight:** dims from 3.3 s idle to 0 at 5.5 s.
- **LED:** solid while firing, breathing after a puff (2.0 s up, 0.6 s down). LED changes happen only while PB2 is low.

### Sleep
- **When:** after **~5.5 s idle**, if the charger is absent (PB2 high), the heater is off and no screen is pending.
- **How:** STOP mode.
  - Every peripheral is de-initialised and the pins are parked as in the table.
  - SWD pins go floating, so attach the debugger within ~5 s of a wake, or with the charger plugged in.
- **Wake sources:** only PA0 rising (draw) and PB2 falling (charger plugged). After wake everything is re-initialised except the panel init.
- **Draw-wake:** goes straight to a coil check and firing.
- **UART:** RX does not wake the chip.

### Watchdogs (software only; the IWDG is unused)
- **Bus timeout:** the vendor-modified `SPI_I2S_GetStatus` / `DMA_GetFlagStatus` reset the chip when a flag wait exceeds 50 ms.
- **Tick stall:** > 30000 main-loop passes without a slow tick resets.
- **Main-loop stall:** **live only in w** (> 500 slow ticks ≈ 5.5 s). In a/g1 its counter is never incremented.
- **Faults:** HardFault resets.

## USART2 protocol (57600 8N1, PA2 TX / PA3 RX, awake only)

- **Framing:** a frame ends after ~3–3.5 ms of RX silence. ≤ 3 bytes = command, ≥ 133 bytes = data block; anything in between is ignored.
- **Replies:** always 3 bytes.

| Host → device | When | Reply |
|---|---|---|
| `01 01 AA` | normal mode | `6F 6B 00` ("ok"); enters **upload mode** |
| `01 01 EE` | upload mode | `6F 6B 00`; leaves |
| 128 data bytes + L + u32 LE checksum (16-bit sum of the first L bytes) | upload mode | `6F 6B 00`, preceded by `55 AA 00` on a bad checksum (block dropped) |

- **Writes:** good blocks are written to the SPI NOR **sequentially from address 0** (block n → n·128). Sector 0 is erased on the first block, then the next 4 KB sector every 32 blocks.
- **Ending upload mode:** `01 01 EE`, 10 s without RX, or the 5.5 s idle sleep.
- **Missing commands:** there is no read-back, status, factory-test or juice-reset command.
- **Resetting the juice meter** through this link would mean re-sending all ~1 MB from address 0.
- **On w:** upload mode resets after ~5.5 s (the main-loop watchdog isn't fed there), so this path is effectively unusable.

## External SPI NOR

- **Bus:** SPI2 mode 3, PCLK2/4 = 12 MHz.
- **Commands used:** `03` read (no dummy byte), `02` page program, `20` 4 KB erase, `06` write enable, `05` status. No JEDEC ID and no deep power-down: the flash stays powered while asleep, with CS low.
- **Blits:** one continuous `03` read streamed by DMA through a 2 × 512-byte ping-pong buffer at 0x2000022C into SPI1. The RAZ-RE readme says "4096-byte chunks"; that is wrong.
- **Image map:**

  | Address | Content |
  |---|---|
  | 0x00000 | home background 80×160 |
  | 0x06400 | battery icons 11 × 72×72 (stride 0x2880) |
  | 0x22180 | juice icons 7 × 72×72 |
  | 0x33D00 | firing animation 16 × 80×160 |
  | 0x97D00 | plug-in background (the readme says unused; it is used) |
  | 0x9E100 | logo wipe 29 × 35×87 (stride 0x17CA) |
  | 0xF8000 | usage record |

## Panel

- **Common to all images:**
  - SPI1 mode 3 at 12 MHz, 8-bit.
  - RGB565 sent high byte first.
  - Window `2A 00 x+24 00 x+24+w−1`, `2B 00 y 00 y+h−1`, `2C`: column offset 24, row offset 0.
  - Stock raises CS after every fill or blit, which DISPLAY_DRIVER_INFO.md says it never does.
  - The solid fill sends twice the needed halfwords (a stock bug, harmless).
- **a / g1, ST7735S:** `B1 05 3A 3A`, `B2 …`, `B3 …×6`, `B4 03`, `C0 0E 0E 04`, `C1 06`, `C2 0D 00`, `C3 8D 2A`, `C4 8D EE`, `C5 03`, `36 C8`, `E0`/`E1` gamma ×16, `3A 05`.
- **w, NV3023-style:** `FF A5`, then 19 vendor registers, two 16-register gamma blocks `70–7F` / `A0–AF`, `FF 00`, `11`, `36 08`. COLMOD `3A 65` sits inside the bank.
  - The full table and a minimal sequence for custom firmware are in `decomp/tools/notes_lcd.md`.
  - MADCTL differs (no MX/MY on w), but the window offsets are the same.
- **For the watch project:**
  - To support both boards, carry both init tables. Pin and SPI code needs no change.
  - The firmware cannot tell the panels apart: there is no read line (MISO). Detection would have to come from the MCU (for example the FLASH_FLAG/UID difference noted in n32g031-tools), or from a build-time choice.

## g1 and w differences in detail

- **g1 vs a:**
  - Draw lockout 15000 instead of 20000 fast ticks.
  - Firing animation advances every > 8 instead of > 4 slow ticks.
  - After-puff animation 3500 instead of 2500 ticks, and it clears the idle timer on each pass.
  - The power-up state machine also turns the backlight on when the screen is 2 or 3.
  - Different version bitmap; one extra unused background pointer (0xD53E2).
- **w vs a:**
  - NV3023 init table.
  - Version bitmap 70×32 at (5,64) instead of 60×32 at (10,64).
  - The slow tick increments 0x2000004C, and the main-loop-stall threshold is 500 instead of 50 (it is live only in w).
  - main has one NOP less.

## Corrections to earlier notes (n32g031-tools docs, RAZ-RE readme)

- **PB2** is a charger/USB-present status input, low = charging. It is not a second draw sensor or a button: it triggers the plug-in screen and the charging animation, and gates PC14.
- **Sleep:** "SWD gated a few seconds after boot" is the 5.5 s idle STOP sleep.
- **SPI2** stays powered while awake. It is parked only before sleep.
- **PA7** is never converted. The coil sense the firmware uses is PB0 / ch8.
- **PA5:** the LED is active low and dims together with the backlight.
- **PB8:** the heater is active high.
- **`stock_firmware_v2.bin`** is not garbage: it is a rotated dump of the w image (see `README.md`).
- **Readme image map:** 0x97D00 is used. The logo wipe plays at plug-in, not at boot. Blit chunks are 512 bytes.

## Open questions (need hardware)

- Confirm PB2 = LP4068 ~CHRG (or VBUS detect) with a meter.
- The w panel's controller part number (read the FPC marking).
- Re-dump the w board twice and compare (see `README.md` for the tool): its rodata bitmaps can't be cross-checked.
- The YK656 V1.8 board, said by RAZ-RE to have a different pinout, has no dump here. None of the three images has a different pinout.
