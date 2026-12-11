/* REPLACES: HAL_ADC_LevelOutOfWindowCallback fire_state_machine coil_check heater_compute_duty heater_duty_from_ratio heater_off heater_set_duty heater_tim1_init adc_init battery_mv adc_sort_average fn_0800130c fn_08001ff0 fn_08001ffe cfg_load usage_pct pa3_enable_write fn_08004ba8 fn_080046fc fn_08004768 fn_080047c0 */
/*
 * fire.c -- BD0099 pod: draw detection, firing, constant-RMS heater regulation, coil check,
 * ADC / battery sensing, the TIM1 heater PWM, and the heater/wake-pin parts of the sleep path.
 *
 * Hardware recap (tools/notes_fire.md): one coil behind a P-FET on PA1 (TIM1 CH4, 3 kHz, pin
 * idle high = off; CCR4 = period - on_counts). Draw sensor PB5 (high = drawing). Battery = VDD,
 * measured ratiometrically from VREFINT (ADC ch12); PA0 (ch0) senses the coil node and is used by
 * the coil check. ADC runs continuously with a BACKWARD scan into an 8 x u16 circular DMA buffer
 * at 0x200001C4: [VREFINT, PA0, VREFINT, PA0, ...]. Every DMA-complete runs battery_mv().
 *
 * Timeline of one draw (fire_state_machine runs every 5 ms off SysTick, event bit 1):
 *   rising edge   battery >= 3600 mV? else refuse (signal 3) -> coil check (open/short, signal
 *                 5/6) -> setpoint = max, first duty, signal 2
 *   every 20 ms   heater_compute_duty(): sag step-down / recovery, new duty; at 60 ms the
 *                 setpoint ceiling is picked again
 *   6000 ms       hard cut-off: heater off, locked until 500 ms after release (signal 4)
 *   release       credit usage (0.1 s units, if >= 100 ms), signal 1, heater off
 *   +500 ms       re-arm, clear coil faults
 *
 * SAFETY: every threshold, timeout and fault path is a 1:1 port of the stock firmware and is
 * checked against it by tools/equiv.py and tools/fire_cov.py. Do not "tidy" them.
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "fire.h"

/* ---- registers (raw addresses, mirroring stock's accesses) ----------------------------------- */
#define RCC_APBRSTR2        FW_U32(0x40021030)
#define RCC_APBENR2         FW_U32(0x40021040)
#define RCC_ADC_BIT         (1u << 20)
#define RCC_TIM1_BIT        (1u << 11)
#define ADC_CCSR            FW_U32(0x40012444)
#define CCSR_CALSMP0    (1u << 12)
#define CCSR_CALSMP1    (1u << 13)
#define CCSR_CALFAIL    (1u << 30)
#define CCSR_CALON      (1u << 31)
#define TIM1_CCR4           FW_U32(0x40012C40)
#define EXTI_PR             FW_U32(0x4002180C)
#define GPIOA_PORT          ((GPIO_TypeDef *)0x50000000)
#define GPIOB_PORT          ((GPIO_TypeDef *)0x50000400)
#define GPIOA_IDR           FW_U32(0x50000010)
#define GPIOB_IDR           FW_U32(0x50000410)

/* HAL handle fields, by offset (Puya HAL; ARMCC enums are 1 byte) */
#define HTIM1_INSTANCE      (*(volatile uint32_t *volatile *)0x20000100)   /* TIM1 regs */
#define HLPTIM_INSTANCE     (*(volatile uint32_t *volatile *)0x20000228)   /* LPTIM1 regs */
#define HADC                0x20000160u
#define HADC_U32(off)       FW_U32(HADC + (off))
#define HADC_U8(off)        FW_U8(HADC + (off))
#define HTIM1               0x20000100u
#define HTIM1_U32(off)      FW_U32(HTIM1 + (off))
#define ADC_CHCONF          FW_PTR(volatile uint32_t, 0x200001A0)   /* {Channel, Rank, SamplingTime} */
#define CFG_PAGE            ((const volatile uint32_t *)0x0800F000)
#define CFG_MAGIC0          0x55AA55AAu
#define CFG_MAGIC1          0x12345678u

