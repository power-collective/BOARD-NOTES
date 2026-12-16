# DXW-MN30 B V1.3 — PY32F030 vape controller (three coils, 68-LED charlieplex + 8 WS2812)

A disposable-vape controller on a PY32F030-class MCU whose first 6 KB of flash is SDK read-protected and cannot be read, even by the CPU. The readable region (`0x08001800..0x08005A9B`) was dumped, analysed live on a Black Magic Probe, fully decompiled into rebuildable asm + C (emulator-checked), and the LED layout, timers and palette were checked on the board with a webcam. The board description is in [`MN30_BOARD.md`](MN30_BOARD.md), the source in [`decomp/README.md`](decomp/README.md) and the bench results in [`live/LIVE_CHECKS.md`](live/LIVE_CHECKS.md). The notes further down are the 2026-09 live analysis, corrected in place on 2026-12-16 (see the corrections log at the end).

## At a glance

| | |
|---|---|
| PCB marking | DXW-MN30 B V1.3, date code 20250307 |
| Sold as | unknown (photo of the intact device needed) |
| MCU | Puya PY32F030x8/F003x8 class (DEV_ID `0x1000`), Cortex-M0+ r0p1, 24 MHz HSI. **Flash 24 KB**: the dump turns from erased `0xFF` to bus-zero `0x00` at `0x08006000`, the documented way to find the array's end; the flash-size register was not read. SRAM 2 KB (measured by write-readback) |
| Protection | No RDP; `FLASH_SDKR = 0x0200`: SDK protection on pages 0–2 (`0x08000000–0x080017FF`, 6 KB). Data reads fault even from the CPU ([`SDK_PROTECTION.md`](SDK_PROTECTION.md)). No write protection (`WRPR = 0xFFFF`) |
| Firmware dump | [`mn30_flash.bin`](mn30_flash.bin), a 64 KB read (only the first 24 KB is flash), md5 `d36d02a64336d71da78abaf9cd970863`; bit-identical to both 2025 dumps from another rig, backup in [`backups/`](backups/). First 6 KB reads as zeros (protected) |
| Firmware status | Readable region only: rebuildable source in [`decomp/`](decomp/) (92 functions in C, 36 left in asm, byte-identical asm build, every function emulator-verified). Not run on hardware. Protected 6 KB: ~30 % of instructions inferred by single-step tracing ([`BOOT_TRACE.md`](BOOT_TRACE.md)) |
| Key pins | Coil gates PA6 (A) / PA3 (B) / PA1 (C), active low, senses PA5 / PA4 / PA2 = ADC ch 5 / 4 / 2 ([decomp/src/power.c:178](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/power.c#L178)); WS2812 data PA7 ([decomp/src/leds.c:23](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L23)); charlieplex PB8 PB6 PB5 PB4 PB3 PA15 PA11 PA9 PA8 ([decomp/src/display.c:67](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/display.c#L67)); PB0 LED power, active low ([decomp/src/leds.c:146](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L146), checked live); PF2 button (active low, [decomp/src/power.c:247](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/power.c#L247)); PF3 draw sensor (active high, [decomp/src/power.c:319](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/power.c#L319)); PF1 probably charger ([decomp/src/system.c:114](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/system.c#L114)) |
| Bring-up | Black Magic Probe over SWD. Its macOS device name depends on the USB port and hub it is plugged into (it was `/dev/cu.usbmodem1101` for the 2026-09 tools and `/dev/cu.usbmodem11101` for `tools/hw/`): check `ls /dev/cu.usbmodem*` and edit `DEV` in the script. The IWDG cannot be frozen: `DBGMCU` reads 0 unless `RCC APBENR1.DBGEN` is set, and even with `DBG_IWDG_STOP` reading back 1 the watchdog keeps running. Feed `IWDG_KR = 0xAAAA` from the host at least every 2.9 s while halted or stepping. Use vector catch on reset (reset PC `0x080000D8`). Never erase pages 0–2: there is no copy of them |
| Open questions | What PB1 and PF1 are wired to; values set only by hidden code (per-coil target mV, battery level byte, per-coil values, blink requests); rest of the protected region |

## Documents

- [`README.md`](README.md) — this file; below it, the 2026-09-22 live re-analysis (identity, SDK trap, pin map, WS2812, corrections to the 2025 analysis), corrected in place from the decompilation and the live checks
- [`MN30_BOARD.md`](MN30_BOARD.md) — board description from the decompilation: pinout, timers, behaviour, charlieplex and WS2812
- [`SDK_PROTECTION.md`](SDK_PROTECTION.md) — what the SDK protection blocks (CPU reads fault), HardFault vector, measured RAM size
- [`BOOT_TRACE.md`](BOOT_TRACE.md) — reconstructing the protected 6 KB by single-step inference with host-side IWDG kicks; coverage and limits
- [`live/LIVE_CHECKS.md`](live/LIVE_CHECKS.md) — 2026-12-08 live checks: TIM1 rate, WS2812 order and palette, PB0, physical charlieplex map, method traps
- [`decomp/README.md`](decomp/README.md) — rebuildable source for the readable region: layout, build, tests, known differences
- [`decomp/tools/notes_main.md`](decomp/tools/notes_main.md) — board init and the main loop
- [`decomp/tools/notes_display.md`](decomp/tools/notes_display.md) — 9-pin / 68-LED charlieplexed display, full (anode, cathode) → bit table
- [`decomp/tools/notes_power.md`](decomp/tools/notes_power.md) — coils, coil check, PWM, button and draw sensor
- [`decomp/tools/notes_leds.md`](decomp/tools/notes_leds.md) — the WS2812 chain on PA7
- [`decomp/tools/notes_system.md`](decomp/tools/notes_system.md) — clocks, timers, sleep, ADC, RAM layout
- [`decomp/tools/PORTING.md`](decomp/tools/PORTING.md) — conventions used for the C port
- [`mn30_flash.bin`](mn30_flash.bin), [`backups/mn30_flash_20260922.bin`](backups/mn30_flash_20260922.bin) — the 64 KB read and its backup (same md5)
- [`boot_trace.jsonl.gz`](boot_trace.jsonl.gz), [`inferred_insns.txt`](inferred_insns.txt) — raw single-step boot trace and per-PC instruction inference
- [`live/led_map.png`](live/led_map.png), [`live/led_map.json`](live/led_map.json) — measured physical position of every charlieplexed LED
- [`live/rgb_grid.jpg`](live/rgb_grid.jpg), [`live/cp_sheet.jpg`](live/cp_sheet.jpg), [`live/static_sets/`](live/static_sets/) — webcam evidence for the live checks
- [`live/hlt3_grid.jpg`](live/hlt3_grid.jpg) — six unlabelled webcam frames of the LED side, board turned the other way round from `rgb_grid.jpg`: four with a few central charlieplex LEDs lit bright green, one with nothing lit, one completely over-exposed. No script in `tools/hw/` writes a file of this name, and no note cites it. From the name and content it is most likely an early test of a halted CPU freezing the charlieplex scan on one row (see "A halted CPU freezes the charlieplex scan" in `live/LIVE_CHECKS.md`); it is not used as evidence for anything
- [`tools/`](tools/) — dump, trace, inference, RGB and charlieplex scripts; [`tools/hw/`](tools/hw/) live-check scripts; [`tools/sdkread/`](tools/sdkread/) the protected-region read probe

## Notes

The 2026-09-22 live re-analysis, corrected in place on 2026-12-16 from the decompilation ([`MN30_BOARD.md`](MN30_BOARD.md), [`decomp/`](decomp/)) and the 2026-12 live checks ([`live/LIVE_CHECKS.md`](live/LIVE_CHECKS.md)).

Date code 20250307. Re-analysed 2026-09-22 with a live target on a Black Magic
Probe (then enumerated as `/dev/cu.usbmodem1101`). Supersedes the 2025-12 static-only work in
`firmware-reversing/dxw-mn30/` (in the parent py32-board-tools workspace) — see **Corrections** below, the old
address map is wrong by a constant +0x1800.

## Identity (live, 2026-09-22)

| | |
|---|---|
| CPUID | `0x410CC601` → Cortex-M0+ r0p1 |
| DBGMCU IDCODE | `0x60001000` → Puya DEV_ID `0x1000` → PY32F030x8/F003x8 |
| UID | `41503458 33333215 00599C51` |
| Flash | 24 KB @ `0x08000000`: erased `0xFF` up to `0x08005FFF`, bus-zero from `0x08006000`. The 64 KB in the 2026-09 table was the size the dump script read, not a measurement. The flash-size register was not read |
| **FLASH_SDKR** | **`0x00000200`** — SDK read protection, pages 0–2 |
| FLASH_OPTR | `0x0000E7AA` |
| FLASH_WRPR | `0x0000FFFF` (no write protect) |
| SYSCLK | **24 MHz** (HSI, `ICSCR` HSI_FS=4, SWS=0, HPRE=0) |
| Steady-state PC | ~`0x080021A0` / `0x080051DC` |

### The SDK-protection trap (root cause of the old bad analysis)

**Tested 2026-09-22: the protection blocks the CPU too — a data read from the
region raises a HardFault, it does not return zeros. See `SDK_PROTECTION.md`.
Those 6 KB cannot be recovered by any read, on-target or otherwise.**

`FLASH_SDKR = 0x0200` = protect start page 0, end page 2. **Pages 0–2
(`0x08000000`–`0x080017FF`, 6 KB) read back as all-zero over SWD** while the
firmware itself executes from them fine. So:

- There is **no vector table anywhere in the dump** — it lives in the
  unreadable region. A vector-table scan over the whole 64 KB read finds nothing.
- The first readable byte is at file offset **0x1800**, which is *mid-function*,
  not a load address.

The 2025 analysis interpreted the 6 KB of zeros as "code starts at 0x1800" and
loaded the image at `-m 0x08001800`, **shifting every address by +0x1800**.
Per the `sky-v1.4` note: on Puya parts check `FLASH_SDKR`, not `OPTR` RDP.

## Dump

`mn30_flash.bin`, md5 `d36d02a64336d71da78abaf9cd970863`, a 64 KB read.
**Bit-identical to both 2025 dumps** taken on a different rig months earlier —
reads are deterministic; the zeros are protection, not a flaky read.
Backup in `backups/`. Offsets `0x0000`–`0x17FF` are zeros (unreadable),
`0x1800`–`0x5A9B` is code and data, `0x5A9C`–`0x5FFF` is erased (`0xFF`) except one
stock word at `0x5FF0`, and `0x6000`–`0xFFFF` is zeros because it lies past the end of the 24 KB array.

## Pin map (live MODER/PUPDR/IDR + disassembly, confirmed by the decompilation)

### Three power outputs, each with a paired sense input

Identical code shape for all three: drive output LOW → 35 µs → sample the
sense pin → drive output HIGH. This is step 1 of a three-step coil check
(short, open, then a sense/Vdd ratio above 93.5 %), see
[decomp/src/power.c:207](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/power.c#L207).

| Output | Coil | Sense (ADC ch) | Drive site |
|---|---|---|---|
| **PA1** | C | PA2 (ch 2) | `0x08002A78` |
| **PA3** | B | PA4 (ch 4) | `0x08002934` |
| **PA6** | A | PA5 (ch 5) | `0x08002BBC` |

Pin and channel table: [decomp/src/power.c:178](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/power.c#L178).
Live: PA1/PA3/PA6 = OUT, pull-up. **Measured idle HIGH across 6 samples of
free-running firmware**, and the drive sequence pulses them LOW → **active LOW**.
PA2/PA4/PA5 = IN, no pull, all reading 1 at idle; the firmware switches them to analog to
measure them.

⚠ **These are the coil gates. Do not drive them during bench work, and keep
the cartridge out.**

### Other pins

| Pin | Role | Evidence |
|---|---|---|
| **PA7** | **WS2812 data out** (8 addressable LEDs) | OUT/no-pull/ODR=0; only 4 BSRR/BRR sites, all the bit-bang pair ([decomp/src/leds.c:23](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L23)) |
| **PB8, PB6, PB5, PB4, PB3, PA15, PA11, PA9, PA8** | **charlieplexed LED matrix**, 9 lines, 68 LEDs | MODER rotates these between OUT and AN/high-Z at runtime; anode slot order in [decomp/src/display.c:67](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/display.c#L67); physical map measured live ([`live/led_map.png`](live/led_map.png)) |
| PA13 / PA14 | SWDIO / SWCLK | live MODER = AF |
| **PF2** | **button**, active-low | IN + **pull-up**, IDR=1 idle; 9 read sites in one debounce routine `0x080024BE`–`0x08002582` ([decomp/src/power.c:247](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/power.c#L247)) |
| **PF3** | **draw sensor (mic)**, active-high | IN, **no pull** (driven externally), IDR=0 idle; saturating 0–250 counters, 50 counts to start or end a puff ([decomp/src/power.c:319](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/power.c#L319)) |
| PF1 | input, probably charger / USB present | no pull, IDR=1; compared with RAM `0xE2`, a change wakes the chip from STOP ([decomp/src/system.c:114](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/system.c#L114)); what it is wired to is not measured |
| PB0 | **LED power switch, active low** | Driven low before each WS2812 frame ([decomp/src/leds.c:146](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L146)), high when the effect stops. Checked live: low powers the WS2812 chain and an 11-LED white block at the left edge ([`live/LIVE_CHECKS.md`](live/LIVE_CHECKS.md)) |
| PB1 | output, function unknown | Driven high when a draw is seen on the charger ([decomp/src/power.c:337](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/power.c#L337)), low after 40 idle fast ticks ([decomp/src/main.c:211](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/main.c#L211)). Power hold or a charger-related line |
| ADC | **channel 12 = VREFINT** for the supply, plus **channels 2, 4, 5** = the coil sense pins | 12-bit, 71.5-cycle sampling, software trigger ([decomp/src/system.c:146](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/system.c#L146)); VREFINT then sense channel in the coil check ([decomp/src/power.c:196](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/power.c#L196)). The live `CHSELR = 0x1000` was simply the last conversion |

The `0x080026A4` GPIOB literal pool that the 2026-09 pass attributed to PB0/PB1 belongs to the
PB3–PB8 display helpers; PB0 and PB1 are driven from other code.

### Complete GPIO enumeration (live MODER/PUPDR/IDR/ODR, 2026-09-22)

Captured at a settled steady state, not at the reset vector. Raw registers:
`GPIOA MODER=0xEBFF5047 PUPDR=0x24001044 IDR=0x407E ODR=0x8B4A`,
`GPIOB MODER=0x0003FFF5 ODR=0x0179`, `GPIOF MODER=0x00000003 PUPDR=0x00000210`.
The "Identified as" column uses the decompilation and the 2026-12 live checks.

| Pin | Mode | Pull | IDR/ODR | Identified as |
|---|---|---|---|---|
| PA0 | AN | – | – | unused |
| **PA1** | OUT | up | odr=1 | **coil C gate**, active low, sense PA2 |
| PA2 | IN | – | idr=1 | sense for PA1 / ADC ch 2 |
| **PA3** | OUT | up | odr=1 | **coil B gate**, active low, sense PA4 |
| PA4 | IN | – | idr=1 | sense for PA3 / ADC ch 4 |
| PA5 | IN | – | idr=1 | sense for PA6 / ADC ch 5 |
| **PA6** | OUT | up | odr=1 | **coil A gate**, active low, sense PA5 |
| **PA7** | OUT | – | odr=0 | **WS2812 data** (8 LEDs) |
| **PA8** | AN⇄OUT | – | odr=1 | **charlieplex** line 9 |
| **PA9** | AN⇄OUT | – | odr=1 | **charlieplex** line 8 |
| PA10 | AN | – | – | unused |
| **PA11** | AN⇄OUT | – | odr=1 | **charlieplex** line 7 |
| PA12 | AN | – | – | unused |
| PA13 | AF | up | – | SWDIO |
| PA14 | AF | down | – | SWCLK |
| **PA15** | AN⇄OUT | – | odr=1 | **charlieplex** line 6 |
| PB0 | OUT | up | odr=1 | **LED power switch**, active low (idle high = off) |
| PB1 | OUT | – | odr=0 | output, function unknown (see above) |
| PB2 | AN | – | – | unused |
| **PB3–PB6, PB8** | AN⇄OUT | – | odr=1 | **charlieplex** lines 5, 4, 3, 2 (PB3–PB6) and 1 (PB8); idle state is analog with the latch high, which is why their ODR bits are set |
| PB7 | AN | – | – | unused |
| PB9–PB15 | IN | – | idr=0 | not read by firmware; likely unbonded |
| PF0 | AN | – | – | unused |
| PF1 | IN | – | idr=1 | input, probably charger / USB present |
| **PF2** | IN | **up** | idr=1 | **button**, active low |
| **PF3** | IN | **none** | idr=0 | **draw sensor**, active high |
| PF4 | IN | down | idr=0 | not read |
| PF5–PF15 | IN | – | idr=0 | not read |

Note PF3 has **no** internal pull — the draw sensor drives it externally.

The supply has no divider: Vdd = 4914000 / VREFINT raw, in mV (4914000 = 1200 mV × 4095),
[decomp/src/power.c:197](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/power.c#L197).
The coil sense pins are measured on their own ADC channels against the same reference.

## RGB LEDs — solved

8 daisy-chained addressable LEDs, **bit-banged WS2812 on PA7**, byte order **GRB (WS2812B)**
(checked live, [`live/rgb_grid.jpg`](live/rgb_grid.jpg)). Details in
[`decomp/tools/notes_leds.md`](decomp/tools/notes_leds.md).

### The encoder is NOP-timed, one call per bit

| | addr | shape |
|---|---|---|
| `send_0` (`ws_tx_bit0`) | `0x080030CC` | PA7 HIGH → **3 NOP** → LOW → 6 NOP → `bx lr` ([decomp/src/leds.c:23](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L23)) |
| `send_1` (`ws_tx_bit1`) | `0x080030F0` | PA7 HIGH → **12 NOP** → LOW → 2 NOP → `bx lr` ([decomp/src/leds.c:37](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L37)) |
| `send_bit(v)` | `0x080058B0` | `v ? send_1 : send_0` |
| `send_byte(v)` | `0x080058C4` | 8 bits from a hand-unrolled pattern per constant, sent **MSB-first** as the WS2812 reads them ([decomp/src/leds.c:80](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L80)) |
| `tx_strip()` (`leds_tx_frame`) | `0x0800305C` | 8 LEDs × 3 wire bytes = **24 bits per LED** ([decomp/src/leds.c:104](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L104)) |
| `fill(a,b,val)` | `0x08003040` | fill buffer range |
| `leds_all_off()` | `0x08002EF0` | PB0 low, fill 0, `cpsid i`, tx, `cpsie i` |
| `leds_show(hi,lo)` | `0x08002F18` | two 0–3 bar levels → LEDs 4–7 / 0–3, in palette colour 5 (cyan) |

**Timing at 24 MHz: T0H = 7 cycles ≈ 292 ns, T1H = 16 cycles ≈ 667 ns** (single-cycle IOPORT
stores, 0 flash wait states measured live). WS2812 wants T0H 200–500 ns and T1H 550–850 ns — both
in spec. At 8 MHz or 48 MHz the numbers fall far outside, so the timing independently corroborates
the 24 MHz `ICSCR` reading. The 2026-09 figures (333 / 708 ns) assumed 2-cycle GPIO stores instead of the
single-cycle IOPORT stores.

`cpsid i` / `cpsie i` bracket the transmit, as the protocol requires.

### Bit order: MSB-first patterns on the wire

`send_byte` does not shift its argument for the values the firmware uses. Each constant has its
own unrolled run of `send_0` / `send_1` calls
([decomp/src/leds.c:82](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L82)),
and a WS2812 reads them MSB-first:

| Argument | Wire bits | Wire byte |
|---|---|---|
| `0x00` | `00000000` | `0x00` |
| `0xFF` | `00011011` | `0x1B` (the dimmed "on" level, about 10.6 %) |
| `0xD0` | `00001011` | `0x0B` |
| `0xC0` | `00000011` | `0x03` (never used) |
| `0x48` | `00010010` | `0x12` (never used) |

The 2026-09 pass read these patterns LSB-first, which makes `0xD0`, `0xC0` and `0x48` look like they
round-trip and `0xFF` look like it becomes `0xD8`. Only the generic fallback at `0x08005986`
shifts bit 0 first ([decomp/src/leds.c:95](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L95)),
and the firmware never reaches it: `tx_strip` only passes `0x00`, `0xFF` and `0xD0`.

### Data model — a 3-bit code per LED in RAM, 24 bits per LED on the wire

The transmit loop is `for led in 0..7: for k in 0..2`, reading **one byte per LED** from the buffer.
That byte is a **3-bit colour code (0–7)**; bit k of the code chooses whether wire byte k is `0x1B`
or `0x00` (code 7 is special: `00 1B 0B`), so each LED gets **3 wire bytes = 24 bits**
([decomp/src/leds.c:109](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L109)).

| Code | Wire bytes (G R B) | Colour (checked live) |
|---|---|---|
| 1 | `1B 00 00` | green |
| 2 | `00 1B 00` | red |
| 3 | `1B 1B 00` | yellow |
| 4 | `00 00 1B` | blue |
| 5 | `1B 00 1B` | cyan |
| 6 | `00 1B 1B` | magenta |
| 7 | `00 1B 0B` | pink/violet |

Buffer: **`0x2000014C`, 8 bytes** (one per LED). Bar colour byte: `0x2000015C` (= palette[5]).
Palette at `0x20000157`, read live: `02 04 01 06 03 05 07`.

Live capture showed `05 00 00 00 05 00 00 00` — LEDs 0 and 4 lit in cyan (code 5), a level-bar
display. The `if (led == 4)` branch in the transmit loop is not an LED special case: it runs one
charlieplex scan step in the middle of the frame
([decomp/src/leds.c:121](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L121)).

Chain order (checked live): the top row, left to right, is LEDs 0–3, and the bottom row is LEDs 4–7.

### Host control

`tools/rgb_control.py` writes the buffer over SWD. Verified live: wrote
`07 07 07 07 07 07 07 07`, read back identical, and the pattern **survived 1.5 s
of free-running firmware** — the firmware only rewrites the buffer on LED events
(button / draw), so a host-written pattern persists until the next event. The LEDs
only light while PB0 is low.

**End-to-end proof** (not just a buffer write): wrote the pattern
`01 02 03 04 05 06 07 00`, then single-stepped the firmware's own `tx_strip`
(`0x0800305C`) while sampling GPIOA ODR. PA7 showed **570 high / 6096 low
across 6,666 samples** — the low-heavy duty cycle WS2812 bit-banging produces,
and confirmation the buffer actually drives the wire.

## Other findings

### Two independent LED systems

**1. WS2812 chain on PA7** — 8 addressable LEDs, detailed above. Verified
isolated: while `tx_strip` runs, **only PA7 changes** (GPIOA ODR toggles
`0x8B4A`↔`0x8BCA`, bit 7 only), GPIOB ODR is static, and GPIOA MODER never
changes. No multiplexing on this path apart from the one scan step after LED 4.

**2. Charlieplexed matrix on 9 lines, 68 LEDs** — see the dedicated section below.

**No 7-segment font is used.** The bytes `3f 06 5b 4f 66 6d 7d 07 7f 6f` at `0x08005A8C` are part of
the compressed `.data` initialiser and land in RAM at `0x20000163` (seen live), but no readable
instruction reads them
([decomp/tools/notes_display.md:15](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/tools/notes_display.md#L15)).
The RAM addresses `0x2000016D` and `0x20000177` that the 2026-09 pass took for font tables are the
display state and the battery LED group.

## Corrections to the 2025 analysis

`firmware-reversing/dxw-mn30/static-analysis-dxw-mn30-b-v1.3/` (in the parent py32-board-tools workspace)
is unreliable. Everything below was checked against the bytes.

| Old claim | Reality |
|---|---|
| Load address `0x08001800` | `0x08000000`; 0x1800 of zeros is **SDK protection** |
| All function addresses | Off by **+0x1800** |
| `fcn.080048cc` / `080048f0` = "PA7 toggles" | Those addresses hold **init code reading GPIOA IDR**, no PA7 write at all |
| "identical C, differ by NOPs, 8 calls per bit" | Real primitives are at `0x080030CC` / `0x080030F0`; **one call per bit**, NOP count *is* the encoding |
| 24 bytes at `0x2000014C`, 8 LEDs × 3 bytes GRB | **8 bytes** in RAM, one 3-bit colour code per LED, expanded to 3 GRB wire bytes per LED at transmit time; buffer address happened to be right |
| "GRB format, NOT RGB" | Right about the wire order (GRB, checked live), but there are no GRB triples in RAM |
| Outputs = GPIOB 5/6/8 | Power outputs are **PA1/PA3/PA6**, each with a sense pin; PB5/PB6/PB8 are charlieplex lines |
| "confirmed via multimeter" | Not reproducible; contradicted by disassembly and live MODER |

The old docs' *methodology* section and the r2 command cribsheet are still fine.

## Reproduce

Set `DEV` in each script to the probe's current `/dev/cu.usbmodem*` name first.

```sh
PY=/Users/name/glasgow2/venv/bin/python     # the venv that has pyrsp
$PY tools/dump_flash.py mn30_flash.bin       # reads 64 KB (24 KB of flash + zeros), ~2 min
$PY tools/rgb_control.py 7 0 7 0 7 0 7 0     # write LED codes
$PY tools/rgb_control.py --off
$PY tools/trace_boot.py 400000 t.jsonl 4     # single-step boot trace (kick=4)
$PY tools/infer_insns.py t.jsonl             # infer instructions from reg deltas

arm-none-eabi-objdump -D -b binary -m armv6-m -M force-thumb \
  --adjust-vma=0x08000000 --start-address=0x08001800 mn30_flash.bin
```

`tools/charlieplex.py` only knows the four PA lines of the 2026-09 reading. The 9-line map was made
with `tools/hw/cpsnap.py` and `tools/hw/annotate.py` (see [`live/LIVE_CHECKS.md`](live/LIVE_CHECKS.md)).

## Safety

- **PA1 / PA3 / PA6 are the coil gates, active LOW.** Do not drive them.
- Remove the cartridge before bench work. Cells have no protection circuitry.
- Flash is **not** write-protected (`WRPR=0xFFFF`), and pages 0–2 cannot be
  read back — a botched write to that region is **unrecoverable**, there is no
  backup of the first 6 KB. Do not erase or program pages 0–2.

## Charlieplexed LED matrix — mapped

Separate from the WS2812 chain. **PB8, PB6, PB5, PB4, PB3, PA15, PA11, PA9 and PA8** rotate between
OUT and AN (high-Z) while the firmware runs — the charlieplex signature. The 2026-09 pass saw only
the four PA lines; the decompilation found the five PB lines in the display helpers.

- **9 lines, 68 LEDs** (72 ordered pairs, 4 unused: PA8 → PB8, PB5, PB4, PB3).
- Each scan step drives one cathode low and up to 4 anodes high; 14 steps per frame, one step every
  2nd TIM1 tick (frame 2.8 ms). Anode slot order: [decomp/src/display.c:85](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/display.c#L85).
- Full (anode, cathode) → RAM bit table: [`decomp/tools/notes_display.md`](decomp/tools/notes_display.md).
- Physical position of every LED, measured live with a webcam and weak (pull-up) anode drive:
  [`live/led_map.png`](live/led_map.png), [`live/led_map.json`](live/led_map.json). Groups: coil A arc
  (15), coil B fan (12), coil C fan (12), battery arcs (13), two 8-LED selector blocks.

The 2026-09 partial observation, kept for reference (MODER + ODR sampled on the free-running target):

| state | PA8 | PA9 | PA11 | PA15 |
|---|---|---|---|---|
| v0 | Z | Z | Z | Z |
| v1 | Z | Z | **low** | Z |
| v2 | **high** | **high** | **high** | **low** |
| v3 | Z | **high** | Z | **low** |

Safety check done first: the charlieplex lines have only plain set/clear write sites, with no PWM or
coil-adjacent logic. The coil gates (PA1/PA3/PA6) are a completely separate group. Driving the
matrix is safe.

## Next steps

1. **Identify PB1 and PF1.** PB1 goes high when a draw is seen on the charger and low after 40 idle
   fast ticks; PF1 wakes the chip and gates the intro on Vdd ≥ 3200 mV. Probe the nets with the
   board on and off the charger.
2. **Read the values the hidden code writes** (per-coil target mV `0xFE/0x108/0x112`, battery level
   byte `0xDA`, per-coil values `0x7F6..0x7F8`, blink requests `0x187..0x189`) live in each state.
3. **Raise boot-trace coverage past 30 %** by driving the board into states this boot never entered —
   button held during boot, draw during boot, different charge state. Coverage had plateaued;
   tracing longer will not help.
4. **Run the decompiled build on a board** (flash `decomp/build/app.bin` at `0x08001800` only, see
   [`decomp/README.md`](decomp/README.md)).
5. **Read the flash-size register** to confirm the 24 KB measured from the dump.

## Open questions

- What PB1 and PF1 are wired to.
- Values set only by the hidden region (listed in step 2 above).
- The remaining ~70 % of the SDK-protected region (see `BOOT_TRACE.md`).
- What the stock word `0x4ABC1B00` at `0x08005FF0` is for.

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md | Flash 64 KB, then "probably 24 KB" | 24 KB, measured by the `0xFF` → `0x00` boundary at `0x08006000`; 64 KB was only the read size | `mn30_flash.bin` bytes `0x5A9C..0x5FFF` = `0xFF` (one word at `0x5FF0`), `0x6000..` = `0x00`; [decomp/link.ld:13](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/link.ld#L13) |
| 2026-12-16 | README.md | Probe at `/dev/cu.usbmodem1101` (2026-09) vs `/dev/cu.usbmodem11101` (2026-12) as two facts | One probe; the macOS name depends on the USB port/hub | [tools/dump_flash.py:6](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/tools/dump_flash.py#L6), [tools/hw/weak.py:23](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/tools/hw/weak.py#L23) |
| 2026-12-16 | README.md | IWDG "cannot be frozen through DBGMCU" (DBGMCU inert) | DBGMCU reads 0 without `RCC APBENR1.DBGEN`; with it, `DBG_IWDG_STOP` reads back 1 but the IWDG still runs. Feed from the host | [live/LIVE_CHECKS.md:42](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/live/LIVE_CHECKS.md#L42), [tools/hw/weak.py:39](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/tools/hw/weak.py#L39) |
| 2026-12-16 | README.md | `live/hlt3_grid.jpg` not described | Described as an unlabelled early halt test, not used as evidence | the image; no script in `tools/hw/` writes it |
| 2026-12-16 | README.md | Charlieplex on PA8/PA9/PA11/PA15, 12 LEDs, "not yet mapped" | 9 lines (adds PB3–PB6, PB8), 68 LEDs, mapped live | [decomp/src/display.c:67](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/display.c#L67), `live/led_map.png` |
| 2026-12-16 | README.md | PB0, PB1 unidentified outputs at the `0x080026A4` pool | That pool is the PB3–PB8 display helpers. PB0 = active-low LED power (checked live); PB1 = charger-related output, unknown | [decomp/src/leds.c:146](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L146), [decomp/src/power.c:337](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/power.c#L337) |
| 2026-12-16 | README.md | ADC: channel 12 (VREFINT) only | Channel 12 plus channels 2, 4, 5 (coil senses) | [decomp/src/power.c:196](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/power.c#L196) |
| 2026-12-16 | README.md | PB2–PB8 analog/unused, ODR bits stale | PB3–PB6, PB8 are charlieplex lines (idle analog, latch high); PB2, PB7 unused | [decomp/src/display.c:67](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/display.c#L67) |
| 2026-12-16 | README.md | T0H ≈ 333 ns, T1H ≈ 708 ns | 7 / 16 cycles = 292 / 667 ns | [decomp/src/leds.c:21](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L21), [decomp/src/leds.c:35](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L35) |
| 2026-12-16 | README.md | `send_0` at `0x080030CA` | `0x080030CC` | `MN30_BOARD.md` corrections table, `decomp/src/fw.S` |
| 2026-12-16 | README.md | WS2812 bit order LSB-first, "0xFF → 0xD8" | MSB-first hand-unrolled wire patterns (`0xFF` sends `0x1B`); only an unreachable fallback is LSB-first | [decomp/src/leds.c:82](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L82), [decomp/src/leds.c:95](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L95) |
| 2026-12-16 | README.md | 3 bits per LED on the wire, "not 24" | 3-bit code in RAM, 24 bits per LED on the wire, GRB order | [decomp/src/leds.c:107](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L107), `live/rgb_grid.jpg` |
| 2026-12-16 | README.md | "`led == 4` special case" | One charlieplex scan step during the frame | [decomp/src/leds.c:121](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L121) |
| 2026-12-16 | README.md | 7-segment font in use, tables at `0x2000016D` / `0x20000177` | Font bytes are unused initialised data; `0x16D` = display state, `0x177` = battery LED group | [decomp/tools/notes_display.md:15](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/tools/notes_display.md#L15) |
| 2026-12-16 | README.md | 2025 corrections table: "No GRB triples exist", outputs GPIOB 5/6/8 wrong | Wire order is GRB; PB5/PB6/PB8 are charlieplex lines | `live/LIVE_CHECKS.md`, [decomp/src/display.c:67](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/display.c#L67) |
| 2026-12-16 | README.md | Old next steps / open questions (charlieplex map, PB0, ADC setup, WS2812 colours, `0xFF → 0xD8`) | Answered; replaced with the remaining ones (PB1, PF1, hidden-code values, boot-trace coverage) | `MN30_BOARD.md`, `live/LIVE_CHECKS.md` |
| 2026-12-16 | README.md | Product: unknown | Sold as: unknown | no product name in any note |
| 2026-12-16 | MN30_BOARD.md | Flash "looks like 24 KB" | 24 KB, measured by the `0xFF` → `0x00` boundary | as above |
| 2026-12-16 | BOOT_TRACE.md, live/LIVE_CHECKS.md | DBGMCU inert / DBG_IWDG_STOP reads 1 but does not stop the IWDG, as separate findings | Combined finding in both files | as above |
| 2026-12-16 | decomp/tools/notes_leds.md | "The README's figures of 333 and 708 ns" | Marked as the 2026-09 figures, since corrected | [decomp/src/leds.c:21](https://github.com/power-collective/BOARD-NOTES/blob/main/dxw-mn30/decomp/src/leds.c#L21) |
