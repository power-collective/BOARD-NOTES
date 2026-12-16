# display module -- notes from the port (src/display.c)

Everything below is read from the stock code (src/fw.S) and confirmed by the equivalence tests;
nothing was measured on hardware in this pass.

## The drawing pipeline (corrects the board notes)

The README describes `fill_rect -> set_window -> SPI1 DMA burst` and concludes "no asset ROM
exists, the UI is drawn procedurally". The code says otherwise:

1. **`fill_rect(x, y, w, h, addr)`** (82 call sites) does no drawing. It stores `addr` in
   `0x20000434`, builds a 16-byte descriptor `{u16 x, y, w, h; u32 nbytes = w*h*2; u32 addr}` in
   `0x20000BE4` (`rgb888_to_565`, which converts nothing) and pushes it on a **60-entry ring queue**
   (`lcd_fill_dma` = `queue_push`, no DMA, no peripheral access). Queue header at `0x20000C04`
   `{head, tail, full, cap=60}`, items follow, 976 bytes, ending exactly at `hspi1` (`0x20000FD4`).
   `0x2000042C` holds the pointer to it (set in `clocks_init`, which also calls `fn_08006c00` =
   `queue_init`).
2. **`fn_080028c4`** (called every `app_main` pass) is the consumer: if `hspi2->State == READY`,
   pop one descriptor into `0x20000BF4`, raise **PB8** (the NOR chip select left low by the previous
   job), and call `fn_0800278c(x, y, w, h, nbytes, addr, buf)`.
3. **`fn_0800278c`** = `lcd_blit_from_nor`: `CASET (x+24 .. x+24+w-1)`, `RASET (y .. y+h-1)`,
   `RAMWR` over the blocking SPI1 byte path, then LCD CS (PA15) low, D/C (PB5) high, and
   `fn_080065ac(&SPI1->DR, addr, nbytes)`.
4. **`fn_080065ac`** = `nor_read_to_dma`: `fn_080065e4(0x03, addr, 3, keep_cs=1)` sends the
   **SPI-NOR READ command 0x03 with a 24-bit address** on SPI2 (CS = PB8 low, stays low), via
   `HAL_SPI_TransmitReceive_DMA(hspi2, tx=0x20001378, rx=0x20001478, 4)` and a READY poll. Then
   `delay_inner()` (one 44-iteration nop loop) and **`HAL_SPI_Receive_DMA(hspi2, dst=&SPI1->DR,
   nbytes)`**.
5. The SPI2 DMA channels are set up by `HAL_SPI_MspInit` with **MINC = 0**: channel 2 (SPI2_RX,
   periph->mem) writes every byte that arrives from the NOR to the fixed "memory" address
   `0x4001300C` = SPI1->DR; channel 3 (SPI2_TX, mem->periph) clocks dummy bytes read from the
   same address. SPI1 is enabled (SPE set by hand in `spi1_init`) with CS low and D/C high, so the
   bytes land in the panel's GRAM. **The pixels never pass through SRAM.** Hence "the 25600 B per
   frame problem" is solved by streaming, and the firmware holds no bitmaps.
6. Completion: `SPI_DMATransmitReceiveCplt` sets `hspi2->State = READY`; the app callbacks
   (`HAL_SPI_TxRxCpltCallback` = `fn_080050f4` etc.) are empty stubs. Nothing deasserts PB8 or PA15
   at the end of a blit; the next job (or the next `lcd_write_cmd`) does. **One rectangle per main
   loop pass**, drawn in the background.
7. Error path: if either HAL DMA call returns != HAL_OK, the code sits in `b .` forever. The IWDG
   then resets the MCU (the SRAM warm-restart path hides this from the user). A plausible source of
   the "last reset was IWDG" observation in the README, not proven.

