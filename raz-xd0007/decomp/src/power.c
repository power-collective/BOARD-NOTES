/* REPLACES: adc_init ADC_IRQHandler adc_start adc_nvic_init batt_trimmed_mean batt_hist_push batt_tick batt_init_cold batt_level_update batt_measure batt_level_step adc_clock_init batt_read_volts batt_dead_check power_poll batt_level_reseed batt_init_wake batt_level_from_volts chg_anim_step chg_measure_soon chg_disable chg_pin_float chg_pin_drive_low chg_enable power_tick_set juice_level_index batt_revive_redraw ui_anim_reset */

/*
 * power.c -- ADC, battery voltage, battery gauge (0..10 bars), charger control.
 *
 * ADC: injected group of 3, software trigger, sample time 182.5 cycles, JENDC interrupt
 *   rank1 ch1  PA1  battery via divider          -> g_adc_batt_raw  (0x20000034)
 *   rank2 ch8  PB0  coil-node sense tap          -> g_adc_coil_raw  (0x20000036)
 *   rank3 ch13 VREFINT (nominal 1.21 V assumed)  -> g_adc_vref_raw  (0x20000038)
 *   The regular group (3 x ch0, continuous) only paces the auto-injected sequence; it is never read.
 *   ADC_IRQHandler computes   lsb[10 uV] = 121000 / vref_raw
 *                             batt[10 uV] = 2 * batt_raw * lsb      (divider taken as exactly 2)
 *   so the battery value is ratiometric to VREFINT and independent of VDDA.
 *   g_batt_v (float, volts) = batt / 100000.0.
 *
 * Charger: PB2 input (pull-up) is low while charging; PC14 is the charger enable: driven low =
 *   charging allowed, switched to floating input = charging stopped (external pull-up).
 *   While charging, every ~3000 power ticks the charger is stopped for 4 ticks, the battery is sampled
 *   and the mean of samples 3 and 4 (after it settles) feeds the gauge.
 */
#include "n32g031.h"
#include "power.h"

/* ---- other modules / library --------------------------------------------------------------- */
extern void ADC_StartCalibration(ADC_Module *ADCx);
extern uint32_t ADC_GetCalibrationStatus(ADC_Module *ADCx);
extern int __aeabi_idivmod(int num, int den);   /* r0 = quotient (ARMCC: x/0 behaviour kept) */
extern unsigned __aeabi_uidivmod(unsigned num, unsigned den);  /* r0 = quotient */
extern void delay_loop(uint32_t ms);           /* delay */
extern void wait_ms(uint32_t ticks);        /* delay on 0x200000B8 down-counter */
extern uint32_t adc_filtered_sample(void);
extern uint32_t lcd_is_ready(void);              /* UI on main screen (0x20000077 == 13) */
extern void batt_update_empty_flag(void);                  /* 0x2000007F bit3 = battery empty */
extern void ui_draw_battery_icon(uint8_t level);         /* draw battery icon */
extern void heater_off(void);                  /* heater off */
extern void led_breathe_from_on(void);
extern void ui_enter_screen(void);
extern void led_solid_on(void);
extern void lcd_draw_xflash(int x, int y, int w, int h, uint32_t addr);   /* draw flash image */
extern void backlight_wake(void);
extern const img_desc_t ui_juice_icons[];           /* 7 juice-level images, 72 x 72 */
extern const img_desc_t ui_backgrounds[];           /* [0] = full-screen 80 x 160 background */


/* Double compares go through the stock __aeabi_cdcmple (libgcc's __aeabi_dcmp* would drag in a
 * second copy of the cdcmple helpers and clash at link time). Same IEEE semantics as stock:
 * every compare is false when an operand is NaN. */
