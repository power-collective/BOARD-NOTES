/*
 * fire.h -- heater PWM (TIM3), ADC set-up and firing constants (src/fire.c).
 *
 * TIM3: 48 MHz / (37+1) / (499+1) = 2.53 kHz, both channels PWM mode 1:
 *   CH3 = PB0 = coil A gate, polarity high: CCR3 = 500 - 5*pct  (500 = output high = off)
 *   CH4 = PB1 = coil B gate, polarity low : CCR4 = 5*pct        (0   = output high = off)
 *   -> both gates are active low (high-side P-FETs or inverted drivers); idle = both high.
 * ADC: continuous backward scan ch12, 7, 6, 2 -> g_adc_buf[] = [VREFINT, PA7, PA6, PA2] x 4,
 *   DMA1 ch1 circular, 16 half-words.
 *   PA7 (slot 1) = coil A output node, PA6 (slot 2) = coil B output node, PA2 (slot 3) = switch.
 */
#pragma once
#include <stddef.h>
#include "modes.h"

/* ---- TIM3 -------------------------------------------------------------------------------- */
#define RCC_TIM3_BIT        (1u << 1)   /* APBENR1.TIM3EN */
#define RCC_ADC_BIT         (1u << 20)  /* APBRSTR2.ADCRST / APBENR2.ADCEN */
#define HEATER_PWM_TOP      500u
#define HEATER_CNT_RESTART  499u
#define TIM_CHANNEL_3       8u
#define TIM_CHANNEL_4       0xCu
#define TIM_OCMODE_PWM1     0x60u
#define TIM_OCPOLARITY_LOW  2u
#define TIM_OCNPOLARITY_LOW 8u

/* ---- ADC buffer slots -------------------------------------------------------------------- */
#define ADC_ROUNDS          4u
#define ADC_SLOTS           4u
#define ADC_SLOT_VREF       0u
#define ADC_SLOT_COIL_A     1u      /* PA7, ch7 */
#define ADC_SLOT_COIL_B     2u      /* PA6, ch6 */
#define ADC_SLOT_SWITCH     3u      /* PA2, ch2 */

/* coil node thresholds (12-bit counts relative to VDD = battery) */
#define COIL_ADC_LOW        3700u   /* 0xE74: below while driven -> load pulls node (short/ok) */
#define COIL_ADC_OPEN       4080u   /* 0xFF0: above -> nothing connected                       */
#define COIL_ADC_FLOOR      400u    /* 0x190 */
#define COIL_CHECK_SHORT    0u
#define COIL_CHECK_OK       800u
#define COIL_CHECK_OPEN     9999u

/* ---- HAL handle layouts (Puya HAL, ARMCC) ------------------------------------------------ */
typedef struct {
    void    *Instance;                  /* 0x00 */
    uint32_t ClockPrescaler;            /* 0x04 */
    uint32_t Resolution;                /* 0x08 */
    uint32_t DataAlign;                 /* 0x0C */
    uint32_t ScanConvMode;              /* 0x10 */
    uint32_t EOCSelection;              /* 0x14 */
    uint8_t  LowPowerAutoWait;          /* 0x18 */
    uint8_t  ContinuousConvMode;        /* 0x19 */
    uint8_t  DiscontinuousConvMode;     /* 0x1A */
    uint32_t ExternalTrigConv;          /* 0x1C */
    uint32_t ExternalTrigConvEdge;      /* 0x20 */
    uint8_t  DMAContinuousRequests;     /* 0x24 */
    uint32_t Overrun;                   /* 0x28 */
    uint32_t SamplingTimeCommon;        /* 0x2C */
    void    *DMA_Handle;                /* 0x30 */
} adc_handle_t;

typedef struct { uint32_t Channel, Rank, SamplingTime; } adc_channel_conf_t;

typedef struct {
    uint32_t WatchdogMode;              /* 0x00 */
    uint32_t Channel;                   /* 0x04 */
    uint8_t  ITMode;                    /* 0x08 */
    uint32_t HighThreshold;             /* 0x0C */
    uint32_t LowThreshold;              /* 0x10 */
} adc_awd_conf_t;

typedef struct {
    void    *Instance;                  /* 0x00 */
    uint32_t Prescaler;                 /* 0x04 */
    uint32_t CounterMode;               /* 0x08 */
    uint32_t Period;                    /* 0x0C */
    uint32_t ClockDivision;             /* 0x10 */
    uint32_t RepetitionCounter;         /* 0x14 */
    uint32_t AutoReloadPreload;         /* 0x18 */
} tim_handle_t;

typedef struct {
    uint32_t OCMode;                    /* 0x00 */
    uint32_t Pulse;                     /* 0x04 */
    uint32_t OCPolarity;                /* 0x08 */
    uint32_t OCNPolarity;               /* 0x0C */
    uint32_t OCFastMode;                /* 0x10 */
    uint32_t OCIdleState;               /* 0x14 */
    uint32_t OCNIdleState;              /* 0x18 */
} tim_oc_t;

_Static_assert(offsetof(adc_handle_t, DMA_Handle) == 0x30, "hadc layout");
_Static_assert(offsetof(adc_awd_conf_t, HighThreshold) == 0x0C, "awd layout");

#define HADC        (*(volatile adc_handle_t *)0x200008F8)
#define ADC_CHCONF  (*(volatile adc_channel_conf_t *)0x20000938)   /* hadc + 0x40 */
#define ADC_AWDCONF (*(volatile adc_awd_conf_t *)0x20000B9C)
#define HTIM3       (*(volatile tim_handle_t *)0x200007E4)
#define TIM3_OC     (*(volatile tim_oc_t *)0x20000840)

#define ADC_CH_PA2_SWITCH   2u
#define ADC_CH_PA6_COIL_B   6u
#define ADC_CH_PA7_COIL_A   7u
#define ADC_CH_VREFINT      12u
#define ADC_COMP_IRQn       12
#define DMA1_Channel1_IRQn  9

/* ---- firing setpoints (mV RMS across the coil, from fn_08000b3c) ------------------------- */
#define FIRE_CUTOFF_MS      9000u
#define BATT_FIRE_MIN_MV    3550u   /* 0xDDE: below -> NT_LOWBAT at fire */
#define BATT_FIRE_MIN0_MV   3650u   /* ... when the displayed % is 0 */
#define FLAT_FIRE_MAX_MS    60000u
#define USAGE_AGED_MS       1300000u /* 0x13D620: after 21.7 min of heating use lower setpoints */
