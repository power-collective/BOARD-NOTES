/*
 * display.h -- types and precise prototypes for src/display.c (TFT on SPI1, asset NOR on SPI2,
 * blit / animation helpers, backlight on TIM14, config-record write, panel ID read).
 * Include after fw.h with FW_NO_APP_PROTOS defined.
 */
#pragma once
#include <stdint.h>

/* ---- register addresses used directly (mirroring stock's literal pools) ---------------------- */
#define D_REG32(a)          (*(volatile uint32_t *)(a))
#define D_GPIOA             ((GPIO_TypeDef *)0x50000000u)
#define D_GPIOB             ((GPIO_TypeDef *)0x50000400u)
#define D_GPIO_BSRR(p)      D_REG32((uint32_t)(p) + 0x18u)      /* write 1 = drive high */
#define D_GPIO_BRR(p)       D_REG32((uint32_t)(p) + 0x28u)      /* write 1 = drive low  */
#define D_RCC_IOPENR        D_REG32(0x40021034u)
#define D_RCC_AHBENR        D_REG32(0x40021038u)
#define D_RCC_APBENR1       D_REG32(0x4002103Cu)
#define D_RCC_APBENR2       D_REG32(0x40021040u)
#define D_SYSCFG_CFGR3      D_REG32(0x4001001Cu)                /* DMA request mapping */
#define D_DMA1_ISR          D_REG32(0x40020000u)
#define D_DMA1_IFCR         D_REG32(0x40020004u)
#define D_DMA1_CH2_CCR      D_REG32(0x4002001Cu)                /* SPI2_RX (NOR) */
#define D_DMA1_CH3_CCR      D_REG32(0x40020030u)                /* SPI1_TX (TFT) */
#define D_SPI1_BASE         0x40013000u
#define D_SPI2_BASE         0x40003800u
#define D_SPI1_DR_ADDR      0x4001300Cu
#define D_TIM14_BASE        0x40002000u
#define D_DMA1_CH2_BASE     0x4002001Cu

/* pins (see tools/notes_display.md) */
#define LCD_CS_PIN          0x8000u     /* PA15, active low */
#define LCD_SDA_PIN         0x1000u     /* PA12, SPI1 MOSI (AF0) / bit-banged 3-wire SDA */
#define LCD_SCK_PIN         0x0008u     /* PB3,  SPI1 SCK (AF0) / bit-banged clock */
#define LCD_RST_PIN         0x0010u     /* PB4,  active low */
#define LCD_DC_PIN          0x0020u     /* PB5,  low = command, high = data */
#define NOR_CS_PIN          0x0100u     /* PB8,  active low */

/* ---- HAL handle layouts (Puya HAL = STM32Cube clone) ------------------------------------------ */
typedef struct dma_handle {
    volatile uint32_t *Instance;                 /* 0x00 DMA1_ChannelX */
    uint32_t Direction, PeriphInc, MemInc;       /* 0x04 0x08 0x0C */
    uint32_t PeriphDataAlignment;                /* 0x10 */
    uint32_t MemDataAlignment;                   /* 0x14 */
    uint32_t Mode, Priority;                     /* 0x18 0x1C */
    uint8_t  Lock;                               /* 0x20 */
    volatile uint8_t State;                      /* 0x21 */
    uint8_t  _pad[2];
    void    *Parent;                             /* 0x24 */
    void    *XferCpltCallback;                   /* 0x28 */
    void    *XferHalfCpltCallback;               /* 0x2C */
    void    *XferErrorCallback;                  /* 0x30 */
    void    *XferAbortCallback;                  /* 0x34 */
    volatile uint32_t ErrorCode;                 /* 0x38 */
    void    *DmaBaseAddress;                     /* 0x3C */
    uint32_t ChannelIndex;                       /* 0x40 */
} dma_handle_t;                                  /* 0x44 */

typedef struct spi_handle {
    SPI_TypeDef *Instance;                       /* 0x00 */
    uint32_t Mode;                               /* 0x04 0x104 = master */
    uint32_t Direction;                          /* 0x08 0 = 2 lines, 0x400 = RX only */
    uint32_t DataSize;                           /* 0x0C 0x700 = 8 bit, 0xF00 = 16 bit */
    uint32_t CLKPolarity, CLKPhase;              /* 0x10 0x14 */
    uint32_t NSS;                                /* 0x18 0x200 = software */
    uint32_t BaudRatePrescaler;                  /* 0x1C 0 = /2, 8 = /4 */
    uint32_t FirstBit;                           /* 0x20 */
    uint32_t SlaveFastMode;                      /* 0x24 */
    uint8_t *pTxBuffPtr;                         /* 0x28 */
    uint16_t TxXferSize;                         /* 0x2C */
    volatile uint16_t TxXferCount;               /* 0x2E */
    uint8_t *pRxBuffPtr;                         /* 0x30 */
    uint16_t RxXferSize;                         /* 0x34 */
    volatile uint16_t RxXferCount;               /* 0x36 */
    void    *RxISR, *TxISR;                      /* 0x38 0x3C */
    dma_handle_t *hdmatx;                        /* 0x40 */
    dma_handle_t *hdmarx;                        /* 0x44 */
    uint8_t  Lock;                               /* 0x48 */
    volatile uint8_t State;                      /* 0x49 1 = READY */
    uint8_t  _pad[2];
    volatile uint32_t ErrorCode;                 /* 0x4C */
} spi_handle_t;                                  /* 0x50 */

