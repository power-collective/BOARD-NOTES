# RAZ TN9000 / KRAZE (XD0007 board family): N32G031 firmware images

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
against A, so a single stale word there would go unnoticed. Re-dump that board with
`tools/dump_flash.py` (double-read) if it is still available.
