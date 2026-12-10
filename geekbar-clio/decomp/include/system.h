/*
 * system.h -- boot, main loop, clocks, STOP-mode sleep, TIM16/TIM17 ticks and the interrupt entry
 * stubs of the Geekbar Clio Platinum battery-pod firmware (src/system.c).
 *
 * Precise prototypes for the functions this module defines and for every non-HAL function it
 * calls (the integration step merges these into fw_app.h).
 */
#pragma once
#include <stdint.h>
#include "fw.h"

/* ---- HAL structures (Puya PY32F0 HAL layouts, as the stock code lays them out on the stack) -- */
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
} RCC_OscInitTypeDef;               /* 0x2C bytes */

typedef struct {
    uint32_t ClockType;
    uint32_t SYSCLKSource;
    uint32_t AHBCLKDivider;
    uint32_t APB1CLKDivider;
} RCC_ClkInitTypeDef;               /* 0x10 bytes */

typedef struct {
    uint32_t PeriphClockSelection;  /* 0x00 */
    uint32_t reserved[3];           /* 0x04..0x0C */
    uint32_t LptimClockSelection;   /* 0x10 */
    uint32_t reserved2;             /* 0x14 */
} RCC_PeriphCLKInitTypeDef;         /* 0x18 bytes */

typedef struct {                    /* head of TIM_HandleTypeDef: Instance + TIM_Base_InitTypeDef */
    TIM_TypeDef *Instance;          /* 0x00 */
    uint32_t Prescaler;             /* 0x04 */
    uint32_t CounterMode;           /* 0x08 */
    uint32_t Period;                /* 0x0C */
    uint32_t ClockDivision;         /* 0x10 */
    uint32_t RepetitionCounter;     /* 0x14 */
    uint32_t AutoReloadPreload;     /* 0x18 */
} TIM_HandleHead;

typedef struct {                    /* head of LPTIM_HandleTypeDef */
    LPTIM_TypeDef *Instance;        /* 0x00 */
    uint32_t Prescaler;             /* 0x04 */
    uint32_t UpdateMode;            /* 0x08 */
} LPTIM_HandleHead;

#define HTIM16   ((volatile TIM_HandleHead *)htim16)
#define HTIM17   ((volatile TIM_HandleHead *)htim17)
#define HLPTIM   ((volatile LPTIM_HandleHead *)hlptim)

/* HAL constants (values as in the Puya HAL) */
#define RCC_OSCILLATORTYPE_HSI   0x02u
#define RCC_OSCILLATORTYPE_LSI   0x08u
#define RCC_HSI_ON               0x100u
#define RCC_HSICALIBRATION_24MHZ 0x8000u     /* HSI frequency-select field = 24 MHz */
#define RCC_LSI_ON               1u
#define RCC_PLL_OFF              1u
#define RCC_PLL_ON               2u
#define RCC_PLLSOURCE_HSI        0u
#define RCC_CLOCKTYPE_ALL        7u          /* SYSCLK | HCLK | PCLK1 */
#define RCC_SYSCLKSOURCE_HSI     0u
#define RCC_SYSCLKSOURCE_PLL     2u
#define FLASH_LATENCY_1          1u
#define RCC_PERIPHCLK_LPTIM      0x200u
#define RCC_LPTIMCLKSOURCE_LSI   0x40000u    /* CCIPR.LPTIMSEL = LSI */
#define LPTIM_PRESCALER_DIV128   0xE00u
#define LPTIM_UPDATE_IMMEDIATE   0u
#define PWR_LOWPOWERREGULATOR_ON 0x4000u     /* PWR_CR1.LPR */
#define PWR_STOPENTRY_WFI        1u
#define GPIO_SPEED_LOW           0u
#define GPIO_SPEED_HIGH          2u
#define GPIO_SPEED_VERY_HIGH     3u
#define GPIO_AF0                 0u
#define HSI_TRIM_24MHZ  (*(const volatile uint16_t *)0x1FFF0F10)   /* factory HSI trim word (24 MHz) */

#define PIN(n)  (1u << (n))

