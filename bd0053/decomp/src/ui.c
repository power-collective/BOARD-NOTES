/* REPLACES: bcd_split show_batt_pct show_code_1 charging_screen_tick boost_intro_tick icon_retract_tick ui_fill_copy ui_fill show_switch_gauge show_pos1_gauges ui_digit power_off_tick graphic_fade_in_tick liquid_remaining_pct show_liquid_pct show_code_2 graphic_off_gauge_a_on fire_bar_tick boost_fire_tick wave_a_tick wave_b_tick ui_tick show_status */

/*
 * ui.c -- display screens and animations of the BD0053 (PLS916H 144-channel LED array).
 *
 * Everything here only writes brightness bytes into the frame buffer g_pls_frame
 * (0x20000525[144]); the PLS916H driver (src/display.c) streams it to the panel. Screen elements
 * are channel lists in rodata (include/ui.h); a list is lit with ui_fill(level, list, n).
 *
 * Panel elements (channel numbers = frame indices):
 *   readout 1   battery %             tens 0..6, ones 8..14, "1" 7+15, glyph 28,29,74,76
 *   readout 2   liquid remaining %    tens 40..46, ones 48..54, "1" 47+55, glyph 60,61,112,113
 *   gauge A     14 segments           30..39, 56..59  (firing progress bar, charging breathing,
 *                                                      lit in switch pos 0/1)
 *   gauge B     12 segments           18,16,17,27..19 (lit / breathing in switch pos 2)
 *   icon        30 channels           68..72, 82..84, 88..91, 96..100, 103, 106, 107, 125..135
 *                                     (boost icon: on in switch pos 2)
 *   main graphic 48 channels          62..143 subset (the "wave" artwork)
 *
 * All callers run once per 1 ms tick (app_main dispatches fire_mode / mode_idle /
 * mode_notify on g_flags bit0), so every counter below counts milliseconds.
 *
 * Switch positions (g_switch_pos): 0 = off/locked (display blank), 1 = normal, 2 = boost.
 * switch_poll (switch debounce) starts UI_POWER_OFF when moved to 0, UI_WAVE_A(_2) when moved
 * to 1, UI_BOOST_INTRO when moved to 2.
 */
#include "fw.h"
#include "ui.h"

/* PLS916H driver (src/display.c): fill the whole frame with one level and send it. */
#define pls_fill_all(level) pls_fill(level)

#define FULL        255
#define DIM         GAMMA[0]          /* 2: "off" level of the wave animations (stays faintly lit) */
#define G_FULL      L_08006d04[4]     /* GAMMA[100] = 255, loaded this way by the stock code       */

#define BCD_TENS    g_bcd[3]
#define BCD_ONES    g_bcd[4]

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

/* ui_fill -- ui_fill(level, list, n): frame[list[i]] = level for i < n.
 * noipa: keep it a real, callable symbol (all its callers are in this file). */
__attribute__((noipa))
void ui_fill(uint8_t level, const uint8_t *list, int n)
{
    for (uint8_t i = 0; i < n; i++)
        g_pls_frame[list[i]] = level;
}

/* ui_fill_copy -- ui_fill_2: byte-identical copy of ui_fill (only used by the fade-in). */
void ui_fill_copy(uint8_t level, const uint8_t *list, int n)
{
    for (uint8_t i = 0; i < n; i++)
        g_pls_frame[list[i]] = level;
}

#define ui_fill ui_fill

/* ui_digit -- ui_digit(pos, digit, level): 7-segment digit on channels pos..pos+6,
 * lit segments get `level`, the others 0. pos >= 137 is ignored. */
__attribute__((noipa))
void ui_digit(int pos, uint8_t digit, uint8_t level)
{
    if (pos >= DIGIT_POS_LIMIT)
        return;
    int seg = SEG_FONT[digit];
    for (int i = pos; i < pos + 7; i = (uint16_t)(i + 1)) {
        if ((seg & 1) == 0)
            g_pls_frame[i] = 0;
        else
            g_pls_frame[i] = level;
        seg >>= 1;
    }
}

/*
 * show_batt_pct -- show_batt_pct(value, level): readout 1 = value (0..100) at `level`.
 * The glyph (28,29,74,76) is lit at 100 when level > 0. "100" lights the "1" (ch 7, 15) and
 * draws "00"; values < 10 blank the tens digit.
 */
