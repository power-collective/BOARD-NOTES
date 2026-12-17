# display module notes (src/display.c)

TFT on SPI1, asset NOR on SPI2, blit / animation helpers, backlight on TIM14, the config record
in MCU flash, and the bit-banged panel-ID read. All from the stock code (src/fw.S) and the live
snapshot `../live_snapshot_1.txt`; nothing here was measured on hardware in this work.

## First: two GPIO helpers are misnamed

`gpio_set_high_` (0x08003210) writes **BRR** (`str r1,[r0,#0x28]`) = drives the pins **low**;
`gpio_set_low_` (0x08003214) writes **BSRR** (`+0x18`) = drives them **high**. names.txt has them
backwards (PY32 GPIO: BSRR 0x18, BRR 0x28). Every pin polarity below is corrected for this;
`display.c` uses `PIN_LO` / `PIN_HI` wrappers. Proposed names: `gpio_clr` / `gpio_set`.

## Pins

| Pin | Role | Evidence |
|---|---|---|
| PB3 | SPI1 SCK (AF0); bit-banged SCK for the ID read | fn_080065dc / fn_08007ff0 / fn_080090a0 |
| PA12 | SPI1 MOSI (AF0); bidirectional SDA for the ID read (input during the read) | fn_0800ad2c / fn_0800ad58 / fn_08007ff0 reads it |
| PA15 | LCD CS, active low (low around every byte / DMA burst) | fn_080069c4, fn_080013e0, blit_rect |
| PB5 | LCD D/C: low = command, high = data | fn_080069c4 (low) / fn_08006a10 (high) |
| PB4 | LCD RESET, active low | fn_080065dc / fn_08002fbc / fn_08003074 |
| PB8 | NOR CS, active low (HAL_GPIO_WritePin) | nor_read |
| PB6 / PB7 / PF0 | SPI2 to the NOR (MspInit not in this module; fn_080054c4 only enables the GPIOA/B/F clocks) | -- |
| PF1 | backlight, TIM14_CH1 | fn_080088d4 (TIM14), live snapshot |

The live snapshot agrees: GPIOA ODR 0x0820 (PA15 low: CS is left asserted after a blit_rect, see
below), GPIOB ODR 0x0134 (PB4 high = out of reset, PB5 high = data, PB8 high = NOR idle).

## TFT controller, three variants

`g_panel_type` (0x20000154) selects the register set (fn_08002854) and the window offsets
(fn_08001960). It is set by fn_0800a6e0 (not in this module) from the 3 ID bytes read by
fn_0800aacc(4) (RDDID, bit-banged, one dummy clock):

| type | ID bytes | controller | window offset | init |
|---|---|---|---|---|
| 0 | 33 30 23 | NV3023-class (vendor page FF A5 ... FF 00) | x+26, y+1 | 3A 65 (RGB565), power/VCOM regs, gamma written through 2A/2B/2C on the vendor page; then INVON (21), MADCTL 00, DISPON |
| 1 | 33 30 25 | NV3023-class, other revision | x+24, y+0 | FF A5, 3E 09, 3A 65, regs, gamma 70..7F / A0..AF, FF 00, SLPOUT, MADCTL 08; DISPON |
| 2 | 83 76 0F | ST7735S-style register set | x+24, y+0 | B1/B2/B3 frame rate 05 3A 3A, B4 03, C0..C5 power, MADCTL C8, E0/E1 gamma, 3A 05; DISPON |
| other | -- | -- | -- | fn_080072b0 = NVIC_SystemReset |

The type defaults to the `.data` value when the ID matches none. Full byte lists are the
`init_*` tables in display.c (extracted mechanically from the straight-line stock code).

Bring-up, blocking (fn_08002fbc): RST high 5 ms, low 5 ms, high 10 ms, CS low, SLPOUT (11),
120 ms, registers, display on, 10 ms, RAMWR, clear to black, `g_lcd_init_state = 13`.
Non-blocking (fn_08003074, stepped from the main loop, `g_lcd_init_ms` at 0x20000152 counted
elsewhere): 0 RST high -> 1 (>20 ms) -> 2 RST low -> 3 (>=120 ms) -> 4 RST high -> 5 (>=20 ms) ->
6 CS low + SLPOUT -> 7 (>160 ms) -> 9 registers + display on -> 10 (>40 ms) -> 11 clear ->
12 (>40 ms) draw the home screen if `0x200000D6 == 1 && 0x200000D5 == 1`, clear
`0x200000DB` bit5, idle counter 0 -> 13 done. (State 8 does not exist.)
The GPIO / reset helper fn_080065dc does RST high 10 / low 100 / high 120 ms.

