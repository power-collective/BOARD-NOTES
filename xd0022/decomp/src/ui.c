/* REPLACES: fn_08008868 fn_0800a6cc fn_080063e0 fn_0800af24 fn_0800ae00 fn_0800afdc fn_0800b02c fn_0800b0c8 fn_0800b09c fn_08009b78 fn_08009b00 fn_080096dc fn_0800aa3c fn_08009d50 fn_08009dd0 fn_0800aaac fn_0800a8ac fn_0800a790 fn_08009a5c fn_08002074 fn_0800148c fn_0800a354 fn_0800a3ac fn_0800a3d0 fn_0800a404 draw_debounce_ fn_0800753c fn_0800270c fn_080079dc */
/*
 * ui.c -- XD0022 UI state machine: the 1 ms dispatcher, the 14 state handlers of the table at
 * 0x0800B17C, idle-screen battery bars / charge animation, PA2 draw-sensor debounce (puff
 * start / stop), and the undebounced switch-position check. See tools/notes_modes.md.
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "ui.h"

/* exported: keep a real symbol (other modules and the tests call it by name) */
#define FW_KEEP __attribute__((used, noinline))

#define FULL_V   4.06            /* charge animation stops at level 5 and >= 4.06 V */

/* ARMCC's double compare (fn_08000758, flags): sign-magnitude order of the bit patterns.
 * True when a < b for ordinary numbers; a negative NaN counts as "less". */
static int armcc_dlt(double a, double b)
{
    union { double d; uint64_t u; } x = { a }, y = { b };
    if ((int64_t)x.u >= 0)
        x.u = 0x8000000000000000ull - x.u;
    if ((int64_t)y.u >= 0)
        y.u = 0x8000000000000000ull - y.u;
    return x.u > y.u;
}

/* ============================================================================================
 * Dispatcher and state helpers
 * ========================================================================================== */

/* 08008868: run the current state's handler once per 1 ms UI tick (D8_UI_TICK from TIM16). */
FW_KEEP
void fn_08008868(void)
{
    if (!(g_flags_d8 & D8_UI_TICK))
        return;
    g_flags_d8 &= ~D8_UI_TICK;
    if (g_ui_state < UI_NSTATES)
        L_0800b17c[g_ui_state]();
}

/* 0800AAAC: (re)enter a state: restart the ms timer and flag the entry. */
FW_KEEP
void fn_0800aaac(void)
{
    g_state_ms = 0;
    g_flags_d8 |= D8_ENTER;
}

/* 0800148C */
FW_KEEP
void fn_0800148c(void)
{
    g_redraw_req = 0;
}

/* 08002074: draw the battery level (0..5 bars, 0/1 = blink phase) if the screen is shown. */
FW_KEEP
void fn_08002074(uint8_t level)
{
    if (g_flags_dd & DD_SCREEN)
        fn_08002090(level);
}

/* 0800A3AC: LED mode 0/1/2 -> 3. */
FW_KEEP
void fn_0800a3ac(void)
{
    if (g_led_mode == 0 || g_led_mode == 2 || g_led_mode == 1)
        g_led_mode = 3;
}

/* 0800A3D0: LED mode 4/5 -> both LEDs fully on, mode 2. */
FW_KEEP
void fn_0800a3d0(void)
{
    if (g_led_mode == 4 || g_led_mode == 5) {
        fn_08008230(LED_FULL_ON);
        g_led_ccr = LED_FULL_ON;
        g_led_mode = 2;
    }
}

/* 0800A404: LED mode 6. */
FW_KEEP
void fn_0800a404(void)
{
    g_led_mode = 6;
}

/* 0800753C: wake the LEDs and the backlight to full (unless suppressed or already bright). */
FW_KEEP
void fn_0800753c(void)
{
    if (g_flags_da & DA_NO_LED)
        return;
    if (g_backlight >= 4000)
        return;
    g_led_pct = 100;
    g_led_pct2 = g_led_pct;
    g_backlight = LED_FULL_ON;
    g_led_ccr = LED_FULL_ON;
    fn_08008230(g_led_ccr);
    fn_08008244(g_backlight);
    g_flags_dd |= DD_BACKLIGHT;
}

