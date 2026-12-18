/* ui.h -- XD0011 screen state machine, gauges and UI helpers (src/ui.c), module #1 image (V=m1).
 *
 * The C functions keep their stock labels (fnm1_<addr>, the names fw_m1.S and the REPLACES line use);
 * the readable names below are aliases (proposed in tools/proposed_ui.txt). */
#pragma once
#include <stdint.h>
#include "fw_ram.h"

/* One sprite descriptor of the rodata geometry tables after the screen table (0x08007CC8..0x08007E88):
 * width, height in pixels and the byte offset of the raw big-endian RGB565 bitmap in the SPI NOR.
 * Size in flash = w*h*2, no header. */
typedef struct {
    uint16_t w, h;
    uint32_t addr;
} ui_sprite_t;

/* ---- screens: g_ui_screen = index into ui_screen_table (0x08007C8C, 15 handlers) ---- */
enum {
    UI_SCR_HOME        = 0,   /* fnm1_08006e04 ui_screen_home: gauges, charge animation, strip animation */
    UI_SCR_WAKE        = 1,   /* fnm1_08002ff8 ui_screen_wake: LCD power-up, then home + backlight */
    UI_SCR_WAKE_FIRE   = 2,   /* ui_state_prefire: LCD power-up while a puff is held, then screen 3 */
    UI_SCR_FIRE        = 3,   /* fnm1_08007770 ui_screen_fire: puff in progress, full-screen animation */
    UI_SCR_OFF         = 4,   /* fnm1_08007b38 ui_screen_off: device "off"; charge animation + % when plugged */
    UI_SCR_POWEROFF    = 5,   /* fnm1_08007b74 ui_screen_poweroff: 5 clicks: blank, backlight off, -> 4 */
    UI_SCR_POWERON     = 6,   /* fnm1_08007c60 ui_screen_poweron_wake: click on screen 4: LCD up, -> 7 */
    UI_SCR_POWERON2    = 7,   /* fnm1_08007be8 ui_screen_poweron: redraw home, backlight, -> 0 */
    UI_SCR_ABORT       = 8,   /* fnm1_08006470 ui_screen_abort: ADC protection tripped during a puff */
    UI_SCR_ABORT_NH    = 9,   /* fnm1_080063e4 ui_screen_abort_noheat: never selected */
    UI_SCR_ABORT_DUP   = 10,  /* fnm1_08005ff4 ui_screen_abort_dup: never selected (same code as 8) */
    UI_SCR_TIMEOUT     = 11,  /* fnm1_080070b8 ui_screen_puff_timeout: puff > 10 s (TIM6 ISR) */
    UI_SCR_VERSION     = 12,  /* fnm1_08006654 ui_screen_version: 10 s button hold: version bitmap 3 s */
    UI_SCR_REDRAW      = 13,  /* fnm1_08006c28 ui_screen_redraw: 1 s button hold: brightness toggled */
    UI_SCR_AFTERPUFF   = 14,  /* fnm1_08006738 ui_screen_afterpuff: animation runs on 2.5 s after the puff */
};

/* ---- screen geometry: 128 x 160 portrait (full-screen clears are lcd_fill_rect(0,0,128,160,0)) ---- */
#define UI_W                128
#define UI_H                160
#define UI_BATT_X           84      /* battery gauge 40x38, table Lm1_08007d30[0..6] */
#define UI_BATT_Y           3