/* TIM register word indices */
#define TIM_DIER            (0x0C / 4)
#define TIM_CNT             (0x24 / 4)
/* LPTIM register word indices */
#define LPTIM_IER           (0x08 / 4)
#define LPTIM_CR            (0x10 / 4)
#define LPTIM_ARR           (0x18 / 4)

/* The stock constant-power table (100 x u16, 1000*sqrt(1-k/100)) at 0x08005964, exported from
 * fw.S's read-only data as `heater_lut`. Using the stock table itself keeps even the out-of-range
 * walk (see heater_duty_from_ratio) identical. */
extern const uint16_t heater_lut_tab[] __asm__("heater_lut");
static inline const uint16_t *heater_lut(void)
{
    uintptr_t p = (uintptr_t)heater_lut_tab;
    __asm__("" : "+r"(p));                       /* opaque to gcc's bounds analysis */
    return (const uint16_t *)p;
}

typedef struct {                 /* HAL ADC_AnalogWDGConfTypeDef, ARMCC layout */
    uint32_t WatchdogMode;
    uint32_t Channel;
    uint8_t  ITMode;
    uint32_t HighThreshold;
    uint32_t LowThreshold;
} adc_awd_conf_t;

typedef struct {                 /* HAL TIM_OC_InitTypeDef */
    uint32_t OCMode, Pulse, OCPolarity, OCNPolarity, OCFastMode, OCIdleState, OCNIdleState;
} tim_oc_conf_t;

/* ARMCC __rt_idivmod quotient, including its divide-by-zero result (0xFFFFFFFF magnitude). */
static int32_t rt_idiv(int32_t n, int32_t d)
{
    uint32_t un = n < 0 ? 0u - (uint32_t)n : (uint32_t)n;
    uint32_t ud = d < 0 ? 0u - (uint32_t)d : (uint32_t)d;
    uint32_t q = ud ? un / ud : 0xFFFFFFFFu;
    return (int32_t)(((n < 0) != (d < 0)) ? 0u - q : q);
}

/* ============================================================================================ */
/* PWM                                                                                           */
/* ============================================================================================ */

/* 08004A38: put on_counts (0..period) of each PWM period on the coil. PWM1 with CCR4 =
 * period - on: the pin is high (FET off) while CNT < CCR4 and low (FET on) for the rest. */
void heater_set_duty(int on_counts)
{
    if (on_counts > (int)g_pwm_period)
        on_counts = g_pwm_period;
    TIM1_CCR4 = (uint32_t)((int)g_pwm_period - on_counts);
}

/* 08004A10: coil off (CCR4 = period, pin stays high), and park the counter at the end of the
 * period so the update event (and the new compare value) takes effect immediately. */
void heater_off(void)
{
    heater_set_duty(0);
    HTIM1_INSTANCE[TIM_CNT] = (uint32_t)((int)g_pwm_period - 1);
    g_heater_on_ = 0;
}

/* 08004A58: TIM1 CH4 PWM1 on PA1 (AF13) at 3 kHz. The vendor's generic prescaler helper with the
 * frequency fixed: prescaler 1 (2 above 48 MHz), so at 48 MHz period = 16000 counts, ARR = 15999.
 * Starts with CCR4 = period (off), enables the update interrupt (IRQ 13). */
