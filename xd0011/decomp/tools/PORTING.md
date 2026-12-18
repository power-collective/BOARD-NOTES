# Porting the XD0011 firmware to C: conventions

The board: XD0011_NTMB (RAZ / KRAZE family), Nations N32G031 (Cortex-M0, 48 MHz = HSI 8 MHz x6,
64 KB flash, 8 KB SRAM), TFT on SPI1, 4 MB Puya SPI NOR on SPI2 (PA8-PA11) holding the graphics and
the usage record at 0x3FF000, heater gates PA5 / PB4 (open-drain) / PB8 (TIM8_CH1), MIC PA3,
button PA7, coil sense PA1/PA2, backlight PA6, charger PB0/PB1. Facts so far: `../README.md`
(pin map, verified live), `../REFERENCE_winner10920.md`, `../COUNTER_NOTES.md`,
`../EXT_FLASH_NOTES.md`, `../OFFSET_MAP.md`, settled GPIO snapshots `../snapshot_b1.json`.
Project root: `BOARD_NOTES/xd0011/decomp/` in the BOARD-NOTES repository.

Closest sibling: the RAZ XD0007 decomp `../../raz-xd0007/decomp/` (same vendor, same N32G031
StdPeriph 1.0.4 and MicroLIB, same toolchain). About a third of this image matches it byte-for-byte;
107 names came over by byte matching (`tools/names_m1.txt`, `build/xfer.txt`). Its C
(`src/*.c`), notes (`tools/notes_*.md`) and directed harnesses (`tools/*_cov.py`) are the style
reference and often a near-copy of what you need: compare function by function.

## The layout

- `src/fw_m1.S`: the whole stock image (`0x08000000..0x080093B3`) as GNU asm (gen.py output).
  Unnamed functions are `fnm1_<addr>`, code labels `Lm1_<addr>`. Read-only tables from
  0x08007C8C (the UI screen-handler table, 15 entries, then asset geometry tables); scatter
  table at 0x08009294.
- Every function sits in `#ifndef C_<name> ... #endif`. A C file lists the functions it replaces in
  ONE `/* REPLACES: a b c */` line; the build passes `-DC_<name>` and links the C instead.
- `include/fw_ram.h`: every stock RAM address as `ram_XXX` (FW_U8/U16/U32 volatile accessors).
  Use these addresses (the asm still uses them). New variables go in RAMC (0x200019B8.., 1.6 KB).
- `include/vendor/`: CMSIS + `n32g031.h` + StdPeriph headers. Call library functions by their
  names in `fw_m1.S` (declare prototypes in your header if the vendor header differs).
- Stock RAM: .data 0x20000000..0x200000FF, .bss 0x20000100..0x200019B7, SP 0x200019B8.

## Rules

1. Port every application function in your list to C. Leave vendor StdPeriph, CMSIS and MicroLIB
   (soft-float, divides) in asm: only name them (proposed_<module>.txt). If an unnamed function in
   your list is library code, say so and leave it.
2. Behaviour must be identical, including peripheral access order and widths. Match ARMCC where it
   is observable (volatile re-reads, read-modify-write vs plain write).
3. Write ONLY your own files: `src/<module>*.c`, `include/<module>*.h`, `tools/args_<module>.py`,
   `tools/<module>_cov.py`, `tools/notes_<module>.md`, `tools/proposed_<module>.txt`. Other modules'
   functions are externals: declare precise prototypes in your header. Never run git.
4. Do not rename symbols in fw_m1.S or names_m1.txt: propose names in proposed_<module>.txt
   (`addr name  # why`).

## Testing

PY=/private/tmp/claude-501/-Users-name-blackmagic-py32-board-tools/06329a02-48e8-435e-9d3b-7e06385f0872/scratchpad/venv2/bin/python
(unicorn + capstone).

- `make verify` (all-asm == stock bytes) must stay OK. `make V=m1` must build with your C.
- `V=m1 $PY tools/equiv.py src/<file>.c -n 2000`: random-state equivalence per function. Per-function
  argument generators and KNOWN entries go in `tools/args_<module>.py` (see the XD0007 ones).
- Write a directed harness `tools/<module>_cov.py` for paths random state cannot reach (polls,
  narrow thresholds, state machines), stubbing polls and planting realistic state. Use the XD0007
  `*_cov.py` as templates.
- Plant at least two bugs, show they are caught, revert.

## Report

1. Files written. 2. Every function: OK / KNOWN (with the honest reason) / left in asm (why).
3. Exact equiv.py and harness summary lines. 4. Findings: pins, timings, thresholds, state machines,
protocols, RAM variables (with addresses and source lines). 5. What is uncertain. 6. Changes you need
in shared files (do not make them).
