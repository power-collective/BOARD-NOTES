/*
 * display.h -- Geekbar Clio Platinum TFT drawing path: NV3023-class 80x160 RGB565 panel on SPI1,
 * pixel data streamed from an external SPI-NOR asset flash on SPI2 (see src/display.c and
 * tools/notes_display.md for the pipeline).
 *
 * Correctly typed views of the stock RAM structures used by this module (fw_ram.h only has
 * first-access widths for them).
 */
#pragma once
#include <stdint.h>
#include "fw.h"

/* ---- pins ------------------------------------------------------------------------------- */
#define LCD_CS_PORT        GPIOA
#define LCD_CS_PIN         (1u << 15)   /* PA15: LCD chip select, low for a whole command/data frame */
#define LCD_DC_PORT        GPIOB
#define LCD_DC_PIN         (1u << 5)    /* PB5:  LCD D/C, low = command byte, high = parameters / pixels */
#define LCD_RST_PORT       GPIOB
#define LCD_RST_PIN        (1u << 4)    /* PB4:  LCD reset (1-0-1 pulse in lcd_init)               */
#define LCD_BL_PORT        GPIOA
#define LCD_BL_PIN         (1u << 4)    /* PA4:  backlight / panel supply enable (bl_on)           */
#define FLASH_CS_PORT      GPIOB
#define FLASH_CS_PIN       (1u << 8)    /* PB8:  external asset flash chip select (SPI2)           */

/* ---- NV3023 / ST77xx command bytes used here --------------------------------------------- */
#define LCD_CASET          0x2Au
#define LCD_RASET          0x2Bu
#define LCD_RAMWR          0x2Cu
#define LCD_COL_OFFSET     0x18u        /* 80-wide glass on a 132-column controller: +24 columns  */
#define LCD_CLEAR_ROWS     160u         /* lcd_clear always streams 160 x 160 bytes = 25600 bytes  */
#define LCD_CLEAR_COLS     160u

/* ---- SPI-NOR command used by the asset reader ------------------------------------------ */
#define NOR_CMD_READ       0x03u

/* ---- rectangle descriptor and queue ------------------------------------------------------ */
/* One queued drawing job: a window on the panel plus the external-flash address of its pixels. */
typedef struct {
    uint16_t x, y, w, h;          /* window in panel pixels (x before the +24 column offset)     */
    uint32_t nbytes;              /* w * h * 2: bytes to stream into RAMWR                      */
    uint32_t addr;                /* 24-bit byte address of the RGB565 pixels in the SPI NOR    */
} rect_t;                         /* 16 bytes */

/* Ring buffer of rect_t, 60 entries. Allocated at 0x20000C04 (RECT_QUEUE_PTR points at it). */
#define RECT_QUEUE_CAP     60u
typedef struct {
    uint32_t head;                /* +0x00 read index                                          */
    uint32_t tail;                /* +0x04 write index                                         */
    uint32_t full;                /* +0x08 1 when head == tail because the queue is full       */
    uint32_t cap;                 /* +0x0C capacity (60)                                       */
    rect_t   item[RECT_QUEUE_CAP];/* +0x10 ... (976 bytes in all)                              */
} rect_queue_t;

#define RECT_QUEUE_PTR     (*(rect_queue_t * volatile *)0x2000042C)   /* = (rect_queue_t *)0x20000C04 after clocks_init */
#define RECT_QUEUE_STORAGE ((rect_queue_t *)0x20000C04)
#define RECT_SCRATCH       (*(volatile rect_t *)0x20000BE4)   /* descriptor being built by fill_rect */
#define RECT_SCRATCH_W     ((volatile uint32_t *)0x20000BE4)  /* the same, as the 4 words pushed */
#define RECT_CURRENT       (*(volatile rect_t *)0x20000BF4)   /* descriptor popped by fn_080028c4 */
#define g_last_asset_addr  FW_U32(0x20000434)                  /* fill_rect: last address queued (fw_ram.h: g_rect_idx) */

/* ---- Puya HAL SPI handle (same layout as STM32 HAL): the app pokes .State -------------- */
typedef struct {
    SPI_TypeDef *Instance;        /* +0x00 */
    uint32_t Mode;                /* +0x04  0x104 = master                                   */
    uint32_t Direction;           /* +0x08  0 = 2 lines                                      */
    uint32_t DataSize;            /* +0x0C  0x700 = 8 bit                                    */
    uint32_t CLKPolarity;         /* +0x10 */
    uint32_t CLKPhase;            /* +0x14 */
    uint32_t NSS;                 /* +0x18  0x200 = software                                 */
    uint32_t BaudRatePrescaler;   /* +0x1C  0 = /2 (SPI1), 8 = /4 (SPI2)                     */
    uint32_t FirstBit;            /* +0x20  0 = MSB                                          */
    uint32_t SlaveFastMode;       /* +0x24 */
    uint8_t *pTxBuffPtr;          /* +0x28 */
    uint16_t TxXferSize;          /* +0x2C */
    uint16_t TxXferCount;         /* +0x2E */
    uint8_t *pRxBuffPtr;          /* +0x30 */
    uint16_t RxXferSize;          /* +0x34 */
    uint16_t RxXferCount;         /* +0x36 */
    void    *RxISR;               /* +0x38 */
    void    *TxISR;               /* +0x3C */
    void    *hdmatx;              /* +0x40 */
    void    *hdmarx;              /* +0x44 */
    uint8_t  Lock;                /* +0x48 */
    uint8_t  State;               /* +0x49  1 = HAL_SPI_STATE_READY                          */
    uint8_t  pad[2];
    uint32_t ErrorCode;           /* +0x4C */
} spi_handle_t;                   /* 0x50 bytes */

