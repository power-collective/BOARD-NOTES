/* REPLACES: main fn_08000e58 fn_08000f0c fn_08000f74 fn_08000fd4 fn_08001008 fn_08001218 fn_08001330 fn_08001378 fn_080013c0 fn_08001480 fn_08001498 fn_080014a4 fn_0800154c fn_08001580 fn_08001620 fn_080016ac fn_080016f8 fn_080017bc DMA1_Channel1_IRQHandler delay_loop fn_08001be0 EXTI0_1_IRQHandler EXTI2_3_IRQHandler exti_sleep_config fn_08002760 fn_080027bc fn_080027f8 fn_08003218 fn_08003258 fn_0800343c fn_08003450 fn_08003468 fn_0800347c HAL_GPIO_EXTI_Callback fn_0800461c fn_080047d8 iwdg_init fn_0800633c fn_0800635c fn_08006400 fn_08006448 fn_080066bc spi1_enable_ fn_08006888 LPTIM1_IRQHandler lptim_init fn_08006ae4 fn_08006b5c fn_08006b90 fn_08006dac */
/*
 * board.c -- XD0022 board: reset entry, interrupt glue, ADC-DMA processing, battery monitor
 * (volts, 0..5 bars, load-dependent cut-off, dead-battery flag, PVD), slide switch, wake EXTIs,
 * coil resistance measurement, draw-sensor pulse counting, TFT SPI1 MSP/DMA, IWDG, LPTIM.
 * Notes: tools/notes_core_a.md.  (The REPLACES list must stay on one line.)
 *
 * Floating point: the stock code uses the ARMCC fplib (no NaN/denormal handling). To stay
 * bit-exact, conversions and arithmetic call those asm routines directly, and comparisons use
 * the same integer ordering as __aeabi_cdcmple / __aeabi_cdrcmple / __aeabi_cfcmple (fp_key).
 * Integer division by a variable goes through the stock __rt_idivmod (x / 0 does not trap there).
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "board.h"

#define PIN(n)  (1u << (n))

/* HAL constants (Puya HAL values) */
#define GPIO_SPEED_HIGH              2u
#define PWR_PVDLEVEL_6               0x60u          /* falling 2.90 V typ (2.80-3.00), rising 3.00 typ */
#define PWR_PVD_MODE_IT_RISING_FALLING 0x00010003u
#define IWDG_PRESCALER_32            3u
#define LPTIM_PRESCALER_DIV128       0xE00u
#define DMA_MEMORY_TO_PERIPH         0x10u
#define DMA_MINC_ENABLE              0x80u
#define DMA_PDATAALIGN_HALFWORD      0x100u
#define DMA_MDATAALIGN_HALFWORD      0x400u
#define DMA_PRIORITY_VERY_HIGH       0x3000u

/* board values */
#define IWDG_RELOAD          4000u     /* 4000 / (32.768 kHz / 32) ~ 3.9 s */
#define ADC_LSB_NUM          120000    /* VREFINT 1.2 V in 10 uV units */
#define VBAT_LSB_PER_V       100000.0
#define BATT_HOLD_TICKS      1250u     /* sampler held off after the heater was on */
#define BATT_IDLE_TICKS      1000u     /* state 0 ticks between measurements */
#define CUTOFF_HIGH_LOAD     300000u   /* 3.00 V under load if resting > 3.90 V */
#define CUTOFF_MID_LOAD      290000u   /* 2.90 V if resting > 3.70 V */
#define CUTOFF_LOW_LOAD      285000u   /* 2.85 V otherwise */
#define REST_HIGH            390000u
#define REST_MID             370000u
#define SW_LOW_MAX           300u      /* PA0 ladder: GND position */
#define SW_HIGH_MIN          3200u     /* VDD position */
#define SW_MID_MIN           2000u     /* 0.63 VDD position */
#define SW_CNT_CAP           60000u
#define COIL_SENSE_HIGH      1000      /* PA3/PA4 count while not firing */
#define SHUNT_OHM            0.035

/* ---- small helpers ----------------------------------------------------------------------- */

static inline void rcc_enable(volatile uint32_t *reg, uint32_t bit)
{
    *reg |= bit;
    (void)(*reg & bit);              /* HAL __HAL_RCC_xxx_CLK_ENABLE read-back */
}

static inline void gpio_init(GPIO_TypeDef *port, GPIO_InitTypeDef *g, uint32_t pin, uint32_t mode,
                             uint32_t pull, uint32_t speed)
{
    g->Pin = pin;
    g->Mode = mode;
    g->Pull = pull;
    g->Speed = speed;
    HAL_GPIO_Init(port, g);
}