void show_batt_pct(int value, int level)
{
    bcd_split(value);
    if (level > 0) {
        g_pls_frame[RD1_GLYPH_A] = 100;
        g_pls_frame[RD1_GLYPH_B] = 100;
        g_pls_frame[RD1_GLYPH_C] = 100;
        g_pls_frame[RD1_GLYPH_D] = 100;
    } else {
        g_pls_frame[RD1_GLYPH_A] = 0;
        g_pls_frame[RD1_GLYPH_B] = 0;
        g_pls_frame[RD1_GLYPH_C] = 0;
        g_pls_frame[RD1_GLYPH_D] = 0;
    }
    if (value >= 100) {
        g_pls_frame[RD1_HUNDRED_A] = level;
        g_pls_frame[RD1_HUNDRED_B] = level;
        ui_digit(RD1_TENS, BCD_TENS, level);
        ui_digit(RD1_ONES, BCD_ONES, level);
    } else {
        g_pls_frame[RD1_HUNDRED_A] = 0;
        g_pls_frame[RD1_HUNDRED_B] = 0;
        if (value >= 10)
            ui_digit(RD1_TENS, BCD_TENS, level);
        else
            ui_digit(RD1_TENS, BCD_TENS, 0);
        ui_digit(RD1_ONES, BCD_ONES, level);
    }
}

/* show_code_1 -- show_code_1(value, level): readout 1 as two plain digits ("08"): glyph off,
 * no leading-zero blanking. Only used by the ram_0e8 bit7 / bit3 blink screens in
 * mode_notify as show_code_1(8) + show_code_2(19) ("08" / "19": a fault/info code?). */
void show_code_1(int value, int level)
{
    bcd_split(value);
    g_pls_frame[RD1_GLYPH_A] = 0;
    g_pls_frame[RD1_GLYPH_B] = 0;
    g_pls_frame[RD1_GLYPH_C] = 0;
    g_pls_frame[RD1_GLYPH_D] = 0;
    if (value >= 100) {
        g_pls_frame[RD1_HUNDRED_A] = level;
        g_pls_frame[RD1_HUNDRED_B] = level;
    } else {
        g_pls_frame[RD1_HUNDRED_A] = 0;
        g_pls_frame[RD1_HUNDRED_B] = 0;
    }
    ui_digit(RD1_TENS, BCD_TENS, level);
    ui_digit(RD1_ONES, BCD_ONES, level);
}

/* show_liquid_pct -- show_liquid_pct(value, level): readout 2, same rules as show_batt_pct
 * (glyph 60,61,112,113 at 100 when level > 0). */
void show_liquid_pct(int value, int level)
{
    bcd_split(value);
    if (level > 0) {
        g_pls_frame[RD2_GLYPH_A] = 100;
        g_pls_frame[RD2_GLYPH_B] = 100;
        g_pls_frame[RD2_GLYPH_C] = 100;
        g_pls_frame[RD2_GLYPH_D] = 100;
    } else {
        g_pls_frame[RD2_GLYPH_A] = 0;
        g_pls_frame[RD2_GLYPH_B] = 0;
        g_pls_frame[RD2_GLYPH_C] = 0;
        g_pls_frame[RD2_GLYPH_D] = 0;
    }
    if (value >= 100) {
        g_pls_frame[RD2_HUNDRED_A] = level;
        g_pls_frame[RD2_HUNDRED_B] = level;
        ui_digit(RD2_TENS, BCD_TENS, level);
        ui_digit(RD2_ONES, BCD_ONES, level);
    } else {
        g_pls_frame[RD2_HUNDRED_A] = 0;
        g_pls_frame[RD2_HUNDRED_B] = 0;
        if (value >= 10)
            ui_digit(RD2_TENS, BCD_TENS, level);
        else
            ui_digit(RD2_TENS, BCD_TENS, 0);
        ui_digit(RD2_ONES, BCD_ONES, level);
    }
}

/* show_code_2 -- show_code_2(value, level): readout 2 as two plain digits, glyph off. */
void show_code_2(int value, int level)
{
    bcd_split(value);
    g_pls_frame[RD2_GLYPH_A] = 0;
    g_pls_frame[RD2_GLYPH_B] = 0;
    g_pls_frame[RD2_GLYPH_C] = 0;
    g_pls_frame[RD2_GLYPH_D] = 0;
    if (value >= 100) {
        g_pls_frame[RD2_HUNDRED_A] = level;
        g_pls_frame[RD2_HUNDRED_B] = level;
    } else {
        g_pls_frame[RD2_HUNDRED_A] = 0;
        g_pls_frame[RD2_HUNDRED_B] = 0;
    }
    ui_digit(RD2_TENS, BCD_TENS, level);
    ui_digit(RD2_ONES, BCD_ONES, level);
}

