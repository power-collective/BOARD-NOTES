# DXW-MN30 B V1.3 — PY32F030 vape controller (three coils, 68-LED charlieplex + 8 WS2812)

A disposable-vape controller on a PY32F030-class MCU whose first 6 KB of flash is SDK read-protected and cannot be read, even by the CPU. The readable region (`0x08001800..0x08005A9B`) was dumped, analysed live on a Black Magic Probe, fully decompiled into rebuildable asm + C (emulator-checked), and the LED layout, timers and palette were checked on the board with a webcam. Current results are in [`MN30_BOARD.md`](MN30_BOARD.md), [`decomp/README.md`](decomp/README.md) and [`live/LIVE_CHECKS.md`](live/LIVE_CHECKS.md); the notes further down are the older 2026-09 record and are superseded in parts.

## At a glance

| | |
|---|---|
| PCB marking | DXW-MN30 B V1.3, date code 20250307 |
| Product | unknown |
| MCU | Puya PY32F030x8/F003x8 class (DEV_ID `0x1000`), Cortex-M0+ r0p1, 24 MHz HSI; flash reported 64 KB but probably 24 KB (zeros from `0x08006000` up), SRAM 2 KB (measured) |
| Protection | No RDP; `FLASH_SDKR = 0x0200`: SDK protection on pages 0–2 (`0x08000000–0x080017FF`, 6 KB). Data reads fault even from the CPU ([`SDK_PROTECTION.md`](SDK_PROTECTION.md)). No write protection (`WRPR = 0xFFFF`) |
| Firmware dump | [`mn30_flash.bin`](mn30_flash.bin), 64 KB, md5 `d36d02a64336d71da78abaf9cd970863`; bit-identical to both 2025 dumps from another rig, backup in [`backups/`](backups/). First 6 KB reads as zeros (protected) |
| Firmware status | Readable region only: rebuildable source in [`decomp/`](decomp/) (92 functions in C, 36 left in asm, byte-identical asm build, every function emulator-verified). Not run on hardware. Protected 6 KB: ~30 % of instructions inferred by single-step tracing ([`BOOT_TRACE.md`](BOOT_TRACE.md)) |
| Key pins | Coil gates PA6 (A) / PA3 (B) / PA1 (C), active low, senses PA5 / PA4 / PA2; WS2812 data PA7; charlieplex PB8 PB6 PB5 PB4 PB3 PA15 PA11 PA9 PA8; PB0 LED power (active low); PF2 button (active low); PF3 draw sensor (active high); PF1 probably charger |
| Bring-up | Black Magic Probe over SWD (`/dev/cu.usbmodem1101` in 2026-09, `/dev/cu.usbmodem11101` in 2026-12). IWDG cannot be frozen through DBGMCU: feed `IWDG_KR = 0xAAAA` from the host while halted or stepping. Use vector catch on reset (reset PC `0x080000D8`). Never erase pages 0–2: there is no copy of them |
| Open questions | What PB1 and PF1 are wired to; values set only by hidden code (per-coil target mV, battery level byte, per-coil values, blink requests); rest of the protected region |

## Documents

- [`README.md`](README.md) — this file; below it, the 2026-09-22 live re-analysis (identity, SDK trap, first pin map, WS2812, corrections to the 2025 analysis), partly superseded
- [`MN30_BOARD.md`](MN30_BOARD.md) — current board description from the decompilation: pinout, timers, behaviour, charlieplex and WS2812, corrections to this README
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
- [`mn30_flash.bin`](mn30_flash.bin), [`backups/mn30_flash_20260922.bin`](backups/mn30_flash_20260922.bin) — the 64 KB dump and its backup (same md5)
- [`boot_trace.jsonl.gz`](boot_trace.jsonl.gz), [`inferred_insns.txt`](inferred_insns.txt) — raw single-step boot trace and per-PC instruction inference
- [`live/led_map.png`](live/led_map.png), [`live/led_map.json`](live/led_map.json) — measured physical position of every charlieplexed LED
- [`live/rgb_grid.jpg`](live/rgb_grid.jpg), [`live/cp_sheet.jpg`](live/cp_sheet.jpg), [`live/static_sets/`](live/static_sets/) — webcam evidence for the live checks; `live/hlt3_grid.jpg` is not described in the notes
- [`tools/`](tools/) — dump, trace, inference, RGB and charlieplex scripts; [`tools/hw/`](tools/hw/) live-check scripts; [`tools/sdkread/`](tools/sdkread/) the protected-region read probe

## Notes