static inline int32_t idiv(int32_t n, int32_t d) { return (int32_t)__rt_idivmod(n, d); }
static inline int32_t imod(int32_t n, int32_t d) { return (int32_t)(__rt_idivmod(n, d) >> 32); }

/* ARMCC fplib ordering key: larger key = smaller value (positives mirrored below 0x80..0) */
static inline uint64_t fp_key(double d)
{
    union { double d; uint64_t u; } x = { d };
    return (int64_t)x.u >= 0 ? 0x8000000000000000ull - x.u : x.u;
}
static inline uint32_t fp_keyf(float f)
{
    union { float f; uint32_t u; } x = { f };
    return (int32_t)x.u >= 0 ? 0x80000000u - x.u : x.u;
}
static inline int d_gt(double a, double b) { return fp_key(a) < fp_key(b); }
static inline int d_lt(double a, double b) { return fp_key(a) > fp_key(b); }
static inline double dbits(uint64_t u) { union { uint64_t u; double d; } x = { u }; return x.d; }
static inline float fbits(uint32_t u) { union { uint32_t u; float f; } x = { u }; return x.f; }

/* the exact double constants of the stock literal pools */
#define V2_40  dbits(0x4003333333333333ull)
#define V2_50  dbits(0x4004000000000000ull)
#define V3_47  dbits(0x400bc28f5c28f5c3ull)
#define V3_53  dbits(0x400c3d70a3d70a3dull)
#define V3_59  dbits(0x400cb851eb851eb9ull)
#define V3_65  dbits(0x400d333333333333ull)
#define V3_71  dbits(0x400dae147ae147afull)
#define V3_77  dbits(0x400e28f5c28f5c29ull)
#define V3_81  dbits(0x400e7ae147ae147bull)
#define V3_87  dbits(0x400ef5c28f5c28f5ull)
#define V3_93  dbits(0x400f70a3d70a3d71ull)
#define V3_99  dbits(0x400feb851eb851ebull)
#define D_1E5  dbits(0x40f86a0000000000ull)   /* 100000.0 */
#define D_SHUNT dbits(0x3fa1eb851eb851ecull)  /* 0.035 ohm */
#define F_9_9  fbits(0x411e6666u)             /* 9.9f: "no load / open coil" result */

/* ==========================================================================================
 *  Reset entry, interrupt glue
 * ========================================================================================== */

/* 080009F0: entered from __main after scatter-load. Copies the 48-entry vector table from
 * 0x08000000 to SRAM 0x20000000, points VTOR there, runs app_main (never returns). */
int main(void)
{
    const volatile uint32_t *flash_vectors = (const volatile uint32_t *)0x08000000;
    volatile uint32_t *sram_vectors = (volatile uint32_t *)0x20000000;
    for (uint8_t i = 0; i < 48; i++)
        sram_vectors[i] = flash_vectors[i];
    SCB->VTOR = 0x20000000;
    fn_0800a518();
    return 0;
}

/* 08000E58: ADC bring-up wrapper (calls the ADC/DMA init + calibration). */
void fn_08000e58(void)
{
    fn_08000a24();
}

/* 0800461C: HAL_MspInit -- SYSCFG and PWR clocks on. */
void fn_0800461c(void)
{
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_SYSCFGEN);
    rcc_enable(&RCC->APBENR1, RCC_APBENR1_PWREN);
}

/* 08002538: EXTI lines 0/1: PA0 (slide switch) and PA1. */
void EXTI0_1_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(PIN(0));
    HAL_GPIO_EXTI_IRQHandler(PIN(1));
}

/* 08002548: EXTI line 2: PA2 (draw sensor). */
void EXTI2_3_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(PIN(2));
}

/* 08004260: HAL_GPIO_EXTI_Callback -- records which pin woke the MCU (g_wake_src: PA1 -> 2,
 * PA0 -> 3, PA2 -> 1 when armed for wake, otherwise PA2 is counted as a draw pulse). */
void HAL_GPIO_EXTI_Callback(uint32_t pin)
{
    g_wake_0d4 = 0;
    if (pin == PIN(1)) {
        g_wake_src = 2;
    } else if (pin == PIN(2)) {
        if (g_flags_db & 0x01)
            g_wake_src = 1;
        else
            fn_08006b5c();
    } else if (pin == PIN(0)) {
        g_wake_src = 3;
    }
}

/* 08006A64: LPTIM1 interrupt -> HAL. */
void LPTIM1_IRQHandler(void)
{
    HAL_LPTIM_IRQHandler(hlptim);
}

/* 08001BCA: busy-wait n delay units. */
void delay_loop(uint32_t n)
{
    while (n--)
        delay_unit();
}

