/* REPLACES: flash_spi_init flash_dma_read_end fnm1_0800515c flash_sector_erase flash_spi_power_down flash_spi_gpio_init flash_read spi2_xfer flash_wait_busy flash_write flash_write_enable flash_page_program */
/*
 * spiflash.c -- the external 4 MB Puya SPI NOR (JEDEC 85 60 16) on SPI2, and the persistent usage record.
 * XD0011_NTMB (N32G031), module #1 image.
 *
 * Bus: SPI2 master, mode 3 (CPOL high, CPHA 2nd edge), 8-bit MSB first, software NSS, PCLK2/4.
 * PA9 SCK, PA10 MISO, PA11 MOSI (AF0), PA8 CS# as a push-pull GPIO driven by GPIO_Set/ResetBits.
 * All byte traffic goes through spi2_xfer (polled, full duplex). The same SPI2 bus is also used
 * by the image blitter lcd_blit_xflash (flash READ 0x03 + DMA ch3/ch4 into the LCD on SPI1).
 *
 * Commands used: 0x03 READ, 0x02 PAGE PROGRAM, 0x20 4K SECTOR ERASE, 0x06 WREN, 0x05 RDSR (WIP poll).
 * Nothing else: no JEDEC ID, no deep power-down (0xB9/0xAB), only 24-bit addresses (enough for 4 MB).
 *
 * Every SPI flag poll goes through the vendor-modified SPI_I2S_GetStatus (fnm1_080049a4): spi2_xfer clears the
 * u16 g_busy_timeout_ms (0x2000005C) before each poll, the TIM6 ISR counts it up every 2nd interrupt, and
 * GetStatus resets the chip once it is > 80.
 *
 * The record is written by flash_save_usage (fnm1_0800515c) and read at boot by fnm1_08004628 (sys module):
 * 4 bytes little endian + 0xBB at 0x3FF000.
 */
#include "n32g031.h"
#include "fw_ram.h"
#include "lcd.h"
#include "spiflash.h"
#include "stale.h"

#define CS_LOW()   GPIO_ResetBits(GPIOA, FLASH_CS_PIN)
#define CS_HIGH()  GPIO_SetBits(GPIOA, FLASH_CS_PIN)

/* 08004900 flash_spi_init: power the bus up (GPIO/clock setup, CS# high), then SPI2 master
 * mode 3, 8 bit, MSB first, soft NSS, PCLK2/4, CRC poly 7 -- parameters kept in g_spi2_init
 * (0x20000D68) so flash_dma_read_end can re-init. Called from boot (fnm1_08006ca0) and wake-up (fnm1_08006904). */
void flash_spi_init(void)
{
    flash_spi_gpio_init();
    CS_HIGH();
    g_spi2_init->DataDirection = SPI_DIR_DOUBLELINE_FULLDUPLEX;
    g_spi2_init->SpiMode       = SPI_MODE_MASTER;
    g_spi2_init->DataLen       = SPI_DATA_SIZE_8BITS;
    g_spi2_init->CLKPOL        = SPI_CLKPOL_HIGH;
    g_spi2_init->CLKPHA        = SPI_CLKPHA_SECOND_EDGE;
    g_spi2_init->NSS           = SPI_NSS_SOFT;
    g_spi2_init->BaudRatePres  = SPI_BR_PRESCALER_4;
    g_spi2_init->FirstBit      = SPI_FB_MSB;
    g_spi2_init->CRCPoly       = 7;
    SPI_Init(SPI2, (SPI_InitType *)g_spi2_init);
    SPI_Enable(SPI2, ENABLE);
}

/* 080050e0 flash_dma_read_end: end of a DMA image stream (lcd_blit_xflash, fnm1_0800472c):
 * wait for DMA ch3 transfer-complete (SPI2 RX), CS# high, clear SPI2 RX-DMA enable and DMA ch3 EN,
 * re-init SPI2 as full duplex, drain DAT, then wait until the flash is not busy (RDSR). */
void flash_dma_read_end(void)
{
    g_busy_timeout_ms = 0;
    __asm volatile("nop");
    while (DMA_GetFlagStatus_(DMA_FLAG_TC3, DMA) == RESET)
        ;
    CS_HIGH();
    SPI2->CTRL2 &= 0xFFFE;          /* SPI_I2S_DMA_RX off */
    DMA_CH3->CHCFG &= 0xFFFE;       /* channel 3 disable */
    g_spi2_init->DataDirection = SPI_DIR_DOUBLELINE_FULLDUPLEX;
    SPI_Init(SPI2, (SPI_InitType *)g_spi2_init);
    (void)SPI2->DAT;                /* dummy read (stock passes it to flash_wait_busy, which ignores it) */
    flash_wait_busy();
}

