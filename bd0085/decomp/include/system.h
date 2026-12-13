/*
 * system.h -- reset entry, clocks, board bring-up, the 1 ms TIM16 tick, watchdog, LPTIM wake
 * timer, STOP-mode sleep/wake, interrupt handlers (src/system.c), plus the precise prototypes of
 * the HAL / other-module functions system.c calls.
 *
 * Include after fw.h with FW_NO_APP_PROTOS defined.
 */
#pragma once
#include <stdint.h>

/* ---- HAL structures (Puya PY32F0 HAL layouts) -------------------------------------------- */
typedef struct {
    uint32_t OscillatorType;        /* 0x00 */
    uint32_t HSEState;              /* 0x04 */
    uint32_t HSEFreq;               /* 0x08 */
    uint32_t LSEState;              /* 0x0C */
    uint32_t LSEDriver;             /* 0x10 */
    uint32_t HSIState;              /* 0x14 */
    uint32_t HSIDiv;                /* 0x18 */
    uint32_t HSICalibrationValue;   /* 0x1C: trim | frequency select */
    uint32_t LSIState;              /* 0x20 */
    uint32_t PLLState;              /* 0x24 */
    uint32_t PLLSource;             /* 0x28 */
} RCC_OscInitTypeDef;               /* 0x2C */

typedef struct {
    uint32_t ClockType;
    uint32_t SYSCLKSource;
    uint32_t AHBCLKDivider;
    uint32_t APB1CLKDivider;
} RCC_ClkInitTypeDef;

typedef struct {
    uint32_t PeriphClockSelection;  /* 0x00 */
    uint32_t reserved[3];           /* 0x04..0x0C */
    uint32_t LptimClockSelection;   /* 0x10 */
    uint32_t reserved2;             /* 0x14 */
} RCC_PeriphCLKInitTypeDef;

typedef struct {                    /* hiwdg 0x2000089C */
    IWDG_TypeDef *Instance;
    uint32_t Prescaler;
    uint32_t Reload;
} IWDG_HandleHead;

typedef struct {                    /* hlptim 0x20000B8C (first part) */
    LPTIM_TypeDef *Instance;
    uint32_t Prescaler;
    uint32_t UpdateMode;
} LPTIM_HandleHead;

typedef struct {                    /* DMA_HandleTypeDef (first part) */
    void    *Instance;              /* 0x00 DMA_Channel_TypeDef * */
    uint32_t Direction;             /* 0x04 */
    uint32_t PeriphInc;             /* 0x08 */
    uint32_t MemInc;                /* 0x0C */
    uint32_t PeriphDataAlignment;   /* 0x10 */
    uint32_t MemDataAlignment;      /* 0x14 */
    uint32_t Mode;                  /* 0x18 */
    uint32_t Priority;              /* 0x1C */
    uint8_t  Lock, State, pad[2];   /* 0x20 */
    void    *Parent;                /* 0x24 */
} DMA_HandleHead;

typedef struct {                    /* TIM_HandleTypeDef (Puya HAL, 0x40 bytes) */
    TIM_TypeDef *Instance;          /* 0x00 */
    uint32_t Prescaler;             /* 0x04 */
    uint32_t CounterMode;           /* 0x08 */
    uint32_t Period;                /* 0x0C */
    uint32_t ClockDivision;         /* 0x10 */
    uint32_t RepetitionCounter;     /* 0x14 */
    uint32_t AutoReloadPreload;     /* 0x18 */
    uint32_t Channel;               /* 0x1C */
    void    *hdma[7];               /* 0x20: [0]=UPDATE [1]=CC1 [2]=CC2 [3]=CC3 [4]=CC4 [5]=COM [6]=TRIG */
    uint8_t  Lock;                  /* 0x3C */
    uint8_t  State;                 /* 0x3D */
} TIM_HandleHead;