void heater_tim1_init(void)
{
    GPIO_InitTypeDef gpio;
    tim_oc_conf_t oc;
    uint32_t freq = HEATER_PWM_HZ;
    uint16_t psc;

    RCC_APBENR2 |= RCC_TIM1_BIT;                 /* __HAL_RCC_TIM1_CLK_ENABLE() */
    volatile uint32_t tmp = RCC_APBENR2 & RCC_TIM1_BIT;
    (void)tmp;

    uint16_t mhz = (uint16_t)(SystemCoreClock / 1000000u);
    if (mhz > 48) {
        if (freq >= 10000)      psc = 1;
        else if (freq >= 1000)  psc = 2;
        else if (freq < 15)     psc = (uint16_t)(mhz * 20);
        else                    psc = mhz;
    } else {
        if (freq >= 1000)       psc = 1;
        else if (freq < 15)     psc = (uint16_t)(mhz * 20);
        else                    psc = mhz;
    }
    g_pwm_period = (uint16_t)(SystemCoreClock / freq / psc);

    gpio.Pin = PIN_HEATER;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = 2;                              /* high */
    gpio.Alternate = 13;                         /* AF13 = TIM1_CH4 on PA1 */
    HAL_GPIO_Init(GPIOA_PORT, &gpio);

    HTIM1_U32(0x00) = 0x40012C00;                /* Instance = TIM1 */
    HTIM1_U32(0x0C) = (uint32_t)((int)g_pwm_period - 1);   /* Period */
    HTIM1_U32(0x04) = (uint32_t)(psc - 1);       /* Prescaler */
    HTIM1_U32(0x10) = 0;                         /* ClockDivision */
    HTIM1_U32(0x08) = 0;                         /* CounterMode up */
    HTIM1_U32(0x14) = 0;                         /* RepetitionCounter */
    HTIM1_U32(0x18) = 0;                         /* AutoReloadPreload */
    if (HAL_TIM_PWM_Init(htim1) != HAL_OK)
        Error_Handler();

    HAL_NVIC_SetPriority(13, 0, 0);              /* TIM1_BRK_UP_TRG_COM */
    HAL_NVIC_EnableIRQ(13);
    HTIM1_INSTANCE[TIM_DIER] |= 1u;              /* UIE: the ISR sets SYS_TIM1_UPDATE */

    oc.OCMode = 0x60;                            /* PWM1 */
    oc.OCPolarity = 0;
    oc.OCNPolarity = 0;
    oc.OCIdleState = 0;
    oc.OCNIdleState = 0;
    oc.OCFastMode = 0;
    oc.Pulse = g_pwm_period;                     /* = off */
    if (HAL_TIM_PWM_ConfigChannel(htim1, &oc, 0x0C) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_Start(htim1, 0x0C) != HAL_OK)
        Error_Handler();
}

/* 08004BA8 (sleep path): stop and de-init the PWM, gate TIM1's clock, then hold PA1 high as a
 * plain push-pull output so the FET stays off with TIM1 unpowered. */
void fn_08004ba8(void)
{
    GPIO_InitTypeDef gpio;

    HAL_TIM_PWM_Stop(htim1, 0x0C);
    HAL_TIM_PWM_DeInit(htim1);
    RCC_APBENR2 &= ~RCC_TIM1_BIT;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = 2;
    gpio.Pin = PIN_HEATER;
    gpio.Alternate = 0;                          /* not read for an output (stock leaves it unset) */
    HAL_GPIO_Init(GPIOA_PORT, &gpio);
    HAL_GPIO_WritePin(GPIOA_PORT, PIN_HEATER, GPIO_PIN_SET);
}

/* ============================================================================================ */
/* Constant-RMS regulation                                                                       */
/* ============================================================================================ */

/* 08001C6C: PWM duty (percent, 0..100) that gives target_mv RMS from a vbat_mv supply.
 *
 * LUT[k] = 1000 * sqrt(1 - k/100), k = 0..99. The search walks i down from 100 until
 * LUT[100 - i] <= 1000 * target / vbat, i.e. i ~ 100 * (target/vbat)^2: delivered power
 * vbat^2 * i/100 / R = target^2 / R. If the battery is not above the target, 100 %.
 *
 * Quirk kept from stock: the table has no entry for k = 100. For a ratio below 100 (target
 * < vbat / 10, impossible with the 1800..3350 mV setpoint and a real cell) the walk reads past
 * the table, wraps i to 255 and keeps reading backwards through flash. */
uint8_t heater_duty_from_ratio(int target_mv, int vbat_mv)
{
    if (!(vbat_mv > target_mv))
        return 100;

    uint32_t ratio_permille = (uint32_t)rt_idiv((int32_t)((uint32_t)target_mv * 1000u), vbat_mv);
    const uint16_t *lut = heater_lut();
    uint8_t duty = 100;
    while (lut[100 - (int)duty] > ratio_permille)
        duty--;
    return duty;
}

