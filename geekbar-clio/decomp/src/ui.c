/* REPLACES: ui_home ui_state1 ui_state2 ui_state4_boot ui_state7 ui_battery_screen fn_08001bb4 */

/*
 * ui.c -- UI state handlers of the Geekbar Clio Platinum battery pod (80x160 TFT).
 *
 * app_main calls one handler per main-loop iteration according to g_ui_state (0x20000324).
 * Each handler does its work only on a 250 Hz tick (bit 0 of g_tick_flags, set by the TIM16
 * callback), clears the bit and increments g_scr_ticks (ticks spent in the current screen).
 * All timing constants below are therefore in 4 ms ticks.
 *
 * Screen layout (see tools/notes_ui.md for the full picture):
 *   header  y 0..27  : box (1,3,46x15) + battery % at (46,4); box (1,17,29x12) + pod % at (46,17)
 *   panel   y 28..159: mode-coloured background (fn_08002840) or the breathing animation
 *   charging view    : big digits at (25,28) pod / (25,108) battery, 5-bar icons at (6,53) /
 *                      (6,134), 16x14 caps at (56,28) / (56,108)
 *
 * fn_08001bb4 is not a state handler: app_main calls it on the slow tick (g_sys_flags bit 0)
 * to watch the ch9 rail (PB1) and switch to the MSG_RAIL message or redraw the home header.
 *
 * Stock accesses g_ui_state, g_msg_code, g_ui_events, g_link_mode as bytes and the flag words
 * (g_tick_flags, g_ui_events32, g_sys_flags, g_ctrl_flags, g_btn_latch, g_flags) as 32-bit
 * read-modify-writes; this file keeps the same widths so the final SRAM image matches.
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "ui.h"

/* The header: two boxes and two 2-digit numbers (battery %, pod %). */
static void draw_header_numbers(void)
{
    draw_number(46, 4, g_batt_pct8, 1);
    fill_rect(1, 3, 46, 15, RGB_HDR_BOX_A);
    fill_rect(1, 17, 29, 12, RGB_HDR_BOX_B);
    draw_number(46, 17, g_pod_pct8, 1);
}

/* Arm g_tick_flags bits 4 and 5 and restart g_armed_ctr, once per screen (not when bit 5 is
 * already set). Every screen does this at a different phase of g_scr_ticks. */
static void arm_tick_flags(void)
{
    if (g_tick_flags8 & 0x20)
        return;
    g_tick_flags |= 0x20;
    g_tick_flags |= 0x10;
    g_armed_ctr = 0;
}

/* Common prologue: run only on a pending tick, consume it, count the tick. Returns 0 if the
 * handler must return at once. */
static int tick_begin(void)
{
    if (!(g_tick_flags8 & TICK_PENDING))
        return 0;
    g_tick_flags &= ~TICK_PENDING;
    g_scr_ticks = g_scr_ticks + 1;
    return 1;
}

/* Leave the current screen for the message screen with the given code. */
static void goto_message(uint8_t code)
{
    g_scr_ticks = 0;
    g_msg_code = code;
    g_ui_state8 = UI_MESSAGE;
}

/* The breathing panel of ui_state1 / ui_state7, every 25 ticks (100 ms): step runs 0..19 up,
 * then down (dir 1 / 2), the panel is repainted in base + step * 0x6400 (+ 0x1180), the header
 * boxes and numbers are redrawn on top. */
static void panel_breathe_step(void)
{
    if (g_anim.dir == 1) {
        if (g_anim.step < 19)
            g_anim.step = g_anim.step + 1;
        else
            g_anim.dir = 2;
    }
    if (g_anim.dir == 2) {
        if (g_anim.step != 0) {
            g_anim.step = g_anim.step - 1;
        } else {
            g_anim.dir = 1;
            g_anim.cycles = g_anim.cycles + 1;
        }
    }
    g_anim.rgb = g_anim.base + g_anim.step * PANEL_STEP;
    fill_rect(0, HDR_H, SCR_W, SCR_H - HDR_H, g_anim.rgb + PANEL_OFFSET);
    fill_rect(1, 17, 29, 12, RGB_HDR_BOX_B);
    fill_rect(1, 3, 46, 15, RGB_HDR_BOX_A);
    draw_number(46, 4, g_batt_pct8, 1);
    draw_number(46, 17, g_pod_pct8, 1);
}

