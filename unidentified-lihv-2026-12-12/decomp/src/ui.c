/* REPLACES: bcd_split fn_08000ae8 fn_08000b3c fn_08000b68 fn_080011f0 fn_08001270 fn_080012d4 fn_0800131c fn_08001494 fn_080014d4 fn_080014f0 fn_080015ac fn_08001628 fn_08001670 fn_080016a4 fn_08001734 fn_0800179c fn_080017c0 fn_08001818 fn_08001890 fn_0800190c fn_08001998 fn_080019c4 fn_08001a18 fn_08001b10 fn_08001c2c fn_08004ea8 fn_08004f00 fn_0800507c fn_08005ab8 fn_08007054 fn_0800707c */

/*
 * ui.c -- screens and animations of the unidentified LiHV board.
 *
 * Everything here writes PWM bytes into the PLS916H frame g_pls_frame[144] (0x20000A65); the
 * driver (src/display.c) streams it to the chip from the main loop. The panel:
 *
 *   27 RGB LEDs        81 outputs (ring/strip), coloured with 0x00RRGGBB words scaled by a level
 *   readout A          battery %: 2 x 7 segments (MAP_RD_A), "1" of 100 = 0x5B+0x57, icon 0x46
 *   readout B          liquid remaining %: 2 x 7 segments (MAP_RD_B), "1" = 0x8F+0x8E, icon 0x47
 *   battery bar        5 segments 0x5F 0x5E 0x5D 0x5C 0x56 (bottom to top)
 *   liquid bar         5 segments 0x4F 0x4E 0x4D 0x4C 0x4B
 *   mode icon          19 outputs: common part (4), mode-1 part (3), mode-2 part (12)
 *
 * g_mode (0x200000F6) selects the theme: 1 = green ring + mode-1 icon, 2 = orange ring + mode-2
 * icon, 0 = display off. All ticks run once per 1 ms (the mode handlers dispatch on g_flags bit0),
 * so the counters are milliseconds.
 *
 * The RGB ring shows a rotating rainbow in two places (boot, charging): g_color_wheel[270]
 * (0x20000294, initialised from .data) is a hue wheel of 0x00RRGGBB words; every 20 ms it is
 * rotated by one (fn_08007054) and 27 evenly spaced entries over about half the wheel are copied
 * to g_ring_colors[27] (fn_08000ae8) and shown (fn_0800179c). This is the "rainbow sweep" seen in
 * the live RAM dumps from 0x20000228 on.
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "display.h"
#include "ui.h"

/* Stock ARMCC signed divide (pure, r0 = quotient, r1 = remainder). Used where the divisor is a
 * variable, so that division by zero behaves exactly as in stock. */
uint64_t __rt_idivmod(int32_t n, int32_t d);
static inline int32_t sdiv(int32_t n, int32_t d)
{
    return (int32_t)(uint32_t)__rt_idivmod(n, d);
}

/* Bars: segment outputs from the bottom up (stock keeps these as 6-byte stack copies). */
static const uint8_t batt_bar[5] = { 0x5F, 0x5E, 0x5D, 0x5C, 0x56 };
static const uint8_t liq_bar[5]  = { 0x4F, 0x4E, 0x4D, 0x4C, 0x4B };

/* bcd_split -- bcd_split(n): n -> 5 decimal digits g_bcd[0..4] (10^4 .. 10^0). */
void bcd_split(uint32_t n)
{
    g_bcd[0] = n / 10000;
    n %= 10000;
    g_bcd[1] = n / 1000;
    n %= 1000;
    g_bcd[2] = n / 100;
    n %= 100;
    g_bcd[3] = n / 10;
    g_bcd[4] = n % 10;
}

/* fn_08000ae8 -- ring_sample_wheel(a, b): g_ring_colors[i] = wheel[(step*i/26 + a) % 270] with
 * step = (b - a + 270) % 270, i = 0..26: 27 colours spread from wheel index a to b. Always
 * called as (1, 135): about half the hue circle across the ring. */