/* ==========================================================================================
 *  ADC DMA and battery
 * ========================================================================================== */

/* 08001A98: ADC DMA transfer-complete. Copies the 5-channel scan, derives the ADC LSB from
 * VREFINT (120000 / count = 10 uV per count) and the battery voltage (PB1 is halved by the
 * divider); while drawing, applies the load-dependent low-voltage cut-off. */
void DMA1_Channel1_IRQHandler(void)
{
    HAL_DMA_IRQHandler((void *)HADC_DMA_HANDLE);
    for (uint8_t i = 0; i < 5; i++)
        g_adc[i] = g_adc_buf[i];
    g_adc_lsb_10uv = idiv(ADC_LSB_NUM, g_adc[ADC_VREF]);
    g_vbat_10uv = g_adc[ADC_BATT] * 2 * g_adc_lsb_10uv;
    if (g_flags_d8 & FD8_DRAWING)
        fn_080016f8(CUTOFF_HIGH_LOAD, CUTOFF_MID_LOAD, CUTOFF_LOW_LOAD);
}

/* 080016F8: low-voltage cut-off under load. The threshold depends on the resting voltage
 * (> 3.90 V: th_high, > 3.70 V: th_mid, else th_low). At or below it: heaters off, heater flag
 * cleared, and if still drawing show the low-battery screen (event 8). */
void fn_080016f8(uint32_t th_high, uint32_t th_mid, uint32_t th_low)
{
    uint32_t th;
    if (g_vbat_rest_10uv > REST_HIGH)
        th = th_high;
    else if (g_vbat_rest_10uv > REST_MID)
        th = th_mid;
    else
        th = th_low;
    if (g_vbat_10uv > th)
        return;
    fn_080015f8();
    g_flags_d8 &= ~FD8_HEATER_ON;
    if (g_flags_d8 & FD8_DRAWING) {
        g_ui_event = 8;
        fn_0800aaac();
    }
}

/* 08006400: battery voltage in volts (float) = g_vbat_10uv / 100000. */
float fn_08006400(void)
{
    return fn_08000780(fn_08000570(fn_08000688(g_vbat_10uv), D_1E5));
}

/* 08001620: TIM16 tick -- while not drawing, push the raw PB1 count into the 8-entry history. */
void fn_08001620(void)
{
    if (g_flags_d8 & FD8_DRAWING)
        return;
    if (g_batt_hist_idx > 7)
        g_batt_hist_idx = 0;
    g_batt_hist[g_batt_hist_idx] = g_adc[ADC_BATT];
    g_batt_hist_idx++;
}

/* 08003450: trimmed mean of the PB1 history (sorts it in place). */
uint16_t fn_08003450(void)
{
    return fn_080092e8(g_batt_hist, 8);
}

/* 08000FD4: boot-time battery reading: 1 ms wait, history mean (result unused), volts into
 * g_vbat_v and g_vbat_last_d, then fn_080091ac. */
void fn_08000fd4(void)
{
    fn_08009c20(1);
    (void)fn_08003450();
    g_vbat_v = fn_08006400();
    g_vbat_last_d = fn_08000708(g_vbat_v);
    fn_080091ac();
}

/* one step of the 0..5 bar ladder with hysteresis (shared by fn_08001008 and fn_080017bc) */
static inline void batt_level_step(void)
{
    switch (g_batt_level) {
    case 0:
        if (d_gt(fn_08000708(g_vbat_v), V3_53)) g_batt_level = 1;
        break;
    case 1:
        if (d_gt(fn_08000708(g_vbat_v), V3_65)) g_batt_level = 2;
        else if (d_lt(fn_08000708(g_vbat_v), V3_47)) g_batt_level = 0;
        break;
    case 2:
        if (d_gt(fn_08000708(g_vbat_v), V3_77)) g_batt_level = 3;
        else if (d_lt(fn_08000708(g_vbat_v), V3_59)) g_batt_level = 1;
        break;
    case 3:
        if (d_gt(fn_08000708(g_vbat_v), V3_87)) g_batt_level = 4;
        else if (d_lt(fn_08000708(g_vbat_v), V3_71)) g_batt_level = 2;
        break;
    case 4:
        if (d_gt(fn_08000708(g_vbat_v), V3_99)) g_batt_level = 5;
        else if (d_lt(fn_08000708(g_vbat_v), V3_81)) g_batt_level = 3;
        break;
    case 5:
        if (d_lt(fn_08000708(g_vbat_v), V3_47)) g_batt_level = 0;
        else if (d_lt(fn_08000708(g_vbat_v), V3_93)) g_batt_level = 4;
        break;
    default:
        break;
    }
}

