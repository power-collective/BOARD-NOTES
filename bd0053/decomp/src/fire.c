/* REPLACES: fire_mode fire_batt_ok heater_a_set_pct heater_b_set_pct tim1_set_ccr2 tim1_set_ccr4 heater_off coil_sense adc_trimmed_mean prefire_check HAL_ADC_ConvHalfCpltCallback HAL_ADC_LevelOutOfWindowCallback heater_tim1_init heater_duty_from_ratio */
/*
 * fire.c -- firing mode (g_mode 1), heater PWM, pre-fire coil check and the in-fire short /
 * sag detectors.
 *
 * Hardware recap (see include/fire.h):
 *   TIM1 2 kHz PWM (48 MHz SYSCLK), two active-low FET gates: coil A = PB3 / TIM1_CH2, coil B = PA11 / TIM1_CH4.
 *   PB0 (ADC ch8) / PB1 (ADC ch9) read the two heater output nodes against VDD (= battery,
 *   the MCU runs straight off the cell). With the FET on and a sane coil the node sits a little
 *   below VDD (3700..4080 of 4095); a short drags it lower, an open coil leaves it at VDD.
 *   PA3 = puff sensor (high while drawing).
 *   g_adc_avg (0x20000130) = battery mV, mean of 8 samples of vdd_mv() (VREFINT, power.c).
 *
 * Firing timeline (fire_mode, runs every 1 ms tick while g_mode == 1):
 *   1 ms        reset UI counters; pick coil (single-coil positions alternate A/B every 5 puffs)
 *   1, 51, 101 ... ms   compute PWM duty for constant RMS voltage from the battery voltage
 *   other ms    dual-coil only: emergency re-compute at 3000 mV if the battery is below 3100 mV
 *   stop on:    short flag (pre-check / ADC DMA half-callback / ADC watchdog), > 9000 ms,
 *               battery < 2950 mV for 9 ms, or PA3 released (normal end: usage saved to flash)
 *
 * SAFETY: thresholds and fault paths are a 1:1 port, verified against the stock code by
 * tools/equiv.py. Do not "tidy" them.
 */
#include "fw.h"
#include "fire.h"

extern const uint16_t L_08006b40[];     /* heater_rms_lut: 1000*sqrt(1 - k/100), k = 0..99 */
#define heater_rms_lut L_08006b40

/* ---- regulation targets (RMS mV) ------------------------------------------------------------ */
#define VBAT_LOW_MV             3350    /* dual coil: below -> 3180 mV both coils */
#define VBAT_MID_MV             3650    /* dual coil: below -> 3330 mV both coils */
#define TGT_DUAL_LOW_MV         3180    /* 0xD16 - 0xAA */
#define TGT_DUAL_MID_MV         3330    /* 0xD16 - 0x14 */
#define TGT_HIGH_MV             3630    /* coil B (dual) / single coil, while not worn */
#define TGT_WORN_MV             3430    /* same, once the usage counter passes the wear limit */
#define TGT_DUAL_A_MV           3130    /* dual coil, battery >= 3650 mV: coil A (PB3) */
#define VBAT_SAG_MV             3100    /* dual coil, between 50 ms updates: below -> ... */
#define TGT_SAG_MV              3000    /*   ... both coils re-set to 3000 mV at once */
#define WORN_DUAL_MS            1700000u    /* g_usage (ms of heating) for the dual-coil step-down */
#define WORN_SINGLE_MS          2000000u    /* single-coil step-down */
#define REGULATE_PERIOD_MS      50u     /* regulation at g_fire_ms % 50 == 1 */

/* ---- cutoffs ---------------------------------------------------------------------------------- */
#define FIRE_MAX_MS             9000u   /* > 9 s: timeout */
#define FIRE_LOWBATT_MV         2950u   /* g_adc_avg below this ... */
#define FIRE_LOWBATT_TICKS      8       /* ... for more than 8 consecutive ms: cut */
#define DUAL_USAGE_NUM          420u    /* dual coil: usage credit = ms * 420 / 256 (x1.64) */
#define EMPTY_PCT               5u      /* remaining usage <= 5 %: "empty" */