/* ---- handles (stock .bss) ------------------------------------------------------------------ */
#define HTIM16      ((volatile TIM_HandleHead *)0x20000764)    /* TIM16: 1 ms application tick */
#define HTIM1_      ((void *)0x200007A4)   /* a TIM handle that is NEVER initialised (Instance stays 0):
                                              the sleep path stops "PWM CH3/CH4" on it -- a BD0053
                                              leftover (BD0053's heaters were TIM1 CH3/CH4) */
#define HIWDG       ((volatile IWDG_HandleHead *)0x2000089C)
#define HLPTIM      ((volatile LPTIM_HandleHead *)0x20000B8C)
#define HTIM_WS     ((volatile TIM_HandleHead *)0x20000BC8)    /* TIM1 CH2 + DMA LED-strip handle
                                              (WS2812-style), never initialised in this image */
#define HDMA_WS     ((volatile DMA_HandleHead *)0x20000C08)    /* its DMA1 channel 2 handle */
#define HADC_DMA_HANDLE  FW_U32(0x200008F8 + 0x30)             /* hadc.DMA_Handle */

/* ---- stock RAM used here, with the widths the stock code uses ------------------------------ */
#define g_sleep_e0      FW_U32(0x200000E0)   /* write-only: zeroed after every wake */
#define g_sleep_flags   FW_U32(0x200000E4)   /* bit4 IN_STOP, bit3 cleared after wake */
#define g_state_e8      FW_U32(0x200000E8)   /* bit2: tick counts g_ms_e8b2; bit3 cleared at boot */
#define g_state_ec      FW_U32(0x200000EC)   /* bit3 set, bit0 cleared at boot */
#define g_state_f0      FW_U32(0x200000F0)   /* bit3 set at boot; set -> PA0/PF1 re-driven after wake */
#define g_mode          FW_U8(0x200000F4)    /* main dispatch: 0 / 1 / 2 (2 at boot) */
#define g_f6            FW_U8(0x200000F6)    /* = 2 at boot */
#define g_idle_ms       FW_U32(0x200000F8)   /* ms since PA5 was last high (13000 at boot) */
#define g_0108          FW_U32(0x20000108)   /* zeroed at boot */
#define g_puff_ms       FW_U32(0x2000010C)   /* PA5-high duration, ms, saturates at 65000 */
#define g_ms_e8b2       FW_U16(0x20000110)   /* ms counted while g_state_e8 bit2 */
#define g_puff_total    FW_U32(0x20000114)   /* cfg_load() result: cumulative value from config page */
#define g_boot_i        FW_U16(0x20000118)   /* boot battery-sample loop counter */
#define g_011a          FW_U16(0x2000011A)   /* zeroed at boot */
#define g_batt_pct_max  FW_U16(0x2000011E)   /* highest battery % seen in the 10 boot samples */
#define g_batt_pct_now  FW_U16(0x20000120)   /* battery % of the last boot sample */
#define g_0128          FW_U32(0x20000128)   /* = 7000 at boot */
#define g_0130          FW_U32(0x20000130)   /* = 36000 at boot */
#define g_vdd_mv        FW_U32(0x20000138)   /* supply mV (8-sample average; word store) */
#define g_vdd_idx       FW_U8(0x2000013C)    /* index into g_vdd_hist */
#define g_tick20_div    FW_U8(0x20000146)    /* TIM16 ticks, wraps at 20 */
#define g_016a          FW_U8(0x2000016A)    /* != 4 -> 20 ms task runs in mode 0 */
#define g_017d          FW_U8(0x2000017D)    /* = 1 at boot */
#define g_reset_cause   FW_U32(0x20000180)   /* RCC_CSR[31:24] at the last board_init */
#define g_sleep_1ac     FW_U32(0x200001AC)   /* write-only: zeroed after every wake */
#define g_021a          FW_U8(0x2000021A)    /* PLS916H driver byte, zeroed at boot */
#define g_vdd_hist      ((volatile uint32_t *)0x20000868)   /* [8] raw vdd_mv() samples */

/* ---- g_flags (0x200000CC) bits, set by the TIM16 callback ---------------------------------- */
#define FL_TICK_1MS     0x01u
#define FL_VDD_SAMPLE   0x20u   /* every tick: app_main takes a vdd_mv() sample */
#define FL_TICK_20MS    0x40u   /* every 20 ticks: IWDG refresh + mode-0 housekeeping */
/* g_sleep_flags bits */
#define SLP_WAKE_DONE   0x08u
#define SLP_IN_STOP     0x10u

/* ---- HAL functions without a fw.h name (stay in asm) --------------------------------------- */
HAL_StatusTypeDef fn_08004634(void *htim);   /* HAL_TIM_Base_Init */
HAL_StatusTypeDef fn_080045e4(void *htim);   /* HAL_TIM_Base_DeInit */
HAL_StatusTypeDef fn_08004990(void *htim);   /* HAL_TIM_PWM_DeInit */
HAL_StatusTypeDef fn_080049e0(void *htim);   /* HAL_TIM_PWM_Init */
HAL_StatusTypeDef fn_08004b44(void *htim, uint32_t channel);   /* HAL_TIM_PWM_Stop_DMA */
void fn_08002f64(void *hdma, uint32_t req);  /* HAL_DMA_ChannelMap (SYSCFG_CFGR3) */
void HAL_RTC_IRQHandler_(void *h);
void HAL_LPTIM_IRQHandler(void *h);

/* ---- external application functions (other modules) --------------------------------------- */
uint32_t cfg_load(void);                     /* cumulative value from the 0x0800F000 record, 0 if invalid */
uint32_t vdd_mv(void);                       /* supply mV from the VREFINT samples */
uint8_t  fn_08000878(uint16_t mv);           /* battery % (0..100, steps of 5) from the mV ladder */
void     fn_080008a0(uint8_t arg);           /* 20 ms mode-0 housekeeping (called with 1) */
void     fn_08000874(void);                  /* empty stub in board_init */
void     fn_080068b8(void);                  /* TIM3 PWM init (heaters PB0/PB1) */
void     fn_08000244(void);                  /* ADC + DMA init */
void     fn_08001a10(void);                  /* per-ms task after a vdd sample (-> fn_08005698) */
void     fn_08001cdc(void);                  /* sleep: PA0, PF1 -> inputs, no pull */
void     fn_08001134(void);                  /* wake: PA0, PF1 -> outputs driven high */
void     fn_08005ed0(void);                  /* mode 0 handler (calls fn_0800660c to sleep) */
void     fn_080050f0(void);                  /* mode 1 handler */
void     fn_08001d6c(void);                  /* mode 2 handler (boot mode) */
void     pls_init(void);
void     pls_fill(uint8_t value);
void     heater_a_set_pct(int pct);
void     heater_b_set_pct(int pct);

/* ---- this module --------------------------------------------------------------------------- */
int  main(void);
void fn_08006e20(void) __attribute__((noreturn));   /* app_main */
void board_init(void);
void fn_08005904(void);                     /* gpio_init */
void fn_0800660c(void);                     /* enter_sleep */
void fn_0800243c(void);                     /* sleep_park_pins */
void fn_08004da0(void);                     /* sleep_wake_pins */
void SystemClock_Config(void);
void SystemClock_Config_sleep(void);
void tim16_init(void);
void fn_08004c50(void *htim);               /* HAL_TIM_PeriodElapsedCallback */
void iwdg_init(void);
void lptim_init(void);
void reset_cause_capture(void);
void swd_pins_on(void);
void swd_pins_off(void);
void delay_loop(uint32_t n);
void delay_unit(void);
void fn_08004670(void *htim);               /* HAL_TIM_Base_MspInit */
void fn_08006d58(void *htim);               /* ws_tim_dma_msp_init */
void fn_08004a1c(void *htim);               /* HAL_TIM_PWM_PulseFinishedCallback */
void SysTick_Handler(void);
void TIM16_IRQHandler(void);
void EXTI0_1_IRQHandler(void);
void EXTI2_3_IRQHandler(void);
void EXTI4_15_IRQHandler(void);
void DMA1_Channel1_IRQHandler(void);
void DMA1_Channel2_3_IRQHandler(void);
void ADC_COMP_IRQHandler(void);
void LPTIM1_IRQHandler(void);
void RTC_IRQHandler(void);