/*
 * liquid_remaining_pct -- liquid_remaining_pct(usage): the second readout.
 * g_usage (0x20000110) accumulates weighted heating time while firing (persisted in the config
 * page). The first 80000 units are free; then 1 % per 27000 units:
 *     100 - (usage - 80000) / 27000, clamped to 0 (0 after 2.78e6 units).
 */
#define LIQUID_FREE_UNITS   80000u
#define LIQUID_UNITS_PCT    27000u
uint8_t liquid_remaining_pct(uint32_t usage)
{
    uint32_t used = usage > LIQUID_FREE_UNITS ? usage - LIQUID_FREE_UNITS : 0;
    uint32_t pct = used / LIQUID_UNITS_PCT;
    if (pct >= 100)
        pct = 0;
    else
        pct = 100 - pct;
    return (uint8_t)pct;
}

/*
 * show_switch_gauge -- show_switch_gauge(pos, level): which gauge shows the switch position.
 * pos 2 (boost): gauge B at `level`, gauge A off. Otherwise gauge A full (255 if level > 0,
 * else level) and gauge B off.
 */
void show_switch_gauge(int pos, int level)
{
    if (pos == 2) {
        ui_fill(level, CH_GAUGE_B, GAUGE_B_COUNT);
        ui_fill(0, CH_GAUGE_A, GAUGE_A_COUNT);
    } else {
        if (level > 0)
            level = FULL;
        ui_fill(0, CH_GAUGE_B, GAUGE_B_COUNT);
        ui_fill(level, CH_GAUGE_A, GAUGE_A_COUNT);
    }
}

/* show_pos1_gauges -- show_pos1_gauges (charger handler charger_poll): gauge B off, gauge A full,
 * boost icon off. */
void show_pos1_gauges(void)
{
    ui_fill(0, CH_GAUGE_B, GAUGE_B_COUNT);
    ui_fill(FULL, CH_GAUGE_A, GAUGE_A_COUNT);
    ui_fill(0, CH_ICON, ICON_CH_COUNT);
}

/* graphic_off_gauge_a_on -- graphic_off_gauge_a_on (idle timeline in mode_idle, at g_mode_ms == 1). */
void graphic_off_gauge_a_on(void)
{
    ui_fill(0, CH_GRAPHIC, GRAPHIC_COUNT);
    ui_fill(FULL, CH_GAUGE_A, GAUGE_A_COUNT);
}

/*
 * show_status -- show_status(): the static status screen for the current switch position.
 * pos 0: whole frame 0 (and sent). Otherwise: boost icon on only in pos 2, battery % and
 * liquid % readouts at level 100, switch gauge at 150.
 */
void show_status(void)
{
    if (g_switch_pos == 0) {
        pls_fill_all(0);
        return;
    }
    if (g_switch_pos == 2)
        ui_fill(FULL, CH_ICON, ICON_CH_COUNT);
    else
        ui_fill(0, CH_ICON, ICON_CH_COUNT);
    show_batt_pct((uint8_t)g_batt_pct, 100);
    show_liquid_pct(liquid_remaining_pct(g_usage), 100);
    show_switch_gauge(g_switch_pos, 150);
}

/*
 * charging_screen_tick -- charging_screen_tick(): (mode_idle, while g_ui_state != UI_POWER_OFF)
 * draws the battery % once at the start of each cycle and breathes gauge A:
 * 0..1000 ms gamma fade in (step every 10 ms), 1000..2000 ms fade out, then restart.
 */
#define BREATH_HALF_MS      1000
void charging_screen_tick(void)
{
    g_chg_breath_ms = g_chg_breath_ms + 1;
    if (g_chg_breath_ms <= BREATH_HALF_MS) {
        if (g_chg_breath_ms == 1)
            show_batt_pct((uint8_t)g_batt_pct, 100);
        uint8_t lv = GAMMA[g_chg_breath_ms / 10];
        ui_fill(lv, CH_GAUGE_A, GAUGE_A_COUNT);
    } else if (g_chg_breath_ms <= 2 * BREATH_HALF_MS) {
        uint8_t lv = GAMMA[200 - g_chg_breath_ms / 10];
        ui_fill(lv, CH_GAUGE_A, GAUGE_A_COUNT);
    } else {
        g_chg_breath_ms = 0;
    }
}

