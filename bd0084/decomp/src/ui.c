/* REPLACES: bcd_split fn_08001850 fn_080018cc liquid_remaining_pct fn_0800120c fn_08001678 fn_08001950 fn_08001c10 fn_08001de4 fn_08004f70 fn_08001fb0 fn_0800160c fn_08001fec fn_08004f30 */

/*
 * ui.c -- RGB-LED animations of the BD0084 board, plus the digit helpers.
 *
 * All animations drive RGB LED A (rgb_a_set = fn_080054f4, duties in %, PA4/PA3/PA1); LED B
 * (rgb_b_set = fn_08006120) is "set" in a few places but that function always stores 0. Every
 * tick function runs once per 1 ms, so the counters are milliseconds.
 *
 * Fades step a level 0..100 every 10 or 15 ms and map it through GAMMA (0x08007E97, 101 entries,
 * 0..100) to a duty g, then colour it with double-precision soft float (ARMCC fplib in stock):
 *
 *     theme 1 (g_mode 1):  (g, g*0.5, g*0.3)    full = (100, 50, 30)
 *     theme 2 (g_mode 2):  (g, g*0.3, g*0.6)    full = (100, 30, 60)
 *
 * each product truncated to an integer. The stock routines are __aeabi_ui2d (fn_0800025c),
 * __aeabi_dmul (fn_0800018c) and __aeabi_d2uiz (fn_08000278); here gcc emits the libgcc ones.
 * For every byte 0..255 and every constant used (0.1, 0.3, 0.5, 0.6, 1.0) the stock product
 * equals the IEEE-rounded one (checked exhaustively in tools/ui_cov.py), so the results agree.
 *
 * bcd_split / fn_08001850 / fn_080018cc write digits into the PLS916H frame buffer, which is
 * never sent on this board (see src/display.c); fn_080018cc is still called by a mode handler.
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "display.h"
#include "ui.h"

/* Stock ARMCC signed divide (pure): r0 = quotient, r1 = remainder. */
uint64_t __rt_idivmod(int32_t n, int32_t d);
static inline int32_t smod(int32_t n, int32_t d)
{
    return (int32_t)(__rt_idivmod(n, d) >> 32);
}

/* duty * k, truncated (stock: d2uiz(dmul(ui2d(duty), k)), then uxtb). */
static uint8_t scale(uint8_t duty, double k)
{
    return (uint8_t)(uint32_t)(duty * k);
}

/* LED A at fade level lvl in theme 1 (orange-ish) or theme 2 (pink-ish). */
static void rgb_a_theme1(uint8_t lvl)
{
    uint8_t g = GAMMA[lvl];
    fn_080054f4(scale(g, 1.0), scale(g, 0.5), scale(g, 0.3));
}

static void rgb_a_theme2(uint8_t lvl)
{
    uint8_t g = GAMMA[lvl];
    fn_080054f4(scale(g, 1.0), scale(g, 0.3), scale(g, 0.6));
}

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

/* fn_08001850 -- pls_digit(pos, digit, level): 7-segment digit into the (unsent) PLS frame at
 * outputs PLS_DIGIT_MAP[pos..pos+6]; lit segments = level, others 0; pos >= 137 ignored.
 * BD0085's digit_b with this image's addresses. */
__attribute__((noipa))
void fn_08001850(int pos, uint32_t digit, uint32_t level)
{
    if (pos >= DIGIT_POS_LIMIT)
        return;
    uint32_t seg = SEG_FONT[digit];
    for (int i = pos; i < pos + 7; i = (uint16_t)(i + 1)) {
        if ((seg & 1) == 0)
            g_pls_frame[PLS_DIGIT_MAP[i]] = 0;
        else
            g_pls_frame[PLS_DIGIT_MAP[i]] = (uint8_t)level;
        seg >>= 1;
    }
}

/* fn_080018cc -- pls_show_pct(value, level): value on the PLS frame's readout (outputs 2F..26 /
 * 3F..36), "1" of 100 on 0x8F+0x8E, icon 0x7B = level (0 if level <= 0), tens blanked < 10. */