#define HAL_SPI_STATE_READY 1u
#define SPI_MODE_MASTER     0x104u
#define SPI_DATASIZE_8BIT   0x700u
#define SPI_NSS_SOFT        0x200u
#define SPI_BAUD_DIV2       0x0u
#define SPI_BAUD_DIV4       0x8u

#define HSPI1  ((volatile spi_handle_t *)0x20000FD4)   /* display bus                          */
#define HSPI2  ((volatile spi_handle_t *)0x20001578)   /* asset flash bus (fw_ram.h: h_spi2_or_dma_) */

/* ---- external asset flash (SPI2) driver state ----------------------------------------- */
#define NOR_TX_BUF   ((volatile uint8_t *)0x20001378)   /* 256 B: command + address sent to the NOR */
#define NOR_RX_BUF   ((volatile uint8_t *)0x20001478)   /* 256 B: bytes clocked in meanwhile (ignored) */
#define NOR_RD_BUF   ((void *)0x20001668)                /* 256 B: read buffer argument, unused by the DMA path */

typedef struct {
    uint32_t unk0;                /* +0x00  = 0                                               */
    uint32_t addr_mask;           /* +0x04  = 0x003FFFFF: 22-bit address space = 4 MB device */
    uint8_t  addr_bytes;          /* +0x08  = 3: address bytes after the command              */
    uint8_t  pad[3];
    uint32_t unk_c;               /* +0x0C  = 0                                               */
    uint32_t tx_len;              /* +0x10  written as u32, read back as u16 by fn_080065e4   */
    uint32_t unk_14;              /* +0x14  = 0                                               */
} nor_cfg_t;                      /* 0x18 bytes at 0x20001650 */
#define NOR_CFG   (*(volatile nor_cfg_t *)0x20001650)
#define NOR_ADDR_MASK  0x003FFFFFu

/* ---- external glyph / sprite addresses in the asset flash ----------------------------- */
#define ASSET_BAR_Y53        0x0000D5B4u   /* draw_icon: 10x13 bar sprite shown at y = 53  */
#define ASSET_BAR_Y134       0x0000D4B0u   /* draw_icon: 10x13 bar sprite shown at y = 134 */
#define ASSET_BIGDIGIT_0     0x00006400u   /* draw_digit: 10x14 digits, 0x118 bytes apart  */
#define ASSET_BIGDIGIT_STEP  0x118u
#define ASSET_DIGIT_0        0x001E5FA6u   /* draw_number: 6x11 digits, 0x84 bytes apart   */
#define ASSET_DIGIT_STEP     0x84u
#define ASSET_DIGIT_DASH     0x001E64CEu   /* draw_number: 11th 6x11 glyph (digit slot 10)  */
#define ASSET_PERCENT        0x001E5EB4u   /* draw_number: 11x11 suffix glyph               */

/* ---- this module ------------------------------------------------------------------------ */
void     spi_enable(SPI_TypeDef *spi);
uint32_t spi_busy(SPI_TypeDef *spi);
uint32_t spi_txe(SPI_TypeDef *spi);
void     spi_send(SPI_TypeDef *spi, uint32_t b);
void     fn_08005b24(uint32_t mask);                       /* RCC->APBENR2 |= mask (SPI1 clock) */
void     lcd_write_cmd(uint32_t cmd, const volatile uint8_t *params, uint32_t n);
void     lcd_write_data(uint32_t cmd);                     /* really: bare command byte, no params */
void     lcd_cmd(uint32_t cmd);
void     lcd_data(uint32_t data);
void     rgb888_to_565(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t nbytes, uint32_t addr);
void     fill_rect(int x, int y, int w, int h, uint32_t addr);
uint32_t lcd_fill_dma(rect_queue_t *q, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3);
void     fn_08006c00(rect_queue_t *q);
uint32_t fn_08006c10(const rect_queue_t *q);
uint32_t fn_08006c2a(const rect_queue_t *q);
uint32_t fn_08006c44(rect_queue_t *q, uint32_t *out);
void     fn_080028c4(void);
void     fn_0800278c(int x, int y, int w, int h, uint32_t nbytes, uint32_t addr, void *buf);
void     fn_08006584(void);
void     fn_080065ac(void *dst, uint32_t addr, uint32_t nbytes);
void     fn_080065e4(uint32_t cmd, uint32_t value, uint32_t nbytes, uint32_t keep_cs);
void     lcd_init(void);
void     lcd_clear(int x, int y, int w, int h);
void     draw_icon(int x, int y, int pct, int flag);
void     draw_digit(int x, int y, int value, int flag);
void     draw_number(int x, int y, int value, int flag);
void     fn_08002840(uint32_t unused);
void     bl_on(void);
void     spi1_init(void);
void     spi2_init(void);

/* ---- external (asm) functions this module calls ------------------------------------------ */
void delay_loop(uint32_t n);                      /* n x delay_inner                            */
void delay_inner(uint32_t ignored);               /* 44-iteration nop loop; the argument is unused */
/* fn_08004b38 = HAL_SPI_Receive_DMA; fn_08004ea8 = HAL_SPI_TransmitReceive_DMA (see proposed_display.txt) */
HAL_StatusTypeDef fn_08004b38(volatile spi_handle_t *hspi, void *rx, uint16_t size);
HAL_StatusTypeDef fn_08004ea8(volatile spi_handle_t *hspi, volatile uint8_t *tx, volatile uint8_t *rx, uint16_t size);