/* ---- pre-fire check --------------------------------------------------------------------------- */
#define PREFIRE_VBAT_MV         3350u   /* refuse below this ... */
#define PREFIRE_VBAT_EMPTY_MV   3450u   /* ... or below this when the displayed battery is 0 % */
#define PREFIRE_SETTLE          50u     /* delay_loop(50) with both FETs fully on */
#define SENSE_SHORT_COUNTS      3700u   /* node below this (of 4095 = VDD) with FET on: short */
#define SENSE_OPEN_COUNTS       0x0FF0u /* node above 4080: open / no coil */
#define SENSE_FLOOR_COUNTS      400u    /* half-callback: (400, 3700) counts = partial collapse */
#define COIL_CHECK_SHORT        0u
#define COIL_CHECK_OK           800u
#define COIL_CHECK_OPEN         9999u
#define COIL_CHECK_OPEN_ABOVE   2200u
#define COIL_CHECK_SHORT_BELOW  300u

/* ---- TIM1 init -------------------------------------------------------------------------------- */
#define TIM_CHANNEL_2           0x04u
#define TIM_CHANNEL_4           0x0Cu
#define TIM_OCMODE_PWM1         0x60u
#define TIM_OCPOLARITY_LOW      0x02u
#define TIM_OCNPOLARITY_LOW     0x08u
#define HEATER_PSC              47u     /* 48 MHz / 48 = 1 MHz */
#define HEATER_ARR              499u    /* / 500 = 2 kHz */

#define GPIO_PIN_PA3_PUFF       (1u << 3)
#define DMA1_Channel1_IRQn      9

typedef struct {
    TIM_TypeDef *Instance;              /* 0x00 */
    uint32_t Prescaler;                 /* 0x04 */
    uint32_t CounterMode;               /* 0x08 */
    uint32_t Period;                    /* 0x0C */
    uint32_t ClockDivision;             /* 0x10 */
    uint32_t RepetitionCounter;         /* 0x14 */
    uint32_t AutoReloadPreload;         /* 0x18 */
} tim_handle_head_t;

typedef struct {
    uint32_t OCMode;                    /* 0x00 */
    uint32_t Pulse;                     /* 0x04 */
    uint32_t OCPolarity;                /* 0x08 */
    uint32_t OCNPolarity;               /* 0x0C */
    uint32_t OCFastMode;                /* 0x10 */
    uint32_t OCIdleState;               /* 0x14 */
    uint32_t OCNIdleState;              /* 0x18 */
} tim_oc_init_t;

#define htim1       (*(volatile tim_handle_head_t *)FW_htim1)      /* 0x20000264 */
#define htim1_oc    (*(volatile tim_oc_init_t *)FW_htim1_oc)       /* 0x200002E4 */

/* ============================================================================================
 * Heater PWM
 * ========================================================================================== */

/* 08002414: set_ccr2 -- coil A (PB3, TIM1_CH2) compare value; 500 = off. */
__attribute__((noinline)) void tim1_set_ccr2(uint32_t ccr)
{
    TIM1->CCR2 = ccr;
}

/* 08002420: set_ccr4 -- coil B (PA11, TIM1_CH4) compare value; 0 = off. */
__attribute__((noinline)) void tim1_set_ccr4(uint32_t ccr)
{
    TIM1->CCR4 = ccr;
}

/* 080059E0: heater_a_set_pct -- coil A duty 0..100 % (clamped at 100; negative not checked):
 * CH2 output is high (FET off) while CNT < CCR2, so CCR2 = 500 - 5*pct. */
void heater_a_set_pct(int pct)
{
    if (pct > 100)
        pct = 100;
    uint16_t on = (uint16_t)(pct * 5);
    tim1_set_ccr2(HEATER_PWM_TOP - on);
}

