/* system.h -- clocks, timers, sleep, ADC set-up and IRQ glue of the DXW-MN30 firmware (module "system").
 * Register addresses, HAL handle layouts and named wrappers for the hidden entry points this module calls. */
#ifndef SYSTEM_H
#define SYSTEM_H
#include <stdint.h>
#include "hidden.h"
#include "fw_ram.h"

#define REG32(a)            (*(volatile uint32_t *)(a))

/* RCC */
#define RCC_APBENR1         REG32(0x4002103Cu)
#define RCC_APBENR2         REG32(0x40021040u)
#define RCC_APBENR1_PWREN   (1u << 28)
#define RCC_APBENR2_SYSCFGEN (1u << 0)
#define RCC_APBENR2_TIM1EN  (1u << 11)
#define RCC_APBENR2_TIM14EN (1u << 15)
#define RCC_APBENR2_ADCEN   (1u << 20)

/* GPIO input data registers */
#define GPIOA_IDR           REG32(0x50000010u)
#define GPIOF_IDR           REG32(0x50001410u)

/* peripheral bases */
#define TIM1_BASE           0x40012C00u
#define TIM14_BASE          0x40002000u
#define ADC1_BASE           0x40012400u

/* IRQ numbers (PY32F030) */
#define TIM1_BRK_UP_TRG_COM_IRQn 13
#define TIM14_IRQn               19

/* HAL handles in .bss (layouts from the Puya HAL; only the fields used here are named) */
typedef struct { volatile uint32_t Instance; } hal_handle_t;

typedef struct {                       /* ADC_HandleTypeDef, at 0x20000238 */
    volatile uint32_t Instance;        /* +0x00 */
    volatile uint32_t ClockPrescaler;  /* +0x04 */
    volatile uint32_t Resolution;      /* +0x08 */
    volatile uint32_t DataAlign;       /* +0x0C */
    volatile uint32_t ScanConvMode;    /* +0x10 */
    volatile uint32_t EOCSelection;    /* +0x14 */
    volatile uint8_t  LowPowerAutoWait;      /* +0x18 */
    volatile uint8_t  ContinuousConvMode;    /* +0x19 */
    volatile uint8_t  DiscontinuousConvMode; /* +0x1A */
    uint8_t           _pad1b;
    volatile uint32_t ExternalTrigConv;      /* +0x1C */
    volatile uint32_t ExternalTrigConvEdge;  /* +0x20 */
    volatile uint32_t DMAContinuousRequests; /* +0x24 (not written by the firmware) */
    volatile uint32_t Overrun;               /* +0x28 */
    volatile uint32_t SamplingTimeCommon;    /* +0x2C */
} adc_handle_t;

#define g_hiwdg   ((hal_handle_t *)0x2000019Cu)   /* IWDG_HandleTypeDef (Instance, Prescaler, Reload) */
#define g_hlptim  ((hal_handle_t *)0x200001A8u)   /* LPTIM_HandleTypeDef */
#define g_htim1   ((hal_handle_t *)0x200001B8u)   /* TIM_HandleTypeDef for TIM1 */
#define g_htim14  ((hal_handle_t *)0x200001F8u)   /* TIM_HandleTypeDef for TIM14 */
#define g_hadc    ((adc_handle_t *)0x20000238u)   /* ADC_HandleTypeDef */

/* register blocks reached through the handles' Instance pointer */
typedef struct { volatile uint32_t ISR, IER, CR; } adc_regs_t;          /* ADC: ISR +0, CR +8 */
typedef struct { volatile uint32_t ISR, ICR, IER, CFGR, CR; } lptim_regs_t; /* LPTIM: CR +0x10 */

/* ADC init values (Puya HAL names) */
#define ADC_CLOCK_SYNC_PCLK_DIV4   0x20000000u
#define ADC_SCAN_DIRECTION_FORWARD 1u
#define ADC_EOC_SINGLE_CONV        4u
#define ADC_SOFTWARE_START         0x1C1u
#define ADC_SAMPLETIME_71CYCLES_5  6u
#define ADC_FLAG_EOSMP             2u