/* 0800270C: backlight and screen off. */
FW_KEEP
void fn_0800270c(void)
{
    g_led_pct = 0;
    g_flags_dd &= ~DD_SCREEN;
    g_backlight = 0;
    g_flags_dd &= ~DD_BACKLIGHT;
    fn_08008244(g_backlight);
}

/* ============================================================================================
 * Draw sensor (PA2) and switch (PA0)
 * ========================================================================================== */

/* 0800A354: every 1 ms (TIM16 sets g_draw_poll = 1): debounce PA2 in the states where a puff
 * may start (idle 0, error screens 8..11, after-puff 13). */
FW_KEEP
void fn_0800a354(void)
{
    uint8_t s;

    if (g_draw_poll != 1)
        return;
    g_draw_poll = 0;
    s = g_ui_state;
    if (s == UI_IDLE || s == UI_AFTER_PUFF || s == UI_TIMEOUT || s == UI_LOWBATT ||
        s == UI_STATE9 || s == UI_PVD || s == UI_TIMEOUT)
        draw_debounce_();
}

/* 080070AC: PA2 debounce. g_draw_hi_ms / g_draw_lo_ms count ms high / low (draw_hold_count_).
 * High: held > 20 s -> lockout; held >= 2 ms -> wake LEDs, and once per draw (unless locked
 * out) run the coil check / heater start (fn_08008694); if it fired, count the puff and go to
 * state 2 (from wake) or 3. Low for > 2 ms: end the draw, stop the heater. */
FW_KEEP
void draw_debounce_(void)
{
    int high = HAL_GPIO_ReadPin(GPIOA_PORT, PIN_DRAW) != 0;

    if (high) {
        g_draw_lo_ms = 0;
        if (g_draw_hi_ms > 20000) {
            g_flags_d8 |= D8_LOCKOUT;
        } else if (g_draw_hi_ms > 1) {
            g_idle_t10 = 0;
            fn_0800753c();
            if (!(g_flags_d8 & D8_LOCKOUT) && !(g_flags_d9 & D9_DRAW_ARMED)) {
                g_flags_d9 |= D9_DRAW_ARMED;
                fn_08008694();
                if (g_flags_d8 & D8_FIRING) {
                    g_puff_count++;
                    if (g_ui_state == UI_WAKE) {
                        g_ui_state = UI_WAKE_FIRE;
                    } else if (g_ui_state != UI_WAKE_FIRE) {
                        g_ui_state = UI_FIRE;
                        fn_080075a8();
                    }
                }
            }
        }
    } else if (g_draw_lo_ms > 2) {
        g_draw_hi_ms = 0;
        g_flags_d8 &= ~D8_DRAW;
        g_flags_da &= ~DA_LED_BUSY;
        g_flags_d9 &= ~D9_DRAW_ARMED;
        if (g_flags_d8 & D8_FIRING) {
            g_flags_d8 &= ~D8_FIRING;
            fn_080015f8();
        }
    }
}

/* 080079DC: switch position from one PA0 sample (the debounced twin is fn_08003258, 40 x 2 ms):
 * < 300 low -> dual coil; > 3200 high -> single coil; 2001..3200 middle -> off (state 5).
 * A position change from "off" (state 4) goes to state 7 (on); from idle it redraws. */
FW_KEEP
void fn_080079dc(void)
{
    uint16_t sw;

    if (g_flags_db & DB_OFF)
        return;
    sw = g_adc_raw[ADC_SW];
    if (sw < 300) {
        fn_0800753c();
        g_dual = 1;
        if (g_ui_state == UI_OFF) {
            g_ui_state = UI_ON;
            fn_0800aaac();
        } else if (g_ui_state == UI_IDLE && g_sw_prev == 1) {
            fn_0800638c();
        }
        g_sw_prev = 0;
    } else if (sw > 3200) {
        fn_0800753c();
        g_dual = 0;
        if (g_ui_state == UI_OFF) {
            g_ui_state = UI_ON;
            fn_0800aaac();
        } else if (g_ui_state == UI_IDLE && g_sw_prev == 0) {
            fn_0800638c();
        }
        g_sw_prev = 1;
    } else if (sw > 2000) {
        g_sw_prev = 2;
        if (g_ui_state == UI_IDLE) {
            g_ui_state = UI_OFF_ENTER;
            fn_0800aaac();
        }
    }
}

