# Unidentified LiHV board: rebuildable firmware source

This is `../dumps/flash.bin` (PY32F030x8-class part, Keil/ARMCC build, `0x08000000`–`0x08007633`,
no bootloader) turned back into source you can edit and rebuild. The config page at `0x0800F000`
is reused as it is.

- **`src/fw.S`** is the complete stock firmware as GNU assembly. Every in-image pointer is a label,
  so code can grow, shrink and move. With no C replacements it rebuilds **byte-identical** to the
  dump (`make verify`).
- **`src/*.c`** are C versions of firmware functions. Each file lists the asm functions it replaces
  in a `/* REPLACES: ... */` line; the build passes `-DC_<name>` for each and the matching
  `#ifndef C_<name>` block in `fw.S` drops out.

Same vendor code family as `../../bd0053/decomp/` (same PLS916H LED driver, two heaters, same
modes/fire/UI structure) and BD0073 (43 % shared code; `tools/bd0073_map.txt` maps functions to
BD0073 addresses). 131 HAL and runtime functions were named by byte-matching against the BD0053,
XF0013MB, BD0099 and Geekbar decomps (`tools/xfer_names.py`).

## Status

All 113 application functions are in C. The 112 functions still in `fw.S` are the Puya HAL, the ARMCC
runtime and startup, and the empty fault handlers. The all-C build is 27 116 bytes; stock is
30 260. Nothing has been run on hardware. Equivalence comes from emulation only (see Tests).

| File | Replaces | What |
|---|---|---|
| `src/system.c` | 31 | `main`, `app_main` superloop, board/GPIO init, clocks, TIM16 1 ms tick, sleep (pin park, EXTI + LPTIM wake), IWDG, SWD pin handling, IRQ handlers |
| `src/modes.c` | 17 | idle / fire / notify mode handlers, puff (PA5), slide switch (PA2), charger (PF0/PF3), battery mV, config page |
| `src/fire.c` | 17 | constant-RMS dual-heater firing on TIM3 (PB0/PB1), coil check, in-fire short and sag detection, ADC + AWD init, TIM3 PWM init |
| `src/display.c` | 16 | PLS916H 144-channel LED driver on PB6 (CLK) / PB7 (DIN), 16 bytes per ms |
| `src/ui.c` | 32 | screens and animations: two 2-digit readouts, bars, mode icon, 27 RGB LEDs, colour wheel, intro/shutdown/boot sequences |
| `src/rt.c` | - | `memcpy` for gcc code (the stock image has `memset`) |

Module notes with every threshold, timing, pin and format: `tools/notes_{system,modes,display}.md`.
Proposed names not yet applied: `tools/proposed_*.txt`.

## What the firmware is

A dual-coil, LiHV-cell vape with an LED panel and a three-position slide switch.

- **Pins.** PA5 puff sensor (high = drawing). PA2 slide switch through the ADC: LOW = both coils,
  middle = OFF, HIGH = one coil (A and B alternate every 5 puffs). PF0/PF3 low = charging. PA7/PA6
  coil A/B output nodes (ADC). PB0/PB1 heater gates, TIM3 CH3/CH4, 2.53 kHz, **both active low**
  (pin high = off). PB6/PB7 PLS916H CLK/DIN. PA8 low awake, high asleep.
- **Firing.** Constant RMS voltage: duty = 107·target²/battery² %, every 5 ms. Targets from 2950 to
  3500 mV depending on switch position, battery voltage, sag since the puff started and total
  usage. Ends on release, 9 s, battery under 3150 mV, an in-fire short (DMA half-transfer
  callback) or a supply sag (ADC watchdog).
- **Pre-fire coil check.** Both gates at 100 %, trimmed mean of the coil nodes: under 3700 short,
  over 4080 open.
- **Battery.** mV = 4914000 / VREFINT; 20-step ladder 3703..4284 mV for 0..100 % (a 21st entry,
  4337, is never used); the displayed % only moves at a rate-limited pace.
- **Display.** 144 outputs = 27 RGB LEDs + 63 segments: battery % and liquid % readouts, two 5-step
  bars, a 19-segment mode icon. Liquid % = 100 − (usage ms − 80000) / 23000.
- **Config page.** `{55AA55AA, usage ms, 12345678, ...}`, written after every puff. The dumped unit
  holds 4 034 521 ms, which the firmware treats as empty.
- **Sleep** after 20 s idle (3 s with the switch OFF). Wake on PF3, PF0, PA5 rising, PA2 both edges,
  and a 0.4 s LPTIM tick for the IWDG.

## Stock bugs and quirks (kept as they are)

- **SWD goes away while idle.** Before STOP the firmware floats PA13/PA14 and only restores them on
  an EXTI wake, not on the LPTIM wakes. An idle board has no SWD until an input fires or power is
  cycled.
- **The sleep path stops PWM on an uninitialised TIM1 handle** (left over from BD0053, whose heaters
  were on TIM1). The real heater timer, TIM3, is not stopped.
- **Dead WS2812-style driver:** a TIM1 CH2 + DMA1 channel 2 LED-strip driver and its IRQ are in the
  image but never initialised.
- **Per-LED animation table** has 26 entries shifted by one against the 27-LED table: one LED never
  animates and one writes R, G and B to output 0.
- Four UI functions take their colour from a register the caller does not always set; the C keeps
  stock's behaviour with small naked shims (`ui_*_body`, see `src/ui.c`).

## Tests

- **`make verify`**: all-asm build compared byte-for-byte with the dump.
- **`tools/equiv.py src/x.c`**: each replaced function, stock asm vs C, from the same random state in
  Unicorn: return value, ordered peripheral and flash writes, ordered peripheral read addresses,
  SRAM afterwards, how the call ended.
- **Directed harnesses:** `tools/ui_cov.py` (every screen, counters at thresholds),
  `tools/modes_cov.py` (each mode, battery at every ladder step, coil samples, switch and charger
  levels, puff/charger scenarios), `tools/system_cov.py` (init, superloop, full STOP/wake path,
  ticks, clocks).
- **`tools/boottrace.py`**: boots both whole images from reset and compares the complete peripheral
  trace. The main-loop idle hook is armed only once `main` runs, because this image's LZ-style
  `.data` decompressor reads back RAM.
- **Planted bugs** (thresholds, pins, timeouts, dividers) were all caught, several only by the
  directed harnesses.
- **`tools/runall.sh [N]`** runs all of it (`PY=` a python with `unicorn` and `capstone`).

KNOWN items in the random test are test artefacts: a HAL handle pointer that randomly lands in flash,
or (three mode handlers) a C battery re-read that finishes within equiv's instruction budget where
stock does not; those pass with a larger `--limit` and in the directed harness.

## Building

```sh
make verify          # all-asm build == stock bytes
make                 # asm + every C replacement -> build/app.bin, build/full.bin
PY=/path/to/python-with-unicorn sh tools/runall.sh
```

`build/full.bin` is a full 64 KB image: new app + the stock config page. Flash over SWD while the
board is awake (actuate an input first, see above). Requires `arm-none-eabi-gcc` (tested with 15.2)
and, for the tests, `pip install unicorn capstone`.

## Free resources

- Flash: `0x080069EC`–`0x0800EFFF` with the all-C build, about 34 KB.
- RAM: new C globals in RAMC `0x20001200`–`0x200013FF`, not initialised by the stock scatter-load.
