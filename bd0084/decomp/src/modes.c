/* REPLACES: fn_08006a00 fn_08000dd0 fn_08000ae4 fn_080020c0 fn_08006028 fn_0800115c fn_08002030 fn_08000abc fn_08006244 fn_08006190 fn_08006220 fn_080065e4 vdd_mv switch_adc_avg cfg_blank_check cfg_erase_page cfg_program cfg_verify cfg_save cfg_load */
/*
 * modes.c -- idle and notify modes, 3-way switch, puff-tap counter, charger poll, battery
 * voltage / %, 7-segment battery display state machine, config page. Firing is in src/fire.c.
 * See tools/notes_modes.md.
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "fire.h"

extern const uint16_t L_08008070[];     /* battery ladder, 20 steps of 5 %: 3703..4284 mV (LiHV) */
#define batt_mv_table L_08008070
extern const uint8_t L_08008048[];      /* L_08008048 + 1 = 7-segment font, digits 0..9 */
#define seg_font (L_08008048 + 1)

#define GPIOF_PORT       ((GPIO_TypeDef *)0x50001400)
#define PIN_PUFF         0x20u          /* PA5: airflow switch, high while drawing */
#define PIN_CHG_STAT     0x08u          /* PF3: charger status, low = charging     */
#define PIN_CHG_VIN      0x01u          /* PF0: charger input sense, low = plugged */

#define CFG_PAGE_ADDR    0x0800F000u
#define CFG_PAGE_SIZE    0x80u
#define CFG_PAGE         ((const volatile uint32_t *)CFG_PAGE_ADDR)
#define g_cfg_ram        ((volatile uint32_t *)0x200009F4)
#define CFG_MAGIC0       0x55AA55AAu
#define CFG_MAGIC1       0x12345678u
#define CFG_MIN_VALID    100000u

static inline uint32_t umod(uint32_t n, uint32_t d) { return (uint32_t)(__rt_uidivmod(n, d) >> 32); }

/* ============================================================================================
 * Battery
 * ========================================================================================== */

/* 080079C8: battery voltage in mV from the 4 VREFINT samples: 4914000 / mean (1.2 V * 4095).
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

/* 08000ABC: battery % in 5 % steps: index of the first ladder entry >= mv, times 5 (0..100). */
uint8_t fn_08000abc(int mv)
{
    uint8_t i = 0;

    while ((int)batt_mv_table[i] < mv) {
        if (++i >= 20)
            break;
    }
    return (uint8_t)(i * 5);
}

/* the "re-read battery %" block (charger attach / switch-zone change / wake): 10 fresh vdd_mv()
 * readings 20 delay units apart, the displayed % only moves up; then > 4200 mV shows >= 90 %. */
static void batt_resample(void)
{
    g_resample_i = 0;
    while (g_resample_i < 10) {
        delay_loop(20);
        g_batt_mv = vdd_mv();
        g_batt_pct_now = fn_08000abc((uint16_t)g_batt_mv);
        if ((int)g_batt_pct_now > (int)g_batt_pct)
            g_batt_pct = g_batt_pct_now;
        g_resample_i++;
    }
    g_resample_i = 0;
    if (g_batt_mv > BATT_FULL_MV && (int)g_batt_pct < BATT_FULL_PCT)
        g_batt_pct = BATT_FULL_PCT;
}

/* ============================================================================================
 * 7-segment display (new vs BD0085): g_seg[0] state, [1..6] outputs, g_seg_ms timer
 * ========================================================================================== */

/* 08006220: all six 7-seg outputs on (0xFF) or off. */
void fn_08006220(int on)
{
    for (uint8_t i = 0; i < 6; i++)
        g_seg[SEG_HUND_A + i] = on ? 0xFF : 0;
}

/* 08006190: show a number 0..100 (on > 0): "1" of the hundreds when >= 100, tens digit only
 * when >= 10, units digit always; on <= 0 blanks the digits. */
