/* REPLACES: fnm1_08000a64 ADC_IRQHandler adc_start adc_nvic_init fnm1_08001224 fnm1_080016e8 adc_clock_init batt_read_volts chg_enable fnm1_08001544 fnm1_080062f4 fnm1_08006324 fnm1_08007af8 fnm1_08004c20 */

/*
 * power.c -- ADC, battery voltage, battery gauge (levels 0..6), charger control, sleep pin parking.
 *
 * ADC (ADC clock HCLK/6 = 8 MHz): injected group of 4, software start + auto-injected behind a
 *   continuous regular group, sample time 120.5 cycles, JENDC interrupt (priority 0):
 *   rank1 ch1  PA1  TV1 coil-1 sense           -> 0x20000034
 *   rank2 ch2  PA2  TV2 coil-2 sense           -> 0x20000036
 *   rank3 ch10 (PB2 in the vendor channel map)  battery via a /2 divider -> 0x20000038
 *   rank4 ch13 VREFINT (taken as 1.21 V)       -> 0x2000003A
 *   ADC_IRQHandler: lsb[10 uV] = 121000 / vref_raw;  batt[10 uV] = 2 * batt_raw * lsb  (0x20000120)
 *   batt_read_volts() = batt / 100000.0 (float volts).
 *
 * Charger: PB1 input = CHRG, low while charging. PB0 output = ISET: low = charging on, high = off.
 *   While charging the gauge pauses the charger every 1100 ticks for 4 ticks and uses the mean of
 *   the 3rd and 4th paused samples (fnm1_08001224).
 *
 * Gauge: 7 levels 0..6 with hysteresis (fnm1_080016e8). Level 6 at >= 4.12 V sets "full" (0x1B bit5).
 */
#include "n32g031.h"
#include "power.h"
#include "stale.h"

/* ---- other modules / MicroLIB / vendor (asm) ----------------------------------------------- */
extern int   fw_idiv(int num, int den) __asm__("fnm1_08000120");           /* __aeabi_idiv (MicroLIB)   */
extern float fw_fadd(float a, float b) __asm__("fnm1_08000148");           /* __aeabi_fadd (MicroLIB)   */
extern float fw_fdiv(float a, float b) __asm__("fnm1_08000274");           /* __aeabi_fdiv (MicroLIB)   */
extern void  fw_ADC_ClearIntPendingBit(ADC_Module *adc, uint16_t it) __asm__("fnm1_08000932");
extern void  fw_ADC_StartCalibration(ADC_Module *adc) __asm__("fnm1_08000eac");   /* CTRL2 |= 4 */
extern uint32_t ADC_GetCalibrationStatus(ADC_Module *ADCx);
extern void  delay_loop(uint32_t n);
extern void  ui_enter_screen(void);
extern void  fnm1_080015dc(void);          /* fire.c heater_all_off: both gates off + chg_enable   */
extern void  fnm1_08000f8c(void);          /* ui: gauge update / battery-icon redraw (not charging) */
extern void  lcd_spi_shutdown(void);
extern void  flash_spi_power_down(void);

/*
 * Double compares go through the stock MicroLIB flag-setting helpers exactly as the original:
 * gcc's own comparisons would pull libgcc's _arm_cmpdf2.o, which redefines __aeabi_cdcmple etc.
 * FW_DCMP(name, helper, cc) = "condition cc holds after helper(a, b)".
 */
#define FW_DCMP(name, helper, cc)                                                              \
    static inline __attribute__((always_inline)) int name(double a, double b)                  \
    {                                                                                          \
        register double ra __asm__("r0") = a;                                                  \
        register double rb __asm__("r2") = b;                                                  \
        int res;                                                                               \
        __asm__ volatile("bl " helper "\n\tb" cc " 1f\n\tmovs %0, #0\n\tb 2f\n1:\n\tmovs %0, #1\n2:" \
                         : "=&l"(res), "+r"(ra), "+r"(rb) : : "r12", "lr", "cc");             \
        return res;                                                                            \
    }
