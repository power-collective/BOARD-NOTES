# puya-vape — PY32F0 vape with ST7735 TFT and SPI-NOR asset flash

Backup copy of the internal flash of a disposable-vape controller built around a PuyaSemi
PY32F0-class MCU (marking illegible), with an ST7735-class 80×160 TFT on SPI1 and a 2 MiB Puya
P25Q16 SPI-NOR asset store on SPI2. The reverse-engineering work lives outside this repo, in
`puya-vape-tools/` (in the parent py32-board-tools workspace): `README.md` and
`docs/HARDWARE_NOTES.md`, dated 2026-07-16/17, plus `recovered_pngs/README.md` and
`RE_METHODOLOGY.md` §5–6 for the asset dump and image format. This folder holds the dump; the
established facts from those notes are collected below, each with its origin.

## At a glance

| | |
|---|---|
| PCB marking | unknown (not in the notes; the SPI-NOR asset image header reads `XD0022V1`, and other workspace notes call this "the XD0022 board") |
| Sold as | unknown (photo of the intact device needed) |
| MCU | PuyaSemi PY32F030x8/F003x8 class (DBGMCU IDCODE `0x60001000`, chip marking illegible), Cortex-M0+ r0p1 (CPUID `0x410CC601`), 64 KB flash / SRAM size not measured (initial SP `0x20001148`); clock not recorded. VDD is a regulated ≈ 3.3 V LDO rail, not the raw cell (rail sweep, see Power) |
| Protection | not checked (RDP/SDK not recorded); the full 64 KB read out over SWD |
| Firmware dump | [`stock_firmware.bin`](stock_firmware.bin), md5 `5d846aeaa9f859a4e898409dcd36dc3e` (same md5 as `puya-vape-tools/stock_firmware.bin`); dumped in 8 × 8 KB segments, all seams verified continuous; no second independent dump recorded |
| Firmware status | static notes + Ghidra decompile (`puya-vape-tools/stock_decomp.c`, 357 functions); no rebuildable source |
| Key pins | PA0 slide switch (ADC ladder); PA2 draw sensor (digital, EXTI); PA8/PA9 heater (TIM1 CH1/CH2); PA5/PF3 bottom/top status LEDs (TIM3 CH2/CH3); PF1 backlight (TIM14); PB1 battery (ADC ch9, ~2:1 divider); PA3/PA4 coil sense; SPI1 display (SCK PB3); SPI2 flash on PB6/PB7/PF0, CS PB8 (all live-confirmed, see Pins) |
| Display | ST7735-class 80×160 TFT on SPI1 (mode 0, 8-bit, fastest prescaler), backlight PWM on PF1 |
| Asset flash | Puya P25Q16, 2 MiB (JEDEC `85 60 15`), on SPI2 with DMA, read with opcode `0x03`; image header `XD0022V1`; dump `puya-vape-tools/asset_flash.bin` (md5 `c69a040b5075195abdb8dc6293716f93`) has corrupted ~1 KB chunks |
| Bring-up | Glasgow `probe-rs` applet, SWD at 100 kHz, target powered from Glasgow for a cold power-cycle (firmware gates SWD seconds after boot); IWDG resets ~1.5–2 s after halt and DBGMCU cannot freeze it; kicking `IWDG_KR` from the host removes the limit |
| Open questions | exact SCK/MOSI/MISO order on PB6/PB7/PF0; byte order of the small glyph tables (little-endian per `HARDWARE_NOTES.md`, big-endian per `recovered_pngs/README.md`); the encoded background asset format; a clean re-dump of the asset flash |

## Documents

- [`README.md`](README.md) — this file
- [`stock_firmware.bin`](stock_firmware.bin) — 64 KB internal flash dump (vectors: SP `0x20001148`, reset `0x080000D9`)
- Outside this repo (in the parent py32-board-tools workspace): `puya-vape-tools/README.md`, `puya-vape-tools/docs/HARDWARE_NOTES.md` (full running notes, source of the facts below), `puya-vape-tools/recovered_pngs/README.md` (asset map), `puya-vape-tools/asset_flash.bin` (2 MiB SPI-NOR dump), `RE_METHODOLOGY.md` §5–6 (asset dump and bitmap recovery method)

## Identity (live, 2026-07-16)

From `puya-vape-tools/docs/HARDWARE_NOTES.md`, "MCU identity".

| | |
|---|---|
| CPUID | `0x410CC601` → Cortex-M0+ r0p1 |
| DBGMCU IDCODE | `0x60001000` → DEV_ID `0x1000`, PY32F030x8/F003x8 class (`py32f030x8` probe-rs profile works) |
| UID | `4150344E 30313905 00076B46` |
| Flash | 64 KB; image 64 % populated (last real byte `0xFF06`) |
| Vectors | SP `0x20001148`, reset `0x080000D9`, NMI `0x080071CD`, HardFault `0x080062D9` |
| Peripherals referenced | RCC, GPIOA/B/F, TIM1, TIM3, TIM14, TIM16/17, FLASH, DMA, EXTI, PWR, SPI1, SPI2, ADC, SYSCFG, LPTIM, IWDG; no COMP, no WWDG |

## Pins (live snapshot 2026-07-16/17 + per-pin detach tests)

From `puya-vape-tools/docs/HARDWARE_NOTES.md`, "Pin map", "PWM outputs" and "External SPI-NOR
flash". Outputs were confirmed by detaching each AF pin from its timer live and watching which
output went dark.