## Byte path (window, commands)

fn_080069c4(cmd) / fn_08006a10(data): D/C, CS low, `HAL_SPI_Transmit(hspi1, &word, 1, 0xFFFFFF)`
from a stack word, wait `hspi1.State == READY`, CS high. SPI1 = master, 2 lines, 8 bit, mode 0,
soft NSS, prescaler /2 (24 MHz) (spi_init_variant_(0); (1) = 16-bit frames for fills).

Window (fn_08001960): CASET 00 x0 00 x1, RASET 00 y0 00 y1, RAMWR. Coordinates are bytes
(x0 = x+off, x1 = x+off+w-1, low 8 bits only).

## How pixels flow

1. **NOR -> panel, no RAM** (blit_rect(x, y, w, h, nor_addr)): window; CS low; D/C high;
   `nor_read(&SPI1->DR, nor_addr, w*h*2)`:
   * fn_08007b8c: hspi2 = master, 2 lines, 8 bit, mode 0, soft NSS, prescaler /4 (12 MHz);
     HTIE off on DMA1 ch2 and ch3;
   * PB8 low, delay_loop(1), `HAL_SPI_Transmit(hspi2, {03, A23..16, A15..8, A7..0}, 4, 1000)`
     (READ, opcode 0x03, 24-bit address, MSB first), wait READY;
   * fn_08007bec: hspi2 re-initialised **RX-only** (Direction 0x400) so SCK runs by itself;
   * interrupts off, delay_unit, `HAL_SPI_Receive_DMA(hspi2, dst, len)` (len truncated to 16
     bits: max 65535 bytes, the 80x160 frames are 25600), interrupts on, wait READY, PB8 high.
   * DMA1 channel 2 = SPI2_RX (SYSCFG CFGR3 map 4, set in fn_080054c4), peripheral-to-memory,
     **no memory increment**, byte/byte, priority high: every byte read from the NOR is written
     to SPI1->DR (0x4001300C), i.e. straight onto the panel. SPI1 is still enabled in 8-bit
     mode from the window commands.
   * Completion: DMA1_Channel2_3_IRQHandler: ch2 TC -> SPI2 CR1 RXONLY cleared, HAL DMA IRQ on
     hspi2->hdmarx (HAL sets State READY). ch3 TC -> hspi1->hdmatx. Neither flag: clear GIF2/GIF3
     and count in 0x200000CC.
   * PA15 (CS) is **left low** after a blit; the next command byte raises it.
2. **NOR -> RAM** (fn_08007648 / wrapper fn_0800ad18): the same, with DMA1 ch2 CCR.MINC set for
   the transfer and cleared after.
3. **Solid fill** (fn_08006428(x, y, w, h, colour) -> fn_080013e0): window, CS low, D/C high,
   SPI1 to 16-bit frames, fn_08006448(0,0,1) (other module: SPI1 TX DMA ch3 = SPI1_TX, fixed
   memory address), `HAL_SPI_Transmit_DMA(hspi1, &colour, w*h)` -- the DMA source is the colour
   argument's own stack slot --, wait READY, CS high, SPI1 back to 8 bit, fn_08006448(0,0,2).
   Only black full-screen clears are used in this module (fn_08006ad0, bring-up).
4. **MCU flash image** (fn_08009cc8): window, CS low, `HAL_SPI_Transmit_DMA(hspi1, ptr, w*h*2)`
   in 8-bit mode, wait, CS high. One user: fn_08009d38, the 60x32 RGB565 image at 0x0800C000
   drawn at (10, 64).

The SPI2 MspInit (fn_080054c4, called by HAL_SPI_Init) also enables the SYSCFG, GPIOA/B/F, SPI2
and DMA clocks and enables IRQ 9 (DMA ch1, prio 1) and IRQ 10 (DMA ch2/3, prio 0). It does
nothing for SPI1.

## Asset map (NOR byte addresses)

