/*
 * mainloop.h -- XD0022 module "core_b" (src/mainloop.c): app_main superloop, boot sequence,
 * clocks, the 2 kHz TIM16 tick, STOP-mode sleep / wake, SWD pin handling, the mutual software
 * watchdogs, draw-sensor debounce helpers, coil and battery checks, small sort/average helpers.
 * Notes: tools/notes_core_b.md.
 *
 * Include after fw.h with FW_NO_APP_PROTOS defined. Holds the precise prototypes of this
 * module's functions AND of every non-HAL function it calls (marked "external").
 */
#pragma once
#include <stdint.h>

/* ---- HAL structures (Puya PY32F0 HAL layouts; same as the bd0085 decomp) ----------------- */
#ifndef XD_HAL_RCC_TYPES
#define XD_HAL_RCC_TYPES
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
#endif

typedef struct {                    /* TIM_HandleTypeDef, first part */
    TIM_TypeDef *Instance;          /* 0x00 */
    uint32_t Prescaler;             /* 0x04 */
    uint32_t CounterMode;           /* 0x08 */
    uint32_t Period;                /* 0x0C */
    uint32_t ClockDivision;         /* 0x10 */
    uint32_t RepetitionCounter;     /* 0x14 */
    uint32_t AutoReloadPreload;     /* 0x18 */
} XdTimHandleHead;
#define HTIM16_H   ((volatile XdTimHandleHead *)0x20000410)

/* ---- RAM: typed / named views of stock variables used here --------------------------------
 * (proposed names in tools/proposed_core_b.txt; the ram_XXXX macros of fw_ram.h are used where
 * the width there is right). */
#define g_delay_ms        FW_U32(0x20000148)  /* ms countdown for delay_ms, -1 per 1 kHz tick  */
#define g_flags_d8        ram_00d8            /* bit1 ?, bit3 fault latch, bit4 fire request, bit5 firing, bit7 (set by fn_0800ad90) */
#define g_flags_d9        ram_00d9            /* bit1 sw-watchdogs armed, bit2 100 Hz tick, bit4 wake-by-draw, bit5 repeated-PA? flag, bit6 */
#define g_flags_da        ram_00da            /* bit0 PA? debounced level, bit1 */
#define g_flags_db        ram_00db            /* bit0 asleep, bit3 250 Hz tick, bit4 500 Hz tick, bit5 awake, bit7 boot done */
#define g_flags_dd        ram_00dd            /* bit0 usage limit reached, bit3 charger / external power (blocks sleep) */
#define g_ui_state        ram_00d6            /* UI state, dispatched by fn_08008868 via 0x0800B17C */
#define g_stop_loop       ram_00d4            /* 1 while in the STOP/LPTIM loop; cleared by the wake EXTI */
#define g_idle_10ms       ram_0200            /* idle time in 10 ms units; > 700 -> sleep */
#define g_fire_10ms       ram_01fa            /* firing time in 10 ms units; > 1000 -> cutoff */
#define g_usage_total     ram_021c            /* accumulated usage (persisted in 0x0800FF04) */
#define g_wdog_main_10ms  ram_0130            /* main loop clears, TIM16 counts: > 500 -> reset */
#define g_wdog_tick_loops ram_0134            /* TIM16 clears, main loop counts: > 30000 -> reset */
#define g_bl_state        ram_01c0            /* backlight fade state machine 0..6 */
#define g_batt_v          ram_0214            /* battery voltage, float bits */
#define g_batt_bars       ram_01f8            /* battery level 0..5 (byte at 0x200001F8) */
#define g_coil_a          ram_0234            /* coil A resistance, float bits */
#define g_coil_b          ram_0238            /* coil B resistance, float bits */
#define g_cfg_copy        FW_PTR(volatile uint32_t, 0x20000CB0)   /* 4-word copy of 0x0800FF00 */
#define CFG_RECORD        ((const volatile uint32_t *)0x0800FF00)
#define CFG_MAGIC         0xBBAA55BBu
#define NOR_HDR_BUF       ((uint8_t *)0x200001D4) /* 12 bytes read from NOR address 0 */

extern const uint8_t L_0800b174[];   /* "XD0022V1": expected asset-flash header */

/* ---- this module ---------------------------------------------------------------------------- */
void draw_hold_count_(void);
void draw_release_(void);
void fn_08007430(void);
void fn_08007604(void);
void fn_08007620(void);
void PVD_IRQHandler(void);
void fn_08007708(void);
void status_led_init_(void);
void fn_08007818(void);
void fn_08007830(uint32_t sysclk_hz, uint32_t unused);
void fn_08007acc(void);
void fn_08007b0c(void);
void fn_08007b3c(void);
void fn_08007c60(uint32_t dst, uint32_t nor_addr, uint32_t len);
void fn_08007fde(void);
void swd_pins_on(void);
void fn_0800821c(uint32_t v);
void fn_08008228(void);
void fn_08008288(void);
void fn_08008694(void);
void SystemClock_Config_sleep(void);
void SysTick_Handler(void);
void fn_080088a4(void);
void fn_08008958(void);
void TIM16_IRQHandler(void);
void fn_08008d44(void);
void fn_08008d6c(void);
void fn_08008d7c(void);
void fn_08009008(void);
void fn_08009038(void);
void fn_08009128(void);
void fn_08009174(void);
void fn_080091ac(void);
uint16_t fn_080092e8(uint16_t *a, int n);
void fn_08009528(void);
uint32_t fn_08009758(uint32_t *a, int n);
void fn_08009874(void);
void fn_080098e8(uint32_t on);
void fn_08009a04(void);
void fn_08009a30(void);
void fn_08009c20(uint32_t ms);
void fn_08009c34(uint32_t n);
void fn_08009c68(void);
void fn_08009e44(void);
uint64_t fn_08009ee0(uint64_t *a, int k, int n);
uint16_t fn_08009fb0(uint32_t v_target);
void fn_0800a02c(void);
void fn_0800a334(void);
void fn_0800a410(void);
void fn_0800a518(void);
void fn_0800a6e0(void);
void fn_0800a758(void);
void fn_0800ab2c(void);
void spi2_init_(void);
void fn_0800ad84(uint32_t v);
void fn_0800ad90(uint32_t on);
void fn_0800adac(void);
void fn_0800af74(void);
void fn_0800af88(uint32_t on);
void fn_0800afa4(void);
void fn_0800afcc(void);

