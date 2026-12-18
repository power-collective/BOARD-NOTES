/* lcd.h -- 128x160 RGB565 TFT (NV3023-class) on SPI1 + DMA, and image blits from the external SPI NOR (SPI2).
 * XD0011_NTMB (N32G031). See src/lcd.c and tools/notes_lcd.md. */
#pragma once
#include <stdint.h>
#include "n32g031.h"
#include "fw_ram.h"

/* Panel wiring (lcd_ctl_pins_init / lcd_spi_pins_init / lcd_hw_reset / lcd_spi_shutdown) */
#define LCD_PORT_CTL      GPIOB
#define LCD_PIN_SCK       GPIO_PIN_3     /* PB3: SPI1_SCK  (AF0) */
#define LCD_PIN_MOSI      GPIO_PIN_5     /* PB5: SPI1_MOSI (AF0); no MISO, the panel is write-only */
#define LCD_PIN_RST       GPIO_PIN_6     /* PB6: panel RESET, active low */
#define LCD_PIN_DC        GPIO_PIN_7     /* PB7: D/C (RS), low = command, high = parameter/pixels */
#define LCD_PORT_CS       GPIOA
#define LCD_PIN_CS        GPIO_PIN_15    /* PA15: panel CS, active low (software GPIO, not SPI NSS) */
#define XFLASH_PORT_CS    GPIOA
#define XFLASH_PIN_CS     GPIO_PIN_8     /* PA8: external SPI NOR CS#, active low */

#define LCD_W             128            /* full-screen fills/frames are 0x80 x 0xA0; no column/row offset */
#define LCD_H             160

/* lcd_dma_tx transfer modes (DMA CH5 -> SPI1 DAT) */
#define LCD_DMA_BYTE      0  /* one byte, memory fixed (command/parameter byte) */
#define LCD_DMA_FILL16    1  /* halfword, memory fixed: repeat one RGB565 value (SPI1 in 16-bit mode) */
#define LCD_DMA_PREP      2  /* byte, memory incrementing, configured but NOT started (ping-pong blit) */
#define LCD_DMA_STREAM    3  /* byte, memory incrementing: stream a byte buffer from MCU memory */

/* Sprite descriptor (rodata tables at 0x08007CC8..0x08007E87): 8 bytes */
typedef struct {
    uint16_t w;          /* pixels */
    uint16_t h;          /* pixels */
    uint32_t addr;       /* byte address in the SPI NOR; image = w*h RGB565 big-endian, row-major */
} lcd_sprite_t;

/* SRAM used by this module (stock fixed addresses) */
#define g_busy_timeout_ms   FW_U16(0x2000005C)   /* bus watchdog: cleared before every DMA/SPI poll; >80 -> reset */
#define g_fill_nchunks      FW_U32(0x20000074)   /* fill: full 0xFFFF-unit DMA chunks */
#define g_fill_chunk        FW_U32(0x20000078)   /* fill: chunk size 0xFFFF (read back as u16) */
#define g_fill_rest         FW_U32(0x2000007C)   /* fill: remainder units */
#define g_fill_src          FW_U32(0x20000080)   /* fill: pointer to the colour buffer (always 0x20000084) */
#define g_fill_color        FW_U8 (0x20000084)   /* fill colour {lo, hi, lo, hi} at 0x84..0x87 */
#define LCD_FILL_COLOR      0x20000084u
#define g_xflash_half       FW_U32(0x200000B4)   /* ping-pong half 0/1; persists between blits */
#define g_xflash_total      FW_U32(0x200000B8)   /* blit: total bytes (w*h*2) */
#define g_xflash_done       FW_U32(0x200000BC)   /* blit: bytes sent so far */
#define g_xflash_chunk      FW_U32(0x200000C0)   /* blit: current chunk (<= 512) */
#define g_xflash_blit_done  FW_U32(0x200000C4)   /* 0 while a blit runs, 1 when finished */
#define XFLASH_DUMMY_TX     0x200000C8u          /* byte clocked out on SPI2 MOSI by DMA CH4 during reads */
#define XFLASH_BUF          0x20000D7Au          /* 2 x 512-byte ping-pong buffer 0x20000D7A..0x20001179 */
#define XFLASH_CHUNK        0x200u

/* Vendor library functions that have no name in fw_m1.S yet (proposed in tools/proposed_lcd.txt) */
void       fnm1_080019b4(uint32_t flag, DMA_Module *dma);      /* DMA_ClearFlag */
void       fnm1_080019b8(uint32_t flag, DMA_Module *dma);      /* DMA_ClrIntPendingBit */
FlagStatus fnm1_08001d40(uint32_t flag, DMA_Module *dma);      /* DMA_GetFlagStatus, MODIFIED: reset if g_busy_timeout_ms > 80 */
FlagStatus fnm1_080049a4(SPI_Module *spi, uint16_t flag);      /* SPI_I2S_GetStatus, MODIFIED: same watchdog */

