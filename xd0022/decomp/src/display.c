/* REPLACES: cfg_blank_check cfg_erase_page cfg_program cfg_verify fn_08000f70 fn_080013e0 fn_0800146c fn_080014b0 fn_0800167c fn_08001960 DMA1_Channel2_3_IRQHandler fn_08001bf4 fn_08001c14 fn_08002090 fn_080024f0 fn_08002854 fn_08002fbc fn_08003074 gpio_clr gpio_set fn_080054c4 fn_0800636c fn_0800638c fn_08006428 fn_080065dc nor_read fn_08006914 spi_init_variant_ fn_080069c4 fn_08006a10 fn_08006ad0 fn_080072e4 fn_080075a8 fn_08007648 fn_0800791c fn_08007ab0 fn_08007b8c fn_08007bec fn_08007ff0 fn_08008244 fn_080085c4 fn_08008798 fn_080088d4 delay_unit fn_0800907c fn_080090a0 fn_08009ad4 blit_rect fn_08009cc8 fn_08009d38 fn_08009dc8 fn_0800a4cc fn_0800a4e0 fn_0800aacc fn_0800ad18 fn_0800ad2c fn_0800ad58 */

/*
 * display.c -- the TFT / asset-NOR drawing path of the XD0022 board, plus the helpers the
 * peripheral split put next to it (backlight on TIM14, config-record write, panel ID read).
 *
 * Panel: 80x160 RGB565 TFT on SPI1 (SCK PB3, MOSI PA12, both AF0), CS = PA15, D/C = PB5
 * (low = command), RESET = PB4. Three controller variants are supported (g_panel_type, chosen
 * at boot from the 3-byte ID that fn_0800aacc bit-bangs out of the panel): 0 and 1 are
 * NV3023-class (vendor page unlocked by FF A5), 2 is an ST7735S. Window offsets: type 0
 * x+26 / y+1, types 1/2 x+24 / y+0.
 *
 * Pixels: blit_rect(x, y, w, h, nor_addr) sets the window (fn_08001960), asserts CS + D/C=data,
 * then nor_read(&SPI1->DR, nor_addr, w*h*2): READ (0x03) + 24-bit address sent by
 * HAL_SPI_Transmit on SPI2 (PB8 = NOR CS), SPI2 re-initialised RX-only, then
 * HAL_SPI_Receive_DMA: DMA1 channel 2 (SPI2_RX, no memory increment) writes every NOR byte
 * straight into SPI1->DR. No SRAM buffer.  Solid fills (fn_080013e0) and the one image kept
 * in MCU flash (fn_08009cc8) go SPI1 TX by DMA1 channel 3 (HAL_SPI_Transmit_DMA).
 *
 * NOTE gpio_clr / gpio_set are misnamed in names.txt: gpio_clr writes BRR
 * (drives the pin LOW), gpio_set writes BSRR (drives it HIGH). The macros PIN_LO/PIN_HI
 * below say what really happens.
 *
 * Stack addresses leak into RAM in the stock code (HAL_SPI_Transmit leaves hspiX->pTxBuffPtr
 * pointing past the stacked command / header byte; the fill colour's stack slot is the DMA
 * source address). To keep those words identical, the functions on those paths are written so
 * that gcc builds the same frame sizes as ARMCC (FRAME() pads; checked in notes_display.md).
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "display.h"

#define NOINLINE __attribute__((noinline))
#define PIN_LO(port, pin)  gpio_clr((port), (pin))   /* BRR  */
#define PIN_HI(port, pin)  gpio_set((port), (pin))    /* BSRR */

/* force a stack frame of a given extra size (keeps leaked stack addresses equal to stock) */
#define FRAME(nwords) volatile uint32_t frame_pad_[nwords]; __asm__ volatile ("" :: "r"(frame_pad_))

/* ================================================================================================
 * GPIO / TIM one-liners (LL-style helpers emitted out of line by ARMCC)
 * ============================================================================================== */

/* gpio_clr -- port->BRR = mask: drives the pins LOW (the stock name is backwards). */
NOINLINE
void gpio_clr(GPIO_TypeDef *port, uint32_t mask)
{
    D_GPIO_BRR(port) = mask;
}

/* gpio_set -- port->BSRR = mask: drives the pins HIGH (the stock name is backwards). */
NOINLINE
void gpio_set(GPIO_TypeDef *port, uint32_t mask)
{
    D_GPIO_BSRR(port) = mask;
}

/* fn_08000f70 -- TIMx->CCR1 = v (LL_TIM_OC_SetCompareCH1). */
NOINLINE
void fn_08000f70(volatile uint32_t *tim, uint32_t ccr1)
{
    tim[0x34 / 4] = ccr1;
}

/* fn_08008244 -- backlight duty: TIM14->CCR1 = duty (ARR 3999, output active low; >= 4000 = full). */
NOINLINE
void fn_08008244(uint32_t duty)
{
    fn_08000f70((volatile uint32_t *)D_TIM14_BASE, duty);
}

/* delay_unit -- ~44-iteration nop loop (a few us). The asm delay_loop keeps its counter in r2
 * across this call, so this must not touch r2 (it uses r0/r3 only, see notes). */
NOINLINE
void delay_unit(void)
{
    for (uint8_t i = 0; i < 0x2C; i++)
        __asm__ volatile ("nop");
}

/* ================================================================================================
 * Config record in MCU flash (0x0800FF00, 128 bytes): {0xBBAA55BB, usage}
 * ============================================================================================== */

/* cfg_blank_check -- every word of the config page must read 0xFFFFFFFF after the erase,
 * otherwise Error_Handler (reset). */
void cfg_blank_check(void)
{
    for (uint32_t i = 0; i < 0x80; i += 4)
        if (*(const volatile uint32_t *)(0x0800FF00u + i) != 0xFFFFFFFFu)
            Error_Handler();
}

/* cfg_erase_page -- erase the 128-byte page at 0x0800FF00 (HAL page erase). */
void cfg_erase_page(void)
{
    flash_erase_t e;
    uint32_t page_error = 0;
    e.TypeErase = 2;                    /* FLASH_TYPEERASE_PAGEERASE */
    e.PageAddress = 0x0800FF00u;
    e.NbPages = 1;
    if (HAL_FLASHEx_Erase(&e, &page_error) != HAL_OK)
        Error_Handler();
}

/* cfg_program -- program the 128-byte RAM image at 0x20000CB0 into 0x0800FF00 (page program);
 * a failing program is retried forever. */
