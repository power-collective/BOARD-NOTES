/*
 * tasks.c -- the three per-loop tasks app_main runs before the UI state switch (all gated on
 * flag bits the 250 Hz TIM16 tick sets, so each body runs once per 4 ms):
 *
 *   button_task      PA0 debounce (held > 5 ticks), single-click gesture (released >= 10 ticks
 *                    after one press): cycle g_mode 1 -> 2 -> 3 -> 1, persist it, show UI state 8.
 *   ui_housekeeping  charger detect on PA11 (active low): 60 low ticks -> charging (g_chg_state
 *                    1 or 2, sleep inhibit, UI reset, teal screen), 100 high ticks -> unplugged
 *                    (g_chg_state 0, UI reset, black screen). Persists the gauge % if it changed.
 *   session_task     pod session / charge-state machine (g_sess_state 0..3): when to power the
 *                    pod rail (PA6), when the pod or the battery is full, low-battery shutdown,
 *                    gauge % bookkeeping while on the charger. See tools/notes_tasks.md.
 *
 * Equivalence with the stock asm is exact in RAM effects and in the order of peripheral-touching
 * calls (pod_power_on/off, bl_on, nvm_write, fill_rect, HAL_GPIO_ReadPin). Byte / halfword
 * accesses mirror stock (g_ui_state and g_batt_pct are u32 elsewhere but only their low byte /
 * halfword is touched here). Stock reads a few RAM variables without using the result
 * (e.g. g_sess_state and g_flags bit 6 at 0x0800136A); RAM reads are not compared, so they are
 * left out where noted.
 *
 * (The REPLACES list must stay on one line: the Makefile reads it with sed.)
 */
/* REPLACES: session_task button_task ui_housekeeping */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "tasks.h"

/* ==========================================================================================
 *  ui_housekeeping -- 0x08001024 (584 B). Proposed name: charger_task.
 * ==========================================================================================
 *  Skipped in UI state 2 (screen-off / blank screen). Runs once per tick (g_tick_flags bit 7).
 *  g_chg_state == 0: PA11 low for > 60 consecutive ticks (~250 ms) = charger plugged in:
 *      clear the low-battery bookkeeping, set the sleep inhibit (g_flags bit 6), reset the UI
 *      timers, g_chg_state = 2 if the gauge is already 100 % else 1, reload the NVM record,
 *      g_chg_level = 1, g_pod_online = 0x10, zero the pod struct, paint the screen 0x0070B0,
 *      UI state 0.
 *  g_chg_state != 0: PA11 high for > 100 consecutive ticks (~400 ms) = unplugged:
 *      if the battery reads full (gauge >= 100 or > 4250 mV) while in a pod session, just mark
 *      "full" (g_chg_state = 2); otherwise, with no pod online, drop back to g_chg_state 0, UI
 *      state 0, black screen. Either way reload the NVM record and persist the gauge % if it
 *      differs from the stored one.
 */