/* ============================================================================================
 * Idle screen: battery bars, charging animation
 * ========================================================================================== */

/* 08009A5C: one charge-animation step: count the bar up to 5, then show 5 only when the
 * battery level is 5 and g_batt_v >= 4.06 V (full: LEDs on, DA_FULL), else drop back to 4;
 * below level 5 restart from the battery level. */
FW_KEEP
void fn_08009a5c(void)
{
    if (g_chg_level < 5) {
        g_chg_level++;
    } else if (g_batt_level == 5) {
        if (armcc_dlt(fn_08000708(g_batt_v), FULL_V)) {
            g_chg_level = g_batt_level - 1;
        } else {
            g_chg_level = g_batt_level;
            fn_0800a3d0();
            g_flags_da |= DA_FULL;
        }
    } else {
        g_chg_level = g_batt_level;
    }
}

/* 0800A8AC: idle-state battery display (every ms in state 0).
 * Charging: every 500 ms step the charge animation. Not charging: battery bars; at 0..1 bars
 * blink (500 ms phase). Charger removed for > 5 x 500 ms: stop the animation, LEDs to mode 2. */
FW_KEEP
void fn_0800a8ac(void)
{
    g_chg_ms = (uint16_t)(g_chg_ms + 1);
    if (g_chg_ms >= 500 && g_sleeping == 0) {
        g_chg_ms = 0;
        if (g_flags_dd & DD_CHARGING) {
            fn_0800146c();
            if (g_chg_anim_on == 0) {
                g_chg_anim_on = 1;
                g_chg_level = g_batt_level;
                fn_08002074(g_chg_level);
            } else {
                fn_08009a5c();
                fn_08002074(g_chg_level);
            }
        } else {
            g_chg_anim_on = 0;
        }
    }

    if (g_sleeping == 0 && !(g_flags_dd & DD_CHARGING)) {
        if (g_batt_level <= 1) {
            g_blink_ms = (uint16_t)(g_blink_ms + 1);
            if (g_blink_ms > 500) {
                g_blink_ms = 0;
                if (!(g_flags_db & DB_BLINK)) {
                    g_flags_db |= DB_BLINK;
                    fn_08002074(1);
                } else {
                    g_flags_db &= ~DB_BLINK;
                    fn_08002074(0);
                }
            }
        } else {
            fn_08002074(g_batt_level);
        }
    }

    if (g_sleeping != 0)
        return;
    if (g_flags_dd & DD_CHARGING) {
        g_unplug_t = 0;
        if (!(g_flags_da & DA_FULL)) {
            fn_080075a8();
            fn_0800a3ac();
        }
        if (!(g_flags_dc & DC_CHG_SHOWN))
            g_flags_dc |= DC_CHG_SHOWN;
    } else {
        if (g_unplug_t < 200)
            g_unplug_t++;
        if (g_unplug_t > 5) {
            g_chg_anim_on = 0;
            g_flags_dc &= ~DC_CHG_SHOWN;
            g_flags_da &= ~DA_FULL;
            fn_0800a3d0();
        }
    }
}

/* 0800A790: switched-off state: charge animation only (stock inlines fn_08009a5c here). On
 * charger removal with the backlight on: backlight off, LED mode 6. */
FW_KEEP
void fn_0800a790(void)
{
    g_chg_ms = (uint16_t)(g_chg_ms + 1);
    if (g_chg_ms >= 500 && g_sleeping == 0) {
        g_chg_ms = 0;
        if (g_flags_dd & DD_CHARGING) {
            if (g_chg_anim_on == 0) {
                g_chg_anim_on = 1;
                g_chg_level = g_batt_level;
                fn_0800636c(g_chg_level);
                if (!(g_flags_dd & DD_BACKLIGHT)) {
                    fn_080075a8();
                    fn_0800a3ac();
                }
            } else {
                fn_08009a5c();
                fn_08001bf4(g_chg_level);
            }
        }
    }
    if (g_sleeping == 0 && !(g_flags_dd & DD_CHARGING)) {
        g_chg_anim_on = 0;
        if (g_flags_dd & DD_BACKLIGHT) {
            fn_0800270c();
            fn_0800a404();
        }
    }
}

/* ============================================================================================
 * The 14 state handlers (table at 0x0800B17C)
 * ========================================================================================== */

