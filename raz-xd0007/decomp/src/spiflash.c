/* REPLACES: flash_spi_init flash_dma_read_end flash_save_usage flash_sector_erase flash_spi_power_down flash_spi_gpio_init flash_read spi2_xfer flash_wait_busy flash_write flash_write_enable flash_page_program flash_load_usage */
/*
 * spiflash.c -- the external 1 MB SPI NOR flash (GD25Q80-class) on SPI2, and the persistent usage record.
 *
 * Bus: SPI2 master, mode 3 (CPOL high, CPHA 2nd edge), 8-bit MSB first, software NSS, PCLK2/4.
 * PA9 SCK, PA10 MISO, PA11 MOSI (AF0), PA8 CS# as a push-pull GPIO driven by GPIO_Set/ResetBits.
 * All byte traffic goes through spi2_xfer (polled, full duplex). The same SPI2 bus is also used
 * by the image blitter lcd_blit_xflash (flash READ 0x03 + DMA ch3/ch4 into the LCD on SPI1).
 *
 * Commands used: 0x03 READ, 0x02 PAGE PROGRAM, 0x20 4K SECTOR ERASE, 0x06 WREN, 0x05 RDSR (WIP poll).
 * Nothing else: no JEDEC ID, no deep power-down (0xB9/0xAB). In sleep the SPI2 block is reset and
 * clocked off and its four pins (incl. CS#) are made inputs (flash_spi_power_down).
 *
 * Every SPI flag poll is guarded by the vendor-modified SPI_I2S_GetStatus: spi2_xfer clears the
 * u16 g_busy_timeout_ms before each poll, the TIM6 tick ISR counts it up, and GetStatus resets the chip once
 * it is > 50. Since it is cleared per byte, a long erase (RDSR loop) never trips it; only a single
 * stuck TXE/RXNE flag does.
 */
#include "n32g031.h"
#include "fw_ram.h"
#include "spiflash.h"

void flash_spi_gpio_init(void);
uint8_t spi2_xfer(uint8_t b);
void flash_wait_busy(void);
void flash_write_enable(void);
void flash_page_program(const uint8_t *buf, uint32_t addr, uint16_t n);
void flash_sector_erase(uint32_t addr);
void flash_read(uint8_t *buf, uint32_t addr, uint16_t n);
void flash_write(const uint8_t *buf, uint32_t addr, uint16_t n);

#define CS_LOW()   GPIO_ResetBits(GPIOA, FLASH_CS_PIN)
#define CS_HIGH()  GPIO_SetBits(GPIOA, FLASH_CS_PIN)

/* 0800401c flash_load_usage: read the 5-byte record at 0xF8000; if byte 4 is the 0xBB tag,
 * g_usage_cs = bytes 0..3 (little endian), else g_usage_cs = 0. Called once from main at boot. */
void flash_load_usage(void)
{
    uint8_t rec[8];
    flash_read(rec, FLASH_RECORD_ADDR, FLASH_RECORD_LEN);
    if (rec[4] == FLASH_RECORD_TAG) {
        g_usage_cs = rec[3];
        g_usage_cs = (g_usage_cs << 8) | rec[2];
        g_usage_cs = (g_usage_cs << 8) | rec[1];
        g_usage_cs = (g_usage_cs << 8) | rec[0];
    } else {
        g_usage_cs = 0;
    }
}

/* 080041f4 flash_spi_init: power the bus up (GPIO/clock setup, CS# high), then SPI2 master
 * mode 3, 8 bit, MSB first, soft NSS, PCLK2/4, CRC poly 7 -- parameters kept in g_spi2_init
 * (0x2000021A) so the blitter can re-init. Called from main and from the wake-up path. */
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

/* 0800492c flash_dma_read_end: end of a DMA image stream (called by the blitter lcd_blit_xflash):
 * wait for DMA ch3 transfer-complete (SPI2 RX), CS# high, clear SPI2 RX-DMA enable and DMA ch3 EN,
 * re-init SPI2 as full duplex, drain DAT, then wait until the flash is not busy (RDSR). */
void flash_dma_read_end(void)
{
    g_busy_timeout_ms = 0;
    while (DMA_GetFlagStatus(DMA_FLAG_TC3, DMA) == RESET)
        ;
    CS_HIGH();
    SPI2->CTRL2 &= 0xFFFE;          /* SPI_I2S_DMA_RX off */
    DMA_CH3->CHCFG &= 0xFFFE;       /* channel 3 disable */
    g_spi2_init->DataDirection = SPI_DIR_DOUBLELINE_FULLDUPLEX;
    SPI_Init(SPI2, (SPI_InitType *)g_spi2_init);
    (void)SPI2->DAT;                /* dummy read (stock passes it to the next call, which ignores it) */
    flash_wait_busy();
}

/* 08004994 flash_save_usage: write g_usage_cs to the record: erase sector 0xF8000, program 5 bytes
 * (u32 LE + 0xBB). Called from ui_home_juice whenever g_usage_cs differs from the last saved copy. */
