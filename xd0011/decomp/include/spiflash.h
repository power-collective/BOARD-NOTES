/* spiflash.h -- external 4 MB Puya SPI NOR (JEDEC 85 60 16) on SPI2, XD0011_NTMB (see src/spiflash.c). */
#pragma once
#include <stdint.h>
#include "n32g031.h"
#include "fw_ram.h"

/* Bus: SPI2, PA9 = SCK, PA10 = MISO (flash DO), PA11 = MOSI (flash DI), all AF0; PA8 = CS# (GPIO, active low).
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

/* Usage record: 4-byte little-endian copy of the usage accumulator (RAM 0x20000134 = ram_110 + 0x24)
 * + tag byte 0xBB, alone in the last 4 KB sector 0x3FF000 (erased and rewritten on every save). */
#define FLASH_RECORD_ADDR   0x3FF000u
#define FLASH_RECORD_TAG    0xBB
#define FLASH_RECORD_LEN    5
#define g_usage             FW_U32(0x20000134)

/* SPI2 init parameters kept in SRAM at 0x20000D68 (SPI_InitType, 9 x u16, to 0x20000D79). The glyph reader
 * fnm1_0800506c sets DataDirection = RX only (0x400) for DMA reads; flash_dma_read_end sets it back to full
 * duplex and re-inits SPI2. */
#define g_spi2_init         ((volatile SPI_InitType *)0x20000D68)

#define flash_save_usage    fnm1_0800515c

void    flash_spi_init(void);
void    flash_dma_read_end(void);
void    fnm1_0800515c(void);                                          /* flash_save_usage */
void    flash_sector_erase(uint32_t addr);
void    flash_spi_power_down(void);
void    flash_spi_gpio_init(void);
void    flash_read(uint8_t *buf, uint32_t addr, uint16_t n);
uint8_t spi2_xfer(uint8_t b);
void    flash_wait_busy(void);
void    flash_write(const uint8_t *buf, uint32_t addr, uint16_t n);
void    flash_write_enable(void);
void    flash_page_program(const uint8_t *buf, uint32_t addr, uint16_t n);
