/* lcd.h -- TFT panel (80x160 RGB565) on SPI1 + pixel streaming from the external SPI NOR (SPI2), RAZ XD0007 */
#pragma once
#include <stdint.h>

/* Panel wiring (static code of lcd_ctl_pins_init / lcd_spi_pins_init / lcd_spi_shutdown) */
#define LCD_PORT_CTL      GPIOB
#define LCD_PIN_RST       GPIO_PIN_6     /* PB6: panel RESET, active low (push-pull output) */
#define LCD_PIN_DC        GPIO_PIN_7     /* PB7: D/C, low = command, high = data/pixels */
#define LCD_PIN_SCK       GPIO_PIN_3     /* PB3: SPI1_SCK  (AF0) */
#define LCD_PIN_MOSI      GPIO_PIN_5     /* PB5: SPI1_MOSI (AF0); no MISO */
#define LCD_PORT_CS       GPIOA
#define LCD_PIN_CS        GPIO_PIN_15    /* PA15: panel CS, active low (GPIO output, not SPI NSS) */
#define XFLASH_PORT_CS    GPIOA
#define XFLASH_PIN_CS     GPIO_PIN_8     /* PA8: external SPI NOR CS, active low */

#define LCD_COL_OFFSET    24             /* CASET adds 24 to x (80 visible columns at 24..103) */
#define LCD_W             80
#define LCD_H             160

/* lcd_dma_tx transfer modes (DMA CH5 -> SPI1 DAT) */
#define LCD_DMA_BYTE      0  /* one byte, memory address fixed (command/parameter byte) */
#define LCD_DMA_FILL16    1  /* halfword, memory fixed: repeat one RGB565 value (SPI1 in 16-bit mode) */
#define LCD_DMA_PREP      2  /* byte, memory incrementing, channel configured but NOT started (ping-pong blit) */
#define LCD_DMA_STREAM    3  /* byte, memory incrementing: stream a byte buffer (bitmap in MCU flash) */

/* Sprite descriptor in rodata (tables ui_batt_icons, ui_juice_icons, ui_backgrounds): 8 bytes */
typedef struct {
    uint16_t w;          /* pixels */
    uint16_t h;          /* pixels */
    uint32_t addr;       /* byte address in the external SPI NOR; image = w*h RGB565, big-endian, row-major */
} lcd_sprite_t;

#define XFLASH_BUF        0x2000022Cu   /* 2 x 512-byte ping-pong buffer for flash -> LCD blits */
#define XFLASH_CHUNK      0x200u
#define XFLASH_DUMMY_TX   0x20000110u   /* fixed byte clocked out on SPI2 MOSI while reading (DMA CH4) */
#define LCD_FILL_COLOR    0x200000CCu   /* 4-byte fill colour buffer {lo,hi,lo,hi} */

/* replaced functions (names are renamed centrally later) */
void     lcd_set_window(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
void     lcd_blit_xflash(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const lcd_sprite_t *spr);
void     delay_short(uint32_t n);
void     lcd_init_regs(void);
void     lcd_power_on_blocking(void);
void     lcd_power_on_step(void);
uint32_t lcd_spi_busy(void);
uint32_t lcd_spi_tx_pending(void);
void     lcd_power_on_task(void);
void     lcd_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void     lcd_dma_tx(uint32_t src, uint32_t count, uint32_t mode);
void     lcd_ctl_pins_init(void);
void     lcd_spi_pins_init(void);
void     lcd_spi_shutdown(void);
void     lcd_spi_init(void);
void     lcd_spi_config(uint32_t sixteen_bit);
void     lcd_write_bytes(uint32_t src, uint32_t nbytes);
void     lcd_write_cmd(uint32_t cmd);
void     lcd_write_data(uint32_t data);
void     xflash_dma_setup(uint32_t buf, uint32_t size, uint32_t pingpong);
uint32_t lcd_wait_idle(void);
void     lcd_dma_wait(void);
void     lcd_draw_xflash(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t addr);
void     lcd_draw_bitmap(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void *bitmap);
void     lcd_draw_version_bitmap(void);
void     DMA_Channel3_4_IRQHandler(void);
