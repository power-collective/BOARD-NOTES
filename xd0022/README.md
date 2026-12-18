# XD0022 — PY32F030 dual-coil vape with TFT and SPI-NOR graphics

Dual-coil disposable vape with an 80×160 colour TFT whose graphics stream from a 2 MB SPI NOR. Two
units are on record:

- **Unit 0**, July 2026: the former `puya-vape/` folder. Its notes are now
  [UNIT0_2026-07.md](UNIT0_2026-07.md) and its dump is
  [`dumps/unit0_flash_2026-07.bin`](dumps/unit0_flash_2026-07.bin).
- **Unit 1**, first contact 2026-12-17: flash read twice, SRAM dumped twice, and a one-attach register
  snapshot.

Both units run the same firmware. So do the two XD0022 images in winner10920's RAZ-RE ([`Variants/XD0022`](https://github.com/winner10920/RAZ-RE/tree/292a70da6a06fb74e5098b2e6c3504dec5fabfb8/Variants/XD0022), boards `XD0022_MD_V0.6` and `XD0022_V0.5A1`): byte-identical to ours except the usage counter (308 300 and 321 337). The images differ only in the usage counter at `0x0800FF04`.
That firmware is now rebuildable source in [`decomp/`](decomp/README.md), with module notes in
`decomp/tools/notes_*.md`.

## At a glance

