/*
 * fire.c -- draw detection, firing, constant-RMS heater regulation and coil/battery faults.
 *
 * REPLACES: fire_state_machine heater_update heater_duty_from_ratio post_draw_led prefire_check HAL_ADC_LevelOutOfWindowCallback heater_tim1_init heater_pins_park */
/*
 * Hardware recap (../PINOUT.md): TIM1 runs at 2 kHz and drives two P-FET gates, coil A on PA1
 * (CH4) and coil B on PB6 (CH3); both pins idle high = FET off. The draw sensor is PA12 (high =
 * drawing), PF1 low = charger present. Battery voltage comes from the ADC's Vref channel
 * (g_batt_mv, refreshed by the ADC code); an ADC analog watchdog trips on supply sag while firing.
 *
 * Timeline of one draw (fire_state_machine runs at 200 Hz, i.e. every 5 ms):
 *   rising edge   battery check (3500 mV / 3600 mV at 0 %) -> pre-fire coil check
 *   5 ms          pick RMS targets, start heating, LED "firing"
 *   10, 30, 50 .. ms   heater_update(): battery-sag step-down / ramp-up, new PWM duty
 *   10 000 ms     hard cutoff: heater off, timeout fault, firing locked until released
 *   release       heater off, credit usage counter, 2 s later clear flags + battery LED
 *
 * SAFETY: every threshold, timeout and fault path below is a 1:1 port of the stock firmware and
 * is checked instruction-for-instruction against it by tools/equiv.py. Do not "tidy" them.
 */
#include "fw.h"
#include "fire.h"

extern const uint16_t heater_rms_lut[];   /* 0x08006A2C, see heater_duty_from_ratio() */

/* ---- g_fire_state ---------------------------------------------------------------------------- */
enum fire_state {
    FIRE_LOCKED = 0,    /* not allowed to fire: fault, refused draw, cutoff, or a timed LED blink */
    FIRE_ARMED  = 1,    /* idle and ready; a draw edge starts the pre-fire sequence */
};

/* ---- led_set_mode() modes used here (LED module owns the meaning of each pattern) ------------ */
enum {
    LED_CHARGING   = 1,     /* breathe in battery colour while charging */
    LED_FIRING     = 2,
    LED_BATTERY    = 3,     /* show battery level after a draw */
    LED_TIMEOUT    = 4,     /* >= 4: timed patterns; while one runs the device stays FIRE_LOCKED */
    LED_OPEN_COIL  = 5,
    LED_LOW_BATT   = 6,
    LED_SHORT      = 7,
};
#define LED_MODE_TIMED_FIRST    4

/* ---- timing (fire_state_machine is called at 200 Hz) ----------------------------------------- */
#define TICK_MS                 5
#define DRAW_MS_CAP             20010   /* g_draw_ms stops counting here (unreachable: cutoff at 10 s) */
#define DRAW_CUTOFF_MS          10000   /* hard 10 s firing limit */
#define DRAW_FIRST_TICK_MS      5       /* first held tick: choose targets, start heating */
#define HEATER_PERIOD_MS        20      /* heater_update() every 20 ms ... */
#define HEATER_PHASE_MS         10      /* ... at 10, 30, 50, ... ms */
#define DRAW_MIN_CREDIT_MS      100     /* draws >= 100 ms are added to the usage counter */
#define DRAW_MIN_PUFF_MS        600     /* draws >= 600 ms count as a puff (single-coil rotation) */
#define IDLE_MS_CAP             4020    /* g_idle_ms stops counting at/above this */
#define IDLE_CLEAR_MS           2000    /* 2 s after release: clear flags, show battery LED */
#define LED_SHOW_MS             5000
#define LED_FIRING_MS           2000
#define LED_TIMEOUT_MS          2000
#define LED_OPEN_MS             3000
#define LED_SHORT_MS            8000

/* ---- battery thresholds ---------------------------------------------------------------------- */
#define BATT_REFUSE_MV          3500    /* draw refused below this */
#define BATT_REFUSE_EMPTY_MV    3600    /* ... or below this when the gauge shows 0 % */
#define BATT_SAG_STEP_DOWN_MV   3250    /* while firing: below this, cut setpoints ... */
#define SETPOINT_STEP_DOWN_MV   500     /*   ... by 500 mV per 20 ms ... */
#define SETPOINT_FLOOR_MV       1000    /*   ... while the setpoint is above 1000 mV (so >= ~501 mV) */
#define BATT_RECOVER_MV         3350    /* above this, ramp setpoints back up ... */
#define SETPOINT_STEP_UP_MV     100     /*   ... by 100 mV per 20 ms, up to the target */
#define REST_LOW_MV             3600    /* resting voltage splitting "low battery" / "short" */

