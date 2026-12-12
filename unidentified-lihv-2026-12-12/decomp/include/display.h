/*
 * display.h -- PLS916H 144-channel LED driver of the unidentified LiHV board: wire protocol
 * constants, the stock configuration structure, frame buffer and driver state (src/display.c).
 *
 * Same driver code as BD0053 (bytes match modulo addresses), but bit-banged on GPIOB:
 *   PB6 = CLK, PB7 = DIN (one data line; BD0053 mirrored DIN onto a second pin, this board does not).
 */
#pragma once
#include <stdint.h>

/* ---- wire protocol ---------------------------------------------------------------------- */
#define PLS_SYNC0           0x5Au      /* every marker starts 5A FF                           */
#define PLS_SYNC1           0xFFu
#define PLS_MARK_SUM_ADD    0x59u      /* marker checksum = 5A + FF + id (mod 256) = id + 0x59 */
#define PLS_CHUNK           16u        /* data bytes sent per pls_tick() call                 */
#define PLS_PIN_CLK         (1u << 6)  /* PB6 */
#define PLS_PIN_DIN         (1u << 7)  /* PB7 */

/* Marker command ids (low nibble of the marker id byte). */
enum pls_cmd {
    PLS_CMD_CONFIG = 1,                /* followed by 4 config bytes + sum8                   */
    PLS_CMD_DATA   = 2,                /* followed by (size_code+1)*16 data bytes + sum8      */
    PLS_CMD_END    = 4,                /* end of frame; followed by the CLK latch pulse       */
};

/*
 * Unpacked driver configuration, 21 bytes at 0x20000A50 (written only by pls_cfg_defaults,
 * except .last_cmd). Identical layout and defaults to BD0053; packed: 24 21 3D 01 (sum 83).
 */
typedef struct {
    uint8_t chip_id;       /* +0x00 = 0   high nibble of every marker id byte                 */
    uint8_t last_cmd;      /* +0x01 = 1   low nibble of the last marker sent (pls_send_marker) */
    uint8_t size_code;     /* +0x02 = 8   frame = (size_code+1)*16 = 144 data bytes; cfg1 b2.. */
    uint8_t c1_b0;         /* +0x03 = 1   cfg1 bit0; when 0, pls_fill() also sends an END mark */
    uint8_t c1_b1;         /* +0x04 = 0   cfg1 bit1                                           */
    uint8_t c1_b7;         /* +0x05 = 0   cfg1 bit7                                           */
    uint8_t c2_b4;         /* +0x06 = 3   cfg2 bits4..5                                       */
    uint8_t c2_b3;         /* +0x07 = 1   cfg2 bit3                                           */
    uint8_t c2_b2;         /* +0x08 = 1   cfg2 bit2                                           */
    uint8_t c2_b0;         /* +0x09 = 1   cfg2 bits0..1                                       */
    uint8_t c2_b6;         /* +0x0A = 0   cfg2 bit6                                           */
    uint8_t c2_b7;         /* +0x0B = 0   cfg2 bit7                                           */
    uint8_t c0;            /* +0x0C = 0x24 cfg0, whole byte (global current/brightness?)      */
    uint8_t c3_b[8];       /* +0x0D..0x14 = 0,0,0,0,0,0,0,1  cfg3 bits 7..0 (c3_b[0] = bit7)  */
} pls_cfg_t;               /* 21 bytes, 0x20000A50..0x20000A64; frame buffer follows at 0xA65 */

#define PLS_CFG             (*(volatile pls_cfg_t *)0x20000A50)
#define PLS_FRAME_MAX       144u                               /* stock buffer size            */
#define g_pls_frame         ((volatile uint8_t *)0x20000A65)    /* [144] one byte per channel   */
#define g_pls_tx_pos        FW_U8(0x2000021A)   /* next data byte to send (0 = start of frame) */
#define g_pls_tx_sum        FW_U8(0x2000021B)   /* running sum8 of the data bytes sent         */
#define g_pls_cfg_packed    ((volatile uint8_t *)0x2000073C)    /* [4] packed config bytes      */

/* ---- driver functions (src/display.c) ------------------------------------------------------ */
void    fn_08000a90(uint32_t level);           /* pls_clk_write: PB6 = level != 0 (HAL)       */
void    fn_08000ab4(uint32_t level);           /* pls_din_write: PB7 = level != 0 (HAL)       */
void    pls_latch_delay(void);
void    pls_cfg_defaults(void);
void    pls_fill(uint8_t value);
void    fn_08005698(void);                     /* pls_tick: next 16-byte chunk of the frame   */
void    pls_init(void);
void    fn_080056d8(uint8_t b);                /* pls_send_byte: 8 bits MSB first             */
void    pls_send_marker(uint8_t cmd);
void    pls_send_chunk(const volatile uint8_t *frame);
void    pls_send_config(void);
void    pls_cfg_pack0(void);
void    pls_cfg_pack1(void);
void    pls_cfg_pack2(void);
void    pls_cfg_pack3(void);
void    fn_08001a10(void);                     /* display_refresh: main-loop hook = pls_tick  */