/* 08004974: one regulation step (every 20 ms while firing). Below 3100 mV the setpoint steps
 * down 200 mV (not below ~1800); above 3200 mV it recovers 100 mV per step up to the ceiling.
 * duty = (period / 100) * duty%. Not armed: coil off. */
void heater_compute_duty(void)
{
    if (g_fire_armed == 0) {
        heater_set_duty(0);
        return;
    }
    g_sleep_idle = 0;
    if (g_load_mv < 3100) {
        if (g_setpoint_mv > 2000)
            g_setpoint_mv = (uint16_t)(g_setpoint_mv - 200);
    } else if (g_load_mv > 3200) {
        if (g_setpoint_mv < g_setpoint_max)
            g_setpoint_mv = (uint16_t)(g_setpoint_mv + 100);
    }
    int per_percent = g_pwm_period / 100;
    uint8_t pct = heater_duty_from_ratio(g_setpoint_mv, g_load_mv);
    heater_set_duty((uint16_t)(per_percent * pct));
}

/* ============================================================================================ */
/* Coil check and the draw state machine                                                         */
/* ============================================================================================ */

/* 08001E04: open/short check at the start of a draw. Drives the coil fully on (CCR4 = 0) for
 * delay_loop(80) (~0.4 ms), averages the 4 PA0 samples of the last DMA snapshot, coil off.
 * avg < g_short_thresh (3780)  -> short: FLAG_SHORT, FAULT_SHORT, signal 5
 * avg > 4029                   -> open:  FLAG_OPEN,  FAULT_OPEN,  signal 6
 * Either disarms firing. Returns 1 only if neither flag is set. Also latches g_load_mv. */
int coil_check(void)
{
    uint16_t sum = 0;

    g_flags &= ~FLAG_SHORT;
    g_flags &= ~FLAG_OPEN;
    heater_set_duty(g_pwm_period);
    delay_loop(80);
    for (uint16_t i = 0; i < 4; i++)
        sum = (uint16_t)(sum + g_adc_snap[2 * i + 1]);      /* odd slots = PA0 */
    g_load_mv = g_batt_mv;
    heater_off();

    int avg = sum >> 2;
    if (g_short_thresh > avg) {
        g_fire_armed = 0;
        g_flags = (uint8_t)((g_flags & ~FLAG_SHORT) + FLAG_SHORT);
        g_fault_latch |= FAULT_SHORT;
        fn_08004e38(SIG_SHORT);
    } else if (avg > COIL_OPEN_RAW) {
        g_fire_armed = 0;
        g_flags = (uint8_t)((g_flags & ~FLAG_OPEN) + FLAG_OPEN);
        g_fault_latch |= FAULT_OPEN;
        fn_08004e38(SIG_OPEN);
    }
    if ((g_flags & FLAG_SHORT) || (g_flags & FLAG_OPEN))
        return 0;
    return 1;
}

/* credit a finished (or cut-off) draw to both usage totals, in 0.1 s (rounded) */
static void credit_draw(void)
{
    uint16_t tenths = (uint16_t)((g_draw_ms + 50) / 100);
    g_usage_counter += tenths;
    g_usage_counter2 += tenths;
}

