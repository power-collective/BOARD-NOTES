/* REPLACES: fnm1_08001938 DMA_Channel3_4_IRQHandler lcd_blit_xflash fnm1_08001dfa fnm1_08001ff0 fnm1_08002018 fnm1_0800204c lcd_spi_busy lcd_spi_tx_pending fnm1_08002f8c lcd_fill_rect lcd_dma_tx fnm1_0800324c lcd_ctl_pins_init lcd_spi_pins_init lcd_spi_shutdown lcd_spi_init lcd_spi_config lcd_write_bytes fnm1_080034ac fnm1_080034cc xflash_dma_setup fnm1_08004df4 fnm1_08005b2c lcd_dma_wait lcd_draw_xflash fnm1_080065c4 fnm1_08006600 fnm1_0800663c fnm1_080066c8 fnm1_080067c4 fnm1_08007010 fnm1_08007900 */
/*
 * lcd.c -- display path of the XD0011_NTMB (N32G031) firmware, module #1 image (xd0011_flash.bin).
 *
 *   128x160 RGB565 TFT on SPI1 (PB3 SCK, PB5 MOSI, PA15 CS, PB7 D/C, PB6 RESET), write-only, mode 3, fPCLK/4.
 *   The controller is a NewVision NV3023 (init table in fnm1_080024d8, sys_a module: FF A5 bank, 3A 65, gamma
 *   70..7F / A0..AF, FF 00) with three per-batch variants picked by ram_0f6; see tools/notes_lcd.md.
 *   No column/row offset: the window is sent as given (XD0007 added 24 for its 80-column glass).
 *   Every SPI1 byte goes out by DMA CH5 (remap SPI1_TX); the CPU only waits for TC5 and then TXE.
 *   Images live in the 4 MB SPI NOR on SPI2 (CS PA8): lcd_blit_xflash reads them with command 0x03 and
 *   streams them through a 2 x 512-byte ping-pong buffer at 0x20000D7A: DMA CH3 (SPI2_RX, CH4 clocking dummy
 *   bytes on SPI2_TX) fills one half while CH5 sends the other half to the panel.
 *
 * All waits on DMA/SPI flags go through the vendor-modified DMA_GetFlagStatus (fnm1_08001d40) /
 * SPI_I2S_GetStatus (fnm1_080049a4), which reset the MCU when the ms counter g_busy_timeout_ms (0x2000005C,
 * cleared before each wait) exceeds 80.
 *
 * The functions keep their stock symbol names (fnm1_xxxxxxxx where unnamed); lcd.h maps readable names onto them.
 */
#include "n32g031.h"
#include "fw_ram.h"
#include "lcd.h"
#include "spiflash.h"
#include "stale.h"

/* MicroLIB's divider in the stock image: quotient r0, remainder r1 */
extern uint64_t fw_uidivmod(uint32_t n, uint32_t d) __asm__("__aeabi_uidivmod");

#define ram_026  FW_U8 (0x20000026)   /* animation frame index 0..0x35 */
#define ram_027  FW_U8 (0x20000027)   /* animation call divider (draw every 5th call) */
#define g_flags1b FW_U8(0x2000001B)
#define g_flags1c FW_U8(0x2000001C)
#define g_flags1d FW_U8(0x2000001D)
#define g_screen  FW_U8 (0x20000006)  /* UI screen number */
#define g_mode140 FW_U8 (0x20000140)  /* PC15 switch state / mode icon index (0/1) */
#define g_dc_idx  FW_U8 (0x200000DC)  /* icon index of table 0x08007DA0 (0/1) */
#define g_event   FW_U8 (0x200000DE)  /* key/event code consumed by ui_event_task */
#define g_ms11a   FW_U16(0x2000011A)  /* ram_110 + 0x0A: idle/screen-on ms counter */
#define g_cnt114  FW_U16(0x20000114)  /* ram_110 + 0x04 */
#define g_dev110  FW_U8 (0x20000110)  /* ram_110 + 0: index for fnm1_080020ac */