void ui_housekeeping(void)
{
    if (g_ui_state8 == 2)
        return;
    if (!(g_tick_flags & 0x80))
        return;
    g_tick_flags &= ~0x80u;

    if (g_chg_state == 0) {
        /* waiting for a charger: PA11 low = present */
        if (HAL_GPIO_ReadPin(PIN_CHG_DET) != 0)
            return;
        g_chg_off_ticks = 0;
        ram_01e0_16 = 0;
        uint8_t n = g_chg_on_ticks;
        g_chg_on_ticks = (uint8_t)(n + 1);
        if (n <= 60)
            return;
        g_chg_on_ticks = 0;
        g_lowbatt_events = 0;
        ram_01e6 = 0;
        ram_01e4 = 0;
        g_charger_flag = 0;
        ram_01e6 = 0;
        g_flags |= 0x40;                     /* sleep inhibit while on the charger */
        g_sess_state = 0;
        g_ui_timer = 0;
        g_ui_t1 = 0;
        g_ui_t2 = 0;
        g_screen_ticks = 0;
        g_tick_flags &= ~0x04u;              /* home screen needs redrawing */
        g_chg_state = (g_batt_pct16 >= 100) ? 2 : 1;
        nvm_load((const uint32_t *)g_nvm_slot);
        g_chg_level = 1;
        g_pod_online = 0x10;
        g_hold_ctr = 0;
        __aeabi_memclr((void *)g_pod, 10);
        fill_rect(0, 0, 80, 160, 0x0070B0);
        ram_025d = 0;
        g_ui_state8 = 0;
        g_idle_ctr = 0;
        g_chg_on_ticks = 0;
        return;
    }

    /* on the charger: PA11 high = removed */
    if (HAL_GPIO_ReadPin(PIN_CHG_DET) != 1) {
        g_chg_off_ticks = 0;
        return;
    }
    ram_02fd = 0;
    g_chg_off_ticks = (uint8_t)(g_chg_off_ticks + 1);
    if (g_chg_off_ticks <= 100)
        return;
    if ((g_batt_pct16 >= 100 || g_batt_mv32 > MV_CHG_FULL) && g_pod_online == 0x10) {
        g_chg_state = 2;                     /* full, pod session continues */
    } else if (g_pod_online == 0) {
        g_tick_flags &= ~0x04u;
        g_ui_state8 = 0;
        g_idle_ctr = 0;
        g_screen_ticks = 0;
        g_sess_state = 0;
        g_misc_flags &= ~0x40u;
        g_chg_off_ticks = 0;
        g_link_flags &= ~0x02u;
        g_chg_state = 0;
        g_ui_state8 = 0;
        fill_rect(0, 0, 80, 160, 0x000000);
    }
    nvm_load((const uint32_t *)g_nvm_slot);
    if (g_nvm_pct != g_batt_pct16)
        nvm_write();
}

/* ==========================================================================================
 *  button_task -- 0x080019CC (452 B)
 * ==========================================================================================
 *  Once per tick (g_tick_flags bit 1). TIM16 counts g_hold_ticks while PA0 is low and
 *  g_release_ticks while it is high.
 *  Press: PA0 low and held > 5 ticks (> 20 ms) latches g_tick_flags bit 3 once per press:
 *      zero g_ui_timer / g_idle_ctr / g_screen_ticks, clear g_ui_flags bit 0; if the home
 *      screen is marked drawn (bit 2) that mark is consumed instead of counting the click,
 *      else the first press of a gesture sets g_click_count = 1.
 *  Release (g_hold_ticks back to 0): unlatch bit 3, clear g_btn_flags bit 4.
 *  Gesture: g_click_count != 0 and released for >= 10 ticks (40 ms): a single click
 *      (g_click_count == 1) in animation phase 0 / 4 / 8 and not in UI state 13 cycles the
 *      mode from the stored record: 0,1,2 -> +1; 3 -> 1 (so 1 -> 2 -> 3 -> 1), persists it,
 *      arms the redraw timer (g_evt_flags bit 5 + bit 4, g_evt_timer = 0), and shows UI state 8.
 *      Anything else cancels the gesture (g_click_count = g_click_timer = 0, bit 4 cleared).
 */