void fn_080018cc(int value, int level)
{
    bcd_split(value);
    if (level > 0)
        g_pls_frame[0x7B] = (uint8_t)level;
    else
        g_pls_frame[0x7B] = 0;
    if (value >= 100) {
        g_pls_frame[0x8F] = (uint8_t)level;
        g_pls_frame[0x8E] = (uint8_t)level;
        fn_08001850(0, g_bcd[3], level);
        fn_08001850(7, g_bcd[4], level);
    } else {
        g_pls_frame[0x8F] = 0;
        g_pls_frame[0x8E] = 0;
        if (value >= 10)
            fn_08001850(0, g_bcd[3], level);
        else
            fn_08001850(0, g_bcd[3], 0);
        fn_08001850(7, g_bcd[4], level);
    }
}

/* liquid_remaining_pct -- 100 - (usage - 80000) / 27000, 0 once that reaches 100. */
uint8_t liquid_remaining_pct(uint32_t usage)
{
    uint32_t u = (usage > 80000u) ? usage - 80000u : 0;
    uint32_t q = u / 27000u;
    return (uint8_t)(q >= 100 ? 0 : 100 - q);
}

/* fn_0800120c -- charging_tick (1 ms, charger connected). LED A breathes in a 7.2 s cycle:
 *     0..300 off, 300..1800 theme 1 fades up (1 step / 15 ms), ..2100 full, ..3600 fades down,
 *     ..3900 off, ..5400 theme 2 fades up, ..5700 full, ..7200 fades down, then repeats.
 * Panel screen 3 (battery %, blinking icon) is selected at the start of a cycle. At 100 %
 * g_full_ms counts up; after 600 s g_sys_flags bit5 is set and everything goes dark.
 * g_mode 0: the LED stays off, the panel still gets screen 3 every 2 s. */
void fn_0800120c(void)
{
    if (g_mode == 0) {
        g_charge_ms = g_charge_ms + 1;
        if (g_charge_ms <= 2000) {
            if (g_charge_ms == 1)
                fn_08006610(CP_SCR_CHARGE, 0);
        } else {
            g_charge_ms = 0;
        }
        g_sys_flags = g_sys_flags & ~SYS_CHARGED_OFF;
        g_full_ms = 0;
        return;
    }

    if (g_batt_pct < 100) {
        g_sys_flags = g_sys_flags & ~SYS_CHARGED_OFF;
        g_full_ms = 0;
    }
    if (g_batt_pct > 100)
        return;

    if (g_sys_flags_b & SYS_CHARGED_OFF) {
        if (g_sys_flags_b & SYS_CHARGED_OFF) {          /* stock tests the bit twice */
            g_charge_ms = 0;
            fn_080054f4(0, 0, 0);
            fn_08006120(0, 0, 0);
            fn_08006610(CP_SCR_OFF, 0);
        }
        return;
    }

    if (g_charge_ms == 1)
        fn_08006610(CP_SCR_CHARGE, 0);
    g_charge_ms = g_charge_ms + 1;
    int t = g_charge_ms;

    if (t <= 300) {
        fn_080054f4(0, 0, 0);
        g_lvl_charge = 0;
    } else if (t <= 1800) {
        if (smod(t, 15) == 0 && g_lvl_charge < 100) {
            g_lvl_charge = g_lvl_charge + 1;
            rgb_a_theme1(g_lvl_charge);
        }
    } else if (t <= 2100) {
        fn_080054f4(THEME1_C0, THEME1_C1, THEME1_C2);
    } else if (t <= 3600) {
        if (smod(t, 15) == 0 && g_lvl_charge > 0) {
            g_lvl_charge = g_lvl_charge - 1;
            rgb_a_theme1(g_lvl_charge);
        }
    } else if (t <= 3900) {
        fn_080054f4(0, 0, 0);
    } else if (t <= 5400) {
        if (smod(t, 15) == 0 && g_lvl_charge < 100) {
            g_lvl_charge = g_lvl_charge + 1;
            rgb_a_theme2(g_lvl_charge);
        }
    } else if (t <= 5700) {
        fn_080054f4(THEME2_C0, THEME2_C1, THEME2_C2);
    } else if (t <= 7200) {
        if (smod(t, 15) == 0 && g_lvl_charge > 0) {
            g_lvl_charge = g_lvl_charge - 1;
            rgb_a_theme2(g_lvl_charge);
        }
    } else {
        g_charge_ms = 0;
    }

    if (g_batt_pct >= 100 && g_full_ms < 1000000u) {
        uint32_t f = g_full_ms + 1;
        g_full_ms = f;
        if (f > 600000u)
            g_sys_flags = (g_sys_flags & ~SYS_CHARGED_OFF) + SYS_CHARGED_OFF;
    }
}

