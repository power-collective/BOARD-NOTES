/* REPLACES: lcd_set_window lcd_blit_xflash delay_short lcd_init_regs lcd_power_on_blocking lcd_spi_busy lcd_spi_tx_pending lcd_fill_rect lcd_dma_tx lcd_ctl_pins_init lcd_spi_pins_init lcd_spi_shutdown lcd_spi_init lcd_spi_config lcd_write_bytes lcd_write_cmd lcd_write_data xflash_dma_setup lcd_wait_idle lcd_dma_wait lcd_draw_xflash lcd_draw_bitmap lcd_draw_version_bitmap DMA_Channel3_4_IRQHandler lcd_power_on_task lcd_power_on_step */
/*
 * lcd.c -- display path of the RAZ XD0007 (N32G031) firmware.
 *
 *   80x160 RGB565 TFT on SPI1 (PB3 SCK, PB5 MOSI, PA15 CS, PB7 D/C, PB6 RESET), write-only, mode 3, fPCLK/4.
 *   Every SPI1 byte goes out by DMA (CH5, remap SPI1_TX); the CPU only waits for TC5 and then TXE.
 *   Images live in the external 1 MB SPI NOR on SPI2 (CS PA8): lcd_blit_xflash reads them with command 0x03
 *   and streams them through a 2 x 512-byte ping-pong buffer: DMA CH3 (SPI2_RX) fills one half while
 *   CH5 sends the other half to the panel.
 *   Variants: lcd_init_regs (panel init) is an ST7735S sequence in a/g1 and an NV3023 sequence in w;
 *   lcd_draw_version_bitmap draws its bitmap at another x/width in w; lcd_power_on_step (power-up state machine) has an
 *   extra backlight branch in g1.
 *
 * All waits on DMA/SPI flags go through the vendor-modified DMA_GetFlagStatus / SPI_I2S_GetStatus, which reset
 * the MCU when the 1 ms counter g_busy_timeout_ms (cleared before each wait) exceeds 50: a ~50 ms bus watchdog.
 */
#include "n32g031.h"
#include "fw_ram.h"
#include "lcd.h"

/* other modules */
extern uint8_t spi2_xfer(uint32_t b);     /* xflash: SPI2 byte transfer (TX b, return RX) */
extern void flash_dma_read_end(void);              /* xflash: end of DMA read: wait TC3, CS PA8 high, SPI2 DMA off */
extern void wait_ms(uint32_t ms);       /* blocking delay: ms ticks via g_wait_ms */
extern void ui_draw_home(void);              /* ui: draw boot/status screen */
extern void backlight_wake(void);              /* backlight on (TIM3 CH1) */
extern void ui_enter_screen(void);
extern const uint8_t ui_version_bitmap[];          /* 16-bit bitmap in MCU flash, drawn by lcd_draw_version_bitmap */
/* MicroLIB's divider in the stock image: quotient r0, remainder r1 (libgcc's would clash with it) */
extern uint64_t fw_uidivmod(uint32_t n, uint32_t d) __asm__("__aeabi_uidivmod");

/* 08001c24 lcd_set_window(x, y, w, h): CASET x+24 .. x+24+w-1, RASET y .. y+h-1, then RAMWR (0x2C).
 * Only the low byte of each coordinate is sent (high bytes are always 0). Leaves D/C low. */
void lcd_set_window(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint16_t xs = (uint16_t)(x + LCD_COL_OFFSET), ys = (uint16_t)y;
    uint16_t dx = (uint16_t)(w - 1), dy = (uint16_t)(h - 1);
    lcd_write_cmd(0x2A);
    lcd_write_data(0);
    lcd_write_data((uint8_t)xs);
    lcd_write_data(0);
    lcd_write_data((uint8_t)(xs + dx));
    lcd_write_cmd(0x2B);
    lcd_write_data(0);
    lcd_write_data((uint8_t)ys);
    lcd_write_data(0);
    lcd_write_data((uint8_t)(ys + dy));
    lcd_write_cmd(0x2C);
}

/* 08001c88 DMA_Channel3_4_IRQHandler: clears TC3 if pending (the blit path polls, interrupts are not enabled). */
void DMA_Channel3_4_IRQHandler(void)
{
    if (DMA_GetIntStatus(DMA_FLAG_TC3, DMA))
        DMA_ClrIntPendingBit(DMA_FLAG_TC3, DMA);
}

