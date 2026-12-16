/* REPLACES: fn_08005510 fn_08005f44 fn_08000974 fn_080006bc fn_08006840 fn_08007990 fn_08000d28 heater_a_set_pct heater_b_set_pct fn_08002718 fn_08002724 fn_08005d84 fn_0800046c fn_080026bc fn_0800085c fn_08007590 HAL_ADC_ConvHalfCpltCallback HAL_ADC_LevelOutOfWindowCallback */
/*
 * fire.c -- firing mode, constant-power heater regulation, coil check, short / low-voltage
 * guards, TIM3 PWM and ADC bring-up. See tools/notes_modes.md.
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "fire.h"

/* ============================================================================================
 * TIM3 heater PWM
 * ========================================================================================== */

/* 08002718: TIM3->CCR3 = v (coil A, PB0). */
__attribute__((noinline, used))
void fn_08002718(uint32_t ccr)
{
    TIM3_CCR3 = ccr;
}

/* 08002724: TIM3->CCR4 = v (coil B, PB1). */
__attribute__((noinline, used))
void fn_08002724(uint32_t ccr)
{
    TIM3_CCR4 = ccr;
}

/* 08006140: coil A duty in % (clamped to 100): CCR3 = 500 - 5*pct (gate low = on). */
void heater_a_set_pct(int pct)
{
    if (pct > 100)
        pct = 100;
    uint16_t v = (uint16_t)(pct * 5);
    fn_08002718(HEATER_PWM_TOP - v);
}

/* 0800615C: coil B duty in %: CCR4 = 5*pct (CH4 polarity low). */
void heater_b_set_pct(int pct)
{
    if (pct > 100)
        pct = 100;
    uint16_t v = (uint16_t)(pct * 5);
    fn_08002724(v);
}

/* 08005D84: both heaters off (CCR3 = 500, CCR4 = 0) and restart the PWM period. */
void fn_08005d84(void)
{
    fn_08002718(HEATER_PWM_TOP);
    fn_08002724(0);
    TIM3_CNT = HEATER_CNT_RESTART;
}

/* 08007590: TIM3 init (board_init): 48 MHz / 48 / 500 = 2.0 kHz PWM, CH3 (PB0) polarity high
 * starting at CCR 500 (off), CH4 (PB1) polarity low starting at CCR 0 (off); both started. */
void fn_08007590(void)
{
    volatile uint32_t tmp;

    RCC_APBENR1 |= RCC_TIM3_BIT;
    tmp = RCC_APBENR1 & RCC_TIM3_BIT;
    (void)tmp;

    HTIM3.Instance          = TIM3_BASE_P;
    HTIM3.Period            = HEATER_PWM_TOP - 1;
    HTIM3.Prescaler         = TIM3_PRESCALER;
    HTIM3.ClockDivision     = 0;
    HTIM3.CounterMode       = 0;
    HTIM3.RepetitionCounter = 0;
    HTIM3.AutoReloadPreload = 0;
    if (fn_08004b84(htim3) != HAL_OK)
        Error_Handler();

    TIM3_OC.OCMode       = TIM_OCMODE_PWM1;
    TIM3_OC.OCPolarity   = 0;
    TIM3_OC.OCNPolarity  = 0;
    TIM3_OC.OCIdleState  = 0;
    TIM3_OC.OCNIdleState = 0;
    TIM3_OC.OCFastMode   = 0;
    TIM3_OC.Pulse        = HEATER_PWM_TOP;
    if (HAL_TIM_PWM_ConfigChannel(htim3, (void *)&TIM3_OC, TIM_CHANNEL_3) != HAL_OK)
        Error_Handler();

    TIM3_OC.OCMode       = TIM_OCMODE_PWM1;
    TIM3_OC.OCPolarity   = TIM_OCPOLARITY_LOW;
    TIM3_OC.OCNPolarity  = TIM_OCNPOLARITY_LOW;
    TIM3_OC.OCIdleState  = 0;
    TIM3_OC.OCNIdleState = 0;
    TIM3_OC.OCFastMode   = 0;
    TIM3_OC.Pulse        = 0;
    if (HAL_TIM_PWM_ConfigChannel(htim3, (void *)&TIM3_OC, TIM_CHANNEL_4) != HAL_OK)
        Error_Handler();

    if (HAL_TIM_PWM_Start(htim3, TIM_CHANNEL_3) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_Start(htim3, TIM_CHANNEL_4) != HAL_OK)
        Error_Handler();
}