#define ANIM_BASE  0x124710u          /* 54 full-screen 128x160 frames, 0xA000 bytes each */
#define ANIM_STEP  0xA000u

/* 08001938 lcd_set_window(x, y, w, h): CASET x .. x+w-1, RASET y .. y+h-1, then RAMWR (0x2C).
 * Only the low byte of each coordinate is sent (high bytes always 0). No offset. Leaves D/C high, CS low. */
void fnm1_08001938(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint16_t xs = (uint16_t)x, ys = (uint16_t)y;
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

/* 08001998 DMA_Channel3_4_IRQHandler: clears TC3 if pending (the blit polls; no DMA interrupt is enabled). */
void DMA_Channel3_4_IRQHandler(void)
{
    if (DMA_GetIntStatus(DMA_FLAG_TC3, DMA))
        DMA_ClrIntPendingBit_(DMA_FLAG_TC3, DMA);
}

/* 08001a78 lcd_blit_xflash(x, y, w, h, spr): draw an image stored in the external SPI NOR.
 *   Byte count = spr->w * spr->h * 2 (the window comes from w/h).  Flash CS (PA8) low, READ 0x03 + 24-bit
 *   address (MSB first, by CPU), LCD CS low, window, then DMA ping-pong in 512-byte chunks:
 *     CH4 clocks dummy bytes out of SPI2, CH3 receives them into half g_xflash_half of XFLASH_BUF;
 *     on TC3 the half goes to CH5 -> SPI1 while CH3/CH4 refill the other half; wait TC5; repeat.
 *   Ends with flash CS high (flash_dma_read_end), LCD CS high and g_xflash_blit_done = 1. */
void lcd_blit_xflash(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const lcd_sprite_t *spr)
{
    g_xflash_total = (uint32_t)spr->w * spr->h * 2;
    g_xflash_done = 0;
    g_xflash_blit_done = 0;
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
    while (SPI_I2S_GetStatus_(SPI2, SPI_I2S_BUSY_FLAG) == SET)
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
    DMA_ClearFlag_(DMA_FLAG_TC3, DMA);
    DMA_EnableChannel(DMA_CH3, ENABLE);
    DMA_EnableChannel(DMA_CH4, ENABLE);
    GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_DC);

    for (;;) {
        g_busy_timeout_ms = 0;
        while (!DMA_GetFlagStatus_(DMA_FLAG_TC3, DMA))      /* chunk read from flash */
            __asm volatile("nop");
        DMA_EnableChannel(DMA_CH5, DISABLE);
        DMA_CH5->MADDR = (g_xflash_half << 9) + XFLASH_BUF;
        DMA_CH5->TXNUM = g_xflash_chunk;
        DMA_ClearFlag_(DMA_FLAG_TC5, DMA);
        DMA_EnableChannel(DMA_CH5, ENABLE);                /* ... and out to the panel */
        g_xflash_done = g_xflash_done + g_xflash_chunk;
        if (g_xflash_done >= g_xflash_total)
            break;
        if (g_xflash_total - g_xflash_done > XFLASH_CHUNK) g_xflash_chunk = XFLASH_CHUNK;
        else g_xflash_chunk = g_xflash_total - g_xflash_done;
        g_xflash_half = g_xflash_half ^ 1;                 /* other half */
        DMA_EnableChannel(DMA_CH3, DISABLE);
        DMA_EnableChannel(DMA_CH4, DISABLE);
        DMA_CH3->MADDR = (g_xflash_half << 9) + XFLASH_BUF;
        DMA_CH3->TXNUM = g_xflash_chunk;
        DMA_CH4->TXNUM = g_xflash_chunk;
        DMA_ClearFlag_(DMA_FLAG_TC3, DMA);
        DMA_EnableChannel(DMA_CH3, ENABLE);
        DMA_EnableChannel(DMA_CH4, ENABLE);
        g_busy_timeout_ms = 0;
        while (!DMA_GetFlagStatus_(DMA_FLAG_TC5, DMA))      /* previous half sent */
            __asm volatile("nop");
    }
    __asm volatile("nop");
    g_busy_timeout_ms = 0;
    while (!DMA_GetFlagStatus_(DMA_FLAG_TC5, DMA))
        __asm volatile("nop");
    g_busy_timeout_ms = 0;
    while (!DMA_GetFlagStatus_(DMA_FLAG_TC3, DMA))
        __asm volatile("nop");
    flash_dma_read_end();
    GPIO_SetBits(LCD_PORT_CS, LCD_PIN_CS);
    g_xflash_blit_done = 1;
}

