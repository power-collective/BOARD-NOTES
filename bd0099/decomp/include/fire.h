/*
 * fire.h -- draw detection, firing, constant-RMS heater regulation, coil check, ADC/battery
 * sensing and the TIM1 heater PWM of the BD0099 pod (src/fire.c).
 *
 * The macros below are better-named, correctly typed aliases for SRAM variables that fw_ram.h
 * lists under ram_XXXX / historical names (same addresses). Bit masks document the flag bytes
 * that this module reads and writes.
 */
#pragma once
#include "fw.h"

/* ---- aliases (address -> meaning) ---------------------------------------------------------- */
#define g_pwm_period        FW_U16(0x200000DA)  /* TIM1 period in counts (ARR + 1; 16000 at 48 MHz / 3 kHz). fw_ram.h calls it g_duty */
#define g_heater_on_        FW_U16(0x200000DC)  /* only ever cleared (heater_off); no reader found */
#define g_setpoint_max      FW_U16(0x200000DE)  /* RMS setpoint ceiling, mV (fn_08005614: 3000 / 3100 / 3350) */
#define g_setpoint_mv       FW_U16(0x200000E0)  /* current RMS setpoint, mV (= g_setpoint) */
#define g_lowbatt_cnt       FW_U8 (0x200000D9)  /* consecutive "< 2850 mV while bit0" samples (trips at 1) */

#define g_flags             FW_U8 (0x200001AD)  /* run/fault flags, FLAG_* below */
#define g_fault_latch       FW_U8 (0x200001AE)  /* latched fault history, FAULT_* below */
#define g_sleep_idle        FW_U16(0x200001B8)  /* sleep countdown, cleared on any draw activity */
#define g_short_thresh      FW_U16(0x200001BA)  /* coil check: below = short (app_main sets 3780) */
#define g_long_puffs        FW_U16(0x200001BC)  /* number of draws >= 600 ms */
#define g_usage_counter     FW_U32(0x200001C0)  /* total heated time, 0.1 s units (feeds usage_pct) */
#define g_adc_snap          FW_PTR(volatile uint16_t, 0x200001D4)  /* battery_mv's copy of g_adc_buf (8 x u16) */

#define g_fire_armed        FW_U8 (0x20000238)  /* 1 = a draw may fire; 0 = locked (fault / cut-off) */
#define g_draw_inhibit      FW_U8 (0x20000239)  /* non-zero: PB5 is ignored (cleared when docked) */
#define g_input_edges       FW_U8 (0x2000023A)  /* rising edges this tick (bit1 = PB5 draw) */
#define g_input_prev        FW_U8 (0x2000023B)  /* input bits of the previous tick */
#define g_draw_ms           FW_U16(0x2000023C)  /* time into the current draw, ms (5 ms steps) */
#define g_idle_ms           FW_U16(0x20000240)  /* time since the draw ended, ms (saturates at 4020) */

#define g_sys_flags         FW_U8 (0x20000244)  /* bit0 low-batt cut-off enable, bit1 docked (PA2 low), bit2 TIM1 update seen */
#define g_usage_pct         FW_U8 (0x20000247)  /* 100 .. 0, from g_usage_counter */
#define g_batt_mv           FW_U16(0x20000248)  /* battery (= VDD) mV, 4914000 / median VREFINT */
#define g_rest_mv           FW_U16(0x2000024A)  /* battery mV latched at the draw's rising edge */
#define g_load_mv           FW_U16(0x2000024C)  /* battery mV sampled late in a PWM period (FET on) */
#define g_awd_vref_high     FW_U16(0x2000024E)  /* ADC watchdog high threshold on VREFINT raw (1694 = ~2900 mV) */
#define g_usage_counter2    FW_U32(0x20000250)  /* second copy of the heated-time total (never read) */
#define g_cfg_rd            FW_PTR(volatile uint32_t, 0x20000260)  /* cfg_load's copy of the 3 config words */

#define g_sig_flags         FW_U8 (0x200002D4)  /* PB7 signalling state; bit0 batt-not-full, bit1 mode */