| | |
|---|---|
| PCB marking | `XD0022_MB_V0.6` `20241115` (unit 1; asset-flash header `XD0022V1`) |
| Sold as | unknown (photo of the intact device needed) |
| Product | dual-coil disposable vape: 80×160 TFT, three-position slide switch, draw sensor, two status LEDs |
| MCU | PY32F030x8 class (DBGMCU IDCODE `0x60001000`), Cortex-M0+ r0p1, 48 MHz (HSI 24 MHz × 2 PLL), 64 KB flash / 8 KB RAM; chip marking illegible |
| Protection | none: RDP level 0 (FLASH_OPTR `0xBAAA`), SDKR `0x1F` (empty SDK range), WRPR `0xFFFF` |
| Firmware dumps | unit 1: [`dumps/flash.bin`](dumps/flash.bin), md5 `2f7688a1282ceca5d3bede4ba5a90ff5`, read twice, identical, plus `dumps/sram_{1,2}.bin`. Unit 0: [`dumps/unit0_flash_2026-07.bin`](dumps/unit0_flash_2026-07.bin), md5 `5d846aeaa9f859a4e898409dcd36dc3e` |
| Firmware status | rebuildable source in [`decomp/`](decomp/README.md): 218 application functions in C, emulator-verified against stock; not run on hardware |
| Display | 80×160 RGB565 TFT on SPI1 (SCK PB3, MOSI PA12, CS PA15, D/C PB5, RESET PB4); three panel controllers supported, picked by a bit-banged RDDID at boot ([display.c:7](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/display.c#L7), [mainloop.c:189](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L189)); backlight TIM14 CH1 on PF1 |
| Asset flash | Puya P25Q16, 2 MB (JEDEC `85 60 15`), on SPI2: SCK PF0 (AF3), MOSI PB7 (AF1), MISO PB6 (AF3), CS PB8 as GPIO ([mainloop.c:496](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L496); AF numbers per the PY32F030 datasheet, table 4-5/4-6); pixels go NOR → SPI2 RX DMA → SPI1 DR without passing through RAM ([display.c:880](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/display.c#L880)) |
| Key pins | PA2 draw sensor, high while drawing ([ui.c:124](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/ui.c#L124)); PA0 slide switch on the ADC ([board.c:446](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/board.c#L446)); PA8/PA9 heaters A/B, TIM1 CH1/CH2 at 2.09 kHz ([fire.c:364](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/fire.c#L364)); PA3/PA4 coil sense; PB1 battery through a 2:1 divider; PA5/PF3 status LEDs, TIM3, active low; PA6 high and PA1 low = charging ([board.c:382](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/board.c#L382)); PA11 pauses the charger during measurements (below); PB0 (active low) / PB2 (active high) = display/NOR power enables (below); PA7 low = sleep in 50 ms; PA10 unused |
| Bring-up | Black Magic Probe (ESP32-C6) over SWD. The firmware turns PA13/PA14 into inputs before STOP and restores them on wake, so wake the device to attach ([mainloop.c:964](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L964)). IWDG about 3.9 s; host-side kicks of `IWDG_KR` between 4 KB reads |
| Supply | VDD from a 3.00 V ±5 % regulator (2.85–3.15 V); unit 1's ADC put it at 3.03 V. The firmware's puff-start battery estimate assumes 3.0 V |
| Open questions | what drives PA7 (code: low = go to sleep); which rail PB0 and PB2 each switch — both board-side, not answerable from the code |

## Documents

- [`README.md`](README.md) — this file
- [`UNIT0_2026-07.md`](UNIT0_2026-07.md) — July notes on unit 0 (formerly `puya-vape/`): rail sweep, live pin-detach tests, asset-flash dump and image recovery
- [`first_contact.txt`](first_contact.txt), [`live_snapshot_1.txt`](live_snapshot_1.txt) — unit 1 identity reads and one-attach register dump
- [`dumps/`](dumps/) — `flash.bin` (unit 1), `sram_1.bin` / `sram_2.bin` (unit 1, halted), `unit0_flash_2026-07.bin`
- [`decomp/README.md`](decomp/README.md) — rebuildable source: status, what the firmware does, tests, build
- `decomp/tools/notes_core_a.md` (board: ADC, battery, switch, coil measurement, EXTI), `notes_core_b.md` (boot, main loop, tick, sleep/wake, watchdogs), `notes_modes.md` (UI states, draw sensor, heater control), `notes_display.md` (panels, NOR, asset map)

## Unit 1 first contact (2026-12-17)

Read over SWD with the Black Magic Probe (ESP32-C6, v1.6.1-107). Everything was read-only.

| | |
|---|---|
| Core | Cortex-M0+ (CPUID `0x410CC601`), DBGMCU IDCODE `0x60001000` |
| Flash | image `0x08000000`–`0x0800CF67`, plus a usage record `{0xBBAA55BB, usage}` at `0x0800FF00` |
| Vectors | SP `0x20001148`, reset `0x080000D9` |
| Option bytes @1FFF0E80 | `4555BAAA FF0000FF` |
| UID @1FFF0E00 | `41503453 38303707 00E37F4A 47044878` (unit 0: `4150344E 30313905 00076B46`) |
| IWDG | running, PR 3, RLR `0xFA0` (about 3.9 s) |
| Usage counter | unit 1 344 673, unit 0 338 143 (firmware threshold 226 000, see below) |

**Supply and battery (unit 1).** The firmware's own reading in RAM was 4.31–4.33 V, 5 bars, and
the charger-detect bit was set: it was charging. VDD comes from a 3.00 V ±5 % regulator
(2.85–3.15 V). The ADC agrees: VREFINT 1623 gives 3.03 V. So does the firmware, whose puff-start
battery estimate assumes a 3.0 V rail ([fire.c:86](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/fire.c#L86)).

The brown-out monitor sits very close to that rail. It is set to PVD level 6
([board.c:21](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/board.c#L21)), which per the datasheet trips at 2.90 V typical on a falling
supply (2.80–3.00 V) and releases at 3.00 V typical (2.90–3.10 V). When it trips during a puff,
the heaters stop and screen state 10 shows.
- **At nominal**, it trips only when the regulator drops out, that is when the cell sags under load.
- **At the bottom of the regulator's tolerance** (2.85 V), with a chip whose threshold is near
  the top of its range, it could trip without any sag, or fail to release. The tolerance bands
  overlap.
- **Unit 1** at 3.03 V has margin on a typical part.

## What the firmware does (from the port)

- **Draw sensor PA2.** A puff starts when PA2 has been high for 2 ms and the coil check passes.
  The check needs both coils between 0.6 and 3.2 Ω ([mainloop.c:1122](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L1122)).
  If it fails there is no heat and no error screen.
- **Lockout.** A draw held longer than 20 s, or 30 draws without a 0.5 s pause, locks the device.
  Moving the switch to off and back clears it ([ui.c:141](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/ui.c#L141)).
- **Slide switch PA0** ([board.c:446](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/board.c#L446)):
  - low (raw < 300): both coils;
  - middle (raw 2001–3200): off;
  - high (raw > 3200): one coil, alternating every 8 s of puffing.
- **Heaters.** TIM1 at 2.09 kHz drives PA8/PA9 with constant RMS: duty = 1000·(V_target/V_batt)²
  ([fire.c:339](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/fire.c#L339), [mainloop.c:1240](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L1240)).
  - Target 3.45 V when the battery is above 3.70 V, otherwise 3.25 V.
  - In dual mode coil B runs at 3.0 V.
  - Once the usage counter passes 226 000, both coils run on the "worn" setpoints: A 3.25 V,
    B 3.0 V ([mainloop.c:62](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L62)).
- **Cut-offs:**
  - 10 s per puff ([mainloop.c:58](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L58));
  - battery sag to 3.00, 2.90 or 2.85 V, depending on the resting voltage ([board.c:183](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/board.c#L183));
  - the brown-out cut (PVD).
- **Battery.** V = 2.4·PB1/VREFINT. The screen shows 0–5 bars, with thresholds at 3.50, 3.62,
  3.74, 3.84 and 3.96 V ([mainloop.c:1280](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L1280)).
- **Juice gauge.** It shows 5 − usage/73 500 segments and is empty from 330 000
  ([display.c:233](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/display.c#L233)). Both dumped units are past that point, so both show an
  empty tank but still fire.
- **Sleep.** The device enters STOP after 7 s idle; it never sleeps while charging.
  - Wake sources: PA0 on either edge, PA1 falling, PA2 rising.
  - LPTIM wakes the chip every 0.4 s, but only to kick the IWDG.
- **Pins the code settles without a schematic:**
  - **PA11, charger pause.** While charging, PA11 goes low before each battery sample or puff
    coil check and back high when the sample or puff ends ([board.c:372](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/board.c#L372)).
    High otherwise.
  - **PB0 / PB2, display/NOR power.** Run state is PB0 low and PB2 high
    ([mainloop.c:121](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L121)). Before STOP the firmware reverses both and drives
    every TFT and NOR bus line low ([mainloop.c:964](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L964)), the usual way to
    avoid back-powering a switched-off chip.
  - **PA7.** Low for more than 10 ms sets the idle timer so the device sleeps 50 ms later
    ([mainloop.c:1353](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L1353)).
  - **PA10** is configured as an input with pull-up and never read.
  - **Sleep parking.** Heater gates PA8/PA9 go low, and the active-low LEDs and backlight go high
    (off).
- **Software watchdogs.** The chip resets if the main loop is silent for 5 s, or if 30 000 passes
  go by without a tick. It also resets if either coil-sense input stays above 1000 counts for more
  than 30 ticks while not firing.

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-17 | README.md | PCB marking not recorded | `XD0022_MB_V0.6` `20241115` | read off unit 1's board |
| 2026-12-17 | README.md, UNIT0_2026-07.md | SPI2 SCK/MOSI/MISO order on PB6/PB7/PF0 open | PF0 SCK, PB7 MOSI, PB6 MISO | AF numbers in [mainloop.c:496](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L496) against the PY32F030 datasheet AF tables |
| 2026-12-17 | UNIT0_2026-07.md | VDD a regulated 3.34–3.38 V | 3.00 V ±5 % regulator (unit 1 reads 3.03 V); the firmware assumes 3.0 V | [fire.c:86](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/fire.c#L86) |
| 2026-12-17 | UNIT0_2026-07.md | PA11, PB0, PB2 "control lines, roles unknown" | PA11 charger pause; PB0/PB2 display/NOR power enables | [board.c:372](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/board.c#L372), [mainloop.c:964](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L964) |
| 2026-12-17 | decomp/src/mainloop.c, board.c (comments) | Pin levels in the GPIO bring-up, sleep parking and PA11 helpers written with the old, swapped helper names | Corrected (code unchanged) | `gpio_clr` writes BRR (0x28), `gpio_set` BSRR (0x18) |
| 2026-12-17 | (folder) | `puya-vape/`, board unknown | Merged here as unit 0: same firmware as XD0022 unit 1 | identical images apart from `0x0800FF04` |
| 2026-12-17 | UNIT0_2026-07.md | One ST7735 panel | Three panel controllers, chosen by RDDID ID `33 30 23` / `33 30 25` / `83 76 0F` | [mainloop.c:189](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L189), [display.c:7](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/display.c#L7) |
| 2026-12-17 | UNIT0_2026-07.md | `FUN_08003210` = set high, `FUN_08003214` = set low | Inverted: `0x08003210` writes BRR (low), `0x08003214` writes BSRR (high); now `gpio_clr` / `gpio_set` | `decomp/src/display.c` (`PIN_LO` / `PIN_HI`) |
| 2026-12-17 | UNIT0_2026-07.md | `FUN_080052c8` sets the heater duty | It is `HAL_SPI_IRQHandler`; the duty is set in `fn_08009904` / `fn_080097d4` | [fire.c:364](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/fire.c#L364) |
| 2026-12-17 | UNIT0_2026-07.md | Backgrounds use an undecoded compressed format (`FUN_08009cc8` → `FUN_08005be4`) | That path is `HAL_SPI_Transmit_DMA` of a raw RGB565 image from MCU flash. Backgrounds are raw RGB565; the noise came from corrupt chunks in the asset dump | `decomp/tools/notes_display.md` |
| 2026-12-17 | UNIT0_2026-07.md | PB5 "data or DC", PA12 unknown, PA15/PB4 roles unknown | PB5 D/C, PA12 MOSI, PA15 CS, PB4 RESET | [display.c:7](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/display.c#L7) |
| 2026-12-17 | UNIT0_2026-07.md | SWD dies "seconds after boot" (`FUN_080081ca`) | `0x080081CA` restores SWD; the pins are dropped before STOP (`fn_08008288`) and restored on wake | [mainloop.c:964](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/mainloop.c#L964) |
| 2026-12-17 | UNIT0_2026-07.md | PA2 held for 500 counts = sustained draw | A puff starts after 2 ms high; 20 s held = lockout | [ui.c:141](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/ui.c#L141) |
| 2026-12-17 | UNIT0_2026-07.md | Battery measured through the PB1 divider, "not by the Vrefint ratio" | Both: V = 2·PB1·(1.2 V / VREFINT); VREFINT is ADC channel 12 | [board.c:183](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0022/decomp/src/board.c#L183) |