/* 08001dfa delay_short(n): busy loop, n iterations of 3 instructions (kept in asm so the timing is the same). */
void fnm1_08001dfa(uint32_t n)
{
    __asm volatile(
        "   b 2f          \n"
        "1: sub %0, #1     \n"
        "2: cmp %0, #0    \n"
        "   bne 1b        \n"
        : "+l"(n) : : "cc");
}

/* 08001ff0 lcd_draw_level_icon(level): sprite Lm1_08007d68[level] (40x38) at (0x54, 0x2D). */
void fnm1_08001ff0(uint32_t level)
{
    const lcd_sprite_t *s = &Lm1_08007d68[level];
    lcd_draw_xflash(0x54, 0x2D, s->w, s->h, s->addr);
}

/* 08002018 lcd_draw_dc_icon(): sprite Lm1_08007da0[ram_0dc] (43x36) at (4, 0x79). */
void fnm1_08002018(void)
{
    const lcd_sprite_t *s = &Lm1_08007da0[g_dc_idx];
    lcd_draw_xflash(4, 0x79, s->w, s->h, s->addr);
}

/* 0800204c lcd_draw_mode_icons(): by ram_140 (PC15 switch): Lm1_08007db0[i] (75x80) at (4, 3) and
 * Lm1_08007dc0[i] (72x36) at (0x34, 0x79). */
void fnm1_0800204c(void)
{
    uint32_t i = g_mode140;
    lcd_draw_xflash(4, 3, Lm1_08007db0[i].w, Lm1_08007db0[i].h, Lm1_08007db0[i].addr);
    i = g_mode140;
    lcd_draw_xflash(0x34, 0x79, Lm1_08007dc0[i].w, Lm1_08007dc0[i].h, Lm1_08007dc0[i].addr);
}

/* 08002eac lcd_spi_busy(): 1 while SPI1 STS.BUSY is set. */
uint32_t lcd_spi_busy(void)
{
    return (SPI1->STS & SPI_I2S_BUSY_FLAG) == SPI_I2S_BUSY_FLAG ? 1 : 0;
}

/* 08002ec4 lcd_spi_tx_pending(): 1 while SPI1 STS.TE (TX buffer empty) is clear. */
uint32_t lcd_spi_tx_pending(void)
{
    return (SPI1->STS & SPI_I2S_TE_FLAG) == SPI_I2S_TE_FLAG ? 0 : 1;
}

/* 08002f8c lcd_draw_home(): full home screen: icon of table 0x08007D30[ram_110] (fnm1_080020ac), juice level
 * icon, mode icons, D/C icon, 120x32 strip from 0x1E4B0 at (4, 0x56) (both branches of the ram_140 test
 * draw the same image), then animation counters ram_026 = 1, ram_027 = 0. */
void fnm1_08002f8c(void)
{
    uint8_t lvl;
    fnm1_080020ac(g_dev110);
    lvl = fnm1_08001664();
    lcd_draw_level_icon(lvl);
    lcd_draw_mode_icons();
    lcd_draw_dc_icon();
    if (g_mode140 == 0)
        lcd_draw_xflash(4, 0x56, 0x78, 0x20, 0x1E4B0);
    else
        lcd_draw_xflash(4, 0x56, 0x78, 0x20, 0x1E4B0);
    ram_026 = 1;
    ram_027 = 0;
}

