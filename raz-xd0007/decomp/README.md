# RAZ XD0007 (N32G031) firmware: rebuildable source for three stock builds

This folder turns three stock images into source you can edit and rebuild:

| V | Image | What |
|---|---|---|
| `a` | `../rz_a.bin` | XD0007_MB_V0.6B. ST7735S panel. Reference build |
| `g1` | `../rz_g1.bin` | XD0007_MB_V0.6G1. Same panel, timing tweaks |
| `w` | `../rz_w.bin` | Repaired `stock_firmware_v2.bin` from a FLASH_FLAG `0xffffffff` board. NV3023-style panel |

The board, its pinout, behaviour and protocols are described in `../XD0007_BOARD.md`.

- **`src/fw_<V>.S`:** each stock image as GNU assembly.
  - Every in-image pointer is a label, so code can grow and move.
  - With no C, each rebuilds **byte-identical** to its image (`make verify`).
  - All three listings use the same symbol names: named functions, and `fn_<addr in image a>` for anything unnamed. So one set of C files links against every variant.
- **`src/*.c`:** C versions of **all 184 application functions**.
  - The same files serve all three builds: `-DVARIANT_A` / `-DVARIANT_G1` / `-DVARIANT_W` select the few differences.
  - Each file lists the functions it replaces (`/* REPLACES: ... */`). The build passes `-DC_<name>`, which drops the matching `#ifndef C_<name>` block from the asm.
- **Still in asm:** 124 functions. These are the Nations StdPeriph library 1.0.4 and the ARM MicroLIB runtime (soft-float, divides, memcpy, scatter-load).
  - The vendor modified two of them: `DMA_GetFlagStatus` and `SPI_I2S_GetStatus` reset the chip when the bus-timeout counter at 0x20000058 exceeds 50.

| File | Replaces | What |
|---|---|---|
| `src/system.c` | 46 | `main`, board GPIO, clocks, TIM6 time base (504 µs ISR / 1 ms / 11 ms), STOP sleep + wake re-init, EXTI, software watchdogs, USART2 upload protocol, delays |
| `src/fire.c` | 43 | draw debounce, coil check, constant-power heater PWM (TIM8/PB8), cut-offs, usage accounting, LED (TIM1/PA5) and backlight (TIM3/PA6) PWM, firing animation |
| `src/power.c` | 28 | ADC (injected ch1 battery, ch8 coil node, ch13 VREFINT), battery volts, 0–10 gauge with hysteresis, charger control (PB2 status, PC14 enable) |
| `src/ui.c` | 28 | screen state machine (11 handlers), home/plug-in/version/after-puff screens, icon blinking, charge animation, juice level |
| `src/lcd.c` | 26 | SPI1 + DMA panel driver, ST7735S / NV3023 init, window, fill, flash→panel ping-pong blit, power-up state machine |
| `src/spiflash.c` | 13 | SPI2 NOR driver (03/02/20/06/05), usage record at 0xF8000 |
| `src/rt.c` | – | `memcpy`/`memset` for gcc-generated code |

Headers:
- `include/fw_ram.h`: every stock SRAM variable at its fixed address, named where understood.
- `include/<module>.h`: per-module types, pins and bit masks.
- `include/vendor/`: CMSIS core, `n32g031.h` register map, StdPeriph headers.

Sizes: the all-C build is 28 928 bytes (a), against 32 616 for stock.

## Building

```sh
make verify                  # all three asm-only builds == stock bytes
make V=a                     # asm + all C -> build/a/app.bin and build/a/full.bin (64 KB)
make V=w                     # the same for the NV3023-panel board
make regen V=g1              # regenerate src/fw_g1.S from the image + tools/names_g1.txt
```

- **Toolchain:** `arm-none-eabi-gcc`; the tests also need Python with `unicorn` and `capstone`.
- **Flashing:** flash `app.bin` at `0x08000000` over SWD.
- **SWD access:** SWD works only while the device is awake. After ~5.5 s idle it enters STOP with PA13/PA14 floating.
  - To stay awake, plug in the charger or keep drawing.
  - Or connect under reset.

## Tests

- **`make verify`:** byte comparison of each asm-only build against its image.
- **`tools/equiv.py src/x.c [-n N]`** (V=a|g1|w): runs each function, stock asm against C, in Unicorn from the same random state. It compares:
  - the return value;
  - every peripheral write and read address, in order;
  - SRAM afterwards;
  - how the call ended.