/* "charging" condition shared by the home screens: activity level nonzero and the rail up. */
static int charging_view(void)
{
    return g_act_level16 != 0 && (FW_U8(0x200001CC) & FLAG_RAIL_UP);
}

/*
 * ui_home -- UI state 0 (0x08007430): the home screen and the sleep decision.
 *
 * tick 1       : reset the icon animation (g_shown_batt/pod = current %), draw either the blue
 *                charging background or the mode panel + header.
 * tick 10001   : blank the screen unless the link status says charging (16).
 * % 500 == 1   : batt_gauge_update() (twice: both checks run).
 * while g_pod[8] == 0 (no pod fault):
 *   >= 2000    : blank once (g_sys_flags bit 2) unless charging with link status 16;
 *   every 71   : (if < 2000 or charging) animate the shown % towards the real % in steps of 20
 *                and redraw: charging view -> big digits + icons; else header numbers when they
 *                changed (pod connected) or the battery number only (no pod).
 * % 51 == 50   : arm g_tick_flags bits 4/5 (not while g_ctrl_flags bit 2 is set).
 * g_ui_events  : bit0 clear -> g_btn_latch |= 1. bit0 set: idle counter reset, screen unblanked,
 *                bit1 -> UI_PUFF, bit2..5 -> MSG_BTN1..4, else MSG_BTN4 (all need g_btn_latch bit0).
 * sleep        : if rail down and (g_hold_ctr >= 11 or g_idle_ctr >= 1900): zero g_nvm_f6, the
 *                idle counter, g_hold_timer, 0x278/0x27C, enter_stop(); on wake remember
 *                whether a pod was connected (g_wake_pod_st = 2 / 0) and, with no charger,
 *                clear the 40-byte link block 0x200007B4.
 */