/* 0800A6CC: state 0, idle. */
FW_KEEP
void fn_0800a6cc(void)
{
    fn_0800907c();
    fn_0800a8ac();
    fn_0800791c();
    fn_080072e4();
}

/* 080063E0: state 1, wake animation; at its last frame -> idle. */
FW_KEEP
void fn_080063e0(void)
{
    fn_08003074();
    if (g_anim_frame == 13)
        g_ui_state = UI_IDLE;
}

/* 0800AF24: state 2, wake animation while a puff is already running: at the last frame -> puff
 * screen (state 3); meanwhile, if firing, (re)apply the start duties every ms. */
FW_KEEP
void fn_0800af24(void)
{
    fn_08003074();
    if (g_anim_frame == 13) {
        g_ui_state = UI_FIRE;
        g_flags_da |= DA_LED_BUSY;
    } else if (g_flags_d8 & D8_FIRING) {
        g_idle_t10 = 0;
        fn_08009904();
    }
}

/* 0800AE00: state 3, puff. While firing: puff screen, 10 ms regulation. When PA2 drops or the
 * heater stopped: heaters off, after-puff screen (state 13), add the puff length to the usage
 * counters (dual mode counts x 1.67). */
FW_KEEP
void fn_0800ae00(void)
{
    if (g_flags_d8 & D8_FIRING) {
        g_idle_t10 = 0;
        if (g_fire_t10_shown != g_fire_t10)
            g_fire_t10_shown = g_fire_t10;
        fn_080085c4();
        if (!(g_flags_da & DA_LED_BUSY)) {
            fn_08009364();
        } else {
            fn_08009364();
            fn_080075a8();
        }
    }
    if (HAL_GPIO_ReadPin(GPIOA_PORT, PIN_DRAW) != 0 && (g_flags_d8 & D8_FIRING))
        return;

    if (g_flags_d8 & D8_FIRING) {
        g_flags_d8 &= ~D8_FIRING;
        fn_080015f8();
        fn_08009ad4();
    }
    if (g_flags_dd & DD_CHARGING)
        fn_0800a4cc();
    g_idle_t10 = 0;
    g_flags_d8 |= D8_ENTER;
    g_state_ms = 0;
    g_ui_state = UI_AFTER_PUFF;
    g_last_fire_t10 = g_fire_t10;
    if (g_dual == 0) {
        g_usage_t10 += g_last_fire_t10;
        g_single_t10 = (uint16_t)(g_single_t10 + g_last_fire_t10);
    } else {
        uint16_t w = (uint16_t)fn_080006cc(fn_080004a0(fn_08000688(g_last_fire_t10), 1.67));
        g_usage_t10 += w;
    }
}

/* 0800AFDC: state 4, switched off. After the off animation (last frame, not asleep): clear
 * DB_OFF and preset the 500 ms counter to 350; otherwise the charge display. */
FW_KEEP
void fn_0800afdc(void)
{
    if (g_flags_db & DB_OFF) {
        fn_08003074();
        if (g_anim_frame == 13 && g_sleeping == 0) {
            g_flags_db &= ~DB_OFF;
            g_chg_ms = 350;
        }
    } else {
        fn_0800a790();
    }
}

/* 0800B02C: state 5, switching off: on entry start the off screen; after 10 ms backlight off,
 * LED mode 6, -> state 4. */
FW_KEEP
void fn_0800b02c(void)
{
    if (g_state_ms >= 1 && (g_flags_d8 & D8_ENTER)) {
        g_flags_d8 &= ~D8_ENTER;
        g_state_ms = 0;
        g_idle_t10 = 0;
        fn_08006ad0();
    } else if (g_state_ms >= 10) {
        g_idle_t10 = 200;
        g_chg_anim_on = 0;
        fn_0800270c();
        fn_08006ad0();
        fn_0800a404();
        g_ui_state = UI_OFF;
    }
}

/* 0800B0C8: state 6, animation then state 7 (no writer of state 6 in this image). */
FW_KEEP
void fn_0800b0c8(void)
{
    fn_08003074();
    if (g_anim_frame == 13) {
        g_idle_t10 = 0;
        g_ui_state = UI_ON;
        fn_0800aaac();
    }
}