void fn_08000ae8(int a, int b)
{
    int32_t step = (int32_t)((uint32_t)b - (uint32_t)a + WHEEL_LEN) % WHEEL_LEN;
    for (int i = 0; i < RING_LEDS; i++) {
        int32_t q = (int32_t)((uint32_t)step * (uint32_t)i) / 26;
        int32_t idx = (int32_t)((uint32_t)q + (uint32_t)a) % WHEEL_LEN;
        g_ring_colors[i] = g_color_wheel[idx];
    }
}

/* fn_08000b3c -- curve(x, full): (x*107*x / full) / full, truncated to 8 bits, for x < full;
 * 100 when x >= full. Used by fn_080050f0 (power/heater code). */
uint8_t fn_08000b3c(int x, int full)
{
    if (full <= x)
        return 100;
    int32_t sq = (int32_t)((uint32_t)x * 107u * (uint32_t)x);
    return (uint8_t)sdiv(sdiv(sq, full), full);
}

/* Battery-bar segment count for g_batt_pct: 5 at 100 %, then 4/3/2/1 above 80/60/40/20. */
static int batt_charging_segments(void)
{
    if (g_batt_pct >= 100) return 5;
    if (g_batt_pct > 80)   return 4;
    if (g_batt_pct > 60)   return 3;
    if (g_batt_pct > 40)   return 2;
    if (g_batt_pct > 20)   return 1;
    return 0;
}

/* The segment above the lit ones (the one that "breathes" while charging). */
static uint8_t batt_next_segment(void)
{
    if (g_batt_pct > 80) return 0x56;
    if (g_batt_pct > 60) return 0x5C;
    if (g_batt_pct > 40) return 0x5D;
    if (g_batt_pct > 20) return 0x5E;
    return 0x5F;
}

/* fn_08000b68 -- charging battery bar: the full segments at 255, the next one breathes
 * (gamma ramp up over 1 s, down over 1 s, period 2001 ticks); battery icon 0x46 on. */
void fn_08000b68(void)
{
    g_breath_ms = g_breath_ms + 1;
    int n = batt_charging_segments();
    for (uint8_t i = 0; i < 5; i++)
        g_pls_frame[batt_bar[i]] = (i < n) ? 0xFF : 0;

    unsigned t = g_breath_ms;
    uint8_t level;
    if (t <= 1000) {
        g_pls_frame[CH_BATT_ICON] = 0xFF;
        if (g_batt_pct >= 100)
            return;
        level = GAMMA[g_breath_ms / 10];
    } else if (t <= 2000) {
        g_pls_frame[CH_BATT_ICON] = 0xFF;
        if (g_batt_pct >= 100)
            return;
        level = GAMMA[200 - g_breath_ms / 10];
    } else {
        g_breath_ms = 0;
        return;
    }
    g_pls_frame[batt_next_segment()] = level;
}

/* fn_080012d4 -- digit_a(pos, digit, level): 7-segment digit on readout A outputs
 * MAP_RD_A[pos..pos+6] (pos 0 = tens, 7 = ones); lit segments get level, the others 0.
 * pos >= 137 is ignored. */
__attribute__((noipa))
void fn_080012d4(int pos, uint32_t digit, uint32_t level)
{
    if (pos >= DIGIT_POS_LIMIT)
        return;
    uint32_t seg = SEG_FONT[digit];
    for (int i = pos; i < pos + 7; i = (uint16_t)(i + 1)) {
        if ((seg & 1) == 0)
            g_pls_frame[MAP_RD_A[i]] = 0;
        else
            g_pls_frame[MAP_RD_A[i]] = (uint8_t)level;
        seg >>= 1;
    }
}