/* ---- heater RMS targets, mV (chosen at draw start, re-chosen every 20 ms) -------------------- */
#define TGT_DUAL_LINKDOWN_A     2898
#define TGT_DUAL_LINKDOWN_B     3312
#define TGT_DUAL_WORN_A         3097    /* link up, usage counter > 14 000 */
#define TGT_DUAL_WORN_B         3412
#define TGT_DUAL_LOWBATT        3415    /* link up, resting battery < 3600 mV, both coils */
#define TGT_DUAL_A              3097    /* link up, otherwise */
#define TGT_DUAL_B              3622
#define TGT_SINGLE_WORN         3366    /* single coil, usage counter > 20 000 */
#define TGT_SINGLE              3570
#define USAGE_WORN_DUAL         14000   /* 0.1 s units */
#define USAGE_WORN_SINGLE       20000

/* ---- pre-fire coil check --------------------------------------------------------------------- */
#define PREFIRE_SETTLE_UNITS    80      /* delay_loop(80): FETs fully on before sampling */
#define PREFIRE_OPEN_COUNTS     4060    /* sense average above this (of 4095) = open / no coil */
/* the short threshold is the variable g_short_thresh (3780 counts, set by app_main) */

/* ---- misc ------------------------------------------------------------------------------------ */
#define INPUT_DRAW              0x02u   /* bit in g_input_prev / g_input_edges */
#define SINGLE_COIL_PUFFS       5       /* single mode: switch coil every 5 counted puffs */
#define HEATER_PWM_HZ           2000
#define PF1_CHARGE_PIN          (1u << 1)   /* GPIOF: low = charger present */
#define PA12_DRAW_PIN           (1u << 12)  /* GPIOA: high = drawing */
#define PIN_COIL_A              (1u << 1)   /* PA1, TIM1_CH4 */
#define PIN_COIL_B              (1u << 6)   /* PB6, TIM1_CH3 */
#define TIM_CHANNEL_3           0x08u       /* HAL channel ids */
#define TIM_CHANNEL_4           0x0Cu
#define TIM_OCMODE_PWM1         0x60u
#define TIM_OCMODE_PWM2         0x70u
#define GPIO_SPEED_FREQ_HIGH    2u
#define GPIO_AF1_TIM1           1u          /* PB6 */
#define GPIO_AF13_TIM1          13u         /* PA1 */

/* Start of the Puya/STM32 TIM_HandleTypeDef (htim1 at 0x20000118) */
typedef struct {
    TIM_TypeDef *Instance;
    uint32_t Prescaler;
    uint32_t CounterMode;
    uint32_t Period;
    uint32_t ClockDivision;
    uint32_t RepetitionCounter;
    uint32_t AutoReloadPreload;
} TIM_HandleHead;

typedef struct {
    uint32_t OCMode;
    uint32_t Pulse;
    uint32_t OCPolarity;
    uint32_t OCNPolarity;
    uint32_t OCFastMode;
    uint32_t OCIdleState;
    uint32_t OCNIdleState;
} TIM_OC_InitTypeDef;

/* --------------------------------------------------------------------------------------------- */

/* 08001C90: PWM duty (percent, 0..100) that gives target_mv RMS from a vbat_mv supply.
 *
 * heater_rms_lut[k] = 1000 * sqrt(1 - k/100) for k = 0..99. The search walks i down from 100
 * until lut[100 - i] <= 1000 * target / vbat, i.e. the largest duty whose RMS fraction
 * sqrt(i/100) does not exceed the wanted ratio. If the battery is not above the target, 100 %.
 *
 * Quirk kept from stock: the table has only 100 entries (no 0 at k = 100). For a ratio below 100
 * (target < 10 % of vbat, which the setpoint floor of ~501 mV and a <= 4.2 V cell never produce)
 * the walk reads lut[100] (= batt_mv_table[0], 3580), wraps i to 255 and keeps reading flash
 * before the table; the caller then clamps the oversized duty to 100 %. */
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

