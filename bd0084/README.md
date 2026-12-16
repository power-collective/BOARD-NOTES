# BD0084 V0.3 — dual-coil LiHV vape with 7-segment + RGB LED panel

Dual-coil LiHV vape board from the same vendor code family as BD0085 (Geekbar Pulse 2), BD0073 and
BD0053. First contact 2026-12-16: flash, SRAM and system memory dumped over SWD (read-only) and a
one-attach register snapshot taken. The firmware was then turned into rebuildable source in
[`decomp/`](decomp/README.md), with module notes in `decomp/tools/notes_*.md`.

## At a glance

| | |
|---|---|
| PCB marking | `BD0084 V0.3` (date code not recorded) |
| Sold as | unknown (photo of the intact device needed) |
| Product | unknown (dual-coil LiHV vape, 3-position slide switch, 2-digit 7-segment display, RGB LED) |
| MCU | PY32F030x8 class (DBGMCU IDCODE `0x60001000`), Cortex-M0+, 48 MHz (HSI 24 MHz × 2 PLL), 64 KB flash / 8 KB RAM |
| Protection | none: RDP level 0 (FLASH_OPTR `0xFBAA`), SDKR `0x1F` (empty SDK range), WRPR `0xFFFF` |
| Firmware dump | [`dumps/flash.bin`](dumps/flash.bin), md5 `3d93623f617923c89da0eeb1a2e80803`, read twice, identical; also `dumps/sram_{1,2}.bin`, `dumps/sysmem_{1,2}.bin` |
| Firmware status | rebuildable source in [`decomp/`](decomp/README.md): all 107 application functions in C, emulator-verified against stock; not run on hardware |
| Key pins | PA5 puff, high while drawing ([decomp/src/modes.c:17](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0084/decomp/src/modes.c#L17)); PA2 slide switch (ADC); PB0/PB1 heater gates (TIM3 CH3/CH4, active low; [decomp/src/fire.c:54](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0084/decomp/src/fire.c#L54)); PA7/PA6 coil A/B sense (ADC); PF0/PF3 low = charging ([decomp/src/modes.c:18](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0084/decomp/src/modes.c#L18)); PA15/PB3/PB4/PB5/PB6 charlieplexed LED panel ([decomp/src/display.c:247](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0084/decomp/src/display.c#L247)); RGB LED A PA4/PA3/PA1 (LED B PA10/PA9/PA8 never lit; [decomp/src/display.c:345](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0084/decomp/src/display.c#L345)) |
| Bring-up | Black Magic Probe (ESP32-C6) over SWD; IWDG ~3.9 s running and the DBGMCU freeze bits did not take; SWD floats in STOP (as on BD0085) |
| Open questions | RGB channel colours and whether LED B is populated; meaning of the "01"/"04" splash; PF0/PF3 and PA0/PF1 roles |

## Documents

- [`README.md`](README.md) — this file: identity, live snapshot summary, firmware summary
- [`live_snapshot_1.txt`](live_snapshot_1.txt) — one-attach register dump (RCC, GPIO, timers, ADC, DMA, EXTI, IWDG, LPTIM, USART, SPI, I2C)
- [`dumps/`](dumps/) — `flash.bin` (stock image), `sram_1.bin` / `sram_2.bin` (halted SRAM, charging and boot splash), `sysmem_1.bin` / `sysmem_2.bin` (system memory)
- [`decomp/README.md`](decomp/README.md) — rebuildable source: status, what the firmware is, tests, build
- [`decomp/tools/notes_system.md`](decomp/tools/notes_system.md) — boot sequence, board init, clocks, sleep/wake, IWDG, differences from BD0085
- [`decomp/tools/notes_modes.md`](decomp/tools/notes_modes.md) — modes, firing, heater control, battery, charger, 7-segment states, config page
- [`decomp/tools/notes_display.md`](decomp/tools/notes_display.md) — charlieplexed panel, TIM1 software PWM RGB LEDs, leftover PLS916H driver
- [`decomp/tools/PORTING.md`](decomp/tools/PORTING.md) — conventions used for the C port (mapping to BD0085 functions)

## Notes (first contact, 2026-12-16)

PCB marking: `BD0084 V0.3`. Same vendor code family as BD0085 (Geekbar Pulse 2), BD0073 and BD0053.

First contact on 2026-12-16 over SWD with the Black Magic Probe (ESP32-C6, v1.6.1-107) on
`/dev/cu.usbmodem11101`. Everything was read-only except the DBGMCU watchdog-freeze bits (debug
registers only; they did not take, see below).

| | |
|---|---|
| Core | Cortex-M0+ (CPUID 0x410CC601), DBGMCU IDCODE 0x60001000: PY32F030x8 class |
| Flash | 64 KB, not read-protected; image `0x08000000`–`0x080083E3` plus a 128 B config page at `0x0800F000` |
| Dump | `dumps/flash.bin`, read twice, identical, md5 `3d93623f617923c89da0eeb1a2e80803` |
| RAM | 8 KB; stock initial SP `0x20001078`; `dumps/sram_{1,2}.bin` taken while halted |
| System memory | `dumps/sysmem_{1,2}.bin` (`0x1FFF0000`–`0x1FFF0FFF`), identical |
| Vectors | reset `0x080000D5`, NMI `0x08005479`, HardFault `0x08004D8F`, SysTick `0x0800713F` |
| Protection | FLASH_OPTR `0xFBAA` (RDP level 0), SDKR `0x1F` (empty SDK range), WRPR `0xFFFF` (none) |
| Option bytes @1FFF0E80 | `0455FBAA FF0000FF` |
| UID @1FFF0E00 | `4150354D 39313915 005EEB61 47054278` |
| Clock | 48 MHz (SysTick RVR 47999), PLL on |
| IWDG | running, PR 3, RLR 0xFA0 (~3.9 s); DBGMCU freeze bits read back 0 after writing them |

`live_snapshot_1.txt` is a one-attach register dump: RCC, GPIOA/B/F, TIM1/3/14/16/17, ADC, DMA,
EXTI, IWDG, LPTIM, USART1/2, SPI1, I2C.

## What the snapshot already says

- Same as BD0085: GPIOA MODER `6955F174`; ADC backward scan of channels 12, 7, 6, 2 into
  `0x200008CC` by circular DMA; TIM3 PWM on PB0/PB1 (PSC 47 here, ARR 499, CCR3 500 / CCR4 0 = both
  heater gates off on BD0085's polarity); TIM16 1 ms tick; LPTIM wake ARR 0x66; EXTI RTSR 0x24,
  FTSR 0x0D.
- Different from BD0085: **TIM1 runs a 10 kHz update interrupt** (PSC 47, ARR 99, IRQ 13 enabled);
  **PB6 is an input** (BD0085 drives its PLS916H LED driver on PB6/PB7); PA8–PA10 read high.

## Firmware

42 % of the code is shared with BD0085 (12-byte windows), 38 % with BD0073, 37 % with BD0053.
171 of the 226 functions match a BD0085 function byte-for-byte or up to addresses. The UI uses
double-precision soft float (ARMCC fplib), which BD0085 does not.

Rebuildable source: [`decomp/`](decomp/README.md) -- all 107 application functions in C, checked against
stock by emulation.

## What the firmware says (from the port)

- **Front panel:** a 5-line charlieplexed LED matrix on PA15/PB3/PB4/PB5/PB6 (two 7-segment digits,
  the "1" of 100, battery icon, 2-LED mode marker), plus **two RGB LEDs** soft-PWMed from the TIM1
  10 kHz interrupt: LED A on PA4/PA3/PA1 (active high), LED B on PA10/PA9/PA8 (active low, and never
  lit by this firmware). The PLS916H driver from BD0085 is still in the image but never completes a
  frame.
- **Heaters:** TIM3 CH3/CH4 on PB0/PB1, 2.0 kHz, active low; constant power 111·T²/B².
- **Inputs:** PA5 puff, PA2 three-position switch (ADC), PF0/PF3 charger (low = charging; both read
  low in the live snapshot).
- Details in `decomp/README.md` and `decomp/tools/notes_*.md`.

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | decomp/tools/notes_display.md | PA5 "charger/VBUS sense or the puff switch?" (pin table and open questions) | PA5 = puff / airflow switch, high while drawing (as in `notes_modes.md`) | [decomp/src/modes.c:17](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0084/decomp/src/modes.c#L17), [decomp/src/modes.c:524](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0084/decomp/src/modes.c#L524) |
| 2026-12-16 | decomp/tools/PORTING.md | Project root inside the worktree `BOARD_NOTES-wip-lihv` | `BOARD_NOTES/bd0084/decomp/` in this repository | repository layout |
| 2026-12-16 | README.md | Open question on PA5's role | Removed: settled by the code | [decomp/src/modes.c:524](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0084/decomp/src/modes.c#L524) |
