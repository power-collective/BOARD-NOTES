# XL577 — NORTH BAR vape controller (PY32F002B, RGB LEDs)

Board found in a NORTH BAR disposable. Only bench observations so far: SWD access, pin roles for the power switch and two RGB LEDs, and the note that SDK protection is programmed. No firmware dump.

## At a glance

| | |
|---|---|
| PCB marking | XL577 (date code not recorded) |
| Sold as | NORTH BAR (model name not recorded) |
| MCU | PY32F002Bx, Cortex-M0+, 24 KB flash / 3 KB RAM; clock not noted |
| Protection | SDK protection programmed (`SDK_STRT`); RDP not recorded |
| Firmware dump | none |
| Firmware status | not dumped (`SDK_STRT` is programmed; whether a dump is possible was not recorded) |
| Key pins | PA7 power-switch P-FET; RGB LED 1 on PA0/PA1/PA2, RGB LED 2 on PA3/PA4/PA5 |
| Bring-up | SWD on CC1/CC2; works only at low speed; more reliable with about 4 V than 5 V on SWD/SWC |
| Open questions | puff-sensor, charger and coil pins not recorded; SDK-protected address range not recorded |

## Documents

- [`README.md`](README.md) — this file

## Notes

Found in NORTH BAR

*PY32F002Bx* - 3KB RAM, 24KB flash

SWD on CC1/CC2 like normal (seems to only work with low speeds?)

power switch pFET output PA7

RGB LEDs x 2 on PA0,1,2 and PA3,4,5

no pass-through behavior (doesn't trigger puff detector when powered via USB bus)

slightly unreliable SWD behavior with 5V SWD/SWC, more reliable with ~4v

SDK_STRT programmed

Searched 2026-12-16: the parent py32-board-tools workspace holds only a copy of these notes
(`BOARD_NOTES-wip-lihv/XL577.md`) and mentions in the vapeusb research (`vapeusb/PLAN.md`,
`vapeusb/research/R6_pullup_levels.md`) that cite the "SWD on CC1/CC2" line. No dump attempt,
SDK range or further pins are recorded anywhere.