FW_DCMP(d_gt, "__aeabi_cdrcmple", "lo")   /* a > b  (ordered)  */
FW_DCMP(d_lt, "__aeabi_cdcmple", "lo")    /* a < b  (ordered)  */
FW_DCMP(d_ge, "__aeabi_cdrcmple", "ls")   /* a >= b (ordered)  */

#define ADC1  ((ADC_Module *)0x40020800)

/* fnm1_08000a64 -> adc_init: 4-channel injected group (ch1, ch2, ch10, ch13), 120.5-cycle samples,
 * Vrefint on, JENDC interrupt, auto-injection, enable, wait RDY / !PD_RDY, calibrate. */
void fnm1_08000a64(void)
{
    adc_init_armcc_t s;
    s.MultiChEn = 1;
    s.ContinueConvEn = 1;
    s.ExtTrigSelect = 0x000E0000;                 /* ADC_EXT_TRIGCONV_NONE */
    s.DatAlign = 0;                               /* right */
    s.ChsNumber = 4;
    ADC_Init(ADC1, (ADC_InitType *)&s);
    ADC_ConfigInjectedSequencerLength(ADC1, 4);
    ADC_ConfigInjectedChannel(ADC1, 1, 1, 9);     /* PA1 TV1, 120.5 cycles */
    ADC_ConfigInjectedChannel(ADC1, 2, 2, 9);     /* PA2 TV2 */
    ADC_ConfigInjectedChannel(ADC1, 10, 3, 9);    /* battery divider */
    ADC_ConfigInjectedChannel(ADC1, 13, 4, 9);    /* VREFINT */
    ADC_ConfigExternalTrigInjectedConv(ADC1, 0x7000);   /* ADC_EXT_TRIG_INJ_CONV_NONE */
    ADC_EnableVrefint(ENABLE);
    ADC_ConfigInt(ADC1, 0x480, ENABLE);           /* ADC_INT_JENDC */
    ADC_EnableAutoInjectedConv(ADC1, ENABLE);
    ADC_Enable(ADC1, ENABLE);
    delay_loop(200);
    while (ADC_GetFlagStatusNew(ADC1, 0x20) == 0)       /* ADC_FLAG_RDY */
        ;
    while (ADC_GetFlagStatusNew(ADC1, 0x40) != 0)       /* ADC_FLAG_PD_RDY */
        ;
    fw_ADC_StartCalibration(ADC1);
    while (ADC_GetCalibrationStatus(ADC1) != 0)
        ;
}

/* ADC_IRQHandler: JENDC: store the 4 injected results, LSB = 121000 / vref, battery = 2 * raw * LSB
 * (10 uV). While a draw is handled (0x19 bit4) cut both heaters when the loaded battery drops to the
 * limit picked from the resting voltage 0x20000044 and the coil mode 0x20000140:
 *     rest > 3.90 V: 3.10 V (single) / 3.15 V (dual);  rest > 3.70 V: 3.00 / 2.90 V;  else 2.90 / 2.85 V.
 * Cut-off: heaters off, 0x19 bit5 clear, firing screen (3) -> screen 8. */
void ADC_IRQHandler(void)
{
    uint32_t lim;
    if (ADC_GetIntStatus(ADC1, 0x480) != SET)
        return;
    fw_ADC_ClearIntPendingBit(ADC1, 0x480);
    g_adc_tv1_raw = ADC_GetInjectedConversionDat(ADC1, 0x18);
    g_adc_tv2_raw = ADC_GetInjectedConversionDat(ADC1, 0x1C);
    g_adc_batt_raw = ADC_GetInjectedConversionDat(ADC1, 0x20);
    g_adc_vref_raw = ADC_GetInjectedConversionDat(ADC1, 0x24);
    g_adc_lsb_10uv = fw_idiv(121000, g_adc_vref_raw);
    g_batt_10uv = (uint32_t)(g_adc_batt_raw << 1) * (uint32_t)g_adc_lsb_10uv;
    if (!(g_flags19 & F19_DRAW))
        return;
    if (g_coil_mode == 0) {
        if (g_batt_rest_10uv > 390000)
            lim = 310000;
        else if (g_batt_rest_10uv > 370000)
            lim = 300000;
        else
            lim = 290000;
    } else {
        if (g_batt_rest_10uv > 390000)
            lim = 315000;
        else if (g_batt_rest_10uv > 370000)
            lim = 290000;
        else
            lim = 285000;
    }
    if (g_batt_10uv > lim)
        return;
    fnm1_080015dc();
    g_flags19 &= ~F19_FIRING;
    if (g_ui_screen == 3) {
        g_ui_screen = 8;
        ui_enter_screen();
    }
}