/* fn_08001678 -- shutdown_fade_tick (g_ui_state 4): panel screen 4 (segment sweep), LED A at
 * full theme colour (g_shut_mode) fading to 0 in 100 steps of 15 ms; at 1.6 s the LED pins are
 * forced low, g_ui_state = 6, the panel goes off and g_idle_ms = 30000. */
void fn_08001678(void)
{
    if (g_anim_ms == 0) {
        fn_08006610(CP_SCR_SHUTDOWN, 0);
        CP.ms = 0;
        g_lvl_shut = 100;
        if (g_shut_mode == 2)
            fn_080054f4(THEME2_C0, THEME2_C1, THEME2_C2);
        else if (g_shut_mode == 1)
            fn_080054f4(THEME1_C0, THEME1_C1, THEME1_C2);
    }
    g_anim_ms = g_anim_ms + 1;
    if (g_anim_ms <= 1600) {
        if (smod(g_anim_ms, 15) != 0 || g_lvl_shut == 0)
            return;
        g_lvl_shut = g_lvl_shut - 1;
        if (g_shut_mode == 1)
            rgb_a_theme1(g_lvl_shut);
        else if (g_shut_mode == 2)
            rgb_a_theme2(g_lvl_shut);
        return;
    }
    g_anim_ms = 0;
    HAL_GPIO_WritePin(GPIOA, RGB_A_PIN0, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOA, RGB_A_PIN1, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOA, RGB_A_PIN2, GPIO_PIN_RESET);
    g_ui_state = UI_SCR_IDLE;
    fn_08006610(CP_SCR_OFF, 0);
    g_idle_ms = IDLE_AFTER_ANIM;
}

/* fn_08001950 -- boot_breath_tick (once after power-up, until g_boot_done): panel screen 2,
 * LED A off for 1 s, theme colour fades up 1.0..2.5 s and down 2.5..4.0 s (15 ms steps); at
 * 4.001 s g_boot_done = 1 and g_idle_ms = 30000. */
void fn_08001950(void)
{
    if (g_boot_done != 0)
        return;
    g_boot_ms = g_boot_ms + 1;
    if (g_boot_ms == 1)
        fn_08006610(CP_SCR_BATT, 0);
    int t = g_boot_ms;
    if (t > 4001) {
        g_boot_done = 1;
        g_boot_ms = 0;
        g_idle_ms = IDLE_AFTER_ANIM;
        return;
    }
    if (t <= 1000) {
        g_lvl_boot = 0;
        fn_080054f4(0, 0, 0);
    } else if (t <= 2500) {
        if (smod(t, 15) == 0 && g_lvl_boot < 100) {
            g_lvl_boot = g_lvl_boot + 1;
            if (g_mode == 1)
                rgb_a_theme1(g_lvl_boot);
            else if (g_mode == 2)
                rgb_a_theme2(g_lvl_boot);
        }
    } else if (t <= 4000) {
        if (smod(t, 15) == 0 && g_lvl_boot > 0) {
            g_lvl_boot = g_lvl_boot - 1;
            if (g_mode == 1)
                rgb_a_theme1(g_lvl_boot);
            else if (g_mode == 2)
                rgb_a_theme2(g_lvl_boot);
        }
    }
}