void fn_08006190(int value, int on)
{
    bcd_split((uint32_t)value);
    if (on > 0) {
        if (value >= 100) {
            g_seg[SEG_HUND_B] = 1;
            g_seg[SEG_HUND_A] = 1;
            g_seg[SEG_TENS]   = seg_font[g_bcd_tens];
            g_seg[SEG_ONES]   = seg_font[g_bcd_ones];
        } else {
            g_seg[SEG_HUND_B] = 0;
            g_seg[SEG_HUND_A] = 0;
            g_seg[SEG_TENS]   = value >= 10 ? seg_font[g_bcd_tens] : 0;
            g_seg[SEG_ONES]   = seg_font[g_bcd_ones];
        }
    } else {
        g_seg[SEG_HUND_A] = 0;
        g_seg[SEG_HUND_B] = 0;
        g_seg[SEG_TENS]   = 0;
        g_seg[SEG_ONES]   = 0;
    }
}

/* 080065E4: "boost" indicator: lit when on > 0 and the switch is in LOW (dual coil). */
void fn_080065e4(int on)
{
    if (on > 0 && g_sw_pos == SW_LOW)
        g_seg[SEG_BOOST] = 1;
    else
        g_seg[SEG_BOOST] = 0;
}

static void seg_set(uint8_t h1, uint8_t h2, uint8_t tens, uint8_t ones, uint8_t dot, uint8_t boost)
{
    g_seg[SEG_HUND_A] = h1;
    g_seg[SEG_HUND_B] = h2;
    g_seg[SEG_TENS]   = tens;
    g_seg[SEG_ONES]   = ones;
    g_seg[SEG_DOT]    = dot;
    g_seg[SEG_BOOST]  = boost;
}

/* 08006244: 7-segment state machine (app_main, every 1 ms battery-sample tick).
 *  g_seg_ms counts while the state is not 0 (wraps at 5000).
 *  0 off; 1 error code: "01" at 1 ms, blank 500, "04" 1000, blank 1500, off after 2 s;
 *  2 battery % + dot + boost indicator; 3 battery % with the dot blinking at 1 Hz (charging);
 *  4 boot animation (all on 0.5 s, then segment patterns, blank, off after 1.6 s);
 *  5 and others: nothing (locked by fn_08006610). */
void fn_08006244(void)
{
    if (g_seg[SEG_STATE] != 0) {
        g_seg_ms++;
        if ((int)g_seg_ms >= 5000)
            g_seg_ms = 0;
    } else {
        g_seg_ms = 0;
    }

    switch (g_seg[SEG_STATE]) {
    case 0:
        fn_08006220(0);
        break;
    case 1: {
        if (g_seg_ms == 1)
            seg_set(0, 0, 0, 0, 0, 0);
        int r = (int)g_seg_ms % 2000;
        if (r == 1) {
            g_seg[SEG_TENS] = seg_font[0];
            g_seg[SEG_ONES] = seg_font[1];
        } else if ((int)g_seg_ms % 2000 == 500) {
            fn_08006220(0);
        } else if ((int)g_seg_ms % 2000 == 1000) {
            g_seg[SEG_TENS] = seg_font[0];
            g_seg[SEG_ONES] = seg_font[4];
        } else if ((int)g_seg_ms % 2000 == 1500) {
            fn_08006220(0);
        }
        if ((int)g_seg_ms > 2000) {
            fn_08006220(0);
            g_seg[SEG_STATE] = 0;
            g_seg_ms = 0;
        }
        break;
    }
    case 2:
        g_seg[SEG_DOT] = 1;
        fn_08006190(g_batt_pct_b, 0xFF);
        fn_080065e4(0xFF);
        break;
    case 3:
        fn_08006190(g_batt_pct_b, 0xFF);
        if ((int)g_seg_ms % 2000 == 1)
            g_seg[SEG_DOT] = 1;
        else if ((int)g_seg_ms % 2000 == 1000)
            g_seg[SEG_DOT] = 0;
        if ((int)g_seg_ms > 2000)
            g_seg_ms = 0;
        break;
    case 4: {
        int t = g_seg_ms;
        if (t < 500)
            seg_set(1, 1, seg_font[8], seg_font[8], 1, 1);
        else if (t < 600)
            seg_set(1, 1, seg_font[8], seg_font[8], 1, 0);
        else if (t < 700)
            seg_set(1, 1, 0x7E, 0x7E, 1, 0);
        else if (t < 800)
            seg_set(0, 1, 0x5C, 0x5C, 1, 0);
        else if (t < 900)
            seg_set(0, 1, 0x1C, 0x1C, 1, 0);
        else if (t < 1000)
            seg_set(0, 0, 0x08, 0x08, 1, 0);
        else if (t < 1100)
            seg_set(0, 0, 0, 0, 1, 0);
        else if (t < 1600)
            seg_set(0, 0, 0, 0, 0, 0);
        else {
            fn_08006220(0);
            g_seg[SEG_STATE] = 0;
            g_seg_ms = 0;
        }
        break;
    }
    default:
        break;
    }
}