void button_task(void)
{
    if (!(g_tick_flags & 0x02))
        return;
    g_tick_flags &= ~0x02u;

    if (HAL_GPIO_ReadPin(PIN_BUTTON) == 0 && g_hold_ticks > 5) {
        /* pressed and past the debounce: latch once per press */
        if (!(g_tick_flags & 0x08)) {
            g_tick_flags |= 0x08;
            g_ui_timer = 0;
            g_idle_ctr = 0;
            g_ui_flags &= ~0x01u;
            if (g_tick_flags & 0x04)
                g_tick_flags &= ~0x04u;
            else if (g_click_count == 0)
                g_click_count = 1;
            g_screen_ticks = 0;
        }
    } else if (g_hold_ticks == 0) {
        /* released (or a sub-debounce bounce while the tick already counted a release) */
        g_tick_flags &= ~0x08u;
        g_btn_flags &= ~0x10u;
    }

    if (g_click_count == 0 || g_release_ticks < 10)
        return;
    if (g_ui_state8 != 13 &&
        (g_ui_anim == 4 || g_ui_anim == 8 || g_ui_anim == 0) &&
        g_click_count == 1) {
        if (!(g_evt_flags & 0x20)) {
            g_evt_flags |= 0x20;
            g_evt_flags |= 0x10;
            g_evt_timer = 0;
        }
        nvm_load((const uint32_t *)g_nvm_slot);
        g_mode = (uint8_t)g_nvm_mode;
        if (g_mode >= 3)
            g_mode = 1;
        else
            g_mode = (uint8_t)(g_mode + 1);
        nvm_write();
        g_ui_sub = 0;
        g_ui_state8 = 8;
        g_screen_ticks = 0;
        g_click_count = 0;
        return;
    }
    g_click_count = 0;
    g_click_timer = 0;
    g_tick_flags &= ~0x10u;
}

/* ==========================================================================================
 *  session_task -- 0x0800126C (1888 B)
 * ========================================================================================== */

/* set g_chg_level from the pod's reported percentage: 1 = charging, 2 = full */
static void chg_level_from_pod_pct(void)
{
    g_chg_level = (g_pod_pct16 < 100) ? 1 : 2;
}

/* arm the 50-tick redraw timer once (g_evt_flags bit 5), with an immediate redraw request (bit 4) */
static void arm_redraw_timer(void)
{
    if (!(g_evt_flags & 0x20)) {
        g_evt_flags |= 0x20;
        g_evt_flags |= 0x10;
        g_evt_timer = 0;
    }
}

/* reload the NVM record and persist it if the stored gauge % differs from the live one */
static void nvm_sync_pct(void)
{
    nvm_load((const uint32_t *)g_nvm_slot);
    if (g_nvm_pct != g_batt_pct16)
        nvm_write();
}

/* common tail of the "battery empty" shutdowns: UI state 2 (screen off), sub-state 8 */
static void ui_to_blank(void)
{
    g_screen_ticks = 0;
    g_ui_t1 = 0;
    g_ui_t2 = 0;
    g_chg_level = 0;
    g_batt_pct16 = 0;
    g_screen_ticks = 0;
    g_ui_sub = 8;
    g_ui_state8 = 2;
}