/* 08004464: the draw state machine, every 5 ms (event bit 1). */
void fire_state_machine(void)
{
    uint8_t in = 0;

    if (g_draw_inhibit == 0 && (GPIOB_IDR & PIN_DRAW))
        in |= 2;
    else
        in &= ~2;
    g_input_edges = (uint8_t)((g_input_prev ^ in) & in);
    g_input_prev = in;

    if (g_input_edges & 2) {                         /* ---- draw started */
        g_sleep_idle = 0;
        g_idle_ms = 0;
        if (g_fire_armed == 0)
            return;
        g_rest_mv = g_batt_mv;
        if (g_rest_mv < DRAW_MIN_MV) {
            g_fire_armed = 0;
            g_flags = (uint8_t)((g_flags & ~FLAG_LOW_BATT) + FLAG_LOW_BATT);
            g_fault_latch |= FAULT_LOW_BATT;
            fn_08004e38(SIG_LOW_BATT);
            return;
        }
        if (coil_check() == 0)
            return;
        fn_08005614();
        g_setpoint_mv = g_setpoint_max;
        heater_compute_duty();
        fn_08004e38(SIG_FIRE_START);
        return;
    }

    if (g_input_prev & 2) {                          /* ---- draw held */
        if (g_fire_armed) {
            g_sleep_idle = 0;
            if (g_draw_ms < DRAW_MS_CAP)
                g_draw_ms = (uint16_t)(g_draw_ms + 5);
            if (g_draw_ms == DRAW_CUTOFF_MS) {
                heater_off();
                g_fire_armed = 0;
                credit_draw();
                g_draw_ms = 0;
                g_fault_latch |= FAULT_TIMEOUT;
                fn_08004e38(SIG_TIMEOUT);
                return;
            }
            if (g_draw_ms % 20 == 0) {
                if (g_draw_ms == 60) {
                    fn_08005614();
                    g_setpoint_mv = g_setpoint_max;
                }
                heater_compute_duty();
            }
        } else {
            g_draw_ms = 0;
            heater_off();
        }
        g_idle_ms = 0;
        return;
    }

    /* ---- no draw */
    if (g_draw_ms >= 600)
        g_long_puffs = (uint16_t)(g_long_puffs + 1);
    if (g_draw_ms >= 100) {
        credit_draw();
        g_usage_pct = usage_pct(g_usage_counter);
    }
    if (g_draw_ms != 0)
        fn_08004e38(SIG_DRAW_END);
    g_draw_ms = 0;
    if (g_idle_ms < IDLE_MS_CAP)
        g_idle_ms = (uint16_t)(g_idle_ms + 5);
    if (g_idle_ms == REARM_MS) {
        g_fire_armed = 1;
        g_flags &= ~FLAG_SHORT;
        g_flags &= ~FLAG_OPEN;
        if (g_batt_mv < 4300)
            g_sig_flags = (uint8_t)((g_sig_flags & ~1u) + 1);
        if ((g_sig_flags & 2) && (g_sig_flags & 1) && (GPIOA_IDR & PIN_DOCK)) {
            g_sig_flags &= ~2u;
            fn_08004e38(SIG_REARM_UNDOCKED);
        }
    }
    heater_off();
}

/* 08005744: usage percentage from the heated-time total (0.1 s units): 100 % up to 800 (80 s),
 * then one percent per 212 (21.2 s), 0 % from 22 000 (36.7 min) on. */
uint8_t usage_pct(uint32_t counter)
{
    if (counter < 800)
        return 100;
    uint32_t used = (counter - 800) / 212;
    return used >= 100 ? 0 : (uint8_t)(100 - used);
}

/* 08004D2C: boot-time read of the config page. Copies flash words 0..2 to g_cfg_rd and returns
 * word 1 (a saved usage total) if word 0 = 0x55AA55AA, word 2 = 0x12345678 and word 1 > 1000,
 * else 0. Nothing in this firmware ever writes the page (it is erased), so this returns 0. */
uint32_t cfg_load(void)
{
    g_cfg_rd[0] = CFG_PAGE[0];
    g_cfg_rd[1] = CFG_PAGE[1];
    g_cfg_rd[2] = CFG_PAGE[2];
    if (g_cfg_rd[0] != CFG_MAGIC0)
        return 0;
    if (g_cfg_rd[2] != CFG_MAGIC1)
        return 0;
    if (g_cfg_rd[1] <= 1000)
        return 0;
    return g_cfg_rd[1];
}

/* ============================================================================================ */
/* ADC                                                                                           */
/* ============================================================================================ */

/* 08001424: ADC1 + DMA. Reset/clock the ADC, calibrate (retried while CALFAIL or CALON reads
 * set), then: 12-bit right-aligned, BACKWARD scan, continuous, EOSEQ, auto-wait, software start,
 * circular DMA, sampling time 7 (longest), clock PCLK/4. Channels 12 (VREFINT) and 0 (PA0);
 * backward scan converts ch12 first, so the buffer is [VREFINT, PA0] x 4. Analog watchdog on
 * ch12 only, interrupt mode, window 0..g_awd_vref_high (VREFINT raw above it = VDD too low).
 * NVIC: DMA1_Ch1 (9) prio 0, ADC_COMP (12) prio 0. DMA into 0x200001C4, 8 half-words. */