/* 0800B09C: state 7, switched on: clear the lockout, redraw, idle. */
FW_KEEP
void fn_0800b09c(void)
{
    g_idle_t10 = 0;
    g_ui_state = UI_IDLE;
    g_flags_d8 &= ~D8_LOCKOUT;
    fn_0800638c();
}

/* 08009B78: state 8, low battery during a puff: on entry stop the heaters and end the puff
 * screen; after its animation (> 10 ms, last frame) back to idle. */
FW_KEEP
void fn_08009b78(void)
{
    fn_08003074();
    if (g_state_ms >= 2 && (g_flags_d8 & D8_ENTER)) {
        g_flags_d8 &= ~D8_ENTER;
        fn_080015f8();
        fn_08009ad4();
        g_idle_t10 = 0;
    } else if (g_state_ms > 10 && g_anim_frame == 13) {
        g_idle_t10 = 0;
        g_ui_state = UI_IDLE;
        if (!(g_flags_da & DA_NO_REDRAW))
            fn_0800638c();
    }
}

/* 08009B00: state 9, as state 8 without the heater stop (no writer of state 9 in this image). */
FW_KEEP
void fn_08009b00(void)
{
    fn_08003074();
    if (g_state_ms >= 2 && (g_flags_d8 & D8_ENTER)) {
        g_flags_d8 &= ~D8_ENTER;
        g_idle_t10 = 0;
        fn_08009ad4();
    } else if (g_state_ms > 10 && g_anim_frame == 13) {
        g_idle_t10 = 0;
        g_ui_state = UI_IDLE;
        if (!(g_flags_da & DA_NO_REDRAW))
            fn_0800638c();
    }
}

/* 080096DC: state 10, PVD brown-out during a puff: same flow as state 8. */
FW_KEEP
void fn_080096dc(void)
{
    fn_08003074();
    if (g_state_ms >= 2 && (g_flags_d8 & D8_ENTER)) {
        g_flags_d8 &= ~D8_ENTER;
        fn_080015f8();
        fn_08009ad4();
        g_idle_t10 = 0;
    } else if (g_state_ms > 10 && g_anim_frame == 13) {
        g_idle_t10 = 0;
        g_ui_state = UI_IDLE;
        if (!(g_flags_da & DA_NO_REDRAW))
            fn_0800638c();
    }
}

/* 0800AA3C: state 11, 10 s puff cut-off: on entry heaters off, end the puff screen, redraw;
 * after 10 ms back to idle. */
FW_KEEP
void fn_0800aa3c(void)
{
    if (g_state_ms >= 2 && (g_flags_d8 & D8_ENTER)) {
        g_flags_d8 &= ~D8_ENTER;
        fn_080015f8();
        fn_08009ad4();
        if (!(g_flags_da & DA_NO_REDRAW))
            fn_0800638c();
        g_idle_t10 = 0;
    } else if (g_state_ms > 10) {
        g_idle_t10 = 0;
        g_ui_state = UI_IDLE;
        g_state_ms = 0;
    }
}

/* 08009D50: state 12, draw held 6 s while switched off: show a screen for 3 s, then blank the
 * display, backlight and LEDs off, back to state 4. */
FW_KEEP
void fn_08009d50(void)
{
    if (g_state_ms >= 1 && (g_flags_d8 & D8_ENTER)) {
        g_flags_d8 &= ~D8_ENTER;
        fn_08006ad0();
        fn_08009d38();
        fn_080075a8();
    } else if (g_state_ms > 3000) {
        g_idle_t10 = 0;
        g_ui_state = UI_OFF;
        g_fire_t10 = 0;
        fn_0800270c();
        fn_080026f8();
        fn_08006428(0, 0, 80, 160, 0);
    }
}

/* 08009DD0: state 13, after a puff: summary screen for 2.5 s, then idle and redraw. */
FW_KEEP
void fn_08009dd0(void)
{
    if (g_state_ms >= 1 && (g_flags_d8 & D8_ENTER)) {
        g_flags_d8 &= ~D8_ENTER;
        fn_0800148c();
    } else if (g_state_ms > 2500) {
        g_idle_t10 = 0;
        g_ui_state = UI_IDLE;
        g_fire_t10 = 0;
        fn_0800638c();
    } else {
        fn_08009dc8();      /* stock tests >= 1250 ms here but calls fn_08009dc8 either way */
    }
}
