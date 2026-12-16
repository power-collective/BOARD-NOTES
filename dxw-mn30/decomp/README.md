# DXW-MN30 B V1.3 (PY32F030) firmware: rebuildable source for the readable region

The board, its pinout and its behaviour are described in `../MN30_BOARD.md`.

## What can and cannot be rebuilt

The chip's first 6 KB (`0x08000000..0x080017FF`, flash pages 0–2) is **SDK read-protected**:
- Data reads fault, even from the CPU itself (`../SDK_PROTECTION.md`).
- It holds the vector table, the C startup, the C library and part of the application, including the
  ADC reads and the delays.

This project:
- **leaves that region alone**: it is neither read, reconstructed nor written;
- treats it as a black box with **39 known entry points**, named only from how the readable code
  calls them (`tools/names.txt`, `tools/hidden_calls.txt`);
- rebuilds the readable region `0x08001800..0x08005A9B`, which is 17 052 bytes.

The hidden code calls into the readable region at fixed addresses, so the layout is **pinned**:

- **`src/fw.S`** is the readable region as GNU assembly.
  - With no C, it rebuilds byte-identical (`make verify`).
  - Every byte stays at its stock address.
  - Branches into the hidden region are emitted as raw encodings.
- **A function replaced by C keeps its slot.** The stock entry point becomes a 12–14-byte **jump
  stub**:
  - The stub is `push {r0,r1}; ldr r0,=fn; str r0,[sp,#4]; pop {r0,pc}`.
  - It keeps r0–r3, r12, lr and the stack, so it also works for IRQ handlers.
  - So the hidden code, the vector table and the stock callers all still land at the right address.
- **C code is packed into free space.** `tools/pack.py` places it in the free rest of the replaced
  slots and, if needed, in the erased tail `0x08005A9C..0x08005FEF` (1364 bytes).
  - It never writes below `0x08001800`.
  - It never writes the stock word at `0x08005FF0`.
- **The rodata and the region table stay in place.** The hidden startup reads them.

**Flashing.** Program `build/app.bin` at **0x08001800**, after erasing **only** the pages it covers:
- 128-byte page erase, or 4 KB sectors from 0x08002000 up.
- **Never erase sector 0 (0x08000000–0x08000FFF) or 0x08001000–0x080017FF**. There is no copy of the
  protected code, so losing it is unrecoverable.

Nothing built here has been run on the board yet.

## Status

| File | Replaces | What |
|---|---|---|
| `src/main.c` | 2 | Board init, warm/cold restore, and the main loop: draw/fire/sleep state machine, button gestures, cut-offs, intro |
| `src/display.c` | 38 | Charlieplex driver for 9 pins and 68 LEDs, scan step, display states, intro animation, blinking |
| `src/power.c` | 29 | Coil checks (short/open/ratio), software PWM and duty regulation, sense-pin modes, button and draw-sensor debounce |
| `src/leds.c` | 15 | WS2812 on PA7: NOP-timed bit primitives (naked inline asm, cycle-exact), frame send, colour sweep, level bars, PB0 |
| `src/system.c` | 8 | TIM1/TIM14 callback (tick, PWM, scan, short watch), IRQ handlers, STOP-mode sleep loop, ADC init, HAL MSP init |

That is **92 functions in C, 9 856 bytes**. Everything fits in the freed slots; the erased tail is
still entirely free.

**Left in asm: 36 functions.**
- Puya HAL: RCC, TIM, LPTIM, PWR, NVIC, SysTick.
- CMSIS SystemInit.
- armcc runtime: `__ARM_common_switch8`, scatter-load.
- Empty handlers, and `SysTick_Handler`, whose 10-byte slot is too small for a stub.

Headers:

| Header | What |
|---|---|
| `include/fw_ram.h` | Every stock SRAM variable at its fixed address, with canonical names. Module headers keep their own typed views |
| `include/hidden.h` | `HCALLn(addr, …)` to call the hidden region; `HID_UDIV` for the hidden `__aeabi_uidiv`. libgcc is not linked |
| `include/vendor/py32f0xx.h` | Register map |

## Building

```sh
make verify            # asm-only build == stock bytes 0x08001800..0x08005A9B
make                   # asm + all C -> build/app.bin (load at 0x08001800)
make CSRC=src/leds.c BUILD=build/x   # only one module in C
make regen             # regenerate src/fw.S, tools/slots.txt and tools/hidden_calls.txt from the dump + tools/names.txt
```

- **Toolchain:** `arm-none-eabi-gcc`.
- **Tests:** Python with `unicorn` and `capstone`.
- **Tooling scripts:** `tools/mkbin.py` refuses any byte outside `0x08001800..0x08005FEF`.
  `tools/replaces.py` reads the `/* REPLACES: … */` lists, which may span several lines.