/* ---- board values ------------------------------------------------------------------------ */
#define TIM16_PRESCALER      47u     /* 48 MHz / 48 = 1 MHz */
#define TIM16_PERIOD         3999u   /* 1 MHz / 4000 = 250 Hz (4 ms) */
#define TIM17_PRESCALER      23u     /* 48 MHz / 24 = 2 MHz */
#define TIM17_PERIOD         199u    /* 2 MHz / 200 = 10 kHz (100 us) */
#define TIM_IRQ_PRIO         1u
#define LPTIM_IRQ_PRIO       1u
#define EXTI_IRQ_PRIO        1u
#define LPTIM_WAKE_ARR       0x66u   /* 102 counts @ LSI/128 = 256 Hz -> ~0.4 s (IER armed, but SNGSTRT is set before ARR) */
#define WARM_MAGIC           0x55AA55AAu
#define WARM_TRAILER         0x12345678u
#define BATT_SAMPLE_MIN_MV   2400u   /* battery_read() samples at or below this are not kept */
#define BATT_SAMPLES         8u
#define POD_IDLE_LIMIT       60u     /* battery cycles (x ~32 ms) without a pod frame -> pod gone */
#define STARTUP_TICKS        50u     /* g_startup_ctr > 50 ticks (200 ms) -> SF_STARTUP_DONE */
#define BOOT_SETTLE_TICKS    200u    /* g_boot_ticks saturates at 200 (800 ms) */
#define BTN_LOW_MAX          65000u  /* g_btn_low_ticks saturates here */
#define DISP_TIMEOUT_INIT    7000u   /* g_display_timeout at boot */
#define DISP_TIMEOUT2_INIT   36000u  /* g_display_timeout2 at boot */
#define WAKE_TIMEOUT_CHG     500u    /* g_screen_ticks preset after a wake with PA11 low (charger) */
#define WAKE_TIMEOUT_NOCHG   30000u  /* ... with PA11 high */

/* ---- correctly typed views of stock RAM (fw_ram.h widths are first-access guesses) --------- */
#define g_batt_pct16        FW_U16(0x2000034C)   /* battery gauge %, 16-bit in app_main */
#define g_batt_mv16         FW_U16(0x2000036C)   /* g_batt_mv read/written 16-bit by the tick + app_main */
#define g_pod_pct16         FW_U16(0x20000352)   /* g_pod_pct, 16-bit store in app_main */
#define g_ui_state8         FW_U8(0x20000324)    /* g_ui_state, byte accesses everywhere */
#define g_pod_idle16        FW_U16(0x200000CA)   /* battery cycles since the last pod frame (u16 here, u8 g_rx_timeout in the UART ISR) */
#define g_batt_avg_mv       FW_U32(0x200002D0)   /* average of the 8 kept samples (ram_02d0 as u32) */
#define g_batt_idx          FW_U8(0x2000038B)    /* index into g_batt_samples (ram_038b) */
#define g_batt_samples      FW_PTR(volatile uint32_t, 0x20000A70)   /* 8 x mV kept samples */
#define g_batt_cycles       FW_U32(0x20000290)   /* number of 4 ms battery cycles since boot (ram_0290) */
#define g_rect_queue_ptr    FW_U32(0x2000042C)   /* g_rect_count really holds a pointer to the 16-byte queue header at 0x20000C04 */
#define g_startup_ctr       FW_U16(0x200001C6)   /* ticks since boot/wake while SF_STARTUP (ram_01c6) */
#define g_tick_flags        FW_U32(0x20000198)   /* ram_0198 */
#define g_tick_flags2       FW_U32(0x2000019C)   /* ram_019c */
#define g_tick_flags3       FW_U32(0x200001A8)   /* ram_01a8 */
#define g_sys_flags         FW_U32(0x200001B0)   /* ram_01b0 */
#define g_link_flags        FW_U32(0x200001B4)   /* ram_01b4 */
#define g_wdg_flags         FW_U32(0x200001AC)   /* ram_01ac */
#define g_mode_flags        FW_U32(0x200001D4)   /* ram_01d4 */
#define g_misc_flags        FW_U32(0x200001A0)   /* ram_01a0 */
#define g_tick_ctr16        FW_U16(0x20000342)   /* ram_0342 */
#define g_tick_seen         FW_U16(0x20000392)   /* ram_0392: = 1 every tick */
#define g_wake_ticks        FW_U32(0x20000224)   /* ram_0224 */
#define g_hold_ticks        FW_U32(0x20000284)   /* ram_0284: counts while ram_035c != 0 */
#define g_up_ticks          FW_U32(0x20001074)   /* ram_1074 */
#define g_nobatt_ticks      FW_U32(0x20000298)   /* ram_0298: counts while g_batt_mv16 == 0 */
#define g_ticks_a           FW_U32(0x20000288)   /* ram_0288 */
#define g_ticks_b           FW_U32(0x20000294)   /* ram_0294 */
#define g_screen_ticks      FW_U32(0x20000228)   /* ram_0228 */
#define g_wdg_div           FW_U8(0x20000390)    /* ram_0390 */
#define g_misc_ctr16        FW_U16(0x2000036A)   /* ram_036a */
#define g_btn_high_ticks    FW_U32(0x200002B0)   /* ram_02b0: PA0 high duration */
#define g_btn_low_ticks     FW_U32(0x200002AC)   /* ram_02ac: PA0 low duration, saturates at 65000 */
#define g_flag4_ticks       FW_U32(0x200002C8)   /* ram_02c8: counts while TF_BIT4 */
#define g_boot_ticks        FW_U16(0x200007A6)   /* ram_07a6: 0..200 */
#define g_intro_ticks       FW_U16(0x200007A2)   /* ram_07a2 */
#define g_intro_ticks2      FW_U16(0x200007A4)   /* ram_07a4 */
#define g_hold_src          FW_U8(0x2000035C)    /* ram_035c */
#define g_blk_07a0          FW_PTR(volatile uint8_t, 0x200007A0)   /* 0x14-byte block cleared at boot */
#define hspi2               FW_HANDLE(0x20001578)   /* SPI2 handle (h_spi2_or_dma_): .hdmatx +0x40, .hdmarx +0x44 */
#define hspi2_hdmatx        FW_U32(0x200015B8)
#define hspi2_hdmarx        FW_U32(0x200015BC)
#define hadc_dma_handle     FW_U32(0x20000B50)      /* hadc.DMA_Handle */
#define g_nvm_rec_ptr       FW_U32(0x200004E8)      /* g_nvm_slot: address of the latest NVM record */