/* ============================================================================================
 * Switch (PA2) and taps (PA5)
 * ========================================================================================== */

/* 08006004: mean of the 4 PA2 samples (switch divider). */
uint32_t switch_adc_avg(void)
{
    uint32_t sum = 0;

    for (uint8_t i = 0; i < ADC_ROUNDS; i++)
        sum += g_adc_buf[i * ADC_SLOTS + ADC_SLOT_SWITCH];
    return sum >> 2;
}

/* a pending "charge done" screen is dropped when the switch moves to HIGH / LOW */
static void sw_drop_chg_done(void)
{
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

/* switch moved to OFF: RGB LED shows where it came from (HIGH orange / LOW pink), 7-seg
 * battery display, UI state 4, sleep timer restarted */
static void sw_to_off(uint8_t from, uint8_t r, uint8_t g, uint8_t b)
{
    g_sw_pos = SW_OFF;
    g_off_colour = from;
    fn_080054f4(r, g, b);
    fn_08006610(2, 0);
    g_ui_state = 4;
    g_idle_ms = 0;
}

/* switch moved from HIGH/LOW to the other active position: 15 s awake */
static void sw_to_active(uint8_t pos)
{
    g_sw_pos = pos;
    g_ui_17c = 1;
    g_off_drawn = 1;
    g_idle_ms = 15000;
    sw_drop_chg_done();
}

/* 08000DD0: switch_poll (idle, every ms). PA2 mean:
 *   < 300 -> SW_LOW, 300..1000 -> SW_OFF, > 1000 -> SW_HIGH, each change after > 50 consecutive
 *   out-of-band reads (7-seg blanked while debouncing). Also tracks a coarse zone (< 200 /
 *   201..999 / else); its first change after the boot splash re-reads the battery %. */
void fn_08000dd0(void)
{
    uint16_t sw = (uint16_t)switch_adc_avg();

    if (g_sw_zone_prev != g_sw_zone) {
        g_sw_zone_prev = g_sw_zone;
        if (g_sys & SYS_RESAMPLE_SW) {
            g_sys &= ~SYS_RESAMPLE_SW;
            batt_resample();
        }
        g_sys &= ~SYS_CHG_DONE_SCR;
        g_ui_16c = 0;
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
            fn_08006174();
            return;
        }
        fn_080011fe();
        g_sw_debounce = 0;
        g_sw_pos = (sw < SW_ADC_LOW) ? SW_LOW : SW_HIGH;
        g_ui_17c = 0;
        g_ui_state = 1;
        sw_drop_chg_done();
        sw_changed();
        g_idle_ms = 13500;
    } else if (g_sw_pos == SW_HIGH) {
        if (sw >= SW_ADC_HIGH) {
            g_sw_debounce = 0;
            return;
        }
        if ((int)g_sw_debounce <= SW_DEBOUNCE) {
            g_sw_debounce++;
            fn_08006174();
            return;
        }
        g_sw_debounce = 0;
        if (sw < SW_ADC_LOW)
            sw_to_active(SW_LOW);
        else
            sw_to_off(1, 100, 50, 30);
        sw_changed();
    } else {
        if (sw <= SW_ADC_LOW) {
            g_sw_debounce = 0;
            return;
        }
        if ((int)g_sw_debounce <= SW_DEBOUNCE) {
            g_sw_debounce++;
            fn_08006174();
            return;
        }
        g_sw_debounce = 0;
        if (sw < SW_ADC_HIGH)
            sw_to_off(2, 100, 30, 60);
        else
            sw_to_active(SW_HIGH);
        sw_changed();
    }
}