/* 08001d68 lcd_blit_xflash(x, y, w, h, spr): draw an image stored in the external SPI NOR.
 *   Byte count = spr->w * spr->h * 2 (the window comes from w/h).  Flash CS (PA8) low, READ 0x03 + 24-bit
 *   address (MSB first, by CPU), LCD CS low, window, then DMA ping-pong in 512-byte chunks:
 *     CH4 clocks dummy bytes out of SPI2, CH3 receives them into half g_xflash_half of XFLASH_BUF;
 *     on TC3 the half goes to CH5 -> SPI1 while CH3/CH4 refill the other half; wait TC5; repeat.
 *   Ends with flash CS high (flash_dma_read_end), LCD CS high and g_xflash_blit_done = 1 (done flag). */
void lcd_blit_xflash(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const lcd_sprite_t *spr)
{
    g_xflash_total = (uint32_t)spr->w * spr->h * 2;      /* total bytes */
    g_xflash_done = 0;                                  /* bytes sent */
    g_xflash_blit_done = 0;                                  /* done flag */
    GPIO_ResetBits(XFLASH_PORT_CS, XFLASH_PIN_CS);
    spi2_xfer(0x03);                            /* READ DATA */
    spi2_xfer((spr->addr << 8) >> 24);
    spi2_xfer((uint16_t)spr->addr >> 8);
    spi2_xfer(*(const uint8_t *)&spr->addr);
    GPIO_ResetBits(LCD_PORT_CS, LCD_PIN_CS);
    lcd_set_window(x, y, w, h);
    xflash_dma_setup(XFLASH_BUF, XFLASH_CHUNK, 1);
    lcd_dma_tx(XFLASH_BUF, XFLASH_CHUNK, LCD_DMA_PREP);

    g_busy_timeout_ms = 0;
    while (SPI_I2S_GetStatus(SPI2, SPI_I2S_BUSY_FLAG) == SET)
        __asm volatile("nop");
    SPI_I2S_EnableDma(SPI2, SPI_I2S_DMA_RX, DISABLE);
    DMA_EnableChannel(DMA_CH3, DISABLE);
    SPI_I2S_ReceiveData(SPI2);                    /* drop the byte left from the address phase */
    SPI_I2S_EnableDma(SPI2, SPI_I2S_DMA_TX, ENABLE);
    SPI_I2S_EnableDma(SPI2, SPI_I2S_DMA_RX, ENABLE);
    SPI_I2S_EnableDma(SPI1, SPI_I2S_DMA_TX, ENABLE);

    if (g_xflash_total - g_xflash_done > XFLASH_CHUNK) g_xflash_chunk = XFLASH_CHUNK;
    else g_xflash_chunk = g_xflash_total - g_xflash_done;
    DMA_EnableChannel(DMA_CH3, DISABLE);
    DMA_EnableChannel(DMA_CH4, DISABLE);
    DMA_CH3->MADDR = (g_xflash_half << 9) + XFLASH_BUF;
    DMA_CH3->TXNUM = g_xflash_chunk;
    DMA_CH4->TXNUM = g_xflash_chunk;
    DMA_ClearFlag(DMA_FLAG_TC3, DMA);
    DMA_EnableChannel(DMA_CH3, ENABLE);
    DMA_EnableChannel(DMA_CH4, ENABLE);
    GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_DC);

    for (;;) {
        g_busy_timeout_ms = 0;
        while (!DMA_GetFlagStatus(DMA_FLAG_TC3, DMA))      /* chunk read from flash */
            __asm volatile("nop");
        DMA_EnableChannel(DMA_CH5, DISABLE);
        DMA_CH5->MADDR = (g_xflash_half << 9) + XFLASH_BUF;
        DMA_CH5->TXNUM = g_xflash_chunk;
        DMA_ClearFlag(DMA_FLAG_TC5, DMA);
        DMA_EnableChannel(DMA_CH5, ENABLE);                /* ... and out to the panel */
        g_xflash_done = g_xflash_done + g_xflash_chunk;
        if (g_xflash_done >= g_xflash_total)
            break;
        if (g_xflash_total - g_xflash_done > XFLASH_CHUNK) g_xflash_chunk = XFLASH_CHUNK;
        else g_xflash_chunk = g_xflash_total - g_xflash_done;
        g_xflash_half = g_xflash_half ^ 1;                             /* other half */
        DMA_EnableChannel(DMA_CH3, DISABLE);
        DMA_EnableChannel(DMA_CH4, DISABLE);
        DMA_CH3->MADDR = (g_xflash_half << 9) + XFLASH_BUF;
        DMA_CH3->TXNUM = g_xflash_chunk;
        DMA_CH4->TXNUM = g_xflash_chunk;
        DMA_ClearFlag(DMA_FLAG_TC3, DMA);
        DMA_EnableChannel(DMA_CH3, ENABLE);
        DMA_EnableChannel(DMA_CH4, ENABLE);
        g_busy_timeout_ms = 0;
        while (!DMA_GetFlagStatus(DMA_FLAG_TC5, DMA))      /* previous half sent */
            __asm volatile("nop");
    }
    __asm volatile("nop");
    g_busy_timeout_ms = 0;
    while (!DMA_GetFlagStatus(DMA_FLAG_TC5, DMA))
        __asm volatile("nop");
    g_busy_timeout_ms = 0;
    while (!DMA_GetFlagStatus(DMA_FLAG_TC3, DMA))
        __asm volatile("nop");
    flash_dma_read_end();
    GPIO_SetBits(LCD_PORT_CS, LCD_PIN_CS);
    g_xflash_blit_done = 1;
}