/* 08003074 lcd_fill_rect(x, y, w, h, color): solid RGB565 fill by DMA with SPI1 in 16-bit mode.
 * The colour is put at 0x20000084 as {lo, hi, lo, hi}; CH5 repeats that halfword without incrementing.
 * Stock bug (as XD0007): the DMA count is w*h*2 halfwords, so every pixel is written twice (the panel wraps
 * inside the window). Counts > 0xFFFF are split. */
void lcd_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    uint8_t i = 0;
    uint32_t total;
    uint32_t c;

    lcd_wait_idle();
    c = color;
    g_fill_color = (uint8_t)c;
    FW_U8(0x20000085) = (uint8_t)(c >> 8);
    FW_U8(0x20000086) = (uint8_t)c;
    FW_U8(0x20000087) = (uint8_t)(c >> 8);
    g_fill_src = LCD_FILL_COLOR;
    total = w * h * 2;
    g_fill_nchunks = (uint32_t)fw_uidivmod(total, 0xFFFF);
    GPIO_ResetBits(LCD_PORT_CS, LCD_PIN_CS);
    lcd_set_window(x, y, w, h);
    GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_DC);
    lcd_spi_config(1);
    if (g_fill_nchunks != 0) {
        g_fill_chunk = 0xFFFF;
        g_fill_rest = (uint32_t)(fw_uidivmod(total, g_fill_chunk) >> 32);
        __asm volatile("nop");
        for (; i < g_fill_nchunks; i = (uint8_t)(i + 1)) {
            uint16_t n = FW_U16(0x20000078);
            lcd_dma_tx(g_fill_src, n, LCD_DMA_FILL16);
            lcd_dma_wait();
        }
        if (g_fill_nchunks != 0) {
            uint16_t n = FW_U16(0x2000007C);
            lcd_dma_tx(g_fill_src, n, LCD_DMA_FILL16);
        }
    } else {
        lcd_dma_tx(g_fill_src, (uint16_t)total, LCD_DMA_FILL16);
    }
    lcd_dma_wait();
    GPIO_SetBits(LCD_PORT_CS, LCD_PIN_CS);
    lcd_spi_config(0);
}

/* 08003180 lcd_dma_tx(src, count, mode): (re)configure DMA CH5 for SPI1 TX (PADDR = SPI1 DAT, mem -> periph,
 * high priority, normal mode, remap SPI1_TX) and, except in mode 2, start it.  Also drives LCD CS low.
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

/* 0800324c lcd_hw_reset(): boot-time panel reset. AFIO/GPIOA/GPIOB clocks; PB3, PB5, PA15, PB7 driven low and
 * PB6 high as plain push-pull outputs (speed field 0), then RESET (PB6) high 10 ms, low 100 ms, high, 120 ms.
 * lcd_spi_init later turns PB3/PB5 into SPI1 AF0. Called once from the boot path fnm1_08006ca0. */
void fnm1_0800324c(void)
{
    GPIO_InitType g;
    GPIO_InitStruct(&g);
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_AFIO | RCC_APB2_PERIPH_GPIOA | RCC_APB2_PERIPH_GPIOB, ENABLE);
    GPIO_ResetBits(LCD_PORT_CTL, LCD_PIN_SCK);
    g.Pin = LCD_PIN_SCK;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(LCD_PORT_CTL, &g);
    GPIO_ResetBits(LCD_PORT_CTL, LCD_PIN_MOSI);
    g.Pin = LCD_PIN_MOSI;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(LCD_PORT_CTL, &g);
    GPIO_ResetBits(LCD_PORT_CS, LCD_PIN_CS);
    g.Pin = LCD_PIN_CS;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(LCD_PORT_CS, &g);
    GPIO_ResetBits(LCD_PORT_CTL, LCD_PIN_DC);
    g.Pin = LCD_PIN_DC;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(LCD_PORT_CTL, &g);
    GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_RST);
    g.Pin = LCD_PIN_RST;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(LCD_PORT_CTL, &g);
    GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_RST);
    wait_ms(10);
    GPIO_ResetBits(LCD_PORT_CTL, LCD_PIN_RST);
    wait_ms(100);
    GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_RST);
    wait_ms(120);
}

