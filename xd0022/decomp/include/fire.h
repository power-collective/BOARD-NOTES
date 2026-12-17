/*
 * fire.h -- XD0022 power side: ADC set-up and channel accessors, TIM1 heater PWM (PA8 = coil A,
 * PA9 = coil B), TIM3 status LEDs, constant-RMS duty computation, heater regulation tick.
 * See tools/notes_modes.md for the numbers (setpoints, thresholds, formulas).
 *
 * Shared with src/ui.c (include/ui.h includes this file): the typed views of the stock RAM
 * variables used by both halves of the `modes` module.
 */
#pragma once
#include <stdint.h>

/* ---- peripherals ------------------------------------------------------------------------- */
#define GPIOA_PORT          ((GPIO_TypeDef *)0x50000000)
#define PIN_DRAW            0x0004u           /* PA2: draw sensor, high while drawing */
#define TIM1_BASE_          ((TIM_TypeDef *)0x40012C00)   /* heater PWM, CH1 PA8 / CH2 PA9 */
#define TIM3_BASE_          ((TIM_TypeDef *)0x40000400)   /* status LEDs, CH2 PA5 / CH3 PF3 */
#define TIM1_ARR_FULL       1000u             /* duty scale: CCR 0..1000 (ARR 999) */
#define LED_FULL_ON         0x0FA1u           /* 4001 > TIM3 ARR 3999: LED CCR = always on */

/* ---- ADC: DMA scan order (CHSELR 0x1219) and the copy the DMA ISR keeps ------------------ */
#define g_adc_raw           ((volatile uint16_t *)0x200002D0)  /* [0] PA0 switch, [1] PA3 coil A sense,
                                                            [2] PA4 coil B sense, [3] PB1 battery/2,
                                                            [4] VREFINT */
#define ADC_SW              0
#define ADC_COIL_A          1
#define ADC_COIL_B          2
#define ADC_BATT            3
#define ADC_VREF            4

/* ---- the 0x200001F8 "power" record ------------------------------------------------------- */
#define g_batt_level        FW_U8(0x200001F8)     /* 0..5 battery bars (fn_080091ac)           */
#define g_fire_t10          FW_U16(0x200001FA)    /* current puff time, 10 ms units           */
#define g_last_fire_t10     FW_U16(0x200001FC)    /* length of the last puff, 10 ms units     */
#define g_fire_t10_shown    FW_U16(0x200001FE)    /* puff time as last drawn; 0 = heater off  */
#define g_idle_t10          FW_U16(0x20000200)    /* 10 ms idle counter (sleep timer)          */
#define g_vdd_k             FW_U32(0x20000204)    /* 120000 / VREFINT raw                     */
#define g_batt_e5           FW_U32(0x20000208)    /* battery in 10 uV: 2 * PB1 * g_vdd_k      */
#define g_coil_a_e5         FW_U32(0x2000020C)    /* coil A sense node in 10 uV: 2 * PA3 * k   */
#define g_coil_b_e5         FW_U32(0x20000210)    /* coil B sense node in 10 uV: 2 * PA4 * k   */
#define g_batt_v            (*(volatile float *)0x20000214)  /* filtered battery volts         */
#define g_sw_prev           FW_U8(0x20000218)     /* last switch position: 0 low, 1 high, 2 mid */
#define g_led_ccr           FW_U16(0x2000021A)    /* TIM3 CCR2/CCR3 mirror                     */
#define g_usage_t10         FW_U32(0x2000021C)    /* total puff time, 10 ms, dual mode x1.67   */

/* ---- the 0x20000228 "heater" record ------------------------------------------------------ */
#define g_dual              FW_U8(0x20000228)     /* 1 = switch low: both coils; 0 = high: one  */
#define g_coil_sel          FW_U8(0x20000229)     /* single mode: 0 = coil A (PA8), 1 = coil B  */
#define g_boost             FW_U8(0x2000022A)     /* 1 = battery > 3.70 V and coil not worn     */
#define g_duty_a            FW_U16(0x2000022C)    /* TIM1 CCR1 (PA8) duty, 0..1000              */
#define g_duty_b            FW_U16(0x2000022E)    /* TIM1 CCR2 (PA9) duty, 0..1000              */
#define g_single_t10        FW_U16(0x20000230)    /* single-mode puff time since last coil swap */