/* fn_08001628 -- digit_b(pos, digit, level): the same on readout B (MAP_RD_B). */
__attribute__((noipa))
void fn_08001628(int pos, uint32_t digit, uint32_t level)
{
    if (pos >= DIGIT_POS_LIMIT)
        return;
    uint32_t seg = SEG_FONT[digit];
    for (int i = pos; i < pos + 7; i = (uint16_t)(i + 1)) {
        if ((seg & 1) == 0)
            g_pls_frame[MAP_RD_B[i]] = 0;
        else
            g_pls_frame[MAP_RD_B[i]] = (uint8_t)level;
        seg >>= 1;
    }
}

/* fn_080011f0 -- show_batt_pct(value, level): readout A = value (0..100). Icon 0x46 = level
 * (0 if level <= 0); "100" lights the "1" (0x5B, 0x57); values < 10 blank the tens digit. */
void fn_080011f0(int value, int level)
{
    bcd_split(value);
    g_pls_frame[CH_BATT_ICON] = (level > 0) ? (uint8_t)level : 0;
    if (value >= 100) {
        g_pls_frame[CH_A_HUNDRED_1] = level;
        g_pls_frame[CH_A_HUNDRED_2] = level;
        fn_080012d4(0, g_bcd[3], level);
        fn_080012d4(7, g_bcd[4], level);
    } else {
        g_pls_frame[CH_A_HUNDRED_2] = 0;
        g_pls_frame[CH_A_HUNDRED_1] = 0;
        if (value >= 10)
            fn_080012d4(0, g_bcd[3], level);
        else
            fn_080012d4(0, g_bcd[3], 0);
        fn_080012d4(7, g_bcd[4], level);
    }
}

/* fn_08001270 -- show_code_a(value, level): readout A as two plain digits (no blanking),
 * output 0x5C off and 0x57+0x56 as the "1" of 100. Used by fn_08001d6c as fn_08001270(9, 100)
 * together with fn_08001734(15, 100): an "09"/"15" code screen. */
void fn_08001270(int value, int level)
{
    bcd_split(value);
    g_pls_frame[0x5C] = 0;
    if (value >= 100) {
        g_pls_frame[0x57] = level;
        g_pls_frame[0x56] = level;
    } else {
        g_pls_frame[0x57] = 0;
        g_pls_frame[0x56] = 0;
    }
    fn_080012d4(0, g_bcd[3], level);
    fn_080012d4(7, g_bcd[4], level);
}

/* fn_080016a4 -- show_liquid_pct(value, level): readout B = value, icon 0x47 and the liquid bar
 * at level (both 0 if level <= 0); "1" of 100 = 0x8F+0x8E; values < 10 blank the tens digit. */
void fn_080016a4(int value, int level)
{
    bcd_split(value);
    if (level > 0) {
        g_pls_frame[CH_LIQ_ICON] = level;
        fn_0800507c(level);
    } else {
        g_pls_frame[CH_LIQ_ICON] = 0;
        fn_0800507c(0);
    }
    if (value >= 100) {
        g_pls_frame[CH_B_HUNDRED_1] = level;
        g_pls_frame[CH_B_HUNDRED_2] = level;
        fn_08001628(0, g_bcd[3], level);
        fn_08001628(7, g_bcd[4], level);
    } else {
        g_pls_frame[CH_B_HUNDRED_1] = 0;
        g_pls_frame[CH_B_HUNDRED_2] = 0;
        if (value >= 10)
            fn_08001628(0, g_bcd[3], level);
        else
            fn_08001628(0, g_bcd[3], 0);
        fn_08001628(7, g_bcd[4], level);
    }
}

/* fn_08001734 -- show_code_b(value, level): readout B as two plain digits, output 0x76 off. */
void fn_08001734(int value, int level)
{
    bcd_split(value);
    g_pls_frame[0x76] = 0;
    if (value >= 100) {
        g_pls_frame[CH_B_HUNDRED_1] = level;
        g_pls_frame[CH_B_HUNDRED_2] = level;
    } else {
        g_pls_frame[CH_B_HUNDRED_1] = 0;
        g_pls_frame[CH_B_HUNDRED_2] = 0;
    }
    fn_08001628(0, g_bcd[3], level);
    fn_08001628(7, g_bcd[4], level);
}