So the "24-bit RGB colour constants" in the UI code are **byte addresses in an external SPI-NOR
asset flash**, and `nbytes = w*h*2` is the sprite size. The address mask stored by `fn_08006584`
(`nor_cfg_init`) is `0x003FFFFF` ([decomp/include/display.h:114](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/include/display.h#L114)): a 22-bit address field, 3 address bytes. The
mask is not the part size: the chip answers JEDEC `85 60 15` = Puya **P25Q16, 2 MB**
(`../../README.md`, SPI2 section), and the asset data ends at `0x1E95E1`.
Only opcode 0x03 (READ) is ever issued: no RDID (0x9F), no status reads, no writes, which is why
the README's opcode search found no NOR driver.

The README's live pin census actually agrees: the AF pins it lists, **PB6 (AF3), PB7 (AF1),
PF0 (AF3)**, are exactly the three `HAL_SPI_MspInit` configures for SPI2, and PB8 is configured
there as a push-pull output driven high (chip select). SPI1 only needs SCK (PB3) + MOSI for a
write-only panel; the MOSI pin is not configured in this module (see open questions).

## Pin roles as the code shows them

| Pin  | Role | Evidence |
|---|---|---|
| **PA15** | **LCD chip select** (active low) | low at the start of every command frame and of every pixel stream, high only at the end of a frame (`lcd_write_cmd`, `lcd_write_data`, `lcd_cmd`, `lcd_data`, `lcd_clear`) |
| **PB5**  | **LCD D/C** | low while the command byte goes out, high for its parameters (`lcd_write_cmd`), high during pixel streams; `lcd_cmd` drives it low, `lcd_data` drives it high -- these two are otherwise identical |
| PB4  | LCD reset | 1 -> 0 -> 1 pulse at the top of `lcd_init`, delays 10 / 500 / 100 `delay_loop` units |
| PA4  | output, driven high; **not the backlight** (bench 2026-12-02: PA4 low, backlight stayed on); load unknown | `bl_on`: output PP, speed 2, then high ([decomp/src/display.c:633](https://github.com/power-collective/BOARD-NOTES/blob/main/geekbar-clio/decomp/src/display.c#L633)) |
| **PB8**  | **asset-flash chip select** | low in `fn_080065e4`, high in `fn_080028c4` before each job and in `HAL_SPI_MspInit` |
| PB6 / PB7 / PF0 | SPI2 (AF3 / AF1 / AF3) | `HAL_SPI_MspInit`, SPI2 branch; speed 3 |
| PB3 | SPI1 SCK (AF0) | board notes; not touched by this module |

The README has **PB5 and PA15 swapped** (it calls PB5 CS and PA15 DC). The function names
`lcd_write_cmd` / `lcd_write_data` are also misleading: `lcd_write_cmd(cmd, params, n)` sends a
command byte plus `n` parameter bytes, `lcd_write_data(b)` sends a **bare command byte** (D/C low)
and is only used for RAMWR.

## Two byte paths on SPI1

* Blocking, register level (`lcd_write_cmd`, `lcd_write_data`, `lcd_clear`): `CR1 |= SPE`, byte
  store to DR, 4 nops, wait TXE then !BSY. Used for window set-up on every blit.
* HAL (`lcd_cmd`, `lcd_data`): `HAL_SPI_Transmit(hspi1, &byte, 1, 0xFFFFFF)` then poll
  `hspi1->State == READY`. Used only by `lcd_init`. Note the byte sits in a stack word and the HAL
  may read a halfword from it when `Init.DataSize` is 16-bit; the C keeps the same frame layout.

## Panel init (NV3023 family), `lcd_init`

Reset: PB4 high, `delay_loop(10)`, low, `delay_loop(500)`, high, `delay_loop(100)`. One
`delay_loop` unit = one `delay_inner` = 44 iterations of a 4-instruction loop, roughly 180 cycles
= 3.7 us at 48 MHz, so the reset low time is about 1.9 ms (rough; no cycle counting done).

Register sequence (command = value), then `FF 00` lock:

```
28            DISPOFF
FF A5         vendor unlock
3A 65         COLMOD (16 bpp)
51 14  52 10  53 10  62 10
86 00  87 1A  88 0E  89 18
61 10
93 12  94 10  95 10  96 0E
B2 0F  B4 60  91 10
C1 F1  C5 F8  B5 00  C3 11  83 13
2A 00 84 00 84      CASET column 132..132 (off the 80-px glass, which sits at 24..103)
2B 00 00 00 1F      RASET rows 0..31
2C + 64 bytes       32 RGB565 pixels, high bytes all 0, low bytes:
                    00 00 00 00 00 11 0B 18 05 0D 0E 0A 1E 18 1A 1E
                    00 00 00 00 00 0E 06 13 01 06 09 00 15 10 0E 1A
FF 00         lock
11            SLPOUT, then delay_loop(100)
21            INVON
36 00         MADCTL
lcd_clear(0, 0, 80, 160)   -> CASET 24..103, RASET 0..159, RAMWR + 25600 zero bytes
29            DISPON, then delay_loop(10)
```

The 32 pixels at column 132 are two 16-entry groups of 5 zeros + 11 small values. Purpose unknown
(off-glass scratch; possibly a gamma/ID table the vendor init copies in). `lcd_clear` always
streams a fixed 160 x 160 bytes whatever its arguments say.

## Asset map (external NOR addresses) and glyph geometry

| Address | Size | Used by | Meaning |
|---|---|---|---|
| `0x006400 + d*0x118` | 10x14 px | `draw_digit` | big digits 0..9 (`0x6518` = '1') |
| `0x00D4B0`, `0x00D5B4` | 10x13 px | `draw_icon` | bar sprite for the row at y=134 / y=53 (consecutive) |
| `0x1E5EB4` | 11x11 px | `draw_number` | suffix glyph after the digits (percent sign) |
| `0x1E5FA6 + d*0x84` | 6x11 px | `draw_number` | small digits 0..9 (`0x1E602A` = '1') |
| `0x1E64CE` | 6x11 px | `draw_number` | 11th glyph in that row: dash/placeholder |
| `0x198438`, `0x1B1438`, `0x1CA438` | 80x132 px | `fn_08002840` | full-width banner at (0, 28) for user mode 2 / 1 / 3; 0x19000 (100 KB) apart |
| `0` | any | all | black (whatever the NOR holds at 0; evidently zeros) |

* `draw_icon(x, y, pct, flag)`: five 10x13 cells at a 14 px pitch; `pct/20` of them lit (flag 1),
  the sprite depends on the row (y 53 or y 134; other rows draw nothing for lit cells); flag 0 =
  all black.
* `draw_digit(x, y, value, flag)`: three 10x14 cells at x, x+10, x+20, right-aligned "100", one or
  two digits; flag != 1 blacks the three cells and a 16x14 cell at x+34.
* `draw_number(x, y, value, flag)`: three 6x11 cells at x+3, x+9, x+15 plus the 11x11 suffix at
  x+22. On the **y = 17** line, while **g_flags bit 1 (pod connected) is clear**, the digits are
  replaced by black + two dash glyphs ("--"). flag 0 blacks all four cells.
* `fn_08002840`: zeroes `0x20000434`, queues the mode banner, then **pushes the scratch descriptor
  a second time** (same banner twice, or a stale rectangle for modes other than 1..3). Stock quirk,
  mirrored.

## SPI / DMA configuration (from `spi1_init`, `spi2_init`, `HAL_SPI_MspInit`)

* SPI1: master, 8 bit, mode 0, soft NSS, MSB first, **fPCLK/2 = 24 MHz**. `spi1_init` enables SPI1,
  GPIOA, SYSCFG and DMA1 clocks (each with the HAL's dummy read-back), DeInit + Init, then sets SPE
  itself. `HAL_SPI_MspInit(hspi1)` configures no pins (its pin branch is SPI2-only) but still
  attaches the two DMA handles to hspi1 too; `spi2_init` runs later and re-parents them to hspi2.
* SPI2: same, **fPCLK/4 = 12 MHz**, so SPI1 always drains faster than SPI2 fills.
* DMA1 channel 2 = SPI2_RX (`SYSCFG_CFGR3` map 4), periph->mem, no increments, byte/byte, priority
  high, handle `0x200015C8`. Channel 3 = SPI2_TX (map 3), mem->periph, no increments, priority very
  high, handle `0x2000160C`. `DMA1_Channel2_3_IRQHandler` = `HAL_DMA_IRQHandler(hspi2->hdmarx)`
  then `(hspi2->hdmatx)`. IRQ 9 (DMA ch1, ADC) and IRQ 10 enabled at priority 1 here.
* `0x20001578` is **hspi2** (SPI_HandleTypeDef, 0x50 bytes: Lock +0x48, State +0x49, hdmatx +0x40,
  hdmarx +0x44), not a DMA handle. `0x200015C1` = `hspi2.State`.
* `HAL_SPI_Receive_DMA` in master/2-line mode becomes `HAL_SPI_TransmitReceive_DMA(hspi, dst, dst,
  n)`, so during a blit the TX channel reads its dummy bytes from SPI1->DR as well.

## RAM map of the NOR driver area

```
0x20001378  256 B  NOR TX buffer (cmd + address)
0x20001478  256 B  NOR RX buffer (bytes clocked in during the command, ignored)
0x20001578  0x50   hspi2
0x200015C8  0x44   hdma SPI2 RX  (DMA1_Channel2)
0x2000160C  0x44   hdma SPI2 TX  (DMA1_Channel3)
0x20001650  0x18   nor_cfg: +0 =0, +4 addr_mask 0x3FFFFF, +8 addr_bytes 3, +0xC =0, +0x10 tx_len (u32 w / u16 r), +0x14 =0
0x20001668  256 B  read buffer passed to fn_0800278c, unused by the DMA path
0x20001768  4 B    LCD CASET/RASET parameter bytes
```

## Open questions

* Which pin is SPI1 MOSI (not configured in this module; `gpio_init` configures many GPIOA/B
  pins -- worth a look when that module is ported). PB3 SCK is from the board notes only.
* What the 32 off-glass pixels written during init are for.
* The 100 KB spacing of the three mode banners suggests multi-frame content (animation?) only the
  first frame of which is used here; the rest of the UI (`ui_home` etc.) may use other addresses.
* Whether the IWDG resets seen live come from the HAL-error `b .` traps in this path.