/*
 * boost_intro_tick -- boost_intro_tick(): UI_BOOST_INTRO, runs every 2nd ms.
 *  - main graphic off;
 *  - gauge B, 3.2 s cycle in 2 ms steps: 0.8 s full, 0.8 s fade out, 0.8 s fade in, 0.8 s full;
 *  - icon, 200 ms per step (100 x 2 ms): steps 0..5 on, 6..7 off (blink), then steps 8..15
 *    sweep the icon in group by group (CH_ICON_SWEEP_IN, groups 5,4,4,4,5,4,2,2: the group of
 *    the current step fades in, earlier groups full, later groups off), then start over.
 *    If g_flags bit2 is set when step 8 is reached: icon + gauge B off and -> UI_WAVE_B.
 */
void boost_intro_tick(void)
{
    uint8_t i;
    uint8_t lit = 0;

    g_sweep_div = g_sweep_div + 1;
    if (g_sweep_div <= 1)
        return;
    g_sweep_div = 0;
    ui_fill(0, CH_GRAPHIC, GRAPHIC_COUNT);

    g_ui_ramp_ms = g_ui_ramp_ms + 1;
    if (g_ui_ramp_ms <= 400) {
        ui_fill(G_FULL, CH_GAUGE_B, GAUGE_B_COUNT);
    } else if (g_ui_ramp_ms <= 800) {
        int t = g_ui_ramp_ms;
        ui_fill(GAMMA[200 - t / 4], CH_GAUGE_B, GAUGE_B_COUNT);
    } else if (g_ui_ramp_ms <= 1200) {
        int t = g_ui_ramp_ms - 800;
        ui_fill(GAMMA[t / 4], CH_GAUGE_B, GAUGE_B_COUNT);
    } else if (g_ui_ramp_ms <= 1600) {
        ui_fill(G_FULL, CH_GAUGE_B, GAUGE_B_COUNT);
    } else {
        g_ui_ramp_ms = 0;
    }

    if (g_sweep_step < 8) {                         /* icon blink phase */
        g_sweep_level = g_sweep_level + 1;
        if (g_sweep_level <= 100) {
            if (g_sweep_step == 6)
                ui_fill(0, CH_ICON_RETRACT, ICON_CH_COUNT);
            if (g_sweep_step == 0)
                ui_fill(FULL, CH_ICON_RETRACT, ICON_CH_COUNT);
        } else {
            g_sweep_level = 0;
            g_sweep_step = g_sweep_step + 1;
            if ((g_flags & (1u << 2)) && g_sweep_step >= 8) {
                g_ui_state = UI_WAVE_B;
                ui_fill(0, CH_ICON_RETRACT, ICON_CH_COUNT);
                ui_fill(0, CH_GAUGE_B, GAUGE_B_COUNT);
            }
        }
    } else if (g_sweep_step < 16) {                 /* icon sweep-in phase */
        g_sweep_level = g_sweep_level + 1;
        if (g_sweep_level <= 100) {
            for (i = 0; g_sweep_step - 8 > i; i++)
                lit += ICON_SWEEP_IN_GRP[i];
            ui_fill(FULL, CH_ICON_SWEEP_IN, lit);
            ui_fill(GAMMA[g_sweep_level], CH_ICON_SWEEP_IN + lit,
                    ICON_SWEEP_IN_GRP[g_sweep_step - 8]);
            lit = 0;
            for (i = (uint8_t)((uint8_t)g_sweep_step - 7); i < 8; i++)
                lit += ICON_SWEEP_IN_GRP[i];
            ui_fill(0, CH_ICON_SWEEP_IN + ICON_CH_COUNT - lit, lit);
        } else {
            g_sweep_level = 0;
            g_sweep_step = g_sweep_step + 1;
        }
    } else {
        g_sweep_level = 0;
        g_sweep_step = 0;
    }
}

/*
 * icon_retract_tick -- icon_retract_tick(): UI_ICON_RETRACT, every ms. g_sweep_step counts down the
 * lit icon groups (CH_ICON_RETRACT, groups 2,2,4,5,4,4,4,5): group step-1 fades out over
 * 100 ms, groups before it stay full, groups after it are off. At step 0 the icon is off and
 * g_ui_ramp_ms is reset; the state is left as is (nothing more happens).
 */