/* ---- readable names for the RAM this module uses (addresses as in fw_ram.h) ---- */
#define g_ui_screen         ram_006             /* u8  current screen 0..14 */
#define g_ui_screen_ticks   ram_00e             /* u16 1.008 ms ticks since ui_enter_screen (TIM6) */
#define g_ui_flags          ram_019             /* u8  bit7 UI tick / bit6 first pass / bit5 firing / bit3 batt empty / bit1 */
#define g_ui_flags1b        ram_01b             /* u8  bit6 (blocks screen 4->6) / bit5 charge full / bit2 LCD woken by puff / bit1 home overdrawn */
#define g_ui_flags1c        ram_01c             /* u8  bit5 LCD power-up pending on screen 4 / bit2,bit7 button edges */
#define g_anim_frame        ram_026             /* u8  frame of the running animation */
#define g_anim_pace         ram_027             /* u8  10.08 ms counter (TIM6 slow tick) */
#define g_lcd_power_state   ram_069             /* u8  LCD power-up state 0..13, 13 = ready */
#define g_lcd_power_ticks   ram_06a             /* u16 1 ms ticks in the current LCD power-up state */
#define g_batt_gauge        ram_110             /* u8  battery gauge level 0..6 */
#define g_batt_gauge_shown  ram_0cc             /* u8  battery gauge level last seen by batt_gauge_update */
#define g_puff_ticks        ram_114             /* u16 10 ms ticks of the current puff */
#define g_puff_len          ram_116             /* u16 length of the last puff (10 ms) */
#define g_puff_ticks_seen   ram_118             /* u16 copy of g_puff_ticks */
#define g_idle_ticks        ram_11a             /* u16 10 ms ticks since last activity (sleep timer) */
#define g_adc_lsb           ram_11c             /* u32 ADC scale (set by the ADC ISR) */
#define g_coil1_sense       ram_124             /* u32 raw*2*lsb of ADC word ram_034 */
#define g_coil2_sense       ram_128             /* u32 raw*2*lsb of ADC word ram_036 */
#define g_batt_volts        FW_F32(0x2000012C)  /* float battery voltage (ram_12c) */
#define g_usage_total       ram_134             /* u32 usage counter (10 ms units, x1.67 in boost mode) */
#define g_power_mode        ram_140             /* u8  0 = normal (single coil), 1 = boost (both coils) */
#define g_coil_sel          ram_141             /* u8  normal mode: which ADC/coil channel regulates */
#define g_coil_volt_sel     ram_142             /* u8  selects the target-voltage pair */
#define g_duty_tim8         ram_144             /* u16 TIM8 CH1 compare (coil 1) */
#define g_duty_tim1         ram_146             /* u16 TIM1 CH3 compare (coil 2) */
#define g_usage_mode0       ram_148             /* u16 usage accumulated in normal mode */
#define g_btn_clicks        ram_0f0             /* u8  click counter */
#define g_btn_click_win     ram_0f2             /* u8  1 = click window open */
#define g_btn_click_ticks   ram_0f4             /* u16 10 ms ticks in the click window */
#define g_batt_meas_delay   ram_0d0             /* u32 battery re-measure countdown */
#define g_batt_meas_busy    ram_0cd             /* u8  battery measurement in progress */
#define g_chg_anim_on       ram_011             /* u8  charge animation running */

/* ---- readable aliases of the functions in ui.c ---- */
#define batt_gauge_update            fnm1_08000f8c
#define ui_draw_batt_gauge           fnm1_080020ac
#define adc_vbat_raw                 fnm1_0800239c
#define ui_screen_wake               fnm1_08002ff8
#define btn_clicks_eval              fnm1_08003f38
#define ui_anim_reset                fnm1_08005148
#define heater_regulate              fnm1_08005d8c
#define gpio_init_run                fnm1_08005e80
#define ui_screen_abort_dup          fnm1_08005ff4
#define heater_duty_for_volts        fnm1_08006100
#define batt_measure_schedule        fnm1_080063c8
#define ui_screen_abort_noheat       fnm1_080063e4
#define ui_screen_abort              fnm1_08006470
#define ui_screen_version            fnm1_08006654
#define ui_screen_afterpuff          fnm1_08006738
#define btn_click_tick               fnm1_08006860
#define ui_screen_redraw             fnm1_08006c28
#define ui_screen_home               fnm1_08006e04
#define ui_screen_puff_timeout       fnm1_080070b8
#define ui_screen_fire               fnm1_08007770
#define ui_screen_off                fnm1_08007b38
#define ui_screen_poweroff           fnm1_08007b74
#define ui_screen_poweron            fnm1_08007be8
#define ui_screen_poweron_wake       fnm1_08007c60

