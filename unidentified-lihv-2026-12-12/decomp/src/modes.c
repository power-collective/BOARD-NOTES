/* REPLACES: fn_08005ed0 fn_08000ddc fn_080008a0 fn_08001d6c fn_08005d58 fn_08001134 fn_08001cdc fn_08000878 fn_080011e6 vdd_mv switch_adc_avg cfg_blank_check cfg_erase_page cfg_program cfg_verify cfg_save cfg_load */
/*
 * modes.c -- idle and notify modes, 3-way switch, puff-tap counter, charger poll, battery
 * voltage / %, config page. Firing is in src/fire.c. See tools/notes_modes.md.
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "fire.h"

extern const uint16_t L_0800731e[];     /* battery ladder, 20 steps of 5 %: 3703..4284 mV (LiHV) */
#define batt_mv_table L_0800731e

#define GPIOF_PORT       ((GPIO_TypeDef *)0x50001400)
#define PIN_PUFF         0x20u          /* PA5: airflow switch, high while drawing */
#define PIN_CHG_STAT     0x08u          /* PF3: charger status, low = charging     */
#define PIN_CHG_VIN      0x01u          /* PF0: charger input sense, low = plugged */

#define CFG_PAGE_ADDR    0x0800F000u
#define CFG_PAGE_SIZE    0x80u
#define CFG_PAGE         ((const volatile uint32_t *)CFG_PAGE_ADDR)
#define g_cfg_ram        ((volatile uint32_t *)0x200009D0)
#define CFG_MAGIC0       0x55AA55AAu
#define CFG_MAGIC1       0x12345678u
#define CFG_MIN_VALID    100000u

/* ============================================================================================
 * Battery
 * ========================================================================================== */

/* 08006CF0: battery voltage in mV from the 4 VREFINT samples: 4914000 / mean (1.2 V * 4095).
 * A mean above 4095 returns g_batt_mv unchanged; raw 0 gives 0xFFFFFFFF (ARMCC divide by 0). */
uint32_t vdd_mv(void)
{
    uint32_t sum = 0;

    for (uint8_t i = 0; i < ADC_ROUNDS; i++)
        sum += g_adc_buf[i * ADC_SLOTS + ADC_SLOT_VREF];
    sum >>= 2;
    if (sum > 0xFFF)
        return g_batt_mv;
    return sum ? 4914000u / sum : 0xFFFFFFFFu;
}

/* 08000878: battery % in 5 % steps: index of the first ladder entry >= mv, times 5 (0..100). */
uint8_t fn_08000878(int mv)
{
    uint8_t i = 0;

    while ((int)batt_mv_table[i] < mv) {
        if (++i >= 20)
            break;
    }
    return (uint8_t)(i * 5);
}

/* the "re-read battery %" block used after charger attach / switch change / wake: 10 fresh
 * vdd_mv() readings ~20 delay units apart, the displayed % only moves up; then a cell above
 * 4200 mV shows at least 90 %. */
static void batt_resample(void)
{
    g_resample_i = 0;
    while (g_resample_i < 10) {
        delay_loop(20);
        g_batt_mv = vdd_mv();
        g_batt_pct_now = fn_08000878((uint16_t)g_batt_mv);
        if ((int)g_batt_pct_now > (int)g_batt_pct)
            g_batt_pct = g_batt_pct_now;
        g_resample_i++;
    }
    g_resample_i = 0;
    if (g_batt_mv > BATT_FULL_MV && (int)g_batt_pct < BATT_FULL_PCT)
        g_batt_pct = BATT_FULL_PCT;
}

/* ============================================================================================
 * Switch (PA2) and taps (PA5)
 * ========================================================================================== */

/* 08005D34: mean of the 4 PA2 samples (switch divider). */
uint32_t switch_adc_avg(void)
{
    uint32_t sum = 0;

    for (uint8_t i = 0; i < ADC_ROUNDS; i++)
        sum += g_adc_buf[i * ADC_SLOTS + ADC_SLOT_SWITCH];
    return sum >> 2;
}