/* g_tick_flags (0x20000198) */
#define TF_TICK        0x01u   /* set every 4 ms tick, consumed by app_main (battery sample) */
#define TF_TICK_B      0x02u   /* set every tick (consumer elsewhere) */
#define TF_BTN_WAKE    0x04u   /* set by EXTI0_1 (button wake), cleared by EXTI2_3 / EXTI4_15 */
#define TF_BIT4        0x10u   /* while set, g_flag4_ticks counts */
#define TF_TICK_C      0x40u   /* set every tick */
#define TF_TICK_D      0x80u   /* set every tick */
/* g_sys_flags (0x200001B0) */
#define SF_TICK        0x01u   /* set every tick */
#define SF_IN_STOP     0x02u   /* set before the STOP loop; cleared by any EXTI wake or by PA11 low */
#define SF_BIT2        0x04u   /* set by EXTI0_1; cleared after wake */
#define SF_STARTUP_DONE 0x10u  /* g_startup_ctr passed 50 ticks (or straight after a wake) */
#define SF_STARTUP     0x20u   /* startup timer running (boot, EXTI2_3 wake, after wake) */
#define SF_WOKE        0x80u   /* set by every EXTI wake handler */
/* g_mode_flags (0x200001D4) */
#define MF_INTRO       0x04u   /* boot/intro phase: app tasks held, g_intro_ticks counts */
/* g_wdg_flags (0x200001AC) */
#define WF_KICK        0x04u   /* tick asks app_main for an IWDG refresh */
/* g_link_flags (0x200001B4) */
#define LF_BIT3        0x08u
/* g_misc_flags (0x200001A0) */
#define MISC_BIT3      0x08u
/* g_flags (0x200001CC) */
#define FL_POD_PRESENT 0x02u

/* ---- this module ------------------------------------------------------------------------- */
int  main(void);
void app_main(void);
void clocks_init(void);
void SystemClock_Config(void);
void clock_to_hsi(void);
void gpio_init(void);
void enter_stop(void);
void gpio_lowpower_exti(void);
void fn_08006cd0(void);             /* swd_pins_on: PA13/PA14 back to AF0 */
void fn_08006d20(void);             /* swd_pins_off: PA14/PA13 floating inputs */
void lptim_init(void);
void tim16_init(void);
void tim17_init(void);
void delay_loop(uint32_t n);
void delay_inner(void);             /* 44 x nop loop; r0 is ignored by the stock code too */
void SysTick_Handler(void);
void TIM16_IRQHandler(void);
void TIM17_IRQHandler(void);
void TIM1_BRK_UP_TRG_COM_IRQHandler(void);
void EXTI0_1_IRQHandler(void);
void EXTI2_3_IRQHandler(void);
void EXTI4_15_IRQHandler(void);
void DMA1_Channel1_IRQHandler(void);
void DMA1_Channel2_3_IRQHandler(void);
void ADC_COMP_IRQHandler(void);
void LPTIM1_IRQHandler(void);
/* HAL_TIM_PeriodElapsedCallback(void *htim) is declared in fw.h */

/* ---- external (other modules / still asm) ------------------------------------------------ */
void     batt_sample_task(void);
void     button_task(void);
void     ui_housekeeping(void);
void     session_task(void);
void     pod_power_task(void);
void     pod_link_task(void);
void     ui_home(void);
void     ui_state1(void);
void     ui_state2(void);
void     ui_state4_boot(void);
void     ui_state7(void);
void     ui_battery_screen(void);
void     fn_08001bb4(void);
void     fn_080028c4(void);
void     nvm_find_latest(void);
void     nvm_load(const uint32_t *rec);
void     nvm_write(void);
uint32_t battery_read(void);
void     bl_on(void);
void     lcd_init(void);
void     adc_init(void);
void     uart2_init(void);
void     spi1_init(void);
void     spi2_init(void);
void     iwdg_init(void);
void     reset_cause_capture(void);  /* 0800291c */
void     uart_rearm_rx(void);
void     pod_power_off(void);
void     fn_08006584(void);
void     fn_08006c00(void *queue);   /* zero a 16-byte queue header, [3] = 60 */