void cfg_program(void)
{
    uint32_t dst = 0x0800FF00u;
    uint32_t src = 0x20000CB0u;
    while (dst < 0x0800FF80u) {
        if (HAL_FLASH_Program(1, dst, (uint32_t *)src) == HAL_OK) {
            dst += 0x80;
            src += 0x80;
        }
    }
}

/* cfg_verify -- compare flash against the RAM image, Error_Handler on any difference. */
void cfg_verify(void)
{
    for (uint32_t i = 0; i < 0x80; i += 4)
        if (CFG_RAM[i / 4] != *(const volatile uint32_t *)(0x0800FF00u + i))
            Error_Handler();
}

/* fn_08007ab0 -- write the config record: unlock, erase, blank check, program, lock, verify. */
void fn_08007ab0(void)
{
    HAL_FLASH_Unlock();
    cfg_erase_page();
    cfg_blank_check();
    cfg_program();
    HAL_FLASH_Lock();
    cfg_verify();
}

/* fn_08008798 -- save the usage counter: RAM image {0xBBAA55BB, g_usage}, then flash it. */
void fn_08008798(void)
{
    CFG_RAM[0] = 0xBBAA55BBu;
    CFG_RAM[1] = g_usage;
    fn_08007ab0();
}

/* ================================================================================================
 * Backlight (TIM14 CH1 on PF1) and level helpers
 * ============================================================================================== */

/* fn_080088d4 -- TIM14 PWM init: PSC 17, ARR 3999 (48 MHz / 18 / 4000 = 667 Hz), PWM1,
 * polarity low, CCR1 = 0 (backlight off). */
void fn_080088d4(void)
{
    HTIM14->Instance = (void *)D_TIM14_BASE;
    HTIM14->Period = 0xF9F;
    HTIM14->Prescaler = 0x11;
    HTIM14->ClockDivision = 0;
    HTIM14->CounterMode = 0;
    HTIM14->RepetitionCounter = 0;
    HTIM14->AutoReloadPreload = 0;
    if (HAL_TIM_PWM_Init(HTIM14) != HAL_OK)
        Error_Handler();
    TIM14_OC->OCMode = 0x60;
    TIM14_OC->OCPolarity = 2;
    TIM14_OC->OCNPolarity = 8;
    TIM14_OC->OCIdleState = 0x100;
    TIM14_OC->OCNIdleState = 0x200;
    TIM14_OC->OCFastMode = 0;
    TIM14_OC->Pulse = 0;
    if (HAL_TIM_PWM_ConfigChannel(HTIM14, TIM14_OC, 0) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_Start(HTIM14, 0) != HAL_OK)
        Error_Handler();
    fn_08000f70((volatile uint32_t *)D_TIM14_BASE, 0);
}

/* fn_0800a4cc -- g_rc0: 2 -> 3. */
void fn_0800a4cc(void)
{
    if (g_rc0 == 2)
        g_rc0 = 3;
}

/* fn_0800a4e0 -- g_rc0: 0 -> 1; 1 stays 1 while the LED duty is below 4001. */
void fn_0800a4e0(void)
{
    if (g_rc0 == 0)
        g_rc0 = 1;
    else if (g_rc0 == 1 && (int32_t)g_led_duty < 0xFA1)
        g_rc0 = 1;
}

/* fn_080075a8 -- backlight full on (unless already >= 100 or held by g_ui_flags bit6). */
void fn_080075a8(void)
{
    if (g_bl_level >= 100 || (g_ui_flags >> 6) & 1)
        return;
    fn_0800a4e0();
    g_bl_level = 100;
    g_bl_level_min = g_bl_level;
    g_bl_duty = 0xFA1;
    fn_08008244(g_bl_duty);
    g_disp_flags = (g_disp_flags & ~4u) + 4;
}

/* fn_080014b0 -- idle fade-out: after 499 idle ticks the backlight dims one step every 2 ticks,
 * duty = 4000 - 40*step (step <= 100); same duty to the status LED; flags cleared at 0. */
void fn_080014b0(void)
{
    if ((int32_t)g_idle_ticks <= 0x1F3)
        return;
    int32_t d = (int32_t)g_idle_ticks - 0x1F3;
    uint32_t step = ((uint32_t)(d + (int32_t)((uint32_t)d >> 31)) >> 1) & 0xFFFF;
    if ((int32_t)step > 100)
        step = 100;
    uint16_t duty = (uint16_t)(4000 - 40 * step);
    g_bl_level = (uint8_t)(100 - step);
    if ((int32_t)g_bl_level_min <= (int32_t)g_bl_level)
        return;
    g_bl_level_min = g_bl_level;
    g_bl_duty = duty;
    g_led_duty = duty;
    fn_08008244(g_bl_duty);
    fn_08008230(g_led_duty);
    if (g_bl_level == 0) {
        g_disp_flags &= ~2u;
        g_disp_flags &= ~4u;
    }
}

/* fn_0800167c -- juice level 0..5 from the usage accumulator: 5 - usage/73500, 0 at >= 330000. */
uint8_t fn_0800167c(void)
{
    if (g_usage >= 0x50910u)
        return 0;
    return (uint8_t)(5 - g_usage / 0x11F1Cu);
}

/* fn_08009ad4 -- if g_disp_flags bit3: g_fc_timer = 2990, g_f9 = 0. */
void fn_08009ad4(void)
{
    if ((g_disp_flags >> 3) & 1) {
        g_fc_timer = 0xBAE;
        g_f9 = 0;
    }
}

/* fn_0800146c -- reset the puff animation slow-down. */
void fn_0800146c(void)
{
    g_puff_sub = 0;
    g_puff_slow = 0;
}

/* ================================================================================================
 * SPI1 / TFT byte path
 * ============================================================================================== */

/* spi_init_variant_ -- (re)initialise hspi1: master, 2 lines, mode 0, soft NSS, /2,
 * 8-bit frames (0) or 16-bit frames (non-zero, for DMA colour fills). */
void spi_init_variant_(uint32_t sixteen_bit)
{
    spi_handle_t *h = HSPI1;
    h->Instance = (SPI_TypeDef *)D_SPI1_BASE;
    h->BaudRatePrescaler = 0;
    h->Direction = 0;
    h->CLKPolarity = 0;
    h->CLKPhase = 0;
    h->DataSize = sixteen_bit ? 0xF00 : 0x700;
    h->FirstBit = 0;
    h->NSS = 0x200;
    h->Mode = 0x104;
    HAL_SPI_DeInit(h);
    HAL_SPI_Init(h);
}