/* adc_start: clocks, NVIC, ADC init, software-start the injected group. */
void adc_start(void)
{
    adc_clock_init();
    adc_nvic_init();
    fnm1_08000a64();
    ADC_EnableSoftwareStartInjectedConv(ADC1, ENABLE);
}

/* adc_nvic_init: ADC_IRQn (21), priority 0, enable. */
void adc_nvic_init(void)
{
    nvic_init_armcc_t n;
    n.NVIC_IRQChannel = 21;
    n.NVIC_IRQChannelPriority = 0;
    n.NVIC_IRQChannelCmd = 1;
    NVIC_Init((NVIC_InitType *)&n);
}

/* fnm1_08001224 -> batt_chg_measure_tick (gauge tick while charging, called by fnm1_08000eb8):
 *   state 0: count; after > 1100 ticks pause the charger (chg_disable), state 1.
 *   state 1: ticks 0..3 sample the battery into [cnt]; at tick 4 rested V = (s[2] + s[3]) / 2 (float),
 *            -> g_batt_v, gauge step, charger back on, state 0 (count restarts at 1).
 *   In state 0 (also right after the pause ends) the UI gauge update fnm1_08000f8c runs. */
void fnm1_08001224(void)
{
    if (g_chg_meas_state == 0) {
        g_chg_meas_cnt = g_chg_meas_cnt + 1;
        if (g_chg_meas_cnt > 1100) {
            g_chg_meas_state = 1;
            fnm1_08001544();
            g_chg_meas_cnt = 0;
        }
    } else if (g_chg_meas_state == 1) {
        if (g_chg_meas_cnt > 3) {
            float s3 = g_chg_samples[3];
            float s2 = g_chg_samples[2];
            g_chg_rested_v = fw_fdiv(fw_fadd(s2, s3), 2.0f);
            g_batt_v = g_chg_rested_v;
            fnm1_080016e8();
            g_chg_meas_state = 0;
            chg_enable();
            g_chg_meas_cnt = 0;
        } else {
            g_chg_sample = batt_read_volts();
            g_chg_samples[g_chg_meas_cnt] = g_chg_sample;
        }
        g_chg_meas_cnt = g_chg_meas_cnt + 1;
    }
    if (g_chg_meas_state == 0)
        fnm1_08000f8c();
}

/* fnm1_080016e8 -> batt_level_step: one hysteresis step of the 0..6 gauge level from g_batt_v.
 *   up when V >  UP[level], down when V < DN[level]; level 6 drops straight to 0 below 3.50 V. */
void fnm1_080016e8(void)
{
    switch (g_batt_level) {
    case 0:
        if (d_gt(g_batt_v, 3.54))
            g_batt_level = 1;
        break;
    case 1:
        if (d_gt(g_batt_v, 3.64))
            g_batt_level = 2;
        else if (d_lt(g_batt_v, 3.5))
            g_batt_level = 0;
        break;
    case 2:
        if (d_gt(g_batt_v, 3.74))
            g_batt_level = 3;
        else if (d_lt(g_batt_v, 3.6))
            g_batt_level = 1;
        break;
    case 3:
        if (d_gt(g_batt_v, 3.8))
            g_batt_level = 4;
        else if (d_lt(g_batt_v, 3.7))
            g_batt_level = 2;
        break;
    case 4:
        if (d_gt(g_batt_v, 3.88))
            g_batt_level = 5;
        else if (d_lt(g_batt_v, 3.76))
            g_batt_level = 3;
        break;
    case 5:
        if (d_gt(g_batt_v, 3.98))
            g_batt_level = 6;
        else if (d_lt(g_batt_v, 3.84))
            g_batt_level = 4;
        break;
    case 6:
        if (d_lt(g_batt_v, 3.5))
            g_batt_level = 0;
        else if (d_lt(g_batt_v, 3.94))
            g_batt_level = 5;
        break;
    default:
        break;
    }
}