/* fn_08001494 -- ring_fill(color): every RGB LED = color (0x00RRGGBB, unscaled). */
void fn_08001494(uint32_t color)
{
    uint8_t r = (uint8_t)(color >> 16), g = (uint8_t)(color >> 8), b = (uint8_t)color;
    for (int i = 0; i < RING_LEDS; i++) {
        g_pls_frame[CH_RED[i]] = r;
        g_pls_frame[CH_GREEN[i]] = g;
        g_pls_frame[CH_BLUE[i]] = b;
    }
}

/* fn_080014d4 -- ui_fill(level, list, n): frame[list[i]] = level for i < n (u8 counter). */
void fn_080014d4(uint8_t level, const uint8_t *list, int n)
{
    for (uint8_t i = 0; i < n; i++)
        g_pls_frame[list[i]] = level;
}

/* fn_080014f0 -- show_mode(mode, level): mode 2 = orange ring + mode-2 icon, mode 1 = green
 * ring + mode-1 icon (the common icon part in both), at level; anything else or level <= 0:
 * ring and icon off. */
void fn_080014f0(int mode, int level)
{
    if (level > 0 && mode == 2) {
        fn_08001494(COLOR_ORANGE);
        fn_080014d4(level, CH_ICON_MODE2, 12);
        fn_080014d4(level, CH_ICON_COMMON, 4);
        fn_080014d4(0, CH_ICON_MODE1, 4);
    } else if (level > 0 && mode == 1) {
        fn_08001494(COLOR_GREEN);
        fn_080014d4(level, CH_ICON_MODE1, 4);
        fn_080014d4(level, CH_ICON_COMMON, 4);
        fn_080014d4(0, CH_ICON_MODE2, 12);
    } else {
        fn_08001494(0);
        fn_080014d4(0, CH_ICON_MODE1, 4);
        fn_080014d4(0, CH_ICON_COMMON, 4);
        fn_080014d4(0, CH_ICON_MODE2, 12);
    }
}

/* fn_080015ac -- shutdown sweep (screen 4): ring off; at t = 1 ms every single-colour output on,
 * then every 100 ms one of 29 groups of CH_SWEEP goes dark; at 3001 ms blank the frame and go
 * to screen 6 (idle). */
void fn_080015ac(void)
{
    g_anim_ms = g_anim_ms + 1;
    fn_08001494(0);
    if (g_anim_ms % 100 != 1)
        return;
    uint8_t k = (uint8_t)(g_anim_ms / 100);
    if (k == 0) {
        fn_080014d4(0xFF, CH_SWEEP, 64);
    } else if (k <= 29) {
        uint8_t j = (uint8_t)(k - 1);
        fn_080014d4(0, CH_SWEEP + SWEEP_GRP[2 * j], SWEEP_GRP[2 * j + 1]);
    } else {
        pls_fill(0);
        g_ui_state = UI_SCR_IDLE;
    }
}

/* fn_08001670 -- liquid_remaining_pct(usage): 100 - (usage - 80000) / 23000, 0 when that would
 * be <= 0 (the first 80000 units are free). */
uint8_t fn_08001670(uint32_t usage)
{
    uint32_t u = (usage > 80000u) ? usage - 80000u : 0;
    u /= 23000u;
    return (u >= 100) ? 0 : (uint8_t)(100 - u);
}

/* fn_0800179c -- ring_show_colors: RGB LED i = g_ring_colors[i] at full level. */
void fn_0800179c(void)
{
    for (uint8_t i = 0; i < RING_LEDS; i++)
        fn_080017c0(i, g_ring_colors[i], 0xFF);
}