void adc_init(void)
{
    adc_awd_conf_t awd = {0};

    do {
        RCC_APBRSTR2 |= RCC_ADC_BIT;                 /* __HAL_RCC_ADC_FORCE_RESET */
        RCC_APBRSTR2 &= ~RCC_ADC_BIT;
        RCC_APBENR2 |= RCC_ADC_BIT;                  /* __HAL_RCC_ADC_CLK_ENABLE */
        volatile uint32_t tmp = RCC_APBENR2 & RCC_ADC_BIT;
        (void)tmp;
        HADC_U32(0x00) = 0x40012400;                 /* Instance = ADC1 */
        ADC_CCSR &= ~CCSR_CALSMP0;
        ADC_CCSR |= CCSR_CALSMP1;
        if (HAL_ADCEx_Calibration_Start(hadc) != HAL_OK)
            Error_Handler();
    } while ((ADC_CCSR & CCSR_CALFAIL) || (ADC_CCSR & CCSR_CALON));

    HADC_U32(0x00) = 0x40012400;                     /* Instance */
    HADC_U32(0x04) = 0x20000000;                     /* ClockPrescaler: PCLK/4 */
    HADC_U32(0x08) = 0;                              /* Resolution 12 bit */
    HADC_U32(0x0C) = 0;                              /* DataAlign right */
    HADC_U32(0x10) = 2;                              /* ScanConvMode BACKWARD */
    HADC_U32(0x14) = 8;                              /* EOCSelection EOSEQ */
    HADC_U8(0x18) = 1;                               /* LowPowerAutoWait */
    HADC_U8(0x19) = 1;                               /* ContinuousConvMode */
    HADC_U8(0x1A) = 0;                               /* DiscontinuousConvMode */
    HADC_U32(0x1C) = 0x1C1;                          /* ExternalTrigConv = software */
    HADC_U32(0x20) = 0;                              /* ExternalTrigConvEdge */
    HADC_U8(0x24) = 1;                               /* DMAContinuousRequests */
    HADC_U32(0x28) = 0;                              /* Overrun: overwrite */
    HADC_U32(0x2C) = 7;                              /* SamplingTimeCommon */
    if (HAL_ADC_Init(hadc) != HAL_OK)
        Error_Handler();

    HAL_NVIC_SetPriority(9, 0, 1);                   /* DMA1_Channel1 */
    HAL_NVIC_EnableIRQ(9);
    HAL_NVIC_SetPriority(12, 0, 0);                  /* ADC_COMP */
    HAL_NVIC_EnableIRQ(12);

    awd.WatchdogMode = 3u << 22;                     /* AWDEN | AWDSGL */
    awd.HighThreshold = g_awd_vref_high;
    awd.LowThreshold = 0;
    awd.ITMode = 1;
    awd.Channel = 12;
    if (HAL_ADC_AnalogWDGConfig(hadc, &awd) != HAL_OK)
        Error_Handler();

    ADC_CHCONF[1] = 0x1000;                          /* Rank: ADC_RANK_CHANNEL_NUMBER */
    ADC_CHCONF[0] = 12;                              /* VREFINT */
    ADC_CHCONF[2] = 7;
    if (HAL_ADC_ConfigChannel(hadc, (void *)ADC_CHCONF) != HAL_OK)
        Error_Handler();
    ADC_CHCONF[0] = 0;                               /* PA0 */
    if (HAL_ADC_ConfigChannel(hadc, (void *)ADC_CHCONF) != HAL_OK)
        Error_Handler();
    if (HAL_ADC_Start_DMA(hadc, (uint32_t *)0x200001C4, 8) != HAL_OK)
        Error_Handler();
}

/* 080056B0: median-of-4 for one channel of the snapshot (column 0 = VREFINT, 1 = PA0):
 * bubble-sort the 4 samples, return the mean of the middle two. */
