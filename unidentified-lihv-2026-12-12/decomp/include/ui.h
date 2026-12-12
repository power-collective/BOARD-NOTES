/*
 * ui.h -- screens and animations of the unidentified LiHV board (src/ui.c): RAM variables,
 * ROM tables and prototypes.
 *
 * The PLS916H frame g_pls_frame[144] (0x20000A65, include/display.h) holds one PWM byte per
 * driver output. 81 outputs drive 27 RGB LEDs (a ring/strip), the other 63 drive single-colour
 * segments: two 2-digit 7-segment readouts, two 5-segment bars, glyphs and a mode icon.
 * See tools/notes_display.md for the full channel map.
 */
#pragma once
#include <stdint.h>

/* ---- RAM (stock addresses; widths checked against the stock accesses) ----------------------- */
#define g_mode              FW_U8(0x200000F6)   /* 0 = off/locked, 1 = green theme, 2 = orange theme */
#define g_sys_flags         FW_U32(0x200000F0)  /* bit5: charged-and-idle, display blanked          */
#define g_sys_flags_b       FW_U8(0x200000F0)   /*   (stock tests bit5 with a byte load)            */
#define SYS_CHARGED_OFF     0x20u
#define g_idle_timeout      FW_U32(0x200000F8)  /* set to 30000 after the boot rainbow              */
#define g_usage             FW_U32(0x20000114)  /* weighted puff time (liquid used)                 */
#define g_batt_pct          FW_U16(0x2000011E)  /* battery %, 0..100                                */
#define g_anim_ms           FW_U16(0x2000014A)  /* shutdown sweep / puff wipe counter               */
#define g_fade_ms           FW_U16(0x2000014C)  /* RGB ring fade-out counter                        */
#define g_rainbow_div       FW_U16(0x20000150)  /* charging screen: 20 ms rainbow step divider      */
#define g_intro_ms          FW_U16(0x2000015A)  /* power-on intro counter                           */
#define g_full_ms           FW_U32(0x2000015C)  /* time at 100 % while charging                     */
#define g_rainbow_intro_ms  FW_U16(0x20000160)  /* boot rainbow counter                             */
#define g_breath_ms         FW_U16(0x20000168)  /* battery-bar breathing counter (0..2000)          */
#define g_ui_state          FW_U8(0x2000016A)   /* fn_080019c4 screen id; 6 = idle                  */
#define g_intro_done        FW_U8(0x2000017C)   /* fn_08004f00 finished                             */
#define g_rainbow_intro_done FW_U8(0x2000017D)  /* fn_08001818 finished                             */
#define g_puff_anim_done    FW_U8(0x2000017E)   /* fn_08001890 finished one 2.1 s pass              */
#define g_bcd               ((volatile uint8_t *)0x200006CC)   /* [5] 10^4..10^0 digits          */
#define g_ring_colors       ((volatile uint32_t *)0x20000228)  /* [27] 0x00RRGGBB per RGB LED    */
#define g_color_wheel       ((volatile uint32_t *)0x20000294)  /* [270] 0x00RRGGBB hue wheel      */
#define RING_LEDS           27
#define WHEEL_LEN           270

/* ---- screen ids for fn_080019c4 (g_ui_state) ------------------------------------------------ */
enum ui_screen {
    UI_SCR_CLEAR    = 0,   /* RGB off + mode-1 icon off, -> UI_SCR_IDLE                     */
    UI_SCR_INTRO    = 1,   /* fn_08004f00 power-on intro                                    */
    UI_SCR_SHUTDOWN = 4,   /* fn_080015ac segment-by-segment switch-off sweep               */
    UI_SCR_IDLE     = 6,   /* nothing animated (2, 3, 5, >= 6 do nothing as well)           */
};

#define COLOR_ORANGE        0x00FF1500u   /* RGB ring colour in mode 2                         */
#define COLOR_GREEN         0x0000FF00u   /* RGB ring colour in mode 1                         */