/* 080059FC: heater_b_set_pct -- coil B duty 0..100 %: CH4 is low-polarity, low (FET on) while
 * CNT < CCR4, so CCR4 = 5*pct. */
void heater_b_set_pct(int pct)
{
    if (pct > 100)
        pct = 100;
    tim1_set_ccr4((uint16_t)(pct * 5));
}

/* 080056BC: heater_off -- both coils off and the counter parked at the end of the period. */
void heater_off(void)
{
    tim1_set_ccr2(HEATER_PWM_TOP);
    tim1_set_ccr4(0);
    TIM1->CNT = HEATER_CNT_RESTART;
}

/* 080009D0: PWM duty (percent, 0..100) giving target_mv RMS from a vbat_mv supply.
 * heater_rms_lut[k] = 1000*sqrt(1 - k/100); the walk takes the largest duty i whose
 * lut[100 - i] = 1000*sqrt(i/100) does not exceed 1000*target/vbat. Battery not above the
 * target: 100 %. Same code as XF0013MB; same quirk: for target < 10 % of vbat the walk runs past
 * lut[99] into the next table (never happens with the 3000..3630 mV targets used here). */
uint8_t heater_duty_from_ratio(int target_mv, int vbat_mv)
{
    if (!(vbat_mv > target_mv))
        return 100;

    uint32_t ratio_permille = (uint32_t)(target_mv * 1000 / vbat_mv);
    uint8_t duty = 100;
    while (heater_rms_lut[100 - (int)duty] > ratio_permille)
        duty--;
    return duty;
}

/* 08006400: heater_tim1_init -- TIM1 2 kHz PWM, CH2 (coil A, PB3) and CH4 (coil B, PA11) both
 * PWM1 and initially off: CH2 polarity high with Pulse 500 (> ARR: always high), CH4 polarity
 * low with Pulse 0 (never active = high). Pin AF setup is done elsewhere. */
void heater_tim1_init(void)
{
    RCC->APBENR2 |= RCC_APBENR2_TIM1EN;
    volatile uint32_t tmp = RCC->APBENR2 & RCC_APBENR2_TIM1EN;     /* __HAL_RCC_TIM1_CLK_ENABLE */
    (void)tmp;

    htim1.Instance          = TIM1;
    htim1.Period            = HEATER_ARR;
    htim1.Prescaler         = HEATER_PSC;
    htim1.ClockDivision     = 0;
    htim1.CounterMode       = 0;
    htim1.RepetitionCounter = 0;
    htim1.AutoReloadPreload = 0;
    if (HAL_TIM_PWM_Init(FW_htim1) != HAL_OK)
        Error_Handler();

    htim1_oc.OCMode       = TIM_OCMODE_PWM1;            /* CH2, coil A: CCR2 = 500 - 5*pct */
    htim1_oc.OCPolarity   = 0;
    htim1_oc.OCNPolarity  = 0;
    htim1_oc.OCIdleState  = 0;
    htim1_oc.OCNIdleState = 0;
    htim1_oc.OCFastMode   = 0;
    htim1_oc.Pulse        = HEATER_PWM_TOP;             /* off */
    if (HAL_TIM_PWM_ConfigChannel(FW_htim1, FW_htim1_oc, TIM_CHANNEL_2) != HAL_OK)
        Error_Handler();

    htim1_oc.OCMode       = TIM_OCMODE_PWM1;            /* CH4, coil B: CCR4 = 5*pct */
    htim1_oc.OCPolarity   = TIM_OCPOLARITY_LOW;
    htim1_oc.OCNPolarity  = TIM_OCNPOLARITY_LOW;
    htim1_oc.OCIdleState  = 0;
    htim1_oc.OCNIdleState = 0;
    htim1_oc.OCFastMode   = 0;
    htim1_oc.Pulse        = 0;                          /* off */
    if (HAL_TIM_PWM_ConfigChannel(FW_htim1, FW_htim1_oc, TIM_CHANNEL_4) != HAL_OK)
        Error_Handler();

    if (HAL_TIM_PWM_Start(FW_htim1, TIM_CHANNEL_2) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_Start(FW_htim1, TIM_CHANNEL_4) != HAL_OK)
        Error_Handler();
}