void ui_home(void)
{
    if (!tick_begin())
        return;

    if (g_scr_ticks == 1) {
        __aeabi_memclr((void *)0x20000441, 8);
        g_anim.base = 0;
        g_anim.step = 0;
        g_anim.rgb = 0;
        g_anim_flags32 = 0;
        g_shown_batt = g_batt_pct8;
        g_shown_pod = g_pod_pct8;
        if (g_pod[8] == 0 && charging_view()) {
            fill_rect(0, 0, SCR_W, SCR_H, RGB_CHARGING_BG);
        } else {
            fn_08002840(0);
            draw_header_numbers();
        }
    }

    if (g_link_status != 16 && g_scr_ticks == 10001)
        fill_rect(0, 0, SCR_W, SCR_H, RGB_BLACK);

    if (g_scr_ticks % 500 == 1)
        batt_gauge_update();

    if (g_pod[8] == 0) {
        if (g_scr_ticks >= HOME_BLANK_TICKS) {
            if (g_link_status == 16 && (FW_U8(0x200001CC) & FLAG_RAIL_UP)) {
                g_sys_flags &= ~SYS_SCREEN_BLANK;
            } else if (!(g_sys_flags8 & SYS_SCREEN_BLANK)) {
                fill_rect(0, 0, SCR_W, SCR_H, RGB_BLACK);
                g_sys_flags |= SYS_SCREEN_BLANK;
            }
        }
        if ((g_scr_ticks < HOME_BLANK_TICKS || charging_view()) && g_scr_ticks % 71 == 70) {
            /* icon fill animation: shown value climbs by 20 per step towards the real % */
            if ((int)g_batt_pct16 >= 100)
                g_shown_batt = 100;
            else if (g_shown_batt >= 100)
                g_shown_batt = g_batt_pct8;
            else
                g_shown_batt = g_shown_batt + 20;
            if ((int)g_pod_pct16 >= 100)
                g_shown_pod = 100;
            else if (g_shown_pod >= 100)
                g_shown_pod = g_pod_pct8;
            else
                g_shown_pod = g_shown_pod + 20;

            if (FW_U8(0x200001CC) & FLAG_POD_CONNECTED) {
                if (charging_view()) {
                    fill_rect(56, 28, 16, 14, RGB_ICON_CAP);
                    fill_rect(56, 108, 16, 14, RGB_ICON_CAP);
                    draw_icon(6, 134, g_shown_batt, 1);
                    draw_icon(6, 53, g_shown_pod, 1);
                    g_drawn_batt = g_batt_pct16;
                    draw_digit(25, 108, g_batt_pct8, 1);
                    g_drawn_pod = g_pod_pct16;
                    draw_digit(25, 28, g_pod_pct8, 1);
                } else if (g_drawn_batt != g_batt_pct16 || g_drawn_pod != g_pod_pct16) {
                    fill_rect(1, 3, 46, 15, RGB_HDR_BOX_A);
                    g_drawn_batt = g_batt_pct16;
                    draw_number(46, 4, g_batt_pct8, 1);
                    g_drawn_pod = g_pod_pct16;
                    draw_number(46, 17, g_pod_pct8, 1);
                }
            } else {
                if (charging_view()) {
                    draw_digit(25, 108, g_batt_pct8, 1);
                    draw_icon(6, 134, g_shown_batt, 1);
                    draw_icon(6, 53, g_shown_pod, 0);
                    fill_rect(56, 108, 16, 14, RGB_ICON_CAP);
                } else {
                    draw_number(46, 4, g_batt_pct8, 1);
                }
            }
        }
    }

    if (g_scr_ticks % 500 == 1)
        batt_gauge_update();

    if (!(g_ctrl_flags8 & CTRL_SUSPENDED) && g_scr_ticks % 51 == 50)
        arm_tick_flags();

    if (!(g_ui_events & 0x01))
        g_btn_latch = (g_btn_latch & ~1u) | 1u;

    if (g_ui_events & 0x01) {
        g_idle_ctr = 0;
        g_sys_flags &= ~SYS_SCREEN_BLANK;
        if ((g_ui_events & 0x02) && (g_btn_latch8 & 1)) {
            g_scr_ticks = 0;
            g_ui_state8 = UI_PUFF;
            return;
        }
        if ((g_ui_events & 0x04) && (g_btn_latch8 & 1)) {
            goto_message(MSG_BTN1);
            return;
        }
        if ((g_ui_events & 0x08) && (g_btn_latch8 & 1)) {
            goto_message(MSG_BTN2);
            return;
        }
        if ((g_ui_events & 0x10) && (g_btn_latch8 & 1)) {
            goto_message(MSG_BTN3);
            return;
        }
        if ((g_ui_events & 0x20) && (g_btn_latch8 & 1)) {
            goto_message(MSG_BTN4);
            return;
        }
        goto_message(MSG_BTN4);
        return;
    }

    /* the sleep decision */
    if (FW_U8(0x200001CC) & FLAG_RAIL_UP)
        return;
    if (g_hold_ctr < HOLD_SLEEP_COUNT && g_idle_ctr < IDLE_SLEEP_TICKS)
        return;
    g_nvm_f6 = 0;
    g_idle_ctr = 0;
    g_hold_timer = 0;
    g_ctr_0278 = 0;
    g_ctr_027c = 0;
    enter_stop();
    g_wake_pod_st = (FW_U8(0x200001CC) & FLAG_POD_CONNECTED) ? 2 : 0;
    g_scr_ticks = 0;
    if (g_charger_flag == 0)
        __aeabi_memclr((void *)0x200007B4, 40);
}

/*
 * ui_state1 -- UI state 1 (0x0800623C): the puff screen (breathing mode-coloured panel).
 *
 * g_idle_ctr is held at 0. While g_link_mode != 0 and the activity level (0x36C) is 0,
 * g_puff_acc (0x370, NVM field f4) grows by 6 per tick. Tick 1: g_msg_code = 0, animation reset with the mode
 * colour (1: 0x08A6B8, 2: 0x00D6B8, 3: 0x1076B8; mode 0 keeps 0), panel + header drawn,
 * dir = 1. Every 25 ticks: panel_breathe_step(). Exits: g_ui_events bits 2..5 -> MSG_BTN1..4;
 * bit 0 clear -> UI_AFTER with g_hold_timer = 500 and g_ui_events cleared. Every 126 ticks the
 * tick flags are armed. If the pod disconnects: back to UI_HOME, g_ui_events = 0, 0x350 = 0.
 */
