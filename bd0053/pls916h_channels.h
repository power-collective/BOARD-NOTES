// BD0053_V05 / PLS916H channel map — recovered from stock firmware ROM tables.
// See bd0053_v05_channel_map.md for provenance.
//
// Channel index = byte offset into the 144-byte data section of a PLS916H packet
// (frame buffer @ 0x20000525 in stock fw, sent verbatim after the 13-byte header).
// Array order = physical draw/fill order as used by the stock firmware.

#ifndef PLS916H_CHANNELS_H
#define PLS916H_CHANNELS_H

#include <stdint.h>

#define PLS916H_NCHAN 144

// 14-step gauge (stock fw: charging-style progressive fill, low -> high)
static const uint8_t PLS_GAUGE_A[14] = {
    30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 56, 57, 58, 59
};

// 12-LED bar (stock fw: uniform-brightness breathing + fill)
static const uint8_t PLS_GAUGE_B[12] = {
    18, 16, 17, 27, 26, 25, 24, 23, 22, 21, 20, 19
};

// 48-channel main graphic, in stock draw order
static const uint8_t PLS_MAIN48[48] = {
     62,  63,  64,  66,  67,  65,  73,  80,  81,  75,  85,  86,
     77,  78,  93,  79,  87,  92,  94, 101, 117,  95, 116, 115,
    104, 102, 105, 108, 111, 114, 109, 110, 118, 119, 120, 121,
    122, 123, 124, 128, 137, 139, 136, 140, 141, 138, 142, 143
};

// 30-channel icon/logo overlay (same set stored in 3 sweep orders in ROM; this is 0x8006d09)
static const uint8_t PLS_ICON30[30] = {
     72,  71,  68,  70,  69,  82,  83,  84,  88,  89,  90,  97,
     96,  91,  98, 103, 100,  99, 106, 107, 125, 126, 127, 133,
    134, 135, 129, 130, 131, 132
};

// Fixed glyph elements (the "%"-type marks) lit whenever the respective number display is active
static const uint8_t PLS_D1_FIXED[4] = { 28, 29, 74, 76 };     // display 1 (battery %)
static const uint8_t PLS_D2_FIXED[4] = { 60, 61, 112, 113 };   // display 2 (corrected 2026-11-26; was 48,49,60,61)
static const uint8_t PLS_EXTRA8[8] = { 28, 29, 60, 61, 74, 76, 112, 113 };  // union, kept for compatibility

// --- Two 2-digit 7-segment numeric displays (channels 0-15, 40-55) ---
// Segments occupy 7 consecutive channels: base+0=A, +1=B, +2=C, +3=D, +4=E, +5=F, +6=G.
#define PLS_D1_TENS_BASE   0   // display 1 tens digit: ch 0-6
#define PLS_D1_ONES_BASE   8   // display 1 ones digit: ch 8-14
#define PLS_D1_HUNDRED_A   7   // display 1 leading "1" (value >= 100)
#define PLS_D1_HUNDRED_B  15
#define PLS_D2_TENS_BASE  40   // display 2 tens digit: ch 40-46
#define PLS_D2_ONES_BASE  48   // display 2 ones digit: ch 48-54
#define PLS_D2_HUNDRED_A  47   // display 2 leading "1"
#define PLS_D2_HUNDRED_B  55

// Classic 7-seg encodings (ROM 0x8006f31), bit0=A .. bit6=G
static const uint8_t PLS_SEG7[10] = {
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
};

// Draw one digit at a 7-seg base channel (mirrors stock fw draw_digit @0x080011ac)
static inline void pls_draw_digit(uint8_t *buf144, int base, int digit, uint8_t brightness)
{
    uint8_t pat = PLS_SEG7[digit % 10];
    for (int s = 0; s < 7; s++, pat >>= 1)
        buf144[base + s] = (pat & 1) ? brightness : 0;
}

// Show 0-100 on a display (d1: hundred_a/b = 7,15 tens=0 ones=8; d2: 47,55,40,48)
static inline void pls_draw_pct(uint8_t *buf144, int tens_base, int ones_base,
                                int hun_a, int hun_b, int pct, uint8_t brightness)
{
    buf144[hun_a] = buf144[hun_b] = (pct >= 100) ? brightness : 0;
    pls_draw_digit(buf144, tens_base, (pct / 10) % 10, brightness);
    pls_draw_digit(buf144, ones_base, pct % 10, brightness);
}

// Stock firmware's percent(0..100) -> PWM byte perceptual curve (ROM 0x8006ca4)
static const uint8_t PLS_GAMMA101[101] = {
      2,   2,   2,   3,   3,   3,   4,   4,   5,   5,   6,   6,
      7,   7,   8,   8,   9,   9,  10,  10,  11,  11,  12,  12,
     13,  13,  14,  14,  15,  15,  16,  17,  17,  18,  19,  20,
     20,  21,  22,  23,  24,  25,  26,  27,  28,  29,  30,  31,
     33,  34,  35,  37,  38,  40,  41,  43,  45,  47,  49,  51,
     53,  55,  57,  59,  62,  64,  67,  69,  72,  75,  78,  81,
     84,  88,  91,  95,  99, 103, 107, 111, 116, 120, 125, 130,
    136, 141, 147, 153, 159, 165, 172, 179, 186, 193, 201, 209,
    218, 227, 236, 245, 255
};

// Fill a gauge to pct (0..100): full segments 0xFF, fractional head via gamma ramp.
static inline void pls_gauge_pct(uint8_t *buf144, const uint8_t *gauge, int nseg, int pct)
{
    int scaled = pct * nseg;                     // 0 .. 100*nseg
    int full   = scaled / 100;                   // whole segments
    int frac   = scaled % 100;                   // 0..99 into next segment
    for (int i = 0; i < nseg; i++)
        buf144[gauge[i]] = (i < full) ? 0xFF
                         : (i == full && frac) ? PLS_GAMMA101[frac]
                         : 0x00;
}

#endif // PLS916H_CHANNELS_H
