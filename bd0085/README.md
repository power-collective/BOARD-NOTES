# BD0085_MB V0.4 — Geekbar Pulse 2

Main board of a Geekbar Pulse 2 (dual-coil, LiHV cell, PLS916H-driven LED panel). Flash and SRAM
were dumped read-only over SWD on 2026-12-12, and the firmware was turned into rebuildable source
in [`decomp/`](decomp/README.md) with module notes in `decomp/tools/notes_*.md`. Photos of the
board and assembly are in [`photos/`](photos/).

## At a glance

| | |
|---|---|
| PCB marking | `BD0085_MB_V0.4` (silkscreen, [`photos/bd0085_mainboard_top.jpg`](photos/bd0085_mainboard_top.jpg)); date `20250811` |
| Sold as | Geekbar Pulse 2 |
| Product | dual-coil, 13450 3.85 V 3.1 Wh LiHV cell, PLS916H-driven LED panel |
| MCU | Puya PY32F030x8 class, Cortex-M0+ (CPUID `410cc601`), 48 MHz (SysTick RVR 47999), 64 KB flash / 8 KB RAM |
| Protection | not read-protected: RDP level 0 (option bytes `4155BEAA`); SDK range not recorded |
| Firmware dump | [`dumps/flash.bin`](dumps/flash.bin), md5 `e7f6355738d5352f102576f6192ed1d5`, read twice, identical; also `dumps/sram_{1,2}.bin`, `dumps/sysmem_1fff0000.bin` |
| Firmware status | rebuildable source in [`decomp/`](decomp/README.md): all 113 application functions in C, emulator-verified against stock; not run on hardware |
| Key pins | PA5 puff, high while drawing ([decomp/src/modes.c:14](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0085/decomp/src/modes.c#L14)); PA2 slide switch (ADC); PB0/PB1 heater gates (TIM3 CH3/CH4, 2.53 kHz, active low; [decomp/src/fire.c:54](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0085/decomp/src/fire.c#L54)); PA7/PA6 coil A/B sense (ADC); PF0/PF3 low = charging ([decomp/src/modes.c:15](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0085/decomp/src/modes.c#L15)); PB6/PB7 PLS916H CLK/DIN ([decomp/src/display.c:7](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0085/decomp/src/display.c#L7)) |
| Bring-up | RP2350-Zero debugprobe with SWCLK/SWDIO swapped (vendor MODE command, swap=1); SWD dead while idle (firmware floats PA13/PA14 in STOP) until an input fires or power is cycled; IWDG ~3.9 s |
| Open questions | PA8 function; which of PF0/PF3 is VBUS vs charger status; PA0/PF1 role; physical layout of the RGB LEDs |

## Documents

- [`README.md`](README.md) — this file: identity, photos, closest firmware, first-contact notes
- [`live_snapshot_2026-12-12.txt`](live_snapshot_2026-12-12.txt) — live register reads with the core running (RCC, timers, ADC, DMA, GPIO)
- [`dumps/`](dumps/) — `flash.bin` (stock image), `sram_1.bin` / `sram_2.bin`, `sysmem_1fff0000.bin`
- [`photos/`](photos/) — main board top, assembly top, assembly angle (described in the Photos table below)
- [`decomp/README.md`](decomp/README.md) — rebuildable source: status, what the firmware is, stock bugs, tests, build, free resources
- [`decomp/tools/notes_system.md`](decomp/tools/notes_system.md) — boot, board init, clocks, sleep/wake, IWDG, SWD handling
- [`decomp/tools/notes_modes.md`](decomp/tools/notes_modes.md) — modes, firing, heater control, battery, charger, config page
- [`decomp/tools/notes_display.md`](decomp/tools/notes_display.md) — PLS916H driver, output map, screens and animations
- [`decomp/tools/PORTING.md`](decomp/tools/PORTING.md) — conventions used for the C port

## Notes (first contact, 2026-12-12)

PCB marking: `BD0085_MB_V0.4`, date `20250811`. Found in: Geekbar Pulse 2 (dual-coil, LiHV cell).
This folder was first pushed as `unidentified-lihv-2026-12-12`, before the marking was read.

First contact over SWD on 2026-12-12, read-only.

| | |
|---|---|
| Core | Cortex-M0+ (CPUID 410cc601, DPIDR 0bc11477), Puya PY32F030-style memory map |
| Flash | 64K, 0xF080 bytes used, not read-protected; `dumps/flash.bin` (read twice, identical, md5 e7f6355738d5352f102576f6192ed1d5) |
| RAM | 8K (0x20000000-0x20001FFF readable, 0x20002000 faults); stock SP 0x200011B8 |
| Vectors | reset 0x080000D5, NMI 0x08005001, HardFault 0x08004D03 |
| Option bytes @1FFF0E80 | 4155BEAA FF0000FF |
| UID @1FFF0E00 | 4150354C 3539390D 00973D61 4705D678 |
| IWDG | running, PR=3 RLR=0xFA0 (~3.9 s) |
| DMA ch1 | ADC (CPAR 40012440) -> 0x200008A8, circular |
| Clocks on | GPIOA/B/F; PWR, DBG, TIM3 on APB1 |
| GPIO MODER | A 6955F174, B 0001555A, F 00000010 |


## Photos

| | |
|---|---|
| [`photos/bd0085_mainboard_top.jpg`](photos/bd0085_mainboard_top.jpg) | Main board `BD0085_MB_V0.4`: USB-C, slide switch SW1, Q1/Q2 heater FETs with TV+1/TV+2/TB+/TB+2 pads, U3 = Puya MCU |
| [`photos/bd0085_assembly_top.jpg`](photos/bd0085_assembly_top.jpg) | Assembly from above: mic/contact board, 13450 3.85 V 3.1 Wh LiHV cell, LED strip with the PLS916H at its end (RGB LED pads) |
| [`photos/bd0085_assembly_angle.jpg`](photos/bd0085_assembly_angle.jpg) | Angled: microphone (puff sensor, `MIC_WK` net = PA5), contact springs, LED row along the strip edge |

Closest known firmware by shared code (12-byte windows): bd0073 43 %, bd0053 41 %,
xf0013mb 31 %, puya-vape 31 %, bd0099 31 %, geekbar-clio 28 %. Same vendor code
family as the BD00xx boards, but not a copy of any dump in this repo.

Wake: silent on SWD until its supply (CEE channel A) was switched off and on.
Probe: RP2350-Zero debugprobe with SWCLK/SWDIO exchanged (vendor MODE command, swap=1).

Two attempts to load the Clio watch RAM image at 0x20000100 failed verification and
never ran (the image overlaps this firmware's stack at 0x200011xx, and the 4.3 s halt
outlasts the watchdog). The device reset to stock each time; flash was not written.

## Firmware analysis and rebuildable source (2026-12-12)

See [`decomp/README.md`](decomp/README.md): `src/fw.S` rebuilds the dump byte-identical and all 113
application functions are ported to C, checked against stock by emulation. Summary: dual-coil LiHV
device; PA5 puff, PA2 three-position slide switch (LOW both coils / OFF / HIGH single coil), PF0 5 V
present + PF3 second charger input (either low = charging), PB0/PB1 heater gates on TIM3 (active
low, 2.53 kHz), PB6/PB7 PLS916H LED driver (27 RGB LEDs + 63 segments), config page at 0x0800F000
holding usage ms. Module notes with every threshold: `decomp/tools/notes_*.md`.

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md | Marking given as both `BD0085_MB_V0.4` and `BD0085 V0.4` | `BD0085_MB_V0.4` throughout (as on the silkscreen) | [photos/bd0085_mainboard_top.jpg](photos/bd0085_mainboard_top.jpg) |
| 2026-12-16 | decomp/tools/PORTING.md | `BD0085 v0.4`; project root in a git worktree on branch `wip/unidentified-lihv` | `BD0085_MB_V0.4`; `BOARD_NOTES/bd0085/decomp/` in this repository | silkscreen photo; repository layout |
| 2026-12-16 | decomp/README.md, decomp/tools/notes_display.md | "BD0085 board" | "BD0085_MB_V0.4 board" | silkscreen photo |
