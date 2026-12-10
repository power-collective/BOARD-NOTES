/*
 * tasks.h -- the per-loop tasks app_main runs before the UI state switch: button_task,
 * ui_housekeeping (charger plug/unplug), session_task (pod session / charge state machine).
 *
 * Precise prototypes for this module's functions and for everything it calls, plus correctly
 * typed views of the SRAM variables where include/fw_ram.h guessed the wrong width.
 * Behaviour notes: tools/notes_tasks.md. Proposed names: tools/proposed_tasks.txt.
 */
#pragma once
#include <stdint.h>
#include "fw.h"

/* ---- this module ------------------------------------------------------------------------- */
void session_task(void);        /* 0x0800126C: pod power / charge-state machine, once per 250 Hz tick */
void button_task(void);         /* 0x080019CC: PA0 debounce + single-click gesture -> mode cycle */
void ui_housekeeping(void);     /* 0x08001024: charger (PA11) plug / unplug detection, UI reset */

/* ---- external (asm, other modules) -- prototypes inferred from the call sites in fw.S ------ */
void     pod_power_on(void);                 /* PA6 = 1, g_pod[7] = 1 */
void     pod_power_off(void);                /* PA6 = 0, g_pod[6] = g_pod[7] = 0 */
void     bl_on(void);                        /* PA4 push-pull high: backlight / LCD power */
uint32_t nvm_load(const uint32_t *rec);      /* 8-word record -> 0x200010D0.. + g_nvm_*; 1 = valid */
void     nvm_write(void);                    /* persist {g_batt_pct16, g_mode, g_nvm_f3, g_nvm_f4, ...} */
void     fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb888);
void     fn_08002104(void);                  /* power module: gauge timers (called every 400 ticks) */
/* HAL_GPIO_ReadPin: fw.h */

/* ---- pins ---------------------------------------------------------------------------------- */
#define GPIO_PIN_0            0x0001u
#define GPIO_PIN_11           0x0800u
#define PIN_BUTTON            GPIOA, GPIO_PIN_0       /* PA0: button to GND, pull-up, 0 = pressed */
#define PIN_CHG_DET           GPIOA, GPIO_PIN_11      /* PA11: charger detect, 0 = charger present */