#define PWR_LOWPOWERREGULATOR_ON   0x4000u
#define PWR_STOPENTRY_WFI          1u

/* stock RAM used here */
#define ram_tick_cnt    g_tick   /* u8, +1 per TIM1 update */
#define ram_disp_div    g_disp_div   /* u8, divides the TIM1 update by 2 for the display/UI pass */
#define ram_power_on    g_firing   /* u8, nonzero while the output stage is active */
#define ram_out_mask    g_coil_mask   /* u8 bit0/1/2: which coil channels get the per-tick PWM step */
#define ram_fault_mask  g_coil_faults   /* u8 bit0/1/2: channel that tripped the sense check */
#define ram_ch1_on      g_coilA_on   /* u8, ==1: channel PA6 (sense PA5) driven */
#define ram_ch2_on      g_coilB_on   /* u8, ==1: channel PA3 (sense PA4) driven */
#define ram_ch3_on      g_coilC_on   /* u8, ==1: channel PA1 (sense PA2) driven */
#define ram_fault_show  g_fault_show   /* u8, set to 10 on a sense trip */
#define ram_ch1_fault   g_coilA_state   /* u8, set to 5 on a PA5 trip */
#define ram_ch2_fault   g_coilB_state   /* u8, set to 5 on a PA4 trip */
#define ram_ch3_fault   g_coilC_state   /* u8, set to 5 on a PA2 trip */
#define ram_pf1_level   g_pf1_charger   /* u8, last seen PF1 level (wake on change) */
#define ram_btn_level   g_btn_level   /* u8, last seen PF2 (button) level (wake on change) */

/* readable functions this module calls (library code kept in asm, and other modules) */
void     HAL_PWR_EnterSTOPMode(uint32_t regulator, uint32_t entry); /* HAL_PWR_EnterSTOPMode */
void     HAL_ResumeTick(void);                               /* HAL_ResumeTick */
void     HAL_SuspendTick(void);                               /* HAL_SuspendTick */
void     HAL_TIM_IRQHandler(void *htim);                         /* HAL_TIM_IRQHandler */
void     NVIC_EnableIRQ(int32_t irqn);                       /* NVIC_EnableIRQ (static copy) */
void     NVIC_SetPriority(int32_t irqn, uint32_t prio);        /* NVIC_SetPriority (static copy) */
void     coilA_pwm_tick(void);                               /* power: per-tick step, channel 1 */
void     coilB_pwm_tick(void);                               /* power: per-tick step, channel 2 */
void     coilC_pwm_tick(void);                               /* power: per-tick step, channel 3 */
void     coils_all_off(void);                               /* power: all outputs off */
void     disp_scan_step(void);                               /* display/LED refresh pass */
void     draw_sensor_tick(void);                               /* input/UI pass */

/* hidden entry points (named from how this module's code uses them) */
static inline void hid_lptim_irq(void *h)        { HCALL1(0x080017DEu, h); }       /* LPTIM IRQ body, r0 = &hlptim */
static inline void hid_iwdg_refresh(void *h)     { HCALL1(0x08001738u, h); }       /* r0 = &hiwdg */
static inline void hid_pre_stop(uint32_t a, uint32_t b) { HCALL2(0x080005ACu, a, b); } /* before STOP; r0/r1 are leftovers */
static inline void hid_pre_stop2(void)           { HCALL0(0x080002A4u); }          /* before STOP, no arguments */
static inline uint32_t hid_adc_pre_init(void *h, uint32_t r1) { return HCALL2(0x08000E88u, h, r1); } /* r0=&hadc, !=0 -> error */
static inline void hid_error_handler(void)       { HCALL0(0x080002A0u); }          /* called on HAL error status */
static inline void hid_adc_init(void *h, uint32_t r1) { HCALL2(0x080010DCu, h, r1); } /* r0=&hadc with Init filled */

#endif
