# SEMSE42-BM3131-V13 (LOST BAR) — colour-TFT vape controller, Cmsemicon CMS32L032 (not a PY32)

Main board of a LOST BAR vape with a colour TFT LCD over SPI. The MCU is a **Cmsemicon CMS32L032**
(Cortex-M0+, RL78-style peripherals, flash at `0x00000000`), not a Puya PY32 — the BMP's PY32
auto-match is wrong. The 32 KB internal flash was dumped (two identical reads) and analysed
statically; the register map was then confirmed against the vendor CMSIS pack. A 4 MB PY25Q32HB
SPI-NOR holding display assets shares the LCD's SPI channel, but the firmware's send-only SPI
primitive means it can never be read through the MCU — see
"[Why the SPI assets can never be read](#why-the-spi-assets-can-never-be-read-the-flash-is-clocked-straight-into-the-display)".

## At a glance

| | |
|---|---|
| PCB marking | main PCB `SEMSE42-BM3131-V13`, vendor "Licw"; MCU package `CMS32L032` / `234702J`; separate USB-C charge board (part marked `3221-420`) |
| Sold as | LOST BAR (colour-TFT vape; the notes also name an "MT 25000 TURBO" device, model not confirmed) |
| MCU | Cmsemicon CMS32L032, Cortex-M0+ r0p1, 64 MHz (SysTick 200 µs), 32 KB flash at `0x00000000` / 4 KB SRAM; GPIO at `0x40040000` |
| Protection | not checked (internal flash read out without error) |
| Firmware dump | [`lostbar.bin`](lostbar.bin) md5 `237c9db58782f490d4802f5637f58453`; [`dump1.bin`](dump1.bin) / [`dump2.bin`](dump2.bin) two independent reads, identical; backup [`backups/lostbar_original_20261006.bin`](backups/lostbar_original_20261006.bin) (same md5). External PY25Q32HB SPI-NOR: none (needs SOIC-8 clip + Glasgow) |
| Firmware status | static notes (radare2) + live anchors + CMSIS-pack register map; single program, 30 608 / 32 768 bytes used; no rebuildable source |
| Key pins | PD7 = LCD D/C, PD6 = LCD RESET, PD5 (output: driven HIGH before the flash opcode / address and LOW for the data phase of the flash→LCD blit, `0x4D7C` / `0x4DA8`; that fits the panel's chip select better than a backlight; not bench-tested), PC2 = SPI-NOR CS (active low), PD1 = puff sensor, PD0 = button, PC6 + PB1 = coil enable (driven together); SPI on SCI1 channel 11 (`0x40041542`): PC3 = SDO11 data out (`P23CFG = 0x33`), PC4 = SCLK11 clock (`P24CFG = 0x2B`), no SDI11 pin routed |
| Bring-up | BMP (`/dev/cu.usbmodem1101`) mis-detects it as PY32: zeros at PY32 addresses mean wrong memory map, not dead/protected; code at `0x00000000`, sweep peripherals to at least `0x40050000` |
| Open questions | PD5: panel CS (fits the blit code) or backlight (first-pass label); contents of the SPI-NOR; what triggers PC2's ~0.91 s / 87 ms read cadence; two heater channels on silkscreen vs one firmware enable; retained-SRAM magic word mismatch; `0x00100000` alias; blocks at `0x40018000`; units of "power level" 55/60/65; panel IC |

## Documents

- [`README.md`](README.md) — this file: board photos summary, the PY32 mis-detection trap, identity, peripheral map, pin map, heater / battery / persistence, PC2 = flash CS, CMSIS-pack register map, why the SPI assets cannot be read, open items
- [`STATIC_ANALYSIS_NOTES.md`](STATIC_ANALYSIS_NOTES.md) — radare2 static pass: part identification by register census, boot chain, clock, vectors / IRQs, GPIO model and pin map, display path and LCD init, heater, ADC and battery ladder, puff / button state machine, safety cut-offs, persistent state, strings. Written before the CMSIS pack; its part identification and PC2 / PC3 / PD5 rows were corrected on 2026-12-16; its SAU and GPIO register names predate the pack (the README's register map is authoritative)
- [`lostbar.bin`](lostbar.bin), [`dump1.bin`](dump1.bin), [`dump2.bin`](dump2.bin), [`backups/`](backups/) — the 32 KB internal flash image and its source reads
- [`tools/periph_scan.py`](tools/periph_scan.py) → [`tools/periph_census.txt`](tools/periph_census.txt); [`tools/offsets.py`](tools/offsets.py) → [`tools/periph_offsets.txt`](tools/periph_offsets.txt) — peripheral census and per-base register offsets
- [`tools/pin_map.py`](tools/pin_map.py) → [`tools/pin_map.txt`](tools/pin_map.txt); [`tools/gpio_sites.py`](tools/gpio_sites.py) → [`tools/gpio_sites.txt`](tools/gpio_sites.txt) — GPIO write / configurator call-site enumeration
- [`tools/irq_map.py`](tools/irq_map.py) → [`tools/irq_map.txt`](tools/irq_map.txt) — the `0x40006000` interrupt-flag block
- [`tools/lcd_init.py`](tools/lcd_init.py) — decode of the LCD init sequence at `0x0000056C`
- [`tools/decompress_rw.py`](tools/decompress_rw.py) → [`tools/rw_init.bin`](tools/rw_init.bin) — trace of the Keil scatter-load decompressor (RW data incl. the digit font); [`tools/find_font.py`](tools/find_font.py) — glyph-run search
- [`tools/dump_spiflash.py`](tools/dump_spiflash.py), [`tools/spird.s`](tools/spird.s) / [`tools/spird.bin`](tools/spird.bin) — injected-shellcode SPI-NOR reader; runs correctly but can only return zeros on this board
- [`tools/r2_afl.txt`](tools/r2_afl.txt), [`tools/show.sh`](tools/show.sh) — radare2 function list, raw Thumb listing helper
- Related, outside this repo (parent py32-board-tools workspace): `upstream/CMS32L032_CMSIS-PACK/` (vendor header + SVD, from https://github.com/jake5253/CMS32L032_CMSIS-PACK), `RE_METHODOLOGY.md` §5a (display poisons the flash read path), `puya-vape-tools/` (sibling SPI-flash dump via Glasgow)

## Notes

**Original heading:** LOST BAR — Cortex-M0+ vape controller, **NOT a PY32**

**MCU: Cmsemicon CMS32L032** — package marking `CMS32L032` / `234702J` with the
Cmsemicon "S" logo, **confirmed from board photos 2026-10-07**. A Renesas-RL78-
style SFR model re-implemented on a Cortex-M0+. The static pass inferred the
family from the register layout alone and guessed CMS32L031; the photo settles
it as the **L032**. Analysed 2026-10-06/07.

**Main PCB: `SEMSE42-BM3131-V13`, vendor "Licw".**

## Board photos — what is physically on it

- **CMS32L032** QFN, centre of the main board.
- **SOIC-8 marked PUYA** beside the MCU — the **PY25Q32HB 4 MB SPI-NOR** asset
  flash, with PC2 as its chip select (see "PC2 is the SPI flash chip select").
- **7-pin FFC connector** at the top edge = the **TFT display ribbon** (matches
  the SPI display path).
- **Blue circular element** = the airflow/pressure (puff) sensor.
- Battery pads **B+ / B−**; output pads labelled **1H / 2H** and, on the charge
  board, **1F+ / 2F+ / 2H+ / 1H+** ⇒ **two heater channels are brought out**.
- Separate **charge board with USB-C**, carrying a part marked `3221-420`.

## ⚠ The trap: the probe lies about the part

The Black Magic Probe's `swdp_scan` auto-matched its **"PY32Fxxx M0+"** driver.
That is wrong, and it cost the first half of the session. **CPUID `0x410CC601`
identifies only "Cortex-M0+ r0p1" — it says nothing about the vendor.** The tells:

| Read | PY32 would give | This part gives |
|---|---|---|
| DBGMCU `0x40015800` | `0x60001000` / `0x20220064` | **`0x00000000`** |
| UID `0x1FFF0E00` / `0x1FFF0000` | real UID | **zeros** |
| RCC `0x40021000`, GPIOA `0x50000000`, FLASH `0x40022000` | real registers | **zeros** |
| Code flash | `0x08000000` | **`0x00000000`** |

**Everything reading zero at the "expected" addresses means the memory map is
wrong, not that the chip is dead or protected.** I initially mistook this for a
brownout/protection failure (as on `../sky-v1.4/`). The giveaway that it was
alive: **SRAM at `0x20000000` read back real data and passed a write/read test**
while flash and peripherals read zero — a dead or held-in-reset part fails both.

## Identity (live, 2026-10-06, BMP on /dev/cu.usbmodem1101)

| | |
|---|---|
| Core | Cortex-M0+ r0p1 (CPUID `0x410CC601`) |
| **Code flash** | **`0x00000000`–`0x00007FFF` (32 KB)**; `0x8000`+ reads `0xFF` (erased) |
| SRAM | `0x20000000`, **4 KB** (`0x20000FFF` writable, `0x20001000` not) |
| Vectors | SP `0x20000DC8`, reset `0x00005AB1`, NMI `0x00005AB9`, HardFault `0x00005ABB` |
| SYSCLK | **64 MHz** — `SysTick_Config` computes `RVR = SystemCoreClock/5000 − 1`; live RVR `0x31FF` ⇒ 64 MHz exactly, **tick = 200 µs** (1 ms / 10 ms derived in software) |
| Image | `lostbar.bin`, 32768 B, md5 `237c9db58782f490d4802f5637f58453` — two independent dumps identical |

Backup: `backups/lostbar_original_20261006.bin`.

## Peripheral map (live-discovered — nowhere near the PY32 layout)

| Base | Block | Live read |
|---|---|---|
| **`0x40040000`** | **GPIO** — byte-wide, **port index ADDED to the register address** (RL78 model) | P0=`0x01` P1=`0x0E` P2=`0x5E` P3=`0xD1`; PM0=`0xF9` PM1=`0xF1` PM2=`0xA3` PM3=`0x13` |
| `0x40041500` | **SAU / SPI** (data byte at `+0x42`) | `… 20 00 20 00 87 00 87 00` |
| `0x40045000` | **ADC** (result halfword at `+0x0E`) | `11 00 11 00 … 0d 00 0d 00`, result = 13 |
| `0x40006020` | interrupt-request flags | `0x01` |
| `0x40042400` | (TAU timer?) | non-zero |
| `0x40018000/400/800/C00` | four identical blocks, `0x01` at +0 | **never touched by this firmware** |
| `0x00100000` | reads `0x00005ABB` repeated (= the HardFault vector) | likely a low-flash alias; **no code references it** |

⚠ **My first scan stopped at `0x40030000` and concluded "no peripherals above
0x40022000" — that was wrong.** The real blocks are all above it. Sweep to at
least `0x40050000` on an unknown part.

## What the board is

A vape controller driving a **colour TFT LCD over SPI** — *not* an LED array,
and *not* the PLS916H-class driver of the BD0053/BD0073/alpha-LED-M boards.

- **Display:** SPI (SAU `0x40041500`, data → `0x40041542`), 8-bit frames,
  MSB-first, CPOL0/CPHA0, completion polled on `0x40006020`. MIPI DCS command
  set: `0x2A` CASET / `0x2B` RASET / `0x2C` RAMWR, `COLMOD 0x65` = **RGB565**,
  with a `0xFF/0xA5` vendor unlock and `0x70-0x7F`/`0xA0-0xAC` gamma banks —
  an ST7735 / ILI9163-class panel. **Pixels are streamed directly; there is no
  RAM frame buffer.**
- **The "glyph bitmaps" I found in live SRAM are initialised RW data**, scatter-
  loaded (decompressed) from flash `0x7728` at boot — a **digit font 0–9 + blank,
  16 B/glyph**. That is why no matching run existed in the raw image.
- **Fully polled.** IRQ0–4/6 are bare acknowledge stubs; only SysTick and IRQ11
  (TAU) carry logic; every unused vector has its own `b .` stub. The PC loop at
  `0x000002A0`–`0x000002CC` that I kept catching is the **main dispatcher**,
  polling 1 ms / 10 ms / slow flags. Live `NVIC_ISER = 0xFFFFFFFF` is explained:
  `SystemInit` writes `~0` to ISER.

### Pin map (static, with live PM/P confirmation where noted)

Port D (`P3`), live `PM3 = 0x13` → PD0/PD1/PD4 inputs, rest outputs — **matches
the static assignment exactly** [LIVE ✔]:

| Pin | Role | Live |
|---|---|---|
| **PD7** | LCD **D/C** (low = command) | OUT, 1 |
| **PD6** | LCD **RESET** | OUT, 1 |
| **PD5** | panel CS or backlight (open): HIGH for the flash opcode / address, LOW for the blit data phase (`0x4D7C`, `0x4DA8`) | OUT, 0 |
| PD4 | aux / charger detect | **IN**, 1 |
| PD3 | — | OUT, 0 |
| PD2 | indicator | OUT, 0 |
| **PD1** | **puff sensor** (2-sample debounce) | **IN**, 0 |
| **PD0** | **button** (1 ms sample, 10 ms debounce) | **IN**, 1 |
| **PC6 + PB1** | **coil enable**, driven together | static |
| **PC2** | **SPI-NOR chip select**, active low (see "PC2 is the SPI flash chip select") | static |
| **PC3** | **SDO11** (SPI data out to the panel / flash): `P23CFG = 0x33` written at `0x4FF8`, live `0x0033` | live |
| **PC4** | **SCLK11** (SPI clock): `P24CFG = 0x2B` written at `0x4FC8`, live `0x002B` | live |
| PB2 / PB3 / PA7 | aux | static |

### Heater, battery, persistence

- **Heater: plain GPIO on/off. No PWM anywhere** — no duty solver, no
  wattage/target-voltage table, and **no coil-resistance sense path** (only one
  ADC channel exists). A battery-dependent "power level" 55/60/65 is computed but
  its units are undetermined. This is the simplest heater control of any board in
  this workspace.
- **Battery:** single ratiometric channel, `mV = 3000·ref/raw`, 20-sample
  average. Percentage is a **piecewise-linear ladder, not a lookup table** (the
  whole image was searched — no 11/20-entry mV table exists, unlike BD0073 and
  alpha-LED-M). **Top of the ladder = 4120 mV → 100 %, so a conventional 4.2 V
  cell**, not the 4.35 V HV type found on the BD0073.
- **Persistence: there is no on-chip flash config page** (no internal-flash
  unlock / erase / program code). The five `Flash*` strings belong to the
  external SPI-NOR's write path (see "PC2 is the SPI flash chip select").
  State lives in **retained SRAM at `0x20000FC0`**, with a counter
  at `+0x38` that **counts DOWN** from a cold-boot budget of `0x33770` =
  **210 800** — the opposite polarity to BD0053/BD0073, which accumulate puff-ms.
  **Live read: `+0x38` = 210800 exactly** [LIVE ✔] — an untouched budget.

## PC2 is the **SPI flash chip select** — corrected (2026-10-07)

⚠ **This section previously concluded PC2 was a white indicator LED. That was
wrong**, and so was the static pass's "configured out then in, unresolved". The
disassembly is decisive.

### The flash reader: `0x00004D92`–`0x00004DDA`

```
0x4d7c  strb r7(0x20),[0x40040060,#19] → 0x40040073 = PSET3: PD5 HIGH
0x4d84  strb #4,[r5,2]   (r5 = 0x40040080 = PCLR, +2 = port C) ← PC2 LOW = ASSERTED
0x4d8e  movs r0,#3; bl 0x3f6                       ← opcode 0x03 READ DATA
0x4d92  lsls/lsrs r4 → address byte 2,  bl 0x3f6 (SPI_SendByte)
0x4d9a  lsls/lsrs r4 → address byte 1,  bl 0x3f6
0x4da2  uxtb  r4     → address byte 0,  bl 0x3f6     ← 24-BIT ADDRESS PHASE
0x4da8  strb r7,[r5,3]   (PCLR3)                   ← PD5 LOW for the data phase
0x4dac  strb #4,[r5,2]   (PCLR2)                   ← PC2 held LOW
0x4db8  loop: clear 0x40006020; strb 0xFF → 0x40041542; poll done
                                            ← DUMMY BYTES MEANT TO CLOCK DATA BACK IN
0x4dd4  ldr r1,=0x40040060; strb #4,[r1,0x12]
            → 0x40040072 = PSET2, mask 0x04 ← PC2 HIGH = RELEASED
```

A three-byte address phase followed by streaming `0xFF` to clock data back **is**
an SPI-NOR read. PC2 brackets the whole transfer. **PC2 = CS for the PY25Q32HB.**
(Register names from the CMSIS-pack map below: `+0x70` = `PSET`, `+0x80` = `PCLR`;
`tools/spird.s` reproduces the same sequence, [tools/spird.s:23](https://github.com/power-collective/BOARD-NOTES/blob/main/lostbar/tools/spird.s#L23).)

### How it was missed, twice

- **The static pass** found one serial channel and assumed it was display-only.
  In fact the **flash shares the SAU with the LCD** — same data register
  `0x40041542`, same done-flag `0x40006020` — distinguished only by which select
  is asserted. There was never a second bus to find.
- **I misread the live timing.** PC2 low for **87 ms once per ~0.91 s** looked
  like a heartbeat blink, and I accepted that reading. It is a **periodic asset
  read burst**: 87 ms of CS-low at the SAU clock is a sizeable block transfer,
  pulled once per display update. The duty cycle fit a blink by coincidence.
  **Lesson: a plausible-looking duty cycle is not evidence; check the code that
  drives the pin.**

### Consequences

- The **five `Flash*` strings are live, not dead code** — `FlashWriteStart Add %d`,
  `FlashWriteData %d %d %d %d`, `FlashWriteEnd`, `FlashChipStart`, `FlashChipEnd`
  (at `0x0307`–`0x0374`). They belong to this subsystem, almost certainly a
  factory/update path for loading the asset image.
- The **"no persistence" conclusion is wrong** in spirit: there is no *on-chip*
  config page, but there is 4 MB of external storage wired to the MCU. The
  firmware cannot read it back, though: the read code exists but cannot function
  (see "[Why the SPI assets can never be read](#why-the-spi-assets-can-never-be-read-the-flash-is-clocked-straight-into-the-display)").
- **Five** literal references to `0x40041540` exist (`0xC2C`, `0x1060`, `0x1494`,
  `0x2524`, `0x4F54`) — the display paths and this flash reader. The SPI block is
  shared by at least two subsystems.
- The image is **30 608 / 32 768 bytes used** — nearly full, consistent with all
  bulk assets living off-chip.

### What the flash almost certainly holds

Display assets: the UI imagery and fonts for a colour TFT on a "MT 25000 TURBO"
device. 32 KB of program flash cannot hold meaningful RGB565 artwork, and the
scatter-loaded RAM font is only digits 0–9. The sibling `../../puya-vape-tools/`
board did exactly this with a 2 MB P25Q16 (`asset_flash.bin`, RE_METHODOLOGY §5).

**Next step:** dump the PY25Q32HB. ⚠ **The second option below turned out to be
impossible** — see the next section. Only the clip route works:
in-circuit over the SOIC-8 pins (Glasgow + clip, as
`puya-vape-tools/tools/dump_spiflash.py` / `spi2_jedec.py` did for the sibling).
~~Or by driving the MCU's own reader via injected shellcode.~~

## The CMSIS pack settles the register map (2026-10-07)

Source: **https://github.com/jake5253/CMS32L032_CMSIS-PACK** (copied to
`../../upstream/CMS32L032_CMSIS-PACK/`). It carries `Device/Include/CMS32L032.h`
and `SVD/CMS32L032.svd`, which **confirm the part as CMS32L032** and replace
every structural guess made so far.

### Authoritative register map (replaces the inferred one)

PORT base `0x40040000`, byte-wide, **port index added to the register address**:

| Offset | Register | Meaning |
|---|---|---|
| +0x00 | `P0`–`P3` | port output |
| +0x20 | `PM0`–`PM3` | direction (**1 = input**) |
| +0x30 | `PU` | pull-up enable |
| +0x40 | `PD` | pull-down enable |
| +0x50 | `POM` | output mode |
| **+0x60** | **`PMC`** | **port mode control (digital/analog)** — ⚠ I had called this a clear register |
| **+0x70** | **`PSET`** | **set** (my empirical test got this right) |
| **+0x80** | **`PCLR`** | **clear** |
| +0x90 | `PREAD` | input read |
| +0x800 | `PxxCFG` | **alternate-function routing, 16-bit per pin** |

Serial: **`SCI0 = 0x40041100`, `SCI1 = 0x40041500`**. ⚠ **`0x40041540` is
`SDR10`/`SIO10` (channel 10) and `0x40041542` is `SDR11`/`SIO11` (channel 11).**
The firmware uses **channel 11**. My earlier "SAU data register at base+0x40"
reading conflated the two channels.

Live `SCR11 = 0xF007` → **TXE=1, RXE=1**, DAP=1, CKP=1, DLS=3 (8-bit);
`SE1 = 0x0002` → channel 11 enabled. So my earlier "transmit-only" conclusion
was **wrong** — it came from reading `SCR10` at a guessed offset.

## Why the SPI assets can never be read: the flash is clocked straight into the display

**The headline.** This board wires a 4 MB PY25Q32HB SPI-NOR full of display
assets to the MCU, and the firmware contains a complete routine to blit those
assets to the LCD — but **it can never work, and no asset can ever be read.**
The reason is an architectural one worth remembering:

> **The SPI transfer primitive is send-only, because it was built for the
> display.** The flash and the LCD share one SAU channel. A display is
> write-only by nature, so the byte-pusher written for it only ever *stores* to
> the data register and never *loads* it back. When the same primitive was
> reused to drive the flash, the read paths became silently non-functional —
> every byte clocked out of the flash is discarded, and the dummy bytes meant to
> clock it are sent to the panel instead.

So the design intent was a **hardware passthrough**: put flash and panel on the
same bus, clock the flash out and the panel in simultaneously, and stream a
bitmap to the screen without it ever transiting the MCU's 4 KB of RAM. That is a
genuinely clever idea for a part this small. It just needs the SAU in a
full-duplex or receive-capable mode, and the firmware never puts it there.

### The evidence, three independent ways

**1. The blit routine is real and its purpose is unambiguous.** `0x00004D72` is a
textbook SPI-NOR **Read Data (0x03)**:

```
4d7c  strb r7,[r0,#19]            @ PD5 HIGH (PSET3, 0x40040073)
4d84  strb r0,[r5,#2]             @ PC2 LOW = flash CS assert (PCLR2, 0x40040082)
4d8e  movs r0,#3   ; bl 0x3f6     @ opcode 0x03 = READ DATA
4d92  lsls/lsrs r4 ; bl 0x3f6     @ address byte 2 (MSB)
4d9a  lsls/lsrs r4 ; bl 0x3f6     @ address byte 1
4da2  uxtb r4      ; bl 0x3f6     @ address byte 0   -> 24-bit address
4da8  strb r7,[r5,#3]             @ PD5 LOW for the data phase (PCLR3)
4db8  loop: strb #0xff -> SDR11   @ clock N dummy bytes (N = r6), 0x40041542
      spin on completion flag
```

Its **single caller at `0xE40`** settles what it is for:

```
e34  mov  r0,r4
e36  muls r0,r5          @ width * height
e38  lsls r0,r0,#1       @ * 2 bytes/pixel  (RGB565)
e3a  uxth r2,r0          @ -> byte count
e3c  mov  r1,r6          @ -> 24-bit flash address
e40  bl   0x4d72         @ blit
e44  movs r0,#41 (0x29) ; bl 0x4ac   @ DCS 0x29 = DISPLAY ON
```

Set an LCD window (via `0x856`), compute **width × height × 2** — exactly an
RGB565 framebuffer region — read that many bytes from a flash address, turn the
display on. There is **no destination buffer argument**, because the data was
never meant to land in RAM at all.

**2. The primitive underneath it cannot receive.** The chain is
`0x3F6 → 0x3EE → 0x5016`, and `0x5016` is the whole transfer:

```
5016: ldr  r1,=0x40006020   @ completion flag (literal at 0x5044)
501a: strb r2,[r1]          @ clear flag
501c: ldr  r2,=0x40041500
501e: adds r2,#64
5020: strb r0,[r2,#2]       @ WRITE outgoing byte -> SDR11 (0x40041542)
5022: ldrb r0,[r1]          @ poll flag
5026: beq  0x5022
5028: bx   lr
```

**It writes `SDR11` and never loads it back.** `r4` is untouched anywhere in the
chain, so the `mov r0,r4` at `0x3FC` returns a stale register — the "received
byte" is whatever happened to be in `r4`.

**3. No SPI data register is read anywhere in the 32 KB image.** All six sites
that load an `SCI1` data-register literal — `0x900`, `0xDC2`, `0xF7A`, `0x11B8`,
`0x24B8`, `0x4DB4` — have the identical shape (store to `+2`, spin on the flag),
and **not one issues a `ldrb`/`ldrh` from it.** Scanning the full disassembly for
any load at the data-register offsets returns zero hits.

Corroborating this at the pin level: reading the alternate-function registers
live, **only two pins are routed at all** — `P23CFG = 0x0033` = **SDO11** (PC3,
data out) and `P24CFG = 0x002B` = **SCLK11** (PC4, clock), written by the firmware
at `0x4FF8` / `0x4FC8` (codes from the CMS32L032 SVD). **No pin is configured as
the serial data input (SDI11 = `0x2F`).** `SCR11 = 0xF007` has RXE=1, so the receiver is
*enabled* in the peripheral, but nothing is wired to it in the mux. And
empirically, transfers complete (the done flag sets after every write) while
`SDR11` always reads `0x0000`, from injected code and from the host alike.

### More dead read code than just the blit

A complete SPI-NOR driver was written or vendored, then paired with the
send-only primitive. All of it is present and all of it is unusable:

| Address | Opcode | Function |
|---|---|---|
| `0x4D72` | `0x03` | Read Data — the blit above |
| `0x4CDE` | `0x90` | Read Manufacturer/Device ID |
| `0x4EB0` | `0xC7` | Chip Erase |
| `0x4F12` | `0xB9` | Deep Power-Down |
| `0x4F36` | `0xAB` | Release / wake |

`0x4CDE` is especially telling: it clocks two dummy bytes and **does** combine
the results (`lsls r4,r0,#8` / `orrs r0,r4` → a 16-bit ID). It is honest read
code built against a broken primitive.

Meanwhile the **only** paths that are exercised in production are the writes —
matching the string set exactly: `FlashWriteStart Add %d`,
`FlashWriteData %d %d %d %d`, `FlashWriteEnd`, `FlashChipStart`, `FlashChipEnd`
(`0x0307`–`0x0374`). **All write/erase, no read.** The factory programs the
asset image in; the field firmware was supposed to read it back and never could.

### The transferable lesson

When one bus is shared between a **write-only peripheral (display)** and a
**read-write peripheral (flash)**, the display's driver primitive will quietly
poison the flash's read path. The symptom is maximally confusing: transfers
complete normally, completion flags set, CS toggles correctly on a scope — and
the data is always garbage or zeros. Check whether the primitive ever *loads*
the data register before assuming the bus or the chip is at fault.

Correspondingly, when reverse-engineering: **a `0x03` read sequence in flash does
not prove the firmware reads the flash.** Follow the transfer primitive to the
register access and confirm a load exists. Both of my wrong turns here —
first "the firmware streams assets at runtime", then over-correcting to "the
read routine's purpose is unresolved" — came from reasoning about the opcode
layer without walking down to the register layer.

### Getting the contents

**The MCU route is closed by hardware.** With no input pin routed and a send-only
primitive, no amount of injected code can read the chip from this board.
`tools/dump_spiflash.py` + `tools/spird.s` are kept — they execute correctly,
drive the same select pattern as the firmware (PD5 high via `PSET3`, PC2 low via `PCLR2`) and complete
transfers — but they can only ever return zeros here.

**Use the SOIC-8 clip + Glasgow**, bypassing the MCU entirely, exactly as
`../../puya-vape-tools/tools/dump_spiflash.py` / `spi2_jedec.py` did for the
sibling board's asset flash.

## Open items

1. ~~Part family / base assignments~~ **FULLY RESOLVED** by the CMSIS pack
   (`../../upstream/CMS32L032_CMSIS-PACK/`): CMS32L032, with the authoritative
   PORT/SCI/ADC maps above.
2. ~~Can the MCU read the flash?~~ **RESOLVED, and the answer is no.** The
   shared SAU primitive at `0x5016` is **send-only** (built for the write-only
   display) and no SI pin is routed, so every read path in the firmware is dead
   code. The flash is **write-only from this board**. Dumping its 4 MB requires a
   **SOIC-8 clip + Glasgow**, not the MCU. See
   "Why the SPI assets can never be read".
3. ~~What is the `0x4D72` routine for?~~ **RESOLVED** — it is a
   flash→LCD image blit (intended as a bus passthrough) that cannot work; see
   "Why the SPI assets can never be read". Still open: **what drives PC2's
   ~0.91 s / 87 ms cadence** — presumably `0xE40` being called periodically for
   a redraw, but the trigger is unconfirmed.
4. **Two heater channels on the silkscreen (1H/2H, 1F+/2F+)** vs the firmware's
   single coil enable driven on PC6+PB1 together. Either the two outputs are
   paralleled, or the second channel is unpopulated on this unit.
5. **Magic word mismatch** — the static pass predicted `0xFFAA5500` at
   `0x20000FC0+0x3C`; **live reads `0x00000000`** [LIVE ✘]. Either the magic is
   written only on a specific event, or the offset is wrong. The counter at
   `+0x38` matching `0x33770` exactly suggests the structure is right and the
   magic is simply not yet set.
6. `0x00100000` responds but no code references it; its contents (the HardFault
   vector repeated) suggest an alias of low flash. Unexplained.
7. The four blocks at `0x40018000`–`0x40018C00` are live but **never touched by
   this firmware**. Unidentified.
8. No explicit **max-puff timeout** constant was found — unusual for a vape.
9. ~~PC2's role~~ **RESOLVED:** SPI-NOR CS (see "PC2 is the SPI flash chip select").
   Still open: the PD4 charger-detect reading.
12. **PD5: panel chip select or backlight?** The first pass called it the backlight
   from its init write and UI-code sets. The blit code drives it HIGH while the flash
   takes its opcode / address and LOW for the pixel data (`0x4D7C`, `0x4DA8`), and
   the LCD command routine `0x4AC` toggles only PD7, which fits an active-low panel
   CS rather than a backlight. Not bench-tested: drive PD5 with the core halted and
   watch the backlight.
10. Panel IC not identifiable from the command set alone.
11. "Power level" 55/60/65 — units unknown; may be the three user-selectable
   settings if this board has them.

## Corrections log

Code addresses below are offsets in [`lostbar.bin`](lostbar.bin) (flash at `0x00000000`); the repo has
no full listing, so they are given as addresses (`arm-none-eabi-objdump -D -b binary -m arm -M force-thumb lostbar.bin`).

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md | send-only primitive polls `0x40046020` | polls `0x40006020` (typo) | literal word at `0x5044` = `0x40006020` |
| 2026-12-16 | README.md | flash reader: PC2 asserted at `0x4DAC` via `0x40040070`; dummy bytes to `SDR10` | PC2 LOW at `0x4D84` via `PCLR2` (`0x40040082`), released at `0x4DD8` via `PSET2`; dummy bytes to `SDR11` (`0x40041542`) | `0x4D72`–`0x4DDA`; [tools/spird.s:23](https://github.com/power-collective/BOARD-NOTES/blob/main/lostbar/tools/spird.s#L23) |
| 2026-12-16 | README.md, STATIC_ANALYSIS_NOTES.md | PD5 = backlight (and "CS assert (PD5 via PSET3)") | PD5 HIGH for the flash opcode / address, LOW for the blit data phase; panel CS or backlight left open | `0x4D7C`, `0x4DA8`, `0x4DD2`; LCD command routine `0x4AC` touches only PD7 |
| 2026-12-16 | README.md, STATIC_ANALYSIS_NOTES.md | PC3 = aux / "—"; SPI pins "not configured by this firmware" | PC3 = SDO11 (`P23CFG = 0x33`), PC4 = SCLK11 (`P24CFG = 0x2B`) | writes at `0x4FF8` / `0x4FC8`; live `P23CFG` / `P24CFG`; CMS32L032 SVD codes |
| 2026-12-16 | STATIC_ANALYSIS_NOTES.md | part "probable CMS32L0xx", guessed CMS32L031 | CMS32L032 | package marking (photos 2026-10-07); vendor CMSIS pack |
| 2026-12-16 | STATIC_ANALYSIS_NOTES.md | PC2 = sense input | PC2 = SPI-NOR chip select | flash reader `0x4D84` / `0x4DD8` |
| 2026-12-16 | README.md | `Flash*` strings dead / photo SOIC-8 "something must drive it" ("superseded" markers) | strings belong to the external SPI-NOR write path; SOIC-8 is the PY25Q32HB on PC2 | "PC2 is the SPI flash chip select" |