/* state 0: pod rail off, deciding whether to power it (or that the battery is empty) */
static void sess_idle(void)
{
    if (g_pod_online == 0x10) {
        /* in a session: the pod reports its own voltage; > 4150 mV for 50 ticks = pod full */
        if (g_pod_mv > MV_POD_FULL) {
            g_pod_hi_ticks = (uint8_t)(g_pod_hi_ticks + 1);
            if (g_pod_hi_ticks > 50) {
                if (g_chg_level < 2)
                    g_chg_level = 2;
                g_pod_pct16 = 100;
                g_pod_hi_ticks = 0;
            }
        } else {
            g_pod_hi_ticks = 0;
        }
        /* battery > 4350 mV for 50 ticks: let the gauge climb 1 % per 3000 ticks */
        if (g_batt_mv32 > MV_BATT_HI) {
            g_batt_hi_ticks = (uint8_t)(g_batt_hi_ticks + 1);
            if (g_batt_hi_ticks > 50) {
                if (g_batt_pct16 < 100) {
                    if (g_screen_ticks % TICKS_GAUGE_STEP == 0)
                        g_batt_pct16 = (uint16_t)(g_batt_pct16 + 1);
                } else {
                    g_batt_hi_ticks = 0;
                }
            }
        } else {
            g_batt_hi_ticks = 0;
        }
    }

    if (pod_seq == 0x80 || (g_chg_state == 1 && (g_flags & 0x40))) {
        bl_on();                            /* charging from USB: keep the screen on, rail as is */
        return;
    }
    pod_power_off();
    if (!(g_flags & 0x02)) {
        /* no pod attached */
        pod_power_off();
        bl_on();
        if (g_chg_level < 2)
            g_chg_level = 0;
        g_nopod_ticks = 0;
        return;
    }
    /* pod attached, rail off: every ~100 ticks decide what to do */
    uint32_t n = g_nopod_ticks;
    g_nopod_ticks = n + 1;
    if (n <= 100)
        return;
    g_nopod_ticks = 0;
    if (g_chg_level == 2 && g_pod_mv < MV_POD_LOW && g_pod_pct16 < 100)
        g_chg_level = 1;                    /* pod drained below 4030 mV: back to charging */
    if (g_chg_level == 2) {
        bl_on();
        pod_power_off();
        return;
    }
    if (g_pod_online != 0)
        return;
    /* pod attached but no link yet */
    /* stock: > 3550 -> ok; else (< 3650, always true here) -> empty; a third test on the gauge
     * being 0 is unreachable */
    if (g_batt_mv32 > MV_BATT_LOW) {
        if (g_chg_level == 0 && g_pod_mv < MV_POD_LOW) {
            chg_level_from_pod_pct();
            g_sess_state = 1;               /* -> power the pod */
            return;
        }
        if (g_pod_mv < MV_POD_FULL) {
            chg_level_from_pod_pct();
            g_sess_state = 1;
            return;
        }
        if (!(g_chg_state == 1 && (g_flags & 0x40)))
            g_chg_level = 2;                /* pod already full: nothing to do */
        g_evt_flags |= 0x10;
        return;
    }
    /* battery <= 3550 mV with a pod to charge: empty */
    g_pod_lowbatt = 1;
    g_chg_level = 0;
    g_batt_pct16 = 0;
    nvm_sync_pct();
    if (g_charger_flag != 0)
        return;
    g_chg_level = 0;
    g_charger_flag = 1;
    arm_redraw_timer();
    g_sess_state = 3;
    g_lowbatt_events = (uint8_t)(g_lowbatt_events + 1);
    pod_power_off();
    ui_to_blank();
}

/* state 1: power the pod rail (unless the battery is flagged empty) */
static void sess_power_up(void)
{
    if (g_chg_state == 1)
        g_charger_flag = 0;                 /* on the charger the empty flag does not apply */
    if (g_charger_flag != 0) {
        g_charger_flag = 1;
        g_chg_level = 0;
        arm_redraw_timer();
        g_screen_ticks = 0;
        g_ui_t1 = 0;
        g_ui_t2 = 0;
        g_pod_pct16 = g_chg_pct_start;
        g_ui_anim = 0;
        g_batt_pct16 = 0;
        nvm_sync_pct();
        g_ui_sub = 8;
        g_ui_state8 = 2;
        g_sess_state = 3;
        return;
    }
    if (g_charger_flag == 0) {              /* always true here (stock re-reads it) */
        pod_power_on();
        g_pod_online = 0x20;
        g_sess_state = 2;
    }
}

/* state 2: pod rail on, waiting for the pod to fill or the battery to run down */
static void sess_powered(void)
{
    if (g_chg_state == 1 && (g_flags & 0x40))
        return;                             /* on USB: stay powered */
    if (g_pod_mv > MV_POD_FULL || g_pod_pct16 == 100) {
        /* pod full for > 100 ticks: rail off */
        g_s2_low_ticks = 0;
        uint8_t n = g_s2_full_ticks;
        g_s2_full_ticks = (uint8_t)(n + 1);
        if (n <= 100)
            return;
        g_s2_full_ticks = 0;
        if (!(g_chg_state == 1 && (g_flags & 0x40)))
            g_chg_level = 2;
        g_sess_state = 3;
        pod_power_off();
        if (g_chg_level == 2)
            g_evt_flags |= 0x10;
        return;
    }
    if (g_chg_state != 0) {
        g_s2_low_ticks = 0;
        g_s2_full_ticks = 0;
        return;
    }
    if (g_batt_mv32 > MV_BATT_S2_OK) {
        if (g_batt_mv32 > MV_BATT_S2_OK + 100 || g_batt_pct16 != 0) {
            g_s2_low_ticks = 0;             /* battery fine */
            return;
        }
    }
    /* battery <= 3450 mV, or 3451..3550 with the gauge at 0: empty after 50 ticks */
    uint8_t n = g_s2_low_ticks;
    g_s2_low_ticks = (uint8_t)(n + 1);
    if (n <= 50)
        return;
    g_s2_low_ticks = 0;
    if (g_charger_flag != 0)
        return;
    pod_power_off();
    g_chg_level = 0;
    g_batt_pct16 = 0;
    nvm_sync_pct();
    g_charger_flag = 1;
    g_sess_state = 3;
    g_batt_pct16 = 0;
    g_pod_lowbatt = 1;
    ui_to_blank();
    arm_redraw_timer();
}

