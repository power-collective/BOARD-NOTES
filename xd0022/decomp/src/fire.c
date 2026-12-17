/* REPLACES: fn_08000a24 fn_080026ec fn_08002748 fn_08002754 fn_080015f8 fn_08009000 fn_08009004 fn_08008258 fn_08008274 fn_08009bf4 fn_08009c10 fn_080097d4 fn_08009904 fn_08009364 fn_08006a5c fn_08008230 fn_080026f8 fn_08008b50 fn_08008be8 SPI2_IRQHandler */
/*
 * fire.c -- XD0022 power side: ADC bring-up and channel accessors, TIM1 heater PWM (PA8 = coil A,
 * PA9 = coil B, 2.09 kHz, duty 0..1000), TIM3 status-LED PWM, constant-RMS duty for a target
 * voltage, and the 10 ms heater regulation tick. See tools/notes_modes.md.
 *
 * Stays in asm (named only): the ARMCC soft-float / long helpers in this module's list
 * (fn_080004a0 dmul, fn_08000688 ui2d, fn_080006a4 f2uiz, fn_08000708 f2d, fn_08000758 cdcmple,
 * fn_08000780 d2f, fn_080007b8 fcmp, fn_080007cc llsl, fn_08000834 / fn_080008b6 rounding,
 * fn_080008d0 dnorm, fn_08009280 clz) and the Puya HAL (HAL_TIM_PWM_Init HAL_TIM_PWM_Init,
 * HAL_SPI_IRQHandler = HAL_SPI_IRQHandler).
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "fire.h"

/* exported: keep a real symbol (other modules and the tests call it by name) */
#define FW_KEEP __attribute__((used, noinline))

#define RCC_APBRSTR2   (*(volatile uint32_t *)0x40021030)
#define RCC_APBENR2    (*(volatile uint32_t *)0x40021040)
#define RCC_ADC_BIT    (1u << 20)
#define ADC_BASE_      0x40012400u
#define ADC_CCSR       (*(volatile uint32_t *)0x40012444)    /* calibration control / status */
#define CCSR_CALSEL    (1u << 12)
#define CCSR_CALSMP    (1u << 13)
#define CCSR_CALBSY    (1u << 30)                            /* checked as "calibration not done" */
#define CCSR_CALON     (1u << 31)

/* ADC handle (Puya HAL ADC_HandleTypeDef, Init fields) */
typedef struct {
    uint32_t Instance;
    uint32_t ClockPrescaler;      /* +04 */
    uint32_t Resolution;          /* +08 */
    uint32_t DataAlign;           /* +0C */
    uint32_t ScanConvMode;        /* +10 */
    uint32_t EOCSelection;        /* +14 */
    uint8_t  LowPowerAutoWait;    /* +18 */
    uint8_t  ContinuousConvMode;  /* +19 */
    uint8_t  DiscontinuousConvMode;
    uint8_t  _pad;
    uint32_t ExternalTrigConv;    /* +1C */
    uint32_t ExternalTrigConvEdge;/* +20 */
    uint8_t  DMAContinuousRequests; uint8_t _pad2[3];  /* +24 */
    uint32_t Overrun;             /* +28 */
    uint32_t SamplingTimeCommon;  /* +2C */
} adc_handle_t;

typedef struct { uint32_t Channel, Rank, SamplingTime; } adc_chconf_t;

/* TIM handle (Init part) and the global OC config structs MX_TIMx_Init fill */
typedef struct {
    uint32_t Instance;
    uint32_t Prescaler, CounterMode, Period, ClockDivision, RepetitionCounter, AutoReloadPreload;
} tim_handle_t;
typedef struct {
    uint32_t OCMode, Pulse, OCPolarity, OCNPolarity, OCFastMode, OCIdleState, OCNIdleState;
} tim_oc_t;

#define HADC      ((volatile adc_handle_t *)0x200002EC)
#define HTIM1     ((volatile tim_handle_t *)0x20000450)
#define HTIM3     ((volatile tim_handle_t *)0x200004AC)
#define OC_TIM1   ((volatile tim_oc_t *)0x20000490)
#define OC_TIM3   ((volatile tim_oc_t *)0x200004EC)
#define TIM_CH1   0u
#define TIM_CH2   4u
#define TIM_CH3   8u

/* ARMCC's float compare (fn_080007b8): sign-magnitude order of the bit patterns, NaNs sort as
 * large magnitudes. True when a <= b for ordinary numbers. */
static int armcc_fle(float a, float b)
{
    union { float f; uint32_t u; } x = { a }, y = { b };
    if ((int32_t)x.u >= 0)
        x.u = 0x80000000u - x.u;
    if ((int32_t)y.u >= 0)
        y.u = 0x80000000u - y.u;
    return x.u >= y.u;
}