void ui_state1(void)
{
    if (!tick_begin())
        return;
    g_idle_ctr = 0;
    if (g_link_mode != 0 && g_act_level16 == 0)
        g_puff_acc = g_puff_acc + 6;

    if (g_scr_ticks == 1) {
        g_msg_code = MSG_NONE;
        g_anim.base = 0;
        g_anim.step = 0;
        g_anim.rgb = 0;
        g_anim_flags32 = 0;
        if (g_mode == 1)
            g_anim.base = RGB_PUFF_M1;
        else if (g_mode == 2)
            g_anim.base = RGB_PUFF_M2;
        else if (g_mode == 3)
            g_anim.base = RGB_PUFF_M3;
        fill_rect(0, HDR_H, SCR_W, SCR_H - HDR_H, g_anim.base + PANEL_OFFSET);
        fill_rect(0, 0, SCR_W, HDR_H, RGB_BLACK);
        draw_number(46, 4, g_batt_pct8, 1);
        draw_number(46, 17, g_pod_pct8, 1);
        fill_rect(1, 17, 29, 12, RGB_HDR_BOX_B);
        fill_rect(1, 3, 46, 15, RGB_HDR_BOX_A);
        g_anim.dir = 1;
    }

    if (g_scr_ticks % 25 == 24)
        panel_breathe_step();

    if ((g_ui_events & 0x04) == 0x04) {
        goto_message(MSG_BTN1);
        return;
    }
    if ((g_ui_events & 0x08) == 0x08) {
        goto_message(MSG_BTN2);
        return;
    }
    if ((g_ui_events & 0x10) == 0x10) {
        goto_message(MSG_BTN3);
        return;
    }
    if ((g_ui_events & 0x20) == 0x20) {
        goto_message(MSG_BTN4);
        return;
    }
    if (!(g_ui_events & 0x01)) {
        g_hold_timer = 500;
        g_ui_events = 0;
        g_scr_ticks = 0;
        g_ui_state8 = UI_AFTER;
        return;
    }

    if (g_scr_ticks % 126 == 125)
        arm_tick_flags();

    g_idle_ctr = 0;
    if (!(g_ui_events & 0x01))          /* never true here (bit 0 is set), kept as in stock */
        g_btn_latch = (g_btn_latch & ~1u) | 1u;
    if (!(FW_U8(0x200001CC) & FLAG_POD_CONNECTED)) {
        g_ui_events = 0;
        g_scr_ticks = 0;
        g_ui_state8 = UI_HOME;
        g_ui_events32 &= ~2u;
        FW_U16(0x20000350) = 0;
    }
}

/*
 * ui_state2 -- UI state 2 (0x080024A0): full-screen message, colour by g_msg_code.
 *
 * Holds g_idle_ctr, 0x2A0 and 0x228 at 0, counts 0x27C. Tick 1: black, then
 *   code 1, 8 -> 0x1CF6B8; 2 -> 0x1DBEB8; 3 -> 0x1D5AB8; 4, 7 -> 0x1DBEB8 (whole screen);
 *   code 6 -> band (0,60,80,40) 0x1E3D98; code 5 -> band (0,60,80,43) 0x1E22B8.
 * Every 100 ticks the tick flags are armed. After 750 ticks (3 s; 500 = 2 s for codes 5/6):
 * code 8 bumps g_hold_ctr; g_hold_timer = 500, code 0, screen unblanked, g_idle_ctr = 5000 if
 * the activity level is 0 (sleep soon) else 0, bl_on(), UI_HOME.
 */
