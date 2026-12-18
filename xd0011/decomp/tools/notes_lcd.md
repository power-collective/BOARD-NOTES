# Display path and SPI NOR (src/lcd.c, src/spiflash.c) — XD0011_NTMB, N32G031, module #1 image

Static analysis of the stock code in `src/fw_m1.S` (module #1, `xd0011_flash.bin`), checked by emulator equivalence
(`tools/equiv.py`) and a directed harness (`tools/lcd_cov.py`). Addresses are image addresses; `lcd.c:N` /
`spiflash.c:N` are lines in this decomp. Most of this module is the XD0007 driver recompiled with new addresses
(dossier "masked"); the differences that matter are listed in "Differences from XD0007" below.

## Hardware

| Signal | Pin | Configured by | Notes |
|---|---|---|---|
| LCD SCK | PB3 | `lcd_spi_pins_init` 0x08003350 (lcd.c:358): AF0 push-pull | SPI1_SCK |
| LCD MOSI | PB5 | same | SPI1_MOSI; no MISO, the panel path is write-only over SPI1 |
| LCD CS | PA15 | same: GPIO push-pull | active low, software-driven |
| LCD D/C (RS) | PB7 | `lcd_ctl_pins_init` 0x08003324 (lcd.c:346) | low = command, high = parameter / pixels |
| LCD RESET | PB6 | same | active low |
| NOR CS# | PA8 | `flash_spi_gpio_init` 0x08007270 (spiflash.c:129): GPIO push-pull | active low |
| NOR SCK | PA9 | same: AF0 | SPI2_SCK |
| NOR MISO (flash DO) | PA10 | same: AF0 | SPI2_MISO |
| NOR MOSI (flash DI) | PA11 | same: AF0 | SPI2_MOSI |

Agrees with `../README.md` pin map (PA8–PA11, PA15, PB3/PB5/PB6/PB7).

* **Boot reset** (`lcd_hw_reset` = fnm1_0800324c, lcd.c:307, called from the boot path fnm1_08006ca0 at 0x08006cc6):
  clocks AFIO|GPIOA|GPIOB; PB3, PB5, PA15, PB7 are first made **plain GPIO outputs driven low** (speed field 0)
  and PB6 a high output; then RESET high, 10 ms, **low 100 ms**, high, **120 ms**. `lcd_spi_init` (0x0800340c)
  later turns PB3/PB5 into SPI1 AF0. Between them the boot path reads the panel ID (below) by bit-banging PB3/PB5.
* **SPI1** (`lcd_spi_config` 0x0800342c, lcd.c:418): master, 2-line full duplex, CPOL=1 / CPHA=1 (**mode 3**),
  software NSS, prescaler **/4** (12 MHz at 48 MHz), MSB first, CRC poly 7 (CRC off). **8-bit** frames, switched to
  **16-bit** only for solid fills. Every call raises CS (PA15) first.
* **DMA** (all channels "high" priority, normal mode, polled; no DMA interrupt is enabled):
  * CH5 = SPI1_TX (remap 0x0D, `lcd_dma_tx` 0x08003180, lcd.c:265): every byte to the panel, also single
    command / parameter bytes (sent from the caller's stack).
  * CH3 = SPI2_RX (remap 0x10) and CH4 = SPI2_TX (remap 0x0F) (`xflash_dma_setup` 0x08004800, lcd.c:480):
    NOR data into RAM; CH4 clocks the byte at 0x200000C8 (.data initial value 0xFF) out on MOSI without increment.
  * `DMA_Channel3_4_IRQHandler` (0x08001998, lcd.c:64) only clears TC3.
* **Bus watchdog**: every DMA / SPI flag poll is preceded by `g_busy_timeout_ms = 0` (u16 at **0x2000005C**).
  The TIM6 ISR increments it every 2nd interrupt (Lm1_08003530, 0x08003544..0x0800354c). The vendor
  `DMA_GetFlagStatus` (fnm1_08001d40) and `SPI_I2S_GetStatus` (fnm1_080049a4) are **modified**: after computing the
  flag they do `if (*(u16 *)0x2000005C > 0x50) NVIC_SystemReset(); while (1);` (0x08001d58..0x08001d74,
  0x080049b8..0x080049d4). The limit is **80** here (XD0007: 50, counter at 0x20000058). Both are left in asm.
* **Sleep** (`lcd_spi_shutdown` 0x080033b4 lcd.c:383 and `flash_spi_power_down` 0x0800720c spiflash.c:101, both
  called from fnm1_08004c20): SPI disabled, `SPI_I2S_DeInit` (RCC reset), clock off; PB3/PB5/PA15 and
  PA9/PA10/PA11/PA8 become inputs. Only `.Pin` and `.GPIO_Mode` of the `GPIO_InitType` are written; pull, speed,
  drive and alternate are stale stack words (as on XD0007). On a real sleep entry they are the frame of the last
  `lcd_draw_xflash` call (always made at main-loop level, in practice the home-strip animation frame): Pull =
  h << 16 | w (0x00200078), Speed = the SPI NOR address of that frame (varies), Current = x (4). The C
  records those three words in `lcd_draw_xflash` (`g_xflash_last`, C-only RAM at 0x20001FF4, `include/stale.h`)
  and both shut-downs write them explicitly (measured with `tools/boottrace.py`). PB6/PB7 are not touched. **No NOR
  deep power-down** command is sent.

## Panel controller and init sequence

The controller is a **NewVision NV3023-class** part, same family as the XD0007 "w" glass: the init opens the
manufacturer bank with `FF A5`, sets `3A 65` (16 bpp) inside it, writes the single-byte registers 3E, 82, 98,
63/64, B4/B5, 83, 86–89, 93, 96, C3, E6, 99, 44 and two 16-register gamma blocks 70–7F / A0–AF, then `FF 00`.

The init is not in this module: `fnm1_08002a00` (blocking, 0x08002a00, sys_a) and the power-up state machine
`fnm1_08002ab0` (fire) call the table routine `fnm1_080024d8` (sys_a). Captured by emulating fnm1_08002a00 with
the command / data primitives logged (stock image):

```
RESET (PB6): high 10 ms, low 10 ms, high 10 ms;  CS (PA15) low
11                                   SLPOUT, 120 ms
FF A5                                open the manufacturer bank
3E 08   3A 65   82 00   98 00   63 0F   64 0F   B4 34   B5 30   83 13   86 04
87 16   88 25   89 2F                variant 0          (variant 1: 87 19   88 2F   89 36)
93 63   96 81   C3 10   E6 00   99 01   44 00
70..7F  07 19 1A 13 19 1D 47 0A 07 47 05 09 0D 0C 0C 08     gamma block 1 (one register per byte)
A0..AF  0B 36 09 0D 08 23 3B 04 07 38 0A 12 0C 07 2F 07     gamma block 2
FF 00                                close the bank
36 80                                MADCTL = MY (variant 0 and 1)
29                                   DISPON, 10 ms
2C                                   RAMWR
black fill 0,0,128x160 (lcd_fill_rect)
```

Compared with XD0007 w: same register set, different values (3E 08 vs 09, 83 13 vs 03, 87–89, C3 10 vs 11, new
`44 00`, other gamma), and `36 80` instead of `36 08` (no BGR bit, MY set). No second SLPOUT in the table.

**Variants** by `ram_0f6` (0x200000F6, .data initial value 0): 0 and 1 differ only in 87/88/89; 2 sends no table at
all (just `11`, `36` with no parameter, `29`, `2C`); any other value calls fnm1_08003c68 = `NVIC_SystemReset`.
`ram_0f6` is set by fnm1_08006e14 (boot, sys module): it bit-bangs a read of panel command `04` (RDDID) into
0x200000F7..F9 (fnm1_0800715c, PB3 toggled by GPIO); if that reads `33 30 25` it reads command `D3` (ID4) the same
way: `33 30 25` again -> variant 0, otherwise variant 1. If `04` does not return `33 30 25` the .data value 0
stays. Nothing writes 2, so variant 2 is dead code in this build.

## Window, geometry, offsets

* `lcd_set_window` (fnm1_08001938, lcd.c:46): `2A 00 x 00 x+w-1`, `2B 00 y 00 y+h-1`, `2C`. Only the low byte of
  each coordinate is sent. **No column or row offset** (XD0007 added 24 to x for its 80-column glass).
* Full-screen draws and clears are **128 x 160** (`lcd_fill_rect(0, 0, 0x80, 0xA0, 0)` at 0x08002a88 and
  0x080079b6; animation frames 0x80 x 0xA0). So the glass is 128 x 160 with the NV3023 GRAM mapped 1:1.
* Pixel format RGB565, **big-endian on the wire** (high byte first) — the NOR images are raw byte streams sent as
  they are, which is why `../OFFSET_MAP.md` found big-endian by rendering.

## Pixel paths

1. **Command / parameter bytes** (`lcd_write_cmd` fnm1_080034ac / `lcd_write_data` fnm1_080034cc, lcd.c:455/465):
   D/C low/high, `lcd_dma_tx(&byte_on_stack, 1, mode 0)`, `lcd_dma_wait` (TC5, then SPI1 TXE). CS is pulled low
   by `lcd_dma_tx` and left low; it goes high only in `lcd_spi_config` and at the end of a fill / blit / bitmap.
2. **Solid fill** (`lcd_fill_rect` 0x08003074, lcd.c:222): colour -> {lo, hi, lo, hi} at 0x20000084, source pointer
   at 0x20000080; CS low, window, D/C high, SPI1 16-bit (raises CS), then CH5 mode 1 (halfword, memory fixed)
   with count **w·h·2**, split in 0xFFFF chunks (0x20000074 count, 0x20000078 chunk, 0x2000007C rest); CS high,
   SPI1 back to 8-bit. As on XD0007, w·h·2 halfwords is twice the pixel count: the panel wraps inside the window
   and paints everything twice (stock bug, harmless). Before it, `lcd_wait_idle` (fnm1_08005b2c) waits up to
   20 x `delay_short(10)` for SPI1 not busy.
3. **Bitmap in MCU flash** (`lcd_draw_bitmap` fnm1_080065c4 and its byte-identical twin fnm1_08006600, lcd.c):
   CS low, window, D/C high, CH5 mode 3 for w·h·2 bytes (truncated to 16 bits), wait, CS high. Users:
   `lcd_draw_version_bitmap` (fnm1_0800663c) draws the 60x32 bitmap at 0x08007FD4 at (0x22, 0x40);
   fnm1_08004684 draws two more (0x080090B4 / 0x08008ED4 region); fnm1_08001e04 uses the twin.
4. **Blit from the NOR** (`lcd_blit_xflash` 0x08001a78, lcd.c:76; `lcd_draw_xflash(x, y, w, h, addr)` 0x08006598
   builds the descriptor on the stack):
   1. total = spr.w·spr.h·2 (0x200000B8), done = 0 (0x200000BC), finished = 0 (0x200000C4).
   2. NOR CS# (PA8) low; CPU sends **`03` + 24-bit address**, MSB first, via `spi2_xfer`. No fast read, no dummy.
   3. LCD CS low, window.
   4. `xflash_dma_setup(0x20000D7A, 512, 1)`; `lcd_dma_tx(…, 512, mode 2)` (CH5 prepared, not started).
   5. Wait SPI2 not busy; SPI2 RX-DMA off, CH3 off, read SPI2 DAT once (drops the address-phase byte); SPI2 TX- and
      RX-DMA on; SPI1 TX-DMA on.
   6. chunk = min(512, remaining) (0x200000C0). CH3 MADDR = 0x20000D7A + 512·half (half at 0x200000B4), CH3/CH4
      TXNUM = chunk, clear TC3, start CH3+CH4, D/C high.
   7. Loop: wait TC3 -> CH5 MADDR = same half, TXNUM = chunk, clear TC5, start CH5; done += chunk; stop when
      done >= total; otherwise next chunk, **toggle half**, restart CH3+CH4 on the other half, wait TC5.
   8. Wait TC5, wait TC3, `flash_dma_read_end` (0x080050e0, spiflash.c:52: wait TC3, CS# high, SPI2 CTRL2 bit 0
      off, CH3 CHCFG bit 0 off, re-init SPI2 full duplex from 0x20000D68, read DAT, RDSR-wait), LCD CS high,
      finished = 1.

   So the image is one continuous `03` read with CS# low throughout; the 1 KB ping-pong buffer is at
   **0x20000D7A..0x20001179** (not 4-byte aligned; XD0007: 0x2000022C). `half` is not reset between blits.
5. **NOR -> RAM -> panel** (digits, sys module): fnm1_08001e04 composes number glyphs from table 0x08007CC8 into
   a RAM buffer at 0x20000958 with fnm1_0800472c, which reads each glyph through fnm1_0800506c: CS# low,
   `xflash_dma_setup(buf, n, 0)` (CH3 only), `03` + address by CPU, SPI2 RX-DMA on, CH3 on, then **SPI2 re-inited
   receive-only** (`DataDirection = 0x400` written to 0x20000D68, so SPI2 clocks by itself); `flash_dma_read_end`
   restores full duplex. The buffer is then sent with `lcd_draw_bitmap_b` (fnm1_08006600) at 0x08001fd2.

## Sprite tables in rodata (they exist: correction to ../OFFSET_MAP.md)

Descriptor = `{u16 w, u16 h, u32 nor_addr}`, 8 bytes, little-endian in MCU flash. Tables found from the callers in
this module and their neighbours:

| Table | Entries | Size | NOR addresses | Drawn by / at |
|---|---|---|---|---|
| 0x08007CC8 | 13 | 10x13 (×10), 5x13, 13x13, 4x13 | 0x340710..0x341374 (digits 0x3408CA + 0x104·n, glyphs 0x3409CE / 0x340710 / 0x340862) | via Lm1_08007d08 (fnm1_08001fdc region, ui) |
| 0x08007D30 | 7 | 40x38 | 0x00A000 + 0xBE0·n | fnm1_080020ac at (0x54, 3), index ram_110 |
| 0x08007D68 | 7 | 40x38 | 0x00F320 + 0xBE0·n | `lcd_draw_level_icon` (0x54, 0x2D), index = level 0..6 |
| 0x08007DA0 | 2 | 43x36 | 0x01A400, 0x01B018 | `lcd_draw_dc_icon` (4, 0x79), index ram_0dc |
| 0x08007DB0 | 2 | 75x80 | 0x014640, 0x017520 | `lcd_draw_mode_icons` (4, 3), index ram_140 |
| 0x08007DC0 | 2 | 72x36 | 0x01BC30, 0x01D070 | `lcd_draw_mode_icons` (0x34, 0x79), index ram_140 |
| 0x08007DD0 | u32[10] | 11 frames of 42x68 (0x1650 B) each | 0x08B0B0 + 0xF570·k (k = 0..9) | fnm1_08001338 at (0x2B, 0x21), frame ram_026 0..10 |
| 0x08007DF8, 0x08007E50 | 18 | 72x72 | 0x006400 + 0x2880·n | fnm1_08004684 — XD0007 layout leftovers (0x6400.. is the 0x0003 flat fill here) |
| 0x08007E88 | 4 | 80x160 | 0, 0x097D00, 0x0D53E2, 0 | fnm1_08004684 — XD0007-size full screens; probably leftovers |

Literal addresses in code: the **home strip** 120x32 at NOR 0x01E4B0 drawn at (4, 0x56) (`lcd_draw_home`
fnm1_08002f8c, both branches of its ram_140 test draw the same image), and the **full-screen animation**: 54
frames of 128x160 at **0x124710 + 0xA000·n** (n = 0..0x35), drawn at (0, 0) by `lcd_anim_step_flag` (fnm1_08004df4,
fire screen) / `lcd_anim_step` (fnm1_080066c8) once every 5 calls. 0x124710 + 54·0xA000 = 0x340710 = start of the
glyph block, and the u32 table ends exactly at 0x08B0B0 + 10·0xF570 = 0x124710: the asset block from 0x8B0B0 to
0x341374 is contiguous and fully accounted for.

## SPI NOR driver (src/spiflash.c)

* SPI2 (0x40014400, APB2), master, **mode 3**, 8-bit, MSB first, software NSS, /4; CRC poly 7 (unused). The
  `SPI_InitType` lives at **0x20000D68** (9 x u16), so `flash_dma_read_end` can re-init (spiflash.c:32).
* `flash_spi_init` (0x08004900) is called from boot fnm1_08006ca0 and wake-up fnm1_08006904; SPI2 stays on while awake.
* Byte transfer `spi2_xfer` (0x0800733c, spiflash.c:165): watchdog = 0; wait TXE; write DAT; watchdog = 0; wait RXNE;
  return DAT (u8).

| Cmd | Use | Function |
|---|---|---|
| `03` READ (24-bit address, no dummy) | record read, image blits, glyph reads | `flash_read` 0x080072e0, `lcd_blit_xflash`, fnm1_0800506c |
| `02` PAGE PROGRAM | record write | `flash_page_program` 0x08007508 (via `flash_write` 0x080073bc) |
| `20` SECTOR ERASE 4 KB | record write | `flash_sector_erase` 0x080071c0 |
| `06` WREN | before every program / erase | `flash_write_enable` 0x080074e4 |
| `05` RDSR | WIP poll (bit 0) after program / erase and after every blit | `flash_wait_busy` 0x08007384 |

Nothing else: no JEDEC ID (`9F`), no fast read, no `B9`/`AB` deep power-down, no 4-byte addressing (24 bits are
enough for the 4 MB part). Reads clock out `A5`. RDSR polling has no iteration limit (each byte clears the watchdog).
`flash_write` is the ST "SPI_FLASH_BufferWrite" page splitter (byte-identical to XD0007), including the quirk that
a page-aligned write of n >= 256 always ends with a program of n % 256 bytes, even 0.

## Usage record at 0x3FF000

* **Format**: 5 bytes, `u32 little-endian` + tag **`0xBB`**, alone in the last 4 KB sector; the rest of the sector is
  erased.
* **Write path** `flash_save_usage` (fnm1_0800515c, spiflash.c:69): bytes built on the stack from RAM
  **0x20000134** (`ram_110 + 0x24`): byte 0 = bits 0..7 (0x08005162), byte 1 = bits 8..15, byte 2 = bits
  16..23, byte 3 = bits 24..31, byte 4 = 0xBB (0x08005192); `flash_sector_erase(0x3FF000)` (0x08005198), then
  `flash_write(rec, 0x3FF000, 5)` (0x080051a2) -> one WREN + `02 3F F0 00` + 5 bytes + RDSR wait.
* **Caller** fnm1_0800417c (main loop, on a tick flag ram_01a bit 2): saves when the juice level
  (fnm1_08001664 = `usage >= 340000 ? 0 : 6 - usage / 60000`) dropped (then also redraws the level icon), or
  when the counter differs from its last-saved copy at **0x20000138** (`ram_110 + 0x28`). So every change of the
  counter costs one 4 KB erase.
* **Read path** fnm1_08004628 (sys module, boot): `flash_read(sp, 0x3FF000, 5)` (0x08004630); tag != 0xBB ->
  counter 0; else rebuilt little-endian.
* A power loss between erase and program leaves the sector blank -> counter 0 at next boot.
* Consequence for module #1 (`35 99 05 00 BB` = 366 901): 366 901 >= 340 000, so the level is 0 (empty icon).
  Module #2 (365 518) also reads level 0.

## Other functions in this module

* `pc14_debounce` (fnm1_080067c4) and `pc15_debounce` (fnm1_08007010): **PC14 and PC15 are active-low inputs**
  (`GPIOC->PID` bits 14/15, word reads). Filter: low for > 5 polls with state 0 -> pressed; high for > 2 polls ->
  released (counters capped at 60000; state bytes 0x200000E4 / 0x200000EA). PC14 press sets ram_0e4 = 1 and
  ram_11a = 0x1EF; PC15 press sets ram_140 = 0, release ram_140 = 1, each redrawing the mode icons. The README lists
  PC14/PC15 as "OSC32, IN PU, reads high": they are firmware-read inputs (a switch or contact), not just the
  32 kHz pins. What they are wired to is not known.
* `ui_event_task` (fnm1_08007900, lcd.c, called from fnm1_08006ca0): runs on ram_01c bit 3, dispatches event
  code ram_0de (1..4), toggles ram_140 / ram_0dc, switches screens (12, 13, 0), reads **PB1 (CHRG)** to decide
  whether to turn the screen on, then polls the two debouncers.
* `lcd_draw_home` (fnm1_08002f8c): the home screen composition (see the table above), then ram_026 = 1, ram_027 = 0.

## Differences from XD0007 (sibling `../../raz-xd0007/decomp`)

| | XD0007 | XD0011 |
|---|---|---|
| Panel | 80x160, ST7735S (a/g1) or NV3023 (w) | **128x160 NV3023-class**, 3 variants by bit-banged ID read |
| Column offset | +24 | **none** |
| Panel init | in the lcd module (table) | sys_a fnm1_080024d8, unrolled code |
| Watchdog counter / limit | 0x20000058 / 50 | **0x2000005C / 80** |
| Ping-pong buffer | 0x2000022C | **0x20000D7A** |
| SPI2 init struct | 0x2000021A | **0x20000D68** |
| Record | 0xF8000 | **0x3FF000**, same 5-byte LE + 0xBB format |
| Reset pulse at boot | 5/5/10 ms | 10 / **100** / 120 ms (lcd_hw_reset) then 10/10/10 ms in fnm1_08002a00 |

## Corrections to ../EXT_FLASH_NOTES.md and ../OFFSET_MAP.md

1. **OFFSET_MAP "What is not established — no index table was found in either the SPI flash or the MCU firmware"**:
   wrong for the firmware. Index tables exist in rodata at 0x08007CC8..0x08007EA7 as `{u16 w, u16 h, u32 addr}`
   records (table above; source: `fnm1_08001ff0`/`fnm1_08002018`/`fnm1_0800204c` in lcd.c and the `.hword`
   blocks at Lm1_08007d30..Lm1_08007e88 in src/fw_m1.S). The earlier scan looked for `(u32 offset, u16 w, u16 h)`
   and for page-aligned ascending offsets; the real order is w, h, addr and the addresses are not page-aligned
   (0xA000 + 0xBE0·n …). Two families are computed, not tabled: 0x124710 + 0xA000·n (54 full-screen frames) and
   0x08B0B0 + 0xF570·k + 0x1650·f (10 x 11 small frames, base table u32[10] at 0x08007DD0).
2. **OFFSET_MAP "set_window(x, y, w, h) at 0x1938 … four callers 0x1AD6, 0x30D0, 0x65E0, 0x661C"**: right, but
   it sends x and y unchanged (no offset) and is called *only* by the blit, the fill and the two MCU-flash
   bitmap routines; the images' x/y/w/h come from the tables above or from literals at the call sites.
3. **OFFSET_MAP "the 40 KB flat fill at 0x000000"**: XD0007-layout tables in this firmware (80x160 at 0 and
   72x72 at 0x6400..) still point into it, through fnm1_08004684; the XD0011 assets start at 0xA000 (first 40x38
   icon). Whether fnm1_08004684 ever runs on this board is for the ui/sys modules to settle.
4. **EXT_FLASH_NOTES "Sampling 0x6400-byte windows (the 80x160 RGB565 frame size used by this family)"**: this
   board's frame is **128x160 = 0xA000 bytes** (fills and the animation frames), not 80x160.
5. **EXT_FLASH_NOTES "Find the event log … wear-levelled 128-byte-page log at page_index << 7"**: the only
   program/erase user is the 0x3FF000 record (`flash_page_program` is reached only through `flash_write`, and
   `flash_write` and `flash_sector_erase` only from `flash_save_usage`; build/dossier.txt "from:" lines). There is
   no event log in this firmware, and no UART asset loader either (no USART base address appears in fw_m1.S;
   XD0007 had one using the same primitives). Every other NOR access is a `03` read.
6. **EXT_FLASH_NOTES / README "Not yet done: confirm the counter's unit"**: unchanged, but the record is rewritten
   (one 4 KB erase) whenever the counter changes, and the level is `6 - usage/60000` with 0 at >= 340 000; module #1
   (366 901) and #2 (365 518) are both past "empty".
7. **EXT_FLASH_NOTES "The stock firmware gates SWD a second or two after boot"**: not addressed here; note only that
   this module has no NOR power-down command, so a sleeping board leaves the NOR in standby with its pins floating
   (`flash_spi_power_down`).

## Tests

* `make verify`: baseline byte-identical. `make V=m1` builds with lcd.c + spiflash.c.
* `V=m1 $PY tools/equiv.py src/spiflash.c -n 2000`: all 12 OK.
* `V=m1 $PY tools/equiv.py src/lcd.c -n 2000`: 23 OK, 10 KNOWN — the functions that send a command / parameter byte
  differ only in the stack address written to DMA CH5 MADDR (0x40020064), which depends on the callers' frame sizes.
* `V=m1 $PY tools/lcd_cov.py 2000`: every lcd.c function with planted stack arguments, sprite descriptors, DMA/SPI
  "done" flags, NOR "not busy", `wait_ms` stubbed and state at the thresholds, CH5 stack MADDR normalised and the
  byte sent compared; stock instruction coverage per function is printed. The flash part runs every spiflash.c
  function against a SPI NOR model (03/05/06/02/20, WIP, WEL, 4 MB wrap) with a planted 0x3FF000 record and
  compares the command log and the final NOR contents.
* Planted bugs (each caught, then reverted):
  1. `lcd_set_window` end column `xs+dx+1`: lcd_cov FAIL 178/200 (byte sent differs); equiv cannot see it (KNOWN).
  2. `lcd_blit_xflash` without the half toggle: lcd_cov FAIL 68/200 (CH3 MADDR and RAM 0x200000B4).
  3. Usage record written big-endian: lcd_cov flash part FAIL 113/200 (NOR contents); equiv.py 0/500 (missed: the
     erase spins to the instruction limit on plain-memory SPI).
  4. PC15 debounce `>= 5` instead of `> 5`: lcd_cov FAIL 4/300, equiv FAIL 3/2000. (This bug first showed up as
     KNOWN because the function was in the KNOWN list; the list now holds only the ten functions that really show the
     stack-MADDR artefact.)