/* 08001CCC: LED feedback 2 s after a draw. With the charger present (PF1 low) and the battery
 * not yet full, resume the charging pattern and set the charging flag; otherwise show the
 * battery level for 5 s. (Stock name kept; it does not gate firing.) */
void post_draw_led(void)
{
    if (!(GPIOF->IDR & PF1_CHARGE_PIN) && g_batt_pct < 100) {
        led_set_mode(LED_CHARGING, 0, LED_SHOW_MS);
        g_charge_flags |= CHARGE_ACTIVE;
    } else {
        led_set_mode(LED_BATTERY, 1, LED_SHOW_MS);
    }
}

/* 08002044: pre-fire coil check, run on every draw edge that passed the battery check.
 *
 * Both FETs are switched fully on for delay_loop(80), the coil-sense averages of the 4 ADC
 * records are summed per channel, then the heater is turned off again. With the coil loading
 * the sense node, a healthy coil reads somewhat below full scale:
 *   either average < g_short_thresh (3780)  -> SHORT: lock, status/latch 0x08, LED 7 for 8 s
 *   else either average > 4060              -> OPEN:  lock, status/latch 0x20, LED 5 for 3 s
 * Returns 1 if neither fault flag is set afterwards (the stock caller ignores it). */
int prefire_check(void)
{
    uint16_t sum_pa7 = 0, sum_pa0 = 0;

    g_flags &= ~FLAG_SHORT;
    g_flags &= ~FLAG_OPEN;

    heater_set_a(g_heater_arr);                 /* 100 % on both coils */
    heater_set_b(g_heater_arr);
    TIM1->CNT = g_heater_arr - 1;               /* restart the PWM period now */
    delay_loop(PREFIRE_SETTLE_UNITS);

    for (uint16_t i = 0; i < 4; i++) {
        sum_pa7 += ADC_AVG_SENSE_PA7(i);
        sum_pa0 += ADC_AVG_SENSE_PA0(i);
    }
    heater_off();

    int avg_pa7 = sum_pa7 >> 2;
    int avg_pa0 = sum_pa0 >> 2;

    if (g_short_thresh > avg_pa7 || g_short_thresh > avg_pa0) {
        g_fire_state = FIRE_LOCKED;
        g_flags |= FLAG_SHORT;
        g_fault_latch |= FAULT_SHORT;
        g_status |= STATUS_SHORT;
        led_set_mode(LED_SHORT, 1, LED_SHORT_MS);
    } else if (avg_pa7 > PREFIRE_OPEN_COUNTS || avg_pa0 > PREFIRE_OPEN_COUNTS) {
        g_fire_state = FIRE_LOCKED;
        g_flags |= FLAG_OPEN;
        g_status |= STATUS_OPEN;
        g_fault_latch |= FAULT_OPEN;
        led_set_mode(LED_OPEN_COIL, 1, LED_OPEN_MS);
    }

    return !(g_flags & FLAG_SHORT) && !(g_flags & FLAG_OPEN);
}

/* 08002A70: ADC analog-watchdog trip (supply sag while firing). Heater off immediately. The
 * battery voltage latched at draw start decides what it was: a healthy resting voltage
 * (> 3600 mV) collapsing means a short; otherwise the battery is simply too weak.
 * The LED blink and the lock-out are only started on the first trip (flag not yet set). */
void HAL_ADC_LevelOutOfWindowCallback(void *hadc)
{
    heater_off();

    if (g_rest_mv > REST_LOW_MV) {
        if (!(g_flags & FLAG_SHORT)) {
            g_fire_state = FIRE_LOCKED;
            led_set_mode(LED_SHORT, 1, LED_SHORT_MS);
        }
        g_status |= STATUS_SHORT;
        g_fault_latch |= FAULT_AWD_SHORT;
        g_flags |= FLAG_SHORT;
    } else {
        if (!(g_flags & FLAG_LOW_BATT)) {
            g_fire_state = FIRE_LOCKED;
            led_set_mode(LED_LOW_BATT, 1, LED_SHOW_MS);
        }
        g_status |= STATUS_LOW_BATT;
        g_fault_latch |= FAULT_AWD_LOW_BATT;
        g_flags |= FLAG_LOW_BATT;
    }
}

/* Heater RMS targets by coil mode, dock link and wear (inlined twice in the stock code, at
 * 08004C92 and 080055AA). Coil A target is always written first. */
