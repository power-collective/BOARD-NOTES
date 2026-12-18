# XD0011 firmware: rebuildable source

This is `../xd0011_flash.bin` turned back into source you can edit and rebuild. That image is
module #1's firmware, and the out-of-case XD0011_NTMB_V1.1 board runs the same bytes. It is an N32G031
(Cortex-M0) part with a Keil/ARMCC + MicroLIB build and the Nations StdPeriph library. The image
spans `0x08000000`–`0x080093B3` and has no bootloader. Module #2 runs a different build
(`../xd0011_b2_flash.bin`, about 62 % shared code), which is not decompiled.

- **`src/fw_m1.S`** is the complete stock image as GNU assembly.
  - Every in-image pointer is a label.
  - Unnamed functions are `fnm1_<addr>`.
  - With no C, it rebuilds **byte-identical** (`make verify`).
- **`src/*.c`** are the C versions. Each file lists the asm functions it replaces in a
  `/* REPLACES: ... */` line, and the build passes `-DC_<name>`.
  - Functions keep their stock symbol names.
  - Readable aliases are `#define`d in the headers, and proposed names are in `tools/proposed_*.txt`.

The tooling comes from the RAZ XD0007 decomp (`../../raz-xd0007/decomp/`), which uses the same vendor,
library and toolchain. 175 names came over by byte matching (`tools/xfer_names.py`).

## Status

All 203 application functions are in C. The 120 functions still in `fw_m1.S` are:
- the StdPeriph library, including two vendor-modified routines that reset the chip on a stuck
  SPI/DMA wait;
- MicroLIB: soft-float, divides, scatter-load and the switch helper;
- two out-of-line copies of `NVIC_SystemReset`.

The all-C build is 33 964 bytes; stock is 37 812. Nothing has been run on hardware.

| File | Replaces | What |
|---|---|---|
| `src/sys_a_tick_irq.c` | 43 | TIM6 504 µs time base and its dividers, EXTI/wake, MIC puff state machine, charger debounce, coil resistance, LCD power-on and panel init table, animations, clocks |
| `src/mainloop.c` | 47 | `main`, the superloop, STOP sleep / wake re-init, SWD pins, software watchdogs, button state machine, battery/percent polls, usage-record save, LCD ID read |
| `src/fire.c` | 23 | heater PWM (TIM8 CH1 PB8, TIM1 CH3 PA5), backlight (TIM3 CH1 PA6), tick timer, LCD power-up states |
| `src/power.c` | 14 | ADC (injected TV1, TV2, battery, VREFINT), battery volts, 7-level gauge, charger control (PB0/PB1), sleep pin parking |
| `src/ui.c` | 31 | the 15 screen handlers (table `0x08007C8C`), gauges, mode/brightness pictures, juice level, heater duty |
| `src/lcd.c` | 33 | SPI1 + DMA panel driver, window, fills, NOR → panel ping-pong blit, PC14/PC15 inputs |
| `src/spiflash.c` | 12 | SPI2 NOR driver (`03 02 20 06 05`), usage record at `0x3FF000` |
| `src/rt.c` | – | `memcpy`/`memset` for gcc code |

The headers are:
- `include/fw_ram.h`: every stock RAM variable at its fixed address.
- `include/stale.h`: the pinned "stale stack" values (see below).
- One header per module.

Module notes, with pin tables, state machines and source lines, are `tools/notes_{sys_a,sys_b,fire,ui,lcd}.md`.

## Stale stack values

Several stock init routines leave struct fields unset, so the hardware gets whatever stack word
sits there. The fields are GPIO pull/current, TIM time-base bytes and an NVIC priority byte, and
each value depends on which call ran before. The C does not imitate stack frames. Instead,
`include/stale.h` writes the value stock really uses, measured on the boot path and on every
sleep/wake path with `tools/boottrace.py`.
- The value is set per call site where it differs. Example: the PA0 EXTI pull is 0 at boot and
  2 after a wake.
- For the sleep-park drive current, the value depends on which screen drew last, so the C records
  the matching stock return address at each draw site.

## Tests

- **`make verify`**: the all-asm build compared byte-for-byte with the image.
- **`tools/equiv.py src/x.c`** (`V=m1`): each replaced function, stock asm against C, run from the
  same random state.
  - KNOWN entries in `tools/args_*.py` are of two kinds, both explained there:
    - the DMA channel 5 memory address, which is a stack slot in ARMCC/gcc frames that differ;
    - the pinned stale-stack values above, which under random state differ by design.
- **Directed harnesses:** `tools/{sys_a,sys_b,fire,ui,lcd}_cov.py`.
  - They plant realistic state, stub polls, and model the SPI NOR.
  - `tools/stale_plant.py` gives the stock asm the pinned values, so both sides compare exactly.
  - Planted bugs were caught, many only by these harnesses.
- **`tools/boottrace.py`**: stock and all-C images from reset, with TIM6 injected once per main-loop
  pass, comparing the complete peripheral trace.
  - Identical for 6 seeds × 100 000 ticks, idle and with the draw input held: 530 000–850 000 events
    per run, through repeated sleep and wake.
  - The only register left out is the DMA stack address (`--ignore 0x40020064`).
- **`tools/runall.sh [N]`** runs all of it (`PY=` a python with `unicorn` and `capstone`).

## Building

```sh
make verify          # all-asm build == stock bytes
make V=m1            # asm + every C replacement -> build/m1/app.bin, build/m1/full.bin
PY=/path/to/python-with-unicorn sh tools/runall.sh
```

Requires `arm-none-eabi-gcc` (tested with 15.2), plus `pip install unicorn capstone` for the tests.
Flash `full.bin` at `0x08000000` over SWD. SWD works only while the board is awake; plug in the
charger to keep it awake.
