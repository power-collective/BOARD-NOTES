# puya-vape — PY32F0 vape with ST7735 TFT and SPI-NOR asset flash

Backup copy of the internal flash of a disposable-vape controller built around a PuyaSemi
PY32F0-class MCU (marking illegible), with an ST7735-class TFT on SPI1 and a 2 MiB Puya P25Q16
SPI-NOR asset store on SPI2. The reverse-engineering work and notes live outside this repo, in
`puya-vape-tools/` of the parent working tree (`README.md` and `docs/HARDWARE_NOTES.md`, dated
2026-07-16/17); this folder only holds the dump.

## At a glance

| | |
|---|---|
| PCB marking | unknown (not in the notes; the SPI-NOR asset image header reads `XD0022V1`) |
| Product | unknown |
| MCU | PuyaSemi PY32F030x8/F003x8 class (DBGMCU IDCODE `0x60001000`, chip marking illegible), Cortex-M0+ r0p1, 64 KB flash / SRAM size not measured (initial SP `0x20001148`); clock not recorded here |
| Protection | not checked (RDP/SDK not recorded); the full 64 KB read out over SWD |
| Firmware dump | [`stock_firmware.bin`](stock_firmware.bin), md5 `5d846aeaa9f859a4e898409dcd36dc3e` (same md5 as `puya-vape-tools/stock_firmware.bin`); dumped in 8 × 8 KB segments, all seams verified continuous; no second independent dump recorded |
| Firmware status | static notes + Ghidra decompile (`puya-vape-tools/stock_decomp.c`, 357 functions); no rebuildable source |
| Key pins | PA0 slide switch (ADC ladder); PA2 draw sensor (digital, EXTI); PA8/PA9 heater (TIM1 CH1/CH2); PA5/PF3 status LEDs (TIM3 CH2/CH3); PF1 backlight (TIM14); PB1 battery (ADC ch9, ~2:1 divider); PA3/PA4 coil sense; SPI1 display (SCK PB3); SPI2 flash on PB6/PB7/PF0, CS PB8 |
| Bring-up | Glasgow `probe-rs` applet, SWD at 100 kHz, target powered from Glasgow for a cold power-cycle (firmware gates SWD seconds after boot); IWDG resets ~1.5–2 s after halt and DBGMCU cannot freeze it |
| Open questions | exact SCK/MOSI/MISO order on PB6/PB7/PF0; `XD0022V1` asset format decode |

## Documents

- [`README.md`](README.md) — this file
- [`stock_firmware.bin`](stock_firmware.bin) — 64 KB internal flash dump (vectors: SP `0x20001148`, reset `0x080000D9`)
- Outside this repo: `puya-vape-tools/README.md`, `puya-vape-tools/docs/HARDWARE_NOTES.md` (full running notes), `puya-vape-tools/asset_flash.bin` (2 MiB SPI-NOR dump, md5 `c69a040b5075195abdb8dc6293716f93`)

## Notes

- Closest firmware by shared code: BD0085 shares 31 % of 12-byte windows with this image (see
  [`../bd0085/README.md`](../bd0085/README.md)).