void icon_retract_tick(void)
{
    uint8_t i;
    uint8_t lit = 0;

    if (g_sweep_step <= 0)
        return;
    g_sweep_level = g_sweep_level + 1;
    if (g_sweep_level <= 100) {
        for (i = 0; g_sweep_step - 1 > i; i++)
            lit += ICON_RETRACT_GRP[i];
        ui_fill(FULL, CH_ICON_RETRACT, lit);
        ui_fill(GAMMA[100 - g_sweep_level], CH_ICON_RETRACT + lit,
                ICON_RETRACT_GRP[g_sweep_step - 1]);
        lit = 0;
        for (i = (uint8_t)g_sweep_step; i < 8; i++)
            lit += ICON_RETRACT_GRP[i];
        ui_fill(0, CH_ICON_RETRACT + ICON_CH_COUNT - lit, lit);
    } else {
        g_sweep_level = 0;
        g_sweep_step = g_sweep_step - 1;
        if (g_sweep_step == 0) {
            ui_fill(0, CH_ICON_RETRACT, ICON_CH_COUNT);
            g_ui_ramp_ms = 0;
        }
    }
}

/*
 * power_off_tick -- power_off_tick(): UI_POWER_OFF (switch moved to 0), every ms.
 * t = 1: whole frame 255. Then six rings fade out one after another, 200 ms each
 * (gamma 100 -> 0 in 2 ms steps; the faded ring is then set to 0):
 *   1..200 ring0, ..400 ring1, ..600 ring2, ..800 ring3 (incl. readout glyphs),
 *   ..1000 ring4 (incl. all digit segments), ..1200 gauge A, ..1400 gauge A cleared.
 * t = 1600: whole frame 0 (sent), -> UI_IDLE.
 */
void power_off_tick(void)
{
    g_ui_ramp_ms = g_ui_ramp_ms + 1;
    if (g_ui_ramp_ms < 2) {
        pls_fill_all(0xFF);
    } else if (g_ui_ramp_ms <= 200) {
        int t = g_ui_ramp_ms;
        ui_fill(GAMMA[100 - t / 2], CH_RING0, 6);
    } else if (g_ui_ramp_ms <= 400) {
        ui_fill(0, CH_RING0, 6);
        int t = g_ui_ramp_ms - 200;
        ui_fill(GAMMA[100 - t / 2], CH_RING1, 19);
    } else if (g_ui_ramp_ms <= 600) {
        ui_fill(0, CH_RING1, 19);
        int t = g_ui_ramp_ms - 400;
        ui_fill(GAMMA[100 - t / 2], CH_RING2, 20);
    } else if (g_ui_ramp_ms <= 800) {
        ui_fill(0, CH_RING2, 20);
        int t = g_ui_ramp_ms - 600;
        ui_fill(GAMMA[100 - t / 2], CH_RING3, 27);
    } else if (g_ui_ramp_ms <= 1000) {
        ui_fill(0, CH_RING3, 27);
        int t = g_ui_ramp_ms - 800;
        ui_fill(GAMMA[100 - t / 2], CH_RING4, 46);
    } else if (g_ui_ramp_ms <= 1200) {
        ui_fill(0, CH_RING4, 46);
        int t = g_ui_ramp_ms - 1000;
        ui_fill(GAMMA[100 - t / 2], CH_GAUGE_A, GAUGE_A_COUNT);
    } else if (g_ui_ramp_ms <= 1400) {
        ui_fill(0, CH_GAUGE_A, GAUGE_A_COUNT);
    } else if (g_ui_ramp_ms == 1600) {
        pls_fill_all(0);
        g_ui_state = UI_IDLE;
    }
}

/*
 * graphic_fade_in_tick -- graphic_fade_in_tick(): UI_GRAPHIC_FADE. Every 11 ms the main graphic steps
 * one gamma level up (100 steps, ~1.1 s), then -> UI_IDLE.
 */
void graphic_fade_in_tick(void)
{
    g_ui_div = g_ui_div + 1;
    if (g_ui_div <= 10)
        return;
    g_ui_div = 0;
    g_ui_level = g_ui_level + 1;
    if (g_ui_level <= 100)
        ui_fill_copy(GAMMA[g_ui_level], CH_GRAPHIC, GRAPHIC_COUNT);
    else
        g_ui_state = UI_IDLE;
}

/*
 * fire_bar_tick -- fire_bar_tick(): firing progress bar on gauge A, every ms while firing
 * (fire_mode, after the dispatcher). Each segment fades in over 100 ms; segments before it
 * are full, the ones after it 0; after 14 segments (1.4 s) it starts over.
 * Stock bug kept: the "clear the rest" fill covers 14-seg channels from seg+1, i.e. one past
 * the end of gauge A -- the extra entry is CH_GAUGE_B[0], so channel 18 (first gauge-B
 * segment) is cleared on every tick with seg < 13.
 */