void ui_state2(void)
{
    uint32_t limit = MSG_LONG_TICKS;

    if (!tick_begin())
        return;
    g_ctr_027c = g_ctr_027c + 1;
    g_idle_ctr = 0;
    g_ctr_02a0 = 0;
    g_inact_0228 = 0;

    if (g_scr_ticks == 1) {
        fill_rect(0, 0, SCR_W, SCR_H, RGB_BLACK);
        if (g_msg_code == MSG_LOW || g_msg_code == MSG_BTN1)
            fill_rect(0, 0, SCR_W, SCR_H, RGB_MSG_1_8);
        if (g_msg_code == MSG_BTN2)
            fill_rect(0, 0, SCR_W, SCR_H, RGB_MSG_2_4_7);
        if (g_msg_code == MSG_BTN3)
            fill_rect(0, 0, SCR_W, SCR_H, RGB_MSG_3);
        if (g_msg_code == MSG_RAIL || g_msg_code == MSG_BTN4)
            fill_rect(0, 0, SCR_W, SCR_H, RGB_MSG_2_4_7);
        if (g_msg_code == MSG_6)
            fill_rect(0, 60, SCR_W, 40, RGB_MSG_6);
        if (g_msg_code == MSG_5)
            fill_rect(0, 60, SCR_W, 43, RGB_MSG_5);
    }

    if (g_scr_ticks % 100 == 99)
        arm_tick_flags();

    if (g_msg_code == MSG_5 || g_msg_code == MSG_6)
        limit = MSG_SHORT_TICKS;
    if (g_scr_ticks < limit)
        return;

    if (g_msg_code == MSG_LOW)
        g_hold_ctr = g_hold_ctr + 1;
    g_hold_timer = 200;
    g_scr_ticks = 0;
    g_msg_code = MSG_NONE;
    g_sys_flags &= ~SYS_SCREEN_BLANK;
    if (g_act_level16 == 0)
        g_idle_ctr = 5000;
    else
        g_idle_ctr = 0;
    g_hold_timer = 500;
    bl_on();
    g_ui_state8 = UI_HOME;
}

/*
 * ui_state4_boot -- UI state 4 (0x08006874): the initial state after reset.
 *
 * Tick 1: g_batt_bars / g_pod_bars = % / 10, two large glyphs draw_digit(0,80,10) and
 * draw_digit(30,80,11) (a two-letter logo). Tick 300: mode panel + header. Tick 800 (3.2 s):
 * if the button PA0 reads high g_idle_ctr = 2249 (immediately overwritten), UI_HOME,
 * g_ctrl_flags bit 2 cleared (main-loop tasks start running), g_idle_ctr = 1500 (so the first
 * sleep comes after 400 more idle ticks = 1.6 s). No GPIO writes happen here.
 */
void ui_state4_boot(void)
{
    if (!tick_begin())
        return;

    if (g_scr_ticks == BOOT_SPLASH_TICKS) {
        fn_08002840(0);
        draw_header_numbers();
    }
    if (g_scr_ticks == 1) {
        g_batt_bars = (uint8_t)((int)g_batt_pct16 / 10);
        g_pod_bars = (uint8_t)((int)g_pod_pct16 / 10);
        draw_digit(0, 80, 10, 1);
        draw_digit(30, 80, 11, 1);
    }
    if (g_scr_ticks % BOOT_DONE_TICKS == 0) {
        if (HAL_GPIO_ReadPin(GPIOA, 1) == 1)
            g_idle_ctr = 2249;
        g_ui_state8 = UI_HOME;
        g_scr_ticks = 0;
        g_ctrl_flags &= ~CTRL_SUSPENDED;
        g_idle_ctr = 1500;
    }
}

/*
 * ui_state7 -- UI state 7 (0x0800714C): after the puff; the panel keeps breathing.
 *
 * g_idle_ctr held at 0. % 250 == 1: batt_gauge_update(). Every 25 ticks: panel_breathe_step()
 * (the animation block is not reset, it continues from ui_state1). Exits:
 *   g_ui_events bit 1          -> UI_PUFF again.
 *   activity level == 1 & rail -> after 1000 ticks: g_hold_timer = 200, g_link_mode = 0, bl_on,
 *                                 UI_HOME (before that only the tick-flag arming below runs).
 *   tick 1000, no message, charger flag set -> screen unblanked, bl_on, counters 0x278/0x27C,
 *                                 0x368 and the battery % (u16) zeroed, MSG_LOW, g_link_mode = 3,
 *                                 UI_MESSAGE.
 *   >= 2000 ticks (8 s)        -> blue charging background (no pod fault, activity, rail) with
 *                                 g_scr_ticks = 0, else g_scr_ticks = 1900 and the screen marked
 *                                 blank; then g_hold_timer = 200, bl_on, unblank, UI_HOME.
 *   % 101 == 100               -> arm the tick flags.
 */