/* ---- HAL / CMSIS left in asm (named here, see proposed_core_b.txt) ------------------------- */
void fn_0800727c(void);                    /* NVIC_SystemReset copy (AIRCR = 0x05FA0004), no return */
void fn_080072b0(void);                    /* NVIC_SystemReset copy */
void NVIC_SystemReset(void);
void delay_loop(uint32_t n);
void iwdg_init(void);
void lptim_init(void);
void gpio_clr(GPIO_TypeDef *port, uint32_t mask);
void gpio_set(GPIO_TypeDef *port, uint32_t mask);
void exti_sleep_config(void);
HAL_StatusTypeDef HAL_TIM_Base_Init(void *htim);   /* HAL_TIM_Base_Init */
HAL_StatusTypeDef HAL_TIM_Base_DeInit(void *htim);   /* HAL_TIM_Base_DeInit */
HAL_StatusTypeDef HAL_TIM_PWM_DeInit(void *htim);   /* HAL_TIM_PWM_DeInit */
HAL_StatusTypeDef HAL_SPI_DeInit(void *hspi);
void fn_0800482c(void);                      /* HAL_PWR_PVD_IRQHandler */
uint64_t __rt_uidivmod(uint32_t num, uint32_t den);   /* r0 = quotient, r1 = remainder */

/* ARMCC fplib (asm, pure): doubles/floats passed as raw bits */
uint64_t fn_08000708(uint32_t f);              /* f2d (denormals -> 0) */
uint32_t fn_08000780(uint64_t d);              /* d2f */
uint32_t fn_08000242(uint32_t a, uint32_t b);  /* fmul */
uint32_t fn_080002bc(uint32_t a, uint32_t b);  /* fdiv a / b */
uint64_t fn_080004a0(uint64_t a, uint64_t b);  /* dmul */
uint32_t fn_080006a4(uint32_t f);              /* f2uiz */
uint64_t fn_08000338(uint64_t a, uint64_t b);  /* dadd */
uint64_t fn_08000660(int32_t i);               /* i2d */
uint64_t fn_08000570(uint64_t a, uint64_t b);  /* ddiv a / b */
/* fn_08000730 / fn_08000758 / fn_080007b8 (cdcmple / cdrcmple / cfcmple) return their result
 * in the APSR flags: reproduced in C in mainloop.c (fp_dkey / fp_fkey). */

/* ---- external (other modules) ----------------------------------------------------------------- */
void fn_08000e58(void);
void fn_08000f0c(void);
void fn_08000f74(void);
void fn_08000fd4(void);
void fn_08001330(int step, void (*set)(uint32_t));
void fn_08001378(int step, void (*set)(uint32_t));
int  fn_080013c0(const void *a, const void *b, uint32_t n);   /* memcmp-like, 0 = equal */
void fn_08001480(void);
void fn_0800148c(void);
void fn_08001498(void);
void fn_080014a4(void);
void fn_080014b0(void);
void fn_0800154c(void);
void fn_08001580(void);
void fn_080015f8(void);
void fn_08001620(void);
int  fn_0800167c(void);
void fn_080016ac(void);
void fn_08001be0(void);
void fn_08001c14(int n);
void fn_08002074(uint32_t level);
void fn_080024f0(void);
void fn_0800270c(void);
void fn_08002760(void);
void fn_080027bc(void);
void fn_080027f8(void);
void fn_08002fbc(void);
void fn_08003218(void);
void fn_08003258(void);
int  fn_0800343c(void);
uint32_t fn_08003450(void);
void fn_0800347c(void);
void fn_0800633c(void);
void fn_0800635c(void);
void fn_0800638c(void);
uint32_t fn_08006400(void);                    /* battery voltage, float bits */
void fn_080065dc(void);
void fn_08006888(void);
void fn_08006914(void);
void fn_08006ae4(void);
uint32_t fn_08006b90(void);                    /* coil A resistance, float bits */
uint32_t fn_08006dac(void);                    /* coil B resistance, float bits */
void fn_080075a8(void);
void fn_080079dc(void);
void fn_08007b8c(void);
void fn_08008230(uint32_t duty);               /* backlight PWM (TIM14) */
void fn_08008868(void);
void fn_080088d4(void);
void fn_08008b50(void);
void fn_08008be8(void);
void fn_08009904(void);
void fn_0800a354(void);
void fn_0800aaac(void);
void fn_0800aacc(uint32_t n);
void fn_0800ad18(uint32_t dst, uint32_t nor_addr, uint32_t len16);