Original README (2026-09-22, title "DXW-MN30 B V1.3 — PY32F030 vape controller"), kept as the record.

> **2026-12: superseded in parts by the full decompilation.** See `MN30_BOARD.md` (pinout, behaviour,
> corrections table) and `decomp/` (rebuildable asm + C, emulator-checked). In short: the charlieplex
> uses **9 pins / 68 LEDs** (adds PB3–PB6, PB8); there is no 7-segment font in use; the WS2812 sends
> **24 bits per LED** MSB-first from a 3-bit colour code (T0H/T1H = 292/667 ns); PB0 looks like the
> WS2812 enable; flash appears to be **24 KB**, not 64 KB. The sections below are kept as the
> original record.

Date code 20250307. Re-analysed 2026-09-22 with a live target on a Black Magic
Probe (`/dev/cu.usbmodem1101`). Supersedes the 2025-12 static-only work in
`../../firmware-reversing/dxw-mn30/` — see **Corrections** below, the old
address map is wrong by a constant +0x1800.

## Identity (live, 2026-09-22)

| | |
|---|---|
| CPUID | `0x410CC601` → Cortex-M0+ r0p1 |
| DBGMCU IDCODE | `0x60001000` → Puya DEV_ID `0x1000` → PY32F030x8/F003x8 |
| UID | `41503458 33333215 00599C51` |
| Flash | 64 KB @ `0x08000000` (superseded: probably 24 KB, see [`MN30_BOARD.md`](MN30_BOARD.md)) |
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
  unreadable region. A vector-table scan over the whole 64 KB finds nothing.
- The first readable byte is at file offset **0x1800**, which is *mid-function*,
  not a load address.

The 2025 analysis interpreted the 6 KB of zeros as "code starts at 0x1800" and
loaded the image at `-m 0x08001800`, **shifting every address by +0x1800**.
Per the `sky-v1.4` note: on Puya parts check `FLASH_SDKR`, not `OPTR` RDP.

## Dump

`mn30_flash.bin`, md5 `d36d02a64336d71da78abaf9cd970863`, 64 KB.
**Bit-identical to both 2025 dumps** taken on a different rig months earlier —
reads are deterministic; the zeros are protection, not a flaky read.
Backup in `backups/`. Offsets `0x0000`–`0x17FF` are zeros (unreadable),
`0x1800`–`0xFFFF` is real content.

## Pin map (live MODER/PUPDR/IDR + disassembly)

### Three power outputs, each with a paired sense input

Identical code shape for all three: drive output LOW → `delay(35)` → sample the
sense pin → drive output HIGH. A presence / open-load check.

| Output | Sense | Drive site |
|---|---|---|
| **PA1** | PA2 (IDR bit 2) | `0x08002A78` |
| **PA3** | PA4 (IDR bit 4) | `0x08002934` |
| **PA6** | PA5 (IDR bit 5) | `0x08002BBC` |

Live: PA1/PA3/PA6 = OUT, pull-up. **Measured idle HIGH across 6 samples of
free-running firmware**, and the drive sequence pulses them LOW → **active LOW**.
PA2/PA4/PA5 = IN, no pull, all reading 1 at idle.

⚠ **These are the coil gates. Do not drive them during bench work, and keep
the cartridge out.**

### Other pins

| Pin | Role | Evidence |
|---|---|---|
| **PA7** | **WS2812 data out** (8 addressable LEDs) | OUT/no-pull/ODR=0; only 4 BSRR/BRR sites, all the bit-bang pair |
| **PA8, PA9, PA11, PA15** | **charlieplexed LED matrix** | MODER rotates these 4 between OUT and AN/high-Z at runtime; 2–4 write sites each (superseded: 9 pins incl. PB3–PB6, PB8, see [`MN30_BOARD.md`](MN30_BOARD.md)) |
| PA13 / PA14 | SWDIO / SWCLK | live MODER = AF |
| **PF2** | **button**, active-low | IN + **pull-up**, IDR=1 idle; 9 read sites in one debounce routine `0x080024BE`–`0x08002582` |
| **PF3** | **draw sensor (mic)**, active-high | IN, **no pull** (driven externally), IDR=0 idle; 3 sites with saturating 0–250 counters |
| PF1 | third input, unidentified | no pull, IDR=1; 3 read sites, polled in main loop |
| PB0, PB1 | outputs, unidentified | GPIOB literal pool `0x080026A4`+ (superseded: PB0 = LED power switch, see [`live/LIVE_CHECKS.md`](live/LIVE_CHECKS.md)) |
| ADC | **channel 12 only = VREFINT** | live `CHSELR = 0x1000` (superseded: also ch 2/4/5 coil senses, see [`MN30_BOARD.md`](MN30_BOARD.md)) |