/* 080011E6: all 27 LEDs off (colour 0). */
void fn_080011e6(void)
{
    fn_08001494(0);
}

/* switch moved to SW_HIGH / SW_LOW: 15 s awake; a pending "charge done" screen is dropped */
static void sw_wake(void)
{
    g_idle_ms = 15000;
    if (g_sys & SYS_CHG_DONE_SCR) {
        g_sys &= ~SYS_CHG_DONE_SCR;
        g_ui_15c = 0x900B0;
    }
}

static void sw_changed(void)
{
    g_ev = (g_ev & ~EV_SW_CHANGED) + EV_SW_CHANGED;
    g_ev = (g_ev & ~EV_SW_CHANGED4) + EV_SW_CHANGED4;
}

/* 08000DDC: switch_poll (idle, every ms). PA2 mean:
 *   < 300 -> SW_LOW, 300..1000 -> SW_OFF, > 1000 -> SW_HIGH, each change after > 50 consecutive
 *   out-of-band reads. Also tracks a coarse zone (< 200 / 201..999 / else); its first change
 *   after the boot splash re-reads the battery %. */
void fn_08000ddc(void)
{
    uint16_t sw = (uint16_t)switch_adc_avg();

    if (g_sw_zone_prev != g_sw_zone) {
        g_sw_zone_prev = g_sw_zone;
        if (g_sys & SYS_RESAMPLE_SW) {
            g_sys &= ~SYS_RESAMPLE_SW;
            batt_resample();
        }
        g_sys &= ~SYS_CHG_DONE_SCR;
        g_ui_172 = 0;
        g_flags &= ~FL_CHG_LATCH;
    }
    if (sw < SW_ZONE_SPLIT)
        g_sw_zone = 1;
    else if (sw > SW_ZONE_SPLIT && sw < SW_ADC_HIGH)
        g_sw_zone = 3;
    else
        g_sw_zone = 2;

    if (g_sw_pos == SW_OFF) {
        if (sw >= SW_ADC_LOW && sw <= SW_ADC_HIGH) {
            g_sw_debounce = 0;
            return;
        }
        if ((int)g_sw_debounce <= SW_DEBOUNCE) {
            g_sw_debounce++;
            return;
        }
        fn_080011e6();
        g_sw_debounce = 0;
        g_sw_pos = (sw < SW_ADC_LOW) ? SW_LOW : SW_HIGH;
        g_ui_17c = 0;
        g_ui_state = 1;
        sw_wake();
        sw_changed();
        g_idle_ms = 15000;
    } else if (g_sw_pos == SW_HIGH) {
        if (sw >= SW_ADC_HIGH) {
            g_sw_debounce = 0;
            return;
        }
        if ((int)g_sw_debounce <= SW_DEBOUNCE) {
            g_sw_debounce++;
            fn_08001494(0);
            return;
        }
        g_sw_debounce = 0;
        if (sw < SW_ADC_LOW) {
            g_sw_pos = SW_LOW;
            g_ui_17c = 1;
            sw_wake();
        } else {
            g_sw_pos = SW_OFF;
            g_ui_state = 4;
            g_idle_ms = 0;
        }
        sw_changed();
    } else {
        if (sw <= SW_ADC_LOW) {
            g_sw_debounce = 0;
            return;
        }
        if ((int)g_sw_debounce <= SW_DEBOUNCE) {
            g_sw_debounce++;
            fn_08001494(0);
            return;
        }
        g_sw_debounce = 0;
        if (sw < SW_ADC_HIGH) {
            g_sw_pos = SW_OFF;
            g_ui_state = 4;
            g_idle_ms = 0;
        } else {
            g_sw_pos = SW_HIGH;
            g_ui_17c = 1;
            g_ui_state = 1;
            sw_wake();
        }
        sw_changed();
    }
}

/* 08005D58: tap_detect (idle, switch OFF only). A PA5 press longer than 5 ms after PA5 was low
 * > 20 ms counts one tap and opens the tap window; on release, a gap of 301..1499 ms with >= 3
 * taps sets g_tap_combo (= unlock combo), a gap > 2000 ms resets the count. */