/* adc_clock_init: AHB clocks DMA + ADC; ADC clock = HCLK/6 (8 MHz); ADC 1 MHz clock = HSI/8. */
void adc_clock_init(void)
{
    RCC_EnableAHBPeriphClk(0x1001, ENABLE);       /* RCC_AHB_PERIPH_DMA | RCC_AHB_PERIPH_ADC */
    ADC_ConfigClk(ADC_CTRL3_CKMOD_AHB, 4);        /* RCC_ADCHCLK_DIV6 */
    RCC_ConfigAdc1mClk(0, 0x3800);                /* RCC_ADC1MCLK_SRC_HSI, RCC_ADC1MCLK_DIV8 */
}

/* batt_read_volts: battery volts (float) = g_batt_10uv / 100000.0. */
float batt_read_volts(void)
{
    volatile float f = (float)((double)g_batt_10uv / 100000.0);
    return f;
}

/* chg_enable: PB0 (ISET) low = charging allowed, once. Every heater-off path runs this. */
void chg_enable(void)
{
    if (g_chg_iset_low == 0) {
        fnm1_08006324();
        g_chg_iset_low = 1;
    }
}

/* fnm1_08001544 -> chg_disable: if enabled and PB1 (CHRG) is low (charging): PB0 high (charger off). */
void fnm1_08001544(void)
{
    if (g_chg_iset_low == 1 && (GPIOB->PID & CHG_STAT_PIN) == 0) {
        fnm1_080062f4();
        g_chg_iset_low = 0;
    }
}

/* fnm1_080062f4 -> chg_iset_high: PB0 push-pull output, high. */
void fnm1_080062f4(void)
{
    GPIO_InitType g;
    GPIO_InitStruct(&g);
    g.Pin = CHG_ISET_PIN;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOB, &g);
    GPIO_SetBits(GPIOB, CHG_ISET_PIN);
}

/* fnm1_08006324 -> chg_iset_low: PB0 push-pull output, low. */
void fnm1_08006324(void)
{
    GPIO_InitType g;
    GPIO_InitStruct(&g);
    g.Pin = CHG_ISET_PIN;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOB, &g);
    GPIO_ResetBits(GPIOB, CHG_ISET_PIN);
}

/* fnm1_08007af8 -> batt_full_check: level 6 and V >= 4.12 V -> 0x1B bit5 (battery full). */
void fnm1_08007af8(void)
{
    if (g_batt_level != 6)
        return;
    if (d_ge(g_batt_v, 4.12))
        g_flags1b = (g_flags1b & ~F1B_BATT_FULL) + F1B_BATT_FULL;
}

/*
 * fnm1_08004c20 -> sleep_pins_park (before STOP, from fnm1_08006904): ADC and TIM6 reset, LCD SPI
 * and SPI NOR shut down, then every pin parked:
 *   PC14/15, PA0, PA4, PA8-11, PA15, PB3/5/6/7, PB0: output low, pull-down
 *   PA12: output low, no pull        PB4: output HIGH, no pull (static enable; not a heater gate)
 *   PB8, PA5: output low, pull-down (heater gates off)       PA13/PA14 (SWD): floating input
 *   PA6 (backlight): open-drain output high (= off)          PA1/PA2: output low, pull-down
 *   PB2: output low, pull-down.  Then TIM3, TIM1, TIM8 reset.
 * PA3 (MIC), PA7 (button) and PB1 (CHRG) are left as inputs: they are the wake-up sources.
 * Stock never initialises the struct's GPIO_Current/GPIO_Alternate words before the first eleven
 * GPIO_InitPeripheral calls (stale stack). The C writes the value a real sleep entry gives:
 * Current = g_stale_park, the stock return address of the last main-loop-level call (include/stale.h,
 * measured with tools/boottrace.py); Alternate is not
 * read (no AF mode).
 */