### Complete GPIO enumeration (live MODER/PUPDR/IDR/ODR, 2026-09-22)

Captured at a settled steady state, not at the reset vector. Raw registers:
`GPIOA MODER=0xEBFF5047 PUPDR=0x24001044 IDR=0x407E ODR=0x8B4A`,
`GPIOB MODER=0x0003FFF5 ODR=0x0179`, `GPIOF MODER=0x00000003 PUPDR=0x00000210`.

| Pin | Mode | Pull | IDR/ODR | Identified as |
|---|---|---|---|---|
| PA0 | AN | – | – | unused |
| **PA1** | OUT | up | odr=1 | **coil gate**, active low, sense PA2 |
| PA2 | IN | – | idr=1 | sense for PA1 |
| **PA3** | OUT | up | odr=1 | **coil gate**, active low, sense PA4 |
| PA4 | IN | – | idr=1 | sense for PA3 |
| PA5 | IN | – | idr=1 | sense for PA6 |
| **PA6** | OUT | up | odr=1 | **coil gate**, active low, sense PA5 |
| **PA7** | OUT | – | odr=0 | **WS2812 data** (8 LEDs) |
| **PA8** | AN⇄OUT | – | odr=1 | **charlieplex** |
| **PA9** | AN⇄OUT | – | odr=1 | **charlieplex** |
| PA10 | AN | – | – | unused |
| **PA11** | AN⇄OUT | – | odr=1 | **charlieplex** |
| PA12 | AN | – | – | unused |
| PA13 | AF | up | – | SWDIO |
| PA14 | AF | down | – | SWCLK |
| **PA15** | AN⇄OUT | – | odr=1 | **charlieplex** |
| PB0 | OUT | up | odr=1 | **unidentified output** |
| PB1 | OUT | – | odr=0 | **unidentified output** |
| PB2–PB8 | AN | – | odr set on 3,4,5,6,8 | analog/unused; ODR bits are stale leftovers (superseded: PB3–PB6, PB8 are charlieplex lines) |
| PB9–PB15 | IN | – | idr=0 | not read by firmware; likely unbonded |
| PF0 | AN | – | – | unused |
| PF1 | IN | – | idr=1 | **unidentified input**, 3 read sites |
| **PF2** | IN | **up** | idr=1 | **button**, active low |
| **PF3** | IN | **none** | idr=0 | **draw sensor**, active high |
| PF4 | IN | down | idr=0 | not read |
| PF5–PF15 | IN | – | idr=0 | not read |

Note PF3 has **no** internal pull — the draw sensor drives it externally.

Only VREFINT is sampled → battery voltage is derived by **ratio** against the
known 1.2 V reference, the standard trick on a board with no divider.

## RGB LEDs — solved

8 daisy-chained addressable LEDs, **bit-banged WS2812 on PA7**.

### The encoder is NOP-timed, one call per bit

| | addr | shape |
|---|---|---|
| `send_0` | `0x080030CA` | PA7 HIGH → **3 NOP** → LOW → 6 NOP → `bx lr` |
| `send_1` | `0x080030F0` | PA7 HIGH → **12 NOP** → LOW → 2 NOP → `bx lr` |
| `send_bit(v)` | `0x080058B0` | `v ? send_1 : send_0` |
| `send_byte(v)` | `0x080058C4` | 8 bits, **LSB-first** |
| `tx_strip()` | `0x0800305C` | 8 LEDs × 3 bits, from buffer |
| `fill(a,b,val)` | `0x08003040` | fill buffer range |
| `leds_all_off()` | `0x08002EF0` | fill 0, `cpsid i`, tx, `cpsie i` |
| `leds_show(hi,lo)` | `0x08002F18` | two 0–3 bar levels → LEDs 4–7 / 0–3 |

**Timing check at 24 MHz: T0H ≈ 333 ns, T1H ≈ 708 ns.** (superseded: 292 / 667 ns, see [`MN30_BOARD.md`](MN30_BOARD.md)) WS2812 wants T0H
200–500 ns and T1H 550–850 ns — both in spec. At 8 MHz or 48 MHz the numbers
fall far outside, so the timing independently corroborates the 24 MHz `ICSCR`
reading.

`cpsid i` / `cpsie i` bracket the transmit, as the protocol requires.

### Bit order is LSB-first — proven twice

