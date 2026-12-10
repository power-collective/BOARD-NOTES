/*
 * ui.h -- the UI state handlers of the Geekbar Clio Platinum battery pod (src/ui.c): precise
 * prototypes of the handlers, of the display/battery functions they call (other modules, still
 * asm), and correctly typed views of the SRAM they use.
 *
 * app_main dispatches on g_ui_state (0x20000324) every main-loop iteration; each handler runs
 * its body only when the 250 Hz tick flag (bit 0 of 0x200001B0) is set, clears it and counts
 * g_scr_ticks (0x20000280, ticks spent in the current screen, 4 ms each).
 */
#pragma once
#include <stdint.h>
#include "fw_ram.h"

/* ---- UI states (g_ui_state) ------------------------------------------------------------- */
enum {
    UI_HOME    = 0,     /* ui_home: battery / pod percentages, icons when charging; sleep decision */
    UI_PUFF    = 1,     /* ui_state1: breathing colour panel while g_ui_events bit 0 is set       */
    UI_MESSAGE = 2,     /* ui_state2: full-screen colour message, code in g_msg_code, 3 s or 2 s  */
    UI_BOOT    = 4,     /* ui_state4_boot: boot splash, 3.2 s, then UI_HOME                       */
    UI_AFTER   = 7,     /* ui_state7: after-puff screen, same animation, 8 s then UI_HOME         */
    UI_BATTERY = 8,     /* ui_battery_screen: 1 s panel wipe (3 steps) then UI_HOME / UI_MESSAGE  */
};

/* ---- message codes shown by ui_state2 (g_msg_code 0x200001E7) ---------------------------- */
enum {
    MSG_NONE = 0,
    MSG_BTN1 = 1,       /* g_ui_events bit 2: whole screen 0x1CF6B8 */
    MSG_BTN2 = 2,       /* g_ui_events bit 3: whole screen 0x1DBEB8 */
    MSG_BTN3 = 3,       /* g_ui_events bit 4: whole screen 0x1D5AB8 */
    MSG_BTN4 = 4,       /* g_ui_events bit 5 or none: whole screen 0x1DBEB8 */
    MSG_5    = 5,       /* band y 60..102 0x1E22B8, 2 s */
    MSG_6    = 6,       /* band y 60..99  0x1E3D98, 2 s */
    MSG_RAIL = 7,       /* ch9 rail collapsed (pod_rail_monitor): whole screen 0x1DBEB8 */
    MSG_LOW  = 8,       /* charger seen with no message pending: whole screen 0x1CF6B8; counts g_hold_ctr */
};

/* ---- colours as passed to fill_rect (24-bit constants, see tools/notes_ui.md) ------------- */
#define RGB_BLACK          0x000000u
#define RGB_CHARGING_BG    0x0070B0u    /* whole-screen "charging" background */
#define RGB_HDR_BOX_A      0x1E5950u    /* header box behind the battery number (1,3,46x15) */
#define RGB_HDR_BOX_B      0x1E5698u    /* header box behind the pod number (1,17,29x12) */
#define RGB_ICON_CAP       0x006EF0u    /* 16x14 block beside the big digits (56,28) / (56,108) */
#define RGB_PUFF_M1        0x08A6B8u    /* ui_state1 panel base, mode 1 */
#define RGB_PUFF_M2        0x00D6B8u    /* mode 2 */
#define RGB_PUFF_M3        0x1076B8u    /* mode 3 */
#define RGB_BATT_M1        0x19D6B8u    /* ui_battery_screen panel base, mode 1 */
#define RGB_BATT_M2        0x1846B8u
#define RGB_BATT_M3        0x1B66B8u
#define RGB_MSG_1_8        0x1CF6B8u
#define RGB_MSG_2_4_7      0x1DBEB8u
#define RGB_MSG_3          0x1D5AB8u
#define RGB_MSG_6          0x1E3D98u
#define RGB_MSG_5          0x1E22B8u
#define PANEL_STEP         0x6400u      /* added per animation step (25 << 10) */
#define PANEL_OFFSET       0x1180u      /* added to the panel colour before fill_rect (35 << 7) */

/* ---- screen geometry ---------------------------------------------------------------------- */
#define SCR_W   80
#define SCR_H   160
#define HDR_H   28                      /* header: two numbers; panel below is 80 x 132 */