| Pin | Config | Function | Evidence |
|---|---|---|---|
| PA0 | ADC ch0 (also EXTI0_1) | three-position slide switch, resistor ladder: raw ≈ 3863 / 2602 / 133 (≈ VDD / 0.63·VDD / GND) | live per-channel ADC reads in all three positions |
| PA2 | input, pull-down, EXTI2 rising | draw sensor, digital output; polled and debounced by the main loop (`FUN_08004480(GPIOA, 0x4)`), 500-count hold = sustained draw; the EXTI only wakes / re-arms | decompile + live; no button on the device |
| PA3 / PA4 | analog, ADC ch3 / ch4 | coil sense (0 V at rest) | live ADC |
| PA5 | AF13, TIM3_CH2 | bottom status LED | live detach |
| PF3 | AF13, TIM3_CH3 | top status LED | live detach |
| PF1 | AF13, TIM14_CH1 | display backlight | live detach |
| PA8 / PA9 | AF2, TIM1_CH1 / CH2 | heater A / B, driven in lockstep (CCR 0 at rest, set to duty on draw by `FUN_080052c8`); TIM1 ARR 999, CCER `0x0011`, MOE set | live TIM1 read; not driven live |
| PB1 | analog, ADC ch9 | battery via an external ~2:1 divider | rail sweep 3.0–4.2 V |
| PB3 | AF0 | SPI1 SCK (display) | live + SPI1 MspInit `FUN_080067d0` |
| PB5 | output | display data or DC line (not pinned) | live snapshot |
| PA12 | AF0 | configured with PB3 by the SPI1 MspInit | decompile |
| PB6 / PB7 / PF0 | AF3 / AF1 / AF3 | SPI2 bus to the asset flash (SCK/MOSI/MISO order not resolved) | SPI2 MspInit `FUN_0800abd8`, live AF |
| PB8 | output, idle high | SPI2 flash CS, bit-banged | `FUN_08004492(GPIOB, 0x100, lvl)` |
| PA13 / PA14 | AF0 | SWD; `FUN_080081ca` reconfigures them a few seconds after boot, which is why a cold power-cycle is needed to attach | decompile + bring-up |
| PA11, PA15, PB0, PB2, PB4 | GPIO outputs | control lines, roles unknown | live snapshot |

ADC: continuous scan of channels 0, 3, 4, 9, 12 (`CHSELR = 0x1219`).

## Power

From `puya-vape-tools/docs/HARDWARE_NOTES.md` (rail sweep 2026-07-17): sweeping the supply from
3.0 to 4.2 V, PB1 (ch9) tracks the battery at ≈ 0.49–0.53 × VB, while the Vrefint count does
**not** scale inversely, so **VDD is a regulated ≈ 3.34–3.38 V LDO rail** (it drops out near
3.0 V). Battery voltage is measured through the external divider on PB1, not by the Vrefint
ratio used on the BD00xx / XF0013MB boards.

## Display and asset flash

From `puya-vape-tools/docs/HARDWARE_NOTES.md`, `puya-vape-tools/recovered_pngs/README.md` and
`RE_METHODOLOGY.md` §5–6 (all in the parent py32-board-tools workspace).

- **Display:** ST7735-class TFT, 80×160, on SPI1 (`0x40013000`, master, mode 0, 8-bit, fastest
  prescaler), SCK on PB3; init `FUN_08006944`. Backlight = TIM14_CH1 PWM on PF1.
- **Asset flash:** Puya P25Q16, JEDEC `85 60 15`, 2 MiB, on SPI2 (`0x40003800`, master, mode 0,
  8-bit, enabled only during a DMA burst, IRQ 26). `FUN_08006734(dest, addr24, len)` asserts CS on
  PB8, sends `0x03` + 24-bit address and DMA-receives the payload.
- **Asset map** lives in the firmware, not in the flash: blit calls
  `FUN_08009c80(x, y, w, h, flash_addr)` plus `{dims, addr}` tables. Known sets: 80×160 animations
  at `0x0f460 + i·0x6400` and `0xa5460 + i·0x6400`; 54×124 sprites at `0x141820` / `0x18ffa0`
  (+ `i·0x3450`); 18×48 at `0x141160`; 32×62 sprites (table `0x0800b2a4`); two glyph sets (tables
  `0x0800b27c`, `0x0800b204`).
- **Pixel format:** raw RGB565 for the streamed assets (the blit path passes `w·h·2` bytes
  straight through); the 80×160 frames are big-endian. The backgrounds (blits at `0x8` /
  `0x6408`) decode to noise as raw RGB565; the firmware has a decoder path
  (`FUN_08009cc8` → `FUN_08005be4`) for a compressed asset class, not yet decoded.
- **The dump is partly corrupt.** `asset_flash.bin` (md5 `c69a040b5075195abdb8dc6293716f93`,
  header `XD0022V1`) has reproducible bands where whole ~1 KB reader chunks returned a stale
  buffer; those bytes are lost (`recovered_pngs/README.md`). The earlier 7-offset spot check
  passed but could not catch this. The planned re-dump (`asset_flash_v2.bin`) is still empty.

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md | MCU, display, asset-flash and pin facts only referenced, kept outside the repo | Brought in with their origin; asset dump marked partly corrupt; glyph byte-order disagreement listed as an open question | `puya-vape-tools/docs/HARDWARE_NOTES.md`, `puya-vape-tools/recovered_pngs/README.md`, `RE_METHODOLOGY.md` §5–6 (in the parent py32-board-tools workspace) |

## Notes

- Closest firmware by shared code: BD0085 shares 31 % of 12-byte windows with this image (see
  [`../bd0085/README.md`](../bd0085/README.md)).