/* 080020e0 delay_loop(n): busy loop, n iterations of 3 instructions (kept in asm so the timing is the same). */
void delay_short(uint32_t n)
{
    __asm volatile(
        "   b 2f          \n"
        "1: sub %0, #1     \n"
        "2: cmp %0, #0    \n"
        "   bne 1b        \n"
        : "+l"(n) : : "cc");
}

/* 08002468 lcd_init_regs(): controller register setup (sent after SLPOUT + 120 ms, before DISPON).
 * Table format: n, cmd, n data bytes; n = 0xFF ends.  See notes_lcd.md for the decode. */
#if defined(VARIANT_W)
/* NV3023 (NewVision): FF A5 opens the manufacturer register bank, FF 00 closes it */
static const uint8_t lcd_init_tab[] = {
    1, 0xFF, 0xA5,
    1, 0x3E, 0x09,
    1, 0x3A, 0x65,
    1, 0x82, 0x00,
    1, 0x98, 0x00,
    1, 0x63, 0x0F,
    1, 0x64, 0x0F,
    1, 0xB4, 0x34,
    1, 0xB5, 0x30,
    1, 0x83, 0x03,
    1, 0x86, 0x04,
    1, 0x87, 0x16,
    1, 0x88, 0x2F,
    1, 0x89, 0x29,
    1, 0x93, 0x63,
    1, 0x96, 0x81,
    1, 0xC3, 0x11,
    1, 0xE6, 0x00,
    1, 0x99, 0x01,
    1, 0x70, 0x07, 1, 0x71, 0x21, 1, 0x72, 0x15, 1, 0x73, 0x0F,     /* gamma (positive) */
    1, 0x74, 0x16, 1, 0x75, 0x18, 1, 0x76, 0x2E, 1, 0x77, 0x0A,
    1, 0x78, 0x07, 1, 0x79, 0x3A, 1, 0x7A, 0x04, 1, 0x7B, 0x09,
    1, 0x7C, 0x0E, 1, 0x7D, 0x1B, 1, 0x7E, 0x20, 1, 0x7F, 0x08,
    1, 0xA0, 0x30, 1, 0xA1, 0x2F, 1, 0xA2, 0x0D, 1, 0xA3, 0x13,     /* gamma (negative) */
    1, 0xA4, 0x0D, 1, 0xA5, 0x23, 1, 0xA6, 0x42, 1, 0xA7, 0x07,
    1, 0xA8, 0x09, 1, 0xA9, 0x3D, 1, 0xAA, 0x09, 1, 0xAB, 0x12,
    1, 0xAC, 0x09, 1, 0xAD, 0x04, 1, 0xAE, 0x29, 1, 0xAF, 0x07,
    1, 0xFF, 0x00,
    0, 0x11,                                    /* SLPOUT (again; no delay follows) */
    1, 0x36, 0x08,                              /* MADCTL: BGR */
    0xFF
};
#else
/* ST7735S (Sitronix) */
static const uint8_t lcd_init_tab[] = {
    3, 0xB1, 0x05, 0x3A, 0x3A,                  /* FRMCTR1 */
    3, 0xB2, 0x05, 0x3A, 0x3A,                  /* FRMCTR2 */
    6, 0xB3, 0x05, 0x3A, 0x3A, 0x05, 0x3A, 0x3A,/* FRMCTR3 */
    1, 0xB4, 0x03,                              /* INVCTR: column inversion in all modes */
    3, 0xC0, 0x0E, 0x0E, 0x04,                  /* PWCTR1 */
    1, 0xC1, 0x06,                              /* PWCTR2 */
    2, 0xC2, 0x0D, 0x00,                        /* PWCTR3 */
    2, 0xC3, 0x8D, 0x2A,                        /* PWCTR4 */
    2, 0xC4, 0x8D, 0xEE,                        /* PWCTR5 */
    1, 0xC5, 0x03,                              /* VMCTR1 */
    1, 0x36, 0xC8,                              /* MADCTL: MY|MX|BGR */
    16, 0xE0, 0x10, 0x0E, 0x02, 0x03, 0x0E, 0x07, 0x02, 0x07, 0x0A, 0x12, 0x27, 0x37, 0x00, 0x0D, 0x0E, 0x10,
    16, 0xE1, 0x10, 0x0E, 0x03, 0x03, 0x0F, 0x06, 0x02, 0x08, 0x0A, 0x13, 0x26, 0x36, 0x00, 0x0D, 0x0E, 0x10,
    1, 0x3A, 0x05,                              /* COLMOD: 16 bpp */
    0xFF
};
#endif