/* ---- flag bytes -------------------------------------------------------------------------- */
#define g_flags_d8          FW_U8(0x200000D8)
#define   D8_UI_TICK          0x80u   /* 1 ms tick from TIM16, consumed by the UI dispatcher   */
#define   D8_ENTER            0x40u   /* set on entering a UI state (fn_0800aaac)              */
#define   D8_FIRING           0x20u   /* heater running                                        */
#define   D8_DRAW             0x10u   /* draw latched (PA2 debounced high)                     */
#define   D8_LOCKOUT          0x02u   /* draw ignored: PA2 high > 20 s or puff-rate limit      */
#define g_flags_d9          FW_U8(0x200000D9)
#define   D9_DRAW_ARMED       0x10u   /* this draw already tried to fire                       */
#define g_flags_da          FW_U8(0x200000DA)
#define   DA_NO_LED           0x40u   /* LED/backlight wake suppressed                         */
#define   DA_FULL             0x20u   /* charge-full shown                                     */
#define   DA_LED_BUSY         0x04u   /* a LED effect is running                               */
#define   DA_NO_REDRAW        0x02u
#define g_flags_db          FW_U8(0x200000DB)
#define   DB_OFF              0x20u   /* switch in the middle (off) position                   */
#define   DB_BLINK            0x02u   /* low-battery blink phase                               */
#define g_flags_dc          FW_U8(0x200000DC)
#define   DC_REG_TICK         0x08u   /* 10 ms heater-regulation tick from TIM16               */
#define   DC_CHG_SHOWN        0x20u
#define g_flags_dd          FW_U8(0x200000DD)
#define   DD_CHARGING         0x08u   /* charger present                                       */
#define   DD_BACKLIGHT        0x04u   /* backlight / LEDs on                                   */
#define   DD_SCREEN           0x02u   /* screen content shown                                  */
#define   DD_WORN             0x01u   /* g_usage_t10 >= 226000: coil-wear setpoints            */

#define g_ui_state          FW_U8(0x200000D6)
#define g_state_ms          FW_U16(0x200000E0)    /* ms in this UI state (TIM16, fn_0800afcc)  */
#define g_anim_frame        FW_U8(0x20000151)     /* display animation frame; 13 = finished    */

/* ---- own functions (src/fire.c) ---------------------------------------------------------- */
void     fn_08000a24(void);                       /* MX_ADC_Init                               */
uint16_t fn_080026ec(void);                       /* PB1 battery raw                           */
uint16_t fn_08002748(void);                       /* PA3 coil A raw                            */
uint16_t fn_08002754(void);                       /* PA4 coil B raw                            */
void     fn_080015f8(void);                       /* both heaters off                          */
void     fn_08009000(TIM_TypeDef *tim, uint32_t v);  /* CCR1 = v                               */
void     fn_08009004(TIM_TypeDef *tim, uint32_t v);  /* CCR2 = v                               */
void     fn_08008258(uint16_t duty);              /* heater A (PA8) duty                       */
void     fn_08008274(uint16_t duty);              /* heater B (PA9) duty                       */
void     fn_08009bf4(void);                       /* heater A off                              */
void     fn_08009c10(void);                       /* heater B off                              */
uint16_t fn_080097d4(float target_v);             /* duty for target RMS V from PB1 raw        */
void     fn_08009904(void);                       /* puff start: initial duties                */
void     fn_08009364(void);                       /* 10 ms regulation tick                     */
void     fn_08006a5c(TIM_TypeDef *tim, uint32_t v);  /* CCR2 = CCR3 = v                       */
void     fn_08008230(uint16_t v);                 /* both status LEDs = v                      */
void     fn_080026f8(void);                       /* status LEDs off                           */
void     fn_08008b50(void);                       /* MX_TIM1_Init                              */
void     fn_08008be8(void);                       /* MX_TIM3_Init                              */
void     SPI2_IRQHandler(void);

/* ---- stays in asm: ARMCC runtime and Puya HAL (named in tools/proposed_modes.txt) --------
 * The C calls the stock ARMCC float helpers instead of libgcc's: bit-identical results (incl.
 * NaN / overflow corner cases) and ~5 KB less code. Comparisons are re-implemented in C
 * (armcc_fle / armcc_dlt in src/fire.c, src/ui.c) because the stock ones return flags. */
float    fn_08000242(float a, float b);           /* __aeabi_fmul                              */
float    fn_080002bc(float a, float b);           /* __aeabi_fdiv: a / b                       */
double   fn_080004a0(double a, double b);         /* __aeabi_dmul                              */
double   fn_08000688(uint32_t u);                 /* __aeabi_ui2d                              */
uint32_t fn_080006a4(float f);                    /* __aeabi_f2uiz: wraps, no saturation       */
uint32_t fn_080006cc(double d);                   /* __aeabi_d2uiz                             */
double   fn_08000708(float f);                    /* __aeabi_f2d (no NaN/denormal handling)    */
float    fn_08000780(double d);                   /* __aeabi_d2f                               */
HAL_StatusTypeDef HAL_TIM_PWM_Init(void *htim);        /* HAL_TIM_PWM_Init                          */
void     HAL_SPI_IRQHandler(void *hspi);            /* really HAL_SPI_IRQHandler                 */

/* ---- externals (other modules) ----------------------------------------------------------- */
void     delay_loop(uint32_t n);                  /* core_a: n * delay_unit                    */
void     fn_08007604(void);                       /* core_b: one-shot on heater stop           */
uint16_t fn_08009fb0(float target_v);             /* core_b: duty for target V, VREFINT-based  */
void     fn_080075a8(void);                       /* display: LED/backlight wake               */
