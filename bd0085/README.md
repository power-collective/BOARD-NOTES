# BD0085 v0.4 — Geekbar Pulse 2

PCB marking: `BD0085 V0.4`, date `20250811`. Found in: Geekbar Pulse 2 (dual-coil, LiHV cell).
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