/* fn_08001c10 -- fire_ramp_tick (while the heater fires): panel screen 2; LED A fades up in the
 * theme colour, one step per 10 ms over 1 s (the reached level is kept in g_fire_level for the
 * release fade), stays at full colour to 9 s, then (fire cut-off) LEDs off and their pins forced
 * to the off level. The first channel uses the gamma value directly (no float). */
void fn_08001c10(void)
{
    g_anim_ms = g_anim_ms + 1;
    fn_08006610(CP_SCR_BATT, 0);
    if (g_anim_ms == 1) {
        g_lvl_fire = 0;
        fn_080054f4(0, 0, 0);
    }
    int t = g_anim_ms;
    if (t <= 1000) {
        if (smod(t, 10) == 0 && g_lvl_fire <= 100) {
            g_lvl_fire = g_lvl_fire + 1;
            g_fire_level = g_lvl_fire;
            uint8_t g = GAMMA[g_lvl_fire];
            if (g_mode == 1)
                fn_080054f4(g, scale(g, 0.5), scale(g, 0.3));
            else if (g_mode == 2)
                fn_080054f4(g, scale(g, 0.3), scale(g, 0.6));
        }
    } else if (t <= 9000) {
        if (g_mode == 1)
            fn_080054f4(THEME1_C0, THEME1_C1, THEME1_C2);
        else if (g_mode == 2)
            fn_080054f4(THEME2_C0, THEME2_C1, THEME2_C2);
    } else {
        g_anim_ms = 0;
        fn_080054f4(0, 0, 0);
        fn_08006120(0, 0, 0);
        HAL_GPIO_WritePin(GPIOA, RGB_B_PIN0, GPIO_PIN_SET);
        HAL_GPIO_WritePin(GPIOA, RGB_B_PIN1, GPIO_PIN_SET);
        HAL_GPIO_WritePin(GPIOA, RGB_B_PIN2, GPIO_PIN_SET);
        HAL_GPIO_WritePin(GPIOA, RGB_A_PIN0, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(GPIOA, RGB_A_PIN1, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(GPIOA, RGB_A_PIN2, GPIO_PIN_RESET);
    }
}

/* fn_08001de4 -- fire_release_tick (after the puff): LED A fades down from g_fire_level, one
 * step per 10 ms for 1 s, is held off to 1.1 s, then LED pins forced off and the counter reset. */
void fn_08001de4(void)
{
    g_anim_ms = g_anim_ms + 1;
    if (g_anim_ms == 1)
        g_lvl_release = g_fire_level;
    int t = g_anim_ms;
    if (t <= 1000) {
        if (smod(t, 10) == 0 && g_lvl_release > 0) {
            g_lvl_release = g_lvl_release - 1;
            if (g_mode == 1)
                rgb_a_theme1(g_lvl_release);
            else if (g_mode == 2)
                rgb_a_theme2(g_lvl_release);
        }
    } else if (t <= 1100) {
        fn_080054f4(0, 0, 0);
    } else {
        fn_080054f4(0, 0, 0);
        HAL_GPIO_WritePin(GPIOA, RGB_B_PIN0, GPIO_PIN_SET);
        HAL_GPIO_WritePin(GPIOA, RGB_B_PIN1, GPIO_PIN_SET);
        HAL_GPIO_WritePin(GPIOA, RGB_B_PIN2, GPIO_PIN_SET);
        HAL_GPIO_WritePin(GPIOA, RGB_A_PIN0, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(GPIOA, RGB_A_PIN1, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(GPIOA, RGB_A_PIN2, GPIO_PIN_RESET);
        g_anim_ms = 0;
    }
}

/* fn_08004f70 -- intro_tick (g_ui_state 1, power-on / mode change): marks g_boot_done; until
 * g_intro_done: full theme colour 0..0.5 s, fade down 0.5..1.5 s, up 1.5..2.5 s, down 2.5..3.5 s
 * (10 ms steps while the level is <= 100), then g_intro_done = 1. During the second half LED B
 * gets (g, g*0.5, g*0.3) / (g, g*0.1, 0) but rgb_b_set ignores them. */
void fn_08004f70(void)
{
    g_boot_done = 1;
    if (g_intro_done != 0)
        return;
    g_intro_ms = g_intro_ms + 1;
    int t = g_intro_ms;

    if (t <= 500) {
        g_lvl_intro = 100;
        if (g_mode == 1)
            fn_080054f4(THEME1_C0, THEME1_C1, THEME1_C2);
        else if (g_mode == 2)
            fn_080054f4(THEME2_C0, THEME2_C1, THEME2_C2);
    } else if (t <= 3500) {
        if (smod(t, 10) != 0 || g_lvl_intro > 100)
            return;
        int up = (t > 1500 && t <= 2500);
        g_lvl_intro = up ? g_lvl_intro + 1 : g_lvl_intro - 1;
        uint8_t g;
        if (g_mode == 1) {
            rgb_a_theme1(g_lvl_intro);
            if (t > 1500) {
                g = GAMMA[g_lvl_intro];
                fn_08006120(g, scale(g, 0.5), scale(g, 0.3));
            }
        } else if (g_mode == 2) {
            rgb_a_theme2(g_lvl_intro);
            if (t > 1500) {
                g = GAMMA[g_lvl_intro];
                fn_08006120(g, scale(g, 0.1), 0);
            }
        }
    } else {
        g_intro_done = 1;
        g_intro_ms = 0;
    }
}

/* fn_08001fb0 -- ui_screen_tick(screen): 0 = panel to battery screen, g_ui_state = 6;
 * 1 = intro; 4 = shutdown fade; others nothing. */
void fn_08001fb0(int screen)
{
    switch (screen) {
    case UI_SCR_CLEAR:
        fn_08006610(CP_SCR_BATT, 0);
        g_ui_state = UI_SCR_IDLE;
        break;
    case UI_SCR_INTRO:
        fn_08004f70();
        break;
    case UI_SCR_SHUTDOWN:
        fn_08001678();
        break;
    default:
        break;
    }
}

/* fn_0800160c -- rgb_a_theme(mode, level): LED A = full theme colour of mode (1 or 2) if
 * level > 0, else off; LED B off. */
void fn_0800160c(int mode, int level)
{
    if (level > 0) {
        if (mode == 2)
            fn_080054f4(THEME2_C0, THEME2_C1, THEME2_C2);
        else if (mode == 1)
            fn_080054f4(THEME1_C0, THEME1_C1, THEME1_C2);
        else
            fn_080054f4(0, 0, 0);
    } else {
        fn_080054f4(0, 0, 0);
    }
    fn_08006120(0, 0, 0);
}

/* fn_08001fec -- rgb_b_theme(mode, level): the same for LED B (has no effect: rgb_b_set
 * always writes 0). */
void fn_08001fec(int mode, int level)
{
    if (level > 0 && mode == 2)
        fn_08006120(THEME2_C0, THEME2_C1, THEME2_C2);
    else if (level > 0 && mode == 1)
        fn_08006120(THEME1_C0, THEME1_C1, THEME1_C2);
    else
        fn_08006120(0, 0, 0);
}

/* fn_08004f30 -- ui_home: g_mode 1/2 -> LED A in the theme colour + panel battery screen;
 * g_mode 0 -> both LEDs off and the panel off. */
void fn_08004f30(void)
{
    if (g_mode > 0) {
        fn_0800160c(g_mode, 0xFF);
        fn_08006610(CP_SCR_BATT, 0);
    } else {
        fn_080054f4(0, 0, 0);
        fn_08006120(0, 0, 0);
        fn_08006610(CP_SCR_OFF, 0);
    }
}