static inline int d_lt(double a, double b)
{
    register double ra __asm__("r0") = a;
    register double rb __asm__("r2") = b;
    int r;
    __asm__ volatile("bl __aeabi_cdcmple\n\t"
                     "bhs 1f\n\t"
                     "movs %[r], #1\n\t"
                     "b 2f\n"
                     "1:\tmovs %[r], #0\n"
                     "2:"
                     : [r] "=l"(r), "+r"(ra), "+r"(rb) : : "ip", "lr", "cc");
    return r;
}
static inline int d_le(double a, double b)
{
    register double ra __asm__("r0") = a;
    register double rb __asm__("r2") = b;
    int r;
    __asm__ volatile("bl __aeabi_cdcmple\n\t"
                     "bhi 1f\n\t"
                     "movs %[r], #1\n\t"
                     "b 2f\n"
                     "1:\tmovs %[r], #0\n"
                     "2:"
                     : [r] "=l"(r), "+r"(ra), "+r"(rb) : : "ip", "lr", "cc");
    return r;
}
#define D_LT(a, b)  d_lt((double)(a), (b))
#define D_LE(a, b)  d_le((double)(a), (b))
#define D_GT(a, b)  d_lt((b), (double)(a))
#define D_GE(a, b)  d_le((b), (double)(a))

/* Stack-frame padding: these functions reach the display code, which hands addresses of stack
 * buffers to the DMA; keeping the frame size equal to stock keeps those addresses identical in the
 * equivalence test. No functional effect. */
#define FRAME_CLOBBER(...)  __asm__ volatile("" ::: __VA_ARGS__)

#define GPIOB_PB2_HIGH()  (GPIOB->PID & CHG_STAT_PIN)

/* adc_init -> adc_init: ADC block set-up (injected ch1/ch8/ch13), enable, wait ready, calibrate. */
void adc_init(void)
{
    adc_init_armcc_t s;
    s.MultiChEn = 1;
    s.ContinueConvEn = 1;
    s.ExtTrigSelect = ADC_EXT_TRIGCONV_NONE;
    s.DatAlign = ADC_DAT_ALIGN_R;
    s.ChsNumber = 3;
    ADC_Init(ADC, (ADC_InitType *)&s);
    ADC_ConfigInjectedSequencerLength(ADC, 3);
    ADC_ConfigInjectedChannel(ADC, ADC_CH_1_PA1, 1, ADC_SAMP_TIME_182CYCLES5);
    ADC_ConfigInjectedChannel(ADC, ADC_CH_8_PB0, 2, ADC_SAMP_TIME_182CYCLES5);
    ADC_ConfigInjectedChannel(ADC, ADC_CH_VREFINT, 3, ADC_SAMP_TIME_182CYCLES5);
    ADC_ConfigExternalTrigInjectedConv(ADC, ADC_EXT_TRIG_INJ_CONV_NONE);
    ADC_EnableVrefint(ENABLE);
    ADC_ConfigInt(ADC, ADC_INT_JENDC, ENABLE);
    ADC_EnableAutoInjectedConv(ADC, ENABLE);
    ADC_Enable(ADC, ENABLE);
    delay_loop(200);
    while (ADC_GetFlagStatusNew(ADC, ADC_FLAG_RDY) == 0)
        ;
    while (ADC_GetFlagStatusNew(ADC, ADC_FLAG_PD_RDY) != 0)
        ;
    ADC_StartCalibration(ADC);
    while (ADC_GetCalibrationStatus(ADC) != 0)
        ;
}

/* Under-load cut-off: stop the heater, flag low battery (UI mode 5). */
static void adc_lowbatt_cutoff(void)
{
    heater_off();
    g_flags7f &= ~0x20;
    if ((GPIOB->PID & CHG_STAT_PIN) == 0)
        led_breathe_from_on();
    g_ui_screen = 5;
    ui_enter_screen();
}

/* ADC_IRQHandler -> adc_irq: JENDC: store the three injected results, compute LSB and battery
 * voltage (10 uV units). While firing (0x2000007F bit4) cut the draw if the loaded battery falls
 * to 3.05 / 2.90 / 2.85 V, chosen by the resting voltage measured before the draw (> 3.90 V,
 * > 3.70 V, else). */