/* ============================================================================================
 * Coil checks
 * ========================================================================================== */

/* 08000450: adc_trimmed_mean -- one slot of the 4 DMA rounds: (sum - max - min) / 2.
 * slot 1 = PB1 (ch9), slot 2 = PB0 (ch8). */
uint16_t adc_trimmed_mean(int slot)
{
    uint16_t sum = 0;
    int max = 0, min = 0xFFF;

    for (uint8_t i = 0; i < ADC_ROUNDS; i++) {
        int v = g_adc_dma[i * ADC_SLOTS + slot];
        sum += v;
        if (v >= max)
            max = v;
        if (v <= min)
            min = v;
    }
    return (uint16_t)(sum - max - min) >> 1;
}

/* 080006D4: coil_sense -- both FETs 100 % on for delay_loop(50), sample both heater output
 * nodes (trimmed mean of the 4 DMA rounds), heater off again. Returns 0 = short (a short flag
 * was raised meanwhile, or either node < 3700 counts), 9999 = open (either node > 4080),
 * 800 = coil OK. */
uint32_t coil_sense(void)
{
    uint32_t pb1, pb0;

    heater_a_set_pct(100);
    heater_b_set_pct(100);
    TIM1->CNT = HEATER_CNT_RESTART;
    delay_loop(PREFIRE_SETTLE);
    pb1 = adc_trimmed_mean(ADC_SLOT_PB1);
    pb0 = adc_trimmed_mean(ADC_SLOT_PB0);
    heater_a_set_pct(0);
    heater_b_set_pct(0);
    TIM1->CNT = HEATER_CNT_RESTART;

    if (ram_0ec & FIRE_F_SHORT)
        return COIL_CHECK_SHORT;
    if (pb1 < SENSE_SHORT_COUNTS)
        return COIL_CHECK_SHORT;
    if (pb0 < SENSE_SHORT_COUNTS)
        return COIL_CHECK_SHORT;
    if (pb1 > SENSE_OPEN_COUNTS)
        return COIL_CHECK_OPEN;
    if (pb0 > SENSE_OPEN_COUNTS)
        return COIL_CHECK_OPEN;
    return COIL_CHECK_OK;
}

/* 0800581C: prefire_check -- called by the idle mode on a puff. Clears the low byte of the
 * fault flags, then: battery < 3350 mV (or < 3450 mV while the displayed battery is 0 %) ->
 * low battery; else the coil check: > 2200 -> open, < 300 -> short. Returns 1 = OK to fire. */
int prefire_check(void)
{
    FW_U8(0x200000EC) = 0;

    if (g_adc_avg < PREFIRE_VBAT_MV ||
        (g_batt_pct == 0 && g_adc_avg < PREFIRE_VBAT_EMPTY_MV)) {
        ram_0ec |= FIRE_F_LOWBATT;
        return 0;
    }

    g_coil_check = coil_sense();
    ram_0ec &= ~FIRE_F_TIMEOUT;
    if (g_coil_check > COIL_CHECK_OPEN_ABOVE) {
        ram_0ec |= FIRE_F_OPEN;
        return 0;
    }
    if (g_coil_check < COIL_CHECK_SHORT_BELOW) {
        ram_0ec |= FIRE_F_SHORT;
        return 0;
    }
    return 1;
}

/* 080028D4: HAL_ADC_ConvHalfCpltCallback (called from the DMA half-transfer path; the DMA IRQ is
 * only enabled while firing). Scans all 4 rounds: 3 or more samples of one heater node inside
 * (400, 3700) counts -- neither FET-off (~0) nor FET-on (~VDD) -- means the output is being
 * dragged down: heater off and short flag. */