void fn_08005d58(void)
{
    if (HAL_GPIO_ReadPin(GPIOA, PIN_PUFF) == 1) {
        if (g_puff_hi_ms < 5)
            return;
        if (g_ev & EV_PUFF_ARMED) {
            if (g_tap_count == 0)
                g_ev = (g_ev & ~EV_TAP_WINDOW) + EV_TAP_WINDOW;
            g_tap_count++;
            g_ev &= ~EV_PUFF_ARMED;
        }
    } else if (HAL_GPIO_ReadPin(GPIOA, PIN_PUFF) == 0) {
        if (g_idle_ms <= 20)
            return;
        g_ev = (g_ev & ~EV_PUFF_ARMED) + EV_PUFF_ARMED;
        if ((int)g_tap_gap_ms < 1500 && (int)g_tap_gap_ms > 300) {
            if ((int)g_tap_count >= 3) {
                g_tap_combo = 1;
                g_ev &= ~EV_TAP_WINDOW;
                g_tap_gap_ms = 0;
                g_tap_count = 0;
            }
        } else if ((int)g_tap_gap_ms > 2000) {
            g_ev &= ~EV_TAP_WINDOW;
            g_tap_gap_ms = 0;
            g_tap_count = 0;
        }
    }
}

/* ============================================================================================
 * Charger (PF0 / PF3)
 * ========================================================================================== */

/* 08001134: PA0 and PF1 push-pull outputs, driven high (charger unplugged). */
void fn_08001134(void)
{
    GPIO_InitTypeDef g;

    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = 2;
    g.Pin   = 0x01;
    HAL_GPIO_Init(GPIOA, &g);
    HAL_GPIO_WritePin(GPIOA, 0x01, GPIO_PIN_SET);
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = 2;
    g.Pin   = 0x02;
    HAL_GPIO_Init(GPIOF_PORT, &g);
    HAL_GPIO_WritePin(GPIOF_PORT, 0x02, GPIO_PIN_SET);
}

/* 08001CDC: PA0 and PF1 back to floating inputs (charger plugged in). */
void fn_08001cdc(void)
{
    GPIO_InitTypeDef g;

    g.Mode  = GPIO_MODE_INPUT;
    g.Pull  = GPIO_NOPULL;
    g.Speed = 2;
    g.Pin   = 0x01;
    HAL_GPIO_Init(GPIOA, &g);
    g.Mode  = GPIO_MODE_INPUT;
    g.Pull  = GPIO_NOPULL;
    g.Speed = 2;
    g.Pin   = 0x02;
    HAL_GPIO_Init(GPIOF_PORT, &g);
}

/* 080008A0: charger_poll (app_main, every 20 ms in idle unless the OFF screen is up).
 * Charging = PF3 low or PF0 low. On attach: optional battery re-read, PA0/PF1 to inputs, charge
 * screen; while charging g_charge_acc += 10 ms. On detach: PA0/PF1 driven high, 30 s screen. */
void fn_080008a0(void)
{
    if (HAL_GPIO_ReadPin(GPIOF_PORT, PIN_CHG_STAT) == 0 ||
        HAL_GPIO_ReadPin(GPIOF_PORT, PIN_CHG_VIN) == 0) {
        if (!(g_flags & FL_CHG_LATCH)) {
            if (g_sys & SYS_RESAMPLE_CHG) {
                g_sys &= ~SYS_RESAMPLE_CHG;
                batt_resample();
            }
            g_sys &= ~SYS_CHG_DONE_SCR;
            fn_08001cdc();
            g_ev &= ~EV_SW_CHANGED4;
            g_ui_150 = 0;
            if (g_sw_pos == 0) {
                g_ui_state = 0;
            } else {
                g_flags &= ~FL_SCREEN_TL;
                g_ui_state = 9;
                g_ui_178 = 0;
            }
        }
        if ((int)g_batt_pct > 1)
            g_flat_fire_ms = 0;
        g_flags = (g_flags & ~FL_CHG_LATCH) + FL_CHG_LATCH;
        g_idle_ms = 0;
        g_flags = (g_flags & ~FL_CHARGING) + FL_CHARGING;
        g_charge_acc = g_charge_acc + 10;
    } else {
        if (g_flags & FL_CHG_LATCH) {
            fn_08001134();
            if (g_sys & SYS_CHG_DONE_SCR) {
                g_idle_ms = 30000;
                g_sys &= ~SYS_CHG_DONE_SCR;
                g_ui_15c = 0;
            } else {
                g_off_drawn = 0;
                g_ui_160 = 0;
            }
            g_ui_150 = 0;
        }
        g_flags &= ~FL_CHG_LATCH;
        g_flags &= ~FL_CHARGING;
        ram_0102_b = 0;
        ram_0104_h = 0;
    }
}