static void heater_select_targets(void)
{
    if (g_flags & FLAG_DUAL_COIL) {
        if (g_comms & COMMS_LINK_UP) {
            if (g_usage_counter > USAGE_WORN_DUAL) {
                g_target_a_mv = TGT_DUAL_WORN_A;
                g_target_b_mv = TGT_DUAL_WORN_B;
            } else if (g_rest_mv < REST_LOW_MV) {
                g_target_a_mv = TGT_DUAL_LOWBATT;
                g_target_b_mv = TGT_DUAL_LOWBATT;
            } else {
                g_target_a_mv = TGT_DUAL_A;
                g_target_b_mv = TGT_DUAL_B;
            }
        } else {
            g_target_a_mv = TGT_DUAL_LINKDOWN_A;
            g_target_b_mv = TGT_DUAL_LINKDOWN_B;
        }
    } else {
        if (g_usage_counter > USAGE_WORN_SINGLE) {
            g_target_a_mv = TGT_SINGLE_WORN;
            g_target_b_mv = TGT_SINGLE_WORN;
        } else {
            g_target_a_mv = TGT_SINGLE;
            g_target_b_mv = TGT_SINGLE;
        }
    }
}

/* Duty count for one coil: (ARR / 100) * duty%, truncated to 16 bits as in the stock code. */
static uint16_t coil_duty(volatile uint16_t *setpoint_mv)
{
    int per_percent = g_heater_arr / 100;
    return (uint16_t)(per_percent * heater_duty_from_ratio(*setpoint_mv, g_batt_mv));
}

/* 08005598: 20 ms heater regulation step (also the first start at 5 ms).
 *
 * Not firing -> both coils off. Otherwise: keep the device awake, refresh the targets, then
 * move each setpoint toward its target depending on live battery voltage:
 *   vbat < 3250 mV : setpoint -= 500 mV while setpoint > 1000 mV   (sag protection)
 *   vbat > 3350 mV : setpoint += 100 mV while setpoint < target    (recovery)
 *   in between     : hold
 * and drive PWM for constant RMS voltage. Dual mode drives both coils; single mode drives one,
 * switching between A and B every 5 counted puffs. */
void heater_update(void)
{
    if (g_fire_state == FIRE_LOCKED) {
        heater_set_a(0);
        heater_set_b(0);
        return;
    }

    g_sleep_counter = 0;
    heater_select_targets();

    if (g_batt_mv < BATT_SAG_STEP_DOWN_MV) {
        if (g_set_a_mv > SETPOINT_FLOOR_MV)
            g_set_a_mv -= SETPOINT_STEP_DOWN_MV;
        if (g_set_b_mv > SETPOINT_FLOOR_MV)
            g_set_b_mv -= SETPOINT_STEP_DOWN_MV;
    } else if (g_batt_mv > BATT_RECOVER_MV) {
        if (g_set_a_mv < g_target_a_mv)
            g_set_a_mv += SETPOINT_STEP_UP_MV;
        if (g_set_b_mv < g_target_b_mv)
            g_set_b_mv += SETPOINT_STEP_UP_MV;
    }

    if (g_flags & FLAG_DUAL_COIL) {
        heater_set_a(coil_duty(&g_set_a_mv));
        heater_set_b(coil_duty(&g_set_b_mv));
    } else if (g_puff_count % (2 * SINGLE_COIL_PUFFS) < SINGLE_COIL_PUFFS) {
        heater_set_a(coil_duty(&g_set_a_mv));
        heater_set_b(0);
    } else {
        heater_set_a(0);
        heater_set_b(coil_duty(&g_set_b_mv));
    }
}

/* Usage credit for a draw: its length rounded to 0.1 s. */
static void credit_usage(void)
{
    uint16_t tenths = (uint16_t)((g_draw_ms + 50) / 100);
    g_usage_counter += tenths;
    g_gauge_draw_acc += tenths;
}