void HAL_ADC_ConvHalfCpltCallback(void *hadc)
{
    uint8_t n_pb1 = 0, n_pb0 = 0;

    for (uint8_t i = 0; i < ADC_ROUNDS; i++) {
        uint16_t pb1 = g_adc_dma[i * ADC_SLOTS + ADC_SLOT_PB1];
        uint16_t pb0 = g_adc_dma[i * ADC_SLOTS + ADC_SLOT_PB0];

        if (pb1 < SENSE_SHORT_COUNTS && pb1 > SENSE_FLOOR_COUNTS) {
            if (++n_pb1 >= 3) {
                heater_off();
                ram_0ec |= FIRE_F_SHORT;
            }
        }
        if (pb0 < SENSE_SHORT_COUNTS && pb0 > SENSE_FLOOR_COUNTS) {
            if (++n_pb0 >= 3) {
                heater_off();
                ram_0ec |= FIRE_F_SHORT;
            }
        }
    }
}

/* 08002CF0: HAL_ADC_LevelOutOfWindowCallback -- the analog watchdog on VREFINT (ch12) trips when
 * the raw reading exceeds 0x6DB = 1755, i.e. VDD < 1.2 V * 4095 / 1755 = 2800 mV. Treated as a
 * short: heater off, short flag (the firing loop then ends the puff). */
void HAL_ADC_LevelOutOfWindowCallback(void *hadc)
{
    heater_off();
    ram_0ec |= FIRE_F_SHORT;
}

/* 08005A14: fire_batt_ok -- 1 ms low-battery filter while firing: g_adc_avg < 2950 mV for more
 * than 8 consecutive calls -> low-battery flag, returns 0. */
int fire_batt_ok(void)
{
    if (g_adc_avg >= FIRE_LOWBATT_MV) {
        g_lowbatt_ms = 0;
        return 1;
    }
    g_lowbatt_ms++;
    if (g_lowbatt_ms > FIRE_LOWBATT_TICKS) {
        ram_0ec |= FIRE_F_LOWBATT;
        g_lowbatt_ms = 0;
        return 0;
    }
    return 1;
}

/* ============================================================================================
 * Firing mode
 * ========================================================================================== */

static uint8_t duty_for(int target_mv)
{
    return heater_duty_from_ratio(target_mv, (uint16_t)g_adc_avg);
}

/* Puff over (any reason): heater off, stop the ADC DMA interrupts, credit the usage counters.
 * Dual coil credits 420/256 = 1.64 x the time. */
static void fire_stop_and_credit(void)
{
    heater_off();
    HAL_NVIC_DisableIRQ(DMA1_Channel1_IRQn);
    if (g_switch_pos == 2)
        g_fire_ms = (g_fire_ms * DUAL_USAGE_NUM) >> 8;
}

static void fire_abort(uint32_t flag)
{
    fire_stop_and_credit();
    g_usage += g_fire_ms;
    g_drain_acc += g_fire_ms;
    ram_0ec |= flag;
    g_mode = 2;
    g_fire_ms = 0;
    show_status();
}