void fire_bar_tick(void)
{
    g_fire_bar_ms = g_fire_bar_ms + 1;
    if (g_fire_bar_ms <= 100) {
        if (g_fire_bar_seg > 0)
            ui_fill(G_FULL, CH_GAUGE_A, g_fire_bar_seg);
        ui_fill(GAMMA[g_fire_bar_ms], CH_GAUGE_A + g_fire_bar_seg, 1);
        if (g_fire_bar_seg < 13)
            ui_fill(0, CH_GAUGE_A + g_fire_bar_seg + 1, (uint8_t)(GAUGE_A_COUNT - g_fire_bar_seg));
    } else {
        g_fire_bar_ms = 0;
        g_fire_bar_seg = g_fire_bar_seg + 1;
        if (g_fire_bar_seg >= GAUGE_A_COUNT)
            g_fire_bar_seg = 0;
    }
}

/*
 * boost_fire_tick -- boost_fire_tick(): switch pos 2, while firing (fire_mode) and on the idle
 * timeline (mode_idle).
 *  - gauge B breathes: 0..1000 ms fade in (10 ms per gamma step), 1000..2000 fade out;
 *  - icon (CH_ICON_FIRE, 14 groups 2,2,2,2,2,3,3,2,1,1,1,2,3,4) sweeps in once: every 2 ms
 *    the current group's level rises by 1 (by 2 from group 3, 3 from group 6, back to 2 from
 *    group 9 and 1 from group 12: ease-in/ease-out), earlier groups full. After each group the
 *    state is set to UI_WAVE_A if ram_0e8 bit3, else UI_WAVE_B.
 */
void boost_fire_tick(void)
{
    uint8_t i;
    uint8_t lit = 0;

    g_ui_ramp_ms = g_ui_ramp_ms + 1;
    if (g_ui_ramp_ms <= BREATH_HALF_MS) {
        uint8_t lv = GAMMA[g_ui_ramp_ms / 10];
        ui_fill(lv, CH_GAUGE_B, GAUGE_B_COUNT);
    } else if (g_ui_ramp_ms <= 2 * BREATH_HALF_MS) {
        uint8_t lv = GAMMA[200 - g_ui_ramp_ms / 10];
        ui_fill(lv, CH_GAUGE_B, GAUGE_B_COUNT);
    } else {
        g_ui_ramp_ms = 0;
    }

    if (g_sweep_step >= 14)
        return;
    g_sweep_div = g_sweep_div + 1;
    if (g_sweep_div <= 1)
        return;
    g_sweep_div = 0;
    g_sweep_level = g_sweep_level + 1;
    if (g_sweep_step >= 3)
        g_sweep_level = g_sweep_level + 1;
    if (g_sweep_step >= 6)
        g_sweep_level = g_sweep_level + 1;
    if (g_sweep_step >= 9)
        g_sweep_level = g_sweep_level - 1;
    if (g_sweep_step >= 12)
        g_sweep_level = g_sweep_level - 1;

    if (g_sweep_level <= 100) {
        ui_fill(0, CH_ICON_FIRE, ICON_CH_COUNT);
        for (i = 0; i < g_sweep_step; i++)
            lit += ICON_FIRE_GRP[i];
        ui_fill(FULL, CH_ICON_FIRE, lit);
        ui_fill(GAMMA[g_sweep_level], CH_ICON_FIRE + lit, ICON_FIRE_GRP[g_sweep_step]);
    } else {
        g_sweep_level = 0;
        g_sweep_step = g_sweep_step + 1;
        if (ram_0e8 & (1u << 3))
            g_ui_state = UI_WAVE_A;
        else
            g_ui_state = UI_WAVE_B;
    }
}

/*
 * wave_a_tick -- wave_a_tick(): UI_WAVE_A / UI_WAVE_A_2. A brightness wave runs over four
 * bands of the main graphic (A0..A3) while band A4 pulses:
 *   phase 0: A0 up,   A3 down, A4 = c/2
 *   phase 1: A0 down, A1 up,   A4 = (c+100)/2
 *   phase 2: A1 down, A2 up,   A4 = 100 - c/2
 *   phase 3: A2 down, A3 up,   A4 = 50 - c/2
 * (up = gamma[c], down = gamma[100-c], idle bands at gamma[0] = 2). c = 0..100, one step
 * every 6 ms while firing (g_mode 1) or g_flags bit7, else every 16 ms: 0.6 s / 1.6 s per phase.
 */
