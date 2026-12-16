# Geekbar Clio Platinum battery pod: rebuildable firmware source

This is `../dumps/flash.bin` (PY32F030x8-class part, Keil/ARMCC build, `0x08000000`–`0x080092FF`,
no bootloader) turned back into source you can edit and rebuild. The NVM record store at
`0x0800D000`–`0x0800FFFF` is reused as it is.

- **`src/fw.S`** is the complete stock firmware as GNU assembly. Every in-image pointer is a label,
  so code can grow, shrink and move. With no C replacements it rebuilds **byte-identical** to the
  dump (`make verify`). A build with 64 bytes of padding inserted early differs from stock only in
  the padding and in pointers to moved code, each shifted by exactly 64.
- **`src/*.c`** are C versions of firmware functions. Each file lists the asm functions it replaces:

  ```c
  /* REPLACES: session_task button_task ui_housekeeping */
  ```

  The build passes `-DC_<name>` for each, and the matching `#ifndef C_<name>` block in `fw.S` drops
  out. Callers, vectors and pointers link to the C symbol instead.

Same vendor and conventions as `../../bd0053/decomp/` and `../../xf0013mb/decomp/`. 117 Puya HAL
and ARMCC runtime functions were named by byte-matching against those two images
(`tools/xfer_names.py`).

## Status

All 102 application functions are in C. The 134 functions still in `fw.S` are the Puya HAL (an
STM32Cube clone), the ARMCC runtime and startup, and the empty fault handlers. The all-C build is
34 364 bytes; stock is 37 632. Nothing has been run on hardware. Equivalence comes from emulation
only (see Tests).

| File | Replaces | What |
|---|---|---|
| `src/system.c` | 27 | `main`, `app_main` (boot, warm restore, superloop), clocks, GPIO init, TIM16/TIM17 ticks, STOP entry/wake, LPTIM, IRQ handlers, delays |
| `src/tasks.c` | 3 | `session_task` (pod charging session state machine), `button_task` (PA0, mode cycle), `ui_housekeeping` (charger on PA11) |
| `src/ui.c` | 7 | the screen handlers: home, puff, message, boot, after-puff, wipe, pod-rail monitor |
| `src/display.c` | 30 | rectangle queue, LCD (NV3023-family) on SPI1, asset blits from the external SPI NOR on SPI2 by DMA, LCD init |
| `src/comms.c` | 15 | single-wire UART pod link on PA2/PA3 (frame parser, reply, turnaround), pod power switch PA6 |
| `src/power.c` | 20 | ADC + DMA, battery mV, gauge %, NVM record store, IWDG, reset cause |
| `src/rt.c` | - | `memcpy` for gcc code (the stock image already has an ANSI `memset`) |

Headers: `include/fw.h` (register map, HAL prototypes), `include/fw_ram.h` (stock SRAM variables at
their fixed addresses), `include/fw_app.h` (guessed prototypes of every app function, for code that
does not include a module header), `include/<module>.h` (precise prototypes, types, typed views of
RAM). Module notes with every threshold, timing and format are in `tools/notes_<module>.md`.

## What the port found (corrections to `../README.md`)