/* 080017BC: battery bar ladder step, no UI side effects. */
void fn_080017bc(void)
{
    batt_level_step();
}

/* 08001008: battery bar ladder step; on a change push the level to the UI when screen 13 is
 * showing, not charging and the UI is not in event 1/2/3/13. Then update the empty flag and
 * clamp the level to 5. */
void fn_08001008(void)
{
    batt_level_step();
    if (g_batt_level != g_batt_level_prev) {
        g_batt_level_prev = g_batt_level;
        if (fn_08003468() && !(g_flags_dd & FDD_CHARGING) && g_ui_event != 1 && g_ui_event != 2 &&
            g_ui_event != 3 && g_ui_event != 13)
            fn_08002074(g_batt_level);
    }
    fn_0800347c();
    if (g_batt_level > 5)
        g_batt_level = 5;
}

/* 08001218: battery sampler state machine (one step per call):
 *   0 idle:   charge-detect every tick, bar ladder with UI; after 1000 ticks -> 3
 *   3 settle: 10 ticks -> 2
 *   2 sample: 8 ticks storing a double sample each, then trimmed mean -> g_vbat_v, plain
 *             ladder step, fn_08007604, -> 1
 *   1 rest:   3 ticks -> 0 */
void fn_08001218(void)
{
    if (g_batt_task_state == 0) {
        g_batt_task_cnt++;
        fn_08003218();
        if (g_batt_task_cnt > BATT_IDLE_TICKS) {
            g_batt_task_state = 3;
            fn_0800154c();
            g_batt_task_cnt = 0;
        }
    } else if (g_batt_task_state == 1) {
        g_batt_task_cnt++;
        if (g_batt_task_cnt > 3) {
            g_batt_task_state = 0;
            g_batt_task_cnt = 0;
        }
    } else if (g_batt_task_state == 3) {
        g_batt_task_cnt++;
        if (g_batt_task_cnt > 10) {
            g_batt_task_state = 2;
            g_batt_task_cnt = 0;
        }
    } else if (g_batt_task_state == 2) {
        if (g_batt_task_cnt > 7) {
            g_vbat_avg_d = fn_08009ee0(g_batt_samples, 2, 8);
            g_vbat_v = fn_08000780(g_vbat_avg_d);
            fn_080017bc();
            g_batt_task_state = 1;
            fn_08007604();
            g_batt_task_cnt = 0;
        } else {
            g_vbat_last_d = fn_08000708(fn_08006400());
            g_batt_samples[g_batt_task_cnt] = g_vbat_last_d;
        }
        g_batt_task_cnt++;
    }
    if (g_batt_task_state == 0)
        fn_08001008();
}

/* 08000F74: battery task tick. While the heater is on (and 1250 ticks after) the sampler is
 * held off; otherwise run it and fn_0800adac. */
void fn_08000f74(void)
{
    if (g_flags_d8 & FD8_HEATER_ON) {
        g_batt_hold = 1;
        g_batt_hold_cnt = 0;
    } else if (g_batt_hold == 1) {
        g_batt_hold_cnt++;
        if (g_batt_hold_cnt > BATT_HOLD_TICKS) {
            g_batt_hold = 0;
            g_batt_hold_cnt = 0;
        }
    } else {
        fn_08001218();
        fn_0800adac();
    }
}

/* 0800154C: entering a measurement while charging with 0x144 set: fn_08009a04 (PA11 low),
 * sampler state 3, 0x144 cleared. */
void fn_0800154c(void)
{
    if (FW_U8(0x20000144) == 1 && (g_flags_dd & FDD_CHARGING)) {
        fn_08009a04();
        g_batt_task_state = 3;
        FW_U8(0x20000144) = 0;
    }
}

/* 08003218: charge detect: PA6 high and PA1 low -> charging flag (dd bit3). */
void fn_08003218(void)
{
    if (HAL_GPIO_ReadPin(GPIOA, PIN(6)) == 1 && HAL_GPIO_ReadPin(GPIOA, PIN(1)) == 0)
        g_flags_dd |= FDD_CHARGING;
    else
        g_flags_dd &= ~FDD_CHARGING;
}

/* 0800347C: battery-empty flag (d8 bit3) = level 0. */
void fn_0800347c(void)
{
    if (g_batt_level < 1)
        g_flags_d8 |= FD8_BATT_EMPTY;
    else
        g_flags_d8 &= ~FD8_BATT_EMPTY;
}

/* 08006AE4: dead-battery flag (da bit6): set at <= 2.4 V, cleared at >= 2.5 V (and then, with
 * no UI event pending, fn_08007b3c). */