/* fn_080069c4 -- LCD command byte: D/C low, CS low, HAL_SPI_Transmit 1 byte, wait READY, CS high. */
NOINLINE
void fn_080069c4(uint32_t cmd)
{
    uint32_t b[2];                      /* ARMCC frame: byte word at sp+0 of a 16-byte frame */
    b[0] = cmd;
    PIN_LO(D_GPIOB, LCD_DC_PIN);
    PIN_LO(D_GPIOA, LCD_CS_PIN);
    HAL_SPI_Transmit(HSPI1, (uint8_t *)b, 1, 0x00FFFFFF);
    while (HSPI1->State != 1)
        ;
    PIN_HI(D_GPIOA, LCD_CS_PIN);
}

/* fn_08006a10 -- LCD parameter byte: as fn_080069c4 with D/C high. */
NOINLINE
void fn_08006a10(uint32_t data)
{
    uint32_t b[2];
    b[0] = data;
    PIN_HI(D_GPIOB, LCD_DC_PIN);
    PIN_LO(D_GPIOA, LCD_CS_PIN);
    HAL_SPI_Transmit(HSPI1, (uint8_t *)b, 1, 0x00FFFFFF);
    while (HSPI1->State != 1)
        ;
    PIN_HI(D_GPIOA, LCD_CS_PIN);
}

/* fn_08001960 -- set the drawing window: CASET x..x+w-1, RASET y..y+h-1 (+ panel offsets),
 * then RAMWR. Unknown panel type -> reset. */
void fn_08001960(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t xo, yo;
    uint8_t t = g_panel_type;
    if (t == 0) {
        xo = 0x1A; yo = 1;
    } else if (t == 1 || t == 2) {
        xo = 0x18; yo = 0;
    } else {
        fn_080072b0();
        return;
    }
    uint8_t x0 = (uint8_t)(x + xo), x1 = (uint8_t)(x + xo + w - 1);
    uint8_t y0 = (uint8_t)(y + yo), y1 = (uint8_t)(y + yo + h - 1);
    fn_080069c4(0x2A);
    fn_08006a10(0);
    fn_08006a10(x0);
    fn_08006a10(0);
    fn_08006a10(x1);
    fn_080069c4(0x2B);
    fn_08006a10(0);
    fn_08006a10(y0);
    fn_08006a10(0);
    fn_08006a10(y1);
    fn_080069c4(0x2C);
}

/* init register lists: CMD(x) = command byte, otherwise a parameter byte */
#define CMD(x) (~(x))            /* commands negative, parameters 0..255 */
#define LIST_END 0x100
static const int16_t init_nv3023_a[] = {          /* g_panel_type 0 */
    CMD(0xff), 0xa5, CMD(0x3a), 0x65, CMD(0x51), 0x14, CMD(0x53), 0x11, CMD(0x62), 0x20,
    CMD(0x86), 0x00, CMD(0x87), 0x1a, CMD(0x88), 0x11, CMD(0x89), 0x1c, CMD(0x61), 0x16,
    CMD(0x93), 0x12, CMD(0x95), 0x10, CMD(0x96), 0x0e, CMD(0xb4), 0x60, CMD(0x91), 0x10,
    CMD(0xc1), 0xf1, CMD(0xc5), 0xf8, CMD(0xb5), 0x20, CMD(0xc3), 0x11, CMD(0x83), 0x10,
    CMD(0x2a), 0x00, 0x84, 0x00, 0x84,
    CMD(0x2b), 0x00, 0x00, 0x00, 0x1f,
    CMD(0x2c), 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x13, 0x00,
    0x11, 0x00, 0x16, 0x00, 0x05, 0x00, 0x0d, 0x00, 0x0c, 0x00, 0x0d, 0x00, 0x1e, 0x00, 0x1b,
    0x00, 0x1b, 0x00, 0x1f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x13, 0x00, 0x16, 0x00, 0x11, 0x00, 0x1f, 0x00, 0x1b, 0x00, 0x1b, 0x00, 0x1e, 0x00, 0x0d,
    0x00, 0x0c, 0x00, 0x13, 0x00, 0x05,
    CMD(0x2a), 0x00, 0x00, 0x00, 0x7f,
    CMD(0x2b), 0x00, 0x00, 0x00, 0x9f,
    CMD(0x83), 0x00, CMD(0xff), 0x00, LIST_END
};
static const int16_t init_nv3023_b[] = {          /* g_panel_type 1 */
    CMD(0xff), 0xa5, CMD(0x3e), 0x09, CMD(0x3a), 0x65, CMD(0x82), 0x00, CMD(0x98), 0x00,
    CMD(0x63), 0x0f, CMD(0x64), 0x0f, CMD(0xb4), 0x34, CMD(0xb5), 0x30, CMD(0x83), 0x03,
    CMD(0x86), 0x04, CMD(0x87), 0x16, CMD(0x88), 0x2f, CMD(0x89), 0x29, CMD(0x93), 0x63,
    CMD(0x96), 0x81, CMD(0xc3), 0x11, CMD(0xe6), 0x00, CMD(0x99), 0x01,
    CMD(0x70), 0x07, CMD(0x71), 0x21, CMD(0x72), 0x15, CMD(0x73), 0x0f, CMD(0x74), 0x16,
    CMD(0x75), 0x18, CMD(0x76), 0x2e, CMD(0x77), 0x0a, CMD(0x78), 0x07, CMD(0x79), 0x3a,
    CMD(0x7a), 0x04, CMD(0x7b), 0x09, CMD(0x7c), 0x0e, CMD(0x7d), 0x1b, CMD(0x7e), 0x20,
    CMD(0x7f), 0x08,
    CMD(0xa0), 0x30, CMD(0xa1), 0x2f, CMD(0xa2), 0x0d, CMD(0xa3), 0x13, CMD(0xa4), 0x0d,
    CMD(0xa5), 0x23, CMD(0xa6), 0x42, CMD(0xa7), 0x07, CMD(0xa8), 0x09, CMD(0xa9), 0x3d,
    CMD(0xaa), 0x09, CMD(0xab), 0x12, CMD(0xac), 0x09, CMD(0xad), 0x04, CMD(0xae), 0x29,
    CMD(0xaf), 0x07,
    CMD(0xff), 0x00, CMD(0x11), CMD(0x36), 0x08, LIST_END
};
static const int16_t init_st7735s[] = {           /* g_panel_type 2 */
    CMD(0xb1), 0x05, 0x3a, 0x3a,
    CMD(0xb2), 0x05, 0x3a, 0x3a,
    CMD(0xb3), 0x05, 0x3a, 0x3a, 0x05, 0x3a, 0x3a,
    CMD(0xb4), 0x03,
    CMD(0xc0), 0x0e, 0x0e, 0x04,
    CMD(0xc1), 0x06,
    CMD(0xc2), 0x0d, 0x00,
    CMD(0xc3), 0x8d, 0x2a,
    CMD(0xc4), 0x8d, 0xee,
    CMD(0xc5), 0x03,
    CMD(0x36), 0xc8,
    CMD(0xe0), 0x10, 0x0e, 0x02, 0x03, 0x0e, 0x07, 0x02, 0x07, 0x0a, 0x12, 0x27, 0x37, 0x00,
    0x0d, 0x0e, 0x10,
    CMD(0xe1), 0x10, 0x0e, 0x03, 0x03, 0x0f, 0x06, 0x02, 0x08, 0x0a, 0x13, 0x26, 0x36, 0x00,
    0x0d, 0x0e, 0x10,
    CMD(0x3a), 0x05, LIST_END
};