- **There is an external asset flash.** The screens are not procedural. `fill_rect(x, y, w, h, addr)`
  queues a rectangle whose fifth argument is a **byte address in a 2 MB SPI NOR on SPI2** (Puya P25Q16,
  JEDEC `85 60 15` read off the chip; the `0x003FFFFF` mask in [decomp/include/display.h:114](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/include/display.h#L114) is only 22 address bits; CS = PB8,
  only opcode 0x03 READ is ever used, so an RDID search finds nothing). Once per main-loop pass the
  blit task sets the LCD window over SPI1, sends `03 + addr` to the NOR, and DMA copies the NOR bytes
  straight into `SPI1->DR`: pixels never pass through SRAM. Digits, bars, the percent sign and the
  80x132 mode banners are all NOR assets (map in `tools/notes_display.md`).
- **LCD pins:** PA15 = CS, PB5 = D/C (the README had these swapped), PB4 = reset. PA4 is driven high by `bl_on` ([decomp/src/display.c:633](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/display.c#L633)) but is **not the backlight**
  (bench 2026-12-02: PA4 low, backlight stayed on); its load is unknown. The C names
  `LCD_BL_PORT/PIN` keep the old guess.
  `gpio_init` puts **PA12 in AF0 = SPI1 MOSI**, not PB6/PB7. PB6/PB7/PF0 are the SPI2 pins.
- **`0x2000036C` is the charge state** (0 none / 1 charging / 2 full), not battery mV. Battery mV is
  `0x200002D0`; pod-reported mV is `0x200002D4`. `0x200001E5` is a battery-empty latch.
- **The ADC scans backward**, so the even DMA slots that `battery_read` averages are channel 9
  (PB1), not channel 5. The battery may be on PB1 and the 5.1 V node on PA5. Needs a probe. The DMA
  buffer holds 12 samples, not 11.
- **The STOP gate is PA11** (charger status) read high, not PA0. `bl_on()` is called on the way into
  STOP. The boot screen drives no GPIO.
- Only the first of the five mV ladders at `0x080091A0` is referenced.
- Likely stock bugs, left as they are: the UART error callback sets `USART2RST` and never clears it
  (link dead until the next sleep/wake); the pod frame parser computes the gauge from the previous
  frame's identity bytes; NVM verify checks only the first word of a record; `fn_08002104` is
  vestigial (its input is never written).

## Layout

| Path | What |
|---|---|
| `src/fw.S` | Generated by `tools/gen.py`. Rename in `tools/names.txt`, then `make regen` (C files use the same names). |
| `link.ld` | App at `0x08000000`, must end below `0x0800D000`. Stock RAM `0x20000000`–`0x20001B97` is fixed; new C `.data`/`.bss` go at `0x20001B98` (1128 B). |
| `tools/names.txt` | Address to symbol (+ comment) map used by `gen.py` |
| `tools/raw_enc.txt` | 423 instructions where GAS picks a different but equivalent encoding than ARMCC; emitted as `.inst.n` |
| `tools/proposed_<module>.txt` | Names proposed by each port (functions and RAM), not yet applied to `names.txt` / `fw_ram.h` |
| `tools/PORTING.md` | Conventions used for the port |
| `tools/xfer_names.py` | Name transfer from sibling projects by masked byte matching |
| `tools/dossier.py`, `tools/ramscan.py` | Callers/callees/constants per function; which function touches which SRAM address |
| `tools/reloccheck.py` | Symbolic comparison of two builds (relocation test) |

## Tests

- **`make verify`** builds with no C and compares byte-for-byte with `../dumps/flash.bin`.
- **`tools/equiv.py src/x.c`** runs, for each replaced function, the stock asm and the C version in
  Unicorn from the same random state. It compares the return value, every peripheral and flash
  write in order, every peripheral read address in order, all 8 KB of SRAM afterwards, and how the
  call ended.
- **Directed harnesses** plant realistic state that random RAM cannot reach: complete pod frames fed
  byte by byte (`comms_cov.py`), the rectangle queue and ready SPI handles (`display_cov.py`), NVM
  images and gauge windows (`power_cov.py`), the main loop and the full STOP/wake path with stubbed
  HAL polls (`system_cov.py`), every session state and button timing (`tasks_cov.py`), screen timers
  at T-2/T-1/T (`ui_cov.py`).
- **`tools/boottrace.py`** boots both whole images from reset with emulated SysTick, TIM16 (250 Hz)
  and TIM17 ticks and compares the complete peripheral trace. Busy-wait ticks are injected at an
  exact peripheral-access count, so poll loops of different instruction length stay in step.
  - Traces are identical for every seed and pin scenario tried (button up/down, charger), up to
    151 407 peripheral events. Runs end in the NOR blit wait (the emulated SPI2 DMA never
    completes) after 0.9-2.8 s of boot, init and main loop; one seed fails ADC init identically in
    both builds.
- **Bug checks.** Every module's tests were checked by planting bugs (off-by-one thresholds, wrong
  pins, wrong bits). Every planted bug was caught, several only by the directed harnesses.
- **`tools/runall.sh [N]`** runs all of it (`PY=` a python with `unicorn` and `capstone`).

KNOWN differences in the random test are all one class: a HAL handle pointer that randomly lands in
flash, where the two images legitimately differ because code moved. Each has a directed harness that
passes with valid handles (listed in `tools/args_*.py`).

## Known differences from stock

- **Timing.** gcc code runs at a different speed from ARMCC's. `delay_loop()`/`delay_inner()` are
  calibrated busy loops (about 5.8 µs per count at 48 MHz), used for the LCD reset pulse and the
  UART turnaround settle. Check display bring-up and the pod link on hardware.

## Building and flashing

```sh
make verify          # all-asm build == stock bytes (toolchain sanity check)
make                 # asm + every C replacement -> build/app.bin, build/full.bin
PY=/path/to/python-with-unicorn sh tools/runall.sh
```

`build/full.bin` is a full 64 KB image: new app + the stock NVM store. Flash it over SWD.
**Halting the core for more than about 4 s trips the IWDG** (no DBGMCU freeze). Before STOP the
firmware floats PA13/PA14, so connect under reset or while awake. **PA6 powers the daughter board
that carries the coil**: keep the cartridge removed while testing modified firmware.

Requires `arm-none-eabi-gcc` (tested with 15.2) and, for the tests, `pip install unicorn capstone`.

## Adding features

- **Main loop.** `app_main()` in `src/system.c`: battery averaging on the 4 ms tick flag, then
  `button_task`, `ui_housekeeping`, `session_task`, `pod_power_task`, the UI state switch on
  `g_ui_state`, and one blit job per pass. Reset `g_idle_ctr` (`0x200002C0`) to stay awake: sleep
  comes at 1900 ticks (7.6 s).
- **Drawing.** Queue rectangles with `fill_rect(x, y, w, h, nor_addr)` (address 0 = black). The LCD is
  80x160 RGB565 with a +24 column offset. To draw from RAM instead of the NOR you would add a second
  blit path in `display.c`.
- **Pod link.** Frame formats and the turnaround sequence are in `tools/notes_comms.md`.
- **New variables.** Plain C globals land in RAMC (`0x20001B98`+). The stock scatter-load does not
  initialise them: initialise at runtime or wire in the `__c_data_*`/`__c_bss_*` symbols.
- **Free flash:** `0x0800863C`–`0x0800CFFF` with the all-C build, about 18 KB.