/* ============================================================================================
 * ADC
 * ========================================================================================== */

/* 080026BC: analog watchdog on one channel, single-channel mode (CFGR1 AWDSGL|AWDEN). */
void fn_080026bc(uint32_t ch, uint32_t high, uint32_t low, uint32_t it)
{
    ADC_AWDCONF.WatchdogMode  = 0x00C00000u;
    ADC_AWDCONF.HighThreshold = high;
    ADC_AWDCONF.LowThreshold  = low;
    ADC_AWDCONF.ITMode        = (uint8_t)it;
    ADC_AWDCONF.Channel       = ch;
    if (HAL_ADC_AnalogWDGConfig(hadc, (void *)&ADC_AWDCONF) != HAL_OK)
        Error_Handler();
}

/* 0800046C: adc_init (board_init). Reset + calibrate ADC1 until calibration neither failed nor
 * is running, configure the continuous backward scan of ch12/7/6/2, compute the VDD-sag
 * watchdog threshold 4915200 / (g_batt_mv - 900) clamped to 1755 (new vs BD0085) and arm it
 * only if 3500 < g_batt_mv < 4500, then start circular DMA of 16 half-words into g_adc_buf. */
void fn_0800046c(void)
{
    volatile uint32_t tmp;

    do {
        RCC_APBRSTR2 |= RCC_ADC_BIT;
        RCC_APBRSTR2 &= ~RCC_ADC_BIT;
        RCC_APBENR2 |= RCC_ADC_BIT;
        tmp = RCC_APBENR2 & RCC_ADC_BIT;
        (void)tmp;

        HADC.Instance = ADC1_BASE_P;
        ADC1_CCSR &= ~ADC_CCSR_CALSMP0;
        ADC1_CCSR |= ADC_CCSR_CALSMP1;
        if (HAL_ADCEx_Calibration_Start(hadc) != HAL_OK)
            Error_Handler();
    } while ((ADC1_CCSR & ADC_CCSR_CALFAIL_B) == ADC_CCSR_CALFAIL_B ||
             (ADC1_CCSR & ADC_CCSR_CALON_B) == ADC_CCSR_CALON_B);

    HADC.Instance              = ADC1_BASE_P;
    HADC.ClockPrescaler        = 0x10000000u;   /* PCLK/2 */
    HADC.Resolution            = 0;
    HADC.DataAlign             = 0;
    HADC.ScanConvMode          = 2;             /* backward */
    HADC.EOCSelection          = 8;             /* end of sequence */
    HADC.LowPowerAutoWait      = 1;
    HADC.ContinuousConvMode    = 1;
    HADC.DiscontinuousConvMode = 0;
    HADC.ExternalTrigConv      = 0x1C1;         /* software start */
    HADC.ExternalTrigConvEdge  = 0;
    HADC.DMAContinuousRequests = 1;
    HADC.Overrun               = 0;
    HADC.SamplingTimeCommon    = 7;             /* 239.5 cycles */
    if (HAL_ADC_Init(hadc) != HAL_OK)
        Error_Handler();

    HAL_NVIC_SetPriority(ADC_COMP_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(ADC_COMP_IRQn);

    /* stock divides even when g_batt_mv == 900 (ARMCC: quotient 0xFFFFFFFF -> clamped) */
    g_awd_thr = (uint32_t)__rt_uidivmod(4915200u, g_batt_mv - 900u);
    if (g_awd_thr > AWD_THR_MAX)
        g_awd_thr = AWD_THR_MAX;
    if (g_batt_mv > 3500 && g_batt_mv < 4500)
        fn_080026bc(ADC_CH_VREFINT, g_awd_thr, 0, 1);

    static const uint8_t channels[] = { ADC_CH_PA6_COIL_B, ADC_CH_PA7_COIL_A, ADC_CH_PA2_SWITCH };
    for (unsigned i = 0; i < sizeof channels; i++) {
        ADC_CHCONF.Rank    = 0x1000;
        ADC_CHCONF.Channel = channels[i];
        if (HAL_ADC_ConfigChannel(hadc, (void *)&ADC_CHCONF) != HAL_OK)
            Error_Handler();
    }
    ADC_CHCONF.Channel = ADC_CH_VREFINT;
    if (HAL_ADC_ConfigChannel(hadc, (void *)&ADC_CHCONF) != HAL_OK)
        Error_Handler();

    if (HAL_ADC_Start_DMA(hadc, (uint32_t *)g_adc_buf, ADC_ROUNDS * ADC_SLOTS) != HAL_OK)
        Error_Handler();
}

/* 0800085C: DMA half-transfer handler -> HAL_ADC_ConvHalfCpltCallback(hdma->Parent). */
void fn_0800085c(void *hdma)
{
    HAL_ADC_ConvHalfCpltCallback(*(void **)((uint8_t *)hdma + 0x24));
}

/* 08002BD0: in-fire short detector (DMA half-transfer, IRQ enabled only while firing). A coil
 * node reading strictly between 400 and 3700 counts in 3 of the 4 rounds -> heaters off +
 * NT_SHORT (checked per coil). */
void HAL_ADC_ConvHalfCpltCallback(void *h)
{
    (void)h;
    uint8_t na = 0, nb = 0;

    for (uint8_t i = 0; i < ADC_ROUNDS; i++) {
        uint16_t a = g_adc_buf[i * 4 + ADC_SLOT_COIL_A];
        uint16_t b = g_adc_buf[i * 4 + ADC_SLOT_COIL_B];
        if (a < COIL_ADC_LOW && a > COIL_ADC_FLOOR) {
            na++;
            if (na >= 3) {
                fn_08005d84();
                g_fault = (g_fault & ~1u) + NT_SHORT;
            }
        }
        if (b < COIL_ADC_LOW && b > COIL_ADC_FLOOR) {
            nb++;
            if (nb >= 3) {
                fn_08005d84();
                g_fault = (g_fault & ~1u) + NT_SHORT;
            }
        }
    }
}

/* 08002FEC: ADC analog watchdog (VDD sag) -> heaters off + NT_SHORT. */
void HAL_ADC_LevelOutOfWindowCallback(void *h)
{
    (void)h;
    fn_08005d84();
    g_fault = (g_fault & ~1u) + NT_SHORT;
}

/* 080006BC: trimmed mean of one ADC slot over the 4 rounds: (sum - max - min) / 2. */
uint16_t fn_080006bc(uint32_t slot)
{
    uint16_t sum = 0;
    uint32_t mx = 0, mn = 0xFFF;

    for (uint8_t i = 0; i < ADC_ROUNDS; i++) {
        uint32_t v = g_adc_buf[i * 4 + slot];
        sum = (uint16_t)(sum + v);
        if ((int)v >= (int)(uint16_t)mx)
            mx = v;
        if ((int)v <= (int)(uint16_t)mn)
            mn = v;
    }
    sum = (uint16_t)(sum - (uint16_t)mx - (uint16_t)mn);
    return (uint16_t)(sum >> 1);
}

/* 08000974: coil check. Both gates 100 % for delay_loop(50), sample both coil nodes (trimmed
 * means), switch off. Returns 0 (NT_SHORT already set, or a node < 3700 = short), 9999 (a node
 * > 4080: open / no coil), 800 (ok). */
uint32_t fn_08000974(void)
{
    uint32_t a, b;

    heater_a_set_pct(100);
    heater_b_set_pct(100);
    TIM3_CNT = HEATER_CNT_RESTART;
    delay_loop(50);
    a = fn_080006bc(ADC_SLOT_COIL_A);
    b = fn_080006bc(ADC_SLOT_COIL_B);
    heater_a_set_pct(0);
    heater_b_set_pct(0);
    TIM3_CNT = HEATER_CNT_RESTART;

    if (g_fault & NT_SHORT)
        return COIL_CHECK_SHORT;
    if (a < COIL_ADC_LOW)
        return COIL_CHECK_SHORT;
    if (b < COIL_ADC_LOW)
        return COIL_CHECK_SHORT;
    if (a > COIL_ADC_OPEN)
        return COIL_CHECK_OPEN;
    if (b > COIL_ADC_OPEN)
        return COIL_CHECK_OPEN;
    return COIL_CHECK_OK;
}

/* 08005F44: prefire_check. Clears the fault byte; low battery (< 3550 mV, or < 3650 mV / 60 s
 * fired at 0 % while the displayed % is 0) -> NT_LOWBAT; otherwise coil check: > 2200 -> NT_OPEN,
 * < 300 -> NT_SHORT. Returns 1 when the puff may start. */
int fn_08005f44(void)
{
    g_fault_b0 = 0;
    if (g_batt_mv < BATT_FIRE_MIN_MV ||
        (g_batt_pct == 0 && g_batt_mv < BATT_FIRE_MIN0_MV) ||
        (g_batt_pct == 0 && g_flat_fire_ms >= FLAT_FIRE_MAX_MS)) {
        g_fault = (g_fault & ~NT_LOWBAT) + NT_LOWBAT;
        return 0;
    }
    g_coil_check = fn_08000974();
    g_fault &= ~NT_CUTOFF;
    if (g_coil_check > 2200) {
        g_fault = (g_fault & ~NT_OPEN) + NT_OPEN;
        return 0;
    }
    if (g_coil_check < 300) {
        g_fault = (g_fault & ~NT_SHORT) + NT_SHORT;
        return 0;
    }
    return 1;
}

/* 08006840: low-voltage guard, every firing ms: battery < 3150 mV for 9 consecutive calls ->
 * NT_LOWBAT and return 0 (cut off); otherwise 1. */
int fn_08006840(void)
{
    if (g_batt_mv < 3150) {
        g_lowv_ms++;
        if ((int)g_lowv_ms > 8) {
            g_fault = (g_fault & ~NT_LOWBAT) + NT_LOWBAT;
            g_lowv_ms = 0;
            return 0;
        }
        return 1;
    }
    g_lowv_ms = 0;
    return 1;
}

/* 08007990: weight the puff time before it is added to the usage counter: dual-coil puffs
 * (SW_LOW) count x 420/256 = 1.64 (BD0085: 460/256), single-coil puffs x 1 (masked to 24 bits). */
void fn_08007990(void)
{
    if (g_sw_pos == SW_LOW)
        g_mode_ms = (g_mode_ms * 420u) >> 8;
    else if (g_sw_pos == SW_HIGH)
        g_mode_ms = (g_mode_ms << 8) >> 8;
}

/* 08000D28: constant-power duty in %: 111 * target^2 / batt^2 (two signed ARMCC divisions,
 * truncated to 8 bits), 100 when batt <= target. (BD0085: 107.) The coil sees
 * V_rms^2 = duty * batt^2 = 1.11 * target^2, i.e. a constant RMS voltage of 1.054 * target. */
uint8_t fn_08000d28(int target_mv, int batt_mv)
{
    if (batt_mv <= target_mv)
        return 100;
    int32_t num = (int32_t)((uint32_t)target_mv * 111u * (uint32_t)target_mv);
    int32_t q = (int32_t)(uint32_t)__rt_idivmod(num, batt_mv);
    return (uint8_t)(uint32_t)__rt_idivmod(q, batt_mv);
}

/* common end of a puff: heaters off, DMA IRQ off, credit usage, save it, credit battery drain */
static void puff_end_save(void)
{
    fn_08005d84();
    HAL_NVIC_DisableIRQ(DMA1_Channel1_IRQn);
    fn_08007990();
    g_usage_ms = g_usage_ms + g_mode_ms;
    cfg_save(g_usage_ms);
    g_drain_acc = g_drain_acc + g_mode_ms;
}

/* puff ended by a fault: notify mode, home screen */
static void puff_end_notify(void)
{
    g_mode = MODE_NOTIFY;
    g_mode_ms = 0;
    fn_08004f30();
}

static uint8_t cp(int target_mv)
{
    return fn_08000d28(target_mv, (uint16_t)g_batt_mv);
}

/* both coils at the same constant-power target */
static void fire_dual(int target_mv)
{
    g_heater_pct = cp(target_mv);
    heater_b_set_pct(g_heater_pct);
    heater_a_set_pct(g_heater_pct);
}

/* one coil (EV_COIL_B selects which) */
static void fire_single(int target_mv)
{
    g_heater_pct = cp(target_mv);
    if (g_ev & EV_COIL_B) {
        heater_a_set_pct(0);
        heater_b_set_pct(g_heater_pct);
    } else {
        heater_a_set_pct(g_heater_pct);
        heater_b_set_pct(0);
    }
}

/* 08005510: mode_fire, one step per 1 ms tick while PA5 (puff) is high.
 *  - first tick: reset UI counters; with the switch not OFF pick the coil (A and B alternate in
 *    runs of 5 puffs).
 *  - every 5 ms (ms % 5 == 1) recompute the duty with fn_08000d28 (constant power):
 *      SW_LOW (dual): < 3150 mV: 3000 both; < 3350: 3050 both; < 3650: sag > 500 mV since puff
 *        start -> 3500 on one coil, else 3200 both; >= 3650: B 3500, A 3050.
 *      otherwise (single): 3500 on the selected coil.
 *    on other ticks with the switch >= LOW and battery < 3100: 3000 both.
 *  - ends: NT_SHORT, 9 s cutoff (NT_CUTOFF), 9 ms < 3150 mV (NT_LOWBAT) -> notify mode;
 *    PA5 released -> save usage, liquid %, idle with screen timeline (no NT_EMPTY here). */
void fn_08005510(void)
{
    if (!(g_flags & FL_TICK_1MS))
        return;
    g_flags &= ~FL_TICK_1MS;
    g_mode_ms++;

    if (g_mode_ms == 1) {
        g_ui_178 = 0;
        g_ui_14e = 0;
        g_ui_152 = 0;
        g_ev &= ~EV_SW_CHANGED4;
        g_ui_14a = 0;
        if (g_sw_pos != 0) {
            if (!(g_ev & EV_COIL_B)) {
                if ((int)g_coil_a_puffs >= (int)g_coil_b_puffs + 5) {
                    g_ev = (g_ev & ~EV_COIL_B) + EV_COIL_B;
                    g_coil_b_puffs++;
                } else {
                    g_coil_a_puffs++;
                }
            } else {
                if ((int)g_coil_a_puffs > (int)g_coil_b_puffs) {
                    g_coil_b_puffs++;
                } else {
                    g_ev &= ~EV_COIL_B;
                    g_coil_a_puffs++;
                }
            }
        }
    }

    if (g_mode_ms % 5 == 1) {
        if (g_sw_pos == SW_LOW) {
            if (g_batt_mv < 3150) {
                fire_dual(3000);
            } else if (g_batt_mv < 3350) {
                fire_dual(3050);
            } else if (g_batt_mv < 3650) {
                uint32_t sag = g_batt_mv_fire - g_batt_mv;
                if (sag > 500)
                    fire_single(3500);
                else
                    fire_dual(3200);
            } else {
                g_heater_pct = cp(3500);
                heater_b_set_pct(g_heater_pct);
                g_heater_pct = cp(3050);
                heater_a_set_pct(g_heater_pct);
            }
        } else {
            fire_single(3500);
        }
    } else {
        if (g_batt_mv < 3100 && g_sw_pos >= 2)
            fire_dual(3000);
    }

    fn_08001c10();
    fn_08001fb0(g_ui_state);

    if (g_fault & NT_SHORT) {
        puff_end_save();
        puff_end_notify();
        return;
    }
    if (g_mode_ms > FIRE_CUTOFF_MS) {
        puff_end_save();
        g_fault = (g_fault & ~NT_CUTOFF) + NT_CUTOFF;
        puff_end_notify();
        return;
    }
    if (!fn_08006840()) {
        puff_end_save();
        puff_end_notify();
        return;
    }
    if (HAL_GPIO_ReadPin(GPIOA, 0x20) == 0) {
        puff_end_save();
        if (g_batt_pct == 0)
            g_flat_fire_ms = g_flat_fire_ms + g_mode_ms;
        g_liquid_pct = liquid_remaining_pct(g_usage_ms);
        g_mode = MODE_IDLE;
        g_flags = (g_flags & ~FL_SCREEN_TL) + FL_SCREEN_TL;
        g_mode_ms = 0;
    }
}
