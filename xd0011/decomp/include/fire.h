/*
 * fire.h -- RAM views, constants and prototypes of src/fire.c (PWM timers, heater gates, tick timer,
 * backlight, LCD power-up sequence, wake EXTI). Only fire.c includes this.
 */
#pragma once
#include <stdint.h>
#include "fw_ram.h"

/* ---- RAM views with the width the stock code uses ------------------------------------------ */
#define g_ui_screen         FW_U8(0x20000006)    /* UI state                                        */
#define g_wake_src          FW_U8(0x20000000)    /* wake source: 1 = MIC PA3, 2 = CHRG PB1, 3 = button PA7 */
#define g_flags1b           FW_U8(0x2000001B)    /* bit6: backlight wake suppressed                 */
#define g_flags1c           FW_U8(0x2000001C)    /* bit6: backlight on (dimming armed)              */
#define F1B_NO_BL_WAKE      0x40
#define F1C_BL_ON           0x40
#define g_pwm_period        FW_U16(0x20000060)   /* last PWM ARR written by an init                 */
#define g_bl_level          FW_U8(0x20000062)    /* backlight level, % of the table maximum         */
#define g_bl_level_min      FW_U8(0x20000063)    /* lowest level since the last wake                */
#define g_lcd_pwr_state     FW_U8(0x20000069)    /* LCD power-up sequence state 0..13               */
#define g_lcd_pwr_ms        FW_U16(0x2000006A)   /* ms counter of that sequence (ui_ms_counter_tick) */
#define g_bl_type           FW_U8(0x200000DC)    /* brightness setting (1-s button press toggles; boot 1):
                                                    0 = dim (CCR 1200 = 30 %), 1 = full (CCR 4001)  */
#define g_lcd_panel         FW_U8(0x200000F6)    /* panel variant: MADCTL / init branch             */
#define g_bl_ccr            FW_U16(0x2000010A)   /* TIM3 CCR1 (PA6 backlight)                       */
#define g_puff_time_shown   FW_U16(0x20000118)   /* cleared by every heater-off                     */
#define g_idle_ticks        FW_U16(0x2000011A)   /* ticks since last activity (dimming)             */
#define g_bl_ccr_copy       FW_U16(0x20000130)
#define g_coil_mode         FW_U8(0x20000140)    /* 0 = single coil, else both (boot 1; click toggles) */
#define g_coil_sel          FW_U8(0x20000141)    /* single mode: 0 = PB8/TIM8 coil, else PA5/TIM1;
                                                    swapped every 800 usage ticks (fnm1_080061a8)    */
#define g_vbat_hi           FW_U8(0x20000142)    /* battery > 3.70 V (fnm1_080075f0): higher targets */
#define g_duty_pb8          FW_U16(0x20000144)   /* last TIM8 CCR1 (PB8 coil) duty                  */
#define g_duty_pa5          FW_U16(0x20000146)   /* last TIM1 CCR3 (PA5 coil) duty                  */
#define g_adc_tv1_raw       FW_U16(0x20000034)
#define g_adc_tv2_raw       FW_U16(0x20000036)

/* ---- timers (SYSCLK 48 MHz; APB2 /1 -> TIM1/TIM8 48 MHz; APB1 /4 -> TIM3/TIM6 24 MHz) ------- */
#define PWM_PRESCALER        8         /* /9 */
#define PWM_HEATER_PERIOD    2660      /* TIM1/TIM8 ARR: 48 MHz / 9 / 2661 = 2004 Hz */
#define PWM_BL_PERIOD        4000      /* TIM3 ARR: 24 MHz / 9 / 4001 = 666 Hz */
#define TICK_TIM6_PERIOD     12100     /* 24 MHz / 12101 = 1983 Hz */

/* NVIC_InitType / EXTI_InitType as ARMCC lays them out (1-byte enums) */
typedef struct { uint8_t irq; uint8_t prio; uint8_t cmd; } fire_nvic_init_t;
typedef struct { uint32_t line; uint8_t mode; uint8_t trigger; uint8_t cmd; } fire_exti_init_t;

/* ---- functions of fire.c (stock symbol names; proposed names in tools/proposed_fire.txt) ----- */
void fnm1_08001424(void);              /* backlight_idle_dim */
void fnm1_08001570(void);              /* wake_exti_disable */
void fnm1_080015dc(void);              /* heater_all_off */
void fnm1_080023a8(void);              /* backlight_off */
uint16_t adc_batt_raw(void);           /* really: TV1 (PA1) raw */
uint16_t adc_coil_raw(void);           /* really: TV2 (PA2) raw */
void fnm1_08002ab0(void);              /* lcd_power_step */
void fnm1_08003e74(void);              /* backlight_wake */
void pwm_clocks_enable(void);
void pwm_pins_init(void);
void pwm_init(void);
void fnm1_08004be8(uint32_t duty);     /* heater_pb8_set_duty */
void fnm1_08004c04(uint32_t duty);     /* heater_pa5_set_duty */
void fnm1_0800540c(void);              /* heater_pa5_pwm_init (TIM1 CH3) */
void backlight_pwm_init(void);
void tick_timer_base_init(void);
void fnm1_08005530(void);              /* heater_pb8_pwm_init (TIM8 CH1) */
void tick_timer_clock_init(void);
void fnm1_080056b4(void);              /* tick_timer_init */
void tick_timer_nvic_init(void);
void fnm1_08006228(void);              /* heater_apply_power */
void heater_off_quiet(void);
void fnm1_0800651c(void);              /* heater_pa5_off_quiet */