void wave_a_tick(void)
{
    int period;

    if (g_mode == 1)
        period = 5;
    else if (g_flags & (1u << 7))
        period = 5;
    else
        period = 15;

    g_ui_div = g_ui_div + 1;
    if (g_ui_div <= period)
        return;
    g_ui_div = 0;
    g_ui_level = g_ui_level + 1;
    if (g_ui_level > 100) {
        g_ui_level = 0;
        g_ui_phase = g_ui_phase + 1;
        if (g_ui_phase >= 4)
            g_ui_phase = 0;
        return;
    }
    switch (g_ui_phase) {
    case 0:
        ui_fill(GAMMA[g_ui_level], CH_WAVE_A0, 23);
        ui_fill(DIM, CH_WAVE_A1, 20);
        ui_fill(DIM, CH_WAVE_A2, 19);
        ui_fill(GAMMA[100 - g_ui_level], CH_WAVE_A3, 12);
        ui_fill(GAMMA[g_ui_level / 2], CH_WAVE_A4, 16);
        break;
    case 1:
        ui_fill(GAMMA[100 - g_ui_level], CH_WAVE_A0, 23);
        ui_fill(GAMMA[g_ui_level], CH_WAVE_A1, 20);
        ui_fill(DIM, CH_WAVE_A2, 19);
        ui_fill(DIM, CH_WAVE_A3, 12);
        ui_fill(GAMMA[(g_ui_level + 100) / 2], CH_WAVE_A4, 16);
        break;
    case 2:
        ui_fill(DIM, CH_WAVE_A0, 23);
        ui_fill(GAMMA[100 - g_ui_level], CH_WAVE_A1, 20);
        ui_fill(GAMMA[g_ui_level], CH_WAVE_A2, 19);
        ui_fill(DIM, CH_WAVE_A3, 12);
        ui_fill(GAMMA[100 - g_ui_level / 2], CH_WAVE_A4, 16);
        break;
    case 3:
        ui_fill(DIM, CH_WAVE_A0, 23);
        ui_fill(DIM, CH_WAVE_A1, 20);
        ui_fill(GAMMA[100 - g_ui_level], CH_WAVE_A2, 19);
        ui_fill(GAMMA[g_ui_level], CH_WAVE_A3, 12);
        ui_fill(GAMMA[50 - g_ui_level / 2], CH_WAVE_A4, 16);
        break;
    }
}

/*
 * wave_b_tick -- wave_b_tick(): UI_WAVE_B. Five bands B0..B4; each band in turn ramps
 * 0 -> 50 -> 100 -> 50 -> 0 % over four phases, one band per phase later than the previous,
 * so a soft wave travels B0 -> B4 (8 phases, c = 0..50, one step every 8 ms: 0.4 s per phase,
 * 3.2 s per cycle). Band level per phase p, k = p - band: k=0 gamma[c], 1 gamma[c+50],
 * 2 gamma[100-c], 3 gamma[50-c], otherwise gamma[0].
 */