/* ---- functions of this module ---- */
void     fnm1_08000f8c(void);
void     fnm1_080020ac(uint32_t idx);
uint16_t fnm1_0800239c(void);
int      lcd_is_ready(void);
void     batt_update_empty_flag(void);
void     fnm1_08002ff8(void);
void     fnm1_08003f38(void);
void     fnm1_08005148(void);
uint16_t filter_trimmed_mean_u16(uint16_t *a, int n);
void     fnm1_08005d8c(void);
void     fnm1_08005e80(void);
void     fnm1_08005ff4(void);
uint32_t filter_trimmed_mean_u32(uint32_t *a, int n);
uint16_t fnm1_08006100(float volts);
void     fnm1_080063c8(void);
void     fnm1_080063e4(void);
void     fnm1_08006470(void);
void     fnm1_08006654(void);
void     fnm1_08006738(void);
void     fnm1_08006860(void);
void     fnm1_08006c28(void);
void     fnm1_08006e04(void);
void     fnm1_080070b8(void);
void     ui_enter_screen(void);
void     fnm1_08007770(void);
void     ui_state_prefire(void);
void     lcd_power_state_reset(void);
void     fnm1_08007b38(void);
void     fnm1_08007b74(void);
void     fnm1_08007be8(void);
void     fnm1_08007c60(void);

/* ---- other modules (stock labels; what they do, from reading fw_m1.S) ---- */
void lcd_draw_xflash(int x, int y, int w, int h, uint32_t flash_addr); /* lcd: blit w*h RGB565 from SPI NOR */
void lcd_fill_rect(int x, int y, int w, int h, uint16_t color);        /* lcd: fill rectangle */
void fnm1_08002ab0(void);   /* lcd: LCD power-up state machine step (g_lcd_power_state 0..13) */
void fnm1_08002f8c(void);   /* lcd: full home redraw (gauges, mode pictures, brightness icon, strip frame) */
void fnm1_0800663c(void);   /* lcd: version bitmap 60x32 at (34,64) from MCU flash 0x08007FD4 */
void fnm1_080066c8(void);   /* lcd: full-screen 128x160 vape animation step (54 frames at 0x124710) */
void fnm1_08004df4(void);   /* lcd: same animation step for the fire screen, sets g_ui_flags1b bit1 */
void fnm1_0800369c(void);   /* sys: lcd_fill_rect(0,0,128,160,0) */
void fnm1_08003e74(void);   /* fire: backlight on (TIM3 CH1 1200 or 4001 by brightness ram_0dc) */
void fnm1_080023a8(void);   /* fire: backlight off */
void fnm1_080015dc(void);   /* fire: both heaters off (TIM1 CH3 = TIM8 CH1 = 0), chg_enable */
void fnm1_08006228(void);   /* fire: heater on at the duty for the selected target voltage */
void fnm1_08004be8(uint32_t duty);  /* fire: TIM8 CH1 = duty (coil 1) */
void fnm1_08004c04(uint32_t duty);  /* fire: TIM1 CH3 = duty (coil 2) */
void fnm1_08007af8(void);   /* fire: battery >= 4.12 V at gauge 6 -> g_ui_flags1b bit5 (charge full) */
void fnm1_08006eb4(void);   /* sys: home battery part (charge animation, low-battery blink, unplug debounce) */
void fnm1_0800417c(void);   /* sys: home juice part (juice gauge on level drop, usage save, low-juice blink) */
void fnm1_08003c84(void);   /* sys: home strip animation 120x32 at (4,86), 29 frames */
void fnm1_08005228(void);   /* sys: off-screen charge display (animation by %, % readout) */
void fnm1_080013b4(void);   /* sys: ram_02d = 0 (charge display off) */
uint32_t adc_batt_raw(void);        /* fire: ADC word ram_034 */
uint32_t adc_coil_raw(void);        /* fire: ADC word ram_036 */
void swd_pins_init(void);           /* sys */
void chg_enable(void);              /* power */
void draw_exti_init(void);          /* sys: MIC (PA3) EXTI */
