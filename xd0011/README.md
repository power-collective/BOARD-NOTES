# XD0011_NTMB_V1.2 — N32G031 vape controller with TFT and 4 MB SPI NOR

A Nations N32G031 vape controller board with a TFT display and an external SPI NOR holding the display assets and a usage record. Two physical modules were dumped (internal flash and the full 4 MB SPI NOR) and GPIO-snapshotted on 2026-09-21; the pin map was verified live against winner10920's published XD0011 document, and the usage record was located by diffing the two modules. Results: pin map and register diff below, SPI NOR in [`EXT_FLASH_NOTES.md`](EXT_FLASH_NOTES.md) and [`OFFSET_MAP.md`](OFFSET_MAP.md), counter in [`COUNTER_NOTES.md`](COUNTER_NOTES.md).

## At a glance

| | |
|---|---|
| PCB marking | XD0011_NTMB_V1.2 (date code unknown) |
| Sold as | RAZ / KRAZE, exact model unknown (documented as variant XD0011 in winner10920's RAZ-RE repo for RAZ/KRAZE disposables; the archived pinout names no product) |
| MCU | Nations N32G031 (QFN32), Cortex-M0 r0p0, 48 MHz (HSI 8 MHz × 6 PLL), 64 KB flash / 8 KB SRAM |
| Protection | RDP off (`FLASH_OBR = 0x03fffffc`), no write protection (`FLASH_WRP = 0x0000ffff`) |
| Firmware dump | Module #1: [`xd0011_flash.bin`](xd0011_flash.bin) md5 `bffb2feb83ebc26e26c2f6915e90c67c`; SPI NOR [`ext_spiflash.bin`](ext_spiflash.bin) md5 `2c3e59a8672279faa78c9dac4eb71def`. Module #2: [`xd0011_b2_flash.bin`](xd0011_b2_flash.bin) md5 `40f6baae1b5ff0b7e33158db0e428a58` (dumped twice in separate sessions, bit-identical); SPI NOR [`ext_spiflash_b2.bin`](ext_spiflash_b2.bin) md5 `12a33491b1504691890eaf5f69e0577c`. Copies in [`backups/`](backups/) (same md5s). The two modules run different firmware builds |
| Firmware status | Static notes only (no decompilation). SPI NOR: structural offset map, big-endian RGB565 sprites, no per-asset index found |
| Key pins | Heater gates PA5, PB4 (open-drain), PB8 (TIM8_CH1 PWM); MIC PA3; button PA7; TV1/TV2 sense PA1/PA2; backlight PA6; SPI NOR on SPI2 PA8–PA11; display SPI1 PB3/PB5 + PA15/PB6/PB7; charger PB0 ISET / PB1 CHRG (part LP4068 or LP4086, see open questions); PA0 free, PA12 tied to a net |
| Bring-up | Black Magic Probe (`/dev/cu.usbmodem1101` here; the macOS name depends on the USB port and hub, so check `ls /dev/cu.usbmodem*`). SWD drops out a second or two after boot: wake the board (puff or charger) with a retry loop running. Probably the same cause as on the sibling XD0007 board, where the firmware enters STOP after ~5.5 s idle with PA13/PA14 parked as floating inputs ([raz-xd0007/XD0007_BOARD.md:46](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/XD0007_BOARD.md#L46)); not verified on this board's firmware. Enable the FLITF clock before reading the info page. Snapshot GPIO only after the firmware has settled (`tools/gpio_settled.py`). Keep shellcode RAM below the stack (SP `0x200019b8`) |
| Open questions | Unit of the usage counter (a little-endian duration accumulator, [COUNTER_NOTES.md:79](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/COUNTER_NOTES.md#L79); the unit is not confirmed); the `+8` accumulator; per-asset offsets in the SPI NOR; what PA12 is tied to; exact Puya flash part (`85 60 16`); event log not located; charger part: the archived XD0011 pinout says **LP4086**, while the RAZ-RE hardware list by the same author and the XD0007 notes say **LP4068**, so LP4086 is probably a digit swap, but no photo of this board's charger marking is on file; whether the SWD drop-out is the XD0007-style idle STOP |

## Documents

- [`README.md`](README.md) — this file; below it, identity, two-module comparison, pin map, register diff against the reference, routing test, `vapeusb` relevance
- [`EXT_FLASH_NOTES.md`](EXT_FLASH_NOTES.md) — the external SPI NOR: 4 MB Puya part (not the documented 1 MB), layout, counter location, dump tooling and bugs
- [`OFFSET_MAP.md`](OFFSET_MAP.md) — structural map of the SPI NOR, RGB565 big-endian pixel format, dynamic sprite geometry
- [`COUNTER_NOTES.md`](COUNTER_NOTES.md) — usage record at `0x3FF000` found by two-module diff; little-endian; accumulates a duration, not puffs
- [`MULTI_BOARD_NOTES.md`](MULTI_BOARD_NOTES.md) — what comparing modules buys: pin maps identical, dumps deterministic, diff rather than vote
- [`REFERENCE_winner10920.md`](REFERENCE_winner10920.md) — archived copy of winner10920's XD0011_NTMB_V1.2 pinout and register document (RAZ-RE)
- [`xd0011_flash.bin`](xd0011_flash.bin), [`xd0011_b2_flash.bin`](xd0011_b2_flash.bin) — internal flash of modules #1 and #2
- [`ext_spiflash.bin`](ext_spiflash.bin), [`ext_spiflash_b2.bin`](ext_spiflash_b2.bin) — 4 MB SPI NOR of modules #1 and #2
- [`snapshot_b1.json`](snapshot_b1.json), [`snapshot_b2.json`](snapshot_b2.json) — settled GPIO register snapshots of the two modules
- [`snapshot_live_1.json`](snapshot_live_1.json) — output of `tools/gpio_snapshot.py`; its GPIOB `PMODE` reads all-ones (reset default), so it is not a settled pin map
- [`backups/`](backups/) — copies of all four dumps
- [`tools/`](tools/) — identify, dump, GPIO snapshot, routing probe, diff and asset-render scripts; [`tools/spiflash/`](tools/spiflash/) the on-target SPI NOR reader for N32G031

## Notes

Live-verified against the community documentation published by winner10920 in the
[RAZ-RE repo](https://github.com/winner10920/RAZ-RE/blob/170225c9ceacc51f3e1241022c650e44552bbf55/Variants/XD0011/XD0011_NTMB_V1.2.md)
(archived here as `REFERENCE_winner10920.md`).

Dumped and snapshotted **2026-09-21** via Black Magic Probe on `/dev/cu.usbmodem1101`.

## TL;DR

**The reference document is accurate.** Every structural GPIO register — `PMODE`,
`POTYPE`, `SR`, `AFL`, `AFH` — matches bit-for-bit across all four ports. The only
differences are in state registers (`PID`, `POD`, `PUPD`, `DS`), and every one is
explained by the two snapshots being taken at different points in the firmware's run.

## Identity (live)

| Field | Value |
|---|---|
| MCU | **Nations N32G031**, Cortex-M0 r0p0 |
| CPUID | `0x410CC200` |
| DBGMCU_ID | `0x2F140311` |
| UID | `30110636 30303439 7a390f36` |
| UCID | `33110636 39304311 36303034 7a390f30` |
| Flash / SRAM | 64 KB / 8 KB |
| Readout protection | **OFF** — `FLASH_OBR = 0x03fffffc`, freely dumpable |
| Write protection | `FLASH_WRP = 0x0000ffff` (none) |

> **Same physical board** as the one used for the `vapeusb` R1/R2/R3 measurements —
> identical UID. The earlier `n32g031-tools/` notes (2026-07-08) describe a *different*
> board with a different UID.

### Firmware

| Item | Value |
|---|---|
| Dump | `xd0011_flash.bin`, 64 KB |
| md5 | `bffb2feb83ebc26e26c2f6915e90c67c` |
| Populated | 37 211 bytes (56.8 %), last non-`FF` at `0x93b3` |
| SP | `0x200019b8` |
| Reset | `0x080000d9` |
| NMI | `0x08003b8d` |
| HardFault | `0x08002f4d` |

**Distinct from both existing RAZ images** in `n32g031-tools/` (in the parent py32-board-tools workspace; both are in this repo as [`../raz-xd0007/`](../raz-xd0007/) `rz_a.bin` and the repaired `rz_w.bin`):
`stock_firmware.bin` is `876b3559…`, `stock_firmware_v2.bin` is `d8da185b…`.
Backup in `backups/`.

### Clock tree (live)

`RCC_CFG = 0x20034502` → `SCLKSW=2` (PLL), `PLLSRC=0` (HSI), `PLLMULFCT=3` (×6),
`AHBPRES=0` → **8 MHz HSI × 6 = 48 MHz**. `HSITRIM = 15`.
`FLASH_AC = 0x32` (prefetch on, 2 wait states — required above 36 MHz).

## Two modules compared — pin maps identical, assets identical

| | Module #1 | Module #2 |
|---|---|---|
| UID | `30110636 30303439 7a390f36` | `31110636 38323730 7c520d33` |
| Internal fw md5 | `bffb2feb83ebc26e26c2f6915e90c67c` | `40f6baae1b5ff0b7e33158db0e428a58` |
| Initial SP | `0x200019b8` | `0x200019d0` |
| SPI NOR md5 | `2c3e59a8672279faa78c9dac4eb71def` | `12a33491b1504691890eaf5f69e0577c` |

- **Pin maps are identical.** Every structural GPIO register — `PMODE`, `POTYPE`, `SR`,
  `AFL`, `AFH` on all four ports — matches between both modules *and* the published
  reference. Safe to treat the pin map as fixed for this board type.
- **The 3.3 MB asset region is byte-identical**, despite the two running *different
  firmware builds*. Asset set and firmware revision are versioned independently.
- Only **2 bytes in 4 MB** differ: the usage counter. See `COUNTER_NOTES.md`.

> ⚠ **Snapshot the GPIO only once the firmware has settled.** Halting early catches reset
> defaults (`PMODE` all-ones), which is not the pin map — an early module-#2 snapshot at
> PC `0x080000d8` produced a page of meaningless "differences". `tools/gpio_settled.py`
> resumes until `GPIOA_PMODE == 0x69a9293c` before sampling. The two residual `PUPD`
> differences on module #1 are pins that get pull-downs enabled later in boot, not a
> hardware difference.

## External SPI NOR — 4 MB, not the documented 1 MB

Full dump in `ext_spiflash.bin` (md5 `2c3e59a8672279faa78c9dac4eb71def`), analysis in
**`EXT_FLASH_NOTES.md`**. Headlines:

- **JEDEC `85 60 16` = a Puya 4 MB part** (exact part number not identified), not the GT25Q80A (1 MB) the reference lists,
  nor the GD25Q80 (1 MB) on the other RAZ board. Verified by address-wrap test, not just
  the ID byte.
- Display assets occupy `0x000000`–`0x344FFF`; the rest is erased.
- **The usage record moved.** Not at `0xF8000` as the RAZ notes describe, but at
  `0x3FF000` (last 4 KB sector), and **little-endian** rather than big-endian (read and write
  paths in the firmware, [COUNTER_NOTES.md:45](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/COUNTER_NOTES.md#L45)): `35 99 05 00 BB` = 366 901 with the documented `0xBB` validity
  tag. It is **not a puff count**: each event adds a variable 16-bit amount, so it accumulates a
  duration, probably coil-on time; the unit is not confirmed ([COUNTER_NOTES.md:79](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/COUNTER_NOTES.md#L79)).

## Pin map (from the reference, structurally confirmed live)

| Pin | Function | Live mode | Notes |
|---|---|---|---|
| PA0 | NC? → **confirmed unrouted** | IN, **PD** | **high-Z, follows internal pull — the one genuinely free GPIOA pin** |
| PA1 | TV1 voltage sense | ANALOG | ADC_IN1 |
| PA2 | TV2 voltage sense | ANALOG | ADC_IN2 |
| PA3 | MIC | IN, **PD** | ref says no-pull; draw sensor |
| PA4 | not connected | OUT, PU | |
| PA5 | **COIL TV2** | AF3 | ⚠ heater gate |
| PA6 | BACKLIGHT | AF2 | TIM3_CH1 |
| PA7 | BUTTON | IN, PU, reads 1 | |
| PA8 | flash CS | OUT | 4 MB Puya SPI NOR, JEDEC `85 60 16` (the reference lists a GT25Q80A; see [`EXT_FLASH_NOTES.md`](EXT_FLASH_NOTES.md)) |
| PA9 | flash CLK | AF0 | SPI2 |
| PA10 | flash DO | AF0 | SPI2 |
| PA11 | flash DI | AF0 | SPI2 |
| PA12 | (unassigned) → **tied to a net** | OUT, reads 1 | **NOT free — ignores internal pulls. Differs from the other RAZ board.** |
| PA13 | SWDIO | AF0, PU | debug |
| PA14 | SWCLK | AF0, PD | debug |
| PA15 | DISP CS | OUT | |
| PB0 | charger ISET | OUT, **PU** | charge-current program; reference says LP4086, probably LP4068 (open) |
| PB1 | charger CHRG | IN, PU | charge status, active low |
| PB2 | R2? | IN, PU | |
| PB3 | DISP SCLK | AF0 | SPI1 |
| PB4 | **COIL TV1** | OUT, **open-drain** | ⚠ heater gate |
| PB5 | DISP MOSI | AF0 | SPI1 |
| PB6 | DISP RST | OUT | |
| PB7 | DISP RS | OUT | |
| PB8 | COIL TV1? | AF5 | ⚠ TIM8_CH1 — the actual PWM heater gate |
| PB9–PB15 | — | ANALOG | not bonded on QFN32 |
| PC13 | — | ANALOG | |
| PC14/PC15 | OSC32 | IN, PU | reads high |
| PF0/PF1/PF2/PF6/PF7 | — | ANALOG | |

## Register diff vs the reference

### Exact matches (all four ports)

`PMODE`, `POTYPE`, `SR`, `PBSC`, `PLOCK`, `AFL`, `AFH`, `PBC` — **bit-for-bit identical**.
GPIOC and GPIOF match on *every* register including state.

That is the meaningful result: pin direction, alternate-function selection, output type
and slew-rate are the board's actual wiring, and they agree completely.

### Differences, all state-related

| Port | Reg | Pin | Ref → Live | Reading |
|---|---|---|---|---|
| A | PUPD | PA0 (NC?) | none → **PD** | firmware enables a pull-down later in boot |
| A | PUPD | PA3 (MIC) | none → **PD** | same; sensible for a draw sensor input |
| A | PID | PA8 (flash CS) | 1 → 0 | **CS asserted — a flash transfer is in progress** |
| A | PID | PA10 (flash DO) | 0 → 1 | data line active, consistent with the above |
| A | PID | PA15 (DISP CS) | 1 → 0 | display CS asserted |
| A | PID | PA14 (SWCLK) | 0 → 1 | our probe is driving it |
| A | POD | PA6 (BACKLIGHT) | 0 → 1 | backlight output state differs |
| A | POD | PA8/PA15 | 1 → 0 | matches the CS assertions above |
| A | DS | PA0, PA3 | swapped | drive-strength set alongside the pull changes |
| B | PUPD | PB0 (ISET) | none → **PU** | charge-current program pulled up |
| B | PID | PB1 (CHRG) | 0 → 1 | **not charging** (active-low) vs charging in the ref |
| B | PID | PB5 (DISP MOSI) | 0 → 1 | data line mid-transfer |
| B | POD | PB3 (DISP SCLK) | 1 → 0 | clock caught in the other phase |
| B | DS | PB9–PB15 | 0 → 1 | unbonded pins; drive strength on pins that do not exist |

**Interpretation:** the reference snapshot was taken with the device idle and charging; this
one was caught mid-SPI-transfer with the charger disconnected. Nothing here contradicts the
reference — the differences are exactly the registers you would expect to move.

The PB9–PB15 drive-strength difference is meaningless: those pins are not bonded on QFN32.

### AFIO / EXTI

The reference records `AFIO_EXTI_CFG1 = 0x00000010`, i.e. `EXTI1_CFG = 1` → **PB1**
(the charge-status line) is the configured external interrupt source.

## Routing test (live, 2026-09-21) — reverses an earlier assumption

Method from `n32g031-tools/docs/PINMAP.md` (in the parent py32-board-tools workspace): set the pin to input, toggle the internal
pull, watch `PID`. A bare pad follows the pull; a pin tied to a net ignores it.

| Pin | Doc says | PU→ | PD→ | Verdict |
|---|---|---|---|---|
| **PA12** | "(unassigned)" | 0 | 0 | **STUCK — tied to a net. NOT free.** |
| **PA0** | "NC?" | 1 | 0 | **FOLLOWS PULL — high-Z, genuinely free** |
| PA1 (control) | TV1 sense, routed | 0 | 0 | stuck, as expected — validates the method |

**Both results are the opposite of what was assumed.** On the *other* RAZ board
(`PINMAP.md`, probed 2026-07-15) PA12 was a bare unbonded pad and was the pin the `vapeusb`
plan built on. **On this board PA12 is connected to something**, and PA0 — which the
reference document marks with an uncertain "NC?" — is the free one.

This resolves the reference's question mark: **PA0 is genuinely not connected on
XD0011_NTMB_V1.2.** Worth feeding back upstream.

## Relevance to `vapeusb`

- **The free-pin situation is per-board-revision, not per-MCU.** `vapeusb`'s pin plan
  named PA12 as the one free GPIOA pin based on the other RAZ board; that does not hold
  here. Any board-specific pin assignment must be re-probed, not inherited.
- On *this* board the free GPIOA pin is **PA0**, which is EXTI-capable and could serve as
  D+ — but there is still **no second free GPIOA pin**, so the same-port constraint for
  D+/D- again forces the SWD-pin variant rather than bridged pins. The conclusion is
  unchanged; only the reasoning behind it moves.
- What PA12 is tied to here is **unknown** — the reference lists no function for it. Worth
  tracing, since a documented-as-unassigned pin that is actually connected may be an
  unpopulated option, a test point, or a second board variant's feature.
- The CC pull-down question is **not answered by this document** — it covers the MCU
  pinout, not the USB-C connector wiring. Still needs a resistance measurement.

## Reproducing

```
venv/bin/python tools/identify.py         # identity, vectors, clock tree
venv/bin/python tools/dump_flash.py out.bin           # internal 64KB
venv/bin/python tools/gpio_settled.py out.json   # GPIO once firmware has settled (preferred)
venv/bin/python tools/gpio_snapshot.py    # live GPIO + diff vs reference
venv/bin/python tools/diff_dumps.py A.bin B.bin  # two-module comparison
venv/bin/python tools/probe_routing.py    # is a pin routed, or a bare pad?
venv/bin/python tools/dump_spiflash.py out.bin --size 0x400000 [--resume]
```

### Gotchas

- **SWD drops out a second or two after boot.** Connecting needs the board woken
  (puff sensor or charger) and a retry loop running to catch the window. It went back to
  sleep between the flash dump and the GPIO snapshot and had to be woken again. On the
  sibling XD0007 board the same symptom is the firmware's idle STOP sleep, which parks
  PA13/PA14 as floating inputs ([raz-xd0007/XD0007_BOARD.md:46](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/XD0007_BOARD.md#L46)); probably the same here, not verified.
  On XD0007 keeping the charger plugged in keeps it awake.
- `dump_flash.py` reconnects per 4 KB segment for this reason.
- The info page (UID/DBGMCU at `0x1FFFFxxx`) reads zeros unless the FLITF clock is enabled
  first — `identify.py` does this.

## Safety

⚠ **PA5, PB4 and PB8 are heater gates.** Do not drive them during bench work. Remove the
cartridge before flashing. The cell has no protection circuitry.

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md | `35 99 05 00 BB` = "366 901 puffs" | 366 901, an accumulated duration (unit unconfirmed), not puffs | [COUNTER_NOTES.md:79](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/COUNTER_NOTES.md#L79) (`adds r0,r0,r1` with a 16-bit increment at `0x7822` in `xd0011_flash.bin`) |
| 2026-12-16 | README.md | PA8 "flash CS: GT25Q80A" | 4 MB Puya SPI NOR, JEDEC `85 60 16` (GT25Q80A is what the reference lists) | [EXT_FLASH_NOTES.md:22](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/EXT_FLASH_NOTES.md#L22), address-wrap test |
| 2026-12-16 | EXT_FLASH_NOTES.md | "puff counter"; little-endian to be settled by changing the counter | Usage (duration) accumulator; little-endian proven by the firmware read/write paths | [COUNTER_NOTES.md:45](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/COUNTER_NOTES.md#L45), [COUNTER_NOTES.md:79](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/COUNTER_NOTES.md#L79) |
| 2026-12-16 | OFFSET_MAP.md | Little-endian "inference from plausibility, not proof"; second-module dump as a next step | Proven by the firmware and the two-module diff; the second dump is done | [COUNTER_NOTES.md:33](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/COUNTER_NOTES.md#L33) |
| 2026-12-16 | README.md | Charger "LP4086" stated as fact | LP4068 vs LP4086 left open (reference pinout vs the same author's RAZ-RE hardware list and the XD0007 notes) | `REFERENCE_winner10920.md` row PB0/PB1; `RAZ-RE/readme.md` "Hardware" (in the parent py32-board-tools workspace); [raz-xd0007/XD0007_BOARD.md:14](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/XD0007_BOARD.md#L14) |
| 2026-12-16 | README.md | "The firmware gates SWD" with no cause | Probably the idle STOP sleep with PA13/PA14 floating, as on XD0007; not verified here | [raz-xd0007/XD0007_BOARD.md:46](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/XD0007_BOARD.md#L46) |
| 2026-12-16 | README.md | Product: unknown (RAZ-RE variant XD0011) | Sold as: RAZ / KRAZE family, exact model unknown | [REFERENCE_winner10920.md](REFERENCE_winner10920.md), RAZ-RE repo title |
| 2026-12-16 | README.md | `../../n32g031-tools/` paths | Named as files in the parent py32-board-tools workspace | — |