/* fn_08002854 -- the controller register set-up for the detected panel type (stock: straight-line
 * calls; here a table walk with the same call sequence). */
void fn_08002854(void)
{
    const int16_t *p;
    uint8_t t = g_panel_type;
    if (t == 0)
        p = init_nv3023_a;
    else if (t == 1)
        p = init_nv3023_b;
    else if (t == 2)
        p = init_st7735s;
    else {
        fn_080072b0();
        return;
    }
    for (;; p++) {
        int32_t e = *p;
        if (e < 0)
            fn_080069c4((uint32_t)~e);
        else if (e >> 8)
            break;                      /* LIST_END */
        else
            fn_08006a10((uint32_t)e);
    }
}

/* the display-on tail shared by the blocking and the stepwise bring-up */
static inline __attribute__((always_inline)) void lcd_display_on(void)
{
    uint8_t t = g_panel_type;
    if (t == 0) {
        fn_080069c4(0x21);              /* INVON */
        fn_080069c4(0x36);              /* MADCTL */
        fn_08006a10(0);
        fn_080069c4(0x29);              /* DISPON */
    } else if (t == 1 || t == 2) {
        fn_080069c4(0x29);
    } else {
        fn_080072b0();
    }
}

/* fn_08006428 -- fill a rectangle with one RGB565 colour (the 5th argument). */
void fn_08006428(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t colour)
{
    FRAME(6);
    fn_080013e0(x, y, w, h, colour);
}

/* fn_08006428(0, 0, 80, 160, 0) -- whole screen black. A separate entry so that its callers need
 * no outgoing stack argument (gcc would give them a 16-byte frame where ARMCC has 8, moving the
 * colour word that DMA1 ch3 reads); this frame equals fn_08006428's. */
static NOINLINE void fill_black(void)
{
    FRAME(6);
    fn_080013e0(0, 0, 0x50, 0xA0, 0);
}

/* fn_080013e0 -- solid fill: window, CS low, D/C data, SPI1 to 16-bit frames, DMA ch3 with a
 * fixed source (the colour's own stack slot) for w*h pixels, wait, CS high, back to 8 bit. */
void fn_080013e0(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t colour)
{
    PIN_LO(D_GPIOA, LCD_CS_PIN);
    fn_08001960(x, y, w, h);
    PIN_LO(D_GPIOA, LCD_CS_PIN);
    PIN_HI(D_GPIOB, LCD_DC_PIN);
    spi_init_variant_(1);
    fn_08006448(0, 0, 1);
    if (HAL_SPI_Transmit_DMA(HSPI1, &colour, (uint16_t)(w * h)) != HAL_OK)
        for (;;)
            ;
    while (HSPI1->State != 1)
        ;
    PIN_HI(D_GPIOA, LCD_CS_PIN);
    spi_init_variant_(0);
    fn_08006448(0, 0, 2);
}

/* fn_08006ad0 -- clear the whole 80x160 screen to black. */
void fn_08006ad0(void)
{
    fill_black();
}

/* fn_08002fbc -- blocking LCD bring-up: reset pulse (PB4 high 5 ms, low 5 ms, high 10 ms),
 * CS low, SLPOUT, 120 ms, register set, display on, 10 ms, RAMWR, clear to black. */
void fn_08002fbc(void)
{
    PIN_HI(D_GPIOB, LCD_RST_PIN);
    fn_08009c20(5);
    PIN_LO(D_GPIOB, LCD_RST_PIN);
    fn_08009c20(5);
    PIN_HI(D_GPIOB, LCD_RST_PIN);
    fn_08009c20(10);
    PIN_LO(D_GPIOA, LCD_CS_PIN);
    fn_080069c4(0x11);
    fn_08009c20(0x78);
    fn_08002854();
    lcd_display_on();
    fn_08009c20(10);
    fn_080069c4(0x2C);
    fill_black();
    g_lcd_init_state = 0xD;
}

/* fn_08003074 -- the same bring-up as a non-blocking state machine stepped from the main loop
 * (g_lcd_init_ms counts ms elsewhere): 0 RST high | 1 >20 ms | 2 RST low | 3 >=120 ms |
 * 4 RST high | 5 >=20 ms | 6 CS low + SLPOUT | 7 >160 ms | 9 registers + display on |
 * 10 >40 ms | 11 clear to black | 12 >40 ms: draw the home screen if requested -> 13 done.
 * The RAM updates are done before the calls (the callees do not use these variables), which
 * keeps this frame at ARMCC's 8 bytes (see the stack note at the top). */
void fn_08003074(void)
{
    switch (g_lcd_init_state) {
    case 0:
        g_lcd_init_state = 1;
        g_lcd_init_ms = 0;
        PIN_HI(D_GPIOB, LCD_RST_PIN);
        break;
    case 1:
        if ((int32_t)g_lcd_init_ms > 0x14)
            g_lcd_init_state = 2;
        break;
    case 2:
        g_lcd_init_state = 3;
        g_lcd_init_ms = 0;
        PIN_LO(D_GPIOB, LCD_RST_PIN);
        break;
    case 3:
        if ((int32_t)g_lcd_init_ms >= 0x78)
            g_lcd_init_state = 4;
        break;
    case 4:
        g_lcd_init_state = 5;
        PIN_HI(D_GPIOB, LCD_RST_PIN);
        break;
    case 5:
        if ((int32_t)g_lcd_init_ms >= 0x14)
            g_lcd_init_state = 6;
        break;
    case 6:
        g_lcd_init_state = 7;
        g_lcd_init_ms = 0;
        PIN_LO(D_GPIOA, LCD_CS_PIN);
        fn_080069c4(0x11);              /* SLPOUT */
        break;
    case 7:
        if ((int32_t)g_lcd_init_ms > 0xA0)
            g_lcd_init_state = 9;
        break;
    case 9:
        g_lcd_init_state = 10;
        g_lcd_init_ms = 0;
        fn_08002854();
        lcd_display_on();
        break;
    case 10:
        if ((int32_t)g_lcd_init_ms > 0x28)
            g_lcd_init_state = 11;
        break;
    case 11:
        g_lcd_init_state = 12;
        g_lcd_init_ms = 0;
        fill_black();
        break;
    case 12:
        if ((int32_t)g_lcd_init_ms > 0x28) {
            g_dirty_flags &= ~0x20u;
            g_lcd_init_state = 13;
            g_lcd_init_ms = 0;
            g_idle_ticks = 0;
            if (g_d6 == 1 && g_d5 == 1)
                fn_0800638c();
        }
        break;
    default:
        break;
    }
}