/* ============================================================================================
 * Idle mode
 * ========================================================================================== */

/* 08005ED0: mode_idle, one step per 1 ms tick.
 *   switch poll, tap counting (OFF), switch-change screens, puff start on PA5 (> 50 ms high,
 *   not after a notify until released, not while charging, not in OFF), the post-puff / post-
 *   switch screen timeline (2.1 s / 4 s / 5.1 s), displayed-% bookkeeping (drain and charge
 *   rates chosen every second from the gap between displayed and measured %), STOP after 20 s
 *   (3 s in OFF). */
void fn_08005ed0(void)
{
    if (!(g_flags & FL_TICK_1MS))
        return;
    g_flags &= ~FL_TICK_1MS;

    g_mode_ms++;
    if (g_mode_ms == 60000)
        g_mode_ms = 20000;

    if (g_sw_pos == SW_OFF)
        fn_08005d58();
    if (g_tap_combo == 1 && g_idle_ms >= 3000)
        g_tap_combo = 0;

    fn_08000ddc();

    if (g_ev & EV_SW_CHANGED) {
        g_ev &= ~EV_SW_CHANGED;
        g_ui_tick_106 = 0;
        g_ui_14a = 0;
        g_ui_15a = 0;
        g_flags &= ~FL_SCREEN_TL;
        if (g_sw_pos == SW_LOW) {
            fn_08004ea8();
        } else if (g_sw_pos == SW_HIGH) {
            if (g_tap_combo == 1) {
                g_mode = MODE_NOTIFY;
                g_mode_ms = 0;
                g_flags &= ~FL_SCREEN_TL;
                g_tap_combo = 0;
                g_ev = (g_ev & ~EV_SW_CHANGED) + EV_SW_CHANGED;
            } else {
                fn_08004ea8();
            }
        } else if (g_sw_pos == SW_OFF) {
            g_ui_156 = 0;
            g_ui_154 = 0;
        }
    }

    if (HAL_GPIO_ReadPin(GPIOA, PIN_PUFF) == 1 && g_sw_pos != 0 && !(g_flags & FL_CHARGING)) {
        if (!(g_flags & FL_WAIT_RELEASE) && g_puff_hi_ms > 50) {
            fn_08004ea8();
            fn_08001494(0);
            g_batt_mv_fire = g_batt_mv;
            if (fn_08005c74()) {
                g_liquid_pct = fn_08001670(g_usage_ms);
                HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);
                g_mode = MODE_FIRE;
                g_mode_ms = 0;
            } else {
                g_mode = MODE_NOTIFY;
                g_mode_ms = 0;
                g_flags &= ~FL_SCREEN_TL;
            }
        }
    } else {
        g_flags &= ~FL_WAIT_RELEASE;
    }

    if ((g_flags & FL_SCREEN_TL) && !(g_flags & FL_CHARGING)) {
        if (g_sw_pos != 0) {
            if (g_mode_ms == 1)
                g_ui_14c = 0;
            if (g_mode_ms <= 2100 && g_ui_17e != 1) {
                fn_08001890();
            } else if (g_mode_ms <= 4000) {
                fn_08001998();
            } else if (g_mode_ms <= 5100) {
                fn_0800190c();
            } else {
                g_ui_14c = 0;
                g_ui_14a = 0;
                g_ui_158 = 0;
                g_flags &= ~FL_SCREEN_TL;
                g_ui_state = 6;
                g_idle_ms = 15000;
            }
        } else {
            g_ui_14a = 0;
            g_ui_state = 4;
        }
    } else {
        g_flags &= ~FL_SCREEN_TL;
    }

    /* displayed % down by one per g_drain_step fired ms */
    if (g_mode_ms == 1 && g_drain_acc >= g_drain_step) {
        g_drain_acc = g_drain_acc - g_drain_step;
        if ((int)g_batt_pct > 0)
            g_batt_pct--;
    }

    /* once a second: pick drain / charge rates from displayed vs measured % */
    if (g_mode_ms % 1000 == 0) {
        g_batt_pct_now = fn_08000878((uint16_t)g_batt_mv);
        int disp = g_batt_pct, now = g_batt_pct_now;
        if (disp >= now + 20)      { g_drain_step = 1900;  g_charge_step = 57000; }
        else if (disp >= now + 10) { g_drain_step = 2600;  g_charge_step = 39000; }
        else if (disp >= now + 5)  { g_drain_step = 3300;  g_charge_step = 27000; }
        else if (now >= disp + 20) { g_drain_step = 11000; g_charge_step = 8000; }
        else if (now >= disp + 10) { g_drain_step = 7400;  g_charge_step = 11000; }
        else if (now >= disp + 5)  { g_drain_step = 6500;  g_charge_step = 16000; }
        else                       { g_drain_step = 4800;  g_charge_step = 19000; }
    }

    if ((g_flags & FL_CHARGING) && !(g_flags & FL_SCREEN_TL)) {
        /* displayed % up by one per g_charge_step charging ms */
        if (g_charge_acc >= g_charge_step) {
            g_charge_acc = g_charge_acc - g_charge_step;
            if ((int)g_batt_pct < 100)
                g_batt_pct++;
        }
        if (g_ui_state != 4)
            fn_0800131c();
        else
            g_ui_150 = 0;
    } else if (!(g_flags & FL_CHARGING)) {
        if (g_off_drawn == 0 && g_sw_pos != 0) {
            fn_08001818();
        } else if (g_off_drawn == 0 && g_sw_pos == 0) {
            fn_08005ab8(0xFF);
            g_off_drawn = 1;
            g_ui_160 = 0;
        } else {
            g_ui_tick_106 = 0;
        }
    }

    fn_080019c4(g_ui_state);

    if (g_idle_ms > SLEEP_AFTER_MS || (g_sw_pos == SW_OFF && g_idle_ms > SLEEP_AFTER_OFF_MS)) {
        g_idle_ms = 0;
        fn_0800660c();
        g_mode_ms = 0;
        if (g_sys & SYS_RESAMPLE_WAKE) {
            g_sys &= ~SYS_RESAMPLE_WAKE;
            batt_resample();
        }
        g_ev = (g_ev & ~EV_WOKE) + EV_WOKE;
        pls_init();
        pls_fill(0);
        fn_08001494(0);
    }
}