uint16_t adc_sort_average(int column)
{
    uint16_t v[4];
    int tmp;

    for (uint16_t i = 0; i < 4; i++)
        v[i] = *(volatile uint16_t *)(0x200001D4u + 4u * i + 2u * (uint32_t)column);
    for (uint8_t pass = 0; pass < 4; pass++)
        for (uint8_t k = 0; 3 - pass > k; k++)
            if (v[k] > v[k + 1]) {
                tmp = v[k];
                v[k] = v[k + 1];
                v[k + 1] = (uint16_t)tmp;
            }
    uint32_t sum = (uint32_t)v[1] + v[2];
    return (uint16_t)((sum << 15) >> 16);
}

/* 08001630: every DMA-complete (ISR context). Snapshot the DMA buffer, battery mV =
 * 4914000 / median VREFINT. If the TIM1 update flag is pending and TIM1 is late in its period
 * (CNT > 15000, i.e. the FET is on for any duty above ~6 %), latch it as the loaded voltage.
 * With SYS_LOWBATT_CUT set and no low-battery flag yet, < 2850 mV disarms and kills the coil. */
void battery_mv(void)
{
    for (uint8_t n = 0; n < 8; n++)
        g_adc_snap[n] = g_adc_buf[n];
    int vref = adc_sort_average(0);
    g_batt_mv = (uint16_t)rt_idiv(VREFINT_MV_K, vref);

    if ((g_sys_flags & SYS_TIM1_UPDATE) && HTIM1_INSTANCE[TIM_CNT] > 15000) {
        g_sys_flags &= ~SYS_TIM1_UPDATE;
        g_load_mv = g_batt_mv;
    }

    if (!(g_flags & FLAG_LOW_BATT) && (g_sys_flags & SYS_LOWBATT_CUT) && g_batt_mv < BATT_CUTOFF_MV) {
        g_lowbatt_cnt = (uint8_t)(g_lowbatt_cnt + 1);
        if (g_lowbatt_cnt >= 1) {
            g_fire_armed = 0;
            heater_off();
            g_flags = (uint8_t)((g_flags & ~FLAG_LOW_BATT) + FLAG_LOW_BATT);
        }
        return;
    }
    g_lowbatt_cnt = 0;
}

/* 08001FF0: HAL_ADC_ConvCpltCallback -> battery_mv (also reached from HAL_ADC_IRQHandler). */
void fn_08001ff0(void *h)
{
    battery_mv();
}

/* 0800130C: ADC_DMAError -- calls HAL_ADC_ErrorCallback(hdma->Parent) (weak, empty). */
void fn_0800130c(void *hdma)
{
    fn_08001ffa(((void *volatile *)hdma)[0x24 / 4]);
}

/* 08001FFE: HAL_ADC_MspDeInit (weak default, empty; called from HAL_ADC_DeInit). */
void fn_08001ffe(void *h)
{
}

/* ============================================================================================ */
/* PA3 and the sleep-path pin setup                                                              */
/* ============================================================================================ */

/* 08001C34: PA3 open-drain output, driven LOW when on != 0, released (high-Z) when on == 0.
 * Both callers (board_init, fn_080047c0) pass 1, so PA3 is held low for the whole run. */