void wave_b_tick(void)
{
    g_ui_div = g_ui_div + 1;
    if (g_ui_div <= 7)
        return;
    g_ui_div = 0;
    g_ui_level = g_ui_level + 1;
    if (g_ui_level > 50) {
        g_ui_level = 0;
        g_ui_phase = g_ui_phase + 1;
        if (g_ui_phase >= 8)
            g_ui_phase = 0;
        return;
    }
    switch (g_ui_phase) {
    case 0:
        ui_fill(GAMMA[g_ui_level], CH_WAVE_B0, 8);
        ui_fill(DIM, CH_WAVE_B1, 17);
        ui_fill(DIM, CH_WAVE_B2, 12);
        ui_fill(DIM, CH_WAVE_B3, 14);
        ui_fill(DIM, CH_WAVE_B4, 10);
        break;
    case 1:
        ui_fill(GAMMA[g_ui_level + 50], CH_WAVE_B0, 8);
        ui_fill(GAMMA[g_ui_level], CH_WAVE_B1, 17);
        ui_fill(DIM, CH_WAVE_B2, 12);
        ui_fill(DIM, CH_WAVE_B3, 14);
        ui_fill(DIM, CH_WAVE_B4, 10);
        break;
    case 2:
        ui_fill(GAMMA[100 - g_ui_level], CH_WAVE_B0, 8);
        ui_fill(GAMMA[g_ui_level + 50], CH_WAVE_B1, 17);
        ui_fill(GAMMA[g_ui_level], CH_WAVE_B2, 12);
        ui_fill(DIM, CH_WAVE_B3, 14);
        ui_fill(DIM, CH_WAVE_B4, 10);
        break;
    case 3:
        ui_fill(GAMMA[50 - g_ui_level], CH_WAVE_B0, 8);
        ui_fill(GAMMA[100 - g_ui_level], CH_WAVE_B1, 17);
        ui_fill(GAMMA[g_ui_level + 50], CH_WAVE_B2, 12);
        ui_fill(GAMMA[g_ui_level], CH_WAVE_B3, 14);
        ui_fill(DIM, CH_WAVE_B4, 10);
        break;
    case 4:
        ui_fill(DIM, CH_WAVE_B0, 8);
        ui_fill(GAMMA[50 - g_ui_level], CH_WAVE_B1, 17);
        ui_fill(GAMMA[100 - g_ui_level], CH_WAVE_B2, 12);
        ui_fill(GAMMA[g_ui_level + 50], CH_WAVE_B3, 14);
        ui_fill(GAMMA[g_ui_level], CH_WAVE_B4, 10);
        break;
    case 5:
        ui_fill(DIM, CH_WAVE_B0, 8);
        ui_fill(DIM, CH_WAVE_B1, 17);
        ui_fill(GAMMA[50 - g_ui_level], CH_WAVE_B2, 12);
        ui_fill(GAMMA[100 - g_ui_level], CH_WAVE_B3, 14);
        ui_fill(GAMMA[g_ui_level + 50], CH_WAVE_B4, 10);
        break;
    case 6:
        ui_fill(DIM, CH_WAVE_B0, 8);
        ui_fill(DIM, CH_WAVE_B1, 17);
        ui_fill(DIM, CH_WAVE_B2, 12);
        ui_fill(GAMMA[50 - g_ui_level], CH_WAVE_B3, 14);
        ui_fill(GAMMA[100 - g_ui_level], CH_WAVE_B4, 10);
        break;
    case 7:
        ui_fill(DIM, CH_WAVE_B0, 8);
        ui_fill(DIM, CH_WAVE_B1, 17);
        ui_fill(DIM, CH_WAVE_B2, 12);
        ui_fill(DIM, CH_WAVE_B3, 14);
        ui_fill(GAMMA[50 - g_ui_level], CH_WAVE_B4, 10);
        break;
    }
}

/*
 * ui_tick -- ui_tick(state): one 1 ms step of the screen animation for UI sub-state
 * `state` (callers pass g_ui_state). See enum ui_state in include/ui.h.
 */
void ui_tick(unsigned state)
{
    switch (state) {
    case UI_GRAPHIC_OFF:
        ui_fill(0, CH_GRAPHIC, GRAPHIC_COUNT);
        g_ui_state = UI_IDLE;
        break;
    case UI_WAVE_A:
        wave_a_tick();
        break;
    case UI_BOOST_INTRO:
        boost_intro_tick();
        break;
    case UI_WAVE_A_2:
        wave_a_tick();
        break;
    case UI_POWER_OFF:
        power_off_tick();
        break;
    case UI_GRAPHIC_ON:
        ui_fill(FULL, CH_GRAPHIC, GRAPHIC_COUNT);
        g_ui_state = UI_IDLE;
        break;
    case UI_IDLE:
        break;
    case UI_GRAPHIC_FADE:
        graphic_fade_in_tick();
        if (g_switch_pos == 2)
            ui_fill(150, CH_GAUGE_B, GAUGE_B_COUNT);
        break;
    case UI_ICON_RETRACT:
        icon_retract_tick();
        break;
    case UI_WAVE_B:
        wave_b_tick();
        break;
    case UI_BLINK_OFF:
        ui_fill(0, CH_GRAPHIC, GRAPHIC_COUNT);
        ui_fill(0, CH_ICON_RETRACT, ICON_CH_COUNT);
        g_ui_state = UI_IDLE;
        break;
    case UI_BLINK_ON:
        ui_fill(FULL, CH_GRAPHIC, GRAPHIC_COUNT);
        ui_fill(FULL, CH_ICON_RETRACT, ICON_CH_COUNT);
        g_ui_state = UI_IDLE;
        break;
    default:
        break;
    }
}