/* 08003324 lcd_ctl_pins_init(): GPIOA/GPIOB clocks; PB6 (RESET) + PB7 (D/C) push-pull outputs. */
void lcd_ctl_pins_init(void)
{
    GPIO_InitType g;
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOA | RCC_APB2_PERIPH_GPIOB, ENABLE);
    GPIO_InitStruct(&g);
    g.Pin = LCD_PIN_RST | LCD_PIN_DC;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(LCD_PORT_CTL, &g);
}

/* 08003350 lcd_spi_pins_init(): clocks GPIOA/B, SPI1+AFIO, DMA; PB3 SCK + PB5 MOSI as AF0 push-pull,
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

/* 080033b4 lcd_spi_shutdown(): SPI1 off, de-initialised, clock off; PB3, PB5, PA15 to input (for sleep).
 * Stock quirk: only .Pin and .GPIO_Mode of the GPIO_InitType are written; .GPIO_Pull/.Speed/.Current are
 * stale stack: on a real sleep entry the words of the last lcd_draw_xflash frame (Pull = h << 16 | w,
 * Speed = flash address, Current = x), recorded in g_xflash_last (include/stale.h; measured with
 * tools/boottrace.py). Alternate is not read (input mode). */
void lcd_spi_shutdown(void)
{
    GPIO_InitType g;
    SPI_Enable(SPI1, DISABLE);
    SPI_I2S_DeInit(SPI1);
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_SPI1, DISABLE);
    g.GPIO_Pull = g_xflash_last.wh;        /* pinned real-boot value (stale in stock) */
    g.GPIO_Speed = g_xflash_last.addr;     /* pinned real-boot value (stale in stock) */
    g.GPIO_Current = g_xflash_last.x;      /* pinned real-boot value (stale in stock) */
    g.GPIO_Alternate = 0;                  /* not read */
    g.Pin = LCD_PIN_SCK;
    g.GPIO_Mode = GPIO_MODE_INPUT;
    GPIO_InitPeripheral(LCD_PORT_CTL, &g);
    g.Pin = LCD_PIN_MOSI;
    GPIO_InitPeripheral(LCD_PORT_CTL, &g);
    g.Pin = LCD_PIN_CS;
    GPIO_InitPeripheral(LCD_PORT_CS, &g);
}

/* 0800340c lcd_spi_init(): pins, SPI1 8-bit, SPI1 enable. */
void lcd_spi_init(void)
{
    lcd_spi_pins_init();
    lcd_ctl_pins_init();
    lcd_spi_config(0);
    SPI_Enable(SPI1, ENABLE);
}

/* 0800342c lcd_spi_config(sixteen_bit): LCD CS high, then SPI1 = master, full duplex, CPOL 1 / CPHA 1 (mode 3),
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

/* 08003488 lcd_write_bytes(src, n): D/C high, stream n bytes from memory to the panel by DMA, wait. */
void lcd_write_bytes(uint32_t src, uint32_t nbytes)
{
    GPIO_SetBits(LCD_PORT_CTL, LCD_PIN_DC);
    lcd_dma_tx(src, (uint16_t)nbytes, LCD_DMA_STREAM);
    lcd_dma_wait();
}