/* ============================================================================================
 * Notify mode
 * ========================================================================================== */

/* leave notify mode: back to idle, 10 s awake, puff must be released first */
static void notify_exit(void)
{
    g_mode = MODE_IDLE;
    g_mode_ms = 0;
    g_idle_ms = 10000;
    g_flags = (g_flags & ~FL_WAIT_RELEASE) + FL_WAIT_RELEASE;
    g_ui_state = 10;
}

/* blink pattern used by NT_OPEN / NT_SHORT: all indicators on at ms%1000 == 500, off at == 1 */
static void notify_blink(uint32_t phase_ms)
{
    if (phase_ms == 1) {
        fn_080011f0((uint8_t)g_batt_pct, 0);
        fn_080016a4(fn_08001670(g_usage_ms), 0);
        fn_080014f0(g_sw_pos, 0);
        fn_08005ab8(0);
    } else if (phase_ms == 500) {
        fn_080011f0((uint8_t)g_batt_pct, 100);
        fn_080016a4(fn_08001670(g_usage_ms), 100);
        fn_080014f0(g_sw_pos, 150);
        fn_08005ab8(100);
    }
}

/* 08001D6C: mode_notify, one step per 1 ms tick; shows the highest-priority reason:
 *   NT_CUTOFF 3 s, NT_OPEN 3 s, NT_SHORT 8 s, NT_LOWBAT 5 s (also zeroes the displayed %),
 *   NT_EMPTY 5 s or until PA5 pressed, EV_SW_CHANGED (tap combo) 5 s then switch forced OFF,
 *   NT_BOOT 1.5 s (battery % re-read after 1 s); nothing pending -> idle at once. */