void lcd_init_regs(void)
{
    const uint8_t *p = lcd_init_tab;
    while (*p != 0xFF) {
        uint8_t n = *p++;
        lcd_write_cmd(*p++);
        while (n--)
            lcd_write_data(*p++);
    }
}

/* 0800261c lcd_power_on_blocking(): reset pulse PB6 (high 5 ms, low 5 ms, high 10 ms), CS low, SLPOUT,
 * 120 ms, register init, DISPON, 10 ms, RAMWR, clear the screen to black, g_lcd_power_state = 13 (power-up done). */
void lcd_power_on_blocking(void)
{
    GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_RST);
    wait_ms(5);
    GPIO_ResetBits(LCD_PORT_CTL, LCD_PIN_RST);
    wait_ms(5);
    GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_RST);
    wait_ms(10);
    GPIO_ResetBits(LCD_PORT_CS, LCD_PIN_CS);
    lcd_write_cmd(0x11);                          /* SLPOUT */
    wait_ms(120);
    lcd_init_regs();
    lcd_write_cmd(0x29);                          /* DISPON */
    wait_ms(10);
    lcd_write_cmd(0x2C);                          /* RAMWR */
    lcd_fill_rect(0, 0, LCD_W, LCD_H, 0);
    g_lcd_power_state = 13;
}

/* 08002698 lcd_power_on_step(): non-blocking version of lcd_power_on_blocking, one step per call.
 * g_lcd_power_state = state, g_lcd_power_ms = ms counter (incremented by the 1 ms tick, cleared on each transition).
 *   0 RESET high -> 1 (wait >20 ms) -> 2 RESET low -> 3 (wait >=120 ms) -> 4 RESET high -> 5 (wait >=20 ms)
 *   -> 6 CS low, SLPOUT -> 7 (wait >160 ms) -> 9 init regs + DISPON -> 10 (wait >40 ms) -> 11 clear screen
 *   -> 12 (wait >40 ms) -> backlight/first screen -> 13 done.  State 8 and 14+ do nothing. */
void lcd_power_on_step(void)
{
    switch (g_lcd_power_state) {
    case 0:
        GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_RST);
        g_lcd_power_state = 1;
        g_lcd_power_ms = 0;
        break;
    case 1:
        if (g_lcd_power_ms > 20) g_lcd_power_state = 2;
        break;
    case 2:
        GPIO_ResetBits(LCD_PORT_CTL, LCD_PIN_RST);
        g_lcd_power_state = 3;
        g_lcd_power_ms = 0;
        break;
    case 3:
        if (g_lcd_power_ms >= 120) g_lcd_power_state = 4;
        break;
    case 4:
        GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_RST);
        g_lcd_power_state = 5;
        break;
    case 5:
        if (g_lcd_power_ms >= 20) g_lcd_power_state = 6;
        break;
    case 6:
        GPIO_ResetBits(LCD_PORT_CS, LCD_PIN_CS);
        lcd_write_cmd(0x11);                      /* SLPOUT */
        g_lcd_power_state = 7;
        g_lcd_power_ms = 0;
        break;
    case 7:
        if (g_lcd_power_ms > 160) g_lcd_power_state = 9;
        break;
    case 9:
        lcd_init_regs();
        lcd_write_cmd(0x29);                      /* DISPON */
        g_lcd_power_state = 10;
        g_lcd_power_ms = 0;
        break;
    case 10:
        if (g_lcd_power_ms > 40) g_lcd_power_state = 11;
        break;
    case 11:
        lcd_fill_rect(0, 0, LCD_W, LCD_H, 0);
        g_lcd_power_state = 12;
        g_lcd_power_ms = 0;
        break;
    case 12:
        if (g_lcd_power_ms > 40) {
#if defined(VARIANT_G1)
            if (g_ui_screen == 1) {
                if (g_wake_reason == 1)
                    ui_draw_home();
            } else if (g_ui_screen == 2 || g_ui_screen == 3) {
                backlight_wake();
            }
#else
            if (g_ui_screen == 1 && g_wake_reason == 1)
                ui_draw_home();
#endif
            g_lcd_power_state = 13;
            g_lcd_power_ms = 0;
            g_idle_ticks = 0;
        }
        break;
    default:
        break;
    }
}