/* constant-RMS targets (volts across the coil) */
#define V_HI      3.45f
#define V_MID     3.25f
#define V_LO      3.0f
#define SENSE_MIN 200000u            /* 2.00 V on the coil sense node (10 uV units)            */
#define BATT_K    0.001465           /* PB1 raw -> battery volts, assuming VDD = 3.0 V, 2:1    */

/* ============================================================================================
 * ADC
 * ========================================================================================== */

/* reset the ADC, enable its clock, select the calibration sample time, calibrate. */
static void adc_reset_and_calibrate(void)
{
    volatile uint32_t tmp;

    RCC_APBRSTR2 |= RCC_ADC_BIT;
    RCC_APBRSTR2 &= ~RCC_ADC_BIT;
    RCC_APBENR2 |= RCC_ADC_BIT;
    tmp = RCC_APBENR2 & RCC_ADC_BIT;
    (void)tmp;
    HADC->Instance = ADC_BASE_;
    ADC_CCSR &= ~CCSR_CALSEL;
    ADC_CCSR |= CCSR_CALSMP;
    if (HAL_ADCEx_Calibration_Start(hadc) != HAL_OK)
        Error_Handler();
}

/* 08000A24: MX_ADC_Init. Calibrates (retrying up to 100 times while CCSR bit 30 or 31 reads
 * set), then: PCLK/? clock (0x30000000), 12 bit, right aligned, forward scan, EOS, continuous,
 * software trigger, DMA circular, sample time 6 (common), channels 0 (PA0 switch), 3 (PA3),
 * 4 (PA4), 9 (PB1), 12 (VREFINT); DMA into g_adc_buf (5 halfwords). */
FW_KEEP
void fn_08000a24(void)
{
    adc_chconf_t ch;
    uint8_t tries = 0;

    delay_loop(10);
    adc_reset_and_calibrate();
    while ((ADC_CCSR & CCSR_CALBSY) == CCSR_CALBSY || (ADC_CCSR & CCSR_CALON) == CCSR_CALON) {
        adc_reset_and_calibrate();
        if (++tries > 100)
            break;
    }

    HADC->Instance = ADC_BASE_;
    HADC->ClockPrescaler = 0x30000000u;
    HADC->Resolution = 0;
    HADC->DataAlign = 0;
    HADC->ScanConvMode = 1;
    HADC->EOCSelection = 8;
    HADC->LowPowerAutoWait = 0;
    HADC->ContinuousConvMode = 1;
    HADC->DiscontinuousConvMode = 0;
    HADC->ExternalTrigConv = 0x1C1;
    HADC->ExternalTrigConvEdge = 0;
    HADC->DMAContinuousRequests = 1;
    HADC->Overrun = 0;
    HADC->SamplingTimeCommon = 6;
    if (HAL_ADC_Init(hadc) != HAL_OK)
        Error_Handler();

    static const uint8_t chans[5] = { 0, 3, 4, 9, 12 };
    ch.Rank = 0x1000;                 /* ADC_RANK_CHANNEL_NUMBER */
    ch.SamplingTime = 0;              /* stock leaves it uninitialised; ignored (common time) */
    for (int i = 0; i < 5; i++) {
        ch.Channel = chans[i];
        if (HAL_ADC_ConfigChannel(hadc, &ch) != HAL_OK)
            Error_Handler();
    }
    if (HAL_ADC_Start_DMA(hadc, (uint32_t *)g_adc_buf, 5) != HAL_OK)
        Error_Handler();
}

/* 080026EC: PB1 battery raw (half the cell through the divider). */
FW_KEEP
uint16_t fn_080026ec(void)
{
    return g_adc_raw[ADC_BATT];
}

/* 08002748: PA3 coil A sense raw. */
FW_KEEP
uint16_t fn_08002748(void)
{
    return g_adc_raw[ADC_COIL_A];
}

/* 08002754: PA4 coil B sense raw. */
FW_KEEP
uint16_t fn_08002754(void)
{
    return g_adc_raw[ADC_COIL_B];
}

/* ============================================================================================
 * TIM1 heater PWM, TIM3 LEDs
 * ========================================================================================== */

/* 08009000: tim->CCR1 = v. */
FW_KEEP
void fn_08009000(TIM_TypeDef *tim, uint32_t v)
{
    tim->CCR1 = v;
}

/* 08009004: tim->CCR2 = v. */
FW_KEEP
void fn_08009004(TIM_TypeDef *tim, uint32_t v)
{
    tim->CCR2 = v;
}

/* 08008258: heater A (PA8, TIM1 CH1) duty 0..1000; clears the drawn puff time. */
FW_KEEP
void fn_08008258(uint16_t duty)
{
    fn_08009000(TIM1_BASE_, duty);
    g_fire_t10_shown = 0;
}

