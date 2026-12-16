# Display path (src/lcd.c) — RAZ XD0007, N32G031

> **Checked against `../../XD0007_BOARD.md` (2026-12-16):** the ms counter `ram_078` and the bus-watchdog counter
> `ram_058` are incremented once per 1.008 ms fast tick ([decomp/src/system.c:853](https://github.com/power-collective/BOARD-NOTES/blob/main/raz-xd0007/decomp/src/system.c#L853)), so the
> times in this note are already right; no ×2 correction applies. PB2 plays no part in the display path.

Static analysis of the stock code (variants a, g1, w), checked by emulator equivalence tests.
Addresses are image-a addresses.

## Hardware

| Signal | Pin | Configured by | Notes |
|---|---|---|---|
| LCD SCK | PB3 | fn_08002ec0: AF0 push-pull | SPI1_SCK |
| LCD MOSI (SDA) | PB5 | fn_08002ec0: AF0 push-pull | SPI1_MOSI. No MISO: the panel is write-only |
| LCD CS | PA15 | fn_08002ec0: GPIO push-pull | active low, driven by software (SPI NSS is software) |
| LCD D/C | PB7 | fn_08002e94: GPIO push-pull | low = command, high = parameters/pixels |
| LCD RESET | PB6 | fn_08002e94: GPIO push-pull | active low |
| Flash CS | PA8 | (xflash module) | external NOR CS, driven low/high in this module's blit path |

* **SPI1** (fn_08002f9c): master, 2-line full duplex, CPOL=1 / CPHA=1 (**mode 3**), software NSS, prescaler
  **/4** (12 MHz at PCLK 48 MHz), MSB first, CRC poly 7 (CRC off). Frame size **8 bit**, switched to **16 bit**
  only for solid fills. fn_08002f9c raises CS (PA15) every time it is called.
* **DMA** channel use (all "high" priority, normal mode, polled, no interrupts):
  * CH5 = SPI1_TX (remap 0x0D): every byte to the panel, also single command bytes.
  * CH3 = SPI2_RX (remap 0x10): external-flash data into RAM.
  * CH4 = SPI2_TX (remap 0x0F): clocks dummy bytes (from 0x20000110, no increment) while CH3 receives.
  * DMA_Channel3_4_IRQHandler only clears TC3; nothing in this module enables DMA interrupts.
* **Bus watchdog**: every DMA/SPI poll is preceded by `ram_058 = 0`. ram_058 is incremented by the tick ISR,
  and the vendor-modified DMA_GetFlagStatus / SPI_I2S_GetStatus perform NVIC_SystemReset when it exceeds 50.
  A transfer that hangs for ~50 ticks therefore resets the MCU.
* Power-down (fn_08002f24): SPI1 off, de-initialised, SPI1 clock off, PB3/PB5/PA15 set to input. The stock code
  never initialises the GPIO_InitType here, so pull, speed, current and alternate come from stale stack words.
  The C port keeps this with a naked wrapper. PB6/PB7 are not touched.

## Panel geometry and pixel format

* 80 × 160 portrait, RGB565, **big-endian on the wire** (high byte first). Images in the NOR are raw byte streams
  sent as they are.
* Address window (fn_08001c24): `2A 00 (x+24) 00 (x+24+w-1)`, `2B 00 y 00 (y+h-1)`, `2C`. Only the low byte of
  each coordinate is sent, so the high bytes are always 00. **Column offset 24, row offset 0**, in all three
  variants (the function is shared).
* Consistency check: the ST7735S (132×162 GRAM) runs with MADCTL MX=MY=1, so logical columns 24..103 land on
  GRAM columns 28..107 and rows 0..159 on GRAM rows 161..2. The w panel uses MADCTL 0x08 (no mirroring) with the
  same offsets, so columns 24..103 fall exactly in the middle of a 128-column GRAM, (128−80)/2 = 24. That fits
  a 128×160 controller such as the NV3023. This is an inference from the numbers.

## Panel init sequences (fn_08002468)

Both are sent after RESET, CS low, `11` (SLPOUT) and a delay. After them come `29` (DISPON), `2C` (RAMWR)
and a black full-screen fill (fn_0800261c: blocking, delays 5/5/10 ms around RESET, 120 ms after SLPOUT,
10 ms after DISPON. fn_08002698: the same steps as a non-blocking state machine with longer waits, see below).

### Variants a and g1: Sitronix ST7735S (identical bytes)

Evidence: B1–B5 / C0–C5 / E0–E1 are the ST7735 frame-rate, power and gamma command set, with ST7735-sized
parameter blocks (B3 = 6 bytes, E0/E1 = 16 bytes each). No bank unlock is needed.

| Cmd | Data | Meaning |
|---|---|---|
| B1 | 05 3A 3A | FRMCTR1, normal mode: RTNA=5, FPA=0x3A, BPA=0x3A |
| B2 | 05 3A 3A | FRMCTR2, idle mode |
| B3 | 05 3A 3A 05 3A 3A | FRMCTR3, partial mode (dot inversion part, column inversion part) |
| B4 | 03 | INVCTR: column inversion in partial and idle modes. Drive scheme only, not colour inversion |
| C0 | 0E 0E 04 | PWCTR1: AVDD/GVDD, GVCL, mode (AUTO) |
| C1 | 06 | PWCTR2: VGH/VGL |
| C2 | 0D 00 | PWCTR3 (normal mode op-amp current / boost) |
| C3 | 8D 2A | PWCTR4 (idle) |
| C4 | 8D EE | PWCTR5 (partial) |
| C5 | 03 | VMCTR1: VCOM |
| 36 | C8 | MADCTL = MY \| MX \| BGR (rotated 180°, BGR panel) |
| E0 | 10 0E 02 03 0E 07 02 07 0A 12 27 37 00 0D 0E 10 | GMCTRP1, positive gamma |
| E1 | 10 0E 03 03 0F 06 02 08 0A 13 26 36 00 0D 0E 10 | GMCTRN1, negative gamma |
| 3A | 05 | COLMOD: 16 bit/pixel |

There is no INVON (21) or INVOFF (20) command, so the panel keeps its power-on default (inversion off). There
is no CASET/RASET in the init, and no NORON (13).

### Variant w: NewVision NV3023 (different panel)

Evidence: the sequence opens a manufacturer register bank with `FF A5` and closes it with `FF 00`, and in
between writes single-byte registers 0x3E, 0x82, 0x98, 0x63/0x64, 0xB4/0xB5, 0x83–0x89, 0x93, 0x96, 0xC3,
0xE6, 0x99 and two 16-register gamma blocks, 0x70–0x7F and 0xA0–0xAF. This structure and these register
numbers are those of the NV3023 vendor init code used with 0.96" 80×160 modules (recalled from that code, not
checked against a datasheet; NewVision does not publish a full register map). The 128-column fit above agrees.
Not an ST7735: on an ST7735, `FF` is not a command and `70`–`7F` / `A0`–`AF` are undefined.

| Cmd | Data | Meaning (DCS where standard; otherwise vendor register, function as named in vendor code / unknown) |
|---|---|---|
| FF | A5 | open the manufacturer command bank |
| 3E | 09 | vendor (in vendor code: "interface/RGB mode") |
| 3A | 65 | COLMOD: DBI bits[2:0]=101 → **16 bit/pixel** over SPI (bits[6:4]=110: 18-bit RGB interface, unused) |
| 82 | 00 | vendor |
| 98 | 00 | vendor |
| 63 | 0F | vendor (power) |
| 64 | 0F | vendor (power) |
| B4 | 34 | vendor (not ST7735 INVCTR) |
| B5 | 30 | vendor |
| 83 | 03 | vendor |
| 86 | 04 | vendor |
| 87 | 16 | vendor |
| 88 | 2F | vendor |
| 89 | 29 | vendor |
| 93 | 63 | vendor |
| 96 | 81 | vendor |
| C3 | 11 | vendor (VCOM in vendor code) |
| E6 | 00 | vendor |
| 99 | 01 | vendor |
| 70..7F | 07 21 15 0F 16 18 2E 0A 07 3A 04 09 0E 1B 20 08 | gamma block 1 (positive), one register per byte |
| A0..AF | 30 2F 0D 13 0D 23 42 07 09 3D 09 12 09 04 29 07 | gamma block 2 (negative), one register per byte |
| FF | 00 | close the bank |
| 11 | – | SLPOUT again (the caller already sent it and waited); no delay follows |
| 36 | 08 | MADCTL = BGR only (no MX/MY: the w glass is mounted 180° relative to a/g1, or its GRAM scans the other way) |

There is no INVON/INVOFF here either. After this the caller sends `29` DISPON and `2C`. Pixel format,
byte order, SPI mode and the window offsets (col +24, row 0) are the same as for the ST7735S.

**Minimal sequence for your own firmware (w panel):** SPI mode 3, ≤12 MHz, 8-bit. RESET low ≥5 ms, high,
wait ≥10 ms (stock state machine: 120 ms low, 20 ms high). CS low. `11`, wait ≥120 ms. The NV3023 table above
from `FF A5` to `FF 00`. `11`, `36 08` (`3A 65` is already inside the bank). `29`, wait 10 ms. Then for each
draw: `2A 00 x+24 00 x+24+w−1`, `2B 00 y 00 y+h−1`, `2C`, then pixels as RGB565 high byte first.

## Command/data primitives

* fn_0800301c (cmd) / fn_0800303c (data): D/C low/high, then fn_08002dc8(&byte_on_stack, 1, mode 0), then
  fn_0800550c (wait TC5, then TXE). fn_08002dc8 pulls CS low and leaves it low.
* CS goes high only in fn_08002f9c (SPI reconfiguration) and at the end of fn_08002cbc, fn_08005f78 and
  fn_08001d68. Within an init or draw sequence CS stays low. Between draws it goes high. In fn_08002cbc, CS goes
  high *between* RAMWR and the pixel data (fn_08002f9c runs after the window is set) and low again for the DMA.
  The panel tolerates this. **This contradicts DISPLAY_DRIVER_INFO.md "CS ... never raises it"**: stock raises CS
  after every fill or blit, but not between the bytes of a sequence.
* fn_08002dc8(src, count, mode) programs DMA CH5: PADDR = SPI1 DAT, mem → periph, BufSize = count:
  * mode 0: memory fixed, periph word / memory byte. One command or parameter byte.
  * mode 1: memory fixed, halfword/halfword. Repeats one RGB565 value (SPI1 in 16-bit mode).
  * mode 2: memory increments, word/byte. Configured but **not started** (ping-pong blit restarts it itself).
  * mode 3: memory increments, word/byte. Byte stream from MCU memory.
  Modes 0, 1 and 3 then enable SPI1 TX-DMA and start CH5. Other mode values would leave the data-size fields
  uninitialised (no caller uses them).

## Solid fill (fn_08002cbc, x, y, w, h, colour)

colour → 0x200000CC as {lo, hi, lo, hi}. ram_0c8 = 0x200000CC. CS low, window, D/C high, SPI1 16-bit (CS goes
high here), then CH5 in mode 1 with count = **w·h·2** (split into 0xFFFF chunks when larger, ram_0bc/0c0/0c4),
wait, CS high, SPI1 back to 8-bit. With 16-bit frames, w·h·2 halfwords is **twice the pixel count**. This is a
stock bug: the controller wraps inside the window and paints every pixel twice. The result looks right but takes
twice as long (a full screen is 25600 halfwords ≈ 34 ms at 12 MHz instead of 17 ms). Before the fill,
fn_080054e0 waits up to 20 × delay_loop(10) for SPI1 not busy.

## Blit from external flash (fn_08001d68, x, y, w, h, sprite*)

Sprite descriptor = {u16 w, u16 h, u32 flash byte address} (rodata tables L_08006e14: 11 × 72×72 battery
icons at 0x06400 + n·0x2880; L_08006e6c: 7 × 72×72 juice icons at 0x22180 + n·0x2880; L_08006ea4: 4 × 80×160
backgrounds, addresses 0, 0x97D00, 0, 0, followed by 10-px-wide digit glyph bitmaps used by another module).
fn_08005f4c(x, y, w, h, addr) builds a descriptor on the stack and calls it. The byte count is taken from the
descriptor and the window from the w/h arguments.

Protocol:
1. ram_100 = w·h·2, ram_104 = 0, ram_10c = 0.
2. **Flash CS (PA8) low. CPU sends `03` (READ DATA, no dummy byte) + 24-bit address, MSB first**, through
   fn_080069a4 (SPI2: wait TE, write DAT, wait RNE, read DAT). This is the only flash command on this path:
   no fast read (0x0B), no dual/quad.
3. LCD CS low, window (CASET/RASET/RAMWR).
4. fn_080040f4(0x2000022C, 512, 1): CH4 = SPI2 TX from the dummy byte at 0x20000110, CH3 = SPI2 RX into
   0x2000022C (memory increment). fn_08002dc8(…, 512, mode 2) prepares CH5.
5. Wait SPI2 not busy. SPI2 RX-DMA off, CH3 off, read SPI2 DAT once (drops the byte received during the address
   phase). SPI2 TX-DMA and RX-DMA on, SPI1 TX-DMA on.
6. chunk = min(512, remaining). CH3 MADDR = 0x2000022C + 512·ram_0fc, CH3/CH4 TXNUM = chunk, clear TC3,
   start CH3+CH4. D/C high.
7. Loop: wait TC3 → CH5 MADDR = same half, TXNUM = chunk, clear TC5, start CH5 (half → panel).
   sent += chunk. If sent ≥ total, stop. Otherwise compute the next chunk, **toggle ram_0fc**, restart CH3+CH4
   on the other half (flash read overlaps the panel write), wait TC5, loop.
8. Wait TC5, wait TC3, fn_0800492c (wait TC3, flash CS high, SPI2 RX-DMA bit off, CH3 off, SPI2 re-init),
   LCD CS high, ram_10c = 1.

So: **two 512-byte halves (1 KB buffer at 0x2000022C–0x2000062B), with 512-byte chunks.** RAZ-RE/readme.md
says "contiguous 4096-byte chunks, corresponding to a single NOR Flash page". That is wrong: the buffer size
is right, but the chunks are 512 bytes and the whole image is one continuous READ (flash CS stays low; the
SPI2 clock simply pauses between chunks). ram_0fc is not reset between blits, so a blit may start in either
half.

## Bitmap in MCU flash (fn_08005f78 / fn_08005fb4)

fn_08005f78(x, y, w, h, ptr): CS low, window, D/C high, CH5 mode 3 for w·h·2 bytes (truncated to 16 bits), wait,
CS high. The only user is fn_08005fb4, which draws L_08006ff0. In a/g1 that is a **60×32** bitmap (0xF00 bytes at
0x08006FF0) drawn at (10, 64). In w it is **70×32** (0x1180 bytes) drawn at (5, 64). RAZ-RE/readme.md
guessed "60x30 at 0x7066". The real start is 0x6FF0 (including blank rows) and the real height is 32.

## Power-up state machine (fn_08002698, called through fn_08002c28)

ram_077 = state, ram_078 = ms counter (incremented elsewhere, cleared on each transition):

| State | Action | Next when |
|---|---|---|
| 0 | RESET high | → 1 |
| 1 | – | ram_078 > 20 → 2 |
| 2 | RESET low, t=0 | → 3 |
| 3 | – | ram_078 ≥ 120 → 4 |
| 4 | RESET high (t not cleared) | → 5 |
| 5 | – | ram_078 ≥ 20 → 6 (counted from state 2) |
| 6 | CS low, `11` SLPOUT, t=0 | → 7 |
| 7 | – | ram_078 > 160 → 9 (8 is unused) |
| 9 | init regs, `29` DISPON, t=0 | → 10 |
| 10 | – | ram_078 > 40 → 11 |
| 11 | black full-screen fill, t=0 | → 12 |
| 12 | – | ram_078 > 40: a/w: if ram_008 == 1 and ram_000 == 1 → fn_08002bc4 (first screen). **g1** adds: else if ram_008 == 2 or 3 → fn_0800376c (backlight on). Then state 13, t=0, ram_142 = 0 |
| 13, 8, ≥14 | nothing | |

fn_08002c28 then runs, for state 13: if ram_000 == 2, set ram_080 bit 7, ram_008 = 4 and call fn_08006808.
Otherwise ram_008 = 0. fn_0800261c is the blocking version, used at boot. It ends with ram_077 = 13.

## Variant differences in this module

* fn_08002468: ST7735S table (a, g1) vs NV3023 table (w), see above.
* fn_08005fb4: bitmap 60×32 at x=10 (a, g1) vs 70×32 at x=5 (w).
* fn_08002698: g1 also turns the backlight on at the end of power-up when ram_008 is 2 or 3.
* Everything else (SPI mode, offsets, DMA protocol, flash READ) is identical. In particular the w build keeps
  column offset 24 and 16 bpp.

## Test notes

* `tools/equiv.py` with random state: OK for every function that does not send a command byte. The ten
  functions that do are KNOWN. Their only difference is the stack address written to CH5 MADDR, because the
  byte lives in the caller's frame and ARMCC and gcc frames differ. fn_0800301c/0303c themselves use naked
  wrappers that reproduce the stock frame, so they pass exactly.
* `tools/lcd_cov.py` covers those functions with planted stack arguments, sprite descriptors, DMA/SPI "done"
  flags, a NOR status that reads "not busy", a stubbed ms delay (its argument is logged), and state machine
  values at their thresholds. It normalises the stack MADDR and compares the byte actually sent.