/* state 3: done (pod full or battery empty); a long button hold (>= 11) ends the link state */
static void sess_done(void)
{
    if (g_hold_ctr >= 11)
        g_pod_online = 0;
}

/*
 * session_task: once per tick (g_tick_flags2 bit 0), idle while pod_power_task sequences the
 * rail (pod_seq == 0x80). Bookkeeping first (pod on-time, session counters g_nvm_f3 / g_nvm_f4
 * that nvm_write persists), then the pod-power decision on a fresh pod frame (g_rx_state == 1),
 * then the state machine, which is skipped in UI states 1 / 2 / 7 and while g_ui_flags bit 0.
 */
void session_task(void)
{
    if (!(g_tick_flags2 & 0x01))
        return;
    g_tick_flags2 &= ~0x01u;
    if (pod_seq == 0x80)
        return;

    /* pod rail on-time and the "rail good" flag */
    if (pod_on_ticks > 100)
        pod_rail_flag = (g_pod_online == 0x10) ? 0 : 1;
    if (g_chg_state == 1 || pod_powered == 1) {
        pod_on_ticks = (uint16_t)(pod_on_ticks + 1);
        pod_t1 = 0;
        pod_t2 = 0;
    } else {
        pod_on_ticks = 0;
    }
    /* live counters that nvm_write persists as record fields f3 / f4 (not the RAM copies
     * g_nvm_f3 / g_nvm_f4 at 0x458 / 0x45C): +5 per tick in session, +4 per tick while the
     * powered pod is charging and per received frame */
    if (g_pod_online == 0x10)
        g_sess_time += 5;
    if (g_pod_online == 0x20 && g_chg_level == 1)
        g_chg_time += 4;
    if (g_rx_state == 1)
        g_chg_time += 4;

    if (g_ui_state8 == 1 || g_ui_state8 == 2 || g_ui_state8 == 7)
        return;
    if (g_ui_flags & 0x01)
        return;

    if (g_charger_flag != 1) {
        if (g_rx_state == 1) {
            /* a pod frame arrived: power the pod if the battery allows */
            if (g_screen_ticks > TICKS_RX_STALE) {
                g_rx_state = 2;
            } else {
                /* stock also reads g_sess_state and g_flags bit 6 here, result unused */
                if (g_charger_flag != 1 && g_batt_mv32 >= MV_BATT_POD_OK) {
                    if (g_charger_flag == 0)
                        pod_power_on();
                } else {
                    g_rx_state = 0;
                }
                chg_level_from_pod_pct();
                return;
            }
        } else if (g_pod_online != 0 || g_chg_state == 1 || g_chg_level == 1) {
            if (pod_seq == 0)
                g_idle_ctr = 0;             /* pod activity keeps the device awake */
        }
    }

    g_sess_ticks = g_sess_ticks + 1;
    if (g_sess_ticks % TICKS_FN2104 == 0)
        fn_08002104();

    switch (g_sess_state) {
    case 0: sess_idle(); break;
    case 1: sess_power_up(); break;
    case 2: sess_powered(); break;
    case 3: sess_done(); break;
    default: break;
    }
}