/* 08002a68 lcd_spi_busy(): 1 while SPI1 STS.BUSY is set. */
uint32_t lcd_spi_busy(void)
{
    return (SPI1->STS & SPI_I2S_BUSY_FLAG) == SPI_I2S_BUSY_FLAG ? 1 : 0;
}

/* 08002a80 lcd_spi_tx_full(): 1 while SPI1 STS.TE (TX buffer empty) is clear. */
uint32_t lcd_spi_tx_pending(void)
{
    return (SPI1->STS & SPI_I2S_TE_FLAG) == SPI_I2S_TE_FLAG ? 0 : 1;
}

/* 08002c28 lcd_power_on_task(): run one step of lcd_power_on_step; when power-up is done (state 13) and
 * g_wake_reason == 2, set g_flags80 bit 7, g_ui_screen = 4 and call ui_enter_screen; otherwise (state 13) g_ui_screen = 0. */
void lcd_power_on_task(void)
{
    lcd_power_on_step();
    if (g_lcd_power_state == 13) {
        if (g_wake_reason == 2) {
            g_flags80 = (uint8_t)((g_flags80 & ~0x80) + 0x80);
            g_ui_screen = 4;
            ui_enter_screen();
        } else {
            g_ui_screen = 0;
        }
    }
}

/* 08002cbc lcd_fill_rect(x, y, w, h, color): solid RGB565 fill by DMA with SPI1 in 16-bit mode.
 * The colour is put at 0x200000CC as {lo, hi, lo, hi}; CH5 repeats that halfword without incrementing.
 * Stock bug: the DMA count is w*h*2 halfwords (bytes, not pixels), so every pixel is written twice
 * (the panel wraps inside the window: harmless, just twice as slow). Counts > 0xFFFF are split. */
void lcd_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    uint8_t i = 0;
    uint32_t total;
    uint32_t c;

    lcd_wait_idle();
    c = color;
    g_lcd_fill_color = (uint8_t)c;
    ram_0cd = (uint8_t)(c >> 8);
    ram_0ce = (uint8_t)c;
    ram_0cf = (uint8_t)(c >> 8);
    g_lcd_fill_src = LCD_FILL_COLOR;
    total = w * h * 2;
    g_lcd_fill_nchunks = (uint32_t)fw_uidivmod(total, 0xFFFF);
    GPIO_ResetBits(LCD_PORT_CS, LCD_PIN_CS);
    lcd_set_window(x, y, w, h);
    GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_DC);
    lcd_spi_config(1);
    if (g_lcd_fill_nchunks != 0) {
        g_lcd_fill_chunk = 0xFFFF;
        g_lcd_fill_rest = (uint32_t)(fw_uidivmod(total, g_lcd_fill_chunk) >> 32);
        __asm volatile("nop");
        for (; i < g_lcd_fill_nchunks; i = (uint8_t)(i + 1)) {
            uint16_t n = FW_U16(0x200000C0);
            lcd_dma_tx(g_lcd_fill_src, n, LCD_DMA_FILL16);
            lcd_dma_wait();
        }
        if (g_lcd_fill_nchunks != 0) {
            uint16_t n = FW_U16(0x200000C4);
            lcd_dma_tx(g_lcd_fill_src, n, LCD_DMA_FILL16);
        }
    } else {
        lcd_dma_tx(g_lcd_fill_src, (uint16_t)total, LCD_DMA_FILL16);
    }
    lcd_dma_wait();
    GPIO_SetBits(LCD_PORT_CS, LCD_PIN_CS);
    lcd_spi_config(0);
}

/* 08002dc8 lcd_dma_tx(src, count, mode): (re)configure DMA CH5 for SPI1 TX (PADDR = SPI1 DAT, mem -> periph,
 * high priority, normal mode, remap SPI1_TX) and, except in mode 2, start it.  Also drives LCD CS low.
 * Peripheral size is word for byte modes (the byte is zero-extended into DAT).  Modes: see lcd.h.
 * Only modes 0..3 are used; any other value leaves the data-size fields uninitialised (stack garbage). */