void fn_08006ae4(void)
{
    if (!d_lt(fn_08000708(g_vbat_v), V2_50)) {
        if (g_flags_da & 0x40) {
            g_flags_da &= ~0x40;
            if (g_ui_event == 0)
                fn_08007b3c();
        }
    } else if (!d_gt(fn_08000708(g_vbat_v), V2_40)) {
        g_flags_da |= 0x40;
    }
}

/* 08000F0C: PVD on VDD at level 6 (~3.0 V), interrupt on both edges, NVIC PVD priority 0. */
void fn_08000f0c(void)
{
    PWR_PVDTypeDef pvd = { 0, 0, 0, 0 };
    rcc_enable(&RCC->APBENR1, RCC_APBENR1_PWREN);
    pvd.PVDLevel = PWR_PVDLEVEL_6;
    pvd.PVDSource = 0;
    pvd.Mode = PWR_PVD_MODE_IT_RISING_FALLING;
    fn_080046a4(&pvd);
    HAL_NVIC_EnableIRQ(PVD_IRQn);
    HAL_NVIC_SetPriority(PVD_IRQn, 0, 0);
    fn_08004770();
}

/* 080047D8: HAL_PWR_PVDCallback -- VDD below the PVD level while the heater is on: heaters off,
 * heater flag cleared, event 10 + redraw. */
void fn_080047d8(void)
{
    if ((PWR->SR & PWR_SR_PVDO) && (g_flags_d8 & FD8_HEATER_ON)) {
        fn_080015f8();
        g_flags_d8 &= ~FD8_HEATER_ON;
        g_ui_event = 10;
        fn_0800aaac();
    }
}

/* ==========================================================================================
 *  Slide switch, coil sense, draw sensor
 * ========================================================================================== */

/* 08003258: slide switch decode from the PA0 ladder (low < 300, mid 2001..3200, high > 3200),
 * each position debounced (40 / 40 / 20 ticks). */
void fn_08003258(void)
{
    if (g_flags_db & 0x20)
        return;
    if (g_adc[ADC_SWITCH] < SW_LOW_MAX) {
        g_sw_cnt_high = 0;
        g_sw_cnt_mid = 0;
        g_flags_dc &= ~0x80;
        if (g_sw_cnt_low < SW_CNT_CAP)
            g_sw_cnt_low++;
        if (g_sw_cnt_low > 40) {
            if (!(g_flags_dc & 0x40)) {
                g_flags_dc |= 0x40;
                if (!(g_flags_db & 0x80))
                    g_fire_0200 = 0;
                fn_0800753c();
            }
            g_sw_mode_0228 = 1;
            if (g_ui_event == 4) {
                g_ui_event = 7;
                fn_0800aaac();
            } else if (g_ui_event == 0) {
                if (g_switch_pos == 1)
                    fn_0800638c();
            }
            g_switch_pos = 0;
        }
    } else if (g_adc[ADC_SWITCH] > SW_HIGH_MIN) {
        g_sw_cnt_low = 0;
        g_sw_cnt_mid = 0;
        g_flags_dc &= ~0x40;
        if (g_sw_cnt_high < SW_CNT_CAP)
            g_sw_cnt_high++;
        if (g_sw_cnt_high > 40) {
            if (!(g_flags_dc & 0x80)) {
                g_flags_dc |= 0x80;
                if (!(g_flags_db & 0x80))
                    g_fire_0200 = 0;
                fn_0800753c();
            }
            g_sw_mode_0228 = 0;
            if (g_ui_event == 4) {
                g_ui_event = 7;
                fn_0800aaac();
            } else if (g_ui_event == 0) {
                if (g_switch_pos == 0)
                    fn_0800638c();
            }
            g_switch_pos = 1;
        }
    } else if (g_adc[ADC_SWITCH] > SW_MID_MIN) {
        g_sw_cnt_low = 0;
        g_sw_cnt_high = 0;
        g_flags_dc &= ~0x40;
        g_flags_dc &= ~0x80;
        if (g_sw_cnt_mid < SW_CNT_CAP)
            g_sw_cnt_mid++;
        if (g_sw_cnt_mid > 20) {
            g_switch_pos = 2;
            if (g_ui_event == 0) {
                g_ui_event = 5;
                fn_0800aaac();
            }
        }
    }
}

/* 08002760: TIM16 tick -- not drawing but coil sense armed (d9 bit1) and PA3 or PA4 above
 * 1000 counts for more than 30 ticks: system reset. */
void fn_08002760(void)
{
    if (g_flags_d8 & FD8_DRAWING)
        return;
    if (!(g_flags_d9 & 0x02))
        return;
    if (g_adc[ADC_COIL_A] > COIL_SENSE_HIGH || g_adc[ADC_COIL_B] > COIL_SENSE_HIGH) {
        g_coil_fault_cnt++;
        if (g_coil_fault_cnt > 30) {
            g_coil_fault_cnt = 0;
            fn_0800727c();
        }
    }
}