void fn_08001d6c(void)
{
    if (!(g_flags & FL_TICK_1MS))
        return;
    g_flags &= ~FL_TICK_1MS;
    g_mode_ms++;
    if (g_mode_ms == 1) {
        g_ui_state = 10;
        fn_080019c4(g_ui_state);
    }

    if (g_fault & NT_CUTOFF) {
        if (g_mode_ms % 1000 == 1) {
            g_ui_state = 10;
            fn_080019c4(g_ui_state);
            fn_080014f0(g_sw_pos, 0);
        } else if (g_mode_ms % 1000 == 500) {
            g_ui_state = 11;
            fn_080019c4(g_ui_state);
            fn_080014f0(g_sw_pos, 150);
        }
        if (g_mode_ms < 3000)
            return;
        g_fault &= ~NT_CUTOFF;
        notify_exit();
        return;
    }
    if (g_fault & NT_OPEN) {
        notify_blink(g_mode_ms % 1000);
        if (g_mode_ms < 3000)
            return;
        g_fault &= ~NT_OPEN;
        notify_exit();
        return;
    }
    if (g_fault & NT_SHORT) {
        notify_blink(g_mode_ms % 1000);
        if (g_mode_ms < 8000)
            return;
        g_fault &= ~NT_SHORT;
        notify_exit();
        return;
    }
    if (g_fault & NT_LOWBAT) {
        if (g_mode_ms % 1000 == 1) {
            fn_080011f0(0, 0);
            fn_08005ab8(0);
        } else if (g_mode_ms % 1000 == 500) {
            fn_080011f0(0, 0xFF);
            fn_08005ab8(0xFF);
        }
        if (g_mode_ms < 5000)
            return;
        g_fault &= ~NT_LOWBAT;
        g_batt_pct = 0;
        notify_exit();
        g_flags &= ~FL_SCREEN_TL;
        return;
    }
    if (g_fault & NT_EMPTY) {
        if (g_mode_ms % 1000 == 1)
            fn_080016a4(fn_08001670(g_usage_ms), 0);
        else if (g_mode_ms % 1000 == 500)
            fn_080016a4(fn_08001670(g_usage_ms), 100);
        if (g_mode_ms < 5000 && HAL_GPIO_ReadPin(GPIOA, PIN_PUFF) != 1)
            return;
        g_fault &= ~NT_EMPTY;
        g_mode = MODE_IDLE;
        g_mode_ms = 0;
        g_idle_ms = 10000;
        g_flags &= ~FL_WAIT_RELEASE;
        g_ui_state = 10;
        return;
    }
    if (g_ev & EV_SW_CHANGED) {
        if (g_mode_ms % 1000 == 1) {
            pls_fill(0);
            fn_08001270(9, 100);
            fn_08001734(15, 100);
        }
        if (g_mode_ms < 5000)
            return;
        g_ev &= ~EV_SW_CHANGED;
        g_mode = MODE_IDLE;
        g_mode_ms = 0;
        g_idle_ms = 0;
        g_flags = (g_flags & ~FL_WAIT_RELEASE) + FL_WAIT_RELEASE;
        g_ui_state = 10;
        g_sw_pos = SW_OFF;
        return;
    }
    if (g_fault & NT_BOOT) {
        if (g_mode_ms >= 1000) {
            g_batt_pct_now = fn_08000878((uint16_t)g_batt_mv);
            if ((int)g_batt_pct_now > (int)g_batt_pct)
                g_batt_pct = g_batt_pct_now;
        }
        if (g_mode_ms % 1000 == 1) {
            pls_fill(0);
            fn_08001270(9, 100);
            fn_08001734(15, 100);
        }
        if (g_mode_ms < 1500)
            return;
        g_fault &= ~NT_BOOT;
        g_sys = (g_sys & ~SYS_RESAMPLE_WAKE) + SYS_RESAMPLE_WAKE;
        g_sys = (g_sys & ~SYS_RESAMPLE_SW) + SYS_RESAMPLE_SW;
        g_mode = MODE_IDLE;
        g_mode_ms = 0;
        g_idle_ms = 20000;
        g_flags = (g_flags & ~FL_WAIT_RELEASE) + FL_WAIT_RELEASE;
        g_ui_state = 10;
        if (g_batt_mv > BATT_FULL_MV && (int)g_batt_pct < BATT_FULL_PCT)
            g_batt_pct = BATT_FULL_PCT;
        return;
    }
    g_mode = MODE_IDLE;
    g_mode_ms = 0;
    g_idle_ms = 0;
    g_flags = (g_flags & ~FL_WAIT_RELEASE) + FL_WAIT_RELEASE;
}