void lcd_dma_tx(uint32_t src, uint32_t count, uint32_t mode)
{
    DMA_InitType d;
    DMA_DeInit(DMA_CH5);
    GPIO_ResetBits(LCD_PORT_CS, LCD_PIN_CS);
    d.PeriphAddr = (uint32_t)&SPI1->DAT;
    d.MemAddr = src;
    d.Direction = DMA_DIR_PERIPH_DST;
    d.BufSize = count;
    d.PeriphInc = DMA_PERIPH_INC_DISABLE;
    d.DMA_MemoryInc = DMA_MEM_INC_ENABLE;
    d.CircularMode = DMA_MODE_NORMAL;
    d.Mem2Mem = 0;
    d.Priority = DMA_PRIORITY_HIGH;
    if (mode == LCD_DMA_PREP) {
        d.PeriphDataSize = DMA_PERIPH_DATA_SIZE_WORD;
        d.MemDataSize = DMA_MemoryDataSize_Byte;
        DMA_Init(DMA_CH5, &d);
        DMA_RequestRemap(DMA_REMAP_SPI1_TX, DMA, DMA_CH5, ENABLE);
        return;
    }
    d.DMA_MemoryInc = 0;
    if (mode == LCD_DMA_BYTE) {
        d.PeriphDataSize = DMA_PERIPH_DATA_SIZE_WORD;
        d.MemDataSize = DMA_MemoryDataSize_Byte;
    } else if (mode == LCD_DMA_FILL16) {
        d.PeriphDataSize = DMA_PERIPH_DATA_SIZE_HALFWORD;
        d.MemDataSize = DMA_MemoryDataSize_HalfWord;
    } else if (mode == LCD_DMA_STREAM) {
        d.DMA_MemoryInc = DMA_MEM_INC_ENABLE;
        d.PeriphDataSize = DMA_PERIPH_DATA_SIZE_WORD;
        d.MemDataSize = DMA_MemoryDataSize_Byte;
    }
    DMA_Init(DMA_CH5, &d);
    DMA_RequestRemap(DMA_REMAP_SPI1_TX, DMA, DMA_CH5, ENABLE);
    SPI_I2S_EnableDma(SPI1, SPI_I2S_DMA_TX, ENABLE);
    DMA_EnableChannel(DMA_CH5, ENABLE);
}

/* 08002e94 lcd_ctl_pins_init(): GPIOA/GPIOB clocks; PB6 (RESET) + PB7 (D/C) push-pull outputs. */
void lcd_ctl_pins_init(void)
{
    GPIO_InitType g;
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOA | RCC_APB2_PERIPH_GPIOB, ENABLE);
    GPIO_InitStruct(&g);
    g.Pin = LCD_PIN_RST | LCD_PIN_DC;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(LCD_PORT_CTL, &g);
}

/* 08002ec0 lcd_spi_pins_init(): clocks GPIOA/B, SPI1+AFIO, DMA; PB3 SCK + PB5 MOSI as AF0 push-pull,
 * PA15 (CS) push-pull output. */
void lcd_spi_pins_init(void)
{
    GPIO_InitType g;
    GPIO_InitStruct(&g);
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOA | RCC_APB2_PERIPH_GPIOB, ENABLE);
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_SPI1 | RCC_APB2_PERIPH_AFIO, ENABLE);
    RCC_EnableAHBPeriphClk(RCC_AHB_PERIPH_DMA, ENABLE);
    g.Pin = LCD_PIN_SCK;
    g.GPIO_Mode = GPIO_MODE_AF_PP;
    g.GPIO_Alternate = 0;
    GPIO_InitPeripheral(LCD_PORT_CTL, &g);
    g.Pin = LCD_PIN_MOSI;
    GPIO_InitPeripheral(LCD_PORT_CTL, &g);
    g.Pin = LCD_PIN_CS;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(LCD_PORT_CS, &g);
}

/* 08002f24 lcd_spi_shutdown(): SPI1 off, de-initialised, clock off; PB3, PB5, PA15 to input (for sleep).
 * Stock quirk: the GPIO_InitType is never initialised, so .GPIO_Pull/.GPIO_Speed/.GPIO_Current/
 * .GPIO_Alternate are whatever lies on the stack.  To read the very same words, the naked wrapper
 * builds the stock frame (push {lr}; sub sp, #0x1c; struct at sp+4) and passes the struct to the body. */