void ADC_IRQHandler(void)
{
    uint32_t lim;
    if (ADC_GetIntStatus(ADC, ADC_INT_JENDC) != SET)
        return;
    ADC_ClearIntPendingBit(ADC, ADC_INT_JENDC);
    g_adc_batt_raw = ADC_GetInjectedConversionDat(ADC, ADC_INJ_CH_1);
    g_adc_coil_raw = ADC_GetInjectedConversionDat(ADC, ADC_INJ_CH_2);
    g_adc_vref_raw = ADC_GetInjectedConversionDat(ADC, ADC_INJ_CH_3);
    g_adc_lsb_10uv = __aeabi_idivmod(121000, g_adc_vref_raw);
    g_batt_10uv = (uint32_t)(g_adc_batt_raw << 1) * (uint32_t)g_adc_lsb_10uv;
    if (!(g_flags7f & 0x10))
        return;
    if (g_batt_rest_10uv > 390000)
        lim = 305000;
    else if (g_batt_rest_10uv > 370000)
        lim = 290000;
    else
        lim = 285000;
    if (g_batt_10uv <= lim)
        adc_lowbatt_cutoff();
}

/* adc_start -> adc_start: clocks, NVIC, ADC init, software-start the injected group. */
void adc_start(void)
{
    extern void adc_clock_init(void);
    extern void adc_nvic_init(void);
    adc_clock_init();
    adc_nvic_init();
    adc_init();
    ADC_EnableSoftwareStartInjectedConv(ADC, ENABLE);
}

/* adc_nvic_init -> adc_nvic_init: enable ADC_IRQn (21) at priority 0. */
void adc_nvic_init(void)
{
    nvic_init_armcc_t n;
    n.NVIC_IRQChannel = ADC_IRQn;
    n.NVIC_IRQChannelPriority = 0;
    n.NVIC_IRQChannelCmd = 1;
    NVIC_Init((NVIC_InitType *)&n);
}

/* batt_trimmed_mean -> batt_trimmed_mean: bubble-sort a[0..n-1] ascending in place, return the mean of
 * a[trim .. n-trim-1]. Loop counters are u8 as in stock. */
double batt_trimmed_mean(double *a, int n, int trim)
{
    uint8_t i, j;
    int k;
    double sum;
    for (i = 0; i < n; i = (uint8_t)(i + 1))
        for (j = 0; n - 1 - i > j; j = (uint8_t)(j + 1))
            if (D_GT(a[j], a[j + 1])) {
                double t = a[j];
                a[j] = a[j + 1];
                a[j + 1] = t;
            }
    sum = 0.0;
    for (k = trim; n - trim > k; k = (uint8_t)(k + 1))
        sum = a[k] + sum;
    return sum / (double)(n - trim * 2);
}

/* batt_hist_push -> batt_hist_push: append the latest sample to the 12-entry history; when full,
 * restart, mark the filtered value valid (0x2000007F bit2) and store the trimmed mean (drop
 * 2 lowest + 2 highest) as double and as g_batt_v. */
void batt_hist_push(void)
{
    if (g_batt_hist_idx < 12) {
        double v = g_batt_sample;
        g_batt_hist[g_batt_hist_idx] = v;
        g_batt_hist_idx = (uint8_t)(g_batt_hist_idx + 1);
    } else {
        g_batt_hist_idx = 0;
        g_flags7f = (g_flags7f & ~4) + 4;
        g_batt_filtered = batt_trimmed_mean((double *)g_batt_hist, 12, 2);
        g_batt_v = (float)g_batt_filtered;
    }
}

/* batt_tick -> batt_tick: gauge tick. A draw (0x2000007F bit5) freezes the gauge; after the
 * draw it stays frozen for 1250 ticks (battery recovery). Otherwise count idle ticks up to 10000
 * (then keep a copy of the level in 0x20000139) and run the measurement. */
void batt_tick(void)
{
    extern void batt_measure(void);
    if (g_flags7f & 0x20) {
        g_post_fire_hold = 1;
        g_post_fire_cnt = 0;
        g_idle_cnt = 0;
    } else if (g_post_fire_hold == 1) {
        g_post_fire_cnt = (uint16_t)(g_post_fire_cnt + 1);
        if (g_post_fire_cnt > 1250) {
            g_post_fire_hold = 0;
            g_post_fire_cnt = 0;
        }
    } else {
        if (g_idle_cnt < 10000)
            g_idle_cnt = (uint16_t)(g_idle_cnt + 1);
        else
            g_batt_level_saved = g_batt_level;
        batt_measure();
    }
}