/* Externals (other modules) */
extern void    wait_ms(uint32_t ms);
extern uint8_t fnm1_08001664(void);          /* juice level 0..6 from the usage counter (sys) */
extern void    fnm1_080020ac(uint32_t idx);  /* draws sprite idx of table 0x08007D30 at (0x54, 3) (ui) */
extern void    fnm1_08005148(void);          /* clears the animation counters ram_026/ram_027 */
extern void    fnm1_08003e74(void);          /* backlight / screen-on step (fire) */
extern void    ui_enter_screen(void);
extern const lcd_sprite_t Lm1_08007d68[];    /* 7 x 40x38 at (0x54, 0x2D), indexed by juice level */
extern const lcd_sprite_t Lm1_08007da0[];    /* 2 x 43x36 at (4, 0x79), indexed by ram_0dc */
extern const lcd_sprite_t Lm1_08007db0[];    /* 2 x 75x80 at (4, 3), indexed by ram_140 */
extern const lcd_sprite_t Lm1_08007dc0[];    /* 2 x 72x36 at (0x34, 0x79), indexed by ram_140 */
extern const uint8_t      Lm1_08007fd4[];    /* 60x32 RGB565 bitmap in MCU flash */

/* lcd.c -- stock symbol names are kept (the asm and the REPLACES line use them); readable aliases below */
#define lcd_set_window          fnm1_08001938
#define delay_short             fnm1_08001dfa
#define lcd_draw_level_icon     fnm1_08001ff0
#define lcd_draw_dc_icon        fnm1_08002018
#define lcd_draw_mode_icons     fnm1_0800204c
#define lcd_draw_home           fnm1_08002f8c
#define lcd_hw_reset            fnm1_0800324c
#define lcd_write_cmd           fnm1_080034ac
#define lcd_write_data          fnm1_080034cc
#define lcd_anim_step_flag      fnm1_08004df4
#define lcd_wait_idle           fnm1_08005b2c
#define lcd_draw_bitmap         fnm1_080065c4
#define lcd_draw_bitmap_b       fnm1_08006600
#define lcd_draw_version_bitmap fnm1_0800663c
#define lcd_anim_step           fnm1_080066c8
#define pc14_debounce           fnm1_080067c4
#define pc15_debounce           fnm1_08007010
#define ui_event_task           fnm1_08007900
#define DMA_ClearFlag_          fnm1_080019b4
#define DMA_ClrIntPendingBit_   fnm1_080019b8
#define DMA_GetFlagStatus_      fnm1_08001d40
#define SPI_I2S_GetStatus_      fnm1_080049a4

void     fnm1_08001938(uint32_t x, uint32_t y, uint32_t w, uint32_t h);   /* lcd_set_window */
void     DMA_Channel3_4_IRQHandler(void);
void     lcd_blit_xflash(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const lcd_sprite_t *spr);
void     fnm1_08001dfa(uint32_t n);                                       /* delay_short */
void     fnm1_08001ff0(uint32_t level);                                   /* lcd_draw_level_icon */
void     fnm1_08002018(void);                                             /* lcd_draw_dc_icon */
void     fnm1_0800204c(void);                                             /* lcd_draw_mode_icons */
uint32_t lcd_spi_busy(void);
uint32_t lcd_spi_tx_pending(void);
void     fnm1_08002f8c(void);                                             /* lcd_draw_home */
void     lcd_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void     lcd_dma_tx(uint32_t src, uint32_t count, uint32_t mode);
void     fnm1_0800324c(void);                                             /* lcd_hw_reset */
void     lcd_ctl_pins_init(void);
void     lcd_spi_pins_init(void);
void     lcd_spi_shutdown(void);
void     lcd_spi_init(void);
void     lcd_spi_config(uint32_t sixteen_bit);
void     lcd_write_bytes(uint32_t src, uint32_t nbytes);
void     fnm1_080034ac(uint32_t cmd);                                     /* lcd_write_cmd */
void     fnm1_080034cc(uint32_t data);                                    /* lcd_write_data */
void     xflash_dma_setup(uint32_t buf, uint32_t size, uint32_t pingpong);
void     fnm1_08004df4(void);                                             /* lcd_anim_step_flag */
uint32_t fnm1_08005b2c(void);                                             /* lcd_wait_idle */
void     lcd_dma_wait(void);
void     lcd_draw_xflash(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t addr);
void     fnm1_080065c4(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void *bitmap); /* lcd_draw_bitmap */
void     fnm1_08006600(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void *bitmap); /* lcd_draw_bitmap_b */
void     fnm1_0800663c(void);                                             /* lcd_draw_version_bitmap */
void     fnm1_080066c8(void);                                             /* lcd_anim_step */
void     fnm1_080067c4(void);                                             /* pc14_debounce */
void     fnm1_08007010(void);                                             /* pc15_debounce */
void     fnm1_08007900(void);                                             /* ui_event_task */