/* fn_080017c0 -- ring_set(led, color, level): RGB LED led = color * level / 256, through the
 * triplet table. That table only has 26 LEDs: led 26 reads the 00 00 padding plus the first byte
 * of the next table, so all three components land on output 0 (red of LED 7) -- stock bug. */
void fn_080017c0(uint32_t led, uint32_t color, uint32_t level)
{
    uint32_t r = ((color >> 16) & 0xFF) * level;
    uint32_t g = ((color >> 8) & 0xFF) * level;
    uint32_t b = (color & 0xFF) * level;
    const uint8_t *t = CH_RGB_TRIPLETS + led * 3u;
    g_pls_frame[t[0]] = (uint8_t)(r >> 8);
    g_pls_frame[t[1]] = (uint8_t)(g >> 8);
    g_pls_frame[t[2]] = (uint8_t)(b >> 8);
}

/* Shared 20 ms rainbow step: sample the wheel, rotate it by one, show. */
static void rainbow_step(void)
{
    fn_08000ae8(1, 0x87);
    fn_08007054(g_color_wheel, WHEEL_LEN);
    fn_0800179c();
}

/* fn_0800131c -- charging screen tick. g_mode 0: battery bar only, charged flag cleared.
 * Otherwise (battery <= 100 %): rainbow ring (one step per 20 ms), liquid readout + bar at 255,
 * battery readout at 100, breathing battery bar, mode icon at 255. After 600 s at 100 % the
 * SYS_CHARGED_OFF flag is set; while it is set the ring is turned off and the frame blanked. */
void fn_0800131c(void)
{
    if (g_mode == 0) {
        fn_08000b68();
        g_sys_flags &= ~SYS_CHARGED_OFF;
        g_full_ms = 0;
        return;
    }
    if (g_batt_pct < 100) {
        g_sys_flags &= ~SYS_CHARGED_OFF;
        g_full_ms = 0;
    }
    if (g_batt_pct > 100)
        return;
    if ((g_sys_flags_b & SYS_CHARGED_OFF) == 0) {
        g_rainbow_div = g_rainbow_div + 1;
        if (g_rainbow_div % 20 == 0) {
            rainbow_step();
            g_rainbow_div = 0;
        }
        uint8_t liq = fn_08001670(g_usage);
        fn_080016a4(liq, 0xFF);
        fn_080011f0((uint8_t)g_batt_pct, 100);
        fn_08000b68();
        if (g_mode == 2) {
            fn_080014d4(0xFF, CH_ICON_MODE2, 12);
            fn_080014d4(0xFF, CH_ICON_COMMON, 4);
            fn_080014d4(0, CH_ICON_MODE1, 4);
        } else if (g_mode == 1) {
            fn_080014d4(0xFF, CH_ICON_MODE1, 4);
            fn_080014d4(0xFF, CH_ICON_COMMON, 4);
            fn_080014d4(0, CH_ICON_MODE2, 12);
        }
        if (g_batt_pct >= 100 && g_full_ms < 1000000u) {
            uint32_t v = g_full_ms + 1;
            g_full_ms = v;
            if (v > 600000u)
                g_sys_flags = (g_sys_flags & ~SYS_CHARGED_OFF) + SYS_CHARGED_OFF;
        }
    } else if (g_sys_flags_b & SYS_CHARGED_OFF) {
        g_rainbow_div = 0;
        fn_08001494(0);
        pls_fill(0);
    }
}

/* fn_08001818 -- boot rainbow (4 s): battery bar at 255 and the rainbow ring stepping every
 * 20 ms; then g_rainbow_intro_done = 1 and g_idle_timeout = 30000. */
void fn_08001818(void)
{
    if (g_rainbow_intro_done)
        return;
    g_rainbow_intro_ms = g_rainbow_intro_ms + 1;
    if (g_rainbow_intro_ms <= 4000) {
        fn_08005ab8(0xFF);
        if (g_rainbow_intro_ms % 20 == 0)
            rainbow_step();
    } else {
        g_rainbow_intro_done = 1;
        g_rainbow_intro_ms = 0;
        g_idle_timeout = 30000;
    }
}