typedef struct {
    void    *Instance;                           /* 0x00 */
    uint32_t Prescaler, CounterMode, Period;     /* 0x04 0x08 0x0C */
    uint32_t ClockDivision, RepetitionCounter;   /* 0x10 0x14 */
    uint32_t AutoReloadPreload;                  /* 0x18 */
} tim_base_t;                                    /* head of TIM_HandleTypeDef */

typedef struct {
    uint32_t OCMode, Pulse, OCPolarity, OCNPolarity, OCFastMode, OCIdleState, OCNIdleState;
} tim_oc_t;

typedef struct {
    uint32_t TypeErase, PageAddress, NbPages, SectorAddress, NbSectors;
} flash_erase_t;

/* one entry of the ROM asset tables at 0x0800B1B4..0x0800B2CB: dims are partly stale, the
 * drawing code uses its own constants; addr is a byte address in the P25Q16 */
typedef struct { uint16_t w, h; uint32_t addr; } asset_t;

/* ROM tables (labels in src/fw.S) */
extern const asset_t L_0800b1b4[5];   /* top bar segments, lit, colour A   (g_theme == 0) */
extern const asset_t L_0800b1dc[5];   /* top bar segments, lit, colour B   (g_theme != 0) */
extern const asset_t L_0800b204[5];   /* top bar segments, unlit */
extern const asset_t L_0800b22c[5];   /* bottom bar segments, lit, colour A */
extern const asset_t L_0800b254[5];   /* bottom bar segments, lit, colour B */
extern const asset_t L_0800b27c[5];   /* bottom bar segments, unlit */
extern const asset_t L_0800b2a4[5];   /* 32x62 digit / icon sprites */
extern const uint16_t L_0800c000[];   /* 60x32 RGB565 image kept in MCU flash */

/* ---- handles and RAM, correctly typed ------------------------------------------------------- */
#define HSPI1               ((spi_handle_t *)0x20000964u)
#define HSPI2               ((spi_handle_t *)0x200009F8u)
#define HDMA_SPI2           ((dma_handle_t *)0x20000A48u)
#define HTIM14              ((tim_base_t *)0x20000508u)
#define TIM14_OC            ((tim_oc_t *)0x20000548u)     /* static OC config struct */
#define CFG_RAM             ((volatile uint32_t *)0x20000CB0u)   /* 128-byte config image */
#define CFG_FLASH           ((const volatile uint32_t *)0x0800FF00u)

#define g_dma23_spurious    FW_U32(0x200000CC)  /* DMA ch2/3 IRQ with neither TC flag set */
#define g_lcd_flags         FW_U8(0x200000D9)   /* bit2: juice bar needs a refresh */
#define g_ui_flags          FW_U8(0x200000DA)   /* bit1 home drawn, bit6 backlight hold, bit7 blink phase */
#define g_dirty_flags       FW_U8(0x200000DB)   /* bit5 cleared when the LCD init completes */
#define g_disp_flags        FW_U8(0x200000DD)   /* bit1 bg drawn, bit2 backlight on, bit3 timer arm */
#define g_d6                FW_U8(0x200000D6)
#define g_d5                FW_U8(0x200000D5)
#define g_fc_timer          FW_U32(0x200000FC)
#define g_f9                FW_U8(0x200000F9)
#define g_anim_full_idx     FW_U8(0x20000108)   /* 80x160 animation frame 0..23 */
#define g_anim_full_div     FW_U8(0x20000109)   /* tick divider for it (frame every 5) */
#define g_puff_slow         FW_U8(0x2000010A)   /* puff animation slow-down, +1 per 2 frames */
#define g_puff_sub          FW_U8(0x2000010B)
#define g_puff_idx          FW_U8(0x2000010C)   /* 54x124 animation frame 0..23 */
#define g_puff_tick         FW_U8(0x2000010D)
#define g_blink_cnt         FW_U16(0x20000110)
#define g_bl_level          FW_U8(0x20000142)   /* backlight brightness 0..100 */
#define g_bl_level_min      FW_U8(0x20000143)
#define g_lcd_init_state    FW_U8(0x20000151)   /* non-blocking LCD bring-up state 0..13 */
#define g_lcd_init_ms       FW_U16(0x20000152)  /* ms in the current state (counted elsewhere) */
#define g_panel_type        FW_U8(0x20000154)   /* 0/1 NV3023-class, 2 ST7735S-class */
#define g_panel_id          FW_PTR(volatile uint8_t, 0x20000155)  /* 3 ID bytes read by fn_0800aacc */
#define g_rc0               FW_U8(0x200001C0)
#define g_batt_bars         FW_U8(0x200001F8)   /* top bar level */
#define g_juice_bars        FW_U8(0x200001F9)   /* last drawn juice level */
#define g_idle_ticks        FW_U16(0x20000200)
#define g_led_duty          FW_U16(0x2000021A)
#define g_usage             FW_U32(0x2000021C)  /* consumption accumulator (saved to flash) */
#define g_usage_saved       FW_U32(0x20000220)
#define g_theme             FW_U8(0x20000228)   /* selects colour set A / B */
#define g_bl_duty           FW_U16(0x2000023E)  /* TIM14 CCR1 */