static void lcd_spi_shutdown_body(GPIO_InitType *g) __attribute__((used, noinline));
void lcd_spi_shutdown(void) __attribute__((naked));
void lcd_spi_shutdown(void)
{
    __asm volatile(
        "push {lr}                     \n"
        "sub  sp, #0x1c                \n"
        "add  r0, sp, #4               \n"
        "bl   lcd_spi_shutdown_body    \n"
        "add  sp, #0x1c                \n"
        "pop  {pc}                     \n");
}
static void lcd_spi_shutdown_body(GPIO_InitType *g)
{
    SPI_Enable(SPI1, DISABLE);
    SPI_I2S_DeInit(SPI1);
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_SPI1, DISABLE);
    g->Pin = LCD_PIN_SCK;
    g->GPIO_Mode = GPIO_MODE_INPUT;
    /* Stock never writes GPIO_Pull / GPIO_Current here: they are stale stack words. On a real
     * sleep entry they are always 0x080010B5 (a return address) and 1, in all three images
     * (measured with tools/boottrace.py). GPIO_InitPeripheral ORs the Pull word into PUPD
     * unshifted, so stock really does set odd pull bits while asleep. Pinned to the stock values
     * because gcc callers leave different words there. */
    g->GPIO_Pull = 0x080010B5u;
    g->GPIO_Current = 1;
    GPIO_InitPeripheral(LCD_PORT_CTL, g);
    g->Pin = LCD_PIN_MOSI;
    GPIO_InitPeripheral(LCD_PORT_CTL, g);
    g->Pin = LCD_PIN_CS;
    GPIO_InitPeripheral(LCD_PORT_CS, g);
}

/* 08002f7c lcd_spi_init(): pins, SPI1 8-bit, SPI1 enable. */
void lcd_spi_init(void)
{
    lcd_spi_pins_init();
    lcd_ctl_pins_init();
    lcd_spi_config(0);
    SPI_Enable(SPI1, ENABLE);
}

/* 08002f9c lcd_spi_config(sixteen_bit): LCD CS high, then SPI1 = master, full duplex, CPOL 1 / CPHA 1 (mode 3),
 * software NSS, fPCLK/4 (12 MHz at 48 MHz), MSB first, 8-bit (arg 0) or 16-bit frames (arg != 0). */
void lcd_spi_config(uint32_t sixteen_bit)
{
    SPI_InitType s;
    GPIO_SetBits(LCD_PORT_CS, LCD_PIN_CS);
    if (sixteen_bit == 0) s.DataLen = SPI_DATA_SIZE_8BITS;
    else s.DataLen = SPI_DATA_SIZE_16BITS;
    s.DataDirection = SPI_DIR_DOUBLELINE_FULLDUPLEX;
    s.SpiMode = SPI_MODE_MASTER;
    s.CLKPOL = SPI_CLKPOL_HIGH;
    s.CLKPHA = SPI_CLKPHA_SECOND_EDGE;
    s.NSS = SPI_NSS_SOFT;
    s.BaudRatePres = SPI_BR_PRESCALER_4;
    s.FirstBit = SPI_FB_MSB;
    s.CRCPoly = 7;
    SPI_Init(SPI1, &s);
}

/* 08002ff8 lcd_write_bytes(src, n): D/C high, stream n bytes from memory to the panel by DMA, wait. */
void lcd_write_bytes(uint32_t src, uint32_t nbytes)
{
    GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_DC);
    lcd_dma_tx(src, (uint16_t)nbytes, LCD_DMA_STREAM);
    lcd_dma_wait();
}

/* 0800301c lcd_write_cmd(c) / 0800303c lcd_write_data(d): D/C low/high, one byte by DMA from the stack, wait.
 * CS is driven low by lcd_dma_tx and left low.  The byte must sit where ARMCC put it (entry SP - 8: the
 * pushed r0), because its address is written to DMA CH5 MADDR; the naked wrappers keep that frame. */
static void lcd_write_byte(uint32_t dc, uint32_t addr) __attribute__((used, noinline));
static void lcd_write_byte(uint32_t dc, uint32_t addr)
{
    if (dc) GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_DC);
    else GPIO_ResetBits(LCD_PORT_CTL, LCD_PIN_DC);
    lcd_dma_tx(addr, 1, LCD_DMA_BYTE);
    lcd_dma_wait();
}
void lcd_write_cmd(uint32_t cmd) __attribute__((naked));
void lcd_write_cmd(uint32_t cmd)
{
    __asm volatile(
        "push {r0, lr}           \n"
        "movs r0, #0             \n"
        "mov  r1, sp             \n"
        "bl   lcd_write_byte     \n"
        "pop  {r3, pc}           \n");
}
void lcd_write_data(uint32_t data) __attribute__((naked));
void lcd_write_data(uint32_t data)
{
    __asm volatile(
        "push {r0, lr}           \n"
        "movs r0, #1             \n"
        "mov  r1, sp             \n"
        "bl   lcd_write_byte     \n"
        "pop  {r3, pc}           \n");
}

/* 080040f4 xflash_dma_setup(buf, size, pingpong): DMA clock on, then
 *   pingpong == 1: CH4 = SPI2 TX, 512 bytes from the fixed dummy byte at 0x20000110 (no increment), and
 *                  CH3 = SPI2 RX, 512 bytes into 0x2000022C (increment); both high priority, remapped, not started.
 *   otherwise:     CH3 = SPI2 RX, size bytes into buf (only RX: caller clocks SPI2 itself). */