/* ---- panel animation state block 0x20001024 (ui_state1 / ui_state7 / ui_battery_screen) --- */
typedef struct {
    uint32_t base;      /* +0  colour chosen from g_mode at screen start */
    uint32_t step;      /* +4  0..19 (0..3 on the battery screen) */
    uint32_t rgb;       /* +8  base + step * PANEL_STEP */
    uint8_t  dir;       /* +12 1 = brightening, 2 = darkening */
    uint8_t  pad13;
    uint8_t  cycles;    /* +14 completed up/down cycles */
    uint8_t  pad15;
} ui_anim_t;
#define g_anim          (*(volatile ui_anim_t *)0x20001024)
#define g_anim_flags32  FW_U32(0x20001030)  /* dir/pad/cycles/pad as one word (zeroed together) */

/* ---- typed views of stock SRAM used here (widths from the stock accesses) ----------------- */
#define g_tick_flags    FW_U32(0x200001B0)  /* bit0: 4 ms tick pending (TIM16); bit4/5: see notes */
#define g_tick_flags8   FW_U8(0x200001B0)
#define g_scr_ticks     FW_U32(0x20000280)  /* 250 Hz ticks spent in the current UI state */
#define g_ui_state8     FW_U8(0x20000324)   /* the handlers write g_ui_state as a byte */
#define g_msg_code      FW_U8(0x200001E7)   /* message code for UI_MESSAGE (0..8) */
#define g_ui_events     FW_U8(0x200001A0)   /* bit0 activity, bit1 -> UI_PUFF, bits2..5 -> MSG_BTN1..4 */
#define g_ui_events32   FW_U32(0x200001A0)
#define g_btn_latch     FW_U32(0x200001A4)  /* bit0: set while no activity; required for transitions */
#define g_btn_latch8    FW_U8(0x200001A4)
#define g_sys_flags     FW_U32(0x20000198)  /* bit0 slow tick (app_main), bit2 screen blanked */
#define g_sys_flags8    FW_U8(0x20000198)
#define g_ctrl_flags    FW_U32(0x200001D4)  /* bit2: tasks suspended (boot); cleared by ui_state4_boot */
#define g_ctrl_flags8   FW_U8(0x200001D4)
#define g_armed_ctr     FW_U16(0x200001C6)  /* zeroed whenever g_tick_flags bits 4/5 are armed */
#define g_hold_timer    FW_U32(0x2000029C)  /* 200 / 500 after a screen change (consumer elsewhere) */
#define g_batt_pct8     FW_U8(0x2000034C)
#define g_batt_pct16    FW_U16(0x2000034C)
#define g_pod_pct8      FW_U8(0x20000352)
#define g_pod_pct16     FW_U16(0x20000352)
#define g_puff_acc      FW_U32(0x20000370)  /* += 6 per tick in UI_PUFF; persisted as NVM field f4 */
#define g_act_level16   FW_U16(0x2000036C)  /* u16 view of 0x2000036C (nonzero = activity/charge) */
#define g_shown_batt    FW_U8(0x20000441)   /* icon fill animation: value drawn, steps of 20 */
#define g_shown_pod     FW_U8(0x20000442)
#define g_drawn_batt    FW_U16(0x20000354)  /* last percentages drawn in the header */
#define g_drawn_pod     FW_U16(0x20000356)
#define g_batt_bars     FW_U8(0x2000043D)   /* pct / 10 at boot */
#define g_pod_bars      FW_U8(0x2000043E)
#define g_wake_pod_st   FW_U8(0x200001E2)   /* 2 if a pod was connected at wake, else 0 */
#define g_ctr_0278      FW_U32(0x20000278)
#define g_ctr_027c      FW_U32(0x2000027C)  /* counts ticks in UI_MESSAGE */
#define g_ctr_02a0      FW_U32(0x200002A0)
#define g_inact_0228    FW_U32(0x20000228)  /* zeroed by the message / battery screens */
#define g_tx_addend     FW_U8(0x20000368)   /* added into TX byte 2 (pod_link_task) */
#define g_byte_0214     FW_U8(0x20000214)
#define g_flags_01b4    FW_U32(0x200001B4)
/* ch9 rail monitor (pod_rail_monitor = fn_08001bb4) */
#define g_rail_cnt      FW_U8(0x200006F8)   /* drops counted (0..9) */
#define g_rail_cnt32    FW_U32(0x200006F8)
#define g_rail_last     FW_U32(0x200006FC)
#define g_rail_now      FW_U32(0x20000700)
#define g_rail_hi_ctr   FW_U8(0x20000166)   /* consecutive ch9 > 2800 */
#define g_rail_lo_ctr   FW_U16(0x20000168)  /* consecutive ch9 < 1800 */
#define g_link_status   (g_link_stats[26])  /* 0x200007CE: 16 = "charging" status sent to the pod */
#define g_link_mode     (g_link_stats[32])  /* 0x200007D4: 3 with charger, 0 without */