(superseded: wire bytes are MSB-first patterns; only an unreachable fallback is LSB-first, see [`MN30_BOARD.md`](MN30_BOARD.md))

1. **Constant matching.** The fixed-pattern cases emit call sequences that equal
   the constant only when read LSB-first: `0xD0`, `0xC0`, `0x48` all match
   exactly (and `0x00` trivially).
2. **The generic fallback** at `0x08005986` shifts **bit 0 first**
   (`lsls r3,#31` isolates bit 0), then bit 1, bit 2 … — independent of the
   constants.

`0xFF` is the one case that does *not* round-trip: it emits `0b00011011` =
`0xD8`, not `0xFF`. This is deliberate, not an analysis error — the
"full brightness" level is a hand-tuned pattern, consistent with the other
constants being brightness levels rather than literal colour bytes.

### Data model — 3 bits per LED, not 24

(superseded: 3-bit code in RAM, 24 bits per LED on the wire, see [`MN30_BOARD.md`](MN30_BOARD.md))

This is the part the old doc got wrong. The transmit loop is
`for led in 0..7: for bit in 0..2`, reading **one byte per LED** and sending
**3 bits**, so each LED carries a **3-bit colour code (0–7)**, not a GRB triple.
The byte→pattern expansion happens in `send_byte`, where the constants
`0x00 / 0x48 / 0xC0 / 0xD0 / 0xFF` act as brightness/colour levels.

Buffer: **`0x2000014C`, 8 bytes** (one per LED).
Colour source byte: `0x2000015C`.

Live capture showed `05 00 00 00 05 00 00 00` — LEDs 0 and 4 lit with code 5,
matching the `if (led == 4) → 0x080032CC` special case in the transmit loop.

### Host control

`tools/rgb_control.py` writes the buffer over SWD. Verified live: wrote
`07 07 07 07 07 07 07 07`, read back identical, and the pattern **survived 1.5 s
of free-running firmware** — the firmware only rewrites the buffer on LED events
(button / draw), so a host-written pattern persists until the next event.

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
changes. No multiplexing on this path.

**2. Charlieplexed matrix on PA8/PA9/PA11/PA15** — see the dedicated section
below.

**7-segment font** (superseded: the bytes are unused initialised data, see [`MN30_BOARD.md`](MN30_BOARD.md)): `3f 06 5b 4f 66 6d 7d 07 7f 6f` (digits 0–9) lives in
readable flash at **`0x08005A8C`** and is copied to RAM at `0x20000163`. Table
bases at `0x2000016D` and `0x20000177` are referenced from 8 and 7 call sites
respectively — the display state machine.

## Corrections to the 2025 analysis

`../../firmware-reversing/dxw-mn30/static-analysis-dxw-mn30-b-v1.3/`
is unreliable. Everything below was checked against the bytes.

| Old claim | Reality |
|---|---|
| Load address `0x08001800` | `0x08000000`; 0x1800 of zeros is **SDK protection** |
| All function addresses | Off by **+0x1800** |
| `fcn.080048cc` / `080048f0` = "PA7 toggles" | Those addresses hold **init code reading GPIOA IDR**, no PA7 write at all |
| "identical C, differ by NOPs, 8 calls per bit" | Real primitives are at `0x080030CA` / `0x080030F0`; **one call per bit**, NOP count *is* the encoding |
| 24 bytes at `0x2000014C`, 8 LEDs × 3 bytes GRB | **8 bytes**, 8 LEDs × **3-bit code**; buffer address happened to be right |
| "GRB format, NOT RGB" | No GRB triples exist in this design |
| Outputs = GPIOB 5/6/8 | Power outputs are **PA1/PA3/PA6**, each with a sense pin |
| "confirmed via multimeter" | Not reproducible; contradicted by disassembly and live MODER |

The old docs' *methodology* section and the r2 command cribsheet are still fine.

## Reproduce

```sh
PY=/Users/name/glasgow2/venv/bin/python     # the venv that has pyrsp
$PY tools/dump_flash.py mn30_flash.bin       # 64 KB, ~2 min
$PY tools/rgb_control.py 7 0 7 0 7 0 7 0     # write LED codes
$PY tools/rgb_control.py --off
$PY tools/charlieplex.py 0.5                 # sweep the 12 matrix pairs (needs an observer)
$PY tools/trace_boot.py 400000 t.jsonl 4     # single-step boot trace (kick=4)
$PY tools/infer_insns.py t.jsonl             # infer instructions from reg deltas

arm-none-eabi-objdump -D -b binary -m armv6-m -M force-thumb \
  --adjust-vma=0x08000000 --start-address=0x08001800 mn30_flash.bin
```