/* 080034ac lcd_write_cmd(c) / 080034cc lcd_write_data(d): D/C low/high, one byte by DMA from the stack, wait.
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
void fnm1_080034ac(uint32_t cmd) __attribute__((naked));
void fnm1_080034ac(uint32_t cmd)
{
    __asm volatile(
        "push {r0, lr}           \n"
        "movs r0, #0             \n"
        "mov  r1, sp             \n"
        "bl   lcd_write_byte     \n"
        "pop  {r3, pc}           \n");
}
void fnm1_080034cc(uint32_t data) __attribute__((naked));
void fnm1_080034cc(uint32_t data)
{
    __asm volatile(
        "push {r0, lr}           \n"
        "movs r0, #1             \n"
        "mov  r1, sp             \n"
        "bl   lcd_write_byte     \n"
        "pop  {r3, pc}           \n");
}

/* 08004800 xflash_dma_setup(buf, size, pingpong): DMA clock on, then
 *   pingpong == 1: CH4 = SPI2 TX, 512 bytes from the fixed dummy byte at 0x200000C8 (no increment), and
 *                  CH3 = SPI2 RX, 512 bytes into XFLASH_BUF (increment); both high priority, remapped, not started.
 *   otherwise:     CH3 = SPI2 RX, size bytes into buf (only RX: the caller clocks SPI2 itself; used by
 *                  fnm1_0800506c). */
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

/* 08004df4 lcd_anim_step_flag(): every 5th call (ram_027 > 4) draw the next full-screen animation frame
 * 0x124710 + n*0xA000 (128x160, n = ram_026 = 0..0x35, wraps to 0 after 0x35 and repeats frame 0 once),
 * then set ram_01b bit 1 (frame shown). Caller: fnm1_08007770 (fire screen). */
void fnm1_08004df4(void)
{
    if (ram_027 > 4) {
        ram_027 = 0;
        if (ram_026 > 0x35) {
            ram_026 = 0;
            lcd_draw_xflash(0, 0, 0x80, 0xA0, ram_026 * ANIM_STEP + ANIM_BASE);
        } else {
            lcd_draw_xflash(0, 0, 0x80, 0xA0, ram_026 * ANIM_STEP + ANIM_BASE);
            ram_026 = ram_026 + 1;
        }
        if (((g_flags1b >> 1) & 1) == 0)
            g_flags1b = (uint8_t)((g_flags1b & ~2) + 2);
    }
}

/* 08005b2c lcd_wait_idle(): short delay, then wait (max 20 x delay_short(10)) for SPI1 not busy. Returns 0xFF. */
uint32_t fnm1_08005b2c(void)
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

/* 08005b58 lcd_dma_wait(): wait for DMA CH5 transfer complete (bus watchdog), then for SPI1 TXE. */
void lcd_dma_wait(void)
{
    g_busy_timeout_ms = 0;
    __asm volatile("nop");
    while (!DMA_GetFlagStatus_(DMA_FLAG_TC5, DMA))
        ;
    __asm volatile("nop");
    while (lcd_spi_tx_pending())
        ;
}

/* 08006598 lcd_draw_xflash(x, y, w, h, addr): draw a w x h image at SPI NOR byte address addr. */
void lcd_draw_xflash(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t addr)
{
    lcd_sprite_t s;
    s.addr = addr;
    s.w = (uint16_t)w;
    s.h = (uint16_t)h;
    /* stock leaves x, w/h and addr in its frame, which the sleep-entry pin parks read as stale
     * GPIO fields: record them (C-only RAM, see include/stale.h). Copied from s (wh = h << 16 | w,
     * addr) so gcc keeps the no-record frame (push {r4,r5,lr}): the DMA CMAR stack addresses of
     * lcd_draw_xflash's callers then stay as before. */
    __builtin_memcpy((void *)&g_xflash_last.wh, &s, 8);
    g_xflash_last.x = x;
    lcd_blit_xflash(x, y, s.w, s.h, &s);
}