/* 080027BC: 120-tick window: >= 50 PA2 pulses (g_draw_cnt[4]) sets d8 bit1. */
void fn_080027bc(void)
{
    g_draw_cnt[3]++;
    if (g_draw_cnt[3] > 120) {
        g_draw_cnt[3] = 0;
        if (g_draw_cnt[4] >= 50)
            g_flags_d8 |= FD8_DRAWHIT;
        g_draw_cnt[4] = 0;
    }
}

/* 080027F8: 700-tick window on g_draw_cnt[5] (>= 30 sets d8 bit1, also checked every tick). */
void fn_080027f8(void)
{
    g_draw_cnt[2]++;
    if (g_draw_cnt[2] > 700) {
        g_draw_cnt[2] = 0;
        if (g_draw_cnt[5] >= 30)
            g_flags_d8 |= FD8_DRAWHIT;
        g_draw_cnt[5] = 0;
    } else if (g_draw_cnt[5] >= 30) {
        g_flags_d8 |= FD8_DRAWHIT;
    }
}

/* 08006B5C: PA2 (draw sensor) edge: high, still high after a short busy-wait -> count it. */
void fn_08006b5c(void)
{
    if (HAL_GPIO_ReadPin(GPIOA, PIN(2)) == 1) {
        fn_08009c34(2);
        if (HAL_GPIO_ReadPin(GPIOA, PIN(2)) == 1)
            g_draw_cnt[4]++;
    }
}

/* coil resistance: heater on, sample 8 x (PB1, coil sense, LSB) ~100 apart, heater off;
 * V_batt' = 2*mean(PB1)*lsb + 4000, V_coil = 2*mean(sense)*lsb (10 uV units),
 * R = V_coil / ((V_batt' - V_coil) / 0.035 ohm); 9.9 if V_batt' <= V_coil. */
static float coil_measure(int ch, void (*on)(uint32_t), uint32_t settle, void (*off)(void))
{
    uint16_t c[8], s[8], b[8];
    on(1000);                                /* full duty (TIM1 ARR 999) */
    fn_08009c34(settle);
    for (int i = 0; i < 8; i++) {
        if (i != 0 && i != 4)
            fn_08009c34(100);
        b[i] = g_adc[ADC_BATT];
        s[i] = g_adc[ch];
        c[i] = (uint16_t)idiv(ADC_LSB_NUM, g_adc[ADC_VREF]);
    }
    uint32_t mb = fn_080092e8(b, 8);
    uint32_t ms = fn_080092e8(s, 8);
    uint32_t lsb = fn_080092e8(c, 8);
    fn_08009c34(200);
    off();
    uint32_t vb = mb * 2 * lsb + 4000;
    uint32_t vc = ms * 2 * lsb;
    float fb = fn_08000780(fn_08000570(fn_08000688(vb), D_1E5));
    float fc = fn_08000780(fn_08000570(fn_08000688(vc), D_1E5));
    if (fp_keyf(fb) >= fp_keyf(fc))          /* fb <= fc */
        return F_9_9;
    float amps = fn_08000780(fn_08000570(fn_08000708(fn_08000232(fb, fc)), D_SHUNT));
    return fn_080002bc(fc, amps);
}

/* 08006B90: coil A (TIM1 CH1, PA3 sense) resistance in ohms. */
float fn_08006b90(void)
{
    return coil_measure(ADC_COIL_A, fn_08008258, 1000, fn_08009bf4);
}

/* 08006DAC: coil B (TIM1 CH2, PA4 sense) resistance in ohms. */
float fn_08006dac(void)
{
    return coil_measure(ADC_COIL_B, fn_08008274, 800, fn_08009c10);
}

/* ==========================================================================================
 *  Wake EXTIs
 * ========================================================================================== */

/* 08002554: arm the wake EXTIs before STOP: PA1 falling (pull-up), PA2 rising (pull-down),
 * PA0 both edges; pending cleared before and after; EXTI0_1 and EXTI2_3 on at priority 1. */
void exti_sleep_config(void)
{
    GPIO_InitTypeDef g = { 0 };
    EXTI->PR = PIN(0);
    EXTI->PR = PIN(1);
    EXTI->PR = PIN(2);
    gpio_init(GPIOA, &g, PIN(1), GPIO_MODE_IT_FALLING, GPIO_PULLUP, GPIO_SPEED_HIGH);
    gpio_init(GPIOA, &g, PIN(2), GPIO_MODE_IT_RISING, GPIO_PULLDOWN, GPIO_SPEED_HIGH);
    gpio_init(GPIOA, &g, PIN(0), GPIO_MODE_IT_RISING_FALLING, GPIO_NOPULL, GPIO_SPEED_HIGH);
    EXTI->PR = PIN(0);
    EXTI->PR = PIN(1);
    EXTI->PR = PIN(2);
    HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_SetPriority(EXTI0_1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI2_3_IRQn);
    HAL_NVIC_SetPriority(EXTI2_3_IRQn, 1, 0);
}

