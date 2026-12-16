/*
 * display.h -- PLS916H 144-channel LED-array driver: wire protocol constants and the stock
 * configuration structures (see src/display.c for the protocol description).
 */
#pragma once
#include <stdint.h>

/* ---- wire protocol ---------------------------------------------------------------------- */
#define PLS_SYNC0           0x5Au      /* every marker starts 5A FF                           */
#define PLS_SYNC1           0xFFu
#define PLS_MARK_SUM_ADD    0x59u      /* marker checksum = 5A + FF + id (mod 256) = id + 0x59 */
#define PLS_CHUNK           16u        /* data bytes sent per pls_tick() call                 */

/* Marker command ids (low nibble of the marker id byte). */
enum pls_cmd {
    PLS_CMD_CONFIG = 1,                /* followed by 4 config bytes + sum8                   */
    PLS_CMD_DATA   = 2,                /* followed by (size_code+1)*16 data bytes + sum8      */
    PLS_CMD_END    = 4,                /* end of frame; followed by the CLK latch pulse       */
};

/*
 * Unpacked driver configuration, 21 bytes at 0x20000510 (written only by pls_cfg_defaults,
 * except .last_cmd). Fields are one value per byte; pls_cfg_pack_* fold them into the four
 * bytes actually sent after the CONFIG marker. Meaning of most bits is not known (no datasheet);
 * the names give their position in the packed bytes, the comment gives the stock default.
 */
typedef struct {
    uint8_t chip_id;       /* +0x00 = 0   high nibble of every marker id byte                 */
    uint8_t last_cmd;      /* +0x01 = 1   low nibble of the last marker sent (pls_send_marker) */
    uint8_t size_code;     /* +0x02 = 8   frame = (size_code+1)*16 = 144 data bytes; cfg1 b2.. */
    uint8_t c1_b0;         /* +0x03 = 1   cfg1 bit0; when 0, pls_fill() also sends an END mark */
    uint8_t c1_b1;         /* +0x04 = 0   cfg1 bit1                                           */
    uint8_t c1_b7;         /* +0x05 = 0   cfg1 bit7                                           */
    uint8_t c2_b4;         /* +0x06 = 3   cfg2 bits4..5 (2-bit field)                         */
    uint8_t c2_b3;         /* +0x07 = 1   cfg2 bit3                                           */
    uint8_t c2_b2;         /* +0x08 = 1   cfg2 bit2                                           */
    uint8_t c2_b0;         /* +0x09 = 1   cfg2 bits0..1                                       */
    uint8_t c2_b6;         /* +0x0A = 0   cfg2 bit6                                           */
    uint8_t c2_b7;         /* +0x0B = 0   cfg2 bit7                                           */
    uint8_t c0;            /* +0x0C = 0x24 cfg0, whole byte (global current/brightness?)      */
    uint8_t c3_b[8];       /* +0x0D..0x14 = 0,0,0,0,0,0,0,1  cfg3 bits 7..0 (c3_b[0] = bit7)  */
} pls_cfg_t;               /* 21 bytes, 0x20000510..0x20000524; frame buffer follows at 0x525 */

#define PLS_CFG             (*(volatile pls_cfg_t *)0x20000510)
#define PLS_FRAME_MAX       144u       /* stock frame buffer size at 0x20000525               */