/* batt_init_cold -> batt_init_cold: first battery reading at power-up, set the level directly. */
void batt_init_cold(void)
{
    extern float batt_read_volts(void);
    extern void batt_level_from_volts(void);
    wait_ms(1);
    (void)adc_filtered_sample();
    g_batt_v = batt_read_volts();
    g_batt_sample = (double)g_batt_v;
    batt_level_from_volts();
}

/* Gauge hysteresis thresholds (volts, as read by the firmware: x2 divider assumed).
 * Level s goes up to s+1 when V > UP[s], down to s-1 when V < DN[s]. */
static const double batt_up[10] = { 3.42, 3.52, 3.62, 3.67, 3.72, 3.77, 3.82, 3.87, 3.92, 3.97 };
static const double batt_dn[10] = { 0.0,  3.38, 3.48, 3.58, 3.63, 3.68, 3.73, 3.78, 3.83, 3.88 };

/* batt_level_step -> batt_level_step: one hysteresis step of the 0..10 level from g_batt_v.
 * Level 0 only rises while charging (PB2 low). Level 10 falls to 9 below 3.93 V and straight
 * to 0 below 3.38 V. */
void batt_level_step(void)
{
    uint8_t s = g_batt_level;
    if (s == 0) {
        if (D_GT(g_batt_v, batt_up[0]) && !GPIOB_PB2_HIGH())
            g_batt_level = 1;
    } else if (s <= 9) {
        if (D_GT(g_batt_v, batt_up[s]))
            g_batt_level = (uint8_t)(s + 1);
        else if (D_LT(g_batt_v, batt_dn[s]))
            g_batt_level = (uint8_t)(s - 1);
    } else if (s == 10) {
        if (D_LT(g_batt_v, 3.38))
            g_batt_level = 0;
        else if (D_LT(g_batt_v, 3.93))
            g_batt_level = 9;
    }
}

/* batt_level_update -> batt_level_update: level step, then on a change redraw the battery icon if on
 * the main screen, not charging and UI mode not 1/2/3/10; update the empty flag; clamp to 10. */
void batt_level_update(void)
{
    FRAME_CLOBBER("r5", "r6");          /* stock frame: push {r4-r6,lr} */
    batt_level_step();
    if (g_batt_level != g_batt_level_shown) {
        g_batt_level_shown = g_batt_level;
        if (lcd_is_ready() != 0 && GPIOB_PB2_HIGH() && g_ui_screen != 1 && g_ui_screen != 2 &&
            g_ui_screen != 3 && g_ui_screen != 10)
            ui_draw_battery_icon(g_batt_level);
    }
    batt_update_empty_flag();
    if (g_batt_level > 10)
        g_batt_level = 10;
}

/* batt_measure -> batt_measure: one battery measurement.
 * Not charging (PB2 high): sample into the 12-entry history (trimmed mean every 12 ticks).
 * Charging (PB2 low): count 3000 ticks with the charger on, then stop the charger (PC14 Hi-Z),
 * take samples at ticks 0..3, use mean(sample2, sample3) as the rested voltage, step the level,
 * re-enable the charger. g_batt_v = filtered value once valid, else the latest sample. */
void batt_measure(void)
{
    extern float batt_read_volts(void);
    extern void chg_disable(void);
    extern void chg_enable(void);
    volatile uint32_t pad[2] __attribute__((unused)); /* stock frame: push {r1-r7,lr} = 32 bytes */
    pad[0] = 0;
    FRAME_CLOBBER("r4", "r5", "r6", "r7");
    if (!GPIOB_PB2_HIGH()) {
        if (!(g_flags80 & 1)) {
            g_flags80 = (g_flags80 & ~1) + 1;
            g_chg_meas_cnt = 0;
        }
        if (g_chg_meas_state == 0) {
            g_chg_meas_cnt = g_chg_meas_cnt + 1;
            if (g_chg_meas_cnt > 3000) {
                g_chg_meas_state = 1;
                chg_disable();
                g_chg_meas_cnt = 0;
            }
        } else if (g_chg_meas_state == 1) {
            if (g_chg_meas_cnt > 3) {
                g_batt_filtered = (g_batt_hist[2] + g_batt_hist[3]) / 2.0;
                g_batt_v = (float)g_batt_filtered;
                batt_level_step();
                g_chg_meas_state = 0;
                chg_enable();
                g_chg_meas_cnt = 0;
            } else {
                double v;
                (void)adc_filtered_sample();
                g_batt_sample = (double)batt_read_volts();
                v = g_batt_sample;
                g_batt_hist[g_chg_meas_cnt] = v;
            }
            g_chg_meas_cnt = g_chg_meas_cnt + 1;
        }
    } else {
        (void)adc_filtered_sample();
        g_batt_sample = (double)batt_read_volts();
        batt_hist_push();
    }
    if (g_flags7f & 4)
        g_batt_v = (float)g_batt_filtered;
    else if (!(g_flags7f & 4))
        g_batt_v = (float)g_batt_sample;
    batt_level_update();
}