/* ============================================================================================
 * Config page (0x0800F000)
 * ========================================================================================== */

/* 080007CC: every word of the page must read 0xFFFFFFFF, else Error_Handler (hangs). */
void cfg_blank_check(void)
{
    for (uint32_t off = 0; off < CFG_PAGE_SIZE; off += 4)
        if (CFG_PAGE[off / 4] != 0xFFFFFFFFu)
            Error_Handler();
}

/* 080007F0: erase the config page. */
void cfg_erase_page(void)
{
    struct { uint32_t TypeErase, PageAddress, NbPages; } erase;
    uint32_t page_error = 0;

    erase.TypeErase   = 2;
    erase.PageAddress = CFG_PAGE_ADDR;
    erase.NbPages     = 1;
    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK)
        Error_Handler();
}

/* 0800081C: program the 128-byte page from g_cfg_ram (0x200009D0), retrying until it succeeds. */
void cfg_program(void)
{
    uint32_t addr = CFG_PAGE_ADDR;
    volatile uint32_t *src = g_cfg_ram;

    while (addr < CFG_PAGE_ADDR + CFG_PAGE_SIZE) {
        if (HAL_FLASH_Program(1, addr, (uint32_t *)src) == HAL_OK) {
            addr += CFG_PAGE_SIZE;
            src  += CFG_PAGE_SIZE / 4;
        }
    }
}

/* 08000848: verify the page against g_cfg_ram, Error_Handler on mismatch. */
void cfg_verify(void)
{
    for (uint32_t off = 0; off < CFG_PAGE_SIZE; off += 4)
        if (g_cfg_ram[off / 4] != CFG_PAGE[off / 4])
            Error_Handler();
}

/* 08005B34: save the lifetime heating time: { 0x55AA55AA, usage_ms, 0x12345678, ... }. */
void cfg_save(uint32_t usage_ms)
{
    g_cfg_ram[0] = CFG_MAGIC0;
    g_cfg_ram[1] = usage_ms;
    g_cfg_ram[2] = CFG_MAGIC1;
    HAL_FLASH_Unlock();
    cfg_erase_page();
    cfg_blank_check();
    cfg_program();
    HAL_FLASH_Lock();
    cfg_verify();
}

/* 08005B6C: boot. Copy flash words 0..2 to g_cfg_ram[3..5]; return the stored heating time if
 * both magics match and it is > 100000 ms, else 0. */
uint32_t cfg_load(void)
{
    g_cfg_ram[3] = CFG_PAGE[0];
    g_cfg_ram[4] = CFG_PAGE[1];
    g_cfg_ram[5] = CFG_PAGE[2];
    if (g_cfg_ram[3] != CFG_MAGIC0 || g_cfg_ram[5] != CFG_MAGIC1)
        return 0;
    if (g_cfg_ram[4] <= CFG_MIN_VALID)
        return 0;
    return g_cfg_ram[4];
}