/*
 * The next four ticks pick the ring colour from g_mode (2 = orange, 1 = green) but stock never
 * initialises the colour register otherwise: for any other g_mode they use whatever the caller
 * left in r4 (r5 for fn_08004f00). To stay exact, each public entry is a tiny asm shim that
 * passes that register to the C body; a C-only image should give these a defined default.
 */
static inline uint32_t theme_color(uint32_t fallback)
{
    if (g_mode == 2) return COLOR_ORANGE;
    if (g_mode == 1) return COLOR_GREEN;
    return fallback;
}

#define STALE_REG_SHIM_BODY(reg, body)                                    \
    __asm__ volatile("push {r4, lr}\n\t"                                 \
                     "mov r0, " reg "\n\t"                               \
                     "bl " #body "\n\t"                                  \
                     "pop {r4, pc}\n\t")

/* fn_08001890 -- puff wipe: at 1 ms ring off and g_puff_anim_done = 0; up to 2100 ms the ring
 * fills from both ends towards the middle in the theme colour (fn_08001c2c, t = 2*(ms/3));
 * then the counter restarts and g_puff_anim_done = 1. */
__attribute__((naked))
void fn_08001890(void)
{
    STALE_REG_SHIM_BODY("r4", ui_puff_wipe_body);
}
void ui_puff_wipe_body(uint32_t stale_r4)
{
    uint32_t color = theme_color(stale_r4);
    g_anim_ms = g_anim_ms + 1;
    if (g_anim_ms == 1) {
        fn_08001494(0);
        g_puff_anim_done = 0;
    }
    if (g_anim_ms <= 2100) {
        fn_08001c2c(color, (uint16_t)((g_anim_ms / 3) << 1));
    } else {
        g_anim_ms = 0;
        g_puff_anim_done = 1;
    }
}

/* fn_0800190c -- ring fade: the whole ring in the theme colour fading from 255 to 2 over 1 s
 * (gamma[100 - ms/10]), then off for 100 ms, then the counter restarts. */
__attribute__((naked))
void fn_0800190c(void)
{
    STALE_REG_SHIM_BODY("r4", ui_ring_fade_body);
}
void ui_ring_fade_body(uint32_t stale_r4)
{
    uint32_t color = theme_color(stale_r4);
    g_fade_ms = g_fade_ms + 1;
    if (g_fade_ms <= 1000) {
        for (uint8_t i = 0; i < RING_LEDS; i++)
            fn_080017c0(i, color, fn_0800707c((uint16_t)(100 - g_fade_ms / 10)));
    } else if (g_fade_ms <= 1100) {
        fn_08001494(0);
    } else {
        g_fade_ms = 0;
    }
}

/* fn_08001998 -- ring_theme: whole ring in the theme colour. */
__attribute__((naked))
void fn_08001998(void)
{
    STALE_REG_SHIM_BODY("r4", ui_ring_theme_body);
}
void ui_ring_theme_body(uint32_t stale_r4)
{
    fn_08001494(theme_color(stale_r4));
}

/* fn_080019c4 -- screen dispatcher (g_ui_state from the mode handlers): 0 = ring and mode-1 icon
 * off then idle, 1 = power-on intro, 4 = shutdown sweep, anything else = nothing. */
void fn_080019c4(uint32_t screen)
{
    switch (screen) {
    case UI_SCR_CLEAR:
        fn_08001494(0);
        fn_080014d4(0, CH_ICON_MODE1, 4);
        g_ui_state = UI_SCR_IDLE;
        break;
    case UI_SCR_INTRO:
        fn_08004f00();
        break;
    case UI_SCR_SHUTDOWN:
        fn_080015ac();
        break;
    default:
        break;
    }
}

