/*
 * fire.h -- types, RAM views and constants of src/fire.c (timers/PWM outputs, draw detection,
 * firing, heater regulation, LED/backlight fade). Only fire.c includes this.
 */
#pragma once
#include <stdint.h>
#include "fw_ram.h"

/* ---- RAM views with the width/type the stock code actually uses at that address ------------- */
#define fire_vbat_f      FW_F32(0x2000000C)   /* float: battery volts at regulation (g_vbat_volts) */
#define fire_coil_ohms   FW_F32(0x2000012C)   /* float: last coil resistance measurement (g_coil_ohms) */
#define fire_vref_lsb16  FW_U16(0x20000144)   /* g_adc_lsb_10uv read as u16 (heater_measure_coil_ohms uses ldrh) */
#define fire_batt_ring   ((volatile uint16_t *)0x20000172)   /* u16[8] idle battery-ADC ring */

/* ---- PWM timer setup (SYSCLK 48 MHz; APB2 /1 -> TIM1/TIM8 48 MHz; APB1 /4 -> TIM3/TIM6 24 MHz) */
#define PWM_PRESCALER        8         /* /9 */
#define PWM_LIGHT_PERIOD     4000      /* TIM1/TIM3 ARR (stored in g_pwm_period first) */
#define PWM_LIGHT_FULL       4001      /* CCR > ARR: output never active -> pin low all the time */
#define PWM_HEATER_PERIOD    10660     /* TIM8 ARR: 48 MHz / 9 / 10661 = 500.3 Hz */
#define PWM_HEATER_FULL      10661     /* CCR > ARR: PB8 high 100 % */
#define TICK_TIM6_PERIOD     12100     /* 24 MHz / 12101 = 1983 Hz LPTIM_TIM6 interrupt */

/* ---- 0x2000007F flags byte (bits used by this module) --------------------------------------- */
#define F7F_DRAW_LOCK   0x02   /* draw held too long (20 s / 15 s g1): no firing until released */
#define F7F_BATT_EMPTY  0x08   /* battery level g_batt_level == 0 (batt_update_empty_flag): a draw only wakes the backlight */
#define F7F_DRAW        0x10   /* a draw is being handled (fire_start ran) */
#define F7F_FIRING      0x20   /* heater is on */
#define F7F_PUFF_DONE   0x40   /* puff just ended: post-puff screen pending */

/* ---- 0x20000080 / 0x20000081 flag bits -------------------------------------------------------- */
#define F80_DRAW_SEEN   0x10   /* this draw has already been acted on */
#define F81_CLR_ON_FIRE1 0x02  /* cleared when firing starts (owner elsewhere) */
#define F81_PREFIRE     0x04   /* firing entered from UI state 2 (pre-fire screen) */
#define F81_CLR_ON_FIRE3 0x08  /* cleared when firing starts (owner elsewhere) */
#define F81_NO_BL_WAKE  0x40   /* backlight_wake() suppressed */

/* ---- 0x20000124 LED (PA5) fade state ---------------------------------------------------------- */
enum led_state {
    LED_OFF = 0, LED_ON_REQ = 1, LED_ON = 2, LED_BREATHE_REQ = 3,
    LED_BREATHE_UP = 4, LED_BREATHE_DOWN = 5, LED_OFF_REQ = 6,
};

/* NVIC_InitType as ARMCC lays it out (1-byte enums); gcc's int-sized enums would not match */
typedef struct { int8_t irq; uint8_t prio; uint8_t cmd; } fire_nvic_init_t;