/* fn_080065dc -- LCD GPIO + hardware reset: PB3 (SCK) output low, PA12 (SDA) low, PA15 (CS)
 * low, PB5 (D/C) low, PB4 (RST) output; RST high 10 ms, low 100 ms, high 120 ms.
 * GPIO_InitTypeDef.Alternate is left unset, as in stock (output mode ignores it). */
void fn_080065dc(void)
{
    GPIO_InitTypeDef g;
    g.Pin = LCD_SCK_PIN; g.Mode = 1; g.Pull = 0; g.Speed = 2;
    HAL_GPIO_Init(D_GPIOB, &g);
    PIN_LO(D_GPIOB, LCD_SCK_PIN);
    PIN_LO(D_GPIOA, LCD_SDA_PIN);
    g.Pin = LCD_SDA_PIN; g.Mode = 1; g.Pull = 0; g.Speed = 2;
    HAL_GPIO_Init(D_GPIOA, &g);
    PIN_LO(D_GPIOA, LCD_CS_PIN);
    g.Pin = LCD_CS_PIN; g.Mode = 1; g.Pull = 0; g.Speed = 2;
    HAL_GPIO_Init(D_GPIOA, &g);
    PIN_LO(D_GPIOB, LCD_DC_PIN);
    g.Pin = LCD_DC_PIN; g.Mode = 1; g.Pull = 0; g.Speed = 2;
    HAL_GPIO_Init(D_GPIOB, &g);
    g.Pin = LCD_RST_PIN; g.Mode = 1; g.Pull = 0; g.Speed = 2;
    HAL_GPIO_Init(D_GPIOB, &g);
    PIN_HI(D_GPIOB, LCD_RST_PIN);
    fn_08009c20(10);
    PIN_LO(D_GPIOB, LCD_RST_PIN);
    fn_08009c20(100);
    PIN_HI(D_GPIOB, LCD_RST_PIN);
    fn_08009c20(0x78);
}

/* fn_08006914 -- SPI1 bring-up: clocks, MspInit, 8-bit init, TX DMA (mode 2), SPE on. */
void fn_08006914(void)
{
    spi1_enable_();
    fn_080066bc();
    spi_init_variant_(0);
    fn_08006448(0, 0, 2);
    HSPI1->Instance->CR1 |= 0x40;
}

/* ================================================================================================
 * Panel ID read: 3-wire bit-banged SPI on PB3 (SCK) / PA12 (SDA)
 * ============================================================================================== */

/* fn_080090a0 -- bit-bang one command byte MSB first (CS low, D/C low), CS left low. */
void fn_080090a0(uint32_t byte)
{
    PIN_HI(D_GPIOA, LCD_CS_PIN);
    PIN_HI(D_GPIOA, LCD_SDA_PIN);
    PIN_HI(D_GPIOB, LCD_SCK_PIN);
    PIN_HI(D_GPIOB, LCD_DC_PIN);
    PIN_LO(D_GPIOA, LCD_CS_PIN);
    PIN_LO(D_GPIOB, LCD_DC_PIN);
    for (int i = 0; i < 8; i++) {
        if (byte & 0x80)
            PIN_HI(D_GPIOA, LCD_SDA_PIN);
        else
            PIN_LO(D_GPIOA, LCD_SDA_PIN);
        __asm__ volatile ("nop; nop");
        byte <<= 1;
        PIN_LO(D_GPIOB, LCD_SCK_PIN);
        PIN_HI(D_GPIOB, LCD_SCK_PIN);
    }
}

/* fn_08007ff0 -- bit-bang one byte in, MSB first: SCK low, sample PA12, SCK high. */
uint8_t fn_08007ff0(void)
{
    uint8_t v = 0;
    for (uint8_t i = 0; i < 8; i++) {
        v = (uint8_t)(v << 1);
        PIN_LO(D_GPIOB, LCD_SCK_PIN);
        __asm__ volatile ("nop; nop; nop; nop; nop; nop");
        if (HAL_GPIO_ReadPin(D_GPIOA, LCD_SDA_PIN) == 1)
            v++;
        PIN_HI(D_GPIOB, LCD_SCK_PIN);
        __asm__ volatile ("nop; nop");
    }
    return v;
}

/* fn_0800ad2c -- PA12 low, then input. Pull is NOT set: stock leaves the struct's Pull word
 * uninitialised, so whatever is on the stack ends up in GPIOA->PUPDR (from fn_0800aacc that is
 * the RDDID command byte 4, which sets PUPDR bit 26 = PA13 pull-up). Here the Pull word is the
 * same stack word as in stock (entry SP - 16; gcc -O2 builds a 32-byte frame with g at sp+8),
 * and it is never written: checked by equiv / display_cov (PUPDR write values). */
__attribute__((optimize("O2")))   /* frame by "sub sp", not by pushing dummy registers:
                                     the Pull word must stay what was on the stack */
void fn_0800ad2c(void)
{
    uint32_t g[4];                      /* GPIO_InitTypeDef without .Alternate (not read in
                                           input / output mode): gives ARMCC's frame layout */
    g[0] = LCD_SDA_PIN;                 /* Pin */
    g[3] = 2;                           /* Speed */
    g[1] = 0;                           /* Mode; g[2] = Pull left unset, as in stock */
    PIN_LO(D_GPIOA, LCD_SDA_PIN);
    HAL_GPIO_Init(D_GPIOA, (GPIO_InitTypeDef *)g);
}

/* fn_0800ad58 -- PA12 low, back to output (Pull uninitialised as above). */
__attribute__((optimize("O2")))   /* frame by "sub sp", not by pushing dummy registers:
                                     the Pull word must stay what was on the stack */