/* Rising draw edge (part of fire_state_machine). */
static void draw_started(void)
{
    g_sleep_counter = 0;
    g_idle_ms = 0;
    if (g_fire_state == FIRE_LOCKED || !(g_input_edges & INPUT_DRAW))
        return;

    g_status |= STATUS_DRAW;
    g_rest_mv = g_batt_mv;                      /* unloaded battery voltage for this draw */

    if (g_batt_mv < BATT_REFUSE_MV ||
        (g_batt_pct == 0 && g_batt_mv < BATT_REFUSE_EMPTY_MV)) {
        /* battery too low: refuse the draw */
        g_fire_state = FIRE_LOCKED;
        g_flags |= FLAG_LOW_BATT;
        g_fault_latch |= FAULT_LOW_BATT;
        led_set_mode(LED_LOW_BATT, 1, LED_SHOW_MS);
        return;
    }

    g_charge_flags &= ~CHARGE_ACTIVE;
    g_flags &= ~FLAG_SHORT;
    (void)prefire_check();                      /* locks g_fire_state itself on a fault */
    if (!(g_comms & COMMS_LINK_UP))
        g_tx_state = TX_SEND_UNSOLICITED;
}

/* Draw held (part of fire_state_machine). */
static void draw_held(void)
{
    if (g_fire_state == FIRE_LOCKED) {          /* refused / faulted / cut off: stay off */
        g_draw_ms = 0;
        heater_off();
        g_idle_ms = 0;
        return;
    }

    if (g_draw_ms < DRAW_MS_CAP)
        g_draw_ms += TICK_MS;

    if (g_draw_ms == DRAW_CUTOFF_MS) {
        /* 10 s hard cutoff */
        heater_off();
        g_fire_state = FIRE_LOCKED;
        g_draw_ms = 0;
        g_flags &= ~FLAG_FIRING;
        /* Stock quirk: the timer is already zero here, so a cut-off draw credits 0 usage. */
        credit_usage();
        g_draw_ms = 0;
        g_status |= STATUS_TIMEOUT;
        g_fault_latch |= FAULT_TIMEOUT;
        led_set_mode(LED_TIMEOUT, 1, LED_TIMEOUT_MS);
        return;                                 /* note: g_idle_ms is not cleared here */
    }

    if (g_draw_ms % HEATER_PERIOD_MS == HEATER_PHASE_MS) {
        heater_update();
        g_status |= STATUS_HEATING;
        if (!(g_comms & COMMS_LINK_UP))
            g_tx_state = TX_SEND_UNSOLICITED;
    } else if (g_draw_ms == DRAW_FIRST_TICK_MS) {
        /* first held tick: fresh targets, setpoints start at the targets */
        heater_select_targets();
        g_set_a_mv = g_target_a_mv;
        g_set_b_mv = g_target_b_mv;
        heater_update();
        g_flags |= FLAG_FIRING;
        led_set_mode(LED_FIRING, 1, LED_FIRING_MS);
        if (!(g_comms & COMMS_LINK_UP))
            g_tx_state = TX_SEND_UNSOLICITED;
    }
    g_idle_ms = 0;
}

/* No draw (part of fire_state_machine). */
static void draw_idle(void)
{
    /* a draw just ended (or nothing happened): book it */
    if (g_draw_ms >= DRAW_MIN_PUFF_MS)
        g_puff_count++;
    if (g_draw_ms >= DRAW_MIN_CREDIT_MS) {
        credit_usage();
        g_usage_pct = usage_pct(g_usage_counter);
    }
    g_draw_ms = 0;

    if (g_idle_ms < IDLE_MS_CAP)
        g_idle_ms += TICK_MS;
    if (g_idle_ms == IDLE_CLEAR_MS)
        g_flags &= ~FLAG_SHORT;
    if ((g_flags & FLAG_FIRING) && g_idle_ms >= IDLE_CLEAR_MS) {
        g_flags &= ~FLAG_FIRING;
        post_draw_led();
        g_status &= ~(STATUS_DRAW | STATUS_HEATING);
    }

    /* re-arm only when no timed LED pattern (fault blink etc.) is running */
    g_fire_state = (g_led_mode < LED_MODE_TIMED_FIRST) ? FIRE_ARMED : FIRE_LOCKED;
    heater_off();
}

/* 08004AC8: 200 Hz draw state machine (called from app_main on the 5 ms event).
 * A draw counts only if the dock has not inhibited firing and g_fire_inhibit is clear. */
void fire_state_machine(void)
{
    uint8_t inputs = 0;

    if (!(g_comms & COMMS_INHIBIT) && g_fire_inhibit == 0 && (GPIOA->IDR & PA12_DRAW_PIN))
        inputs |= INPUT_DRAW;

    g_input_edges = (g_input_prev ^ inputs) & inputs;
    g_input_prev = inputs;

    if (g_input_edges & INPUT_DRAW)
        draw_started();
    else if (g_input_prev & INPUT_DRAW)
        draw_held();
    else
        draw_idle();
}