/* adc_clock_init -> adc_clock_init: AHB clocks DMA+ADC; ADC clock = HCLK/6 (8 MHz); ADC 1 MHz
 * timing clock = HSI/8. */
void adc_clock_init(void)
{
    RCC_EnableAHBPeriphClk(RCC_AHB_PERIPH_DMA | RCC_AHB_PERIPH_ADC, ENABLE);
    ADC_ConfigClk(ADC_CTRL3_CKMOD_AHB, RCC_ADCHCLK_DIV6);
    RCC_ConfigAdc1mClk(RCC_ADC1MCLK_SRC_HSI, RCC_ADC1MCLK_DIV8);
}

/* batt_read_volts -> batt_read_volts: battery voltage in volts (float) from the 10 uV value. */
float batt_read_volts(void)
{
    volatile float f = (float)((double)g_batt_10uv / 100000.0);
    return f;
}

/* batt_dead_check -> batt_dead_check: 0x20000081 bit6 = battery critically low: set at
 * V <= 2.4 V, cleared at V >= 2.5 V (then the main screen is redrawn). */
void batt_dead_check(void)
{
    extern void batt_revive_redraw(void);
    FRAME_CLOBBER("r5", "r6");          /* stock frame: push {r4-r6,lr} */
    if (D_GE(g_batt_v, 2.5)) {
        if (g_flags81 & 0x40) {
            g_flags81 &= ~0x40;
            batt_revive_redraw();
        }
    } else if (D_LE(g_batt_v, 2.4)) {
        g_flags81 = (g_flags81 & ~0x40) + 0x40;
    }
}

/* power_poll -> power_poll: main-loop hook; runs the gauge tick when the TIM6 ISR set the flag. */
void power_poll(void)
{
    if (g_power_tick == 1) {
        g_power_tick = 0;
        batt_tick();
        batt_dead_check();
    }
}

/* batt_level_reseed -> batt_level_init_if: re-seed the level (wake-up) unless it is 0 and not charging. */
void batt_level_reseed(void)
{
    extern void batt_level_from_volts(void);
    if (g_batt_level != 0) {
        batt_level_from_volts();
    } else if (!GPIOB_PB2_HIGH()) {
        batt_level_from_volts();
    }
}

/* batt_init_wake -> batt_init_wake: battery reading after wake-up, conditional level re-seed. */
void batt_init_wake(void)
{
    wait_ms(1);
    (void)adc_filtered_sample();
    g_batt_v = batt_read_volts();
    g_batt_sample = (double)g_batt_v;
    batt_level_reseed();
}

/* batt_level_from_volts -> batt_level_from_volts: level straight from g_batt_v (no hysteresis):
 * >=3.95 10, >=3.90 9, >=3.85 8, >=3.80 7, >=3.75 6, >=3.70 5, >=3.65 4, >=3.60 3, >=3.50 2,
 * >3.40 1, else 0. */
static const double batt_seed[9] = { 3.95, 3.9, 3.85, 3.8, 3.75, 3.7, 3.65, 3.6, 3.5 };
void batt_level_from_volts(void)
{
    int i;
    for (i = 0; i < 9; i++)
        if (D_GE(g_batt_v, batt_seed[i])) {
            g_batt_level = (uint8_t)(10 - i);
            return;
        }
    if (D_GT(g_batt_v, 3.4))
        g_batt_level = 1;
    else if (D_LE(g_batt_v, 3.4))
        g_batt_level = 0;
}

