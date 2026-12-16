# Geekbar Clio Platinum battery pod (PCB marking not recorded) — detachable battery half with colour TFT, PY32F030

The reusable battery pod of a Geekbar Clio Platinum: one button, an 80x160 NV3023 colour TFT, a
2 MB P25Q16 SPI-NOR holding all UI artwork, a charger, and three pogo pins (RX / GND / VIN2) to a
daughter board that carries the coil, puff sensor and its own MCU. This board never drives a coil.
The 64 KB internal flash was dumped and fully reviewed, and turned into rebuildable source in
[`decomp/`](decomp/) (all 102 application functions in C, emulator-verified, byte-identical asm
rebuild). Corrections from the port are folded into the text below; each one is listed in the
Corrections log at the end and in [`decomp/README.md`](decomp/README.md).

## At a glance

| | |
|---|---|
| PCB marking | not recorded (MCU U4 marked Puya `F030EK48`; charger U8 `ETA6912`) |
| Sold as | Geekbar Clio Platinum (the detachable battery pod; the coil is on the pogo-connected daughter board) |
| MCU | Puya PY32F030x8 class (`F030EK48`, 32-pin QFN), Cortex-M0+ r0p1, 48 MHz (HSI ×2 PLL), 64 KB flash / 8 KB SRAM (measured); DBGMCU IDCODE `0x60001000`; G0-style RCC but F1-style USART |
| Protection | none: `FLASH_OPTR` RDP `0xAA` (level 0), `FLASH_SDKR = 0x1F` (empty range), `WRPR = 0xFFFF` |
| Firmware dump | [`dumps/flash.bin`](dumps/flash.bin) md5 `52124cfe20686fbeaad017bcc5e0a794`, read twice, identical. External P25Q16: `dumps/ext_flash.bin` md5 `2ba6e24018e892fdbfb0a2c25c187918` per the notes (read twice with per-4 KB checksums), **not present in this repo** |
| Firmware status | rebuildable source in [`decomp/`](decomp/) (entry `app_main` `0x08008D40`, [decomp/src/fw.S:20075](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/fw.S#L20075)): all 102 application functions in C (134 HAL / runtime functions still asm), `make verify` rebuilds byte-identical, C build checked by Unicorn equivalence and boot-trace tests; not run on hardware |
| Key pins | PA2 + PA3 = single-wire USART2 pod link (57600 8E1); PA6 = pod power (VIN2); PA0 = button; PA11 = charger status (active low, gates STOP); LCD on SPI1: PB3 SCK, PA12 MOSI, PA15 CS, PB5 DC, PB4 RESET; P25Q16 on SPI2: PF0 SCK, PB7 MOSI, PB6 MISO, PB8 CS; PA4 = output driven high by `bl_on` ([decomp/src/display.c:633](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/display.c#L633)), **not** the backlight (bench 2026-12-02); ADC ch5 = PA5, ch9 = PB1 (which one is the battery is open) |
| Bring-up | IWDG (~3.9 s) has no DBGMCU freeze: halts longer than ~4 s reset the chip. BMP works via GDB scripts (pyrsp attach fails on this BMP); Debugprobe + probe-rs `--chip PY32F030x8` reads without halting. SWD dies in STOP (stock parks PA13/PA14) |
| Open questions | which ADC channel is the battery: the live 2026-09-29 reading took the even DMA slots as ch5 / PA5, the code scans backward ([decomp/src/power.c:67](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/power.c#L67)) so the even slots `battery_read` averages ([decomp/src/power.c:171](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/power.c#L171)) are ch9 / PB1; needs a probe. What the ≈5.1 V node is; what PA4 drives (not the backlight); PB0 / PF1 / PA8 rails; ETA6912 role (charger only or VIN2 boost); BOOT0 location |

## Documents

- [`README.md`](README.md) — this file: chip ID, protection, clocks, display (NV3023) and test-pattern workflow, ADC, timers, button, SPI2 asset flash and asset map, firmware review (architecture, IRQs, main loop, pod link, power, NVM), PCB photos, `watch` port feasibility and RTC bench results, live pin map, safety, lessons, errors corrected, open questions, tools
- [`decomp/README.md`](decomp/README.md) — rebuildable C/asm source: status, corrections to this README, layout, tests, build / flash, adding features
- [`decomp/tools/PORTING.md`](decomp/tools/PORTING.md) — conventions used for the C port
- [`decomp/tools/notes_system.md`](decomp/tools/notes_system.md) — boot, main loop, clocks, GPIO init, sleep / STOP entry and wake, ticks, IRQ entry
- [`decomp/tools/notes_tasks.md`](decomp/tools/notes_tasks.md) — `button_task`, `ui_housekeeping` (charger on PA11), `session_task` (pod charging session)
- [`decomp/tools/notes_ui.md`](decomp/tools/notes_ui.md) — UI state handlers and screen timing
- [`decomp/tools/notes_display.md`](decomp/tools/notes_display.md) — drawing pipeline (rectangle queue, NOR → LCD DMA blit), LCD init, asset addresses
- [`decomp/tools/notes_comms.md`](decomp/tools/notes_comms.md) — pogo single-wire UART link, frame formats, turnaround, pod power switch
- [`decomp/tools/notes_power.md`](decomp/tools/notes_power.md) — ADC + DMA (backward scan), battery mV, gauge %, NVM record store, IWDG, reset cause
- [`dumps/flash.bin`](dumps/flash.bin), [`dumps/flash.dis`](dumps/flash.dis) — 64 KB internal flash image and its objdump disassembly
- [`tools/snapshot.gdb`](tools/snapshot.gdb), [`tools/oneframe.gdb`](tools/oneframe.gdb), [`tools/frames.gdb`](tools/frames.gdb) — live peripheral / GPIO frame capture over the BMP
- [`tools/funcs.py`](tools/funcs.py), [`tools/gpio_census.py`](tools/gpio_census.py) — function inventory / call graph and GPIO call-site census from the objdump listing
- [`tools/frames.py`](tools/frames.py) — pyrsp frame capture; does not work with this BMP, kept for reference
- Referenced in the text but **not in this repo**, and not found anywhere in the parent py32-board-tools workspace either (searched 2026-12-16): `photos/`, `tools/stub/` (RAM stub, `lcdtest`, `rtc_test.py`, `dap.py`, `dump_ext.py`, `extract_assets.py`), `watch/` (the Clio port), `dumps/ext_flash.bin`. The original N32G031 watch app the port started from is `n32g031-tools/st7735-driver/watch/` (in the parent py32-board-tools workspace).

## Notes

**Original heading:** Geekbar Clio Platinum — detachable battery pod

Puya PY32F030 (U4 marked `F030EK48`, read from the PCB photos; the first pass took it for
unmarked) on a Geekbar Clio Platinum reusable battery pod. One button,
three pogo pins to a **daughter board that carries the coil, the puff sensor and
its own MCU**, one colour TFT. This board never drives a coil; it talks to the
daughter MCU over a single-wire UART on the pogo pins (see Firmware review).

**Status:** internal flash dumped + verified, live state interrogated, full firmware
review done, and (2026-12-01) **external 2 MB asset flash found, identified and dumped,
display controller identified by reading its ID registers**. No coil drive on this
board by design.

> **2026-12-01 corrections.** A second pass with a Ghidra decompile and a RAM stub
> overturned several conclusions of the 2026-09-29 review. The sections below are
> corrected in place; the old claims are listed under "Errors made and corrected"
> (items 13-17). In short: there **is** an external SPI NOR (Puya P25Q16, on SPI2),
> the UI is **bitmaps streamed from it** (not seven-segment rectangles), display
> **CS is PA15 and DC is PB5** (they were swapped), and SPI1 **MOSI is PA12**.

## Chip identification

Scan reports `PY32Fxxx M0+`. Registers read on the live part:

| Register | Value | Meaning |
|---|---|---|
| CPUID `0xE000ED00` | `0x410CC601` | ARM Cortex-M0+ r0p1 |
| DBGMCU_IDCODE `0x40015800` | `0x60001000` | |
| UID `0x1FFF0E00` | `41503453 38323812 007AC14C 4704DD78` | |
| `0x1FFF0FFC` | `0xFFC80037` | |

Memory extents were **measured, not assumed**:

- **Flash 64 KB** (`0x08000000`–`0x0800FFFF`). Real data to ~`0x0800BFF8`, erased
  `0xFF` to the 64 K boundary, `0x00` past the array. Last non-`FF` byte is
  `0x0800F27F`, so **62080 bytes** are in use.
- **SRAM 8 KB** (`0x20000000`–`0x20001FFF`). Write-readback markers stick through
  `0x20001FF0` and fail at `0x20002000`. Aliasing check clean: the `0x20002000`
  write did not wrap to `0x20000000`, which still held the vector table's initial
  SP. Initial SP `0x20001B98` corroborates.

64 KB / 8 KB Cortex-M0+ is a PY32F030x8 / PY32F003x8-class part — substantially
bigger than the 24K/3K parts in the other vape boards here, which is what lets it
drive a colour framebuffer.

## Read protection — checked BEFORE dumping

| Register | Value | Meaning |
|---|---|---|
| `FLASH_OPTR` | `0x0000FEAA` | RDP byte `0xAA` = **Level 0, unprotected** |
| `FLASH_SDKR` | `0x0000001F` | SDK_STRT=31, SDK_END=0 → STRT > END = **empty range, no SDK protection** |
| `FLASH_WRPR` | `0x0000FFFF` | no write protection |

`SDKR` is the register that mattered on sky-v1.4 and DXW-MN30; it is clear here
and the whole array reads back.

## Firmware

`dumps/flash.bin` — 65536 bytes, md5 `52124cfe20686fbeaad017bcc5e0a794`.
**Dumped twice, both reads identical.**

`dumps/flash.dis` — `arm-none-eabi-objdump -D -b binary -m arm -M force-thumb --adjust-vma=0x08000000`

Vector table: SP `0x20001B98`, Reset `0x080000D9`, NMI `0x08005E69`,
HardFault `0x08005A55`, SVC `0x08007149`, PendSV `0x08006691`, SysTick `0x08007BB1`.
`0x080000EB` is the shared default handler. Enabled in NVIC ISER (`0x10623400`):
IRQ10, 12, 13, 17, 21, 22, 28.

## Clocks

`RCC_CR=0x03000500` (HSI on+ready, **PLL on**, HSE off), `RCC_CFGR=0x00E292DD`
(SW=5, SWS=3, HPRE=0x2, PPRE=0x1).

The RCC register map on this part is the **STM32G0-style** layout (`IOPENR +0x34`,
`AHBENR +0x38`, `APBENR1 +0x3C`, `APBENR2 +0x40`), and so is the peripheral map
(`0x40014400` = **TIM16**, `0x40014800` = **TIM17**, `0x40007000` = PWR,
`0x40007C00` = LPTIM1). An earlier pass mislabelled these.

- `IOPENR = 0x23` → GPIOA, GPIOB, GPIOF
- `AHBENR = 0x301` → DMA1, FLASH, SRAM
- `APBENR1 = 0x90024000` → SPI2, **USART2**, PWR, LPTIM1
- `APBENR2 = 0x00161801` → SYSCFG, TIM1, SPI1, TIM16, TIM17, ADC

**SYSCLK = 48 MHz** (PLL from HSI): `SysTick RVR = 47999` = 1 ms tick. Hence
TIM16 (PSC 47, ARR 3999) = **250 Hz** and TIM17 (PSC 23, ARR 199) = **10 kHz**.

## Display — 0.96" 80x160 RGB565 IPS TFT, **NV3023** controller, on SPI1

It is a backlit TFT, not an OLED, and not an ST7735 (so `n32g031-tools/st7735-driver`, in the
parent py32-board-tools workspace, does not apply as-is: same geometry and window commands, different init and ID).

**Identified by reading the controller**, not inferred: `tools/stub` (not in this repo) bit-bangs the
3-wire-style read on the shared SDA line while the stock firmware is frozen.

| Read | Result | Meaning |
|---|---|---|
| `04h` RDDID (1 dummy clock + 24 bits) | `33 30 23` | ID2/ID3 = **30 23** → NV3023 |
| `DAh` / `DBh` / `DCh` | `33` / `30` / `23` | same three bytes, individually |
| `0Ah` RDDPM | `9C` | booster on, sleep-out, normal, display on |
| `0Ch` RDDCOLMOD | `05` | 16 bpp |
| `0Dh` RDDIM | `20` | inversion on (IPS glass) |
| `0Bh` RDDMADCTL | `00` | matches the `36h=00` the firmware writes |

Wiring (code **and** the live read, which only works with exactly this assignment):

| Signal | Pin | Notes |
|---|---|---|
| SCK | **PB3** (AF0, SPI1_SCK) | mode 0, fPCLK/2 = 24 MHz (`CR1=0x344`) |
| SDA / MOSI | **PA12** (AF0, SPI1_MOSI) | bidirectional on the panel side; no MISO pin is used |
| CS | **PA15** | active low, pulsed per byte in `lcd_cmd`/`lcd_data`, held low for pixel streams |
| DC | **PB5** | 0 = command, 1 = data |
| RESET | **PB4** | 1 → 0 (500 ms) → 1 at init, low in STOP |
| (not the backlight) | PA4 | `bl_on` (`0x0800236C`, [decomp/src/display.c:633](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/display.c#L633)) makes it a push-pull output and drives it high; stock calls it at boot, on wake, on screen-on and on the way into STOP together with pod-power-off ([decomp/src/system.c:537](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/system.c#L537)), so high is the idle level. **Not the backlight**: bench 2026-12-02, PA4 driven low, the backlight stayed on. Function unknown; the backlight enable is not identified (PB0 / PF1 are candidates) |
| PB0, PF1 | outputs | low while running, high in STOP: active-low rail enables for backlight / panel / flash (not separated). Stock parks all panel and flash signals low or pulled down before raising them and re-inits the panel on wake |

Other facts:

- Window commands are the usual `2A/2B/2C`; **column offset +24, row offset 0**
  (`set_window 0x08001E24` and `0x0800278C`), i.e. 80 columns centred in a 132-wide GRAM.
- Init (`lcd_init 0x08005EE4`, inline code, no table): reset pulse, `28`, **`FF A5`**
  (vendor unlock), `3A=65`, `51=14 52=10 53=10 62=10 86=00 87=1A 88=0E 89=18 61=10
  93=12 94=10 95=10 96=0E B2=0F B4=60 91=10 C1=F1 C5=F8 B5=00 C3=11 83=13`, then a
  64-byte write through `2A=0084,0084 / 2B=0000,001F / 2C` (a 1x32 strip at column 132,
  off-glass; values are all 5-bit, so most likely a vendor gamma/LUT load rather than
  pixels — not confirmed), **`FF 00`** (lock), `11`, 100 ms,
  `21`, `36=00`, clear, `29`.
- Pixel data is big-endian RGB565, same wire order as the ST7735 boards.

### Test pattern / orientation workflow (`tools/stub/lcdtest.*`, not in this repo)

The stub sources and the `photos/` named below are not in this repo, and not found anywhere in the parent py32-board-tools workspace.

`lcdtest.c` is a 2.6 KB RAM image (same slot, mailbox and injector as `stub.c`) that
takes the display over from the frozen stock firmware: its own SPI1 setup (polled,
mode 0, `CR1=0x344 CR2=0x1700`), its own reset pulse and the NV3023 init above as a
table, window/fill/blit, and a test pattern. It is the reference for a panel driver port.

```sh
cd tools/stub && make
./lcdtest.py up            # unit awake (on USB). Inject, reset+init panel, pattern in orientation 0
./lcdtest.py show 4        # orientation 0-7 = MV/MX/MY combinations (table in lcdtest.py)
./lcdtest.py show 5 --dx 1 --dy -1     # nudge the offsets until the pattern is right
./lcdtest.py sweep 5       # all eight, 5 s each
./lcdtest.py image face.png -o 5       # push any picture (5 s per frame)
./lcdtest.py raw 20        # any register write; ids / fill RRGGBB / bl 0|1 also exist
./lcdtest.py down          # SYSRESETREQ, stock firmware comes back
```

What a correct pattern looks like: 1 px edge lines touching the bezel — **red top,
blue bottom, green left, yellow right** — a white frame 2 px in, and **no magenta**
(each `show` first floods a 6 px apron around the nominal window with magenta, so an
offset error shows as a magenta strip on one side and a missing edge line on the
other). A white square with a long cyan bar marks the logical origin and +x, a short
magenta stub marks +y. Body: red, green, blue, white bars, then a 32-step grey ramp.

Status 2026-12-01: runs on the unit. After `up` the panel reads back `0A=9C 0C=05
0D=20`, so the transcribed init is sufficient from a hardware reset, and `0B` follows
every MADCTL written. The glass cannot be checked from the host (`2Eh` RAMRD returns
zeros on this panel), so it is checked by photo: `photos/lcdtest_orient0.jpg` shows
orientation 0 correct — origin at the top-left with the pod end up and USB down, bars
red/green/blue/white in that order (RGB, not BGR; inversion right), ramp dark at the
origin side, green left / yellow right / blue bottom edge lines present, no magenta.
A phone photo does not resolve the 1 px details: the red top line cannot be made out,
and flat colours show a weave that is camera moire (the close-up below shows clean,
flat pixels).
`photos/lcdtest_orient4.jpg` (close-up, MADCTL=20, 160x80, offsets x 0 / y 24): all
four edge lines present, no magenta, so these offsets are right. It is a pure
transpose — origin top-left with the pod end up, +x running down toward USB, +y to the
right — i.e. mirrored for text.
**Landscape for the watch: orientation 5, `MADCTL=60` (MV|MX), 160x80, x offset 0,
y offset 24** (`photos/lcdtest_orient5.jpg`): origin at the pod-end corner, +x toward
USB, +y across, so text reads normally with the pod end at the left; no magenta. The
first try with y offset 28 (`photos/lcdtest_orient5_yoff28_wrong.jpg`) showed a 4 px
magenta strip on the y=0 side: the mirrored column offset is 24 too, so the GRAM
behaves as **128 columns with the glass centred**, not 132. Orientation 6
(`MADCTL=A0`, pod end at the right) and 1-3, 7 are expected to use the same 24 / 0
offsets but have not been looked at.
The table in `lcdtest.py` holds these offsets; correct it with `--dx/--dy` if another
orientation turns out different.

Found on the way: stock keeps the **ADC DMA running while the core is halted**,
circular into `0x20000AD0..AE7` (12 half-words), which corrupted the image during
load. `clio_stub.py inject` now clears `EN` on all three DMA channels first.

### Display helpers

| Address | Function |
|---|---|
| `0x08003BE2` | `gpio_write(port, mask, level)` |
| `0x08005A84` / `0x08005AD4` | `lcd_cmd(b)` / `lcd_data(b)` — PB5 = 0 / 1, PA15 low, `HAL_SPI_Transmit_IT`, PA15 high |
| `0x08008C40` | `write_cmd(cmd, params, n)` — blocking; PB5 low for the command byte, high for params |
| `0x08008CE0` | `write_cmd0(cmd)` — blocking, no params |
| `0x08001E24` | `clear(x,y,w,h)` → window + 25600 zero bytes |
| `0x0800278C` | `blit_from_flash(x,y,w,h,len,addr)` → window, then flash → display stream |
| `0x0800295C` | `draw_image(x,y,w,h,flash_addr)` — queues a blit (82 call sites) |

## ADC — battery sense

The ADC scans **backward** ([decomp/src/power.c:67](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/power.c#L67)) into a **12-sample** DMA ring ([decomp/include/power.h:89](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/include/power.h#L89)),
so the even slots that `battery_read` averages ([decomp/src/power.c:171](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/power.c#L171)) are **ch9 / PB1**, not ch5 /
PA5 as this section first assumed. Which pin carries the battery still needs a probe (see
[`decomp/tools/notes_power.md`](decomp/tools/notes_power.md)).

`CHSELR = 0x220` → **channels 5 and 9**, matching the init at `0x080003E6`/`0x08000404`
(`movs r0,#5` / `movs r0,#9`). `CFGR1 = 0x24C07007`: CONT=1, DMAEN=1, 12-bit, AWDEN=1.

Both configured channels map to pins that are in **analog mode in every captured
frame**, which cross-checks the static config against live silicon:

| Channel | Pin | Live mode |
|---|---|---|
| ch5 | **PA5** | AN, all 18 frames |
| ch9 | **PB1** | AN, all 18 frames |

### Do not read ADC_DR directly

`DR` is overwritten alternately by the two scanned channels, so sampling it gives
a meaningless bimodal mixture (this cost a wrong turn — see Errors). The real
results land in the **DMA1 CH1 circular buffer**:

`CCR=0x35AF` (CIRC set), `CPAR=0x40012440` (ADC_DR), `CMAR=0x20000AD0`, `CNDTR=11`.

Buffer at `0x20000AD0` holds **12** half-words ([decomp/include/power.h:89](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/include/power.h#L89)), channels interleaved
(the live `CNDTR=11` is the down-counter mid-transfer, not the length; 11 slots were captured):

```
0B7A 0D9E 0B7B 0D9B 0B7B 0DA8 0B7A 0D9E 0B7B 0D9E 0B7A
 ^ch9      ^ch5      (backward scan: even index = ch9, odd index = ch5)
```

Raw `DR` looked erratic because two channels alternate into it, not because of the
buffer phase.

### Scaling — millivolts, from the firmware's own constant

`battery_read()` at `0x08008BBC`:

```c
sum = 0;
for (i = 0; i < 4; i++) sum += buf[2*i];   // EVEN index = ch9 (backward scan)
avg = sum >> 2;
if (avg > 0x0FFF) return cached;
cached = avg;
return (avg * 6000) >> 12;                 // K = 6000 at 0x08008C00
```

`K = 6000` ⇒ **full scale = 6000 mV**, i.e. the result is in **millivolts** and the
external divider is ≈1.82:1 against a 3.3 V reference. This is established from the
constant itself, not inferred from a threshold ladder.

Live: ch5 avg ≈ 2939 counts → **4305 mV**. Cell is LiHV (owner), so this is a normal
full/near-full resting voltage.

A second averager at `0x08001B90` reads the **odd** indices (ch5's counterpart,
ch9) and averages 4 the same way. ch9 sits at ≈3485 counts; under the same 6000 mV
scale that would be 5104 mV, which is not a 1S cell — so ch9 is a different node
(charger/VBUS rail, NTC, or a pod-ID divider). **Not identified.**

## Timers — no compare output reaches a pin

TIM16 and TIM17 are clocked and running, but both have `DIER=1` (update interrupt
only) with `CCMR`, `CCER` and all `CCR` registers **zero** — pure time bases, no PWM
on any pin. TIM1, TIM2 and TIM3 are dormant (not even clocked).

`DBGMCU_CR`/`APBFZ` are all zero and TIM15's `CNT` was confirmed to keep advancing
while the core was halted, so halted-core timer reads are trustworthy here.

## Button — PA0, polled

EXTI is entirely unconfigured (`IMR`/`RTSR`/`FTSR`/`PR` all zero, `SYSCFG_EXTICR1-4`
all zero), so **the button is polled, not interrupt-driven**.

PA0 is the only input with a pull-up, idling high. Verified by pull-resistor test:
forcing PUPDR to pull-down made `IDR` bit 0 follow (`481D`→`481C`→`481D` on restore).
A pin held by an external source would not move with a ~40 kΩ internal pull, so
**PA0 is high-impedance at rest = button to GND, unpressed**. PUPDR restored to
pull-up afterward.

(Note this is the same test that *failed* to resolve the ZSW 99152 ADC pin. It works
here precisely because the node is high-impedance; it is useless against a
low-impedance divider.)

## SPI2 — external asset flash: Puya **P25Q16** (16 Mbit / 2 MB)

| Signal | Pin |
|---|---|
| SCK | **PF0** (AF3, SPI2_SCK) |
| MOSI | **PB7** (AF1, SPI2_MOSI) |
| MISO | **PB6** (AF3, SPI2_MISO) |
| CS | **PB8** (GPIO, active low) |

From `HAL_SPI_MspInit 0x08004944` and confirmed live: with exactly these pins the part
answers **JEDEC `85 60 15`** (Puya, 16 Mbit), REMS `85 14`, a valid `SFDP` header, and
a 16-byte unique ID. SPI2 is mode 0, fPCLK/4 = 12 MHz (`CR1=0x34C`).

The firmware only ever issues **`03h` READ + 24-bit address** (`flash_cmd 0x080065E4`,
`flash_read 0x080065AC`); there is no RDID, no write/erase path, which is why an opcode
search for `9F/AB/90/5A` found nothing. A blit is: LCD window + `2C`, LCD CS low / DC
high, flash CS low, `03 aa aa aa`, then `HAL_SPI_Receive_DMA` on SPI2 into a bounce
buffer and DMA out of SPI1 (DMA ch2/ch3 `CPAR` = `SPI2_DR` / `SPI1_DR`, IRQ 9/10).

`dumps/ext_flash.bin` is the full 2 MB image, md5 `2ba6e24018e892fdbfb0a2c25c187918`
(read twice through the stub with per-4 KB checksums; both passes identical). `tools/stub/extract_assets.py` cuts it into PNGs.
Neither the image nor the script is in this repo or the parent workspace. The size is the chip's own
answer (JEDEC capacity byte `0x15` = 2^21 bytes); the firmware's `0x003FFFFF` address mask
([decomp/include/display.h:114](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/include/display.h#L114)) is only the 22-bit width of its address field, not the part size.

### Asset map (raw big-endian RGB565, no headers; offsets are the firmware's constants)

| Offset | Size | What (as decoded from the dump) |
|---|---|---|
| `0x000000` | 0x6400 B | zeros (a black 80x160 frame; address 0 = "erase") |
| `0x006400` | 10x14 x10 | large digits 0-9 (stride `0x118`) |
| `0x006518` | 10x14 | the "1" used as the hundreds digit of 100 (= digit sprite 1) |
| `0x006EF0` | 16x14 | large "%" |
| `0x0070B0` | 80x160 | **home screen**: "POD" and "Battery" icons with empty gauge outlines |
| `0x00D4B0`, `0x00D5B4` | 10x13 | gauge bar segment, purple (battery) / blue (pod) |
| `0x08A6B8` | 80x160 x20 | puff animation, mode 1 **REGULAR** (stride `0x6400`; drawn from row 28 via `+0x1180`) |
| `0x00D6B8` | 80x160 x20 | puff animation, mode 2 **PULSE** |
| `0x1076B8` | 80x160 x20 | puff animation, mode 3 **SUPER PULSE** |
| `0x19D6B8`, `0x1846B8`, `0x1B66B8` | 80x160 x4 each | mode-select zoom-in: REGULAR / PULSE / SUPER PULSE |
| `0x1CF6B8` | 80x160 | "LOW BATTERY" warning |
| `0x1D5AB8` | 80x160 | "TIMEOUT" warning |
| `0x1DBEB8` | 80x160 | "POD NOT WORKING" warning |
| `0x1E22B8`, `0x1E3D98` | 80x43, 80x40 | "POD CHARGING", "POD DISCONNECTED" banners |
| `0x1E5698`, `0x1E5950` | 29x12, 46x15 | "⚡POD", "⚡Battery" labels |
| `0x1E5EB4` | 11x11 | small "%" |
| `0x1E5FA6` | 6x11 x10 | small digits 0-9 (stride `0x84`); `0x1E64CE` = "-" |

Data ends at `0x1E95E1`; the rest is erased `FF`. So the unit shows a full-colour
graphical UI, not "text only".

## Firmware review (static + live), 2026-09-29

> **Corrections from the C port, 2026-12-09 (`decomp/`, see `decomp/README.md` and
> `decomp/tools/notes_*.md`).** Every claim below was re-derived from the code and checked by
> emulator equivalence; hardware confirmation is still pending where noted.
>
> - **An external asset flash exists.** A 2 MB SPI NOR (P25Q16, JEDEC `85 60 15`) on SPI2 (PB6/PB7/PF0 AF pins, CS = PB8) holds
>   all graphics. `fill_rect`'s fifth argument is a NOR address, not an RGB colour; the blit task
>   DMAs NOR bytes straight into `SPI1->DR`. Only opcode 0x03 is used, which is why the RDID/SFDP
>   search found nothing. The "no asset ROM / procedural UI" conclusion below is wrong.
> - **LCD:** PA15 = CS, PB5 = D/C (swapped below). SPI1 MOSI = **PA12** (AF0 in `gpio_init`).
> - **`0x2000036C`** is the charge state (0/1/2), not mV. Battery mV = `0x200002D0`.
> - **ADC scan is backward** and the DMA buffer is 12 samples: `battery_read` averages the even
>   slots = **ch9/PB1**. The battery-vs-5.1 V pin assignment below may be inverted (probe needed).
> - **STOP gate is PA11** (charger status) high, not PA0. The boot screen (state 4) drives no GPIO.
> - Button: press > 5 ticks, release >= 10 ticks cycles the mode 1-2-3; "13" is a UI-state compare.
> - The pod frame parser does not clamp the percentage; the UART error callback leaves USART2 in
>   reset until the next sleep/wake (likely stock bug).


Method: function inventory from `push {..lr}` prologues + `bl` targets (231 functions),
call graph, then each subsystem read from the disassembly and cross-checked against live
RAM/registers. Tools: `tools/funcs.py`, `tools/gpio_census.py`.

### Architecture

Bare-metal superloop. **No RTOS**: `SVC` and `PendSV` vectors point at `bx lr` stubs.
**No bootloader** in flash: the reset vector goes straight into this image, and
nothing else in the array is executable. But `main()` (`0x0800020C`) copies the 48-word
vector table to `0x20000000` and sets **`VTOR = 0x20000000`** — the image is built
bootloader-ready (position-independent vector table) even though none is installed.
Startup: `Reset → SystemInit 0x08007EF0 (HSI trim halfword at 0x1FFF0F04: base 0x1FFF0F00 + 4) → __main
0x080000C0 (scatter-load: RW image 0x08009274, 0x6F8 B compressed by 0x080001B4; ZI
0x14A0 B) → main → app_main 0x08008D40` (never returns). Trim read: [decomp/src/fw.S:18034](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/fw.S#L18034); `app_main` entry: [decomp/src/fw.S:20075](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/fw.S#L20075) (`0x08008D38` is the literal pool of the function before it).

Stack: `0x20001B98`–`0x20002000` (1128 B). RAM `0x20000000`–`0x200000BF` is the vector
table copy; app variables start at `0x200000C0`.

### Interrupts (NVIC ISER = 0x10623400)

| IRQ | Vector | Role |
|---|---|---|
| 9 / 10 | `0x080022F9` | DMA1 CH1 / CH2-3 — SPI2 RX (flash) and SPI1 TX (display) for the flash → LCD blit |
| 12 | `0x08000445` | ADC — AWD/EOC; `HAL_ADC_IRQHandler`. The **AWD callback is an empty stub** (`0x08003110 = bx lr`). AWD is armed on ch9, HT=1755, but does nothing. |
| 13 | `0x080080C5` | TIM1 BRK/UP (TIM1 clocked, otherwise dormant) |
| 17 | `0x08005B69` | LPTIM1 |
| 21 | `0x08007FB1` | **TIM16, 250 Hz** → `HAL_TIM_IRQHandler` → `PeriodElapsed 0x08005414`: the 4 ms tick |
| 22 | `0x0800803D` | **TIM17, 10 kHz** → same callback → runs `pod_link_task 0x08008164` |
| 28 | `0x08008815` | **USART2 RX** — pod frame parser |
| 5/6/7 | `0x0800239D/23D9/2429` | EXTI0_1 / EXTI2_3 / EXTI4_15 — **enabled only around STOP** (wake sources), which is why EXTI looked unconfigured while running |
| SysTick | `0x08007BB1` | 1 ms `HAL_IncTick` (tick var `0x200006EC`) |

### Main loop (`app_main 0x08008D40`)

Init: `HAL_Init`, clocks (`0x08007B5C`), IWDG, NVM (`nvm_find_latest 0x08006B6C`),
then a **warm-restart path**: if `RCC_CSR` bit 29 (IWDGRSTF) is set *and* the RAM
record at `0x200010B0+0x20` still has magic `0x55AA55AA` / trailer `0x12345678`, the
gauge/mode/counters are restored from SRAM instead of flash. SRAM survives an IWDG
reset, so a watchdog trip is nearly invisible to the user. (Live: `0x200001F8 =
0x20000000` — **the last reset was an IWDG reset**. `DBGMCU` freeze is off, so any
debugger halt > ~4 s trips it; the first flash dump did.)

Per-iteration: `iwdg_kick` → if not suspended: `button_task 0x080019CC`,
`ui_housekeeping 0x08001024`, **`session_task 0x0800126C`** (1888 B, the largest
function: pod power on/off ×8, nvm load/save ×6, thresholds 0x5DC/0xBB8/0xD7A/0xDAC/
0xFBE/0x1036/0x10FE = 1500/3000/3450/3500/4030/4150/4350 mV), `pod_power_task
0x08000F1C` → then a **UI state switch** on `0x20000324`:

| state | handler | notes |
|---|---|---|
| 0 | `0x08007430` (1456 B) | home screen; owns the **sleep decision** |
| 1 | `0x0800623C` | screen with 3-colour bars (0xD6B8/0x8A6B8/0x1076B8) |
| 2 | `0x080024A0` | fill-only screen, `bl_on`, timing 750/5000 |
| 4 | `0x08006874` | **initial state at boot**; boot splash, then UI state 0 after 800 ticks; drives no GPIO ([decomp/src/ui.c:397](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/ui.c#L397)) |
| 7 | `0x0800714C` | timed screen (`tick/250`, `tick/25` phases) |
| 8 | `0x08000D34` | battery-% screen using the mV tables at `0x080091A0` |
| 3,5,6 | none | |

then every 8 loops: `battery_read()` (discarding samples < 2400 mV) → average, and a
60-tick inactivity check that forces state 2.

### Drawing — bitmaps streamed from the external flash

`draw_image(x,y,w,h,flash_addr) 0x0800295C` (82 call sites) fills a request
`{x,y,w,h,len=w*h*2,addr}` (`0x08002940`) and pushes it on a ring queue (`0x08006C84`).
The main loop's `blit_service 0x080028C4` pops one request per pass and runs
`blit_from_flash 0x0800278C`: LCD window, then a flash `03h` read DMA'd straight to the
panel (see the SPI2 section). `draw_number 0x08000A90` / `draw_digit 0x08000838` pick
**digit sprites by index** (`0x6400 + n*0x118`, `0x1E5FA6 + n*0x84`), and
`draw_bars 0x08000780` picks bar sprites. There is no font and no procedural drawing:
what the 2026-09-29 pass read as `fill_rect(..., rgb)` colour constants are flash
addresses, and the "6x11 segments" are 6x11 sprites.

Two byte paths to the panel exist: blocking (`0x08008C40/CE0`) and interrupt-driven
(`lcd_cmd 0x08005A84`, `lcd_data 0x08005AD4`, used by the LCD init).

Display control pins: **PA15 = CS, PB5 = DC, PB3 = SCK, PA12 = MOSI, PB4 = RESET**
(1-0-1 pulse in LCD init, held low in STOP). **PA4** is driven high by `bl_on 0x0800236C`
([decomp/src/display.c:633](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/display.c#L633); 11 callers: boot, wake, screen-on, STOP entry) but is **not the backlight**
(bench 2026-12-02: PA4 driven low, backlight stayed on); its load is unknown. PB0 and PF1 are driven
**high before STOP and low while running**.

### Pogo link — single-wire UART, 57600 8E1

* **Wire:** PA2 (USART2_TX, AF4) and PA3 (USART2_RX, AF4) are **one net** — driving PA2
  low as an output pulled PA3 low. Turnaround is done with pin modes, not HDSEL
  (`HAL_UART_Init` clears CR3.HDSEL): `0x0800844A` sets PA2=AF4/PA3=IN to transmit;
  `0x0800596A` sets PA2=IN/PA3=AF4 to listen. `rx_enable 0x2000016E` gates the ISR so
  the transmitter ignores its own echo.
* **Pod → battery, 13 bytes** (ISR `0x08008814`): `5C` header … byte 12 = `33`.
  Parsed fields: `[1]` = percentage (not clamped, [decomp/src/comms.c:246](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/comms.c#L246); `/10` → 0–10 bars; live copy
  `0x20000352`), `[2]` → `0x200002D4`, `[3..4]` 16-bit → `0x200002D4`, `[5..8]` 32-bit
  big-endian → `0x20000374` (pod identity; a change triggers `level = value /
  ((([9]<<8|[10]) - 150) * 500)` clamped 0–4 into `0x20000378` — a 5-step gauge),
  `[9..10]` 16-bit. Whole frame is copied to `0x20000818`. First valid frame sets
  bit 1 of `0x200001CC` (pod connected), zeroes `0x20000704` (pod struct) and the
  **idle counter `0x200002C0`**, and may switch UI state to 2. Inter-byte timeout
  counter `0x200000CA` is reset per byte. After each complete frame the ISR **disables
  RXNEIE and clears rx_enable**; the link task re-arms.
* **Battery → pod, 7 bytes** at `0x200007DC` via `HAL_UART_Transmit_IT 0x080059D8`
  from `pod_link_task 0x08008164` (runs from the 10 kHz TIM17 tick, 3-state):
  `[0]=0x80, [1]=0xC5, [2]=0x200007B4[26] + 0x20000368, [3]=mode 0x200001FD,
  [4]=pod_struct[8] | charger_flag, [5]=sum([1..4]) & 0xFF, [6]=0`. After TX it polls
  `ReadPin(PA2)` and a 50-tick guard before switching back to RX.
* **Live now:** USART2 CR1=0x342C (enabled), rx_enable=1, rx_count=0, frame buffer
  zero, tx buffer zero, pod struct zero, PA6=0 → **no pod attached, link idle**.

### Pod power switch — PA6

`pod_power_on 0x08002484`: `PA6=1`, `pod_struct[7]=1`. `pod_power_off 0x08002350`:
`PA6=0`, clears `[6..7]`. Called from `session_task` (6 off / 2 on) and
`pod_power_task 0x08000F1C`, which after asserting PA6 waits 50 ticks, then requires
**ch9 > 2400 mV for 50 consecutive ticks** before declaring the rail good, and
re-asserts every 3000 ticks. PA6 idles **low** (off) with nothing attached.

### Button — PA0, active low, internal pull-up

The board's single button is on **PA0**, switching to GND (`MX_GPIO_Init 0x08006694`
configures PA0 as input with pull-up; the pull-nudge test found no external pull).
While running it is sampled, not interrupt-driven: the 250 Hz tick (`0x08005414`)
keeps a pressed counter `0x200002AC` and a released counter `0x200002B0`, and
`button_task 0x080019CC` acts on them. In STOP it becomes **EXTI0, falling edge** (a
wake source). STOP entry is gated on **PA11** (charger status) reading high, not on PA0
([decomp/src/system.c:688](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/system.c#L688)).

What a press does: held for > 5 ticks (≈ 24 ms) = one click (`0x200002BC`), which
also zeroes the idle counter (keeps the screen awake). Once released for > 9 ticks
(≈ 40 ms), a single click **advances the output mode 1 → 2 → 3 → 1 = REGULAR → PULSE →
SUPER PULSE** (names from the flash artwork; `0x200001FD`,
saved to NVM, sent to the pod as TX byte 3) and shows the mode-select screen (UI
state 8, the 4-frame animations at `0x1846B8/0x19D6B8/0x1B66B8`). The click is
dropped unless state byte `0x2000035C` is 0, 4 or 8.

Not re-tested with a physical press in the 2026-12-01 session (nobody at the unit);
the assignment rests on the code plus the earlier pull-nudge test.

### "RX" pad = PA3 = the pogo data line

PA3 is `USART2_RX` (AF4) and PA2 (`USART2_TX`) is on the same net (driving PA2 low
pulled PA3 low), so the only UART signal on this PCB is the single-wire pod link.
The PCB photos (`photos/`) settle what "RX" is: it is the **silk label of one of the
three pogo pins**, which are marked **RX / GND / VIN2** (GND in the middle). So RX
is the pod data pin itself, not a test pad, with ESD2 and R39 next to it (ESD clamp
and, presumably, the series resistor). The trace from the pin to PA2/PA3 is not
visible in the photos and has not been buzzed out, but there is no other candidate.

It is not a debug console: the RX ISR (`0x08008814`) accepts only the 13-byte
`5C … 33` pod frame and the firmware prints nothing. What the pad is good for:

- sniffing / spoofing the pod protocol at **57600 8E1** (idle high). The battery sends
  its 7-byte `80 C5 …` frame, then listens for ≤ 30 ms. A pod announces itself by
  holding the line low for ≥ 2.1 ms (21 ticks of the 10 kHz link task); 5 ms after
  the falling edge the battery answers with a `00 C5 …` frame;
- in STOP it is the **EXTI3 wake source** (line activity wakes the battery);
- PA2/PA3 are also the pins the PY32 ROM bootloader's UART uses (USART1, AF1), so the
  same pad would be the factory ISP port if BOOT0 were asserted. BOOT0 has not been
  located on this PCB, and SWD is open anyway.

### Power management

`enter_stop 0x08007BB8` (872 B), called from the home screen when
**`idle_ctr 0x200002C0 ≥ 1900` (250 Hz ticks ≈ 7.6 s) or `0x200001E3 ≥ 11`**, unless
bit 6 of `0x200001CC` is set (live: set → sleep inhibited, consistent with being on
the bench/charger). Sequence: DeInit SPI1/SPI2/DMA/ADC/USART2/TIM16/TIM17; drop the
clock to HSI (`0x08007AE0`); GPIO to low-power + **EXTI wake sources** (`0x08005BD4`):
**PA0** (button, EXTI0_1), **PA2/PA3** (pod line activity, EXTI2_3 — the handler calls
`0x08008B7C` to re-arm the UART), **pin 11** (charger status, EXTI4_15 — its handler
clears the charger flag `0x200001E5`); LCD reset low, `bl_on()` = PA4 high ([decomp/src/system.c:537](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/system.c#L537); nothing
here switches a backlight off), PB0/PF1 high,
`pod_power_off`; then `HAL_PWR_EnterSTOPMode 0x08003DB0` (SLEEPDEEP + WFI). On wake:
IWDG kick, re-init everything, `bl_on`. LPTIM1 is clocked and configured
(CFGR=0xE00) but not running while awake; `enter_stop` arms it as a single-shot each STOP round ([decomp/src/system.c:685](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/system.c#L685)).
Display timeouts held in RAM: `0x2000037C` (7000 ms at init, 40000 live) and
`0x20000384` (36000 / 35000).

Note: throughout this session the unit was on USB (owner confirmed), which is why the
sleep-inhibit bit is set. The cell is **almost certainly LiHV** (owner) — so a 4.30 V
reading is a normal resting voltage and is *not* evidence of charging on its own. The
firmware agrees: the charging ladder tops out at **4320 mV** and `session_task` uses a
**4350 mV** constant, both meaningless for a 4.20 V chemistry.

**IWDG:** prescaler /32, reload 4000 → ≈3.9 s at LSI 32 kHz. Kicked by
`0x08003C54` (10 sites: main loop, before/after STOP, in long draws).

### NVM — 12 KB wear-levelled record store at 0x0800D000

Layout: header page `0x0800D000` = `{0x12344321, 0x0800D080}`; then **94 slots x 128 B**
(`0x0800D080`–`0x0800FFFF`). A record is 8 words:
`{0xAA55AA55, pct, mode, f3, f4, f5, f6, 0x12345678}`. `nvm_find_latest 0x08006B6C`
scans slots for the first `0xAA55AA55` and loads it (`nvm_load 0x08006AB8` → RAM copies
`0x20000450..0x20000464`, with `pct` clamped ≤100 and `mode` clamped to 0–3).
`nvm_write 0x080069A0`: unlock (`0x080039C4`, keys `0x45670123/0xCDEF89AB`), erase,
program a 128 B page with interrupts masked (`0x080026E4`: 32 words, PGSTRT on the
last), lock, verify. `nvm_format 0x08006A88` erases 3 pages and rewrites the header.

Field meaning from their RAM writers: `pct` ↔ `0x2000034C` (0–100, **decremented in
`0x08001F48`, incremented in `0x08001492/0x08001F8C`**, compared with +5/+10/+20
hysteresis in `0x08002034..70` — a **battery gauge percentage with hysteresis**, live
= 100 at 4.30 V); `mode` ↔ `0x200001FD` (0–3, goes into TX byte 3 → a user setting
sent to the pod, e.g. power level); `f3` ↔ `0x20000380`, `f4` ↔ `0x20000370`
(session/puff counters written in `session_task`), `f5/f6` written in `nvm_write`
itself and the sleep path (`0x08007954`). Live record: `{100, 1, 1115, 4156, 68,
1092}`; the older slot held `{99, 1, 610, 4156, 67, 1092}`.

### Battery tables (`0x080091A0`, used by the state-8 screen)

Five mV ladders: 21 entries 3570→4320 (0–100 % in 5 % steps, **charging curve**),
21 entries 3400→4100 (**discharge curve**), 11 entries 3507→4165 (0–10 bars),
5 entries 3600→4100, 6 entries 3500→4000. `0x08009180/0x08009220` are the HAL HSI
frequency tables (4/8/16/22.12/24 MHz), `0x08009234` the flash-timing trim addresses.

### Things that are NOT in this image

No bootloader, no RTOS, no font or bitmap assets (those are in the external flash),
no flash write/erase or RDID opcodes (read-only `03h` driver), no CRC use beyond the
clock enable, no I2C, no RTC use (the RTC is unclocked), no coil/heater control, no
PWM output of any kind.

## PCB (photos 2026-12-01, `photos/`, not in this repo)

Read off the silk and package markings; nothing here was probed.

- **U4 — Puya `F030EK48`**, 32-pin QFN: a PY32F030, as the register maps said.
- **U8 — `ETA6912`** (ETA Solutions) with inductor **L2**, next to the `B+1` battery
  pad and the USB-C connector J2: the switching charger / power-path stage. The
  datasheet has not been pulled, so whether it also boosts the cell onto VIN2 is open.
- **Three pogo pins: RX, GND, VIN2.** VIN2 is the pod power pin that PA6 switches
  (Q12, a SOT-23 beside the pins, is the likely switch). The name, the "POD CHARGING"
  artwork and the separate POD / Battery gauges on the home screen say the pod carries
  its own cell and this board charges it over VIN2.
- That makes **ADC ch9 (PB1) most likely the VIN2 rail** rather than VBUS — it is what
  `pod_power_task` checks after asserting PA6 — but this is still not measured.
- **Display** connects by a flex soldered/bonded at the top edge under a metal can.
- An 8-pin part at the far end from J2 (marking unreadable) is the P25Q16 candidate.
- ESD1 at the USB side, ESD2 at the RX pin. `B+1` / `B-1` are the cell pads.
- The button and the SWD pads are not on the visible side.

## Porting the `watch` app — feasibility

The app is `n32g031-tools/st7735-driver/watch/` (in the parent py32-board-tools workspace); the
Clio port itself (`watch/`) and `tools/stub/` are not in this repo, and not found anywhere in the parent py32-board-tools workspace.

**Verdict: feasible, and a slightly better host than the RAZ board it was written for.**
It is a port of the hardware layer (four small files), not of the application.

| Layer | RAZ TN9000 (current) | Clio pod | Work |
|---|---|---|---|
| MCU | Nations N32G031, M0, 64K/8K | PY32F030x8-class, M0+, 64K/8K | all register addresses change (GPIO `0x50000000`, G0-style RCC); same size budget — `watch_flash.bin` is 5.4 KB |
| Panel | ST7735, 80x160, col +24 | NV3023, 80x160, col +24, row 0 | same geometry, same `2A/2B/2C` + big-endian RGB565; replace init table with the stock NV3023 sequence, `MADCTL` base `0x00` instead of `0xC8` |
| Display bus | SPI1 mode 3, PB3/PB5, DC PB7, CS PA15, RST PB6 | SPI1 **mode 0**, PB3/**PA12**, DC **PB5**, CS PA15, RST **PB4** | pin table + CPOL/CPHA |
| Backlight | PA6, active low | **not identified** (PA4 is not it, bench 2026-12-02; PB0 / PF1 active-low rail enables are candidates) | find the pin first |
| RTC | STM32-style BCD calendar, DIVS coarse (833 ppm/step) + `RTC_CALIB` | **F1-style 32-bit seconds counter**, 20-bit prescaler, `BKP_RTCCR.CAL` | `rtc.c` rewrite (see below) |
| Wake / input | puff sensor on PA0 | **real button on PA0** (EXTI0 falling, pull-up) | simpler, and allows on-device time set |
| ADC | ch1 battery, ch12 temp, ch13 vref | battery on ch9 / PB1 or ch5 / PA5 (open; `battery_read` averages ch9, [decomp/src/power.c:171](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/power.c#L171)), `x6000>>12` = mV, ch11 temp, ch12 vref | `adc.c` rewrite (G0-style ADC, `CHSELR`) |
| Watchdog when RAM-injected | stock arms WWDG | stock arms **IWDG** (LSI, ≈3.9 s) | feed `0xAAAA`; `tools/stub` already does |
| Debug / flashing | Glasgow, SWD gated in STOP | Debugprobe + probe-rs `PY32F030x8`, RDP level 0 | works today; stock is restorable from `dumps/flash.bin` |

What carries over unchanged: all of `main.c`'s UI logic (colloquial time, confidence
tiers, scaled ProFont text), the font headers, the window/pixel-push half of
`st7735.c`, the RAM-inject workflow and the RAM mailbox protocol of `set_time.py`.

**RTC.** The stock firmware leaves the RTC unclocked, but it is there and it
works from the LSI: enabling it by debugger (`APBENR1.RTCAPBEN`, `PWR_CR1.DBP`,
`BDCR = RTCSEL_LSI | RTCEN`) made `RTC_CNT` advance 20 counts in 20.1 s at the reset
prescaler (32768), i.e. the LSI is within about 1 % of nominal. (Backup domain was
reset again afterwards.) The LSI is already running for the stock IWDG.
The F1-style RTC is a better fit for a crystal-less watch than the N32's: the
prescaler is 20 bits, so one step is 1/f_LSI ≈ **30 ppm** (vs 833 ppm), and
`BKP_RTCCR.CAL` (0-127, slows by n/2^20 ≈ 0.95 ppm each, 121 ppm range) covers the
gap, so the same measure-against-host / coarse + fine trim scheme applies: pick the
prescaler one step fast, slow it with CAL. The counter is plain seconds, so BCD
handling, the 12 h conversion and `rtc_days_since_set()` all get shorter. Alarm wake
from STOP is via EXTI line 19 (`RTC_IRQn` = 2), same structure as today. The backup
domain survives system reset and has no separate supply, exactly like the RAZ: time
is lost only when the cell is disconnected.

**RTC bench results, 2026-12-01** (`tools/stub/rtc_test.py`, debugger pokes; STOP via
the `stoptest.bin` RAM stub):

| Test | Result |
|---|---|
| Set time (F1 sequence: RTOFF, CNF, write PRL/CNT, clear CNF) | works; `CNT` loads and counts. PRL and ALR read back 0 (write-only) |
| LSI frequency | **32367-32423 Hz** over the session, 1.05-1.22 % below 32768 |
| LSI stability | **wanders by several hundred ppm within minutes, and it is the oscillator, not the measurement.** First measured with host-timed `probe-rs` reads (userspace); repeated with every sample timed by the **probe's own 1 MHz crystal counter** (CMSIS-DAP Test Domain Timer, `tools/stub/dap.py`): consecutive 10 s windows still span -11653 to -12452 ppm under stock, and -11636 to -12331 ppm under an idle stub, including a ~350 ppm step. Fit residual 4 ms rms against a 31 us quantum. The probe crystal itself reads a steady +98 to +100 ppm against the chrony-disciplined host in every run, so the timing chain is good to about 1 ppm. Cause of the wander (temperature, supply, charger) not investigated |
| Alarm | `ALRF` sets and NVIC pending bit 2 (`RTC_IRQn`) sets. `EXTI_PR` bit 19 stays 0, so the wake does not show in EXTI_PR |
| **STOP + alarm wake** | **works.** 1.68 s and 11.18 s asleep by the RTC's own count while SysTick advanced 10 ticks (HCLK stopped); wakes with PRIMASK set and only `RTC_IRQn` enabled in the NVIC, no handler needed. Same with `PWR_CR1.LPR` 0 or 1 |
| IWDG vs long sleeps | stock's 3.9 s IWDG can be stretched at run time to /256, reload 0xFFF (about 32 s); the 11 s sleep survived on that. A RAM-injected watch must wake at least that often; a flashed one never starts the IWDG (option-byte hardware-watchdog bit not checked) |
| `BKP_RTCCR.CAL` | a plain write is ignored (reads 0); **written inside CNF it reads back**. Its ~121 ppm effect could not be separated from the LSI wander in 100 s windows |
| System reset | `BDCR`, `CNT`, `CRH`, `PWR_CR1.DBP` all survive SYSRESETREQ and the counter keeps running under the stock firmware (which only drops `RTCAPBEN`) |

Consequences for the port: the per-minute alarm wake from STOP that `watch` is built
around is available as-is. The trim target is PRL of about 32400 rather than 32767,
and the 30 ppm prescaler step is already finer than the oscillator's short-term
stability, so CAL is optional. Timekeeping quality will be set by LSI
temperature behaviour, which the app's confidence tiers already model; a long
baseline is the next measurement: `watch/watch.py status` prints watch-minus-host
seconds since the last `settime`. Two more findings from the port: SWD memory access
is dead during STOP (DP answers, AP WAITs) and `DBG_STOP` breaks sleeping; and a
SysTick exception left pending by stock makes WFI return at once until
`ICSR.PENDSTCLR` is written.

**Things this board adds:** a button (wake on demand; long-press to set time without
a host), a charger-present input (PA11), a VTOR (real interrupt handlers are possible
from a RAM image, though the "never take interrupts" trick still works), and a 2 MB
SPI flash on SPI2 with a known read path — room for a large font or bitmaps. Writing
it is untested (the stock firmware never does) and would destroy stock artwork unless
restored from `dumps/ext_flash.bin`.

**Open risks, in order:**

1. ~~Landscape orientation is unverified.~~ **Resolved 2026-12-01:** `MADCTL=60`,
   160x80, offsets x 0 / y 24 (see the test-pattern section); `MADCTL=A0` for the
   other way up is unchecked.
2. **Sleep current.** PB0, PF1 and PA8 are driven around STOP but which rail each
   gates is not known. Copying the stock pre-STOP pin state (`0x08005BD4`) verbatim
   is the safe start; stock also parks PA13/PA14 as pulled-down inputs in STOP
   (`0x08006D20`), which is why SWD drops when the stock unit sleeps off-charger.
3. **Form factor.** This is the battery half of a pod system: PA6 switches power to
   the pogo pins and must stay low; the cell is unprotected LiHV.
4. **`st7735_delay_ms` and SPI clock** assume 48 MHz; the PY32 reaches it as HSI 24 MHz
   x2 PLL (stock does), or run at 24 MHz and halve the loop constant.

**Effort:** `board.c` (clock, pins, backlight), `st7735.c` (pins, mode, NV3023 init),
`rtc.c`, `adc.c`, plus the address block at the top of `main.c` (NVIC is common;
PWR/EXTI/GPIO differ) and `set_time.py`'s register math. No toolchain or workflow
change. A sensible first milestone is the colour-bar pattern as a RAM image through
the existing inject path, which exercises everything except the RTC.

## Live pin map (union over 18 settled frames)

| Pin | Mode | Notes |
|---|---|---|
| PA0 | IN, pull-up | **button** (active low; sampled at 250 Hz, EXTI0 wake in STOP) |
| PA1 | AN | |
| PA2 | IN | **USART2_TX (AF4 when transmitting)** — same net as PA3 |
| PA3 | AF4 | **USART2_RX** — pogo data wire; the pogo pin silk-screened "RX" |
| PA4 | OUT, high | driven high by `bl_on` ([decomp/src/display.c:633](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/display.c#L633)); **not the backlight** (bench 2026-12-02); load unknown |
| PA5 | AN | **ADC ch5**: battery or the ≈5.1 V node (open; the backward scan makes `battery_read` average ch9, [decomp/src/power.c:171](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/power.c#L171)) |
| PA6 | OUT, low | **pod power switch** (`pod_power_on/off`), low = off |
| PA7–PA10 | AN | |
| PA8 | OUT, low | driven low at boot and before STOP; purpose unknown |
| PA11 | IN, pull-up | **charger/USB present, active low** (61 consecutive low samples → charging UI; EXTI11 falling-edge wake) |
| PA12 | AF0 | **SPI1_MOSI → display SDA** |
| PA13 | AF0 | **SWDIO — debug, not a board feature** |
| PA14 | AF0 | **SWCLK — debug, not a board feature** |
| PA15 | OUT | **display CS** (active low) |
| PB0 | OUT, low | high in STOP, low in run — active-low enable (display/flash supply?) |
| PB1 | AN | **ADC ch9**: the channel `battery_read` averages ([decomp/src/power.c:171](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/power.c#L171)); the live read put ≈5.1 V on it under the forward-scan assumption. Which pin is battery vs ≈5.1 V needs a probe |
| PB2 | AN | |
| PB3 | AF0 | **SPI1_SCK** |
| PB4 | OUT, high | **LCD RESET** (1-0-1 at init, low in STOP) |
| PB5 | OUT | **display DC** (0 = command) |
| PB6 | AF3 | **SPI2_MISO ← P25Q16 DO** |
| PB7 | AF1 | **SPI2_MOSI → P25Q16 DI** |
| PB8 | OUT | **P25Q16 CS** (active low) |
| PB9–PB15 | IN | unused |
| PF0 | AF3 | **SPI2_SCK → P25Q16 CLK** |
| PF1 | OUT, low | same pattern as PB0 |
| PF2, PF3 | AN | |
| PF4, PF5 | IN | |

## Safety

- **PA6 switches power to the daughter board (coil + its MCU).** Do not drive PA6
  high on the bench with a daughter board attached; the daughter MCU decides when to
  fire the coil, and powering it is the only thing this board does to enable that.
- PB0/PF1/PB8 remain partially characterised — do not drive them.
- **Halting the core for more than ~4 s trips the IWDG** (no DBGMCU freeze). The
  firmware recovers via the SRAM warm-restore path, but expect a reset.
- Cells in these units have no protection circuitry, and this one is **LiHV (≈4.35 V
  full)**. Remove the cartridge before flashing or bench work.

## Lessons learned — hardware

What this board taught that transfers to the next one. Process mistakes are in
"Errors made and corrected"; this is about the silicon and the product.

1. **One die, two register-map families.** RCC and the peripheral map are
   STM32G0-style (`APBENR1/2` at `+0x3C/+0x40`; TIM16/TIM17 at `0x40014400/800`),
   but the USART is F1-style (`SR/DR/BRR/CR1` at `+0/+4/+8/+0xC`). Decoding either
   with the other family's offsets produces confident nonsense (zero enables while
   peripherals run; "UART disabled" while it is receiving). Pin the layout from
   something the firmware does — its ISR reads status at `+0` and data at `+4`.
2. **SYSCLK comes from `SysTick RVR`.** `47999` ⇒ 48 MHz in one read; timer-delta
   measurement over GDB is unusable.
3. **The IWDG runs while halted** (no DBGMCU freeze, ≈3.9 s period). The chip reset
   under the first dump; the firmware warm-restored from SRAM (`IWDGRSTF` + RAM
   magic) and it was only visible in the reset-flags register.
4. **Sizes are measured, not looked up:** 64 KB flash by the `0xFF → 0x00` edge,
   8 KB SRAM by marker walk with an aliasing check.
5. **The pogo bus is a single-wire UART on the TX *and* RX pins of one USART.**
   PA2/PA3 are one net (driving PA2 low pulled PA3 low). Turnaround is by pin-mode
   swap, not HDSEL; RX is gated during TX. 57600 8E1; frames `5C … 33` in and
   `80 C5 … sum8 00` out.
6. **The heater is not here.** Coil + puff sensor + their MCU are on the daughter
   board; this board's only heater-relevant line is the **PA6 power switch**. No
   PWM exists anywhere. The safety focus moves from "gate pins" to "the pin that
   powers the other MCU".
7. **ADC: read the DMA buffer, never `DR`; identify slots from the scan direction.** Two
   scanned channels alternate into `DR`; the 12-slot ring holds them in a fixed order, and
   `CFGR1.SCANDIR` (backward here) decides which channel is the even slot. Scale
   comes from the firmware's own constant (`×6000>>12` ⇒ mV, ≈1.82:1 divider).
8. **The cell is LiHV.** 4.30 V at rest is normal; the firmware's ladders end at
   4320/4350 mV. Don't read 4.3 V as "charging" on this class.
9. **ch9 ≈5.1 V while on USB is not yet VBUS.** A boosted pogo rail reads the same.
   Only a Glasgow-controlled input-rail sweep settles it — left open on purpose.
10. **Display is an NV3023, not ST7735 — and the panel will tell you.** CASET/RASET/
    RAMWR plus a +24 offset is common to all 80x160 parts; the `0xFF A5` unlock hints
    at the family, but `RDDID` read back over the bidirectional SDA line (`33 30 23`)
    settles it in one transaction. Control pins: PA15 CS, PB5 DC, PB3 SCK, PA12 SDA,
    PB4 RESET. PA4 is driven high by `bl_on` but is not the backlight (bench 2026-12-02).
11. **There IS an asset store** (retraction of the earlier lesson). A 2 MB P25Q16 on
    SPI2 holds every pixel the unit shows. The earlier "no flash" argument stacked
    three weak negatives: an opcode search that could only find `9F/AB/90/5A` (the
    driver is read-only `03h`), an AF census that did not look the AF numbers up
    (PF0/PB6/PB7 *are* SPI2 SCK/MISO/MOSI), and a second-hand "text only" description
    of the screen. **A function called 82 times with a 21-bit "colour" is not
    `fill_rect`.** Ask the bus (JEDEC ID) before arguing a part out of existence.
12. **NVM is a 12 KB wear-levelled record store at the top of flash** (header
    `12344321` + pointer, 94 × 128 B slots, `AA55AA55 … 12345678` records). The
    battery percentage is persisted with hysteresis; expect this on anything with
    a gauge that must not jump after reset.
13. **EXTI can look unused on a running snapshot** when it is only configured
    around STOP. The wake sources (PA0 button, PA2/PA3 line activity, PA11 charger)
    were only visible in the sleep-entry code and the EXTI IRQ handlers.
14. **`VTOR` pointing at SRAM with no bootloader present** is a build convention,
    not evidence of a second stage — check the reset vector and the flash content
    before assuming a loader.
15. **Pull-resistor nudging is a high-impedance-only test.** It named the button
    and cleared PA4/PB4 of external loads here, and could not touch a battery
    divider on the previous board. Same test, opposite usefulness, by node
    impedance.

## Errors made and corrected

Recorded so they are not repeated:

1. **"USART2 is disabled (UE=0)."** Wrong — and the *original* half-duplex guess was
   right. The USART on this part has the **F1-style register map** (`SR +0`, `DR +4`,
   `BRR +8`, `CR1 +0xC`). What was read as "CR1=0xD0" is `SR` (TXE|TC|IDLE), and
   `+0x0C = 0x342C` is CR1 with **UE=1, M=1, PCE=1, RXNEIE, TE, RE**. `+0x08 = 0x341 =
   833` → 48 MHz/833 = **57.6 kbaud**. USART2 is live, **57600 8E1**, RX-interrupt
   driven. See Firmware review.
2. **"PA3 toggles IN⇄AF, so it's a half-duplex line turning around."** Half right. The
   one-time transition in frames 0–1 was startup, but the firmware *does* turn the
   line around by swapping pin modes: PA2 → AF4 (TX) + PA3 → IN to transmit, then
   PA2 → IN + PA3 → AF4 (RX) to listen. PA2 and PA3 are the **same net** (driving
   PA2 low pulled PA3 low).
3. **"The 160x160 loop is a framebuffer flush from `0x20001768`."** Wrong. The byte
   sent is loaded from `[sp,#4]` which is set to 0 and never incremented — it is a
   **clear-to-black**, and `0x20001768` is the 4-byte command-parameter buffer, not a
   framebuffer.
4. **"GPIOA is unused"** (from the literal census). Wrong — the known literal-pool
   blind spot. GPIOA is built inline as `movs r0,#5; lsls r0,#28` at `0x08001EAA` and
   elsewhere. My first pattern scan missed it because it only stepped word-aligned
   offsets. `IOPENR=0x23` proves GPIOA is clocked.
5. **Peripheral-literal census with a loose address range** produced mostly false hits
   from unaligned code bytes. Only exact word-aligned base matches are meaningful.
6. **Averaging raw `ADC_DR` across frames.** Meaningless — two channels alternate into
   one register. Had to go to the DMA buffer.
7. **RCC enable-register offsets** were read at `+0x14/+0x18/+0x1C` (zeros while SPI and
   ADC ran), then at `+0x34/+0x38/+0x3C` with the wrong names. The G0 layout is
   `IOPENR +0x34`, `AHBENR +0x38`, `APBENR1 +0x3C`, `APBENR2 +0x40`.
8. **Timers labelled TIM14/TIM15** — they are TIM16/TIM17 (G0 map), which is what
   their IRQ vectors (21/22) said all along.
9. **"SPI2 is the pogo data bus", then "SPI2 is unmuxed so the bus is bit-banged".**
   Neither; the bus is USART2 on PA2/PA3, which the very first snapshot showed in AF4.
10. **Display called ST7735** from a shared command set; it is NV3023-family.
11. **Pool-extraction regex matched 7 hex digits after the leading `8`** (pool
    addresses have 6), so two rounds of "pools: []" and an empty increment search were
    silent false negatives. Verified tooling on a known hit before trusting a null.
12. **First GPIO census walked backwards** and applied `lsls` before seeing the `movs`,
    printing GPIOA as `0x5`. Rewritten to simulate forward from the window start.

13. **"No external flash; SPI2 has no pins muxed out."** Wrong. PF0 (AF3) / PB7 (AF1) /
    PB6 (AF3) are SPI2 SCK/MOSI/MISO on this part and PB8 is the chip select; a Puya
    P25Q16 answers `85 60 15` there. The AF numbers were never checked against the
    pin-mux table, and the "CS candidates" that were pull-tested (PA4, PB4) were the
    wrong pins.
14. **"The UI is drawn procedurally from `fill_rect`; digits are seven-segment
    rectangles; colours are 24-bit RGB constants."** Wrong. `0x0800295C` is
    `draw_image(x,y,w,h,flash_addr)`; the "colours" are flash offsets and the
    rectangles are sprites. `0x08002940` is a request-struct setter, not an RGB
    converter.
15. **"PB5 = CS, PA15 = DC."** Swapped. `lcd_cmd`/`lcd_data` differ in the **PB5**
    level (0/1) and both pulse **PA15** low around the byte; PA15 stays low and PB5
    high for a whole pixel stream. Confirmed live: the ID read only works with
    PA15 as CS.
16. **"SPI1 MOSI is PB6 or PB7."** Neither; it is **PA12** (AF0), which the pin table
    had listed as "AF0, purpose unknown".
17. **"The device shows only text."** It shows 80x160 colour artwork and animations.
    An owner's description of a screen is not a measurement.

## Open questions

- **Coil/heater drive** — resolved: not on this board. The coil, puff sensor and their
  MCU are on the pogo-connected daughter board (owner's information, consistent with
  everything found: no PWM, no gate, and a UART link that carries pod status).
- **Pogo pin mapping** — data pin = PA2/PA3 single-wire UART (established). The
  switched-power pin is controlled by **PA6** via `pod_power_on/off()` (established from
  code); whether PA6 drives a FET directly or an enable is not known. Ground is the third.
- **Where display assets come from** — resolved: external P25Q16 on SPI2, dumped
  (`dumps/ext_flash.bin`, not in this repo).
- **Battery vs ≈5.1 V channel — UNCONFIRMED.** Live, the odd DMA slots read ≈5.1 V and the
  even ones ≈4.29 V. The code scans backward ([decomp/src/power.c:67](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/power.c#L67)), so even = ch9 / PB1
  and `battery_read` averages ch9; the 2026-09-29 pass assumed the opposite. Only a probe on
  PA5 / PB1 settles which pin is which. For the ≈5.1 V node: the unit **was on USB for the whole
  session** (owner confirmed), so VBUS is the natural candidate, but that is
  correlation only: a boosted pogo rail would read the same while the charger is
  present, and the pod task's "ch9 > 2400 mV after asserting PA6" check fits either.
  **To close:** power the unit from a Glasgow-controlled rail instead of USB and step
  it (e.g. 4.5 → 5.5 V); if ch9 tracks the rail it is VBUS sense, if it holds it is a
  regulated pogo rail. Not done yet — do not treat ch9 = VBUS as established.
- **PA3 AF4** — resolved: USART2_RX.
- **SPI1 MOSI** — resolved: PA12.
- **Display controller exact part** — resolved: NV3023 (`RDDID = 33 30 23`).
- **"RX"** — resolved from the photos: it is the pogo data pin's silk label (RX / GND / VIN2).
- **ETA6912 role** — charger only, or also the VIN2 boost? Needs the datasheet or a scope.
- **PB0, PF1, PA8** — driven as outputs around STOP; which rail each gates is unknown.
- **BOOT0** — not located (only matters for UART ISP; SWD is open).
- **PA4** — driven high by `bl_on` ([decomp/src/display.c:633](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/display.c#L633)), including on the way into STOP, but
  not the backlight (bench 2026-12-02). What it powers, and which pin does switch the backlight, is open.

## Tools

- `tools/snapshot.gdb` — one-shot peripheral + GPIO dump
- `tools/oneframe.gdb` — single settled frame; run in a shell loop for N frames
- `tools/funcs.py` — function inventory (prologues + `bl` targets) and call graph
  from the objdump listing; writes `cg.json` used by the review scripts
- `tools/gpio_census.py [lo hi]` — every `gpio_write(port,mask,level)` and
  `HAL_GPIO_Init(port,{pin,mode,pull})` call site with arguments resolved by
  forward-simulating the preceding instructions (handles the inline GPIOA idiom)
- `tools/frames.py` — pyrsp version, **does not work with this BMP**: pyrsp's attach
  expects a bare `T05` and this probe returns `T05thread:1;`. Kept for reference.

- `tools/stub/` — **RAM stub + host driver** (2026-12-01; not in this repo, and not found anywhere in the parent py32-board-tools workspace). `stub.c` is a ~1 KB image
  loaded at `0x20000100` that masks interrupts, feeds the IWDG, and serves a mailbox
  (`0x20000BE0`, 4 KB buffer at `0x20000C00`): raw SPI-flash transactions, `03h`
  reads with a checksum, and bit-banged display register reads. `clio_stub.py
  inject|ids|reset` drives it (inject goes through a throwaway `probe-rs gdb`
  server; everything after is plain non-halting `probe-rs read/write`).
  `dump_ext.py OUT 0x200000` dumps the flash (~4.5 min); `extract_assets.py` cuts
  the dump into PNGs. `clio_stub.py reset` returns to stock firmware.
  `lcdtest.c` / `lcdtest.py` — display test image and orientation workflow, see the
  Display section.
  `rtc_test.py` (status / on / rate / prl / cal / alarm / stop / mark / drift / off)
  and `stoptest.c` — RTC and STOP-wake bench tests, see the porting section.
  `dap.py` — minimal CMSIS-DAP v2 SWD client over pyusb: one persistent session
  (sub-millisecond memory access, no halt) and probe-side timestamps per transfer.
- `watch/` — **the watch app ported and running as a RAM image** (not in this repo, and not found anywhere in the parent py32-board-tools workspace).
  The upstream N32G031 app is `n32g031-tools/st7735-driver/watch/` (in the parent py32-board-tools workspace).
  `watch_mock.py OUT.png [HH:MM] [--tier ...]` renders the `watch` time screen
  pixel-for-pixel (font header and word tables read from `n32g031-tools/st7735-driver`), for
  `lcdtest.py image OUT.png -o 5`.
- Ghidra headless (`-processor ARM:LE:32:Cortex`, base `0x08000000`) decompiles this
  image well once functions are seeded from the vector table and every `push {..,lr}`;
  the switch-dispatched UI state handlers and the ISRs are not found by auto-analysis.

Transport, 2026-12-01: Raspberry Pi Debugprobe (CMSIS-DAP) with probe-rs 0.32,
`--chip PY32F030x8`. `probe-rs read/write` attach **without halting**, so registers
and RAM can be read while the firmware runs and the IWDG never notices.

Transport, 2026-09-29: Black Magic Probe (ESP32-C6, v1.6.1-107) on `/dev/cu.usbmodem1101`.
Note several other `/dev/cu.usbmodem*` devices are present; only 1101 is the BMP.

Capturing frames via `continue &` + `interrupt` in a single GDB session races
("Cannot execute this command while the target is running"). Use N independent
short GDB invocations instead.

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md | SystemInit reads trim at `0x1FFF0F00` | reads the halfword at `0x1FFF0F04` (literal base `0x1FFF0F00`, `ldrh [r1,#4]`) | [decomp/src/fw.S:18034](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/fw.S#L18034) |
| 2026-12-16 | README.md | `app_main 0x08008D38` | `app_main 0x08008D40` (`0x08008D38` is a literal pool word) | [decomp/src/fw.S:20075](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/fw.S#L20075) |
| 2026-12-16 | README.md | PA4 = backlight / panel enable (with "contradicted" markers) | PA4 is driven high by `bl_on`, also before STOP; not the backlight; load unknown | [decomp/src/display.c:633](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/display.c#L633); bench test 2026-12-02 (Display wiring table) |
| 2026-12-16 | README.md | watch-port table: backlight PA4 active high | backlight pin not identified | bench test 2026-12-02 |
| 2026-12-16 | README.md | firmware-review corrections box: 4 MB SPI NOR | 2 MB P25Q16 (JEDEC `85 60 15`); `0x3FFFFF` is the firmware's 22-bit address mask | JEDEC read (SPI2 section); [decomp/include/display.h:114](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/include/display.h#L114) |
| 2026-12-16 | README.md | ADC: even DMA slots = ch5 / PA5, 11-slot buffer (with "superseded" markers) | backward scan: even slots = ch9 / PB1, 12-slot ring; which pin is the battery stays open | [decomp/src/power.c:67](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/power.c#L67), [decomp/include/power.h:89](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/include/power.h#L89), [decomp/src/power.c:171](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/power.c#L171) |
| 2026-12-16 | README.md | button: STOP not entered while PA0 held | STOP is gated on PA11 reading high | [decomp/src/system.c:688](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/system.c#L688) |
| 2026-12-16 | README.md | STOP entry: "backlight off" | `bl_on()` (PA4 high); nothing switches a backlight off | [decomp/src/system.c:537](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/system.c#L537) |
| 2026-12-16 | README.md | UI state 4 drops PB0/PF1 low and reads a pin | boot splash, no GPIO writes | [decomp/src/ui.c:397](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/ui.c#L397) |
| 2026-12-16 | README.md | pod frame `[1]` percentage clamped ≤100 | not clamped | [decomp/src/comms.c:246](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/comms.c#L246) |
| 2026-12-16 | README.md | LPTIM1 "possibly an unused periodic wake" | armed single-shot in every STOP round | [decomp/src/system.c:685](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/system.c#L685) |
| 2026-12-16 | README.md | MCU "unmarked" | U4 marked Puya `F030EK48` | PCB photos 2026-12-01 (PCB section) |
| 2026-12-16 | README.md | `photos/`, `tools/stub/`, `watch/`, `dumps/ext_flash.bin` referenced as present; `../st7735-driver` | marked "not in this repo" (not found in the parent workspace either); upstream watch app named as `n32g031-tools/st7735-driver/watch/` | workspace search 2026-12-16 |
| 2026-12-16 | decomp/README.md | 4 MB SPI NOR; PA4 = backlight | 2 MB P25Q16; PA4 driven by `bl_on`, not the backlight | JEDEC `85 60 15`; bench 2026-12-02 |
| 2026-12-16 | decomp/tools/notes_display.md | `0x003FFFFF` mask ⇒ 4 MB device (W25Q32 class); PA4 = backlight / panel supply | mask is 22 address bits; device is a 2 MB P25Q16; PA4 not the backlight | JEDEC `85 60 15`; [decomp/include/display.h:114](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/include/display.h#L114); bench 2026-12-02 |
| 2026-12-16 | decomp/tools/notes_system.md | PA4 = backlight/LCD power; "backlight stays powered in STOP" | PA4 load unknown (not the backlight) | bench 2026-12-02; [decomp/src/system.c:537](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/system.c#L537) |