## Safety

- **PA1 / PA3 / PA6 are the coil gates, active LOW.** Do not drive them.
- Remove the cartridge before bench work. Cells have no protection circuitry.
- Flash is **not** write-protected (`WRPR=0xFFFF`), and pages 0–2 cannot be
  read back — a botched write to that region is **unrecoverable**, there is no
  backup of the first 6 KB. Do not erase or program pages 0–2.

## Charlieplexed LED matrix — identified, not yet mapped

(superseded: 9 pins / 68 LEDs, mapped live in [`live/led_map.png`](live/led_map.png), see [`live/LIVE_CHECKS.md`](live/LIVE_CHECKS.md))

Separate from the WS2812 chain. **PA8, PA9, PA11, PA15** rotate between OUT and
AN (high-Z) while the firmware runs — the defining charlieplex signature.

Observed states (MODER + ODR sampled live on the free-running target):

| state | PA8 | PA9 | PA11 | PA15 |
|---|---|---|---|---|
| v0 | Z | Z | Z | Z |
| v1 | Z | Z | **low** | Z |
| v2 | **high** | **high** | **high** | **low** |
| v3 | Z | **high** | Z | **low** |

v3 is a single LED lit on the PA9→PA15 pair. 4 pins charlieplexed address
**n(n−1) = 12 LEDs**.

Helper `0x080027FC` performs the mode switch (clears the top MODER bits, ORs in
a new mode) and is called before each PA15 drive at `0x0800281C` / `0x0800282E`.

`tools/charlieplex.py` sweeps all 12 ordered pin pairs, driving one high, one
low and tri-stating the rest, restoring MODER/ODR on exit. **It has not been
run** — see below.

### Why it stopped here

Mapping pair → physical LED needs **visual loop-closing**: something must
observe which LED lights for each pair. Without a camera or a person watching,
the sweep only prints pin pairs and proves nothing. The tool is ready for
whenever that harness exists.

Safety check done first: PA8/9/11/15 have only 2–4 write sites each, all plain
set/clear pairs, with no PWM or coil-adjacent logic. The coil gates (PA1/PA3/PA6,
10 sites each) are a completely separate group. Driving the matrix is safe.

## Next steps

(superseded in parts: steps 1, 2 (PB0), 4 (resolution and sample time) and 6 are answered in [`MN30_BOARD.md`](MN30_BOARD.md) and [`live/LIVE_CHECKS.md`](live/LIVE_CHECKS.md))

**1. Map the charlieplex matrix (needs a camera/observer).**
Run `tools/charlieplex.py 0.5` and record which LED lights per pair. 12 pairs,
~6 s per full sweep. Produces the complete matrix map.

**2. Identify PB0 and PB1.** Two confirmed outputs with no known function.
`probe_routing.py`-style pull-toggle testing (from the XD0011 tools) would say
whether they are bare pads or tied to a net.

**3. Identify PF1.** A third input, read at 3 sites in the main loop. Candidates:
charger status, USB-attach detect, or a second switch position.

**4. Decode the ADC configuration.** We know *what* it samples (`CHSELR=0x1000`
= channel 12 = VREFINT, so battery by ratio) but not sample time/resolution/
trigger — `0x08004700` is a struct-based HAL init writing a RAM config block,
so the settings are in that struct, not in immediate register writes.

**5. Raise boot-trace coverage past 30%** by driving the board into states this
boot never entered — button held during boot, draw during boot, different
charge state. Coverage had plateaued; tracing longer will not help.

**6. Find the charlieplex frame driver.** The 7-segment font at `0x08005A8C`
(copied to RAM `0x20000163`) and the tables at `0x2000016D` / `0x20000177`
(8 and 7 referencing call sites) are the display state machine — worth tracing
to learn the frame format and refresh rate.

## Open questions

(superseded: see the open questions in [`MN30_BOARD.md`](MN30_BOARD.md); the charlieplex map, PB0, ADC setup and WS2812 colours are answered)

- Which physical LED each of the 12 charlieplex pairs drives (blocked on visual).
- What PB0 / PB1 drive.
- What PF1 senses.
- ADC sample time / resolution / trigger source.
- The meaning of the 8 WS2812 colour codes (0–7) — needs a scope on PA7 or a
  visual check.
- Whether `0xFF` → `0xD8` in the WS2812 encoder is intentional gamma or a bug.
- The remaining ~70% of the SDK-protected region (see `BOOT_TRACE.md`).