/* 08001580: disarm the wake EXTIs after STOP: both IRQs off, PA1 input pull-up, PA0 input,
 * PA2 input pull-down. */
void fn_08001580(void)
{
    GPIO_InitTypeDef g = { 0 };
    HAL_NVIC_DisableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_SetPriority(EXTI0_1_IRQn, 1, 0);
    HAL_NVIC_DisableIRQ(EXTI2_3_IRQn);
    HAL_NVIC_SetPriority(EXTI2_3_IRQn, 1, 0);
    gpio_init(GPIOA, &g, PIN(1), GPIO_MODE_INPUT, GPIO_PULLUP, GPIO_SPEED_HIGH);
    gpio_init(GPIOA, &g, PIN(0), GPIO_MODE_INPUT, GPIO_NOPULL, GPIO_SPEED_HIGH);
    gpio_init(GPIOA, &g, PIN(2), GPIO_MODE_INPUT, GPIO_PULLDOWN, GPIO_SPEED_HIGH);
}

/* 080016AC: arm only the PA2 (draw) EXTI, rising edge, pull-down. */
void fn_080016ac(void)
{
    GPIO_InitTypeDef g = { 0 };
    EXTI->PR = PIN(2);
    gpio_init(GPIOA, &g, PIN(2), GPIO_MODE_IT_RISING, GPIO_PULLDOWN, GPIO_SPEED_HIGH);
    EXTI->PR = PIN(2);
    HAL_NVIC_EnableIRQ(EXTI2_3_IRQn);
    HAL_NVIC_SetPriority(EXTI2_3_IRQn, 1, 0);
}

/* 08001BE0: disarm the PA2 EXTI. */
void fn_08001be0(void)
{
    EXTI->PR = PIN(2);
    HAL_NVIC_DisableIRQ(EXTI2_3_IRQn);
}

/* ==========================================================================================
 *  Small state helpers
 * ========================================================================================== */

/* 08001330: fade up: every div-th tick of g_fade_tick, level +1 (max 200), cb(level * 20). */
void fn_08001330(int32_t div, void (*cb)(uint32_t))
{
    if (imod(g_fade_tick, div) != 0)
        return;
    if (g_fade_level < 200)
        g_fade_level++;
    g_fade_out = g_fade_level * 20;
    cb(g_fade_out);
}

/* 08001378: fade down: every div-th tick, level -1 (min 0), cb(level * 20). */
void fn_08001378(int32_t div, void (*cb)(uint32_t))
{
    if (imod(g_fade_tick, div) != 0)
        return;
    if (g_fade_level > 0)
        g_fade_level--;
    g_fade_out = g_fade_level * 20;
    cb(g_fade_out);
}

/* 080013C0: 1 if the n bytes at a and b differ, else 0. */
uint32_t fn_080013c0(const uint8_t *a, const uint8_t *b, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        if (a[i] != b[i])
            return 1;
    return 0;
}

/* 08001480 / 08001498 / 080014A4: clear counters. */
void fn_08001480(void) { FW_U8(0x20000109) = 0; }
void fn_08001498(void) { FW_U32(0x20000134) = 0; }
void fn_080014a4(void) { FW_U16(0x20000130) = 0; }

/* 0800633C / 0800635C: TIM16-tick counters. */
void fn_0800633c(void)
{
    FW_U8(0x20000109)++;
    FW_U8(0x2000010D)++;
}
void fn_0800635c(void) { FW_U8(0x2000010D)++; }

/* 0800343C: flag 0x142 set? */
uint32_t fn_0800343c(void) { return FW_U8(0x20000142) != 0; }

/* 08003468: UI screen 0x151 == 13? */
uint32_t fn_08003468(void) { return FW_U8(0x20000151) == 13; }

/* ==========================================================================================
 *  Watchdog, LPTIM
 * ========================================================================================== */

/* 08006310: IWDG, LSI / 32, reload 4000 (~3.9 s). */
void iwdg_init(void)
{
    HIWDG_INSTANCE = (uint32_t)IWDG;
    HIWDG_PRESCALER = IWDG_PRESCALER_32;
    HIWDG_RELOAD = IWDG_RELOAD;
    if (HAL_IWDG_Init(hiwdg) != HAL_OK)
        Error_Handler();
}

