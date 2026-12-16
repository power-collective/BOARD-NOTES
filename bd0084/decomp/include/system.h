/*
 * system.h -- reset entry, app_main superloop, clocks, board bring-up, watchdog, LPTIM wake timer,
 * STOP-mode sleep/wake, interrupt handlers (src/system.c), plus the precise prototypes of the
 * HAL / other-module functions system.c calls.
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

typedef struct {                    /* hiwdg 0x200008C0 */
    IWDG_TypeDef *Instance;
    uint32_t Prescaler;
    uint32_t Reload;
} IWDG_HandleHead;

typedef struct {                    /* hlptim 0x20000BB0 (first part) */
    LPTIM_TypeDef *Instance;
    uint32_t Prescaler;
    uint32_t UpdateMode;
} LPTIM_HandleHead;

typedef struct {                    /* TIM_HandleTypeDef (Puya HAL, 0x40 bytes) */
    TIM_TypeDef *Instance;          /* 0x00 */
    uint32_t Prescaler;             /* 0x04 */
    uint32_t CounterMode;           /* 0x08 */
    uint32_t Period;                /* 0x0C */
    uint32_t ClockDivision;         /* 0x10 */
    uint32_t RepetitionCounter;     /* 0x14 */
    uint32_t AutoReloadPreload;     /* 0x18 */
} TIM_HandleHead;

/* ---- handles (stock .bss) ------------------------------------------------------------------ */
#define HTIM16      ((volatile TIM_HandleHead *)0x20000788)    /* TIM16: 1 ms application tick */
#define HTIM_UNUSED ((void *)0x200007C8)   /* TIM handle that is NEVER initialised (Instance stays 0):
                                              the sleep path stops "PWM CH3/CH4" on it -- BD0053
                                              leftover; the real TIM1 handle is htim1 0x20000C38 */
#define HIWDG       ((volatile IWDG_HandleHead *)0x200008C0)
#define HLPTIM      ((volatile LPTIM_HandleHead *)0x20000BB0)
#define HADC_DMA_HANDLE  FW_U32(0x2000091C + 0x30)             /* hadc.DMA_Handle */

/* ---- stock RAM used here, with the widths the stock code uses ------------------------------ */
#define g_sleep_e0      FW_U32(0x200000E0)   /* write-only: zeroed after every wake */
#define g_sleep_flags   FW_U32(0x200000E4)   /* bit4 IN_STOP, bit3 cleared after wake */
#define g_state_e8      FW_U32(0x200000E8)   /* bit3 cleared at boot */
#define g_state_ec      FW_U32(0x200000EC)   /* bit3 set, bit0 cleared at boot */
#define g_state_f0      FW_U32(0x200000F0)   /* bit3 set at boot; set -> PA0/PF1 re-driven after wake */
#define g_mode          FW_U8(0x200000F4)    /* main dispatch: 0 / 1 / 2 (2 at boot) */
#define g_f6            FW_U8(0x200000F6)    /* = 0 at boot (BD0085: 2) */
#define g_idle_ms       FW_U32(0x200000F8)   /* ms since PA5 was last high (13000 at boot) */
#define g_0108          FW_U32(0x20000108)   /* zeroed at boot */
#define g_puff_total    FW_U32(0x20000114)   /* cfg_load() result: cumulative value from config page */
#define g_boot_i        FW_U16(0x20000118)   /* boot battery-sample loop counter */
#define g_011a          FW_U16(0x2000011A)   /* zeroed at boot */
#define g_batt_pct_max  FW_U16(0x2000011E)   /* highest battery % seen in the 10 boot samples */
#define g_batt_pct_now  FW_U16(0x20000120)   /* battery % of the last boot sample */
#define g_0128          FW_U32(0x20000128)   /* = 7000 at boot */
#define g_0130          FW_U32(0x20000130)   /* = 36000 at boot */
#define g_vdd_mv        FW_U32(0x20000138)   /* supply mV (8-sample average; word store) */
#define g_vdd_idx       FW_U8(0x2000013C)    /* index into g_vdd_hist */
#define g_0164          FW_U8(0x20000164)    /* != 4 -> 20 ms task runs in mode 0 (BD0085 0x16A) */
#define g_017d          FW_U8(0x2000017D)    /* = 1 at boot */
#define g_reset_cause   FW_U32(0x20000180)   /* RCC_CSR[31:24] at the last board_init */
#define g_sleep_1b0     FW_U32(0x200001B0)   /* write-only: zeroed after every wake */
#define g_pls_021e      FW_U8(0x2000021E)    /* PLS916H driver byte, zeroed at boot (BD0085 0x21A) */
#define g_disp_mask_a   FW_U16(0x20000774)   /* GPIOA pins of the 5-line display bus (PA15) */
#define g_disp_mask_b   FW_U16(0x20000776)   /* GPIOB pins of the display bus (PB3..PB6) */
#define g_vdd_hist      ((volatile uint32_t *)0x2000088C)   /* [8] raw vdd_mv() samples */

