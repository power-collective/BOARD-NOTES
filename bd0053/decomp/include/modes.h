/*
 * modes.h -- top-level operating modes (src/modes.c): mode numbers, flag bits, switch positions,
 * timeouts. Variables live in fw_ram.h; this file only gives names to their values.
 */
#pragma once
#include <stdint.h>

/* ---- g_mode (0x200000F0): what app_main() runs every loop pass ---------------------------- */
enum fw_mode {
    MODE_IDLE   = 0,   /* mode_idle: screens, switch, puff detect, battery %, sleep timer     */
    MODE_FIRE   = 1,   /* fire_mode: heater on while PA3 is high (other module)               */
    MODE_NOTIFY = 2,   /* mode_notify: full-screen status animation for a few seconds (boot,
                          short / open coil, low battery, 9 s cutoff, liquid empty, switch
                          combo), then back to idle. NOT charging: charging runs inside idle. */
};

/* ---- g_switch_pos (0x200000F2): 3-way slide switch, divider on PA2 (ADC ch2) -------------- */
enum sw_pos {
    SW_OFF  = 0,       /* PA2 avg < 300 counts:  no firing, display blank, sleep after 3 s     */
    SW_HIGH = 1,       /* PA2 avg > 1000 (entered from OFF at >= 600)                          */
    SW_MID  = 2,       /* 300 .. 1000 (entered from OFF at 301..599); boot default             */
};
#define SW_ADC_LOW      300     /* 0xFF+0x2D                                                     */
#define SW_ADC_SPLIT    600     /* 0x4B<<3: OFF -> HIGH/MID split                                */
#define SW_ADC_HIGH     1000    /* 0x7D<<3                                                       */
#define SW_DEBOUNCE     50      /* > 50 consecutive out-of-band reads (~51 ms in idle)           */

/* ---- g_flags (0x200000CC) ---------------------------------------------------------------- */
#define FL_TICK_1MS      (1u << 0)  /* TIM16, every ms: idle/notify modes run one step per tick */
#define FL_WAIT_RELEASE  (1u << 1)  /* set when a notify screen ends: PA3 must go low before the
                                       next puff may fire (cleared in idle when PA3 is low)      */
#define FL_CHARGING      (1u << 2)  /* PF0 low (charger U4 ~CHG active): blocks firing, keeps awake,
                                       idle counts the displayed battery % up                   */
#define FL_CHG_LATCH     (1u << 4)  /* charger_poll edge detector for PF0 (previous state)         */
#define FL_ADC_DUE       (1u << 5)  /* TIM16: take one battery sample into the 8-entry ring       */
#define FL_20MS          (1u << 6)  /* TIM16 every 20 ms: IWDG refresh + charger poll             */
#define FL_SCREEN_TL     (1u << 7)  /* idle "screen timeline" running (set at the end of a puff by
                                       fire_mode); g_mode_ms is the time since              */

/* ---- ram_0e8 (0x200000E8) ---------------------------------------------------------------- */
#define EV_WOKE          (1u << 0)  /* set after returning from STOP (enter_sleep)              */
#define EV_PUFF_ARMED    (1u << 1)  /* PA3 has been low > 20 ms: the next press counts as a puff */
#define EV_PUFF_WINDOW   (1u << 2)  /* multi-puff window open: TIM16 counts ram_10c in ms        */
#define EV_BIT3          (1u << 3)  /* cleared at boot (user not in this module)                  */
#define EV_SW_CHANGED4   (1u << 4)  /* set with EV_SW_CHANGED, cleared on charger attach         */
#define EV_SW_CHANGED    (1u << 7)  /* switch moved: idle redraws; in notify mode shows the
                                       switch / triple-puff combo screen                        */

/* ---- ram_0ec (0x200000EC): reason for MODE_NOTIFY, highest-priority bit first ------------- */
#define NT_CUTOFF        (1u << 5)  /* puff hit the 9 s limit (fire_mode @0800505e)  -> 3 s     */
#define NT_OPEN          (1u << 1)  /* coil resistance reading > 2200 (prefire_check)    -> 3 s     */
#define NT_SHORT         (1u << 0)  /* coil < 300 or heater over-current (HAL_ADC_ConvHalfCpltCallback) -> 8 s     */
#define NT_LOWBAT        (1u << 2)  /* battery < 3350 / 3450 at fire, or sag in fire   -> 5 s     */
#define NT_EMPTY         (1u << 4)  /* liquid level <= 5 after a puff (fire_mode)    -> 5 s or PA3 */
#define NT_BOOT          (1u << 3)  /* set by app_main: power-on splash + battery %    -> 1.5 s   */

/* ---- timeouts (ms, all counted by g_mode_ms / g_ms_counter at 1 kHz) ---------------------- */
#define SLEEP_AFTER_MS       20000  /* 0x4E20: idle with g_ms_counter > this -> STOP         */
#define SLEEP_AFTER_OFF_MS    3000  /* 0xBB8: same in switch position OFF                     */