/* ---- read-only tables in src/fw.S (all .global labels) -------------------------------------- */
extern const uint8_t L_08007110[];  /* [26*3] RGB LED k -> outputs (R, G, B); + 00 00 pad      */
extern const uint8_t L_08007160[];  /* +1: [27] red outputs   (LED order shifted by one, see notes) */
extern const uint8_t L_0800717c[];  /*     [27] green outputs                                  */
extern const uint8_t L_08007196[];  /* +1: [27] blue outputs                                   */
extern const uint8_t L_080071b2[];  /* [101] gamma 0..100 % -> 2..255                          */
extern const uint8_t L_08007216[];  /* +1: [19] mode-icon outputs, 6 groups                    */
extern const uint8_t L_0800722a[];  /* [6] group offsets 0,4,7,9,12,16                         */
extern const uint8_t L_08007230[];  /* [6] group sizes   4,3,2,3,4,3                           */
extern const uint8_t L_08007236[];  /* [4] icon part shown in both modes                       */
extern const uint8_t L_0800723a[];  /* [4] mode-1 icon part (0x6B listed twice)                */
extern const uint8_t L_0800723e[];  /* [12] mode-2 icon part                                   */
extern const uint8_t L_0800724a[];  /* [64] every single-colour output, shutdown sweep order   */
extern const uint8_t L_0800728a[];  /* [29][2] (offset, count) groups of L_0800724a            */
extern const uint8_t L_080072c4[];  /* [7][2] RGB LED pairs (19,6)..(13,12): wipe, inward fronts */
extern const uint8_t L_080072d2[];  /* [6][2] RGB LED pairs (20,5)..(25,0): wipe, outward fronts */
extern const uint8_t L_080072de[];  /* [10] 7-segment font, bit0..6 = segments in map order   */
extern const uint8_t L_080072e8[];  /* [14] readout B (liquid %): tens a..g, ones a..g outputs */
extern const uint8_t L_080072f6[];  /* [14] readout A (battery %): tens a..g, ones a..g        */
extern const uint8_t L_08007304[];  /* [13][2] RGB LED pairs, wipe from both ends inwards     */

#define GAMMA               L_080071b2
#define SEG_FONT            L_080072de
#define MAP_RD_A            L_080072f6
#define MAP_RD_B            L_080072e8
#define CH_RGB_TRIPLETS     L_08007110
#define CH_RED              (L_08007160 + 1)
#define CH_GREEN            L_0800717c
#define CH_BLUE             (L_08007196 + 1)
#define CH_ICON_ALL         (L_08007216 + 1)
#define ICON_GRP_OFF        L_0800722a
#define ICON_GRP_CNT        L_08007230
#define CH_ICON_COMMON      L_08007236
#define CH_ICON_MODE1       L_0800723a
#define CH_ICON_MODE2       L_0800723e
#define CH_SWEEP            L_0800724a
#define SWEEP_GRP           L_0800728a
#define WIPE_CENTRE         L_080072c4
#define WIPE_OUTER          L_080072d2
#define WIPE_ENDS           L_08007304

/* single outputs used by the readouts and bars */
#define CH_BATT_ICON        0x46   /* lit with readout A / battery bar                   */
#define CH_LIQ_ICON         0x47   /* lit with readout B                                 */
#define CH_A_HUNDRED_1      0x5B   /* "1" of "100" on readout A (fn_080011f0)            */
#define CH_A_HUNDRED_2      0x57
#define CH_B_HUNDRED_1      0x8F   /* "1" of "100" on readout B                          */
#define CH_B_HUNDRED_2      0x8E
#define DIGIT_POS_LIMIT     0x89   /* digit routines ignore pos >= 137                   */