/* 08006028: tap_detect (idle, switch OFF only). A PA5 press of >= 5 ms after PA5 was low > 20 ms
 * counts one tap and opens the tap window; on release, a gap of 301..1499 ms with >= 3 taps sets
 * g_tap_combo, a gap > 2000 ms resets the count. */
void fn_08006028(void)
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

/* 0800115C: PA0 and PF1 push-pull outputs, driven high (charger unplugged). */
void fn_0800115c(void)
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

/* 08002030: PA0 and PF1 back to floating inputs (charger plugged in). */
void fn_08002030(void)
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

/* 08000AE4: charger_poll (app_main, every 20 ms in idle unless UI state 4).
 * Charging = PF3 low or PF0 low. On attach: optional battery re-read, PA0/PF1 to inputs, charge
 * screen (UI state 9) unless the switch is OFF; while charging g_charge_acc += 10 ms. On detach:
 * PA0/PF1 driven high, 30 s "charge done" screen. Same as BD0085 except that the attach edge no
 * longer clears g_ui_150. */
void fn_08000ae4(int unused)
{
    (void)unused;
    if (HAL_GPIO_ReadPin(GPIOF_PORT, PIN_CHG_STAT) == 0 ||
        HAL_GPIO_ReadPin(GPIOF_PORT, PIN_CHG_VIN) == 0) {
        if (!(g_flags & FL_CHG_LATCH)) {
            if (g_sys & SYS_RESAMPLE_CHG) {
                g_sys &= ~SYS_RESAMPLE_CHG;
                batt_resample();
            }
            g_sys &= ~SYS_CHG_DONE_SCR;
            fn_08002030();
            g_ev &= ~EV_SW_CHANGED4;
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
            fn_0800115c();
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

/* 08006A00: mode_idle, one step per 1 ms tick.
 *   switch poll, tap counting (OFF), switch-change screens, puff start on PA5 (>= 5 ms high, not
 *   after a notify until released, not while charging, not in OFF), the post-puff / post-switch
 *   screen timeline (2.0 s nothing / 3.1 s fn_08001de4), displayed-% bookkeeping (drain and
 *   charge rates chosen every second), STOP after 20 s (1.6 s in OFF). */
void fn_08006a00(void)
{
    if (!(g_flags & FL_TICK_1MS))
        return;
    g_flags &= ~FL_TICK_1MS;

    g_mode_ms++;
    if (g_mode_ms == 60000)
        g_mode_ms = 20000;

    if (g_sw_pos == SW_OFF)
        fn_08006028();
    if (g_tap_combo == 1 && g_idle_ms >= 3000)
        g_tap_combo = 0;

    fn_08000dd0();

    if (g_ev & EV_SW_CHANGED) {
        g_ev &= ~EV_SW_CHANGED;
        g_ui_tick_106 = 0;
        g_ui_14a = 0;
        g_ui_15a = 0;
        g_flags &= ~FL_SCREEN_TL;
        if (g_sw_pos == SW_LOW) {
            fn_08004f30();
        } else if (g_sw_pos == SW_HIGH) {
            if (g_tap_combo == 1) {
                g_mode = MODE_NOTIFY;
                g_mode_ms = 0;
                g_flags &= ~FL_SCREEN_TL;
                g_tap_combo = 0;
                g_ev = (g_ev & ~EV_SW_CHANGED) + EV_SW_CHANGED;
            } else {
                fn_08004f30();
            }
        } else if (g_sw_pos == SW_OFF) {
            g_ui_156 = 0;
            g_ui_154 = 0;
        }
    }

    if (HAL_GPIO_ReadPin(GPIOA, PIN_PUFF) == 1 && g_sw_pos != 0 && !(g_flags & FL_CHARGING)) {
        if (!(g_flags & FL_WAIT_RELEASE) && g_puff_hi_ms > 4) {
            g_ui_17c = 1;
            g_batt_mv_fire = g_batt_mv;
            if (fn_08005f44()) {
                g_liquid_pct = liquid_remaining_pct(g_usage_ms);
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
                g_ui_14a = 0;
            if (g_mode_ms > 2000) {
                if (g_mode_ms <= 3100) {
                    fn_08001de4();
                } else {
                    g_ui_14a = 0;
                    g_ui_158 = 0;
                    g_flags &= ~FL_SCREEN_TL;
                    g_ui_state = 6;
                    g_idle_ms = 15000;
                }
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
    if (umod(g_mode_ms, 1000) == 0) {
        g_batt_pct_now = fn_08000abc((uint16_t)g_batt_mv);
        int disp = g_batt_pct, now = g_batt_pct_now;
        if (disp >= now + 20)      { g_drain_step = 2200;  g_charge_step = 51000; }
        else if (disp >= now + 10) { g_drain_step = 3100;  g_charge_step = 35000; }
        else if (disp >= now + 5)  { g_drain_step = 3900;  g_charge_step = 24000; }
        else if (now >= disp + 20) { g_drain_step = 13000; g_charge_step = 7200; }
        else if (now >= disp + 10) { g_drain_step = 9400;  g_charge_step = 10000; }
        else if (now >= disp + 5)  { g_drain_step = 8000;  g_charge_step = 14000; }
        else                       { g_drain_step = 5900;  g_charge_step = 12500; }
    }

    if ((g_flags & FL_CHARGING) && !(g_flags & FL_SCREEN_TL)) {
        /* displayed % up by one per g_charge_step charging ms */
        if (g_charge_acc >= g_charge_step) {
            g_charge_acc = g_charge_acc - g_charge_step;
            if ((int)g_batt_pct < 100)
                g_batt_pct++;
        }
        if (g_ui_state != 4) {
            g_ui_17c = 1;
            fn_0800120c();
        } else {
            g_ui_150 = 0;
        }
    } else if (!(g_flags & FL_CHARGING) && !(g_flags & FL_SCREEN_TL)) {
        if (g_off_drawn == 0 && g_sw_pos != 0)
            fn_08001950();
        else
            g_ui_tick_106 = 0;
    }

    fn_08001fb0(g_ui_state);

    if (g_idle_ms > SLEEP_AFTER_MS || (g_sw_pos == SW_OFF && g_idle_ms > SLEEP_AFTER_OFF_MS)) {
        g_idle_ms = 0;
        fn_08007148();
        g_mode_ms = 0;
        HAL_GPIO_WritePin(GPIOA, 0x400, GPIO_PIN_SET);
        HAL_GPIO_WritePin(GPIOA, 0x200, GPIO_PIN_SET);
        HAL_GPIO_WritePin(GPIOA, 0x100, GPIO_PIN_SET);
        HAL_GPIO_WritePin(GPIOA, 0x10, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(GPIOA, 0x08, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(GPIOA, 0x02, GPIO_PIN_RESET);
        fn_080054f4(0, 0, 0);
        fn_08006120(0, 0, 0);
        fn_08006610(0, 0);
        fn_08006174();
        if (g_sys & SYS_RESAMPLE_WAKE) {
            g_sys &= ~SYS_RESAMPLE_WAKE;
            batt_resample();
        }
        g_ev = (g_ev & ~EV_WOKE) + EV_WOKE;
    }
}

/* ============================================================================================
 * Notify mode
 * ========================================================================================== */

/* leave notify mode: back to idle, 15 s awake, puff must be released first */
static void notify_exit(void)
{
    g_mode = MODE_IDLE;
    g_mode_ms = 0;
    g_idle_ms = 15000;
    g_flags = (g_flags & ~FL_WAIT_RELEASE) + FL_WAIT_RELEASE;
    g_ui_state = 10;
}

/* blink used by NT_CUTOFF / NT_OPEN / NT_SHORT: RGB LED in the switch colour off at ms%1000 == 1
 * (OPEN/SHORT also start the 7-seg battery display), on at == 500 */
static void notify_blink(int seg)
{
    uint32_t r = umod(g_mode_ms, 1000);
    if (r == 1) {
        fn_0800160c(g_sw_pos, 0);
        if (seg)
            fn_08006610(2, 0);
    } else if (umod(g_mode_ms, 1000) == 500) {
        fn_0800160c(g_sw_pos, 150);
        fn_08001fec(g_sw_pos, 0);
    }
}

/* combo / boot splash step at ms%2000 == 1: LEDs off, 7-seg error-code / animation state 1 */
static void notify_splash(void)
{
    fn_080054f4(0, 0, 0);
    fn_08006120(0, 0, 0);
    fn_08006610(1, 1);
}

/* 080020C0: mode_notify, one step per 1 ms tick; shows the highest-priority reason:
 *   NT_CUTOFF 5 s, NT_OPEN 3 s, NT_SHORT 8 s, NT_LOWBAT 5 s (also zeroes the displayed %),
 *   NT_EMPTY 5 s or until PA5 pressed, EV_SW_CHANGED (tap combo) 2 s then switch forced OFF,
 *   NT_BOOT 2 s (battery % re-read from 1 s); nothing pending -> idle at once. */
void fn_080020c0(void)
{
    if (!(g_flags & FL_TICK_1MS))
        return;
    g_flags &= ~FL_TICK_1MS;
    g_mode_ms++;

    if (g_fault & NT_CUTOFF) {
        notify_blink(0);
        if (g_mode_ms < 5000)
            return;
        g_fault &= ~NT_CUTOFF;
        notify_exit();
        return;
    }
    if (g_fault & NT_OPEN) {
        notify_blink(1);
        if (g_mode_ms < 3000)
            return;
        g_fault &= ~NT_OPEN;
        notify_exit();
        return;
    }
    if (g_fault & NT_SHORT) {
        notify_blink(1);
        if (g_mode_ms < 8000)
            return;
        g_fault &= ~NT_SHORT;
        notify_exit();
        return;
    }
    if (g_fault & NT_LOWBAT) {
        if (umod(g_mode_ms, 1000) == 1) {
            fn_0800160c(g_sw_pos, 100);
            g_batt_pct = 0;
            fn_08006610(0, 0);
        } else if (umod(g_mode_ms, 1000) == 500) {
            fn_08006610(2, 0);
        }
        if (g_mode_ms < 5000)
            return;
        fn_08006610(2, 0);
        g_fault &= ~NT_LOWBAT;
        g_batt_pct = 0;
        notify_exit();
        return;
    }
    if (g_fault & NT_EMPTY) {
        if (umod(g_mode_ms, 1000) == 1)
            fn_080018cc(liquid_remaining_pct(g_usage_ms), 0);
        else if (umod(g_mode_ms, 1000) == 500)
            fn_080018cc(liquid_remaining_pct(g_usage_ms), 100);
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
        if (umod(g_mode_ms, 2000) == 1)
            notify_splash();
        if (g_mode_ms < 2000)
            return;
        fn_08006610(0, 0);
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
            g_batt_pct_now = fn_08000abc((uint16_t)g_batt_mv);
            if ((int)g_batt_pct_now > (int)g_batt_pct)
                g_batt_pct = g_batt_pct_now;
        }
        if (umod(g_mode_ms, 2000) == 1)
            notify_splash();
        if (g_mode_ms < 2000)
            return;
        fn_08006610(0, 0);
        g_fault &= ~NT_BOOT;
        g_sys = (g_sys & ~SYS_RESAMPLE_WAKE) + SYS_RESAMPLE_WAKE;
        g_sys = (g_sys & ~SYS_RESAMPLE_SW) + SYS_RESAMPLE_SW;
        g_mode = MODE_IDLE;
        g_mode_ms = 0;
        g_idle_ms = 20001;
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

/* 08000A10: every word of the page must read 0xFFFFFFFF, else Error_Handler (hangs). */
void cfg_blank_check(void)
{
    for (uint32_t off = 0; off < CFG_PAGE_SIZE; off += 4)
        if (CFG_PAGE[off / 4] != 0xFFFFFFFFu)
            Error_Handler();
}

/* 08000A34: erase the config page. */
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

/* 08000A60: program the 128-byte page from g_cfg_ram (0x200009F4), retrying until it succeeds. */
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

/* 08000A8C: verify the page against g_cfg_ram, Error_Handler on mismatch. */
void cfg_verify(void)
{
    for (uint32_t off = 0; off < CFG_PAGE_SIZE; off += 4)
        if (g_cfg_ram[off / 4] != CFG_PAGE[off / 4])
            Error_Handler();
}

/* 08005DA4: save the lifetime heating time: { 0x55AA55AA, usage_ms, 0x12345678, ... }. */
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

/* 08005DDC: boot. Copy flash words 0..2 to g_cfg_ram[3..5]; return the stored heating time if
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