## Tests

The whole image can't be booted in an emulator, because the reset path runs through the hidden region.
Testing is therefore per function, and per module with directed harnesses.

- **`tools/equiv.py src/x.c [-n N] [--full]`.** It calls each function **at its stock address**, so
  in the C build the jump stub is exercised too, from the same random state in both builds. It
  compares:
  - the return value;
  - peripheral writes with their values, and peripheral read addresses, in order;
  - **every call into the hidden region**, with its arguments: the argument count per entry point is
    in `tools/hidden_api.py`, and memory behind RAM pointers is compared;
  - SRAM afterwards;
  - how the call ended.

  Hidden calls are stubbed. Division and memcpy are emulated; other calls return a pseudo-random r0
  keyed on their arguments. `--full` runs the test inside the all-C image.
- **Directed harnesses.** They plant realistic state that random fill can't reach: pin sequences for
  the coil checks, threshold values, WFI handled for the sleep loop, branch coverage of the main loop.

| Harness | What it reaches |
|---|---|
| `tools/power_cov.py` | All coil-check results and all button paths |
| `tools/display_cov.py` | Every stock instruction of the module but one, a provably dead branch |
| `tools/leds_cov.py` | 100 % coverage, plus a **cycle-model comparison of the PA7 waveform**: same bits, same high times |
| `tools/main_cov.py` | 100 % of the main-loop instructions; 166 of 169 branches both ways, and the other 3 can't go both ways in stock |
| `tools/system_cov.py` | The sleep loop with WFI patched, and the TIM14 short watch |

- **Bug checks.** Each module's tests were checked by planting bugs: off-by-one thresholds, wrong pins,
  wrong bits, timing. Every behavioural bug was caught. One timing-only bug was caught only by the
  waveform check, as expected.
- **`tools/runall.sh [N]`** runs the full suite: every module alone and in the all-C build, then every
  harness.

**Result:** every function OK alone and in the all-C build, with no KNOWN entries. All harnesses OK.

## Known differences from stock

- **Code speed.** gcc's code speed differs from armcc's. The two timing-critical paths are kept exact:
  - the WS2812 bit primitives and `delay_loop` are naked inline asm with the stock instruction
    sequence;
  - the byte sender keeps back-to-back calls.
- **Byte gaps.** The gap between WS2812 bytes moves from 91–120 to 93–109 cycles, well inside the
  protocol's limits.
- **Stack.** The C main loop uses about 72 bytes more stack than stock. Measured headroom is several
  hundred bytes: stock SP stays at 0x20000688–0x200006B8, with .bss ending near 0x200002A0.

## Adding features

- **Main loop.** `main_step()` in `src/main.c` runs every pass.
  - Fast work every 100 TIM1 ticks (`g_tick`), slow work every 1000.
  - Button clicks are decoded there; see `notes_main.md` for the gesture table.
- **Display.** Set the LED group bytes (`0x20000177..0x20000186`), or use raw-mask mode (`0x2000018A = 1`).
  Then enter a display state. `notes_display.md` has the full (anode, cathode) → bit table.
- **WS2812 LEDs.**
  - `leds_fill(from, to, code)` then `leds_tx_frame()`. Codes are 3-bit colours.
  - The wire patterns are in `ws_tx_byte`: add more brightness levels there.
  - PB0 low enables the LEDs; that is inferred, so check it on the board.
- **New RAM variables.** Plain C globals go in `0x200006D0..0x200007EF` (288 bytes, linker region RAMC).
  - The hidden startup does not initialise them, so set them at runtime.
  - `0x200007F0..0x200007FF` belongs to stock: it holds the warm-reset block.
- **Free flash.** About 1.3 KB in the tail, plus whatever freed slot space is left: `build/app.map`
  shows each `.h_*` hole. C replacements are generally smaller than stock: 9 856 bytes against 13 588
  bytes of slots.
- **Hidden calls.** Call hidden routines only through the documented entry points (`tools/names.txt`).
  Their behaviour is known only from their call sites.

## Files

| Path | What |
|---|---|
| `tools/gen.py` | Recursive-descent reassembler. Seeds are in `tools/entries.txt`: boundary calls observed in `../boot_trace.jsonl.gz`, the HardFault vector, and gap seeds |
| `tools/pack.py`, `link.ld` | Pinned layout and C packing |
| `tools/notes_{main,display,power,leds,system}.md` | Per-module hardware facts, thresholds and formats |
| `tools/PORTING.md` | Conventions used for the port |
| `tools/proposed_*.txt`, `tools/names.txt` | Names; RAM names are in `fw_ram.h` |
| `tools/dossier.py`, `tools/ramscan.py` | Per-function summary and RAM scan |