void flash_save_usage(void)
{
    uint8_t rec[8];
    rec[0] = (uint8_t)g_usage_cs;
    rec[1] = (g_usage_cs & 0xFF00) >> 8;
    rec[2] = (g_usage_cs & 0xFF0000) >> 16;
    rec[3] = g_usage_cs >> 24;
    rec[4] = FLASH_RECORD_TAG;
    flash_sector_erase(FLASH_RECORD_ADDR);
    flash_write(rec, FLASH_RECORD_ADDR, FLASH_RECORD_LEN);
}

/* 08006828 flash_sector_erase: WREN, 0x20 + 24-bit address (4 KB sector), wait not busy.
 * Also used by the UART image loader uart_upload_block (erases sector 0, then every 4 KB). */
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

/* 08006874 flash_spi_power_down: before sleep: SPI2 off, reset (DeInit), clock off, PA9/PA10/PA11/
 * PA8 -> input. Stock fills only .Pin and .GPIO_Mode; .GPIO_Pull/.Speed/.Current are whatever is
 * on the stack (the struct is at entry SP - 0x1C), so this naked wrapper rebuilds the ARMCC frame
 * (push {lr}; sub sp,#0x1c; struct at sp+4) to read the very same stale words. */
static void spi2_park_body(GPIO_InitType *g) __attribute__((used, noinline));
void flash_spi_power_down(void) __attribute__((naked));

void flash_spi_power_down(void)
{
    __asm volatile(
        "push {lr}              \n"
        "sub  sp, #0x1c         \n"
        "add  r0, sp, #4        \n"
        "bl   spi2_park_body    \n"
        "add  sp, #0x1c         \n"
        "pop  {pc}              \n");
}

static void spi2_park_body(GPIO_InitType *g)
{
    SPI_Enable(SPI2, DISABLE);
    SPI_I2S_DeInit(SPI2);
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_SPI2, DISABLE);
    g->Pin = FLASH_SCK_PIN;
    g->GPIO_Mode = GPIO_MODE_INPUT;
    /* Stock never writes GPIO_Pull / GPIO_Current here: they are stale stack words. On a real
     * sleep entry they are always 0x080010B5 (a return address) and 1, in all three images
     * (measured with tools/boottrace.py). GPIO_InitPeripheral ORs the Pull word into PUPD
     * unshifted, so stock really does set odd pull bits while asleep. Pinned to the stock values
     * because gcc callers leave different words there. */
    g->GPIO_Pull = 0x080010B5u;
    g->GPIO_Current = 1;
    GPIO_InitPeripheral(GPIOA, g);
    g->Pin = FLASH_MISO_PIN;
    GPIO_InitPeripheral(GPIOA, g);
    g->Pin = FLASH_MOSI_PIN;
    GPIO_InitPeripheral(GPIOA, g);
    g->Pin = FLASH_CS_PIN;
    GPIO_InitPeripheral(GPIOA, g);
}

/* 080068d8 flash_spi_gpio_init: GPIOA + AFIO + SPI2 clocks on; PA9 SCK / PA11 MOSI / PA10 MISO
 * AF0 push-pull, PA8 CS# push-pull output (no pull, low speed, high drive = struct defaults). */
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

/* 08006948 flash_read: 0x03 READ + 24-bit address, n bytes into buf (0xA5 clocked out per byte).
 * No busy check first. */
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

/* 080069a4 spi2_xfer: send one byte on SPI2, return the byte received. Clears the wait-loop
 * watchdog counter g_busy_timeout_ms before the TXE poll and again before the RXNE poll. */
uint8_t spi2_xfer(uint8_t b)
{
    g_busy_timeout_ms = 0;
    while (SPI_I2S_GetStatus(SPI2, SPI_I2S_TE_FLAG) == RESET)
        ;
    SPI_I2S_TransmitData(SPI2, b);
    g_busy_timeout_ms = 0;
    while (SPI_I2S_GetStatus(SPI2, SPI_I2S_RNE_FLAG) == RESET)
        ;
    return (uint8_t)SPI_I2S_ReceiveData(SPI2);
}

/* 080069ec flash_wait_busy: CS# low, 0x05 RDSR, clock 0xA5 until WIP (bit 0) reads 0, CS# high.
 * No iteration limit (the per-byte g_busy_timeout_ms reset keeps the watchdog quiet). */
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

/* 08006a24 flash_write: page-aligned splitter over flash_page_program (the ST "SPI_FLASH_BufferWrite"
 * example, u8 page counts so n < 64 KB). Does not erase. Quirk kept: with a page-aligned address and
 * n >= 256 it always issues a final program of n % 256 bytes, even when that is 0 (WREN + 02 + addr). */
void flash_write(const uint8_t *buf, uint32_t addr, uint16_t n)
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

/* 08006b4c flash_write_enable: CS# low, 0x06 WREN, CS# high. */
void flash_write_enable(void)
{
    CS_LOW();
    spi2_xfer(FLASH_CMD_WREN);
    CS_HIGH();
}

/* 08006b70 flash_page_program: WREN, 0x02 + 24-bit address + n data bytes, CS# high, wait not busy.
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
