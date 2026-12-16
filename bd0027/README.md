# BD0027 — disposable-vape board with a 7-segment / LED display (product unknown)

Small folder: the board's schematic, reverse engineered by @schlae ([VapeRE](https://github.com/schlae/VapeRE/blob/main/BD0027/BD0027.pdf)), with a local PDF copy. The pin mapping was also partly rebuilt here by hybrid dynamic/static analysis before that schematic was found; those notes are not in this folder.

## At a glance

| | |
|---|---|
| PCB marking | BD0027 (full silkscreen / date code not recorded here) |
| Product | unknown |
| MCU | PY32F030K2 per the schematic (U2), Cortex-M0+; clock and flash / RAM not noted |
| Protection | not checked |
| Firmware dump | none in this folder |
| Firmware status | none here (schematic only) |
| Key pins | see the schematic: 7-segment / LED segment nets (LED_A…LED_G, corner LEDs), mic amp (MIC_SIG), two Si2305 P-FETs (Q1, Q2), USB-C power-only |
| Bring-up | not recorded here |
| Open questions | not recorded |

## Documents

- [`README.md`](README.md) — this file
- [`BD0027.pdf`](BD0027.pdf) — KiCad schematic by @schlae (copy of the VapeRE original)

## Notes

See: https://github.com/schlae/VapeRE/blob/main/BD0027/BD0027.pdf (PDF copy in this folder: [`BD0027.pdf`](BD0027.pdf))


(rebuilt half this mapping by hand with hybrid dynamic-static analysis, then found @schlae's awesome work. Thanks @schlae, you rule!)
