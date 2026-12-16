# YK656-XD0007-A-V2.0 — RAZ TN9000 / KRAZE controller (XD0007 board family)

The N32G031 controller of the RAZ TN9000 / KRAZE disposable vape: 80×160 TFT, 1 MB external SPI NOR for the UI bitmaps and usage record, no buttons. This folder holds three stock firmware builds (a, g1, w); `decomp/` turns all three into rebuildable source with every application function in C, checked against stock in an emulator. The hardware and behaviour description is [`XD0007_BOARD.md`](XD0007_BOARD.md); it comes from static analysis and emulation, nothing in this pass was measured on hardware.

## At a glance

| | |
|---|---|
| PCB marking | YK656-XD0007-A-V2.0 (bench board, image a); the w board's marking is not recorded; date code unknown |
| Sold as | RAZ TN9000 / KRAZE disposable vape |
| MCU | Nations N32G031 (QFN32), Cortex-M0, 48 MHz from HSI, 64 KB flash / 8 KB SRAM |
| Protection | RDP off (level 0) on the bench board, per `n32g031-tools/docs/STOCK_N32G031_HARDWARE_NOTES.md` (in the parent py32-board-tools workspace); not checked in this folder |
| Firmware dump | Three 64 KB images, md5 computed here: [`rz_a.bin`](rz_a.bin) `876b35593572fc3608364eac69e40921` (= RAZ-RE XD0007_MB_V0.6B), [`rz_g1.bin`](rz_g1.bin) `1b8bc3c9133bebd214fa32abc77c3dbc` (RAZ-RE XD0007_MB_V0.6G1, padded by one `0xFF`), [`rz_w.bin`](rz_w.bin) `6fc49e144f66a2160f6b98bf64a96807` (repaired rotated dump, see below). Not double-read; w's bitmap rodata cannot be cross-checked |
| Firmware status | Rebuildable source in [`decomp/`](decomp/): all 184 application functions in C for all three builds, 124 library/runtime functions left in asm; asm builds byte-identical; per-function emulator equivalence and a full boot trace identical to stock over ~20 s simulated. Not run on hardware |
| Key pins | Heater gate PB8 (TIM8_CH1, active high, [decomp/src/fire.c:12](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/fire.c#L12)); draw sensor PA0; charger status PB2 (low = charging), charger enable PC14 ([decomp/src/power.c:16](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/power.c#L16)); battery PA1 (ADC ch1), coil node PB0 (ADC ch8); LCD SPI1 PB3/PB5, CS PA15, RST PB6, D/C PB7 ([decomp/src/lcd.c:5](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/lcd.c#L5)); SPI NOR SPI2 PA8–PA11 ([decomp/src/spiflash.c:6](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/spiflash.c#L6)); LED PA5, backlight PA6 (both active low, [decomp/src/fire.c:8](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/fire.c#L8)); USART2 PA2/PA3 ([decomp/src/system.c:439](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/system.c#L439)) |
| Bring-up | SWD only while awake: after ~5.5 s idle ([decomp/src/system.c:1093](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/system.c#L1093)) the chip enters STOP with PA13/PA14 floating ([decomp/src/system.c:622](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/system.c#L622)). Keep the charger plugged in, keep drawing, or connect under reset. Flash `app.bin` at `0x08000000` |
| Open questions | Confirm PB2 = charger ~CHRG with a meter; part number of the w panel's controller; re-dump the w board twice and compare; the YK656 V1.8 board (said to have a different pinout) has no dump |

## Documents

- [`README.md`](README.md) — this file; below it, the image table and how `stock_firmware_v2.bin` was repaired into `rz_w.bin`
- [`XD0007_BOARD.md`](XD0007_BOARD.md) — hardware and behaviour: pinout, clocks, firing, battery/charger, screens, sleep, USART2 upload protocol, SPI NOR map, panel inits, variant differences, corrections
- [`decomp/README.md`](decomp/README.md) — rebuildable source for the three builds: layout, build, tests, known differences, adding features
- [`decomp/tools/notes_system.md`](decomp/tools/notes_system.md) — main loop, time base, sleep, watchdogs, USART2 link
- [`decomp/tools/notes_fire.md`](decomp/tools/notes_fire.md) — PWM outputs, draw/fire, heater regulation, LED and backlight
- [`decomp/tools/notes_power.md`](decomp/tools/notes_power.md) — ADC, battery gauge, charger
- [`decomp/tools/notes_ui.md`](decomp/tools/notes_ui.md) — screens and image addressing
- [`decomp/tools/notes_lcd.md`](decomp/tools/notes_lcd.md) — display path, ST7735S and NV3023 init tables
- [`decomp/tools/notes_spiflash.md`](decomp/tools/notes_spiflash.md) — SPI NOR driver and usage record
- [`rz_a.bin`](rz_a.bin), [`rz_g1.bin`](rz_g1.bin), [`rz_w.bin`](rz_w.bin) — the three stock images

`XD0007_BOARD.md` reconciles the timings and the role of PB2; where it and the per-module notes disagree, `XD0007_BOARD.md` wins.

## Notes

This folder holds three distinct stock firmware builds for the RAZ XD0007 controller boards (Nations
N32G031, ST7735-class 80×160 TFT, external 1 MB SPI NOR). `decomp/` turns all three into rebuildable
source.

| File | Source | MD5 | Notes |
|---|---|---|---|
| `rz_a.bin` | `n32g031-tools/stock_firmware.bin` (= `RAZ-RE/Firmware/XD0007_MB_V0.6B.bin`) | `876b35593572fc3608364eac69e40921` | Bench board 1: YK656-XD0007-A-V2.0, FLASH_FLAG `0xf7fff7ff`. ST7735 init. |
| `rz_g1.bin` | `RAZ-RE/Firmware/XD0007_MB_V0.6G1.bin`, padded from 65 535 to 65 536 bytes with one `0xFF` | `1b8bc3c9133bebd214fa32abc77c3dbc` | Same pins and panel as A. 5 functions differ (timings, animation length). |
| `rz_w.bin` | `n32g031-tools/stock_firmware_v2.bin`, **repaired** (see below) | `6fc49e144f66a2160f6b98bf64a96807` | From a FLASH_FLAG `0xffffffff` board ("display stays white" with custom firmware). **Different LCD controller init**, an NV3023-style sequence (`FF A5 … FF 00`), plus 4 small app changes. |

## Repairing `stock_firmware_v2.bin`

The old note called this dump garbage (its first word is `0x462c400d`). It is a good dump with
two kinds of read error, both now undone:

1. **Every 64-byte read came back rotated by one word.** The file holds `[w15, w0, w1, …, w14]`
   for each 64-byte block.
   - Checked against image A where the code is the same: the first word of 137 of 143 blocks equals
     A's word at +60. The other 6 are in code that genuinely differs.
   - Block 0 is an exception. Its "w15" slot holds the stale word `0x462c400d`, and the SysTick
     vector (`0x08004ac9`) sits in the SP slot. The SP word (`0x20000ea8`, the same `__initial_sp`
     literal the reset stub loads) was restored by hand.
2. **One stale word at `0x08004E34`.** It repeated the previous word inside `TIM_GetIntStatus`.
   The correct value is `0x462c400d` (`ands r5,r1; mov r4,r5`). It matches A and G1, and it is
   exactly the stale word the dump put in block 0.

After the repair, `decomp/tools/xvariant.py a w` pairs all 308 functions. Five differ, and every
difference is a coherent code change (literals included). The bitmap rodata can't be checked
against A, so a single stale word there would go unnoticed. If that board is still available,
re-dump it twice and compare. This folder has no dump tool; use the N32G031 dumper in the sibling
folder, [`xd0011/tools/dump_flash.py`](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/tools/dump_flash.py)
(64 KB in 4 KB segments, reconnecting per segment because the chip sleeps; it needs `pyrsp_n32g031.py`
from `n32g031-tools/` in the parent py32-board-tools workspace, and `DEV` set to the probe's current
`/dev/cu.usbmodem*` name). It reads each segment once, so the "double read" is two separate runs with
matching md5s, as was done for xd0011 module #2.

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md | "Re-dump that board with `tools/dump_flash.py` (double-read)"; this folder has no `tools/` and no double-read dumper exists | Two runs of `xd0011/tools/dump_flash.py` (single read per 4 KB segment), compare md5 | [xd0011/tools/dump_flash.py](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/tools/dump_flash.py) |
| 2026-12-16 | XD0007_BOARD.md | Open question "re-dump with a double read" | Re-dump twice and compare, tool named in README | as above |
| 2026-12-16 | decomp/tools/notes_fire.md | PB2 "fits a USB/charger present = high input" | PB2 low = charging (`XD0007_BOARD.md` wins); timings checked, already correct | [decomp/src/power.c:16](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/power.c#L16), [decomp/src/fire.c:660](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/fire.c#L660) |
| 2026-12-16 | decomp/tools/notes_lcd.md | No timing / PB2 banner | Banner: times use the 1.008 ms tick, no ×2 correction; PB2 not involved | [decomp/src/system.c:853](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/system.c#L853) |
| 2026-12-16 | decomp/tools/notes_spiflash.md | No timing / PB2 banner | Banner: times already use the 1.008 / 11.09 ms ticks; PB2 not involved | [decomp/src/system.c:853](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/system.c#L853) |
| 2026-12-16 | README.md | Product row | Merged into "Sold as" | — |
