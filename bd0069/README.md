# BD0069_MB_V0.5 — disposable-vape controller with 3-way switch and puff sensor (product unknown)

Bench characterisation over SWD only: input pins, the 3-way switch encoding, active ADC channels and baseline GPIO states. No firmware dump. The pin and ADC set (PA3 puff, PA2 switch, ADC ch2/8/9/12) matches the BD0053 / BD0073 family.

## At a glance

| | |
|---|---|
| PCB marking | bd0069_mb_v0.5, date code 20241210 |
| Sold as | unknown (photo of the intact device needed) |
| MCU | PY32Fxxx (Cortex-M0+), exact part, clock, flash / RAM not noted; VDD 3.29 V regulated from VBAT |
| Protection | not checked |
| Firmware dump | none |
| Firmware status | not dumped; live GPIO / ADC observations only |
| Key pins | PA6 button (active-low), PA3 puff sensor (active-high), PA2 3-way switch (reads as 1 bit on GPIO; see Open questions), ADC ch2 / ch8 (PB0) / ch9 (PB1) / ch12 |
| Bring-up | SWD works reliably |
| Open questions | (1) The ADC readings may be misread. The "battery ÷3.92 divider" ratio was derived from the reading itself (3.88 V / 0.99 V), not from resistors, and an input that stays constant in every switch position is what the internal reference looks like (VREFINT is nominally 1.2 V, so neither 0.99 V nor 1.03 V matches it directly: a suspicion, not a finding); on BD0053 and BD0073, ch12 is VREFINT and battery mV = 4914000 / raw with no divider ([bd0053/decomp/src/power.c:197](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/power.c#L197)). (2) The "heater monitor 3.30 V at pos1" matches PA2 itself: on BD0053/BD0073 PA2 sits at VDD in the middle position, 0.30 V in position 2 and 0 V in position 0 ([bd0053/decomp/src/modes.c:221](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/modes.c#L221)), and 0.30 V reads as GPIO 0, which would also explain the "positions 0 and 2 identical" GPIO result. Neither is checked on this board: record which channel gave which value, or dump the firmware |

## Documents

- [`README.md`](README.md) — this file

## Notes

## bd0069_mb_v0.5
- **Date Code**: 20241210
- **MCU**: PY32Fxxx M0+ (Cortex-M0+)
- **Battery Voltage (VBAT)**: 3.88V
- **MCU Supply (VDD)**: 3.29V (regulated from VBAT)
- **SWD Connection**: Works reliably
- **Button**: PA6 (active-low, pull-up enabled)
- **Digital Sensor**: PA3 (active-high, pull-down enabled)
- **3-Way Switch**: PA2 (reads as 1 bit on GPIO: positions 0 and 2 both read 0; on the BD0053 family position 2 is 0.30 V, which also reads 0, see Open questions)
  - Position 0: PA2=0 (GPIOA=0x4840)
  - Position 1: PA2=1 (GPIOA=0x4844)
  - Position 2: PA2=0 (GPIOA=0x4840)
- **ADC Channels**: CH2, CH8, CH9, CH12 (4 channels active)
  - Analog pins: PB0 (CH8), PB1 (CH9), PF2
  - Battery voltage monitor (interpretation, see Open questions): ~0.99V stable (VBAT 3.88V ÷ 3.92 via voltage divider, referenced to VDD 3.29V)
  - Heater monitor (interpretation, see Open questions; may be PA2 itself): 3.30V at pos1 (heater ON at VDD), low at pos0/pos2 (heater OFF)
  - ADC readings by switch position:
    - Pos0: ~0.99V (battery), ~1.03V (other)
    - Pos1: ~0.99V (battery), ~1.03V (other), 3.30V (heater ON)
    - Pos2: ~0.99V (battery), ~1.02V (other)
  - Formula to calculate VBAT: VBAT = ADC_reading × (3.29V / 4095) × 3.92
- **Baseline GPIO**: GPIOA IDR=0x4840, GPIOB IDR=0x0008, GPIOF IDR=0x0004
- **Notes**: Unique 1-bit switch encoding unlike the 2-bit encoder on xwh-dm3199g board; switch controls heating mode

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md | "battery divider ÷3.92", "heater monitor" and "positions 0 and 2 electrically identical" stated as fact | kept as readings, marked as interpretations, reasoning moved to Open questions (not checked on this board) | [bd0053/decomp/src/power.c:197](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/power.c#L197), [bd0053/decomp/src/modes.c:221](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/modes.c#L221) |