void xflash_dma_setup(uint32_t buf, uint32_t size, uint32_t pingpong)
{
    DMA_InitType d;
    RCC_EnableAHBPeriphClk(RCC_AHB_PERIPH_DMA, ENABLE);
    if (pingpong == 1) {
        DMA_DeInit(DMA_CH3);
        DMA_DeInit(DMA_CH4);
        d.PeriphAddr = (uint32_t)&SPI2->DAT;
        d.MemAddr = XFLASH_DUMMY_TX;
        d.Direction = DMA_DIR_PERIPH_DST;
        d.BufSize = XFLASH_CHUNK;
        d.PeriphInc = 0;
        d.DMA_MemoryInc = 0;
        d.PeriphDataSize = 0;
        d.MemDataSize = 0;
        d.CircularMode = 0;
        d.Mem2Mem = 0;
        d.Priority = pingpong << 13;            /* DMA_PRIORITY_HIGH */
        DMA_Init(DMA_CH4, &d);
        DMA_RequestRemap(DMA_REMAP_SPI2_TX, DMA, DMA_CH4, ENABLE);
        d.PeriphAddr = (uint32_t)&SPI2->DAT;
        d.MemAddr = XFLASH_BUF;
        d.Direction = 0;                        /* periph -> memory */
        d.DMA_MemoryInc = DMA_MEM_INC_ENABLE;
        d.BufSize = XFLASH_CHUNK;
        d.CircularMode = 0;
        DMA_Init(DMA_CH3, &d);
        DMA_RequestRemap(DMA_REMAP_SPI2_RX, DMA, DMA_CH3, ENABLE);
    } else {
        DMA_DeInit(DMA_CH3);
        d.PeriphAddr = (uint32_t)&SPI2->DAT;
        d.Direction = 0;
        d.BufSize = size;
        d.PeriphInc = 0;
        d.MemAddr = buf;
        d.DMA_MemoryInc = DMA_MEM_INC_ENABLE;
        d.PeriphDataSize = 0;
        d.MemDataSize = 0;
        d.CircularMode = 0;
        d.Priority = DMA_PRIORITY_HIGH;
        d.Mem2Mem = 0;
        DMA_Init(DMA_CH3, &d);
        DMA_RequestRemap(DMA_REMAP_SPI2_RX, DMA, DMA_CH3, ENABLE);
    }
}

/* 080054e0 lcd_wait_idle(): short delay, then wait (max 20 x delay_loop(10)) for SPI1 not busy. Returns 0xFF. */
uint32_t lcd_wait_idle(void)
{
    uint32_t i = 0;
    delay_short(2);
    while (lcd_spi_busy()) {
        if (++i >= 20)
            break;
        delay_short(10);
    }
    __asm volatile("nop");
    return 0xFF;
}

/* 0800550c lcd_dma_wait(): wait for DMA CH5 transfer complete (50 ms watchdog), then for SPI1 TXE. */
void lcd_dma_wait(void)
{
    g_busy_timeout_ms = 0;
    __asm volatile("nop");
    while (!DMA_GetFlagStatus(DMA_FLAG_TC5, DMA))
        ;
    __asm volatile("nop");
    while (lcd_spi_tx_pending())
        ;
}

/* 08005f4c lcd_draw_xflash(x, y, w, h, addr): draw a w x h image at external-flash byte address addr. */
void lcd_draw_xflash(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t addr)
{
    lcd_sprite_t s;
    s.addr = addr;
    s.w = (uint16_t)w;
    s.h = (uint16_t)h;
    lcd_blit_xflash(x, y, s.w, s.h, &s);
}

/* 08005f78 lcd_draw_bitmap(x, y, w, h, bitmap): draw a w x h RGB565 (big-endian) bitmap from MCU memory. */
void lcd_draw_bitmap(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void *bitmap)
{
    GPIO_ResetBits(LCD_PORT_CS, LCD_PIN_CS);
    lcd_set_window(x, y, w, h);
    lcd_write_bytes((uint32_t)bitmap, w * h * 2);
    GPIO_SetBits(LCD_PORT_CS, LCD_PIN_CS);
}

/* 08005fb4 lcd_draw_internal_icon(): the one bitmap kept in MCU flash (ui_version_bitmap, 60x32 in a/g1, 70x32 in w),
 * drawn at x = 10 (w: 5), y = 64. */
void lcd_draw_version_bitmap(void)
{
#if defined(VARIANT_W)
    lcd_draw_bitmap(5, 0x40, 0x46, 0x20, ui_version_bitmap);
#else
    lcd_draw_bitmap(10, 0x40, 0x3C, 0x20, ui_version_bitmap);
#endif
}