/* Light the pair of RGB LEDs pair[2*i], pair[2*i+1] in buf. */
static inline void pair_set(uint8_t *buf, const uint8_t *pair, int i, uint8_t v)
{
    buf[pair[2 * i]] = v;
    buf[pair[2 * i + 1]] = v;
}

/* fn_08001a18 -- wipe_in(color, t): two light fronts start at LEDs 6 and 19 and spread both ways
 * (WIPE_CENTRE pairs inwards to 12/13, WIPE_OUTER pairs outwards to 0/25), one step per 100 ms
 * with the front pair at gamma[t%100];
 * t >= 700: LEDs 0..25 full. LED order 26..0. */
void fn_08001a18(uint32_t color, int t)
{
    uint8_t buf[28] = { 0 };
    uint8_t full = fn_0800707c(100);
    if (t >= 700) {
        for (int i = 0; i < 26; i++)
            buf[i] = full;
    } else {
        uint8_t n = (uint8_t)(t / 100);
        uint8_t frac = (uint8_t)(t % 100);
        for (int i = 0; i < n; i++) {
            pair_set(buf, WIPE_CENTRE, i, full);
            if (i > 0)
                pair_set(buf, WIPE_OUTER, i - 1, full);
        }
        if (n < 7) {
            uint8_t g = fn_0800707c(frac);
            pair_set(buf, WIPE_CENTRE, n, g);
            if (n > 0)
                pair_set(buf, WIPE_OUTER, n - 1, g);
        }
    }
    for (int i = 26; i >= 0; i--)
        fn_080017c0((uint8_t)i, color, buf[i]);
}

/* fn_08001b10 -- wipe_out(color, t): the reverse of fn_08001a18 (same pairs go dark, front pair
 * at gamma[100 - t%100]); t >= 700: all off. */
void fn_08001b10(uint32_t color, int t)
{
    uint8_t buf[28] = { 0 };
    uint8_t full = fn_0800707c(100);
    for (int i = 0; i < 26; i++)
        buf[i] = full;
    if (t >= 700) {
        for (int i = 0; i < 27; i++)
            buf[i] = 0;
    } else {
        uint8_t n = (uint8_t)(t / 100);
        uint8_t frac = (uint8_t)(t % 100);
        for (int i = 0; i < n; i++) {
            pair_set(buf, WIPE_CENTRE, i, 0);
            if (i > 0)
                pair_set(buf, WIPE_OUTER, i - 1, 0);
        }
        if (n < 7) {
            uint8_t g = fn_0800707c((uint16_t)(100 - frac));
            pair_set(buf, WIPE_CENTRE, n, g);
            if (n > 0)
                pair_set(buf, WIPE_OUTER, n - 1, g);
        }
    }
    for (int i = 26; i >= 0; i--)
        fn_080017c0((uint8_t)i, color, buf[i]);
}

/* fn_08001c2c -- fill_from_ends(color, t): LED pairs (0,25), (1,24) ... (12,13) light one per
 * 100 ms, the front pair at gamma[t%100]; t >= 1300: LEDs 0..25 full. LED order 0..25. */
void fn_08001c2c(uint32_t color, int t)
{
    uint8_t buf[28] = { 0 };
    uint8_t full = fn_0800707c(100);
    if (t >= 1300) {
        for (int i = 0; i < 26; i++)
            buf[i] = full;
    } else {
        uint8_t n = (uint8_t)(t / 100);
        uint8_t frac = (uint8_t)(t % 100);
        for (int i = 0; i < n; i++)
            pair_set(buf, WIPE_ENDS, i, full);
        if (n < 13)
            pair_set(buf, WIPE_ENDS, n, fn_0800707c(frac));
    }
    for (int i = 0; i < 26; i++)
        fn_080017c0((uint8_t)i, color, buf[i]);
}

/* fn_08004ea8 -- home screen: g_mode != 0: blank, battery readout, liquid readout + bar, mode
 * icon and theme ring at 100 %, battery bar; g_mode == 0: blank and ring off. pls_fill() also
 * pushes one 16-byte chunk to the driver. */