/* 08005814: TIM1 as the 2 kHz heater PWM: PB6 = CH3 (coil B, PWM2, CCR 0 = off) and
 * PA1 = CH4 (coil A, PWM1, CCR = ARR = off). The prescaler choice is the vendor's generic
 * helper with freq fixed at 2 kHz: prescaler 2 above 48 MHz, else 1. */
void heater_tim1_init(void)
{
    volatile TIM_HandleHead *htim = (volatile TIM_HandleHead *)FW_htim1;
    GPIO_InitTypeDef gpio;
    TIM_OC_InitTypeDef oc;
    uint32_t freq = HEATER_PWM_HZ;
    uint16_t psc;

    RCC->APBENR2 |= RCC_APBENR2_TIM1EN;             /* __HAL_RCC_TIM1_CLK_ENABLE() */
    volatile uint32_t tmp = RCC->APBENR2 & RCC_APBENR2_TIM1EN;
    (void)tmp;

    uint16_t mhz = SystemCoreClock / 1000000;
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
    g_heater_arr = SystemCoreClock / freq / psc;

    gpio.Pin = PIN_COIL_B;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = GPIO_AF1_TIM1;
    HAL_GPIO_Init(GPIOB, &gpio);
    gpio.Alternate = GPIO_AF13_TIM1;
    gpio.Pin = PIN_COIL_A;
    HAL_GPIO_Init(GPIOA, &gpio);

    htim->Instance = TIM1;
    htim->Period = g_heater_arr - 1;
    htim->Prescaler = psc - 1;
    htim->ClockDivision = 0;
    htim->CounterMode = 0;                          /* up */
    htim->RepetitionCounter = 0;
    htim->AutoReloadPreload = 0;
    if (HAL_TIM_PWM_Init(FW_htim1) != HAL_OK)
        Error_Handler();

    oc.OCMode = TIM_OCMODE_PWM2;                    /* CH3, coil B: CCR = duty */
    oc.OCPolarity = 0;
    oc.OCNPolarity = 0;
    oc.OCIdleState = 0;
    oc.OCNIdleState = 0;
    oc.OCFastMode = 0;
    oc.Pulse = 0;
    if (HAL_TIM_PWM_ConfigChannel(FW_htim1, &oc, TIM_CHANNEL_3) != HAL_OK)
        Error_Handler();

    oc.OCMode = TIM_OCMODE_PWM1;                    /* CH4, coil A: CCR = ARR - duty */
    oc.OCPolarity = 0;
    oc.OCNPolarity = 0;
    oc.OCIdleState = 0;
    oc.OCNIdleState = 0;
    oc.OCFastMode = 0;
    oc.Pulse = g_heater_arr;                        /* = off */
    if (HAL_TIM_PWM_ConfigChannel(FW_htim1, &oc, TIM_CHANNEL_4) != HAL_OK)
        Error_Handler();

    if (HAL_TIM_PWM_Start(FW_htim1, TIM_CHANNEL_3) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_Start(FW_htim1, TIM_CHANNEL_4) != HAL_OK)
        Error_Handler();
}

/* 08005988: before sleep: stop TIM1, gate its clock, and drive both FET gates high (off) as
 * plain GPIO outputs so the coils stay off with TIM1 unpowered. */
void heater_pins_park(void)
{
    GPIO_InitTypeDef gpio = {0};

    HAL_TIM_PWM_Stop(FW_htim1, TIM_CHANNEL_3);
    HAL_TIM_PWM_Stop(FW_htim1, TIM_CHANNEL_4);
    HAL_TIM_PWM_DeInit(FW_htim1);
    RCC->APBENR2 &= ~RCC_APBENR2_TIM1EN;

    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    gpio.Pin = PIN_COIL_B;
    HAL_GPIO_Init(GPIOB, &gpio);
    gpio.Pin = PIN_COIL_A;
    HAL_GPIO_Init(GPIOA, &gpio);

    HAL_GPIO_WritePin(GPIOB, PIN_COIL_B, 1);       /* high = FET off */
    HAL_GPIO_WritePin(GPIOA, PIN_COIL_A, 1);
}