/* ---- correctly typed views of stock SRAM (fw_ram.h widths are "first access seen") -------- */
#define g_ui_state8      FW_U8 (0x20000324)   /* g_ui_state is only ever touched as a byte here */
#define g_chg_state      FW_U16(0x2000036C)   /* 0 = no charger, 1 = charging, 2 = full  (fw_ram.h calls this g_batt_mv: wrong) */
#define g_batt_mv32      FW_U32(0x200002D0)   /* battery millivolts (battery_read), u32 */
#define g_batt_pct16     FW_U16(0x2000034C)   /* gauge %, read/written as u16 */
#define g_pod_pct16      FW_U16(0x20000352)   /* pod-reported %, u16 */
#define g_pod_mv         FW_U32(0x200002D4)   /* pod frame bytes 3..4: pod-reported mV (fw_ram.h: g_pod_w2) */
#define g_tick_flags     FW_U32(0x20000198)   /* TIM16 tick flags: bit1 button poll, bit2 home drawn, bit3 press latched, bit4 click timer, bit7 housekeeping */
#define g_tick_flags2    FW_U32(0x2000019C)   /* bit0 session_task due, bit1 pod_power_task due */
#define g_ui_flags       FW_U32(0x200001A0)   /* bit0: UI busy / suspend session logic */
#define g_evt_flags      FW_U32(0x200001B0)   /* bit4 redraw request, bit5 50-tick redraw timer armed */
#define g_misc_flags     FW_U32(0x200001AC)   /* bit2 set every tick, bit6 cleared on charger unplug */
#define g_link_flags     FW_U32(0x200001B4)   /* bit1 cleared on charger unplug */
#define g_btn_flags      FW_U32(0x200001D4)   /* bit4 cleared on button release */
#define g_hold_ticks     FW_U32(0x200002AC)   /* 250 Hz ticks PA0 has been low (TIM16), capped 65000 */
#define g_release_ticks  FW_U32(0x200002B0)   /* 250 Hz ticks PA0 has been high */
#define g_click_count    FW_U32(0x200002BC)   /* presses registered in the current gesture */
#define g_click_timer    FW_U32(0x200002C8)   /* counts while g_tick_flags bit4 */
#define g_evt_timer      FW_U16(0x200001C6)   /* 50-tick timer behind g_evt_flags bit5 */
#define g_ui_timer       FW_U32(0x20000228)   /* 250 Hz, zeroed by button press / charger events */
#define g_ui_t1          FW_U32(0x20000278)
#define g_ui_t2          FW_U32(0x2000027C)
#define g_screen_ticks   FW_U32(0x20000280)   /* 250 Hz ticks in the current screen */
#define g_ui_sub         FW_U8 (0x200001E7)   /* UI sub-state / phase (8 when entering state 2) */
#define g_rx_state       FW_U8 (0x200000CC)   /* pod link RX state: 1 = frame received this tick, 2 = stale */
#define g_pod_online     FW_U8 (0x200007CE)   /* pod link state: 0 none, 0x10 session, 0x20 powered-waiting */
#define g_pod_lowbatt    FW_U8 (0x200007CF)   /* set when the battery went empty with a pod attached */
#define g_sess_state     FW_U8 (0x200007D4)   /* session_task state 0..3 */
#define g_sess_ticks     FW_U32(0x200007B4)   /* session tick counter; fn_08002104 every 400 */
#define g_sess_time      FW_U32(0x20000380)   /* live NVM field f3: += 5 per tick in a pod session (nvm_write reads it) */
#define g_chg_time       FW_U32(0x20000370)   /* live NVM field f4: += 4 per tick while charging the pod / per frame */
#define g_chg_level      FW_U8 (0x20000368)   /* charge display level: 0 none, 1 charging (<100 %), 2 full */
#define g_lowbatt_events FW_U8 (0x200001DC)   /* times the battery went empty (cleared on charger plug) */
#define g_pod_hi_ticks   FW_U8 (0x200000C8)   /* pod mV > 4150 for N ticks */
#define g_batt_hi_ticks  FW_U8 (0x200000C9)   /* battery mV > 4350 for N ticks */
#define g_nopod_ticks    FW_U32(0x2000029C)   /* ticks with pod power off and pod flag set */
#define g_s2_low_ticks   FW_U8 (0x2000016A)   /* state 2: battery <= 3550 mV ticks */
#define g_s2_full_ticks  FW_U8 (0x2000016C)   /* state 2: pod full ticks */
#define g_chg_on_ticks   FW_U8 (0x20000215)   /* PA11 low ticks (charger plug debounce, 60) */
#define g_chg_off_ticks  FW_U8 (0x20000214)   /* PA11 high ticks (charger unplug debounce, 100) */
#define g_chg_pct_start  FW_U16(0x20000350)   /* pod % to show when charging starts (copied to g_pod_pct16) */
#define g_ui_anim        FW_U8 (0x2000035C)   /* UI animation phase: single click only in 0 / 4 / 8 */
#define ram_01e0_16      FW_U16(0x200001E0)
#define pod_on_ticks     FW_U16(0x20000704)   /* g_pod[0..1]: ticks the pod rail has been on */
#define pod_t1           FW_U16(0x20000706)   /* g_pod[2..3]: pod_power_task wait counter */
#define pod_t2           FW_U16(0x20000708)   /* g_pod[4..5]: pod_power_task ch9-good counter */
#define pod_rail_flag    FW_U8 (0x2000070A)   /* g_pod[6]: 1 while the pod has been on > 100 ticks and not in session */
#define pod_powered      FW_U8 (0x2000070B)   /* g_pod[7]: PA6 state */
#define pod_seq          FW_U8 (0x2000070C)   /* g_pod[8]: 0x80 = pod_power_task sequencing, session_task idle */

/* ---- thresholds -------------------------------------------------------------------------- */
#define MV_POD_FULL        4150u   /* 0x1036 pod mV: > this for 50 ticks -> pod full */
#define MV_POD_LOW         4030u   /* 0x0FBE pod mV below this -> keep charging the pod */
#define MV_BATT_HI         4350u   /* 0x10FE battery mV: > this for 50 ticks -> gauge may climb */
#define MV_BATT_POD_OK     3500u   /* 0x0DAC battery mV needed to power the pod on a fresh frame */
#define MV_BATT_LOW        3550u   /* battery <= this with a pod -> low battery shutdown */
#define MV_BATT_S2_OK      3450u   /* 0x0D7A state 2: battery above this and gauge > 0 is fine */
#define MV_CHG_FULL        4250u   /* 0x109A ui_housekeeping: battery > this -> charge full */
#define TICKS_RX_STALE     1500u   /* 0x05DC g_screen_ticks after which a frame counts as stale */
#define TICKS_GAUGE_STEP   3000u   /* 0x0BB8 g_screen_ticks modulus for +1 % while > 4350 mV */
#define TICKS_FN2104        400u