/* 0800515c flash_save_usage: write g_usage (0x20000134) to the record: erase sector 0x3FF000, program 5 bytes
 * (u32 little endian + 0xBB). Caller: fnm1_0800417c (main loop) when the counter changed. */
void fnm1_0800515c(void)
{
    uint8_t rec[8];
    rec[0] = (uint8_t)g_usage;
    rec[1] = (g_usage & 0xFF00) >> 8;
    rec[2] = (g_usage & 0xFF0000) >> 16;
    rec[3] = g_usage >> 24;
    rec[4] = FLASH_RECORD_TAG;
    flash_sector_erase(FLASH_RECORD_ADDR);
    flash_write(rec, FLASH_RECORD_ADDR, FLASH_RECORD_LEN);
}

/* 080071c0 flash_sector_erase: WREN, 0x20 + 24-bit address (4 KB sector), wait not busy. */
void flash_sector_erase(uint32_t addr)
{
    flash_write_enable();
    CS_LOW();
    spi2_xfer(FLASH_CMD_SECTOR_ERASE);
    spi2_xfer((addr & 0xFF0000) >> 16);
    spi2_xfer((addr & 0xFF00) >> 8);
    spi2_xfer((uint8_t)addr);
    CS_HIGH();
    flash_wait_busy();
}

/* 0800720c flash_spi_power_down: before sleep (fnm1_08004c20): SPI2 off, reset (DeInit), clock off,
 * PA9/PA10/PA11/PA8 -> input. Stock fills only .Pin and .GPIO_Mode; .GPIO_Pull/.Speed/.Current are stale
 * stack: on a real sleep entry the words of the last lcd_draw_xflash frame (Pull = h << 16 | w,
 * Speed = flash address, Current = x). lcd_draw_xflash records them (g_xflash_last, include/stale.h;
 * measured with tools/boottrace.py). Alternate is not read (input mode). */
void flash_spi_power_down(void)
{
    GPIO_InitType g;
    SPI_Enable(SPI2, DISABLE);
    SPI_I2S_DeInit(SPI2);
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_SPI2, DISABLE);
    g.GPIO_Pull = g_xflash_last.wh;        /* pinned real-boot value (stale in stock) */
    g.GPIO_Speed = g_xflash_last.addr;     /* pinned real-boot value (stale in stock) */
    g.GPIO_Current = g_xflash_last.x;      /* pinned real-boot value (stale in stock) */
    g.GPIO_Alternate = 0;                  /* not read */
    g.Pin = FLASH_SCK_PIN;
    g.GPIO_Mode = GPIO_MODE_INPUT;
    GPIO_InitPeripheral(GPIOA, &g);
    g.Pin = FLASH_MISO_PIN;
    GPIO_InitPeripheral(GPIOA, &g);
    g.Pin = FLASH_MOSI_PIN;
    GPIO_InitPeripheral(GPIOA, &g);
    g.Pin = FLASH_CS_PIN;
    GPIO_InitPeripheral(GPIOA, &g);
}

/* 08007270 flash_spi_gpio_init: GPIOA + AFIO + SPI2 clocks on; PA9 SCK / PA11 MOSI / PA10 MISO
 * AF0 push-pull, PA8 CS# push-pull output (other fields = GPIO_InitStruct defaults). */
void flash_spi_gpio_init(void)
{
    GPIO_InitType g;
    GPIO_InitStruct(&g);
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOA, ENABLE);
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_SPI2 | RCC_APB2_PERIPH_AFIO, ENABLE);
    g.Pin = FLASH_SCK_PIN;
    g.GPIO_Mode = GPIO_MODE_AF_PP;
    g.GPIO_Alternate = GPIO_AF0;
    GPIO_InitPeripheral(GPIOA, &g);
    g.Pin = FLASH_MOSI_PIN;
    GPIO_InitPeripheral(GPIOA, &g);
    g.Pin = FLASH_MISO_PIN;
    g.GPIO_Mode = GPIO_MODE_AF_PP;
    GPIO_InitPeripheral(GPIOA, &g);
    g.Pin = FLASH_CS_PIN;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOA, &g);
}

/* 080072e0 flash_read: 0x03 READ + 24-bit address, n bytes into buf (0xA5 clocked out per byte).
 * No busy check first. Caller: fnm1_08004628 (boot: usage record). */
