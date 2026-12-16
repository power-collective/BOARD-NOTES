# spiflash: external SPI NOR + usage record (src/spiflash.c)

> **Checked against `../../XD0007_BOARD.md` (2026-12-16):** the times here (~1 ms tick, ~11 ms slow tick, ~50 ms bus
> guard, 905 slow ticks ≈ 10 s per usage step) already use the 1.008 ms / 11.09 ms ticks; no ×2 correction applies.
> PB2 is not used by this module.

## Bus
- SPI2 (0x40014400, APB2), master, **mode 3** (CPOL high, CPHA 2nd edge), 8 bit, MSB first, software NSS,
  baud prescaler /4 of PCLK2, CRC poly 7 (unused). Parameters live in an SPI_InitType at 0x2000021A.
- PA9 SCK, PA10 MISO, PA11 MOSI: AF0 push-pull. **PA8 CS#**: push-pull GPIO output, driven by
  GPIO_Set/ResetBits (confirmed: matches PINMAP.md; STOCK notes' pin table calling PA8 "display CS/DC/RESET?" is wrong).
- Clocks enabled by fn_080068d8: GPIOA, then AFIO|SPI2 (0x401).
- SPI2 is shared with the image blitter fn_08001d68 (other module). It sends READ 0x03 + address by hand, then
  streams through DMA ch3 (SPI2 RX -> 2 x 512-byte ping-pong buffer at 0x2000022C..0x2000062B) with ch4 clocking dummy
  TX bytes, and ch5 feeds the LCD on SPI1. fn_0800492c ends the stream: it waits for DMA TC3, raises CS#, clears SPI2 RX-DMA enable
  and ch3 EN, re-inits SPI2 full duplex, does a dummy DAT read, then RDSR-waits. (RAZ-RE readme says 4096-byte chunks;
  the code uses 512-byte DMA halves.)

## Commands used (complete list)
| cmd | use | function |
|---|---|---|
| 0x03 READ | record read, image streaming | fn_08006948, fn_08001d68 |
| 0x02 PAGE PROGRAM | record write, UART image loader | fn_08006b70 (via fn_08006a24) |
| 0x20 SECTOR ERASE 4 KB | record, UART loader | fn_08006828 |
| 0x06 WREN | before every program/erase | fn_08006b4c |
| 0x05 RDSR | WIP poll after every program/erase, after a DMA stream | fn_080069ec |

No JEDEC ID (0x9F), no fast read, **no deep power-down / release (0xB9/0xAB)**: the flash stays in standby powered.
Read sends 0xA5 as the dummy byte. RDSR polling has no iteration limit.

## Power sequence (contradicts STOCK_N32G031_HARDWARE_NOTES "powers SPI2 only during access")
- Up: fn_080041f4 (pins + clocks, CS# high, SPI_Init, SPI_Enable) is called from main at boot and from the wake-up
  path of the sleep routine fn_0800611c. SPI2 then stays enabled for the whole awake time.
- Down: fn_08006874 (called from the sleep-prep fn_080045ac): SPI_Enable(DISABLE), SPI_I2S_DeInit (RCC reset), SPI2
  clock off, PA9/PA10/PA11/PA8 -> GPIO input. Only .Pin/.Mode of the GPIO_InitType are written; Pull/Speed/Drive
  are stale stack words (the SPI1 park fn_08002f24 called just before has the same frame and same omission), so CS#
  floats/pulls per leftover data in sleep. So a live probe sees SPE=1 only while awake, not per access.

## Byte transfer and the watchdog counter
fn_080069a4: ram_058 = 0; wait TXE; write DAT; ram_058 = 0; wait RXNE; return DAT (u8).
The vendor-modified SPI_I2S_GetStatus (and DMA_GetFlagStatus) does NVIC_SystemReset when the u16 at 0x20000058
is > 50. The TIM6 ISR increments it once per tick (every 2nd TIM6 interrupt, ~1 ms; saturates at 0xFFFA). Because it is
cleared before each flag poll, the guard only fires if one SPI flag stays stuck for ~50 ms
(e.g. SPI2 clock off). Long erases are safe because every RDSR byte clears it again. fn_0800492c clears it
before polling DMA TC3, so a DMA image stream must finish within ~50 ms per poll.

## Usage record (sector 0xF8000)
- Format: bytes 0..3 = u32 little endian `g_usage` (ram_158), byte 4 = 0xBB tag. The rest of the 4 KB sector is erased (0xFF).
- Read once at boot (fn_0800401c from main): tag != 0xBB -> g_usage = 0 (new device / erased record).
- Written by fn_08004994: sector erase + 5-byte program. Caller fn_080039c4 (main loop, triggered by a flag the TIM6 ISR sets
  every 11 ticks) saves when the liquid level (fn_080018a4 = 6 - g_usage/38000, 0 at >= 228000) drops, or whenever
  g_usage != g_usage_saved (ram_15c), then copies g_usage to ram_15c.
- g_usage grows in steps of 1000 (TIM6 ISR: while firing a ~11 ms tick counter at ram_13c passes 905, i.e. ~10 s of firing).
  With RAZ-RE's unit (0.01 s) that is 10 s per step, 380 s per level bar, 2280 s total. **Wear**: one 4 KB erase per
  10 s of firing (~228 erases for the device life), negligible against 100k cycles. A power loss between erase and
  program leaves the sector blank -> counter resets to 0 at next boot (juice meter full).

## UART loader (fn_080053e0, other module)
Uses fn_08006828/fn_08006a24 to write the external flash from UART packets: a 5-byte header at 0x20000214
(byte 0 = payload length, bytes 1..4 = u32 LE checksum, compared with a 16-bit sum of the payload bytes); mismatch -> reply
0x55 0xAA. On the first good packet it erases sector 0, then programs 128 bytes (fixed) per packet at packet_index*128, and erases the next 4 KB sector after every 32 packets;
replies "ok". It is the factory image/asset programmer.

## fn_08006a24 (page-split write)
ST "SPI_FLASH_BufferWrite" example with u8 counters. Quirk: page-aligned address with n >= 256 always ends with a
program of n % 256 bytes, even 0 (WREN + 02 + address, no data). Not triggered by stock callers (5 or 128 bytes).

## Variants
All 13 functions are byte-identical in a, g1 and w (xvariant shows no difference).

## Tests
- equiv.py: all OK on a/g1/w (2000 trials). fn_08006948 reads are capped at 0x140 bytes in args_spiflash.py so a
  read finishes inside equiv's instruction budget.
- tools/spiflash_cov.py: SPI NOR model on SPI2 (CS# via GPIO_Set/ResetBits PA8, MISO by stubbing SPI_I2S_ReceiveData), planted
  record and busy states; compares command log + final flash contents. Caught planted bugs in a24 page splitting (two kinds),
  the record byte order, the RDSR WIP bit and the tag byte. The plain equiv run missed three of these.
