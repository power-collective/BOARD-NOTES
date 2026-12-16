/*
 * fire.h -- heater / firing / ADC constants shared by src/fire.c and src/power.c.
 *
 * Hardware (BD0053, PY32F030, SYSCLK 24 MHz):
 *   TIM1 = heater PWM, 24 MHz / 48 / 500 = 1 kHz, both FET gates active low:
 *     coil "A"  PB3  = TIM1_CH2, PWM1, polarity high : CCR2 = 500 - 5*pct  (500 = always high = off)
 *     coil "B"  PA11 = TIM1_CH4, PWM1, polarity low  : CCR4 = 5*pct         (0   = never low  = off)
 *   ADC1 continuous backward scan, DMA1 ch1 circular into g_adc_dma[16] = 4 rounds of
 *     slot 0 = ch12 VREFINT (-> VDD = battery), slot 1 = ch9 PB1, slot 2 = ch8 PB0, slot 3 = ch2 PA2
 *   PB0 / PB1 = the two heater output nodes (ADC counts relative to VDD = battery).
 *   PA3 = puff (airflow) sensor, high while drawing.
 */
#pragma once
#include "fw.h"

/* ---- ram_0ec (0x200000EC): fire result / fault flags --------------------------------------- */
#define FIRE_F_SHORT        0x01u   /* coil short: pre-fire check < 300, ADC DMA half-callback, AWD */
#define FIRE_F_OPEN         0x02u   /* pre-fire check > 2200 (no coil) */
#define FIRE_F_LOWBATT      0x04u   /* pre-fire < 3350/3450 mV, or < 2950 mV for 9 ms while firing */
#define FIRE_F_EMPTY        0x10u   /* puff ended with remaining-usage <= 5 % */
#define FIRE_F_TIMEOUT      0x20u   /* puff longer than 9 s */

/* ---- ram_0e8 (0x200000E8) bits used by the firing code ------------------------------------- */
#define FLAGS_E8_DUAL_ANIM  0x08u   /* toggled every dual-coil puff: UI state 1 / 9 */
#define FLAGS_E8_BIT4       0x10u   /* cleared at fire start */
#define FLAGS_E8_COIL_B     0x40u   /* single-coil positions: PA11 (coil B) in use instead of PB3 */

/* ---- g_flags (0x200000CC) bits used here ------------------------------------------------- */
#define GFLAG_1MS           0x01u   /* set by the TIM16 1 kHz callback */
#define GFLAG_BIT7          0x80u   /* set after a normal puff, cleared on fault/empty */

/* ---- firing variables (not in fw_ram.h because another module named the address first) ----- */
#define g_fire_ms           g_mode_ms           /* 0x20000104: in g_mode 1 = ms since fire start */
#define g_coil_a_puffs      FW_U16(0x20000114)  /* = g_boot_sample_i (reused after boot) */

/* ---- TIM1 heater PWM --------------------------------------------------------------------- */
#define HEATER_PWM_TOP      500u    /* ARR 499 -> 500 counts per 1 ms */
#define HEATER_CNT_RESTART  499u    /* CNT = ARR: next tick starts a fresh period */

/* ---- ADC DMA buffer slots ---------------------------------------------------------------- */
#define ADC_ROUNDS          4u
#define ADC_SLOTS           4u
#define ADC_SLOT_VREF       0u
#define ADC_SLOT_PB1        1u
#define ADC_SLOT_PB0        2u
#define ADC_SLOT_PA2        3u

/* ---- functions owned by other modules (src/ui.c) ----------------------------------------- */
#define ui_dispatch(state)      ui_tick(state)          /* ui_tick */
#define usage_remaining_pct(ms) liquid_remaining_pct(ms)             /* liquid_remaining_pct */