/* display-bus pin table in flash (0x080080D0, 5 x {port, pin}) */
typedef struct { GPIO_TypeDef *port; uint16_t pin; uint16_t pad; } pin_ref_t;
extern const pin_ref_t L_080080d0[5];
#define DISP_PINS       L_080080d0
#define DISP_PIN_COUNT  5u

/* ---- g_flags (0x200000CC) bits, set by the TIM16 callback fn_08004ccc ----------------------- */
#define FL_TICK_1MS     0x01u
#define FL_VDD_SAMPLE   0x20u   /* every tick: app_main takes a vdd_mv() sample */
#define FL_TICK_20MS    0x40u   /* every 20 ticks: IWDG refresh + mode-0 housekeeping */
/* g_sleep_flags bits */
#define SLP_WAKE_DONE   0x08u
#define SLP_IN_STOP     0x10u

/* ---- HAL functions without a fw.h name (stay in asm) --------------------------------------- */
HAL_StatusTypeDef fn_080047f0(void *htim);   /* HAL_TIM_Base_Init */
HAL_StatusTypeDef fn_080047a0(void *htim);   /* HAL_TIM_Base_DeInit */
HAL_StatusTypeDef fn_08004b34(void *htim);   /* HAL_TIM_PWM_DeInit (same code as Base_DeInit) */
void HAL_RTC_IRQHandler_(void *h);

/* ---- external application functions (other modules) --------------------------------------- */
uint32_t cfg_load(void);                     /* cumulative value from the 0x0800F000 record, 0 if invalid */
uint32_t vdd_mv(void);                       /* supply mV from the VREFINT samples */
uint8_t  fn_08000abc(int mv);                /* battery % (0..100, steps of 5) from the mV ladder */
void     fn_08000ae4(uint8_t arg);           /* 20 ms mode-0 housekeeping (called with 1) */
void     fn_08000ab8(void);                  /* empty stub in board_init */
void     fn_08006988(void);                  /* TIM1 10 kHz time base init (display/UI module) */
void     fn_08007590(void);                  /* TIM3 PWM init (heaters PB0/PB1) */
void     fn_0800046c(void);                  /* ADC + DMA init */
void     fn_08006244(void);                  /* per-ms task after a vdd sample */
void     fn_08002030(void);                  /* sleep: PA0, PF1 -> inputs, no pull */
void     fn_0800115c(void);                  /* wake: PA0, PF1 -> outputs driven high */
void     fn_0800651c(void);                  /* display bus pins (g_disp_mask_a/b) -> inputs, ODR 0 */
void     fn_080054f4(uint8_t a, uint8_t b, uint8_t c);   /* RGB LED 1 (PA4/PA3/PA1) duties 0..100 */
void     fn_08006120(uint8_t a, uint8_t b, uint8_t c);   /* RGB LED 2 (PA10/PA9/PA8) off (args ignored) */
void     fn_08006a00(void);                  /* mode 0 handler (calls fn_08007148 to sleep) */
void     fn_08005510(void);                  /* mode 1 handler */
void     fn_080020c0(void);                  /* mode 2 handler (boot mode) */
void     pls_init(void);
void     pls_fill(uint8_t value);
void     heater_a_set_pct(int pct);
void     heater_b_set_pct(int pct);

/* ---- this module --------------------------------------------------------------------------- */
int  main(void);
void fn_08007a98(void) __attribute__((noreturn));   /* app_main */
void fn_08007104(void);                     /* board_init */
void fn_08005c50(void);                     /* gpio_init */
void fn_0800688c(void);                     /* rgb_led_pins_init */
void fn_08006574(void);                     /* disp_pins_init */
void fn_08007148(void);                     /* enter_sleep */
void fn_08002730(void);                     /* sleep_park_pins */
void fn_08004e2c(void);                     /* sleep_wake_pins */
void fn_080068d0(void);                     /* sleep_rgb_led_pins_off */
void fn_080067fc(void);                     /* sleep_disp_pins_pulldown */
void SystemClock_Config(void);
void SystemClock_Config_sleep(void);
void tim16_init(void);
void iwdg_init(void);
void lptim_init(void);
void reset_cause_capture(void);
void swd_pins_on(void);
void swd_pins_off(void);
void delay_loop(uint32_t n);
void delay_unit(void);
void SysTick_Handler(void);
void TIM16_IRQHandler(void);
void EXTI0_1_IRQHandler(void);
void EXTI2_3_IRQHandler(void);
void EXTI4_15_IRQHandler(void);
void DMA1_Channel1_IRQHandler(void);
void ADC_COMP_IRQHandler(void);
void LPTIM1_IRQHandler(void);
void RTC_IRQHandler(void);