/* ---- g_flags bits -------------------------------------------------------------------------- */
#define FLAG_LOW_BATT       0x02u   /* draw refused (< 3600 mV at edge) or < 2850 mV cut-off */
#define FLAG_SHORT          0x04u   /* coil check: short */
#define FLAG_OPEN           0x08u   /* coil check: open / no coil */

/* ---- g_fault_latch bits -------------------------------------------------------------------- */
#define FAULT_LOW_BATT      0x02u
#define FAULT_SHORT         0x08u
#define FAULT_TIMEOUT       0x10u
#define FAULT_OPEN          0x20u

/* ---- g_sys_flags bits ---------------------------------------------------------------------- */
#define SYS_LOWBATT_CUT     0x01u   /* enables the 2850 mV cut-off in battery_mv (no setter found) */
#define SYS_DOCKED          0x02u
#define SYS_TIM1_UPDATE     0x04u   /* set by the TIM1 update ISR, consumed by battery_mv */

/* ---- fn_08004e38 (PB7 signal to the base) codes used here ----------------------------------- */
enum {
    SIG_DRAW_END    = 1,
    SIG_FIRE_START  = 2,
    SIG_LOW_BATT    = 3,
    SIG_TIMEOUT     = 4,
    SIG_SHORT       = 5,
    SIG_OPEN        = 6,
    SIG_REARM_UNDOCKED = 7,
};

/* ---- constants ----------------------------------------------------------------------------- */
#define HEATER_PWM_HZ       3000u
#define DRAW_MIN_MV         3600    /* battery needed at the rising edge */
#define DRAW_CUTOFF_MS      6000    /* hard cut-off */
#define DRAW_MS_CAP         20010   /* g_draw_ms saturation */
#define IDLE_MS_CAP         4020
#define REARM_MS            500     /* after release: re-arm, clear coil faults */
#define COIL_OPEN_RAW       4029    /* coil check: above = open */
#define BATT_CUTOFF_MV      2850    /* runtime cut-off while SYS_LOWBATT_CUT */
#define VREFINT_MV_K        4914000 /* mV = K / raw VREFINT (1.2 V * 4095) */

/* PB5 draw sensor, PA2 dock sense, PA3 open-drain output, PA1 heater gate */
#define PIN_DRAW            0x0020u /* PB5 */
#define PIN_DOCK            0x0004u /* PA2 */
#define PIN_PA3             0x0008u /* PA3 */
#define PIN_HEATER          0x0002u /* PA1 */

/* ---- this module ----------------------------------------------------------------------------- */
void     fire_state_machine(void);
int      coil_check(void);                          /* 1 = coil OK, 0 = short/open (fault set) */
void     heater_compute_duty(void);
uint8_t  heater_duty_from_ratio(int target_mv, int vbat_mv);   /* duty %, 0..100 */
void     heater_off(void);
void     heater_set_duty(int on_counts);
void     heater_tim1_init(void);
void     adc_init(void);
void     battery_mv(void);
uint16_t adc_sort_average(int column);
void     fn_0800130c(void *hdma);                   /* ADC_DMAError: -> HAL_ADC_ErrorCallback */
void     fn_08001ff0(void *h);                   /* HAL_ADC_ConvCpltCallback: -> battery_mv */
void     fn_08001ffe(void *h);                   /* HAL_ADC_MspDeInit (weak, empty) */
uint32_t cfg_load(void);
uint8_t  usage_pct(uint32_t counter);
void     pa3_enable_write(int on);
void     fn_08004ba8(void);                         /* sleep: park the heater pin, TIM1 off */
void     fn_080046fc(void);                         /* sleep: PB5 as wake EXTI (or plain input) */
void     fn_08004768(uint32_t ticks256);            /* sleep: LPTIM1 single-shot wake */
void     fn_080047c0(void);                         /* sleep: PA3 low, park port B, PA2 wake EXTI */

/* ---- external (other modules, still asm) ------------------------------------------------------ */
void     fn_08004e38(int code);                     /* PB7 signal to the base, SIG_* codes */
void     fn_08005614(void);                         /* pick g_setpoint_max / g_setpoint */
void     delay_loop(uint32_t n);
void     gpio_park_b_(void);
void     fn_08001ffa(void *h);                   /* HAL_ADC_ErrorCallback (weak, empty) */
extern const uint8_t __app_image_end[];             /* end of the stock image (fw.S) */
