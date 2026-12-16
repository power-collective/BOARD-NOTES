/*
 * ui.h -- RGB-LED animations and helpers of the BD0084 board (src/ui.c): RAM variables, ROM
 * tables and prototypes. The LED drivers are in include/display.h (include it first).
 *
 * LED A (PA4/PA3/PA1) is the only RGB LED that lights: rgb_a_set(c0, c1, c2) takes duties in %
 * (0..100). The theme colour comes from g_mode: 1 -> (100, 50, 30), 2 -> (100, 30, 60). Fades
 * walk a level 0..100 through the 101-entry perceptual table GAMMA (0..100) and scale the three
 * channels with doubles: mode 1 = (g, g*0.5, g*0.3), mode 2 = (g, g*0.3, g*0.6).
 */
#pragma once
#include <stdint.h>

/* ---- RAM ----------------------------------------------------------------------------------- */
#define g_sys_flags         FW_U32(0x200000F0)  /* bit5: charged and idle -> LEDs off            */
#define g_sys_flags_b       FW_U8(0x200000F0)   /*   (bit5 tested with a byte load)              */
#define SYS_CHARGED_OFF     0x20u
#define g_usage             FW_U32(0x20000114)  /* weighted puff time (liquid used)              */
#define g_anim_ms           FW_U16(0x2000014A)  /* fire ramp / release fade / shutdown counter   */
#define g_charge_ms         FW_U16(0x20000150)  /* charging breathing cycle counter (0..7200)    */
#define g_intro_ms          FW_U16(0x2000015A)  /* power-on intro counter (fn_08004f70)          */
#define g_full_ms           FW_U32(0x2000015C)  /* ms at 100 % while charging (saturates 1e6)    */
#define g_boot_ms           FW_U16(0x20000160)  /* boot breathing counter (fn_08001950)          */
#define g_ui_state          FW_U8(0x20000164)   /* fn_08001fb0 screen id; 6 = idle               */
#define g_intro_done        FW_U8(0x2000017C)   /* fn_08004f70 finished                          */
#define g_boot_done         FW_U8(0x2000017D)   /* fn_08001950 finished (fn_08004f70 sets it too) */
#define g_fire_level        FW_U8(0x2000022B)   /* fade level reached by the fire ramp           */
#define g_shut_mode         FW_U8(0x20000230)   /* colour (1/2) used by the shutdown fade        */
#define g_lvl_intro         FW_U8(0x20000746)   /* fade levels (0..100), one per animation       */
#define g_lvl_boot          FW_U8(0x20000747)
#define g_lvl_charge        FW_U8(0x20000748)
#define g_lvl_shut          FW_U8(0x20000749)
#define g_lvl_fire          FW_U8(0x2000074A)
#define g_lvl_release       FW_U8(0x2000074B)
#define IDLE_AFTER_ANIM     30000u              /* g_idle_ms after boot / shutdown animations    */

/* ---- g_ui_state (fn_08001fb0) ------------------------------------------------------------- */
enum ui_screen {
    UI_SCR_CLEAR    = 0,   /* panel -> battery screen, then UI_SCR_IDLE                        */
    UI_SCR_INTRO    = 1,   /* fn_08004f70 power-on / mode-change intro                         */
    UI_SCR_SHUTDOWN = 4,   /* fn_08001678 shutdown fade                                         */
    UI_SCR_IDLE     = 6,
};

/* ---- ROM tables (labels in src/fw.S) ---------------------------------------------------- */
extern const uint8_t L_08007e96[];  /* +1: [101] GAMMA, level 0..100 -> duty 0..100 %          */
extern const uint8_t L_08008052[];  /* +1: [28] PLS frame map: B tens a..g, B ones, A tens, A ones */
#define GAMMA               (L_08007e96 + 1)
#define PLS_DIGIT_MAP       (L_08008052 + 1)
#define DIGIT_POS_LIMIT     0x89

/* Theme colours at 100 % (rgb_a_set arguments). */
#define THEME1_C0 100
#define THEME1_C1 50
#define THEME1_C2 30
#define THEME2_C0 100
#define THEME2_C1 30
#define THEME2_C2 60

/* ---- this module (src/ui.c) ------------------------------------------------------------- */
void    bcd_split(uint32_t n);
void    fn_08001850(int pos, uint32_t digit, uint32_t level);  /* pls_digit (vestigial)       */
void    fn_080018cc(int value, int level);     /* pls_show_pct (vestigial PLS frame)           */
uint8_t liquid_remaining_pct(uint32_t usage);
void    fn_0800120c(void);                     /* charging_tick                                */
void    fn_08001678(void);                     /* shutdown_fade_tick (screen 4)                */
void    fn_08001950(void);                     /* boot_breath_tick                             */
void    fn_08001c10(void);                     /* fire_ramp_tick                               */
void    fn_08001de4(void);                     /* fire_release_tick                            */
void    fn_08004f70(void);                     /* intro_tick (screen 1)                        */
void    fn_08001fb0(int screen);               /* ui_screen_tick                               */
void    fn_0800160c(int mode, int level);      /* rgb_a_theme                                  */
void    fn_08001fec(int mode, int level);      /* rgb_b_theme (always off, see fn_08006120)    */
void    fn_08004f30(void);                     /* ui_home                                      */