void fn_08004ea8(void)
{
    if (g_mode > 0) {
        pls_fill(0);
        fn_080011f0((uint8_t)g_batt_pct, 0xFF);
        uint8_t liq = fn_08001670(g_usage);
        fn_080016a4(liq, 0xFF);
        fn_080014f0(g_mode, 100);
        fn_08005ab8(0xFF);
    } else {
        pls_fill(0);
        fn_08001494(0);
    }
}

/* fn_08004f00 -- power-on intro (screen 1): the 6 mode-icon groups fade in one per 100 ms while
 * the ring wipes in (0..700 ms), the ring wipes out (700..1500 ms), then the icon is cleared,
 * the home screen drawn, the ring turned off and g_intro_done = 1. */
__attribute__((naked))
void fn_08004f00(void)
{
    STALE_REG_SHIM_BODY("r5", ui_intro_body);
}
void ui_intro_body(uint32_t stale_r5)
{
    if (g_intro_done)
        return;
    g_intro_ms = g_intro_ms + 1;
    uint32_t color = theme_color(stale_r5);
    if (g_intro_ms <= 700) {
        uint8_t n = (uint8_t)(g_intro_ms / 100);
        uint8_t frac = (uint8_t)(g_intro_ms % 100);
        for (uint8_t i = 0; i < 6; i++) {
            uint32_t pct = 0;
            if (i < n)
                pct = 100;
            else if (i == n)
                pct = (n == 6) ? 100 : frac;
            fn_080014d4(fn_0800707c(pct), CH_ICON_ALL + ICON_GRP_OFF[i], ICON_GRP_CNT[i]);
        }
        fn_08001a18(color, g_intro_ms);
    } else if (g_intro_ms <= 1500) {
        fn_08001b10(color, (uint16_t)(g_intro_ms - 700));
    } else {
        g_intro_done = 1;
        g_intro_ms = 0;
        fn_080014d4(0, CH_ICON_ALL, 19);
        fn_08004ea8();
        fn_08001494(0);
    }
}

/* Bar with n of 5 segments at level, the rest 0. */
static void bar_show(const uint8_t *seg, int n, uint32_t level)
{
    for (uint8_t i = 0; i < 5; i++)
        g_pls_frame[seg[i]] = (i < n) ? (uint8_t)level : 0;
}

/* Segments for a percentage: >80 5, >60 4, >40 3, >20 2, >0 1, else 0. */
static int pct_segments(int p)
{
    if (p > 80) return 5;
    if (p > 60) return 4;
    if (p > 40) return 3;
    if (p > 20) return 2;
    if (p > 0)  return 1;
    return 0;
}

/* fn_0800507c -- liquid_bar(level): liquid bar from fn_08001670(g_usage). */
void fn_0800507c(uint32_t level)
{
    bar_show(liq_bar, pct_segments(fn_08001670(g_usage)), level);
}

/* fn_08005ab8 -- batt_bar(level): battery bar from g_batt_pct. */
void fn_08005ab8(uint32_t level)
{
    bar_show(batt_bar, pct_segments(g_batt_pct), level);
}

/* fn_08007054 -- rotate_right(arr, n): arr[n-1] moves to arr[0], the rest shift up by one. */
__attribute__((noipa))
void fn_08007054(volatile uint32_t *arr, uint32_t n)
{
    if (n == 0)
        return;
    uint32_t last = arr[n - 1];
    for (uint32_t i = n - 1; i != 0; i--)
        arr[i] = arr[i - 1];
    arr[0] = last;
}

/* fn_0800707c -- gamma(pct): GAMMA[pct] for pct <= 100, else 255. */
uint8_t fn_0800707c(uint32_t pct)
{
    if (pct >= 101)
        return 0xFF;
    return GAMMA[pct];
}