void ui_state7(void)
{
    if (!tick_begin())
        return;
    g_idle_ctr = 0;

    if (g_scr_ticks % 250 == 1)
        batt_gauge_update();
    if (g_scr_ticks % 25 == 24)
        panel_breathe_step();

    if ((g_ui_events & 0x02) == 0x02) {
        g_scr_ticks = 0;
        g_ui_state8 = UI_PUFF;
        return;
    }
    if (g_act_level16 == 1 && (FW_U8(0x200001CC) & FLAG_RAIL_UP)) {
        if (g_scr_ticks >= 1000) {
            g_hold_timer = 200;
            g_scr_ticks = 0;
            g_link_mode = 0;
            bl_on();
            g_ui_state8 = UI_HOME;
            return;
        }
    } else if (g_scr_ticks == 1000 && g_msg_code == MSG_NONE && g_charger_flag == 1) {
        g_sys_flags &= ~SYS_SCREEN_BLANK;
        g_hold_timer = 200;
        bl_on();
        g_sys_flags &= ~SYS_SCREEN_BLANK;
        g_idle_ctr = 0;
        g_scr_ticks = 0;
        g_ctr_0278 = 0;
        g_ctr_027c = 0;
        g_tx_addend = 0;
        g_batt_pct16 = 0;
        g_msg_code = MSG_LOW;
        g_link_mode = 3;
        g_ui_state8 = UI_MESSAGE;
        return;
    } else if (g_scr_ticks >= AFTER_TIMEOUT_TICKS) {
        if (g_pod[8] == 0 && charging_view()) {
            fill_rect(0, 0, SCR_W, SCR_H, RGB_CHARGING_BG);
            g_scr_ticks = 0;
        } else {
            g_scr_ticks = 1900;
            g_sys_flags |= SYS_SCREEN_BLANK;
        }
        g_hold_timer = 200;
        bl_on();
        g_sys_flags &= ~SYS_SCREEN_BLANK;
        g_idle_ctr = 0;
        g_ui_state8 = UI_HOME;
        return;
    }

    if (g_scr_ticks % 101 == 100)
        arm_tick_flags();
}

/*
 * ui_battery_screen -- UI state 8 (0x08000D34): a 1 s panel wipe in the mode colour.
 *
 * 0x228 and g_idle_ctr held at 0. Tick 1: g_msg_code = 0, animation reset with the mode colour
 * (1: 0x19D6B8, 2: 0x1846B8, 3: 0x1B66B8), header drawn (black band + numbers). Every 51 ticks:
 * step up to 3 and repaint the panel in base + step * 0x6400 + 0x1180; arm the tick flags.
 * After 250 ticks: UI_MESSAGE with MSG_LOW (counters 0x278/0x27C/0x368 and the battery % (u16)
 * zeroed) if no message was pending and the charger flag is set, else UI_HOME.
 */
void ui_battery_screen(void)
{
    if (!tick_begin())
        return;
    g_inact_0228 = 0;
    g_idle_ctr = 0;

    if (g_scr_ticks == 1) {
        g_msg_code = MSG_NONE;
        g_anim.base = 0;
        g_anim.step = 0;
        g_anim.rgb = 0;
        g_anim_flags32 = 0;
        if (g_mode == 1)
            g_anim.base = RGB_BATT_M1;
        else if (g_mode == 2)
            g_anim.base = RGB_BATT_M2;
        else if (g_mode == 3)
            g_anim.base = RGB_BATT_M3;
        fill_rect(0, 0, SCR_W, HDR_H, RGB_BLACK);
        draw_header_numbers();
    }

    if (g_scr_ticks % 51 == 50) {
        if (g_anim.step < 3)
            g_anim.step = g_anim.step + 1;
        g_anim.rgb = g_anim.base + g_anim.step * PANEL_STEP;
        fill_rect(0, HDR_H, SCR_W, SCR_H - HDR_H, g_anim.rgb + PANEL_OFFSET);
    }
    if (g_scr_ticks % 51 == 50)
        arm_tick_flags();

    if (g_scr_ticks <= BATT_SCREEN_TICKS)
        return;
    g_scr_ticks = 0;
    if (g_msg_code == MSG_NONE && g_charger_flag == 1) {
        g_ctr_0278 = 0;
        g_ctr_027c = 0;
        g_tx_addend = 0;
        g_batt_pct16 = 0;
        g_msg_code = MSG_LOW;
        g_ui_state8 = UI_MESSAGE;
    } else {
        g_ui_state8 = UI_HOME;
    }
}