void pa3_enable_write(int on)
{
    GPIO_InitTypeDef gpio;

    gpio.Mode = GPIO_MODE_OUTPUT_OD;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = 0;
    gpio.Pin = PIN_PA3;
    gpio.Alternate = 0;                          /* not read for an output (stock leaves it unset) */
    HAL_GPIO_Init(GPIOA_PORT, &gpio);
    HAL_GPIO_WritePin(GPIOA_PORT, PIN_PA3, on == 0 ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* 080046FC (sleep path): clear PB5's EXTI pending bit; PB5 = EXTI rising (draw wakes the MCU),
 * or a plain input if draws are inhibited; EXTI4_15 (IRQ 7) enabled, priority 1.
 *
 * Stock quirk: in the inhibited branch stock never writes Pull/Speed/Alternate, so Pull comes
 * from the stack slot below its caller. The only caller, enter_sleep, calls fn_08001f48 just
 * before, whose identically shaped frame leaves 0 (GPIO_NOPULL) in exactly that slot, so the
 * effective value is NOPULL; it is written explicitly here. (An interrupt between the two calls
 * would leave its stacked r12 there in stock -- a latent stock bug this port does not copy.) */
void fn_080046fc(void)
{
    GPIO_InitTypeDef gpio;

    EXTI_PR = PIN_DRAW;
    if (g_draw_inhibit != 0) {
        gpio.Mode = GPIO_MODE_INPUT;
        gpio.Pin = PIN_DRAW;
        gpio.Pull = GPIO_NOPULL;                 /* stock: stale stack, 0 on the real path */
    } else {
        gpio.Pin = PIN_DRAW;
        gpio.Mode = GPIO_MODE_IT_RISING;
        gpio.Pull = GPIO_NOPULL;
    }
    gpio.Speed = 0;                              /* not read for an input (stock: unset) */
    gpio.Alternate = 0;
    HAL_GPIO_Init(GPIOB_PORT, &gpio);
    HAL_NVIC_EnableIRQ(7);                       /* EXTI4_15 */
    HAL_NVIC_SetPriority(7, 1, 0);
}

/* 08004768 (sleep path): LPTIM1 single-shot wake-up after ticks256 * 256 LPTIM clocks:
 * IER |= ARRMIE, disable, short delay, enable, ARR = n << 8, CR |= SNGSTRT. */
void fn_08004768(uint32_t ticks256)
{
    HLPTIM_INSTANCE[LPTIM_IER] |= 2u;
    HLPTIM_INSTANCE[LPTIM_CR] &= ~1u;
    delay_loop(20);
    HLPTIM_INSTANCE[LPTIM_CR] |= 1u;
    HLPTIM_INSTANCE[LPTIM_ARR] = ticks256 << 8;
    HLPTIM_INSTANCE[LPTIM_CR] |= 2u;
}

/* 080047C0 (sleep path): PA3 input (immediately re-made an open-drain low by
 * pa3_enable_write(1)), park port B, clear PA2's EXTI pending bit and make PA2 an EXTI on the
 * falling edge with pull-up (docking wakes the MCU); EXTI2_3 (IRQ 6) enabled, priority 1. */
void fn_080047c0(void)
{
    GPIO_InitTypeDef gpio = {0};

    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Speed = 2;
    gpio.Pull = GPIO_NOPULL;
    gpio.Pin = PIN_PA3;
    HAL_GPIO_Init(GPIOA_PORT, &gpio);
    pa3_enable_write(1);
    gpio_park_b_();
    EXTI_PR = PIN_DOCK;
    gpio.Mode = GPIO_MODE_IT_FALLING;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = 2;
    gpio.Pin = PIN_DOCK;
    HAL_GPIO_Init(GPIOA_PORT, &gpio);
    HAL_NVIC_EnableIRQ(6);                       /* EXTI2_3 */
    HAL_NVIC_SetPriority(6, 1, 0);
}


/* HAL_ADC_LevelOutOfWindowCallback -- app override of the HAL weak callback (0x0800274C). The
 * analog watchdog watches VREFINT (channel 12) against a high threshold, so it trips when VDD (the
 * cell) sags under load. Heater off at once; then, depending on the battery voltage latched at the
 * draw's rising edge: above 3900 mV it is a sag/short (link code 5, fault bit0, flag bit2), else a
 * flat battery (link code 3, fault bit2, flag bit1). The link code is sent only once per flag. */
void HAL_ADC_LevelOutOfWindowCallback(void *h)
{
    (void)h;
    heater_off();
    if ((int)g_rest_mv > 3900) {
        if (!((g_flags >> 2) & 1)) {
            g_fire_armed = 0;
            fn_08004e38(5);
        }
        g_fault_latch = g_fault_latch | 1;
        g_flags = (uint8_t)((g_flags & ~4u) + 4);
    } else {
        if (!((g_flags >> 1) & 1)) {
            g_fire_armed = 0;
            fn_08004e38(3);
        }
        g_fault_latch = g_fault_latch | 4;
        g_flags = (uint8_t)((g_flags & ~2u) + 2);
    }
}