/* chg_anim_step -> chg_anim_step: charging animation: the bar count climbs from the current level
 * to 10 and restarts. At level 10 with V > 4.06 V the battery counts as full (0x20000081 bit5). */
void chg_anim_step(void)
{
    if (g_chg_anim_step < 10) {
        g_chg_anim_step = (uint8_t)(g_chg_anim_step + 1);
    } else if (g_batt_level == 10) {
        if (D_GT(g_batt_v, 4.06)) {
            g_chg_anim_step = g_batt_level;
            led_solid_on();
            g_flags81 = (g_flags81 & ~0x20) + 0x20;
        } else {
            g_chg_anim_step = (uint8_t)(g_batt_level - 1);
        }
    } else {
        g_chg_anim_step = g_batt_level;
    }
}

/* chg_measure_soon -> chg_measure_soon: if charging, schedule the charger-off measurement 10 ticks
 * from now. */
void chg_measure_soon(void)
{
    if (!GPIOB_PB2_HIGH()) {
        g_chg_meas_cnt = 2990;
        g_chg_meas_state = 0;
    }
}

/* chg_disable -> chg_disable: if the charger is enabled and USB charging (PB2 low): PC14 to
 * floating input (charger off). */
void chg_disable(void)
{
    extern void chg_pin_float(void);
    if (g_chg_pc14_low == 1 && !GPIOB_PB2_HIGH()) {
        chg_pin_float();
        g_chg_pc14_low = 0;
    }
}

/* chg_pin_float -> chg_pin_float: PC14 input, no pull. */
void chg_pin_float(void)
{
    GPIO_InitType g;
    GPIO_InitStruct(&g);
    g.Pin = CHG_EN_PIN;
    g.GPIO_Speed = 0;
    g.GPIO_Pull = GPIO_NO_PULL;
    g.GPIO_Mode = GPIO_MODE_INPUT;
    GPIO_InitPeripheral(GPIOC, &g);
}

/* chg_pin_drive_low -> chg_pin_drive_low: PC14 push-pull output, low (charger on). */
void chg_pin_drive_low(void)
{
    GPIO_InitType g;
    GPIO_InitStruct(&g);
    g.Pin = CHG_EN_PIN;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOC, &g);
    GPIO_ResetBits(GPIOC, CHG_EN_PIN);
}

/* chg_enable -> chg_enable: PC14 low (charger on) if not already. */
void chg_enable(void)
{
    extern void chg_pin_drive_low(void);
    if (g_chg_pc14_low == 0) {
        chg_pin_drive_low();
        g_chg_pc14_low = 1;
    }
}

/* power_tick_set -> power_tick_set: called by the TIM6 ISR with 1. */
void power_tick_set(uint8_t v)
{
    g_power_tick = v;
}

/* juice_level_index -> juice_level_index: 0..6 image index from the usage counter at 0x20000158
 * (0 when >= 228000, else 6 - count / 38000). */
uint8_t juice_level_index(void)
{
    if (g_usage_cs >= 228000)
        return 0;
    return (uint8_t)(6 - __aeabi_uidivmod(g_usage_cs, 38000));
}

/* batt_revive_redraw -> batt_revive_redraw: battery back above 2.5 V: redraw background, battery icon
 * and juice gauge, then backlight_wake. */
void batt_revive_redraw(void)
{
    extern void ui_anim_reset(void);
    uint8_t idx;
    ui_anim_reset();
    lcd_draw_xflash(0, 0, 80, 160, ui_backgrounds[0].addr);
    ui_draw_battery_icon(g_batt_level);
    idx = juice_level_index();
    lcd_draw_xflash(4, 82, 72, 72, ui_juice_icons[idx].addr);
    backlight_wake();
}

/* ui_anim_reset -> ui_anim_reset: clear 0x2000005E (u8) and 0x20000132 (u16). */
void ui_anim_reset(void)
{
    g_backlight_level = 0;
    g_backlight_ccr = 0;
}