/*
 * fn_08001bb4 -- pod_rail_monitor (0x08001BB4): watches the ch9 (PB1) rail from the slow tick.
 *
 * Does nothing with a latched pod fault (g_pod[8] == 0x80) or while a message is on screen.
 * mv = ch9_read(). With the rail flagged up (g_flags bit 6) a drop detector runs on the block
 * 0x6F8: a rise of > 50 over the last value resets the drop count; a fall of > 50 while the
 * reading is in 1800..2700 counts a drop (max 9). With the flag clear the block is zeroed.
 *   flag clear: mv > 2800 for 21 consecutive calls -> flag set (g_rail_hi_ctr), else counter 0.
 *   flag set, mv < 1800 for 30 calls -> pod fault 0x80, MSG_RAIL on the message screen, flag
 *              cleared, g_idle_ctr and 0x36C zeroed, screen black, g_link_status = 0.
 *   flag set, mv > 1800 and more than 3 drops counted -> counters and g_link_status zeroed,
 *              screen unblanked, home header redrawn, UI_HOME, g_link_mode = 3 if the charger
 *              flag is set else 0, 0x214 = 0, 0x1B4 bit 1 cleared, 0x36C = 0, block zeroed, and
 *              the rail flag cleared.
 */
void fn_08001bb4(void)
{
    uint32_t mv;

    if (g_pod[8] == POD_FAULT)
        return;
    if (g_ui_state8 == UI_MESSAGE)
        return;
    mv = ch9_read();

    if (FW_U8(0x200001CC) & FLAG_RAIL_UP) {
        g_rail_now = mv;
        if (g_rail_now > g_rail_last + 50) {
            g_rail_cnt = 0;
            g_rail_last = g_rail_now;
        }
        if (g_rail_now + 50 < g_rail_last && g_rail_now > RAIL_DOWN_MV && g_rail_now < RAIL_DROP_MAX_MV) {
            if (g_rail_cnt < 9)
                g_rail_cnt = g_rail_cnt + 1;
            g_rail_last = g_rail_now;
        }
    } else {
        g_rail_cnt32 = 0;
        g_rail_last = 0;
        g_rail_now = 0;
    }

    if (!(FW_U8(0x200001CC) & FLAG_RAIL_UP)) {
        if (mv > RAIL_UP_MV) {
            uint8_t old = g_rail_hi_ctr;
            g_rail_lo_ctr = 0;
            g_rail_hi_ctr = old + 1;
            if (old >= 20) {
                g_rail_hi_ctr = 0;
                g_flags = (g_flags & ~FLAG_RAIL_UP) + FLAG_RAIL_UP;
            }
        } else {
            g_rail_hi_ctr = 0;
        }
        return;
    }

    if (mv < RAIL_DOWN_MV) {
        g_rail_hi_ctr = 0;
        g_rail_lo_ctr = g_rail_lo_ctr + 1;
        if ((int)g_rail_lo_ctr < 30)
            return;
        g_rail_lo_ctr = 0;
        if (g_pod[8] != 0)
            return;
        g_pod[8] = POD_FAULT;
        goto_message(MSG_RAIL);
        g_flags &= ~FLAG_RAIL_UP;
        g_idle_ctr = 0;
        g_act_level16 = 0;
        fill_rect(0, 0, SCR_W, SCR_H, RGB_BLACK);
        g_link_status = 0;
        return;
    }

    if (mv > RAIL_DOWN_MV && g_rail_cnt > 3) {
        g_rail_hi_ctr = 0;
        g_rail_lo_ctr = 0;
        g_link_status = 0;
        if (FW_U8(0x200001CC) & FLAG_RAIL_UP) {
            g_sys_flags &= ~SYS_SCREEN_BLANK;
            fill_rect(0, 0, SCR_W, HDR_H, RGB_BLACK);
            draw_header_numbers();
            g_ui_state8 = UI_HOME;
            g_idle_ctr = 0;
            g_scr_ticks = 0;
            g_link_mode = g_charger_flag ? 3 : 0;
            g_byte_0214 = 0;
            g_flags_01b4 &= ~2u;
            g_act_level16 = 0;
            g_rail_cnt32 = 0;
            g_rail_last = 0;
            g_rail_now = 0;
        }
        g_flags &= ~FLAG_RAIL_UP;
    }
}