/* 08008274: heater B (PA9, TIM1 CH2) duty 0..1000. */
FW_KEEP
void fn_08008274(uint16_t duty)
{
    fn_08009004(TIM1_BASE_, duty);
}

/* 08009BF4: heater A off. */
FW_KEEP
void fn_08009bf4(void)
{
    fn_08009000(TIM1_BASE_, 0);
    g_fire_t10_shown = 0;
}

/* 08009C10: heater B off. */
FW_KEEP
void fn_08009c10(void)
{
    fn_08009004(TIM1_BASE_, 0);
}

/* 080015F8: both heaters off, then the stop hook in core_b. */
FW_KEEP
void fn_080015f8(void)
{
    fn_08009000(TIM1_BASE_, 0);
    fn_08009004(TIM1_BASE_, 0);
    fn_08007604();
    g_fire_t10_shown = 0;
}

/* 08006A5C: tim->CCR2 = tim->CCR3 = v (both status LEDs on TIM3). */
FW_KEEP
void fn_08006a5c(TIM_TypeDef *tim, uint32_t v)
{
    tim->CCR2 = v;
    tim->CCR3 = v;
}

/* 08008230: both status LEDs (PA5, PF3) to v; 4001 = always on (ARR 3999). */
FW_KEEP
void fn_08008230(uint16_t v)
{
    fn_08006a5c(TIM3_BASE_, v);
}

/* 080026F8: status LEDs off. */
FW_KEEP
void fn_080026f8(void)
{
    g_led_ccr = 0;
    fn_08008230(g_led_ccr);
}

/* 08008B50: MX_TIM1_Init: PSC 22, ARR 999 (48 MHz / 23 / 1000 = 2.09 kHz), PWM1, active high,
 * CH1 (PA8) and CH2 (PA9) started at duty 0. */
FW_KEEP
void fn_08008b50(void)
{
    HTIM1->Instance = (uint32_t)TIM1_BASE_;
    HTIM1->Period = 999;
    HTIM1->Prescaler = 22;
    HTIM1->ClockDivision = 0;
    HTIM1->CounterMode = 0;
    HTIM1->RepetitionCounter = 0;
    HTIM1->AutoReloadPreload = 0;
    if (HAL_TIM_PWM_Init(htim1) != HAL_OK)
        Error_Handler();
    OC_TIM1->OCMode = 0x60;
    OC_TIM1->OCPolarity = 0;
    OC_TIM1->OCNPolarity = 0;
    OC_TIM1->OCIdleState = 0;
    OC_TIM1->OCNIdleState = 0;
    OC_TIM1->OCFastMode = 0;
    OC_TIM1->Pulse = 0;
    if (HAL_TIM_PWM_ConfigChannel(htim1, (void *)OC_TIM1, TIM_CH1) != HAL_OK)
        Error_Handler();
    OC_TIM1->Pulse = 0;
    if (HAL_TIM_PWM_ConfigChannel(htim1, (void *)OC_TIM1, TIM_CH2) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_Start(htim1, TIM_CH1) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_Start(htim1, TIM_CH2) != HAL_OK)
        Error_Handler();
}

/* 08008BE8: MX_TIM3_Init: PSC 17, ARR 3999 (667 Hz), PWM1 active low (OCPolarity LOW, idle
 * states set), CH2 (PA5) and CH3 (PF3) started, both CCR = 0. */
FW_KEEP
void fn_08008be8(void)
{
    HTIM3->Instance = (uint32_t)TIM3_BASE_;
    HTIM3->Period = 3999;
    HTIM3->Prescaler = 17;
    HTIM3->ClockDivision = 0;
    HTIM3->CounterMode = 0;
    HTIM3->RepetitionCounter = 0;
    HTIM3->AutoReloadPreload = 0;
    if (HAL_TIM_PWM_Init(htim3) != HAL_OK)
        Error_Handler();
    OC_TIM3->OCMode = 0x60;
    OC_TIM3->OCPolarity = 2;
    OC_TIM3->OCNPolarity = 8;
    OC_TIM3->OCIdleState = 0x100;
    OC_TIM3->OCNIdleState = 0x200;
    OC_TIM3->OCFastMode = 0;
    OC_TIM3->Pulse = 0;
    if (HAL_TIM_PWM_ConfigChannel(htim3, (void *)OC_TIM3, TIM_CH2) != HAL_OK)
        Error_Handler();
    OC_TIM3->Pulse = 0;
    if (HAL_TIM_PWM_ConfigChannel(htim3, (void *)OC_TIM3, TIM_CH3) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_Start(htim3, TIM_CH2) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_Start(htim3, TIM_CH3) != HAL_OK)
        Error_Handler();
    fn_08006a5c(TIM3_BASE_, 0);
}