void flash_read(uint8_t *buf, uint32_t addr, uint16_t n)
{
    CS_LOW();
    spi2_xfer(FLASH_CMD_READ);
    spi2_xfer((addr & 0xFF0000) >> 16);
    spi2_xfer((addr & 0xFF00) >> 8);
    spi2_xfer((uint8_t)addr);
    while (n--)
        *buf++ = spi2_xfer(FLASH_DUMMY);
    CS_HIGH();
}

/* 0800733c spi2_xfer: send one byte on SPI2, return the byte received. Clears the bus watchdog
 * g_busy_timeout_ms before the TXE poll and again before the RXNE poll. */
uint8_t spi2_xfer(uint8_t b)
{
    g_busy_timeout_ms = 0;
    __asm volatile("nop");
    while (SPI_I2S_GetStatus_(SPI2, SPI_I2S_TE_FLAG) == RESET)
        ;
    SPI_I2S_TransmitData(SPI2, b);
    g_busy_timeout_ms = 0;
    __asm volatile("nop");
    while (SPI_I2S_GetStatus_(SPI2, SPI_I2S_RNE_FLAG) == RESET)
        ;
    return (uint8_t)SPI_I2S_ReceiveData(SPI2);
}

/* 08007384 flash_wait_busy: CS# low, 0x05 RDSR, clock 0xA5 until WIP (bit 0) reads 0, CS# high.
 * No iteration limit (the per-byte watchdog reset keeps the guard quiet). */
void flash_wait_busy(void)
{
    uint8_t sr;
    CS_LOW();
    spi2_xfer(FLASH_CMD_RDSR);
    do {
        sr = spi2_xfer(FLASH_DUMMY);
    } while (sr & 1);
    CS_HIGH();
}

/* 080073bc flash_write: page-aligned splitter over flash_page_program (the ST "SPI_FLASH_BufferWrite"
 * example, u8 page counts so n < 64 KB). Does not erase. Quirk kept: with a page-aligned address and
 * n >= 256 it always issues a final program of n % 256 bytes, even when that is 0 (WREN + 02 + addr). */
__attribute__((noinline, used)) void flash_write(const uint8_t *buf, uint32_t addr, uint16_t n)
{
    uint8_t pages, single, off, room, extra;

    off = (uint8_t)addr;
    room = (uint8_t)(FLASH_PAGE_SIZE - off);
    pages = (uint8_t)(n / FLASH_PAGE_SIZE);
    single = (uint8_t)(n % FLASH_PAGE_SIZE);
    if (off == 0) {
        if (pages == 0) {
            flash_page_program(buf, addr, n);
        } else {
            while (pages--) {
                flash_page_program(buf, addr, FLASH_PAGE_SIZE);
                addr += FLASH_PAGE_SIZE;
                buf += FLASH_PAGE_SIZE;
            }
            flash_page_program(buf, addr, single);
        }
    } else if (pages == 0) {
        if (single > room) {
            extra = single - room;
            flash_page_program(buf, addr, room);
            addr += room;
            buf += room;
            flash_page_program(buf, addr, extra);
        } else {
            flash_page_program(buf, addr, n);
        }
    } else {
        n -= room;
        pages = (uint8_t)(n / FLASH_PAGE_SIZE);
        single = (uint8_t)(n % FLASH_PAGE_SIZE);
        flash_page_program(buf, addr, room);
        addr += room;
        buf += room;
        while (pages--) {
            flash_page_program(buf, addr, FLASH_PAGE_SIZE);
            addr += FLASH_PAGE_SIZE;
            buf += FLASH_PAGE_SIZE;
        }
        if (single != 0)
            flash_page_program(buf, addr, single);
    }
}

/* 080074e4 flash_write_enable: CS# low, 0x06 WREN, CS# high. */
void flash_write_enable(void)
{
    CS_LOW();
    spi2_xfer(FLASH_CMD_WREN);
    CS_HIGH();
}

/* 08007508 flash_page_program: WREN, 0x02 + 24-bit address + n data bytes, CS# high, wait not busy.
 * Caller keeps it inside one 256-byte page. */
void flash_page_program(const uint8_t *buf, uint32_t addr, uint16_t n)
{
    flash_write_enable();
    CS_LOW();
    spi2_xfer(FLASH_CMD_PAGE_PROGRAM);
    spi2_xfer((addr & 0xFF0000) >> 16);
    spi2_xfer((addr & 0xFF00) >> 8);
    spi2_xfer((uint8_t)addr);
    while (n--)
        spi2_xfer(*buf++);
    CS_HIGH();
    flash_wait_busy();
}
