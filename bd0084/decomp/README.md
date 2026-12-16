# BD0084 V0.3 firmware: rebuildable source

This is `../dumps/flash.bin` (PY32F030x8-class part, Keil/ARMCC build, `0x08000000`–`0x080083E3`, no
bootloader) turned back into source you can edit and rebuild. The config page at `0x0800F000` is
reused as it is.

- **`src/fw.S`** is the complete stock firmware as GNU assembly; every in-image pointer is a label.
  With no C replacements it rebuilds **byte-identical** to the dump (`make verify`).
- **`src/*.c`** are C versions of firmware functions, each file listing the asm functions it
  replaces in a `/* REPLACES: ... */` line (the build passes `-DC_<name>`).

Closest sibling: BD0085 (`../../bd0085/decomp/`, Geekbar Pulse 2). 171 of 226 functions match a
BD0085 function byte-for-byte or up to addresses; `tools/bd0085_map.txt` lists each counterpart.
Library names came from the BD0085, BD0053, XF0013MB, BD0099 and Geekbar decomps
(`tools/xfer_names.py`).

## Status

All 107 application functions are in C. The 119 functions still in `fw.S` are the Puya HAL, the
ARMCC runtime and startup, the ARMCC double-precision soft-float routines, and the empty fault
handlers. The all-C build is 32 696 bytes; stock is 33 764. Nothing has been run on hardware.

| File | Replaces | What |
|---|---|---|
| `src/system.c` | 30 | `main`, `app_main`, board/GPIO init, clocks, TIM16 1 ms tick, sleep (pin park, EXTI + LPTIM wake, SWD float), IWDG, IRQ handlers |
| `src/modes.c` | 20 | idle / notify modes, slide switch (PA2), charger (PF0/PF3), taps, 7-segment panel state machine, battery mV, config page |
| `src/fire.c` | 18 | fire mode, constant-power dual heater on TIM3 (PB0/PB1), coil check, short and sag detection, ADC + TIM3 init |
| `src/display.c` | 25 | charlieplexed LED panel scan, TIM1 10 kHz software PWM for two RGB LEDs, TIM16 period callback, leftover PLS916H driver |
| `src/ui.c` | 14 | RGB colour themes and animations (boot breathing, intro, fire ramp/release, charging, shutdown), readouts |
| `src/rt.c` | - | `memcpy` for gcc code |

Module notes: `tools/notes_{system,modes,display}.md`. Proposed names: `tools/proposed_*.txt`.

## What the firmware is

A dual-coil LiHV vape from the same vendor and code base as BD0085, with a different front panel.

- **Panel: a 5-line charlieplexed LED matrix** on PA15, PB3, PB4, PB5, PB6 (19 of 20 line pairs used):
  two 7-segment digits, the "1" of 100, a battery icon and a 2-LED mode marker. Scanned one phase
  per ms from the TIM16 callback (200 Hz, 1/5 duty). This is why PB6 is an input live.
- **Two RGB LEDs, software PWM from TIM1 at 10 kHz** (100 steps = 100 Hz): LED A on PA4/PA3/PA1
  (active high), LED B on PA10/PA9/PA8 (active low). **LED B can never light**: its setter stores 0
  and ignores its arguments. Colour themes come from a 101-entry gamma table scaled by doubles:
  theme 1 = (1, 0.5, 0.3), theme 2 = (1, 0.3, 0.6).
- **The PLS916H driver is a leftover**: `app_main` runs `pls_init()` and `pls_fill(0)` once at boot,
  which sends a CONFIG block and 16 data bytes; no frame is ever completed.
- **Heaters:** TIM3 CH3 (PB0) / CH4 (PB1), 2.0 kHz, both active low. Constant power, duty =
  111·T²/B² %. Setpoints 3000–3500 mV by switch position and battery; single-coil mode alternates
  A/B every 5 puffs. Cut-offs: 9 s, battery < 3150 mV while firing, pre-fire 3550 mV.
- **Inputs:** PA5 puff (high, > 4 ms to start), PA2 three-position switch via the ADC (LOW = both
  coils, OFF, HIGH = single coil), PF0/PF3 low = charging.
- **Battery:** same LiHV ladder as BD0085 (3703–4284 mV, 5 % steps), new rate table.
- **Usage / liquid:** liquid % = 100 − (usage ms − 80000) / 27000; dual-coil puff time counts ×1.64.
  The dumped unit: 2 232 953 ms → 21 %.
- **Sleep** after 20 s idle, or 1.6 s with the switch OFF; sleep now gates TIM1, stopping the 10 kHz
  interrupt. SWD floats in STOP as on BD0085.

## Tests

- **`make verify`**: all-asm build compared byte-for-byte with the dump.
- **`tools/equiv.py src/x.c`**: each replaced function, stock asm vs C, from the same random state.
- **Directed harnesses:** `tools/ui_cov.py` (100 % stock instruction coverage of the UI, the
  soft-float results checked bit-for-bit against libgcc), `tools/modes_cov.py`, `tools/system_cov.py`
  (init, superloop, full sleep/wake).
- **`tools/boottrace.py`**: whole images from reset with SysTick, TIM16 and the TIM1 interrupt
  injected; complete peripheral traces compared.
- **Planted bugs** were all caught, several only by the directed harnesses.
- **`tools/runall.sh [N]`** runs all of it (`PY=` a python with `unicorn` and `capstone`).

KNOWN items are test artefacts: a random HAL handle pointer landing in flash, or (three mode
handlers) a C battery re-read finishing within equiv's instruction budget where stock does not.

## Building

```sh
make verify          # all-asm build == stock bytes
make                 # asm + every C replacement -> build/app.bin, build/full.bin
PY=/path/to/python-with-unicorn sh tools/runall.sh
```

Requires `arm-none-eabi-gcc` (tested with 15.2) and, for the tests, `pip install unicorn capstone`.
The C uses doubles in the UI; gcc links libgcc's soft-float (about 2.2 KB), whose results were
checked against the stock routines for every input the firmware uses.
