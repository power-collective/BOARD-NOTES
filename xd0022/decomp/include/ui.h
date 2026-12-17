/*
 * ui.h -- XD0022 UI state machine: dispatcher fn_08008868, the 14 state handlers of the table at
 * 0x0800B17C, idle-screen battery / charge logic, draw-sensor debounce, switch position.
 * See tools/notes_modes.md.
 */
#pragma once
#include <stdint.h>
#include "fire.h"

/* UI states (g_ui_state, index into L_0800b17c) */
enum {
    UI_IDLE        = 0,   /* fn_0800a6cc: idle screen, battery, charge, sleep timer            */
    UI_WAKE        = 1,   /* fn_080063e0: wake animation, then idle                             */
    UI_WAKE_FIRE   = 2,   /* fn_0800af24: wake animation with heater already running            */
    UI_FIRE        = 3,   /* fn_0800ae00: puff screen, heater regulation                        */
    UI_OFF         = 4,   /* fn_0800afdc: switch in the middle (off): dark, charge display only  */
    UI_OFF_ENTER   = 5,   /* fn_0800b02c: switching off                                        */
    UI_ON_ANIM     = 6,   /* fn_0800b0c8: animation, then UI_ON (no writer in this image)       */
    UI_ON          = 7,   /* fn_0800b09c: switched on: back to idle                             */
    UI_LOWBATT     = 8,   /* fn_08009b78: battery sagged below cut-off during a puff            */
    UI_STATE9      = 9,   /* fn_08009b00: like 8 without heater stop (no writer in this image)  */
    UI_PVD         = 10,  /* fn_080096dc: PVD brown-out during a puff                           */
    UI_TIMEOUT     = 11,  /* fn_0800aa3c: 10 s puff cut-off                                     */
    UI_OFF_DRAW    = 12,  /* fn_08009d50: draw held 6 s while switched off                      */
    UI_AFTER_PUFF  = 13,  /* fn_08009dd0: puff summary screen, 2.5 s                            */
    UI_NSTATES     = 14,
};

#define g_led_mode          FW_U8(0x200001C0)     /* status LED effect: 2 on, 3 breathe?, 4/5, 6 off */
#define g_chg_anim_on       FW_U8(0x200000E3)     /* charge animation running                  */
#define g_chg_level         FW_U8(0x200000E4)     /* charge animation bar 0..5                 */
#define g_chg_ms            FW_U16(0x200000E6)    /* 500 ms charge-animation step counter      */
#define g_blink_ms          FW_U16(0x200000E8)    /* 500 ms low-battery blink counter          */
#define g_unplug_t          FW_U16(0x200000DE)    /* charger-unplugged debounce (x 500 ms steps)*/
#define g_draw_poll         FW_U16(0x200000F2)    /* set to 1 every 1 ms by TIM16              */
#define g_sleeping          FW_U8(0x200000F9)     /* non-zero while asleep / display busy      */
#define g_redraw_req        FW_U8(0x20000108)
#define g_led_pct           FW_U8(0x20000142)
#define g_led_pct2          FW_U8(0x20000143)
#define g_backlight         FW_U16(0x2000023E)    /* TIM14 CCR1 (backlight) mirror             */
#define g_draw_hi_ms        FW_U16(0x20000244)    /* PA2 high time, ms (draw_hold_count_)      */
#define g_draw_lo_ms        FW_U16(0x20000246)    /* PA2 low time, ms                          */
#define g_puff_count        FW_U16(0x2000024E)    /* puffs started (rate limiter)              */

/* ---- own functions (src/ui.c) ------------------------------------------------------------ */
void fn_08008868(void);              /* UI dispatcher                                         */
void fn_0800a6cc(void);              /* state 0  */
void fn_080063e0(void);              /* state 1  */
void fn_0800af24(void);              /* state 2  */
void fn_0800ae00(void);              /* state 3  */
void fn_0800afdc(void);              /* state 4  */
void fn_0800b02c(void);              /* state 5  */
void fn_0800b0c8(void);              /* state 6  */
void fn_0800b09c(void);              /* state 7  */
void fn_08009b78(void);              /* state 8  */
void fn_08009b00(void);              /* state 9  */
void fn_080096dc(void);              /* state 10 */
void fn_0800aa3c(void);              /* state 11 */
void fn_08009d50(void);              /* state 12 */
void fn_08009dd0(void);              /* state 13 */
void fn_0800aaac(void);              /* restart the state timer, flag state entry             */
void fn_0800a8ac(void);              /* idle: battery bars / charge animation / unplug        */
void fn_0800a790(void);              /* off: charge animation only                            */
void fn_08009a5c(void);              /* charge animation step                                 */
void fn_08002074(uint8_t level);     /* draw battery level if the screen is on                */
void fn_0800148c(void);
void fn_0800a354(void);              /* 1 ms draw-sensor poll in the idle-like states         */
void fn_0800a3ac(void);              /* LED mode -> 3                                         */
void fn_0800a3d0(void);              /* LED mode 4/5 -> on (2)                                */
void fn_0800a404(void);              /* LED mode -> 6                                         */
void draw_debounce_(void);           /* PA2 debounce: start / stop a puff                     */
void fn_0800753c(void);              /* LEDs + backlight full on                              */
void fn_0800270c(void);              /* backlight + screen off                                */
void fn_080079dc(void);              /* switch position (undebounced), at wake                */

/* ---- externals (other modules) ----------------------------------------------------------- */
typedef void (*ui_handler_t)(void);
extern ui_handler_t const L_0800b17c[UI_NSTATES];  /* state handler table (fw.S rodata)       */
void fn_08003074(void);              /* display: animation step, advances g_anim_frame         */
void fn_0800638c(void);              /* display: redraw idle screen                            */
void fn_08009ad4(void);              /* display: end-of-puff                                   */
void fn_08006ad0(void);              /* display                                                */
void fn_08009d38(void);              /* display                                                */
void fn_08006428(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);  /* fill rect */
void fn_08009dc8(void);              /* display                                                */
void fn_080085c4(void);              /* display: puff screen update                            */
void fn_0800a4cc(void);              /* display                                                */
void fn_0800907c(void);              /* display                                                */
void fn_0800791c(void);              /* display                                                */
void fn_080072e4(void);              /* display                                                */
void fn_0800146c(void);              /* display                                                */
void fn_08002090(uint8_t level);     /* display: battery bars                                  */
void fn_08001bf4(uint8_t level);     /* display: charge bars                                   */
void fn_0800636c(uint8_t level);     /* display                                                */
void fn_08008244(uint16_t v);        /* display: TIM14 backlight CCR                           */
void fn_08008694(void);              /* core_b: coil check, start the heater                   */