void fn_0800ad58(void)
{
    uint32_t g[4];                      /* GPIO_InitTypeDef without .Alternate (not read in
                                           input / output mode): gives ARMCC's frame layout */
    g[0] = LCD_SDA_PIN;                 /* Pin */
    g[3] = 2;                           /* Speed */
    g[1] = 1;                           /* Mode; g[2] = Pull left unset, as in stock */
    PIN_LO(D_GPIOA, LCD_SDA_PIN);
    HAL_GPIO_Init(D_GPIOA, (GPIO_InitTypeDef *)g);
}

/* fn_0800aacc -- read 3 ID bytes after command `cmd` (RDDID-style, one dummy clock) into
 * g_panel_id[0..2]; CS high at the end, SDA back to output. */
void fn_0800aacc(uint32_t cmd)
{
    fn_080090a0(cmd);
    fn_0800ad2c();
    PIN_LO(D_GPIOB, LCD_SCK_PIN);
    __asm__ volatile ("nop; nop; nop; nop");
    PIN_HI(D_GPIOB, LCD_SCK_PIN);
    __asm__ volatile ("nop; nop; nop; nop");
    g_panel_id[0] = fn_08007ff0();
    g_panel_id[1] = fn_08007ff0();
    g_panel_id[2] = fn_08007ff0();
    PIN_HI(D_GPIOA, LCD_CS_PIN);
    fn_0800ad58();
    /* keep cmd in a callee-saved register for the whole function, as ARMCC does: the callees
     * push it into the stack word that fn_0800ad2c / fn_0800ad58 then use as GPIO Pull */
    __asm__ volatile ("" :: "l"(cmd));
}

/* ================================================================================================
 * Asset NOR (P25Q16 on SPI2, CS PB8)
 * ============================================================================================== */

/* fn_08007b8c -- hspi2: master, full duplex, 8 bit, mode 0, soft NSS, /4; HT interrupts off on
 * DMA channels 2 and 3. */
void fn_08007b8c(void)
{
    spi_handle_t *h = HSPI2;
    h->Instance = (SPI_TypeDef *)D_SPI2_BASE;
    h->BaudRatePrescaler = 8;
    h->Direction = 0;
    h->CLKPolarity = 0;
    h->CLKPhase = 0;
    h->DataSize = 0x700;
    h->FirstBit = 0;
    h->NSS = 0x200;
    h->Mode = 0x104;
    HAL_SPI_DeInit(h);
    HAL_SPI_Init(h);
    D_DMA1_CH2_CCR &= ~4u;
    D_DMA1_CH3_CCR &= ~4u;
}

/* fn_08007bec -- as fn_08007b8c but RX-only (Direction 0x400): SCK runs while DMA receives. */
void fn_08007bec(void)
{
    spi_handle_t *h = HSPI2;
    h->Instance = (SPI_TypeDef *)D_SPI2_BASE;
    h->BaudRatePrescaler = 8;
    h->Direction = 0x400;
    h->CLKPolarity = 0;
    h->CLKPhase = 0;
    h->DataSize = 0x700;
    h->FirstBit = 0;
    h->NSS = 0x200;
    h->Mode = 0x104;
    HAL_SPI_DeInit(h);
    HAL_SPI_Init(h);
    D_DMA1_CH2_CCR &= ~4u;
    D_DMA1_CH3_CCR &= ~4u;
}

/* fn_080054c4 -- HAL_SPI_MspInit (SPI2 only): clocks (SYSCFG, GPIOA/B/F, SPI2, DMA), DMA1 ch2 =
 * SPI2_RX, peripheral-to-memory, no increments, high priority; SYSCFG CFGR3 DMA map
 * ch2 = 4 (SPI2_RX), ch3 = 1 (SPI1_TX); IRQ 9 prio 1, IRQ 10 prio 0. */
void fn_080054c4(spi_handle_t *h)
{
    volatile uint32_t tmp;
    if (h->Instance != (SPI_TypeDef *)D_SPI2_BASE)
        return;
    D_RCC_APBENR2 |= 1;     tmp = D_RCC_APBENR2 & 1;
    D_RCC_IOPENR |= 1;      tmp = D_RCC_IOPENR & 1;
    D_RCC_IOPENR |= 2;      tmp = D_RCC_IOPENR & 2;
    D_RCC_IOPENR |= 0x20;   tmp = D_RCC_IOPENR & 0x20;
    D_RCC_APBENR1 |= 0x4000; tmp = D_RCC_APBENR1 & 0x4000;
    D_RCC_AHBENR |= 1;      tmp = D_RCC_AHBENR & 1;
    (void)tmp;
    dma_handle_t *d = HDMA_SPI2;
    d->Instance = (volatile uint32_t *)D_DMA1_CH2_BASE;
    d->Direction = 0;
    d->PeriphInc = 0;
    d->MemInc = 0;
    if (h->DataSize > 0x700) {
        d->PeriphDataAlignment = 0x100;
        d->MemDataAlignment = 0x400;
    } else {
        d->PeriphDataAlignment = 0;
        d->MemDataAlignment = 0;
    }
    d->Mode = 0;
    d->Priority = 0x2000;
    HAL_DMA_Init(d);
    h->hdmarx = d;
    d->Parent = h;
    D_SYSCFG_CFGR3 = (D_SYSCFG_CFGR3 & 0xFF000000u) + 0x10400u;
    HAL_NVIC_SetPriority(9, 1, 1);
    HAL_NVIC_EnableIRQ(9);
    HAL_NVIC_SetPriority(10, 0, 0);
    HAL_NVIC_EnableIRQ(10);
}

/* DMA1_Channel2_3_IRQHandler -- ch2 TC (NOR RX done): SPI2 leaves RX-only, HAL handler on
 * hspi2->hdmarx; ch3 TC (SPI1 TX done): HAL handler on hspi1->hdmatx; neither: clear GIF2 and
 * GIF3 and count the spurious interrupt. */
void DMA1_Channel2_3_IRQHandler(void)
{
    if ((D_DMA1_ISR & 0x20) == 0x20) {
        ((SPI_TypeDef *)D_SPI2_BASE)->CR1 &= ~0x400u;
        HAL_DMA_IRQHandler(HSPI2->hdmarx);
    }
    if ((D_DMA1_ISR & 0x200) == 0x200)
        HAL_DMA_IRQHandler(HSPI1->hdmatx);
    if ((D_DMA1_ISR & 0x200) == 0 && (D_DMA1_ISR & 0x20) == 0) {
        D_DMA1_IFCR |= 0x10;
        D_DMA1_IFCR |= 0x100;
        g_dma23_spurious++;
    }
}

