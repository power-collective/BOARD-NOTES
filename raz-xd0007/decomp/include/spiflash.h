/* spiflash.h -- external 1 MB SPI NOR flash on SPI2 (see src/spiflash.c). */
#pragma once
#include <stdint.h>
#include "n32g031.h"

/* Bus: SPI2, PA9 = SCK, PA10 = MISO, PA11 = MOSI (all AF0), PA8 = CS# (GPIO, active low).
 * SPI2 is shared with the image blitter (lcd_blit_xflash), which streams flash data by DMA. */
#define FLASH_CS_PIN        GPIO_PIN_8
#define FLASH_SCK_PIN       GPIO_PIN_9
#define FLASH_MISO_PIN      GPIO_PIN_10
#define FLASH_MOSI_PIN      GPIO_PIN_11

/* SPI NOR commands used by the stock firmware (no JEDEC-ID, power-down or fast-read). */
#define FLASH_CMD_PAGE_PROGRAM  0x02
#define FLASH_CMD_READ          0x03
#define FLASH_CMD_RDSR          0x05    /* status register 1, bit 0 = WIP */
#define FLASH_CMD_WREN          0x06
#define FLASH_CMD_SECTOR_ERASE  0x20    /* 4 KB */
#define FLASH_DUMMY             0xA5    /* byte clocked out while reading */
#define FLASH_PAGE_SIZE         256

/* Usage record: 4-byte little-endian copy of the usage counter g_usage_cs + tag byte 0xBB,
 * alone in the 4 KB sector at 0xF8000 (erased and rewritten on every save). */
#define FLASH_RECORD_ADDR   0xF8000u
#define FLASH_RECORD_TAG    0xBB
#define FLASH_RECORD_LEN    5

/* SPI2 init parameters kept in SRAM at 0x2000021A (SPI_InitType, 9 x u16). The blitter changes
 * the direction field for receive-only DMA; flash_dma_read_end sets it back to full duplex. */
#undef  g_spi2_init   /* fw_ram.h has it untyped; typed view for this module */
#define g_spi2_init         ((volatile SPI_InitType *)0x2000021A)