/* ---- functions (src/ui.c) ------------------------------------------------------------------- */
void    fn_08000ae8(int a, int b);                       /* sample 27 colours from the wheel  */
uint8_t fn_08000b3c(int x, int full);                    /* ~107*(x/full)^2, 100 if x >= full */
void    fn_08000b68(void);                               /* battery bar + breathing segment   */
void    bcd_split(uint32_t n);
void    fn_080011f0(int value, int level);               /* readout A: battery %              */
void    fn_08001270(int value, int level);               /* readout A: 2-digit code           */
void    fn_080012d4(int pos, uint32_t digit, uint32_t level);  /* readout A 7-seg digit       */
void    fn_0800131c(void);                               /* charging screen tick              */
void    fn_08001494(uint32_t color);                     /* all 27 RGB LEDs = color           */
void    fn_080014d4(uint8_t level, const uint8_t *list, int n);  /* frame[list[i]] = level    */
void    fn_080014f0(int mode, int level);                /* mode icon + RGB theme colour      */
void    fn_080015ac(void);                               /* shutdown sweep tick               */
void    fn_08001628(int pos, uint32_t digit, uint32_t level);  /* readout B 7-seg digit       */
uint8_t fn_08001670(uint32_t usage);                     /* liquid remaining %                */
void    fn_080016a4(int value, int level);               /* readout B: liquid % + bar         */
void    fn_08001734(int value, int level);               /* readout B: 2-digit code           */
void    fn_0800179c(void);                               /* show g_ring_colors                */
void    fn_080017c0(uint32_t led, uint32_t color, uint32_t level);  /* one RGB LED, scaled    */
void    fn_08001818(void);                               /* boot rainbow tick (4 s)           */
void    fn_08001890(void);                               /* puff wipe tick                    */
void    fn_0800190c(void);                               /* RGB ring fade-out tick            */
void    fn_08001998(void);                               /* RGB ring = theme colour           */
void    fn_080019c4(uint32_t screen);                    /* screen dispatcher                 */
void    fn_08001a18(uint32_t color, int t);              /* RGB wipe-in, t = 0..700 ms        */
void    fn_08001b10(uint32_t color, int t);              /* RGB wipe-out, t = 0..700 ms       */
void    fn_08001c2c(uint32_t color, int t);              /* RGB fill from both ends, 0..1300  */
void    fn_08004ea8(void);                               /* home screen                       */
void    fn_08004f00(void);                               /* power-on intro tick               */
void    fn_0800507c(uint32_t level);                     /* liquid bar (5 segments)           */
void    fn_08005ab8(uint32_t level);                     /* battery bar (5 segments)          */
void    fn_08007054(volatile uint32_t *arr, uint32_t n); /* rotate words right by one         */
uint8_t fn_0800707c(uint32_t pct);                       /* gamma[pct], 255 if pct > 100      */

/* bodies of the four ticks that read a stale callee-saved register (see src/ui.c) */
void    ui_puff_wipe_body(uint32_t stale_r4);
void    ui_ring_fade_body(uint32_t stale_r4);
void    ui_ring_theme_body(uint32_t stale_r4);
void    ui_intro_body(uint32_t stale_r5);

/* ---- external (src/display.c) ---------------------------------------------------------------- */
void    pls_fill(uint8_t value);
/* Callers outside this module: fn_08005ed0, fn_080050f0, fn_08001d6c, fn_08000ddc, fn_080011e6
 * (mode handlers) and fn_08006e20 (app_main) call the functions above with these prototypes. */

/* ---- channel map (outputs = g_pls_frame index), from the ROM tables; define
 * PLS_CHANNEL_MAP before including to get the arrays ------------------------------------------ */
#ifdef PLS_CHANNEL_MAP
#define PLS916H_NCHAN 144
/* RGB LED k (ring_fill order, 0x08007161/717C/7197): outputs R, G, B. ring_set (0x08007110)
 * uses the same LEDs shifted by one: ring_set k = this k+1 for k = 0..25 (LED 0 at outputs
 * 0x18..0x1A is only reached by ring_fill), and ring_set 26 hits output 0 three times. */