static void sleep_pins_park_body(GPIO_InitType *g)
{
    g->GPIO_Current = g_stale_park;         /* pinned real-boot value (stale in stock) */
    g->GPIO_Alternate = 0;                  /* not read */
    g->Pin = 0xC000;
    g->GPIO_Speed = 0;
    g->GPIO_Pull = GPIO_PULL_DOWN;
    g->GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOC, g);
    GPIO_ResetBits(GPIOC, 0xC000);
    g->Pin = 0x11;
    GPIO_InitPeripheral(GPIOA, g);
    GPIO_ResetBits(GPIOA, 0x11);
    g->Pin = 0xF00;
    GPIO_InitPeripheral(GPIOA, g);
    GPIO_ResetBits(GPIOA, 0xF00);
    g->Pin = 0x8000;
    GPIO_InitPeripheral(GPIOA, g);
    GPIO_ResetBits(GPIOA, 0x8000);
    g->Pin = 0xE8;
    GPIO_InitPeripheral(GPIOB, g);
    GPIO_ResetBits(GPIOB, 0xE8);
    g->Pin = 0x1;
    GPIO_InitPeripheral(GPIOB, g);
    GPIO_ResetBits(GPIOB, 0x1);
    g->Pin = 0x1000;
    g->GPIO_Pull = GPIO_NO_PULL;
    g->GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOA, g);
    GPIO_ResetBits(GPIOA, 0x1000);
    g->Pin = 0x10;
    g->GPIO_Pull = GPIO_NO_PULL;
    g->GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOB, g);
    GPIO_SetBits(GPIOB, 0x10);
    g->Pin = 0x100;
    g->GPIO_Speed = 0;
    g->GPIO_Pull = GPIO_PULL_DOWN;
    g->GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOB, g);
    GPIO_ResetBits(GPIOB, 0x100);
    g->Pin = 0x20;
    g->GPIO_Speed = 0;
    g->GPIO_Pull = GPIO_PULL_DOWN;
    g->GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOA, g);
    GPIO_ResetBits(GPIOA, 0x20);
    g->Pin = 0x6000;
    g->GPIO_Speed = 0;
    g->GPIO_Pull = GPIO_NO_PULL;
    g->GPIO_Mode = GPIO_MODE_INPUT;
    GPIO_InitPeripheral(GPIOA, g);
    g->Pin = 0x40;
    g->GPIO_Speed = 0;
    g->GPIO_Pull = GPIO_NO_PULL;
    g->GPIO_Mode = GPIO_MODE_OUTPUT_OD;
    GPIO_InitPeripheral(GPIOA, g);
    GPIO_SetBits(GPIOA, 0x40);
    GPIO_InitStruct(g);
    g->Pin = 0x6;
    g->GPIO_Speed = 0;
    g->GPIO_Pull = GPIO_PULL_DOWN;
    g->GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOA, g);
    GPIO_ResetBits(GPIOA, 0x6);
    g->Pin = 0x4;
    g->GPIO_Speed = 0;
    g->GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOB, g);
    GPIO_ResetBits(GPIOB, 0x4);
    TIM_DeInit(TIM3);
    TIM_DeInit(TIM1);
    TIM_DeInit(TIM8);
}

void fnm1_08004c20(void)
{
    GPIO_InitType g;
    ADC_DeInit(ADC1);
    TIM_DeInit(TIM6);
    lcd_spi_shutdown();
    flash_spi_power_down();
    sleep_pins_park_body(&g);
}
