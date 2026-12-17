# XD0022 firmware: rebuildable source

This is `../dumps/flash.bin` (PY32F030x8-class part, Keil/ARMCC build, `0x08000000`–`0x0800CF67`,
no bootloader) turned back into source you can edit and rebuild. The usage record at `0x0800FF00`
is left as it is. Unit 0's image (`../dumps/unit0_flash_2026-07.bin`) differs only in that record.

- **`src/fw.S`** is the complete stock firmware as GNU assembly; every in-image pointer is a label.
  With no C replacements it rebuilds **byte-identical** to the dump (`make verify`).
- **`src/*.c`** are C versions of firmware functions. Each file lists the asm functions it replaces
  in a `/* REPLACES: ... */` line, and the build passes `-DC_<name>`.

This is a different application code base from the BD00xx (Geekbar) boards. The Puya HAL and
ARMCC runtime are shared, so 120 library functions were named by byte-matching against the other
decomps (`tools/xfer_names.py`).

## Status

All 218 application functions are in C. The 167 functions still in `fw.S` are:
- the Puya HAL;
- the ARMCC runtime, startup and soft-float routines (`0x08000190`–`0x080008FF`);
- two copies of `NVIC_SystemReset`;
- the empty fault handlers.

The all-C build is 45 692 bytes; stock is 53 096. Nothing has been run on hardware.

| File | Replaces | What |
|---|---|---|
| `src/board.c` | 51 | `main`, ADC DMA interrupt (battery volts, load cut-off), battery bars and sampler, slide switch, coil resistance, wake EXTIs, PVD, IWDG/LPTIM init, TFT SPI pins |
| `src/mainloop.c` | 61 | `app_main` (boot and superloop), clocks, TIM16 2 kHz tick, STOP sleep/wake, SWD pins, software watchdogs, coil check, constant-power duty, usage counter |
| `src/fire.c` | 20 | heater regulation on TIM1 (PA8/PA9), setpoints, ADC/TIM1/TIM3 init, status LEDs |
| `src/ui.c` | 29 | UI state dispatcher (table at `0x0800B17C`) and its 14 state handlers, draw-sensor debounce, lockout, switch handling |
| `src/display.c` | 57 | three TFT panel init sequences, windowing, fills, NOR → SPI1 DMA blits, asset tables, backlight, usage record in flash |
| `src/rt.c` | - | `memcpy` for gcc code |

The C calls the stock ARMCC float routines by symbol. Their three flag-returning compares are
re-implemented in C with the same integer ordering. Results are therefore bit-identical to stock,
including NaN, −0 and denormal inputs, and libgcc's soft-float is not linked.

Module notes are in `tools/notes_core_a.md` (board.c), `notes_core_b.md` (mainloop.c),
`notes_modes.md` (fire.c, ui.c) and `notes_display.md`. Proposed names are in
`tools/proposed_*.txt`. The port conventions are in `tools/PORTING.md`.

## What the firmware is

See [`../README.md`](../README.md#what-the-firmware-does-from-the-port) for the summary. Some
details worth knowing before editing:

- **Timing.** TIM16 interrupts at 2 kHz. From it the firmware derives a 1 ms UI tick (one state
  handler per tick), a 500 Hz main-loop task request and a 100 Hz tick (idle timer, fire timer,
  watchdogs). `fn_08009c20` is a millisecond delay that the tick counts down.
- **No buffering of pixels.** `blit_rect(x, y, w, h, nor_addr)` sets the panel window, sends
  `03 A23..A0` to the NOR, then lets DMA1 channel 2 move SPI2 RX bytes into SPI1 DR. Several
  stack addresses leak into RAM and DMA registers: `hspi1.pTxBuffPtr`, and the CMAR of the fill
  colour. So the display C reproduces ARMCC's exact frame sizes (`FRAME(n)` padding).
- **Two stock bugs the C keeps:**
  - `GPIO_InitTypeDef.Pull` is left uninitialised in the panel-ID read. It picks up the command
    byte and sets a pull-up on PA13.
  - The SPI2 pin set-up has the same uninitialised field, which happens to be 0 on the real call
    path.

## Tests

- **`make verify`**: the all-asm build, compared byte-for-byte with the dump.
- **`tools/equiv.py src/x.c`**: runs each replaced function as stock asm and as C from the same
  random state, and compares the results.
- **Directed harnesses:**
  - `tools/core_a_cov.py` (board.c): float thresholds to ±2 ulp, plus NaN and Inf.
  - `tools/core_b_cov.py` (mainloop.c): the superloop for hundreds of passes, with full sleep/wake.
  - `tools/modes_cov.py` (fire.c, ui.c): 100 % stock instruction coverage.
  - `tools/display_cov.py`: every panel type, and NOR reads with real handles.
- **`tools/boottrace.py`**: whole images from reset, with SysTick and TIM16 injected; the delay
  countdown is ticked on each poll. The trace matches stock for about 31 000 events, until both
  builds fault identically in the ADC start: random hardware fails calibration, so the ADC DMA
  handle is never linked.
- **Planted bugs** were all caught, several only by the directed harnesses.
- **`tools/runall.sh [N]`** runs all of it (`PY=` a python with `unicorn` and `capstone`).

KNOWN items in `equiv.py` are test artefacts:
- a random HAL handle whose `.Instance` lands in flash, where code moved;
- one 8-byte stack difference in a fill's DMA source (`fn_08009d50`);
- `fn_0800ab2c`'s uninitialised Pull word.

Each of these passes in its directed harness.

## Building

```sh
make verify          # all-asm build == stock bytes
make                 # asm + every C replacement -> build/app.bin, build/full.bin
PY=/path/to/python-with-unicorn sh tools/runall.sh
```

Requires `arm-none-eabi-gcc` (tested with 15.2) and, for the tests, `pip install unicorn capstone`.