static const uint8_t PLS_RGB_LED[27][3] = {
    { 0x18, 0x1A, 0x19 },
    { 0x28, 0x2A, 0x29 },
    { 0x38, 0x3A, 0x39 },
    { 0x48, 0x4A, 0x49 },
    { 0x58, 0x5A, 0x59 },
    { 0x68, 0x6A, 0x69 },
    { 0x78, 0x7A, 0x79 },
    { 0x88, 0x8A, 0x89 },
    { 0x00, 0x02, 0x01 },
    { 0x10, 0x12, 0x11 },
    { 0x20, 0x22, 0x21 },
    { 0x30, 0x32, 0x31 },
    { 0x40, 0x42, 0x41 },
    { 0x50, 0x52, 0x51 },
    { 0x60, 0x62, 0x61 },
    { 0x70, 0x72, 0x71 },
    { 0x80, 0x82, 0x81 },
    { 0x03, 0x04, 0x05 },
    { 0x13, 0x14, 0x15 },
    { 0x23, 0x24, 0x25 },
    { 0x33, 0x34, 0x35 },
    { 0x43, 0x44, 0x45 },
    { 0x53, 0x54, 0x55 },
    { 0x63, 0x64, 0x65 },
    { 0x73, 0x74, 0x75 },
    { 0x83, 0x84, 0x85 },
    { 0x08, 0x0A, 0x09 },
};
/* readout A (battery %): tens a b c d e f g, ones a b c d e f g */
static const uint8_t PLS_DIGIT_A[14] = {
    0x0F, 0x0E, 0x0D, 0x0C, 0x0B, 0x07, 0x06,
    0x1F, 0x1E, 0x1D, 0x1C, 0x1B, 0x17, 0x16,
};
/* readout B (liquid %):  tens a..g, ones a..g */
static const uint8_t PLS_DIGIT_B[14] = {
    0x2F, 0x2E, 0x2D, 0x2C, 0x2B, 0x27, 0x26,
    0x3F, 0x3E, 0x3D, 0x3C, 0x3B, 0x37, 0x36,
};
/* battery bar, bottom to top */
static const uint8_t PLS_BATT_BAR[5] = {
    0x5F, 0x5E, 0x5D, 0x5C, 0x56,
};
/* liquid bar, bottom to top */
static const uint8_t PLS_LIQ_BAR[5] = {
    0x4F, 0x4E, 0x4D, 0x4C, 0x4B,
};
/* mode icon, 6 intro groups of 4,3,2,3,4,3; common 0x8C 0x8B 0x87 0x86, mode 1 0x67 0x6B 0x66, mode 2 the 12 others */
static const uint8_t PLS_ICON[19] = {
    0x8C, 0x8B, 0x87, 0x86, 0x67, 0x6B, 0x66, 0x7C, 0x7B, 0x77, 0x6C, 0x7D, 0x6E,
    0x7E, 0x6D, 0x76, 0x7F, 0x6F, 0x8D,
};
/* all 64 single outputs in shutdown-sweep order (29 groups, 0x0800728A) */
static const uint8_t PLS_SINGLES_SWEEP[64] = {
    0x5D, 0x5E, 0x5C, 0x5F, 0x46, 0x56, 0x0F, 0x1F, 0x5B, 0x07, 0x0E, 0x17, 0x1E,
    0x06, 0x16, 0x57, 0x0B, 0x0D, 0x1B, 0x1D, 0x0C, 0x1C, 0x7F, 0x6F, 0x6E, 0x7E,
    0x7D, 0x7C, 0x67, 0x6B, 0x8C, 0x8B, 0x87, 0x86, 0x66, 0x6B, 0x7B, 0x77, 0x6C,
    0x6D, 0x76, 0x8D, 0x2F, 0x3F, 0x8F, 0x27, 0x2E, 0x37, 0x3E, 0x26, 0x36, 0x8E,
    0x2B, 0x2D, 0x3B, 0x3D, 0x2C, 0x3C, 0x4F, 0x47, 0x4B, 0x4E, 0x4C, 0x4D,
};
#define PLS_BATT_ICON 0x46
#define PLS_LIQ_ICON  0x47
#define PLS_A_HUNDRED {0x5B, 0x57}
#define PLS_B_HUNDRED {0x8F, 0x8E}
#endif /* PLS_CHANNEL_MAP */