/* the NOR read sequence shared by nor_read and fn_08007648. The header word in the caller's
 * frame is {0x03, A23..16, A15..8, A7..0}. */
static inline __attribute__((always_inline))
void nor_cmd_phase(uint32_t *hdr, uint32_t addr)
{
    *hdr = __builtin_bswap32((addr & 0xFFFFFFu) | 0x03000000u);
    fn_08007b8c();
    HAL_GPIO_WritePin(D_GPIOB, NOR_CS_PIN, 0);
    delay_loop(1);
    if (HAL_SPI_Transmit(HSPI2, (uint8_t *)hdr, 4, 1000) != HAL_OK)
        Error_Handler();
    while (HSPI2->State != 1)
        ;
    fn_08007bec();
}

static inline __attribute__((always_inline))
void nor_data_phase(volatile void *dst, uint32_t len)
{
    __asm__ volatile ("cpsid i" ::: "memory");
    delay_unit();
    if (HAL_SPI_Receive_DMA(HSPI2, dst, (uint16_t)len) != HAL_OK)
        for (;;)
            ;
    __asm__ volatile ("cpsie i" ::: "memory");
    while (HSPI2->State != 1)
        ;
    HAL_GPIO_WritePin(D_GPIOB, NOR_CS_PIN, 1);
}

/* nor_read -- READ (0x03) len bytes from the asset NOR at addr into dst with DMA1 ch2 in its
 * configured mode (no memory increment: dst is SPI1->DR when called from blit_rect).
 * The header word sits at sp+0 of a 24-byte frame, as in stock. */
void nor_read(volatile void *dst, uint32_t addr, uint32_t len)
{
    uint32_t hdr[2];
    nor_cmd_phase(hdr, addr);
    nor_data_phase(dst, len);
}

/* DMA1 channel 2 memory increment on / off (stock does it inline in fn_08007648; separate
 * here to keep that function's frame at ARMCC's 24 bytes) */
static NOINLINE void dma2_minc_on(void)
{
    D_DMA1_CH2_CCR |= 0x80;
}

static NOINLINE void dma2_minc_off(void)
{
    D_DMA1_CH2_CCR &= ~0x80u;
}

/* fn_08007648 -- as nor_read, but into a RAM buffer: DMA1 ch2 MINC set for the transfer. */
void fn_08007648(void *dst, uint32_t addr, uint32_t len)
{
    uint32_t hdr[2];
    nor_cmd_phase(hdr, addr);
    dma2_minc_on();
    nor_data_phase(dst, len);
    dma2_minc_off();
}

/* fn_0800ad18 -- wrapper: NOR read into RAM. */
void fn_0800ad18(void *dst, uint32_t addr, uint32_t len)
{
    FRAME(2);
    fn_08007648(dst, addr, len);
}

static inline __attribute__((always_inline))
void blit_body(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t nor_addr)
{
    uint32_t n = w * h * 2;
    fn_08001960(x, y, w, h);
    PIN_LO(D_GPIOA, LCD_CS_PIN);
    PIN_HI(D_GPIOB, LCD_DC_PIN);
    nor_read((volatile void *)D_SPI1_DR_ADDR, nor_addr, n);
}

/* blit_rect -- draw a w x h RGB565 asset stored at nor_addr in the NOR at (x, y). */
NOINLINE void blit_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t nor_addr)
{
    FRAME(6);
    blit_body(x, y, w, h, nor_addr);
}

/* blit_rect with the geometry from a {x, y, w, h} byte table: what this file's drawing functions
 * call, so that they need no outgoing stack argument (see fill_black); same frame as blit_rect. */
static NOINLINE void blit_geo(const uint8_t *geo, uint32_t nor_addr)
{
    FRAME(6);
    blit_body(geo[0], geo[1], geo[2], geo[3], nor_addr);
}

/* fn_08009cc8 -- draw a w x h RGB565 image from MCU memory by SPI1 TX DMA (retained: no caller
 * left outside this file). */
__attribute__((used)) NOINLINE void fn_08009cc8(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                                                const void *img)
{
    PIN_LO(D_GPIOA, LCD_CS_PIN);
    fn_08001960(x, y, w, h);
    PIN_HI(D_GPIOB, LCD_DC_PIN);
    PIN_LO(D_GPIOA, LCD_CS_PIN);
    if (HAL_SPI_Transmit_DMA(HSPI1, img, (uint16_t)(w * h * 2)) != HAL_OK)
        Error_Handler();
    while (HSPI1->State != 1)
        ;
    PIN_HI(D_GPIOA, LCD_CS_PIN);
}

/* fn_08009d38 -- the 60x32 image in MCU flash (0x0800C000) at (10, 64). (gcc's frame is 16 bytes
 * here, ARMCC's 8; harmless: the only stack pointer left behind, hspi1->pTxBuffPtr from the
 * window commands, is overwritten by HAL_SPI_Transmit_DMA, or the call ends in Error_Handler.) */
void fn_08009d38(void)
{
    fn_08009cc8(0x0A, 0x40, 0x3C, 0x20, L_0800c000);
}

/* ================================================================================================
 * Screen content
 * ============================================================================================== */

/* fn_08001bf4 -- 32x62 sprite idx (table 0x0800B2A4) at (24, 32). */
static const uint8_t geo_full[4]   = {0x00, 0x00, 0x50, 0xA0};
static const uint8_t geo_puff[4]   = {0x0D, 0x12, 0x36, 0x7C};

void fn_08001bf4(uint32_t idx)
{
    blit_rect(0x18, 0x20, 0x20, 0x3E, L_0800b2a4[idx].addr);
}

/* fn_0800636c -- 18x48 sprite (NOR 0x141160) at (31, 112), then sprite idx. */
void fn_0800636c(uint32_t idx)
{
    blit_rect(0x1F, 0x70, 0x12, 0x30, 0x141160);
    fn_08001bf4(idx);
}

/* the two five-segment bars: segment geometry (x, y, w, h) */
static const uint8_t bar_bottom[5][4] = {
    {0x05, 0x7E, 0x08, 0x14}, {0x10, 0x8E, 0x0D, 0x11}, {0x20, 0x96, 0x10, 0x09},
    {0x33, 0x8E, 0x0D, 0x11}, {0x43, 0x7E, 0x08, 0x14},
};
static const uint8_t bar_top[5][4] = {
    {0x05, 0x0C, 0x08, 0x14}, {0x10, 0x01, 0x0D, 0x11}, {0x20, 0x00, 0x10, 0x0A},
    {0x33, 0x01, 0x0D, 0x11}, {0x43, 0x0C, 0x08, 0x14},
};