/* flag bits */
#define FLAG_POD_CONNECTED  0x02u           /* g_flags */
#define FLAG_RAIL_UP        0x40u           /* g_flags: ch9 rail up / sleep inhibit */
#define TICK_PENDING        0x01u           /* g_tick_flags */
#define SYS_SCREEN_BLANK    0x04u           /* g_sys_flags */
#define CTRL_SUSPENDED      0x04u           /* g_ctrl_flags */
#define POD_FAULT           0x80u           /* g_pod[8] */

/* ---- thresholds (250 Hz ticks unless noted) ----------------------------------------------- */
#define IDLE_SLEEP_TICKS    1900u           /* ui_home: g_idle_ctr >= 1900 (7.6 s) -> enter_stop */
#define HOLD_SLEEP_COUNT    11u             /* ui_home: g_hold_ctr >= 11 -> enter_stop */
#define HOME_BLANK_TICKS    2000u           /* home screen blanks after 8 s unless charging */
#define BOOT_SPLASH_TICKS   300u            /* boot screen draws the header at tick 300 */
#define BOOT_DONE_TICKS     800u            /* ... and leaves at tick 800 (3.2 s) */
#define MSG_LONG_TICKS      750u            /* message screen: 3 s */
#define MSG_SHORT_TICKS     500u            /* codes 5 and 6: 2 s */
#define AFTER_TIMEOUT_TICKS 2000u           /* ui_state7: 8 s */
#define BATT_SCREEN_TICKS   250u            /* ui_battery_screen: leaves after 1 s */
#define RAIL_UP_MV          2800u           /* pod_rail_monitor */
#define RAIL_DOWN_MV        1800u
#define RAIL_DROP_MAX_MV    2700u

/* ---- this module ---------------------------------------------------------------------------- */
void ui_home(void);
void ui_state1(void);
void ui_state2(void);
void ui_state4_boot(void);
void ui_state7(void);
void ui_battery_screen(void);
void fn_08001bb4(void);

/* ---- external (other modules, asm): signatures from the call sites in src/fw.S ------------- */
/* fill_rect(x, y, w, h, rgb): r0..r3 + rgb on the stack ([sp,#0] at the call, [sp,#48] inside) */
void     fill_rect(int x, int y, int w, int h, uint32_t rgb);
/* draw_number(x, y, value, mode): two 6x11 segment digits + unit glyph; mode 1 draw, 0 erase.
 * value is a byte (callers ldrb). y == 17 with g_flags bit1 clear draws "--" instead. */
void     draw_number(int x, int y, int value, int mode);
/* draw_digit(x, y, value, mode): large 10x14 segment digits (boot: value 10/11 = letters). */
void     draw_digit(int x, int y, int value, int mode);
/* draw_icon(x, y, value, mode): 5 bars 10x13 at x + 14*i, value/20 of them lit (y 53 / 134). */
void     draw_icon(int x, int y, int value, int mode);
/* fn_08002840(arg): panel background (0,28,80,132) in the mode colour + lcd_fill_dma flush;
 * arg is saved in r4 and never used (callers pass 0). */
void     fn_08002840(int arg);
void     bl_on(void);                   /* PA4 output high: backlight / LCD power */
void     batt_gauge_update(void);       /* fn 0x08001f18: gauge % with hysteresis, nvm_load/nvm_write */
void     enter_stop(void);              /* power down, STOP, re-init on wake */
uint32_t ch9_read(void);                /* average of the 4 odd (ch9) samples in g_adc_buf */
/* called by batt_gauge_update, not by this module; listed for completeness */
void     nvm_load(const uint32_t *rec);
void     nvm_write(void);