/* 08004D00: fire_mode -- g_mode 1 handler, does its work once per 1 ms tick (g_flags bit0). */
void fire_mode(void)
{
    if (!(g_flags & GFLAG_1MS))
        return;
    g_flags &= ~GFLAG_1MS;

    g_fire_ms++;
    if (g_fire_ms == 1) {
        /* first tick: reset the firing screen, choose the coil */
        g_sweep_step = 0;
        g_fire_bar_ms = 0;
        g_fire_bar_seg = 0;
        ram_0e8 &= ~FLAGS_E8_BIT4;
        g_ui_ramp_ms = 0;
        if (g_switch_pos == 2) {
            ram_0e8 ^= FLAGS_E8_DUAL_ANIM;
            g_ui_state = (ram_0e8 & FLAGS_E8_DUAL_ANIM) ? 1 : 9;
        } else {
            g_ui_state = 1;
        }
        if (g_switch_pos != 2) {
            /* single coil: run A until it is 5 puffs ahead of B, then B until it catches up */
            if (!(ram_0e8 & FLAGS_E8_COIL_B)) {
                if ((int)g_coil_a_puffs >= (int)g_coil_b_puffs + 5) {
                    ram_0e8 |= FLAGS_E8_COIL_B;
                    g_coil_b_puffs++;
                } else {
                    g_coil_a_puffs++;
                }
            } else {
                if ((int)g_coil_a_puffs > (int)g_coil_b_puffs) {
                    g_coil_b_puffs++;
                } else {
                    ram_0e8 &= ~FLAGS_E8_COIL_B;
                    g_coil_a_puffs++;
                }
            }
        }
    }

    if (g_fire_ms % REGULATE_PERIOD_MS == 1) {
        if (g_switch_pos == 2) {
            /* dual coil */
            if (g_adc_avg < VBAT_LOW_MV) {
                g_heater_duty = duty_for(TGT_DUAL_LOW_MV);
                heater_b_set_pct(g_heater_duty);
                heater_a_set_pct(g_heater_duty);
            } else if (g_adc_avg < VBAT_MID_MV) {
                g_heater_duty = duty_for(TGT_DUAL_MID_MV);
                heater_b_set_pct(g_heater_duty);
                heater_a_set_pct(g_heater_duty);
            } else {
                if (g_usage < WORN_DUAL_MS)
                    g_heater_duty = duty_for(TGT_HIGH_MV);
                else
                    g_heater_duty = duty_for(TGT_WORN_MV);
                heater_b_set_pct(g_heater_duty);
                g_heater_duty = duty_for(TGT_DUAL_A_MV);
                heater_a_set_pct(g_heater_duty);
            }
        } else if (ram_0e8 & FLAGS_E8_COIL_B) {
            if (g_usage < WORN_SINGLE_MS)
                g_heater_duty = duty_for(TGT_HIGH_MV);
            else
                g_heater_duty = duty_for(TGT_WORN_MV);
            heater_a_set_pct(0);
            heater_b_set_pct(g_heater_duty);
        } else {
            if (g_usage < WORN_SINGLE_MS)
                g_heater_duty = duty_for(TGT_HIGH_MV);
            else
                g_heater_duty = duty_for(TGT_WORN_MV);
            heater_a_set_pct(g_heater_duty);
            heater_b_set_pct(0);
        }
    } else if (g_adc_avg < VBAT_SAG_MV && g_switch_pos == 2) {
        g_heater_duty = duty_for(TGT_SAG_MV);
        heater_b_set_pct(g_heater_duty);
        heater_a_set_pct(g_heater_duty);
    }

    if (g_switch_pos == 2)
        boost_fire_tick();
    ui_dispatch(g_ui_state);
    fire_bar_tick();

    if (ram_0ec & FIRE_F_SHORT) {
        fire_abort(0);
        return;
    }
    if (g_fire_ms > FIRE_MAX_MS) {
        fire_abort(FIRE_F_TIMEOUT);
        return;
    }
    if (fire_batt_ok() == 0) {
        fire_abort(0);                  /* fire_batt_ok has set FIRE_F_LOWBATT */
        return;
    }
    if (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_PA3_PUFF) != 0)
        return;                         /* still drawing */

    /* normal end of the puff: save the lifetime heating time to the config page */
    fire_stop_and_credit();
    g_usage += g_fire_ms;
    cfg_save(g_usage);
    g_drain_acc += g_fire_ms;
    g_liquid_level = usage_remaining_pct(g_usage);
    if (g_liquid_level <= EMPTY_PCT) {
        ram_0ec |= FIRE_F_EMPTY;
        g_mode = 2;
        g_flags &= ~GFLAG_BIT7;
        show_status();
    } else {
        g_mode = 0;
        g_flags |= GFLAG_BIT7;
    }
    g_fire_ms = 0;
}
