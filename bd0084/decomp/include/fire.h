/*
 * fire.h -- heater PWM (TIM3), ADC set-up and firing constants (src/fire.c).
 *
 * TIM3: 48 MHz / (47+1) / (499+1) = 2.0 kHz (BD0085: PSC 37, 2.53 kHz), both channels PWM mode 1:
 *   CH3 = PB0 = coil A gate, polarity high: CCR3 = 500 - 5*pct  (500 = output high = off)
 *   CH4 = PB1 = coil B gate, polarity low : CCR4 = 5*pct        (0   = output high = off)
 *   -> both gates are active low; idle = both high.
 * ADC: continuous backward scan ch12, 7, 6, 2 -> g_adc_buf[] = [VREFINT, PA7, PA6, PA2] x 4,
 *   DMA1 ch1 circular, 16 half-words.
 */
#pragma once
#include <stddef.h>
#include "modes.h"

#define RCC_APBRSTR2        (*(volatile uint32_t *)0x40021030)
#define RCC_APBENR1         (*(volatile uint32_t *)0x4002103C)
#define RCC_APBENR2         (*(volatile uint32_t *)0x40021040)
#define ADC1_CCSR           (*(volatile uint32_t *)0x40012444)
#define TIM3_CNT            (*(volatile uint32_t *)0x40000424)
#define TIM3_CCR3           (*(volatile uint32_t *)0x4000043C)
#define TIM3_CCR4           (*(volatile uint32_t *)0x40000440)
#define ADC1_BASE_P         ((void *)0x40012400)
#define TIM3_BASE_P         ((void *)0x40000400)

#define RCC_TIM3_BIT        (1u << 1)
#define RCC_ADC_BIT         (1u << 20)
#define ADC_CCSR_CALSMP0    (1u << 12)
#define ADC_CCSR_CALSMP1    (1u << 13)
#define ADC_CCSR_CALFAIL_B  (1u << 30)
#define ADC_CCSR_CALON_B    (1u << 31)

#define HEATER_PWM_TOP      500u
#define HEATER_CNT_RESTART  499u
#define TIM3_PRESCALER      47u
#define TIM_CHANNEL_3       8u
#define TIM_CHANNEL_4       0xCu
#define TIM_OCMODE_PWM1     0x60u
#define TIM_OCPOLARITY_LOW  2u
#define TIM_OCNPOLARITY_LOW 8u

#define ADC_ROUNDS          4u
#define ADC_SLOTS           4u
#define ADC_SLOT_VREF       0u
#define ADC_SLOT_COIL_A     1u      /* PA7, ch7 */
#define ADC_SLOT_COIL_B     2u      /* PA6, ch6 */
#define ADC_SLOT_SWITCH     3u      /* PA2, ch2 */

#define COIL_ADC_LOW        3700u
#define COIL_ADC_OPEN       4080u
#define COIL_ADC_FLOOR      400u
#define COIL_CHECK_SHORT    0u
#define COIL_CHECK_OK       800u
#define COIL_CHECK_OPEN     9999u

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

#define HADC        (*(volatile adc_handle_t *)0x2000091C)
#define ADC_CHCONF  (*(volatile adc_channel_conf_t *)0x2000095C)   /* hadc + 0x40 */
#define ADC_AWDCONF (*(volatile adc_awd_conf_t *)0x20000BC0)
#define HTIM3       (*(volatile tim_handle_t *)0x20000808)
#define TIM3_OC     (*(volatile tim_oc_t *)0x20000864)             /* htim3 + 0x5C */

#define ADC_CH_PA2_SWITCH   2u
#define ADC_CH_PA6_COIL_B   6u
#define ADC_CH_PA7_COIL_A   7u
#define ADC_CH_VREFINT      12u
#define ADC_COMP_IRQn       12
#define DMA1_Channel1_IRQn  9

/* ---- firing (mV, constant-power targets for fn_08000d28) --------------------------------- */
#define FIRE_CUTOFF_MS      9000u
#define BATT_FIRE_MIN_MV    3550u
#define BATT_FIRE_MIN0_MV   3650u
#define FLAT_FIRE_MAX_MS    60000u
#define AWD_THR_MAX         1755u   /* 0x6DB clamp of 4915200 / (mV - 900) */