/* one bar segment: blit_rect(geometry[i], table[i].addr) with the table chosen by `lit` and
 * the theme. A helper with blit_rect's frame size, so that fn_08001c14 / fn_08002090 keep ARMCC's
 * 16-byte frame (only the loop index and the level live across calls). */
static NOINLINE void bar_segment(uint32_t top, uint32_t i, uint32_t lit)
{
    FRAME(4);
    const uint8_t *geo = top ? bar_top[i] : bar_bottom[i];
    const asset_t *t;
    if (!lit)
        t = top ? L_0800b204 : L_0800b27c;
    else if (g_theme == 0)
        t = top ? L_0800b1b4 : L_0800b22c;
    else
        t = top ? L_0800b1dc : L_0800b254;
    blit_body(geo[0], geo[1], geo[2], geo[3], t[i].addr);
}

/* fn_08001c14 -- bottom bar (juice level 0..5): segments below `level` lit in the theme colour
 * (colour set A or B by g_theme), the rest unlit; level > 5 counts as 5, negative draws nothing. */
void fn_08001c14(int32_t level)
{
    if (level > 5)
        level = 5;
    if ((uint32_t)level > 5)
        return;
    for (uint32_t i = 0; i < 5; i++)
        bar_segment(0, i, i < (uint32_t)level);
}

/* fn_08002090 -- top bar (battery level 0..5), same scheme. */
void fn_08002090(int32_t level)
{
    if (level > 5)
        level = 5;
    if ((uint32_t)level > 5)
        return;
    for (uint32_t i = 0; i < 5; i++)
        bar_segment(1, i, i < (uint32_t)level);
}

/* fn_080024f0 -- full-screen background (NOR 0x000008 or 0x006408 by theme); flag bit1. */
void fn_080024f0(void)
{
    blit_geo(geo_full, g_theme == 0 ? 0x8 : 0x6408);
    g_disp_flags = (g_disp_flags & ~2u) + 2;
}

/* fn_0800638c -- home screen: background, top bar, juice bar, backlight on, animations reset. */
void fn_0800638c(void)
{
    g_ui_flags = (g_ui_flags & ~2u) + 2;
    fn_0800270c();
    fn_080024f0();
    fn_08002074(g_batt_bars);
    uint8_t lvl = fn_0800167c();
    fn_08001c14(lvl);
    fn_080075a8();
    g_puff_tick = 0;
    g_puff_idx = 0;
    fn_0800146c();
}

/* fn_0800907c -- draw the home screen if the backlight is on and it is not drawn yet. */
void fn_0800907c(void)
{
    if ((g_disp_flags >> 2) & 1)
        if (!((g_disp_flags >> 1) & 1))
            fn_0800638c();
}

/* fn_080072e4 -- puff animation: 24 frames of 54x124 at (13, 18) (NOR 0x141820 / 0x18FFA0 by
 * theme, 0x3450 bytes each); a frame every (g_puff_slow + 20) ticks, slowing by one tick every
 * second frame. (RAM updated before the blit, which does not use these variables.) */
void fn_080072e4(void)
{
    if ((int32_t)g_puff_slow + 0x14 >= (int32_t)g_puff_tick)
        return;
    g_puff_tick = 0;
    uint8_t sub = (uint8_t)(g_puff_sub + 1);
    if (sub >= 2) {
        sub = 0;
        g_puff_slow++;
    }
    g_puff_sub = sub;
    uint8_t idx = g_puff_idx;
    if (idx > 0x17)
        idx = 0;
    g_puff_idx = (uint8_t)(idx + 1);
    blit_geo(geo_puff, idx * 0x3450u + (g_theme == 0 ? 0x141820u : 0x18FFA0u));
}

/* fn_080085c4 -- full-screen 80x160 animation, 24 frames (NOR 0x00F460 / 0x0A5460 by theme,
 * 0x6400 bytes each), one frame every 5 calls. */
void fn_080085c4(void)
{
    if (g_anim_full_div <= 4)
        return;
    g_anim_full_div = 0;
    if (g_anim_full_idx > 0x17)
        g_anim_full_idx = 0;
    uint32_t base = g_theme == 0 ? 0xF460u : 0xA5460u;
    blit_geo(geo_full, g_anim_full_idx * 0x6400u + base);
    g_anim_full_idx++;
}

/* fn_08009dc8 -- wrapper. */
void fn_08009dc8(void)
{
    fn_080085c4();
}

/* fn_0800791c -- juice bar upkeep: on request recompute the level, save the usage counter to
 * flash when the level drops (or the counter changed) and redraw; at level <= 1 blink the bar
 * (toggle every 51 calls). The decisions are made first and packed into one word, so that only
 * that word lives across the calls (ARMCC's 8-byte frame, see the stack note at the top); the
 * calls happen in stock order. */
#define J_SAVE   (1u << 8)
#define J_DRAW   (1u << 9)
#define J_BLINK  (1u << 10)
#define J_BLINK1 (1u << 11)
static NOINLINE uint32_t juice_decide(void)
{
    uint32_t todo = fn_0800167c();
    uint8_t lvl = (uint8_t)todo;
    if (g_juice_bars != lvl && (int32_t)g_juice_bars > (int32_t)lvl) {
        todo |= J_SAVE | J_DRAW;
        g_juice_bars = lvl;
        g_usage_saved = g_usage;
    } else if (g_usage_saved != g_usage) {
        g_usage_saved = g_usage;
        todo |= J_SAVE;
    }
    if (lvl <= 1) {
        g_blink_cnt++;
        if ((int32_t)g_blink_cnt > 0x32) {
            g_blink_cnt = 0;
            todo |= J_BLINK;
            if ((g_ui_flags >> 7) == 0) {
                g_ui_flags = (g_ui_flags & ~0x80u) + 0x80;
                todo |= J_BLINK1;
            } else {
                g_ui_flags &= ~0x80u;
            }
        }
    }
    return todo;
}

void fn_0800791c(void)
{
    if (!((g_lcd_flags >> 2) & 1))
        return;
    g_lcd_flags &= ~4u;
    uint32_t todo = juice_decide();
    if (todo & J_SAVE)
        fn_08008798();
    if (todo & J_DRAW)
        fn_08001c14((uint8_t)todo);
    if (todo & J_BLINK)
        fn_08001c14((todo >> 11) & 1);
}