/* 08007C50: SPI2 IRQ (asset NOR DMA) -> HAL_SPI_IRQHandler(&hspi2). */
FW_KEEP
void SPI2_IRQHandler(void)
{
    HAL_SPI_IRQHandler(hspi2);
}

/* ============================================================================================
 * Duty computation and regulation
 * ========================================================================================== */

/* 080097D4: duty (0..1000) that gives target_v RMS across the coil from the battery estimated
 * from PB1 alone (PB1 raw * 0.001465 V, i.e. 2:1 divider with VDD assumed 3.0 V):
 * duty = 1000 * (target / Vbatt)^2, or 1000 when the battery is not above the target.
 * Used at puff start; the 10 ms regulation uses the VREFINT-corrected fn_08009fb0. */
FW_KEEP
uint16_t fn_080097d4(float target_v)
{
    uint16_t raw = fn_080026ec();
    float vb = fn_08000780(fn_080004a0(fn_08000688(raw), BATT_K));   /* (float)(raw * 0.001465) */
    float ratio;
    uint16_t duty;

    if (armcc_fle(target_v, vb)) {                                    /* target <= Vbatt */
        float vb2 = fn_08000242(vb, vb);
        float t2 = fn_08000242(target_v, target_v);
        ratio = fn_08000780(fn_080004a0(fn_08000708(fn_080002bc(t2, vb2)), 1.0));
    } else {
        ratio = 1.0f;
    }
    duty = (uint16_t)fn_080006a4(fn_08000242(1000.0f, ratio));
    if (duty > TIM1_ARR_FULL)
        duty = TIM1_ARR_FULL;
    return duty;
}

/* 08009904: puff start -- initial duties.
 *   switch high (single coil): the selected coil only, 3.45 V (boost) or 3.25 V;
 *   switch low (dual), coil fresh: A 3.45 / B 3.0 V (boost) or A 3.25 / B 3.25 V;
 *   switch low (dual), coil worn (DD_WORN): A 3.25 / B 3.0 V. */
FW_KEEP
void fn_08009904(void)
{
    if (g_dual == 0) {
        if (g_coil_sel == 0) {
            g_duty_a = fn_080097d4(g_boost ? V_HI : V_MID);
            fn_08008258(g_duty_a);
        } else {
            g_duty_b = fn_080097d4(g_boost ? V_HI : V_MID);
            fn_08008274(g_duty_b);
        }
    } else if (!(g_flags_dd & DD_WORN)) {
        if (g_boost) {
            g_duty_a = fn_080097d4(V_HI);
            g_duty_b = fn_080097d4(V_LO);
        } else {
            g_duty_a = fn_080097d4(V_MID);
            g_duty_b = fn_080097d4(V_MID);
        }
        fn_08008258(g_duty_a);
        fn_08008274(g_duty_b);
    } else {
        g_duty_a = fn_080097d4(V_MID);
        g_duty_b = fn_080097d4(V_LO);
        fn_08008258(g_duty_a);
        fn_08008274(g_duty_b);
    }
}

/* regulate one coil: sense node in 10 uV (2 * raw * 120000/VREFINT); above 2.00 V the duty is
 * recomputed for target_v from the VREFINT-corrected battery voltage. */
static void regulate_a(volatile uint32_t *sense, float target_v)
{
    *sense = (uint32_t)fn_08002748() * 2u * g_vdd_k;
    if (*sense > SENSE_MIN) {
        g_duty_a = fn_08009fb0(target_v);
        fn_08008258(g_duty_a);
    }
}

static void regulate_b(volatile uint32_t *sense, float target_v)
{
    *sense = (uint32_t)fn_08002754() * 2u * g_vdd_k;
    if (*sense > SENSE_MIN) {
        g_duty_b = fn_08009fb0(target_v);
        fn_08008274(g_duty_b);
    }
}

/* 08009364: heater regulation, once per 10 ms tick (DC_REG_TICK from TIM16) while firing.
 * Same setpoints as fn_08009904; single-coil mode uses g_coil_a_e5 for either coil. */
FW_KEEP
void fn_08009364(void)
{
    if (!(g_flags_dc & DC_REG_TICK))
        return;
    g_flags_dc &= ~DC_REG_TICK;
    if (g_dual == 0) {
        if (g_coil_sel == 0)
            regulate_a(&g_coil_a_e5, g_boost ? V_HI : V_MID);
        else
            regulate_b(&g_coil_a_e5, g_boost ? V_HI : V_MID);
    } else if (!(g_flags_dd & DD_WORN)) {
        regulate_a(&g_coil_a_e5, g_boost ? V_HI : V_MID);
        regulate_b(&g_coil_b_e5, g_boost ? V_LO : V_MID);
    } else {
        regulate_a(&g_coil_a_e5, V_MID);
        regulate_b(&g_coil_b_e5, V_LO);
    }
}