/* 08006A74: LPTIM1 clock on, LSI / 128, IRQ priority 1 enabled (wake timer for STOP). */
void lptim_init(void)
{
    rcc_enable(&RCC->APBENR1, RCC_APBENR1_LPTIMEN);
    HLPTIM_INSTANCE = (uint32_t)LPTIM1;
    HLPTIM_PRESCALER = LPTIM_PRESCALER_DIV128;
    HLPTIM_UPDATE = 0;
    if (HAL_LPTIM_Init(hlptim) != HAL_OK)
        Error_Handler();
    HAL_NVIC_SetPriority(LPTIM1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(LPTIM1_IRQn);
}

/* ==========================================================================================
 *  TFT SPI1: MSP, control pins, TX DMA
 * ========================================================================================== */

/* 080067D0: SPI1 MSP: GPIOA/GPIOB/SPI1/DMA clocks, PB3 (SCK) and PA12 (MOSI) as AF0. */
void spi1_enable_(void)
{
    GPIO_InitTypeDef g = { 0 };
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOAEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOBEN);
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_SPI1EN);
    rcc_enable(&RCC->AHBENR, RCC_AHBENR_DMAEN);
    g.Alternate = 0;
    gpio_init(GPIOB, &g, PIN(3), GPIO_MODE_AF_PP, GPIO_NOPULL, GPIO_SPEED_HIGH);
    g.Pin = PIN(12);
    HAL_GPIO_Init(GPIOA, &g);
}

/* 080066BC: TFT control pins PB4, PB5 and PA15 as push-pull outputs. */
void fn_080066bc(void)
{
    GPIO_InitTypeDef g = { 0 };
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOAEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOBEN);
    gpio_init(GPIOB, &g, PIN(4) | PIN(5), GPIO_MODE_OUTPUT_PP, GPIO_NOPULL, GPIO_SPEED_HIGH);
    g.Pin = PIN(15);
    HAL_GPIO_Init(GPIOA, &g);
}

/* 08006888: TFT SPI1 off for sleep: DMA and SPI de-init, SPI1 reset pulse and clock off,
 * PB3, PA12 and PA15 back to inputs. */
void fn_08006888(void)
{
    GPIO_InitTypeDef g = { 0 };
    HAL_DMA_DeInit(hdma_spi1_tx);
    HAL_SPI_DeInit(hspi1);
    RCC->APBRSTR2 |= RCC_APBRSTR2_SPI1RST;
    RCC->APBRSTR2 &= ~RCC_APBRSTR2_SPI1RST;
    RCC->APBENR2 &= ~RCC_APBENR2_SPI1EN;
    gpio_init(GPIOB, &g, PIN(3), GPIO_MODE_INPUT, GPIO_NOPULL, GPIO_SPEED_HIGH);
    g.Pin = PIN(12);
    HAL_GPIO_Init(GPIOA, &g);
    g.Pin = PIN(15);
    HAL_GPIO_Init(GPIOA, &g);
}

/* 08006448: (re)configure the SPI1 TX DMA (channel 3) for a transfer kind:
 *   0 bytes, fixed source (fill)   1 halfwords, fixed source   2 / 3 bytes, incrementing source
 * then the DMA channel map (SYSCFG CFGR3), link hspi1.hdmatx, DMA1_Channel2_3 IRQ on.
 * Other kinds only de-init the channel. The first two arguments are unused. */
void fn_08006448(uint32_t unused0, uint32_t unused1, uint32_t mode)
{
    volatile uint32_t *h = (volatile uint32_t *)hdma_spi1_tx;
    HAL_DMA_DeInit(hdma_spi1_tx);
    if (mode > 3)
        return;
    h[0] = (uint32_t)DMA1_Channel3;
    h[1] = DMA_MEMORY_TO_PERIPH;
    h[2] = 0;
    h[3] = (mode >= 2) ? DMA_MINC_ENABLE : 0;
    h[4] = (mode == 1) ? DMA_PDATAALIGN_HALFWORD : 0;
    h[5] = (mode == 1) ? DMA_MDATAALIGN_HALFWORD : 0;
    h[6] = 0;
    h[7] = DMA_PRIORITY_VERY_HIGH;
    HAL_DMA_Init(hdma_spi1_tx);
    SYSCFG->CFGR3 = (SYSCFG->CFGR3 & 0xFF000000u) + 0x10400u;
    HSPI1_HDMATX = (uint32_t)hdma_spi1_tx;
    h[9] = (uint32_t)hspi1;
    HAL_NVIC_SetPriority(DMA1_Channel2_3_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel2_3_IRQn);
}