/* 080065c4 lcd_draw_bitmap(x, y, w, h, bitmap): draw a w x h RGB565 (big-endian) bitmap from MCU memory. */
void fnm1_080065c4(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void *bitmap)
{
    GPIO_ResetBits(LCD_PORT_CS, LCD_PIN_CS);
    lcd_set_window(x, y, w, h);
    lcd_write_bytes((uint32_t)bitmap, w * h * 2);
    GPIO_SetBits(LCD_PORT_CS, LCD_PIN_CS);
}

/* 08006600 lcd_draw_bitmap_b: byte-identical copy of lcd_draw_bitmap, called from fnm1_08001e04. */
void fnm1_08006600(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void *bitmap)
{
    GPIO_ResetBits(LCD_PORT_CS, LCD_PIN_CS);
    lcd_set_window(x, y, w, h);
    lcd_write_bytes((uint32_t)bitmap, w * h * 2);
    GPIO_SetBits(LCD_PORT_CS, LCD_PIN_CS);
}

/* 0800663c lcd_draw_version_bitmap(): the 60x32 bitmap Lm1_08007fd4 in MCU flash at (0x22, 0x40). */
void fnm1_0800663c(void)
{
    lcd_draw_bitmap(0x22, 0x40, 0x3C, 0x20, Lm1_08007fd4);
}

/* 080066c8 lcd_anim_step(): as lcd_anim_step_flag without the ram_01b flag. Caller: fnm1_08006738. */
void fnm1_080066c8(void)
{
    if (ram_027 > 4) {
        ram_027 = 0;
        if (ram_026 > 0x35) {
            ram_026 = 0;
            lcd_draw_xflash(0, 0, 0x80, 0xA0, ram_026 * ANIM_STEP + ANIM_BASE);
        } else {
            lcd_draw_xflash(0, 0, 0x80, 0xA0, ram_026 * ANIM_STEP + ANIM_BASE);
            ram_026 = ram_026 + 1;
        }
    }
}

/* 080067c4 pc14_debounce(): PC14 (active low). Counters at 0x200000E6 (low) / 0x200000E8 (high), capped
 * at 60000. Low for > 5 calls with state 0x200000E4 == 0: state = 1, high count = 0, ram_11a = 0x1EF.
 * High for > 2 calls: both counts 0, state 1..3 -> 0. Caller: ui_event_task. */
#define pc14_state FW_U8 (0x200000E4)
#define pc14_low   FW_U16(0x200000E6)
#define pc14_high  FW_U16(0x200000E8)
void fnm1_080067c4(void)
{
    if ((GPIOC->PID & GPIO_PIN_14) == 0) {
        if (pc14_low < 60000) pc14_low = (uint16_t)(pc14_low + 1);
        if (pc14_low > 5 && pc14_state == 0) {
            pc14_state = 1;
            pc14_high = 0;
            g_ms11a = 0x1EF;
        }
    } else {
        if (pc14_high < 60000) pc14_high = (uint16_t)(pc14_high + 1);
        if (pc14_high > 2) {
            pc14_high = 0;
            pc14_low = 0;
            if (pc14_state == 1 || pc14_state == 2 || pc14_state == 3)
                pc14_state = 0;
        }
    }
}

/* 08007010 pc15_debounce(): PC15 (active low), same filter with state 0x200000EA and counters 0xEC/0xEE.
 * Press: state = 1, ram_140 = 0, redraw the mode icons. Release (state 1..3): state = 0, ram_140 = 1, redraw. */