- **`KNOWN` entries** (in `tools/args_*.py`) are explained artefacts, of two kinds:
  - **Stack addresses passed to DMA.** A command byte or blit buffer lives in the caller's frame, so DMA CH5 MADDR (0x40020064) holds a stack address. ARMCC and gcc frames differ.
  - **Stale stack read by stock as init-struct fields.** These are GPIO pull/current, the TIM time-base Cap* bytes and one NVIC priority.
    - Their value is deterministic on a real boot. The C code pins that real-boot value, measured with `boottrace.py`.
    - Under random state the two builds then differ by design.
- **Directed harnesses** exist for code that random state can't reach (polling loops, narrow thresholds, the SPI NOR, the sleep/upload world). Each plants realistic values and stubs polls. Each was checked by planting bugs and confirming they were caught.
  - `tools/lcd_cov.py`
  - `tools/spiflash_cov.py` (a model SPI NOR chip)
  - `tools/power_cov.py`
  - `tools/fire_cov.py`
  - `tools/ui_cov.py`
  - `tools/system_cov.py`
- **`tools/boottrace.py`:** boots the stock image and the C image from reset and compares the complete peripheral trace.
  - It injects TIM6 interrupts, tied to firmware events: the main-loop pass flag, the bus-timeout counter and the `wait_ms` counter.
  - Result: **identical in all three variants** over 40000 ticks (~20 s simulated, ~270 000 peripheral events), including idle sleep and wake. The only register left out is the DMA stack address (`--ignore 0x40020064`).
  - `--idr-a 1` holds the draw sensor high; `--idr-b 0` simulates the charger plugged in.
- **Other tools:**
  - `tools/iomap.py`: IO census by emulation.
  - `tools/xvariant.py a g1|w [--diff]`: pairs and compares functions across images. It finds 308 functions; 5 differ per variant.
  - `tools/reloccheck.py`: relocation test.

## Known differences from stock

- **Timing.** gcc's code speed differs from ARMCC's.
  - The calibrated delay `delay_loop` has the same instruction count as stock (19 NOPs + 5 instructions per pass), so the coil-check pulse should match.
  - Other code paths run at a different speed; nothing waits on instruction timing apart from the delays.
- **Stack layout.** gcc frames are larger, so DMA source addresses that point into the stack move by a few bytes. The data sent is the same.
- **Stale-stack fields** are now constants, set to the values stock gets on a real boot.

## Names

- `tools/names_a.txt` maps address → name for image a: library names, then application names from the porting notes (`tools/proposed_*.txt`).
- `names_g1.txt` and `names_w.txt` are generated from it:

  ```sh
  python3 tools/xvariant.py a g1 --names tools/names_g1.txt
  python3 tools/xvariant.py a w --names tools/names_w.txt
  make regen V=a; make regen V=g1; make regen V=w; make verify
  ```

- Unnamed code keeps `fn_<image-a address>` in every variant.
- Module notes (hardware facts, thresholds, formats) are in `tools/notes_<module>.md`.

## Adding features

- **Main loop:** `main` in `system.c`.
  - The TIM6 ISR (`LPTIM_TIM6_IRQHandler`) runs the 1 ms and 11 ms work.
  - UI screens are dispatched from the handler table `ui_screen_table` by `g_ui_screen` (0x20000008), via `ui_dispatch`.
  - To enter a screen, set `g_ui_screen` and call `ui_enter_screen()`.
- **Panel:**
  - `lcd.c` has both init tables under `#if defined(VARIANT_W)`.
  - Draw with the window / fill / blit functions. Images come from the SPI NOR by address, or from MCU flash.
  - Coordinates are 80×160 portrait; the +24 column offset is applied inside the window function.
- **Spare pins:** PA12, PB1, PC15 and PA7.
  - PA12 and PB1 are bare pads; PC15 is unused.
  - PA7 is wired as a coil sense but never sampled.
  - Check the board before using any of them.
- **New variables:** plain C globals go in `RAMC` (`0x20001000`+).
  - The stock ARMCC scatter-load does not initialise them.
  - The linker exports `__c_data_*` and `__c_bss_*` for a copy/zero step; until that is wired in, initialise them at runtime.
- **Free flash:** from ~`0x08007100` to `0x0800FFFF`, about 36 KB. The firmware stores no data in MCU flash; the usage record lives in the SPI NOR.

## How the listings were produced

`tools/gen.py` does recursive descent from the vector table, the scatter-load table and odd (function) pointers in rodata. It follows:
- branches;
- `bl` calls;
- literal pools;
- ARMCC's `__ARM_common_switch8` jump tables.

ARMCC's linker placed functions in ASCII order of their names, so library and application code are interleaved. That order helped confirm the library names.

`tools/xvariant.py` aligns the three images' functions. Its literal-aware comparison is also what showed how to repair the w dump (see `../README.md`).