/* ---- this module ------------------------------------------------------------------------------ */
void cfg_blank_check(void);
void cfg_erase_page(void);
void cfg_program(void);
void cfg_verify(void);
void fn_08000f70(volatile uint32_t *tim, uint32_t ccr1);
void fn_080013e0(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t colour);
void fn_0800146c(void);
void fn_080014b0(void);
uint8_t fn_0800167c(void);
void fn_08001960(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
void DMA1_Channel2_3_IRQHandler(void);
void fn_08001bf4(uint32_t idx);
void fn_08001c14(int32_t level);
void fn_08002090(int32_t level);
void fn_080024f0(void);
void fn_08002854(void);
void fn_08002fbc(void);
void fn_08003074(void);
void gpio_clr(GPIO_TypeDef *port, uint32_t mask);
void gpio_set(GPIO_TypeDef *port, uint32_t mask);
void fn_080054c4(spi_handle_t *h);
void fn_0800636c(uint32_t idx);
void fn_0800638c(void);
void fn_08006428(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t colour);
void fn_080065dc(void);
void nor_read(volatile void *dst, uint32_t addr, uint32_t len);
void fn_08006914(void);
void spi_init_variant_(uint32_t sixteen_bit);
void fn_080069c4(uint32_t cmd);
void fn_08006a10(uint32_t data);
void fn_08006ad0(void);
void fn_080072e4(void);
void fn_080075a8(void);
void fn_08007648(void *dst, uint32_t addr, uint32_t len);
void fn_0800791c(void);
void fn_08007ab0(void);
void fn_08007b8c(void);
void fn_08007bec(void);
uint8_t fn_08007ff0(void);
void fn_08008244(uint32_t duty);
void fn_080085c4(void);
void fn_08008798(void);
void fn_080088d4(void);
void delay_unit(void);
void fn_0800907c(void);
void fn_080090a0(uint32_t byte);
void fn_08009ad4(void);
void blit_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t nor_addr);
void fn_08009cc8(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void *img);
void fn_08009d38(void);
void fn_08009dc8(void);
void fn_0800a4cc(void);
void fn_0800a4e0(void);
void fn_0800aacc(uint32_t cmd);
void fn_0800ad18(void *dst, uint32_t addr, uint32_t len);
void fn_0800ad2c(void);
void fn_0800ad58(void);

/* ---- externals: Puya HAL kept in asm ------------------------------------------------------- */
HAL_StatusTypeDef HAL_SPI_Init(spi_handle_t *h);
HAL_StatusTypeDef HAL_SPI_DeInit(spi_handle_t *h);
HAL_StatusTypeDef HAL_SPI_Transmit(spi_handle_t *h, uint8_t *p, uint16_t n, uint32_t timeout);
HAL_StatusTypeDef HAL_SPI_Transmit_DMA(spi_handle_t *h, const void *p, uint16_t n);     /* HAL_SPI_Transmit_DMA */
HAL_StatusTypeDef HAL_SPI_Receive_DMA(spi_handle_t *h, volatile void *p, uint16_t n); /* HAL_SPI_Receive_DMA */
HAL_StatusTypeDef HAL_SPI_TransmitReceive_DMA(spi_handle_t *h, void *tx, void *rx, uint16_t n); /* HAL_SPI_TransmitReceive_DMA */
/* HAL_DMA_Start_IT(handle, src, dst, n): prototype in fw.h */
HAL_StatusTypeDef HAL_TIM_PWM_Init(void *htim);                                     /* HAL_TIM_PWM_Init */

/* ---- externals: other modules --------------------------------------------------------------- */
void delay_loop(uint32_t n);                       /* n x delay_unit */
void fn_08006448(uint32_t a, uint32_t b, uint32_t mode);   /* SPI1 TX DMA (ch3) set-up; mode 1 = fixed
                                                      source (fill), 2 = incrementing */
void fn_080072b0(void);                            /* NVIC_SystemReset copy, no return */
void fn_08009c20(uint32_t ms);                     /* blocking ms delay (TIM16 counts it down) */
void fn_080066bc(void);                            /* SPI1 MspInit: PB3/PB4/PB5, PA15 ... */
void spi1_enable_(void);
void fn_08008230(uint32_t duty);                   /* TIM3 status-LED duty */
void fn_08002074(uint32_t level);                  /* top bar if g_disp_flags bit1 */
void fn_0800270c(void);                            /* backlight off */