#define pc15_state FW_U8 (0x200000EA)
#define pc15_low   FW_U16(0x200000EC)
#define pc15_high  FW_U16(0x200000EE)
void fnm1_08007010(void)
{
    if ((GPIOC->PID & GPIO_PIN_15) == 0) {
        if (pc15_low < 60000) pc15_low = (uint16_t)(pc15_low + 1);
        if (pc15_low > 5 && pc15_state == 0) {
            pc15_state = 1;
            pc15_high = 0;
            g_mode140 = 0;
            lcd_draw_mode_icons();
        }
    } else {
        if (pc15_high < 60000) pc15_high = (uint16_t)(pc15_high + 1);
        if (pc15_high > 2) {
            pc15_high = 0;
            pc15_low = 0;
            if (pc15_state == 1 || pc15_state == 2 || pc15_state == 3) {
                pc15_state = 0;
                g_mode140 = 1;
                lcd_draw_mode_icons();
            }
        }
    }
}

/* 08007900 ui_event_task(): runs when ram_01c bit 3 is set (clears it), dispatches the event code ram_0de:
 *   2: ram_11a = 0; once (ram_01c bit 7): on screen 0 toggle ram_140 and redraw the mode icons (once, bit 2);
 *      on screen 14 toggle ram_140, clear to black, reset counters, screen 0, redraw home (once, bit 2);
 *      then on screen 0, or screen 4 with PB1 (CHRG) low: fnm1_08003e74 (screen on), ram_11a = 0.
 *   3: once (ram_01d bit 0): on screen 0 with ram_01b bit 6 clear: toggle ram_0dc, screen 13, ui_enter_screen.
 *   4: once (ram_01d bit 2): screen 12, ui_enter_screen.
 *   1: on screen 0, or screen 4 with PB1 low: fnm1_08003e74, ram_11a = 0.
 * then polls the PC15 and PC14 debouncers. */
void fnm1_08007900(void)
{
    if (((g_flags1c >> 3) & 1) == 0)
        return;
    g_flags1c = (uint8_t)(g_flags1c & ~8);
    if (g_event == 2) {
        g_ms11a = 0;
        if ((g_flags1c >> 7) == 0) {
            g_flags1c = (uint8_t)((g_flags1c & ~0x80) + 0x80);
            if (g_screen == 0) {
                if (((g_flags1c >> 2) & 1) == 0) {
                    g_flags1c = (uint8_t)((g_flags1c & ~4) + 4);
                    if (g_mode140 == 0) g_mode140 = 1;
                    else g_mode140 = 0;
                    lcd_draw_mode_icons();
                }
            } else if (g_screen == 14) {
                if (((g_flags1c >> 2) & 1) == 0) {
                    g_flags1c = (uint8_t)((g_flags1c & ~4) + 4);
                    if (g_mode140 == 0) g_mode140 = 1;
                    else g_mode140 = 0;
                    lcd_fill_rect(0, 0, 0x80, 0xA0, 0);
                    g_ms11a = 0;
                    g_cnt114 = 0;
                    g_screen = 0;
                    fnm1_08005148();
                    lcd_draw_home();
                }
            }
        }
        if (g_screen == 0 || (g_screen == 4 && (GPIOB->PID & GPIO_PIN_1) == 0)) {
            fnm1_08003e74();
            g_ms11a = 0;
        }
    } else if (g_event == 3) {
        if ((g_flags1d & 1) == 0) {
            g_flags1d = (uint8_t)(((g_flags1d >> 1) << 1) + 1);
            if (g_screen == 0 && ((g_flags1b >> 6) & 1) == 0) {
                if (g_dc_idx == 1) g_dc_idx = 0;
                else g_dc_idx = 1;
                g_screen = 13;
                ui_enter_screen();
            }
        }
    } else if (g_event == 4) {
        if (((g_flags1d >> 2) & 1) == 0) {
            g_flags1d = (uint8_t)((g_flags1d & ~4) + 4);
            g_screen = 12;
            ui_enter_screen();
        }
    } else if (g_event == 1) {
        if (g_screen == 0 || (g_screen == 4 && (GPIOB->PID & GPIO_PIN_1) == 0)) {
            fnm1_08003e74();
            g_ms11a = 0;
        }
    }
    pc15_debounce();
    pc14_debounce();
}
