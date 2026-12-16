# BD0027 — disposable-vape board with a 7-segment LED module and 16 RGB LEDs (product unknown)

PY32F030 board with a two-row 7-segment LED module, a 3-way switch, a microphone-type puff sensor,
two P-FET coil outputs (TB1 / TB2) and 16 RGB LEDs switched by three N-FETs. Its schematic was
reverse engineered by @schlae ([VapeRE](https://github.com/schlae/VapeRE/blob/main/BD0027/BD0027.pdf));
a local copy is [`BD0027.pdf`](BD0027.pdf). Bench notes, two firmware dumps and a display driver
built for this board live in the parent py32-board-tools workspace, not in this repo; the facts
below were brought over from them on 2026-12-16, each with its origin.

## At a glance

| | |
|---|---|
| PCB marking | bd0027-usb_v1.5, date code 2023-0925 (from `OLD_NOTES/BOARD_NOTES_2026-03-05.md` in the parent workspace) |
| Sold as | unknown (photo of the intact device needed) |
| MCU | PY32F030K2 per the schematic (U2, 32-pin), Cortex-M0+; the dumps are 64 KB; clock not noted |
| Protection | not recorded; the 64 KB image was read, so no read protection on the dumped units |
| Firmware dump | not in this repo. Two 64 KB dumps in the parent workspace: `firmware-reversing/BD0027.bin` (md5 `7b30a0fb2db0133449ed2695734871ef`) and `firmware-reversing/BD0027_2.bin` (md5 `5afe7e13af17b7b07b9247d109bc5009`); they differ in only 20 bytes (`0x0800490C`–`0x0800491D`, `0x0800F004`–`0x0800F017`, last byte), i.e. the same firmware with different stored data |
| Firmware status | machine-generated decompilation in the parent workspace (`firmware-reversing/bd0027-decompiled/`), not reviewed; display RAM buffers found and written live over SWD (below) |
| Key pins | PF3 puff sensor (active-high); PA7 3-way switch; ~TB1_ON PA1 / ~TB2_ON PA0 coil P-FET gates (schematic); TB1_SENSE PA6 (ADC ch6) / TB2_SENSE PA3 (ch3); RGB strings PA2 blue / PA4 green / PA5 red (N-FET gates, high = on); PF1 charger ~CHRG, PF0 charger PROG; 7-segment module on PB0–PB8, PA8–PA12, PA15, PF2 (multiplexed) |
| Bring-up | SWD works reliably (bench note) |
| Open questions | coil drive pins: schematic PA1/PA0 vs PA9/PA8 in the egg_timer spec; what the two dumps' differing bytes hold; the 3-way switch levels on PA7 |

## Documents

- [`README.md`](README.md) — this file
- [`BD0027.pdf`](BD0027.pdf) — KiCad schematic by @schlae (copy of the VapeRE original)

## Pin map

From the schematic ([`BD0027.pdf`](BD0027.pdf), U2 pin labels), cross-checked against the bench
notes and the hardware-tested display driver `egg_timer/bd0027_display.h` (parent workspace).

| Pin | Net (schematic) | Role and evidence |
|---|---|---|
| PA0 | ~TB2_ON | coil 2 P-FET gate (Q2 Si2305), low = on. See open question 1 |
| PA1 | ~TB1_ON | coil 1 P-FET gate (Q1 Si2305), low = on. See open question 1 |
| PA2 | → Q3 2N7002 | blue string of the 16 RGB LEDs, high = on (user-confirmed on hardware, egg_timer work) |
| PA3 | TB2_SENSE | coil 2 output sense, ADC ch3 (ADC active on the bench, old notes) |
| PA4 | → Q4 2N7002 | green string |
| PA5 | → Q5 2N7002 | red string, high = on (user-confirmed on hardware, egg_timer work) |
| PA6 | TB1_SENSE | coil 1 output sense, ADC ch6 (ADC active on the bench) |
| PA7 | PA7 | 3-way switch (SW1, through a resistor network on the schematic); ADC ch7 active on the bench; reads high with both internal pulls in the middle position (egg_timer `SPEC.md` §4.1, §4.9) |
| PA8 | LED_BOTRIGHT | digit cathode, bottom-right (low = on) |
| PA9 / PA10 | BOT_LEDS / TOP_LEDS | extra LED rows of the module; PA10 low with anodes A–E high lights the five LEDs above the digits (hardware-confirmed, `bd0027_display.h`) |
| PA11 | LED_ONE | leading "1" anode (high = on) |
| PA12 / PA15 | LED_G / LED_F | segment anodes (high = on) |
| PB0 / PB1 / PB2 | LED_TOPLEFT / LED_TOPRIGHT / LED_BOTLEFT | digit cathodes (low = on) |
| PB3, PB5–PB8 | LED_E, LED_D, LED_C, LED_B, LED_A | segment anodes (high = on), 56 Ω each |
| PF0 | CURRENT | LP4068B charge-current program pin: do not drive (egg_timer `SPEC.md` §4.10) |
| PF1 | ~CHRG | LP4068B charge status, open drain, low while charging (egg_timer `SPEC.md` §4.10) |
| PF2 | LED_NC3 | an unused ("nc") pin of the LED module |
| PF3 | PF3 | puff sensor, active-high (bench, old notes); the schematic shows a mic amplifier U3 and PF3 on connector CN2 |
| PA13 / PA14 | SWDIO / SWCLK | SWD |

ADC: the bench session saw channels 3, 6, 7 and 12 active, i.e. PA3, PA6, PA7 and VREFINT
(old notes). VDD is measured against the 1.2 V VREFINT on ch12 (`VDD = 1.2 V × 4095 / count`), the
same scheme as the BD0053 family (egg_timer `SPEC.md` §4.9).

## Display

The LED module S1 (LED_OLW4710Z-DZ) is a **multiplexed** matrix, not directly driven LEDs and not
charlieplexed: seven segment anodes A–G (PB8, PB7, PB6, PB5, PB3, PA15, PA12) and a leading "1"
anode (PA11) are shared, and the cathodes select one of four digits (two rows of two: PB0, PB1 top;
PB2, PA8 bottom) or an extra LED row (PA10 TOP_LEDS, the five LEDs above the digits, each verified
on hardware). PA8 is not a high-sink pin, so the bottom-right digit is dimmer. Origin:
`egg_timer/bd0027_display.h` (parent workspace), checked against the schematic.

The earlier bench note (`OLD_NOTES/BOARD_NOTES_2026-03-05.md`) counted **16 GPIOs** driving LEDs:
PA8, PA9, PA10, PA11, PA12, PA14, PB0–PB8, PF2. Against the schematic, PA14 is SWCLK and the pin
is PA15 (LED_F); the rest are the display module's pins. That note's split into "RGB LEDs +
charging bargraph" (PA11, PA12, PA14, PB0, PB1, PB2) and "other LEDs" does not match the schematic:
the 16 RGB LEDs hang off PA2/PA4/PA5 through the N-FETs.

Stock firmware display buffers, found by analysis and written live over SWD with the firmware
running (`firmware-reversing/bd0027-decompiled/DISPLAY_CONTROL_SUCCESS.md`, parent workspace):

| Address | Content |
|---|---|
| `0x200000F8` | top display value, one byte, 0–100 (percentage) |
| `0x200001D8` / `0x200001D9` | bottom display, ones / tens digit |
| `0x200001E1` / `0x200001E2` | bottom display, 7-segment codes of tens / ones |

The firmware rewrites them continuously, so a one-off write only flickers.

## Behaviour (bench, old notes)

- The 3-way switch selects different LED display patterns: some positions animate, others are
  static.
- Puff sensor PF3 goes high when triggered.
- Baseline GPIOF IDR = `0x0004` (PF2 = 1).

## Open questions

1. **Coil drive pins.** The schematic labels PA0 = ~TB2_ON and PA1 = ~TB1_ON, and puts PA8 / PA9
   on the LED module (LED_BOTRIGHT / BOT_LEDS). The egg_timer spec (§4.7.1, parent workspace) uses
   PA9 = TB1_ON and PA8 = TB2_ON for its load check. The sense pins agree (PA6, PA3). The schematic
   is the traced source; no measurement of either is recorded. Check with a meter on the Si2305
   gates.
2. The 20 bytes in which the two dumps differ (`0x0800490C`–`0x0800491D` and the `0x0800F000`
   page) were not explained; the first group may be stored data or a patch.
3. PA7 switch levels per position were not recorded (only that the middle position reads high
   with both internal pulls). The old note said the switch "physically connects power" with no
   input pin; the schematic and the egg_timer work show it on PA7.

## Notes

See: https://github.com/schlae/VapeRE/blob/main/BD0027/BD0027.pdf (PDF copy in this folder: [`BD0027.pdf`](BD0027.pdf))

(rebuilt half this mapping by hand with hybrid dynamic-static analysis, then found @schlae's awesome work. Thanks @schlae, you rule!)

The board is also the reference target of the egg_timer countdown tool (`egg_timer/` in the parent
workspace), which runs from RAM over SWD and drives the display, the RGB strings and a coil gate.

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md | "16 GPIO outputs directly driving LEDs (NOT charlieplexed)", RGB group on PA11/PA12/PA14/PB0–PB2 (old notes, parent workspace) | multiplexed 7-segment module on those pins (PA14 read as PA15); RGB LEDs on PA2/PA4/PA5 via N-FETs | [`BD0027.pdf`](BD0027.pdf) U2 labels; `egg_timer/bd0027_display.h` (hardware-tested) |
| 2026-12-16 | README.md | 3-way switch "no input pins, switch physically connects power" (old notes) | switch read on PA7 | [`BD0027.pdf`](BD0027.pdf); egg_timer `SPEC.md` §4.1; ADC ch7 active on the bench |