| what | size | NOR address | drawn by |
|---|---|---|---|
| background, theme A / B | 80x160 | 0x000008 / 0x006408 | fn_080024f0 at (0,0) |
| full-screen animation, theme A / B | 80x160 x 24 | 0x00F460 / 0x0A5460 + i*0x6400 | fn_080085c4, one frame per 5 calls |
| 32x62 sprites | 32x62 x 5 | table 0x0800B2A4: 0x13B460 + i*0xF80 | fn_08001bf4(i) at (24, 32) |
| small icon | 18x48 | 0x141160 | fn_0800636c at (31, 112) |
| puff animation, theme A / B | 54x124 x 24 | 0x141820 / 0x18FFA0 + i*0x3450 | fn_080072e4 at (13, 18) |
| top bar segments | 5 | tables 0x0800B1B4 (lit A), 0x0800B1DC (lit B), 0x0800B204 (unlit) | fn_08002090 |
| bottom bar segments | 5 | tables 0x0800B22C (lit A), 0x0800B254 (lit B), 0x0800B27C (unlit) | fn_08001c14 |

Theme A/B = `g_theme` (0x20000228) zero / non-zero.

ROM table entry = `{u16 w, u16 h, u32 nor_addr}`. **The dims in the tables are partly stale**:
the code passes its own constants, and the NOR spacing confirms the code: bar segment 1/3 is
13x17 (table says 13x15; 0xC968->0xCB22 = 442 = 13*17*2), top segment 2 is 16x10 (table 16x9;
0xCB22->0xCC62 = 320), bottom segment 2 is 16x9.

Bar geometry (x, y, w, h), segments 0..4 left to right:
bottom (y 0x7E..0x9F): (5,126,8,20) (16,142,13,17) (32,150,16,9) (51,142,13,17) (67,126,8,20);
top (y 0..0x1F): (5,12,8,20) (16,1,13,17) (32,0,16,10) (51,1,13,17) (67,12,8,20) -- a symmetric
"smile" / "frown" arc. Level n lights segments 0..n-1 (n clamped to 5; negative: nothing drawn).

Pixel format: raw RGB565, 2 bytes per pixel, streamed byte-wise to an 8-bit SPI, so the NOR holds
them high byte first (big-endian), which is what the panel expects. No decoder exists anywhere in
this module: fn_08009cc8 (previously suspected to be a decoder path via fn_08005be4) is just
HAL_SPI_Transmit_DMA of a raw RGB565 image from MCU flash.

## Screens / drawing functions

* fn_0800638c (home screen): g_ui_flags bit1 set, backlight off (fn_0800270c), background, top
  bar (fn_08002074 -> fn_08002090(g_batt_bars) if g_disp_flags bit1), juice bar (level from
  fn_0800167c), backlight full on, puff animation counters reset.
* fn_0800907c: draw the home screen if backlight on (g_disp_flags bit2) and the background flag
  (bit1) is clear.
* fn_0800791c (juice bar upkeep, on g_lcd_flags bit2): level = 5 - usage/73500 (0 from 330000);
  when it drops, save the usage counter to flash and redraw; when only the counter changed, save;
  at level <= 1 blink the bar between 1 and 0 segments every 51 calls.
* fn_080072e4 (puff animation): one frame every (g_puff_slow + 20) calls; g_puff_slow grows by 1
  every two frames, so the animation slows down during a long puff.
* fn_080085c4: 80x160 animation, a frame every 5th call (g_anim_full_div counted elsewhere).

## Backlight (TIM14 CH1, PF1)

fn_080088d4: PSC 17, ARR 3999 (48 MHz / 18 / 4000 = 667 Hz), PWM1, OCPolarity low, CCR1 = 0 (off).
CCR1 = 4001 (> ARR) = full on (fn_080075a8; level 100). fn_080014b0 fades after 499 idle ticks
(`g_idle_ticks`, 0x20000200): step = (idle-499)/2 up to 100, duty = 4000 - 40*step on the backlight
and the status LED (fn_08008230, TIM3), level = 100 - step; at 0 the "backlight on" and
"background drawn" flags are cleared.

## Config record (0x0800FF00, 128 bytes)

fn_08008798 builds `{0xBBAA55BB, g_usage}` at 0x20000CB0 and fn_08007ab0 writes it: unlock,
page erase (HAL, TypeErase 2), blank check (all 0xFFFFFFFF else Error_Handler = reset), page
program (HAL type 1 = 128-byte page, retried forever on error), lock, verify (else
Error_Handler). This is the record whose second word (0x0800FF04) differs between the two dumped
units: it is the usage counter.

## Stack-address artefacts (why some functions look odd)

The stock code leaves pointers to dead stack slots in RAM: `hspi1.pTxBuffPtr` after every
command / parameter byte (HAL_SPI_Transmit from a stack word), `hspi2.pTxBuffPtr` after the NOR
header, and the fill colour's stack slot is the DMA1 ch3 CMAR value (an MMIO write). To compare
equal, every C function on those paths has ARMCC's frame size (verified by comparing prologues):
* `FRAME(n)` pads (blit_rect, fn_08006428, fn_0800ad18, helpers);
* functions whose ARMCC frame is 8 bytes but which pass a 5th (stack) argument cannot be
  reproduced by gcc (it always reserves 16): they call 1-2-argument helpers with the callee's
  frame instead (`fill_black` = fn_08006428(0,0,80,160,0), `blit_geo`, `bar_segment`);
* fn_0800791c packs its decisions into one word (helper `juice_decide`), fn_08003074 /
  fn_080072e4 do their RAM updates before the calls (the callees do not use those variables), so
  that only one register lives across calls;
* fn_0800aacc keeps `cmd` in r4 for its whole body: fn_0800ad2c / fn_0800ad58 leave
  `GPIO_InitTypeDef.Pull` uninitialised (stock bug), and in the real call chain that stack word
  holds the r4 pushed by fn_080090a0 / fn_08007ff0, i.e. the command byte 4 -> GPIOA PUPDR bit 26
  (PA13 pull-up field) gets set every ID read. Reproduced exactly (struct at the same stack
  address, frame not allocated by pushing dummy registers -- hence `optimize("O2")` there).
Remaining frame differences are harmless (no pointer escapes): cfg_program, fn_080014b0,
DMA1_Channel2_3_IRQHandler, fn_080054c4, fn_080065dc (`.Alternate` unset, not read for output
mode), fn_08008244, fn_08009d38 (its window commands' pointer is overwritten by
HAL_SPI_Transmit_DMA, or the call ends in Error_Handler).

Whole-image note: the DMA1 ch3 CMAR of a fill equals stock only if every function on the call
chain down to fn_08006428 has ARMCC's frame size, including the callers in other modules
(fn_08009d50 calls fn_08006428; fn_0800a518 calls fn_08002fbc; fn_080063e0 & co call fn_08003074).

## Register-use hazard (ARMCC inter-procedural allocation)

ARMCC callers assume some leaves clobber fewer registers than AAPCS allows: delay_loop (asm,
other module) keeps its counter in **r2** across `bl delay_unit`. The C delay_unit uses r3 only.
The other ported leaves called from asm (gpio_set_*, fn_08000f70, fn_08009ad4, fn_0800a4cc,
fn_0800146c) were checked: no asm caller reads r2/r3 after the call before redefining it.

## Corrections to ../../UNIT0_2026-07.md

* `gpio_set_high_` / `gpio_set_low_` polarity is inverted (BRR vs BSRR), see top.
* SPI1 MOSI is **PA12** (AF0), CS **PA15**, D/C **PB5** (low = command), RESET **PB4**; the README
  lists PB5 only as "display data or DC line (not pinned)" and PA12 as unexplained.
* The panel is not one fixed ST7735: three controllers are supported, two NV3023-class and one
  ST7735S-style, chosen at boot from a bit-banged RDDID read (IDs above).
* "FUN_08006944 init" is spi_init_variant_ (hspi1 HAL config); the panel init is fn_08002fbc /
  fn_08003074 + fn_08002854.
* The SPI1 prescaler is /2 (24 MHz); SPI2 /4 (12 MHz). SPI2 is re-initialised twice per read
  (full duplex for the header, RX-only for the data).
* "FUN_08009cc8 -> FUN_08005be4 decoder path for a compressed asset class" is wrong:
  fn_08005be4 = HAL_SPI_Transmit_DMA and fn_08009cc8 draws a raw RGB565 image from MCU flash
  (0x0800C000, 60x32). The backgrounds at 0x8 / 0x6408 are drawn by blit_rect as plain
  80x160 RGB565 -- if they decode to noise from the dump, that is the dump (corrupt chunks),
  not a format.
* 32x62 sprites: 5 entries 0x13B460 + i*0xF80 (table 0x0800B2A4); the README's "18x48 at
  0x141160" is a single icon. 54x124 sprites are the 24-frame puff animation (two themes).
* SCK/MOSI/MISO order on PB6/PB7/PF0: not resolvable from this module (the SPI2 GPIO MspInit is
  spi2_init_ 0x0800ABD8, another module).
* The asset map lives in code constants as much as in the ROM tables, and the table dims are
  partly stale (see above).

## Open questions

* Which code sets g_panel_type's default (the .data image) and what happens when no ID matches.
* g_rc0 (0x200001C0) meaning (fn_0800a4cc / fn_0800a4e0 / fn_0800ae00).
* PA15 left low after every blit_rect: harmless for the panel (the next command toggles it).
