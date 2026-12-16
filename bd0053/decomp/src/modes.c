/*
 * modes.c -- main loop and the top-level operating modes: idle (0), notify (2), the charger
 * poll, the 3-way switch and the multi-puff detector. Firing (mode 1, fire_mode), the UI
 * screens and the LED-array driver live in other files.
 *
 * (The REPLACES list must stay on one line: the Makefile reads it with sed.)
 */
/* REPLACES: app_main mode_idle mode_notify charger_poll chg_prog_clamp chg_prog_release puff_combo_poll switch_poll switch_adc_avg */
/*
 * ==========================================================================================
 *  HOW THE FIRMWARE RUNS
 * ==========================================================================================
 *  TIM16 interrupts at 1 kHz (HAL_TIM_PeriodElapsedCallback) and sets g_flags bits:
 *    bit0 FL_TICK_1MS every ms, bit5 FL_ADC_DUE every ms, bit6 FL_20MS every 20 ms; it also
 *    counts g_ms_counter (ms of inactivity: zeroed while PA3 is high) and g_puff_ms (ms PA3 has
 *    been high, 0 while low, capped at 65000), and ram_10c while ram_0e8 bit2 is set.
 *  app_main() never sleeps in its loop; every pass it
 *    1. runs the current mode's step (each mode step only does work once per FL_TICK_1MS),
 *    2. on FL_ADC_DUE takes one battery sample into an 8-entry ring, and every 8 samples
 *       stores the mean in g_adc_avg (so g_adc_avg is refreshed every 8 ms),
 *    3. on FL_20MS refreshes the IWDG and, in idle mode and unless the UI shows state 4,
 *       polls the charger (charger_poll).
 *
 *  Modes (g_mode):
 *    0 IDLE    mode_idle. The device is "on" between puffs: switch handling, puff start,
 *              status-screen timeline after a puff, displayed battery % bookkeeping, charging
 *              display, and the sleep timer. Sleeps (STOP) once g_ms_counter > 20000 ms
 *              (> 3000 ms with the switch in OFF).
 *    1 FIRE    fire_mode (other module): heater on while PA3 is high.
 *    2 NOTIFY  mode_notify. A full-screen animation for one reason (ram_0ec bit / ram_0e8 bit7)
 *              for a fixed time, then back to idle. The existing notes call this "charging";
 *              it is not: charging is detected and displayed inside idle mode (FL_CHARGING).
 *              Boot starts here (NT_BOOT: 1.5 s splash while the battery % is measured).
 *
 *  Transitions:
 *    boot          -> NOTIFY (NT_BOOT)
 *    IDLE -> FIRE    PA3 high, switch != OFF, not charging, FL_WAIT_RELEASE clear,
 *                    g_puff_ms > 4 and the pre-fire check prefire_check_raw() passes
 *    IDLE -> NOTIFY  same, but the pre-fire check fails (low battery / open / short sets the
 *                    ram_0ec reason bit), or: switch moved to HIGH while g_triple_puff == 1
 *                    (3 quick puffs in OFF, then switch to HIGH within 3 s): shows the
 *                    EV_SW_CHANGED combo screen
 *    FIRE -> NOTIFY / IDLE  in fire_mode
 *    NOTIFY -> IDLE  after the reason's time (3 / 5 / 8 / 1.5 s, see mode_notify)
 *
 *  Charger (U4): PF0 = ~CHG (open drain, pulled up). charger_poll, every 20 ms in idle:
 *    PF0 low  -> charger active: on the falling edge release PF1 (input, no pull) and show
 *                the "charging" screen; every poll keep the device awake (g_ms_counter = 0),
 *                set FL_CHARGING and add 10 to g_charge_acc (idle converts that into +1 %
 *                displayed battery every g_charge_step units).
 *    PF0 high -> on the rising edge (charge finished or charger unplugged) drive PF1 HIGH as a
 *                push-pull output and redraw the status screen; clear FL_CHARGING.
 *    PF1 is U4's PROG pin (2.4 k to GND sets the charge current). Driving it high pulls PROG
 *    to VDD: on TP4054-class chargers PROG regulates to ~1 V, so a PROG held well above that
 *    reads as "too much current" and the charge current drops to ~0 (inhibited). So the firmware
 *    lets U4 charge only from the moment it has seen ~CHG go low; once ~CHG goes high
 *    (end of charge) it clamps PROG high so U4 does not restart a charge cycle (recharge
 *    threshold) while the cable stays plugged. The clamp is released again (chg_prog_release)
 *    by the next ~CHG falling edge and by the pre-STOP pin setup sleep_wake_pins (which also
 *    makes PF0 the EXTI0 falling-edge wake source). NOTE: with PF1 high, ~CHG can only go low
 *    again if U4 itself restarts (re-plug / VIN cycle), so in practice: one charge cycle per
 *    plug-in; replugging (or a STOP/wake cycle) re-enables charging. Hardware confirmation
 *    of the PROG-high behaviour of the actual U4 part is still needed.
 *    PB4 (U1 PROG) and PB5 (U1 ~CHG) are not read or driven by any function in this module.
 * ==========================================================================================
 */
#include "fw.h"
#include "modes.h"

/* ---- callees owned by other modules ------------------------------------------------------
 * Declared here under local names bound to the asm symbols, so this file compiles whatever
 * prototypes the other modules give them in fw.h. Return values are truncated by the stock
 * callers exactly as noted at each use. */
#define FW_SYM(s) __asm__(#s)
extern void     ui_draw(uint32_t st)                    FW_SYM(ui_tick); /* UI dispatcher */
extern void     ui_switch_icon(uint32_t pos, uint32_t b) FW_SYM(show_switch_gauge);
extern void     ui_batt_digits(uint32_t pct, uint32_t b) FW_SYM(show_batt_pct);
extern uint32_t liquid_level(uint32_t usage)            FW_SYM(liquid_remaining_pct);
extern void     ui_liquid(uint32_t lvl, uint32_t b)     FW_SYM(show_liquid_pct);
extern void     ui_d24(uint32_t a, uint32_t b)          FW_SYM(show_code_1);
extern void     ui_4c0(uint32_t a, uint32_t b)          FW_SYM(show_code_2);
extern uint32_t batt_pct_from_adc(uint32_t v)           FW_SYM(batt_pct_from_mv);
extern uint32_t batt_adc_sample(void)                   FW_SYM(vdd_mv);
extern uint32_t cfg_load_usage(void)                    FW_SYM(cfg_load);
extern void     heater_set_a(uint32_t v)                FW_SYM(heater_a_set_pct);
extern void     heater_set_b(uint32_t v)                FW_SYM(heater_b_set_pct);
extern void     display_power(uint32_t v)               FW_SYM(pls_fill);
extern uint32_t prefire_check_raw(void)                 FW_SYM(prefire_check);

/* ---- UI animation variables (owned by the UI screens; raw until that module names them) -- */
#define ui_fe        FW_U8 (0x200000FE)
#define ui_100       FW_U16(0x20000100)
#define ui_102       FW_U16(0x20000102)
#define ui_tl_ms     FW_U16(0x20000142)   /* screen animation time; idle checks 990..1010      */
#define ui_146       FW_U16(0x20000146)
#define ui_14a       FW_U16(0x2000014A)
#define ui_14c       FW_U8 (0x2000014C)
#define ui_150       FW_U16(0x20000150)
#define ui_152       FW_U8 (0x20000152)
#define ui_154       FW_U16(0x20000154)
#define ui_156       FW_U16(0x20000156)
#define ui_158       FW_U16(0x20000158)
#define ram_116      FW_U16(0x20000116)
#define ram_1f6      FW_U8 (0x200001F6)   /* = g_pls_tx_pos (display driver), zeroed at boot   */

#define GPIO_PIN_0   0x0001u
#define GPIO_PIN_1   0x0002u
#define GPIO_PIN_3   0x0008u
#define PIN_PUFF     GPIOA, GPIO_PIN_3    /* PA3: puff sensor, high = drawing                  */
#define PIN_CHG_N    GPIOF, GPIO_PIN_0    /* PF0: charger U4 ~CHG, low = charging              */
#define PIN_CHG_PROG GPIOF, GPIO_PIN_1    /* PF1: charger U4 PROG                              */
#define IRQ_DMA1_CH1 9                    /* ADC DMA (coil / battery sampling while firing)    */

/* UI state numbers (g_ui_state, drawn by ui_tick) used here */
enum {
    UI_BLANK = 0, UI_PUFF = 1, UI_MID = 2, UI_HIGH = 3, UI_OFF = 4, UI_HOLD = 7,
    UI_MID_SCREEN = 8, UI_CHARGE = 9, UI_NOTIFY_A = 10, UI_NOTIFY_B = 11, UI_STEADY = 6,
};

/* ==========================================================================================
 *  Charger PROG pin (PF1)
 * ========================================================================================== */

/* chg_prog_clamp -- proposed name: chg_prog_clamp. PF1 push-pull output, speed 2, driven HIGH:
 * holds charger U4's PROG pin at VDD (charge inhibit, see top of file). The stock code leaves
 * GPIO_InitTypeDef.Alternate uninitialised (unused for output mode). */
void chg_prog_clamp(void)
{
    GPIO_InitTypeDef g;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = 2;
    g.Pin = GPIO_PIN_1;
    HAL_GPIO_Init(GPIOF, &g);
    HAL_GPIO_WritePin(PIN_CHG_PROG, 1);
}

/* chg_prog_release -- proposed name: chg_prog_release. PF1 back to input, no pull: PROG is set by
 * its 2.4 k resistor again, U4 may charge. Also called by the pre-STOP pin setup sleep_wake_pins. */
void chg_prog_release(void)
{
    GPIO_InitTypeDef g;
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_NOPULL;
    g.Speed = 2;
    g.Pin = GPIO_PIN_1;
    HAL_GPIO_Init(GPIOF, &g);
}

/* ==========================================================================================
 *  Charger poll -- charger_poll, proposed name: charger_poll. Called every 20 ms from
 *  app_main while idle (argument 1, unused).
 * ========================================================================================== */
void charger_poll(uint32_t unused)
{
    (void)unused;
    if (HAL_GPIO_ReadPin(PIN_CHG_N) == 0) {
        /* PF0 low: U4 is charging */
        if (!(g_flags & FL_CHG_LATCH)) {             /* falling edge: charger just started */
            chg_prog_release();                           /* release PROG */
            ram_0e8 &= ~EV_SW_CHANGED4;
            ui_146 = 0;
            if (g_switch_pos == SW_OFF) {
                g_ui_state = UI_BLANK;               /* (stores the 0 it just read) */
            } else {
                g_flags &= ~FL_SCREEN_TL;
                g_ui_state = UI_CHARGE;
                ui_158 = 0;
                show_pos1_gauges();
            }
        }
        g_flags = (g_flags & ~FL_CHG_LATCH) + FL_CHG_LATCH;
        g_ms_counter = 0;                            /* stay awake while charging */
        g_flags = (g_flags & ~FL_CHARGING) + FL_CHARGING;
        g_charge_acc = g_charge_acc + 10;
    } else {
        /* PF0 high: not charging (done, or no input) */
        if (g_flags & FL_CHG_LATCH) {                /* rising edge: charge ended / unplugged */
            chg_prog_clamp();                           /* clamp PROG high */
            show_status();                           /* redraw status screen */
            ui_146 = 0;
            if (g_switch_pos == SW_MID) {
                g_ui_state = UI_MID;                 /* (= the 2 it just read) */
                ui_158 = 0;
            } else if (g_switch_pos == SW_HIGH) {
                g_ui_state = UI_HIGH;
                ui_150 = 0;
                ui_152 = 0;
            }
        }
        g_flags &= ~FL_CHG_LATCH;
        g_flags &= ~FL_CHARGING;
        ui_fe = 0;
        ui_100 = 0;
    }
}

/* ==========================================================================================
 *  3-way switch
 * ========================================================================================== */

/* switch_adc_avg -- proposed name: switch_adc_avg. Mean of the 4 PA2 (ADC ch2) samples in the
 * DMA buffer. The ADC scans ch2, ch8, ch9, ch12 BACKWARD (Init.ScanConvMode = 2 at 0x0800034e),
 * so each 4-word round is [ch12 VREFINT, ch9 PB1, ch8 PB0, ch2 PA2] and PA2 is word 3. */
uint32_t switch_adc_avg(void)
{
    uint32_t sum = 0;
    for (uint8_t i = 0; i < 4; i++)
        sum += g_adc_dma[i * 4 + 3];
    return sum >> 2;
}

/* switch_poll -- proposed name: switch_poll. Classifies the PA2 level with hysteresis and a
 * 50-read debounce (g_switch_debounce counts consecutive reads outside the current position's
 * band; any read inside resets it):
 *     OFF  (0): avg < 300          leave when > 300   -> MID if < 600, else HIGH
 *     MID  (2): 300..1000          leave when < 300 (-> OFF) or > 1000 (-> HIGH)
 *     HIGH (1): >= 1000            leave when < 1000  -> OFF if < 300, else MID
 * On a change: g_ui_state = that position's screen, g_ms_counter = 5000 (-> sleep in 15 s;
 * 0 when going to OFF, i.e. sleep 3 s later), ram_0e8 |= EV_SW_CHANGED | EV_SW_CHANGED4. */
void switch_poll(void)
{
    int v = (uint16_t)switch_adc_avg();

    if (g_switch_pos == SW_MID) {
        if (v < SW_ADC_LOW || v > SW_ADC_HIGH) {
            g_switch_debounce = g_switch_debounce + 1;
            if (g_switch_debounce > SW_DEBOUNCE) {
                g_switch_debounce = 0;
                if (v < SW_ADC_LOW) {
                    g_switch_pos = SW_OFF;
                    g_ui_state = UI_OFF;
                    g_ms_counter = 0;
                } else {
                    g_switch_pos = SW_HIGH;
                    g_ui_state = UI_HIGH;
                    g_ms_counter = 5000;
                }
                ram_0e8 = (ram_0e8 & ~EV_SW_CHANGED) + EV_SW_CHANGED;
                ram_0e8 = (ram_0e8 & ~EV_SW_CHANGED4) + EV_SW_CHANGED4;
            }
        } else {
            g_switch_debounce = 0;
        }
    } else if (g_switch_pos == SW_HIGH) {
        if (v < SW_ADC_HIGH) {
            g_switch_debounce = g_switch_debounce + 1;
            if (g_switch_debounce > SW_DEBOUNCE) {
                g_switch_debounce = 0;
                if (v < SW_ADC_LOW) {
                    g_switch_pos = SW_OFF;
                    g_ui_state = UI_OFF;
                    g_ms_counter = 0;
                } else {
                    g_switch_pos = SW_MID;
                    g_ui_state = UI_MID;
                    g_ms_counter = 5000;
                }
                ram_0e8 = (ram_0e8 & ~EV_SW_CHANGED) + EV_SW_CHANGED;
                ram_0e8 = (ram_0e8 & ~EV_SW_CHANGED4) + EV_SW_CHANGED4;
            }
        } else {
            g_switch_debounce = 0;
        }
    } else {                                        /* OFF (or any other value) */
        if (v > SW_ADC_LOW) {
            g_switch_debounce = g_switch_debounce + 1;
            if (g_switch_debounce > SW_DEBOUNCE) {
                g_switch_debounce = 0;
                if (v < SW_ADC_SPLIT) {
                    g_switch_pos = SW_MID;
                    g_ui_state = UI_MID;
                } else {
                    g_switch_pos = SW_HIGH;
                    g_ui_state = UI_PUFF;           /* sic: 1, not UI_HIGH (3) as from MID */
                }
                ram_0e8 = (ram_0e8 & ~EV_SW_CHANGED) + EV_SW_CHANGED;
                ram_0e8 = (ram_0e8 & ~EV_SW_CHANGED4) + EV_SW_CHANGED4;
                g_ms_counter = 5000;
            }
        } else {
            g_switch_debounce = 0;
        }
    }
}

/* ==========================================================================================
 *  Multi-puff detector -- puff_combo_poll, proposed name: puff_combo_poll. Only runs in idle with
 *  the switch in OFF (no firing there). Counts short puffs:
 *    PA3 high for >= 5 ms (g_puff_ms) after having been low > 20 ms (EV_PUFF_ARMED):
 *        first puff opens the window (EV_PUFF_WINDOW -> TIM16 counts ram_10c ms),
 *        g_puff_count++, disarm.
 *    PA3 low for > 20 ms (g_ms_counter): arm; then look at the window time ram_10c:
 *        300 < t < 1500 ms and >= 3 puffs -> g_triple_puff = 1, close window, reset;
 *        t > 2000 ms                      -> close window, reset (too slow);
 *        otherwise keep waiting.
 *  g_triple_puff is consumed by idle mode: moving the switch to HIGH within 3 s of it shows the
 *  combo screen (mode NOTIFY via EV_SW_CHANGED); idle drops it once g_ms_counter >= 3000.
 * ========================================================================================== */
void puff_combo_poll(void)
{
    if (HAL_GPIO_ReadPin(PIN_PUFF) == 1) {
        if (g_puff_ms < 5)
            return;
        if (ram_0e8 & EV_PUFF_ARMED) {
            if (g_puff_count == 0)
                ram_0e8 = (ram_0e8 & ~EV_PUFF_WINDOW) + EV_PUFF_WINDOW;
            g_puff_count = g_puff_count + 1;
            ram_0e8 &= ~EV_PUFF_ARMED;
        }
    } else if (HAL_GPIO_ReadPin(PIN_PUFF) == 0) {
        if (g_ms_counter <= 20)
            return;
        ram_0e8 = (ram_0e8 & ~EV_PUFF_ARMED) + EV_PUFF_ARMED;
        if (ram_10c < 1500 && ram_10c > 300) {
            if (g_puff_count >= 3) {
                g_triple_puff = 1;
                ram_0e8 &= ~EV_PUFF_WINDOW;
                ram_10c = 0;
                g_puff_count = 0;
            }
        } else if (ram_10c > 2000) {
            ram_0e8 &= ~EV_PUFF_WINDOW;
            ram_10c = 0;
            g_puff_count = 0;
        }
    }
}

/* ==========================================================================================
 *  IDLE mode -- mode_idle, proposed name: mode_idle. One step per ms (FL_TICK_1MS).
 *
 *  g_mode_ms counts ms; it wraps 60000 -> 20000 so the ">= x" tests below stay true.
 *  Screen timeline (FL_SCREEN_TL, started by the end of a puff; g_mode_ms = 0 then), not while
 *  charging:
 *      0..2000 ms     MID: boost_fire_tick animation; at 1 ms graphic_off_gauge_a_on
 *      2001..3999     MID: boost_fire_tick unless ui_tl_ms is in 990..1010
 *      ..9000, MID    4000 -> UI 7 (hold), 6000 -> UI 0 + redraw, 8000 -> UI 8 (reset counters)
 *      ..8999, HIGH   2001 -> UI 7
 *      after          timeline off; MID: UI 6, g_ms_counter = 15000 (sleep in 5 s);
 *                     else: UI 0, g_ms_counter = 10000 (sleep in 10 s), redraw.
 *  Battery %: displayed value g_batt_pct moves 1 % at a time:
 *      down: firing adds to g_drain_acc; at g_mode_ms == 1 one g_drain_step is taken -> -1 %;
 *      up:   while charging, g_charge_acc (+10 / 20 ms) >= g_charge_step -> +1 % (max 100).
 *      Every 1000 ms the steps are re-tuned from the gap to the measured %:
 *          displayed >= measured + 20 / +10 / +5  -> drain step 1300 / 1900 / 2500,
 *                                                    charge step 70000 / 50000 / 35000
 *          measured >= displayed + 20 / +10 / +5  -> drain 9500 / 6300 / 5400,
 *                                                    charge 10000 / 15000 / 20000
 *          otherwise                              -> drain 3800, charge 25000
 *      (charging +1 % takes g_charge_step / 500 s: 50 s nominal, 20..140 s when off-track).
 *  Sleep: g_ms_counter (ms since PA3 / switch / charger activity) > 20000, or > 3000 in OFF:
 *      STOP via enter_sleep, then display re-init.
 * ========================================================================================== */
void mode_idle(void)
{
    if (!(g_flags & FL_TICK_1MS))
        return;
    g_flags &= ~FL_TICK_1MS;

    g_mode_ms = g_mode_ms + 1;
    if (g_mode_ms == 60000)
        g_mode_ms = 20000;

    if (g_switch_pos == SW_OFF)
        puff_combo_poll();                                       /* multi-puff detector */
    if (g_triple_puff == 1 && g_ms_counter >= 3000)
        g_triple_puff = 0;                                   /* combo expired */

    switch_poll();                                           /* switch */
    if (ram_0e8 & EV_SW_CHANGED) {
        ram_0e8 &= ~EV_SW_CHANGED;
        ui_102 = 0;
        ui_tl_ms = 0;
        g_flags &= ~FL_SCREEN_TL;
        if (g_switch_pos == SW_MID) {
            ui_158 = 0;
            show_status();
        } else if (g_switch_pos == SW_HIGH) {
            if (g_triple_puff == 1) {                        /* 3 puffs in OFF, then HIGH */
                g_mode = MODE_NOTIFY;
                g_mode_ms = 0;
                g_flags &= ~FL_SCREEN_TL;
                g_triple_puff = 0;
                ram_0e8 = (ram_0e8 & ~EV_SW_CHANGED) + EV_SW_CHANGED;  /* notify reason */
            } else {
                if (g_flags & FL_CHARGING)
                    g_ui_state = UI_CHARGE;
                ui_158 = 8;
                show_status();
            }
        } else if (g_switch_pos == SW_OFF) {
            ui_14c = 0;
            ui_14a = 0;
        }
    }

    /* puff start */
    if (HAL_GPIO_ReadPin(PIN_PUFF) == 1 && g_switch_pos != SW_OFF && !(g_flags & FL_CHARGING)) {
        if (!(g_flags & FL_WAIT_RELEASE) && g_puff_ms > 4) {
            show_status();
            if (prefire_check_raw()) {
                g_liquid_level = (uint8_t)liquid_level(g_usage);
                HAL_NVIC_EnableIRQ(IRQ_DMA1_CH1);
                g_mode = MODE_FIRE;
                g_mode_ms = 0;
            } else {                                         /* reason bit set in ram_0ec */
                g_mode = MODE_NOTIFY;
                g_mode_ms = 0;
                g_flags &= ~FL_SCREEN_TL;
            }
        }
    } else {
        g_flags &= ~FL_WAIT_RELEASE;
    }

    /* screen timeline after a puff */
    if ((g_flags & FL_SCREEN_TL) && !(g_flags & FL_CHARGING)) {
        if (g_mode_ms <= 2000) {
            if (g_switch_pos >= SW_MID)
                boost_fire_tick();
            if (g_mode_ms == 1)
                graphic_off_gauge_a_on();
        } else if (g_mode_ms < 4000 && g_switch_pos == SW_MID &&
                   ((int)ui_tl_ms < 990 || (int)ui_tl_ms > 1010)) {
            boost_fire_tick();
        } else if (g_mode_ms <= 9000 && g_switch_pos == SW_MID) {
            if (g_mode_ms == 4000) {
                g_ui_state = UI_HOLD;
            } else if (g_mode_ms == 6000) {
                g_ui_state = UI_BLANK;
                show_status();
            } else if (g_mode_ms == 8000) {
                ui_tl_ms = 0;
                ui_154 = 0;
                ui_156 = 0;
                ui_158 = 8;
                g_ui_state = UI_MID_SCREEN;
            }
        } else if (g_mode_ms < 9000 && g_switch_pos == SW_HIGH) {
            if (g_mode_ms == 2001)
                g_ui_state = UI_HOLD;
        } else {                                             /* timeline done */
            g_flags &= ~FL_SCREEN_TL;
            if (g_switch_pos == SW_MID) {
                g_ui_state = UI_STEADY;
                g_ms_counter = 15000;
            } else {
                g_ms_counter = 10000;
                g_ui_state = UI_BLANK;
                show_status();
            }
        }
    } else {
        g_flags &= ~FL_SCREEN_TL;
    }

    /* discharge bookkeeping, once per timeline start */
    if (g_mode_ms == 1) {
        if (g_drain_acc >= g_drain_step) {
            g_drain_acc = g_drain_acc - g_drain_step;
            if ((int)g_batt_pct > 0)
                g_batt_pct = g_batt_pct - 1;
        }
        if (!(g_flags & FL_SCREEN_TL))
            show_status();
    }

    /* every second: re-tune drain / charge steps from the measured battery % */
    if (g_mode_ms % 1000 == 0) {
        g_batt_pct_meas = (uint16_t)batt_pct_from_adc((uint16_t)g_adc_avg);
        if ((int)g_batt_pct >= g_batt_pct_meas + 20) {
            g_drain_step = 1300;   g_charge_step = 70000;
        } else if ((int)g_batt_pct >= g_batt_pct_meas + 10) {
            g_drain_step = 1900;   g_charge_step = 50000;
        } else if ((int)g_batt_pct >= g_batt_pct_meas + 5) {
            g_drain_step = 2500;   g_charge_step = 35000;
        } else if ((int)g_batt_pct_meas >= g_batt_pct + 20) {
            g_drain_step = 9500;   g_charge_step = 10000;
        } else if ((int)g_batt_pct_meas >= g_batt_pct + 10) {
            g_drain_step = 6300;   g_charge_step = 15000;
        } else if ((int)g_batt_pct_meas >= g_batt_pct + 5) {
            g_drain_step = 5400;   g_charge_step = 20000;
        } else {
            g_drain_step = 3800;   g_charge_step = 25000;
        }
    }

    /* charging display */
    if ((g_flags & FL_CHARGING) && !(g_flags & FL_SCREEN_TL)) {
        if (g_charge_acc >= g_charge_step) {
            g_charge_acc = g_charge_acc - g_charge_step;
            if ((int)g_batt_pct < 100)
                g_batt_pct = g_batt_pct + 1;
        }
        if (g_ui_state != UI_OFF)
            charging_screen_tick();                                   /* charging animation */
        else
            ui_146 = 0;
    } else if (!(g_flags & FL_CHARGING)) {
        ui_102 = 0;
    }

    ui_draw(g_ui_state);

    /* sleep timer */
    if (g_ms_counter > SLEEP_AFTER_MS ||
        (g_switch_pos == SW_OFF && g_ms_counter > SLEEP_AFTER_OFF_MS)) {
        g_ms_counter = 0;
        enter_sleep();                                       /* STOP until PA3 / PF0 wake */
        g_mode_ms = 0;
        ram_0e8 = (ram_0e8 & ~EV_WOKE) + EV_WOKE;
        pls_init();
        display_power(0);
    }
}

/* ==========================================================================================
 *  NOTIFY mode -- mode_notify, proposed name: mode_notify. One step per ms. Shows the screen
 *  for the highest-priority reason, blinking at 1 Hz (draw "on" at g_mode_ms % 1000 == 1, the
 *  second variant at == 500), then returns to idle with FL_WAIT_RELEASE set and
 *  g_ui_state = 10 (unless noted). Reason, duration, what it draws, sleep timer afterwards:
 *    NT_CUTOFF  3 s   UI 10/11 + switch icon                       g_ms_counter = 10000
 *    NT_OPEN    3 s   battery digits, liquid, switch icon          10000
 *    NT_SHORT   8 s   battery digits, liquid, switch icon          10000
 *    NT_LOWBAT  5 s   battery digits (0) only; g_batt_pct = 0      10000
 *    NT_EMPTY   5 s   liquid only; ends early when PA3 reads high  10000; FL_WAIT_RELEASE is
 *                     CLEARED here (not set), so a held puff may fire again at once
 *    EV_SW_CHANGED 5 s  combo screen (show_code_1/show_code_2, switch icon 2);
 *                     g_ms_counter = 0 and g_switch_pos = 0 (!) afterwards
 *    NT_BOOT    1.5 s battery % = max of measurements (from 1 s on), at least 90 % if
 *                     g_adc_avg > 3900; g_ms_counter = 20000 (sleeps at once unless
 *                     charging or the switch is moved)
 *    none       immediately back to idle, g_ms_counter = 0
 *  At g_mode_ms == 1 the UI is first set to 10 and drawn.
 * ========================================================================================== */

/* the common "back to idle" tail */
static inline void notify_exit(uint32_t sleep_ms)
{
    g_mode = MODE_IDLE;
    g_mode_ms = 0;
    g_ms_counter = sleep_ms;
}

void mode_notify(void)
{
    if (!(g_flags & FL_TICK_1MS))
        return;
    g_flags &= ~FL_TICK_1MS;

    g_mode_ms = g_mode_ms + 1;
    if (g_mode_ms == 1) {
        g_ui_state = UI_NOTIFY_A;
        ui_draw(g_ui_state);
    }

    if (ram_0ec & NT_CUTOFF) {
        if (g_mode_ms % 1000 == 1) {
            g_ui_state = UI_NOTIFY_A;
            ui_draw(g_ui_state);
            ui_switch_icon(g_switch_pos, 0);
        } else if (g_mode_ms % 1000 == 500) {
            g_ui_state = UI_NOTIFY_B;
            ui_draw(g_ui_state);
            ui_switch_icon(g_switch_pos, 150);
        }
        if (g_mode_ms < 3000)
            return;
        ram_0ec &= ~NT_CUTOFF;
        notify_exit(10000);
    } else if (ram_0ec & NT_OPEN) {
        if (g_mode_ms % 1000 == 1) {
            ui_batt_digits(FW_U8(0x2000011A), 0);
            ui_liquid(liquid_level(g_usage), 0);
            ui_switch_icon(g_switch_pos, 0);
        } else if (g_mode_ms % 1000 == 500) {
            ui_batt_digits(FW_U8(0x2000011A), 100);
            ui_liquid(liquid_level(g_usage), 100);
            ui_switch_icon(g_switch_pos, 150);
        }
        if (g_mode_ms < 3000)
            return;
        ram_0ec &= ~NT_OPEN;
        notify_exit(10000);
    } else if (ram_0ec & NT_SHORT) {
        if (g_mode_ms % 1000 == 1) {
            ui_batt_digits(FW_U8(0x2000011A), 0);
            ui_liquid(liquid_level(g_usage), 0);
            ui_switch_icon(g_switch_pos, 0);
        } else if (g_mode_ms % 1000 == 500) {
            ui_batt_digits(FW_U8(0x2000011A), 100);
            ui_liquid(liquid_level(g_usage), 100);
            ui_switch_icon(g_switch_pos, 150);
        }
        if (g_mode_ms < 8000)
            return;
        ram_0ec &= ~NT_SHORT;
        notify_exit(10000);
    } else if (ram_0ec & NT_LOWBAT) {
        if (g_mode_ms % 1000 == 1)
            ui_batt_digits(0, 0);
        else if (g_mode_ms % 1000 == 500)
            ui_batt_digits(0, 100);
        if (g_mode_ms < 5000)
            return;
        ram_0ec &= ~NT_LOWBAT;
        g_batt_pct = 0;
        notify_exit(10000);
    } else if (ram_0ec & NT_EMPTY) {
        if (g_mode_ms % 1000 == 1)
            ui_liquid(liquid_level(g_usage), 0);
        else if (g_mode_ms % 1000 == 500)
            ui_liquid(liquid_level(g_usage), 100);
        if (g_mode_ms < 5000 && HAL_GPIO_ReadPin(PIN_PUFF) != 1)
            return;
        ram_0ec &= ~NT_EMPTY;
        notify_exit(10000);
        g_flags &= ~FL_WAIT_RELEASE;
        g_ui_state = UI_NOTIFY_A;
        return;
    } else if (ram_0e8 & EV_SW_CHANGED) {
        if (g_mode_ms % 1000 == 1) {
            ui_d24(8, 100);
            ui_4c0(19, 100);
            ui_switch_icon(SW_MID, 100);
        }
        if (g_mode_ms < 5000)
            return;
        ram_0e8 &= ~EV_SW_CHANGED;
        notify_exit(0);
        g_flags = (g_flags & ~FL_WAIT_RELEASE) + FL_WAIT_RELEASE;
        g_ui_state = UI_NOTIFY_A;
        g_switch_pos = SW_OFF;
        return;
    } else if (ram_0ec & NT_BOOT) {
        if (g_mode_ms >= 1000) {
            g_batt_pct_meas = (uint16_t)batt_pct_from_adc((uint16_t)g_adc_avg);
            if ((int)g_batt_pct_meas > (int)g_batt_pct)
                g_batt_pct = g_batt_pct_meas;
        }
        if (g_mode_ms % 1000 == 1) {     /* same splash as the switch combo screen */
            ui_d24(8, 100);
            ui_4c0(19, 100);
            ui_switch_icon(SW_MID, 100);
        }
        if (g_mode_ms < 1500)
            return;
        ram_0ec &= ~NT_BOOT;
        notify_exit(20000);
        g_flags = (g_flags & ~FL_WAIT_RELEASE) + FL_WAIT_RELEASE;
        g_ui_state = UI_NOTIFY_A;
        if (g_adc_avg > 3900 && (int)g_batt_pct < 90)
            g_batt_pct = 90;
        return;
    } else {
        g_mode = MODE_IDLE;
        g_mode_ms = 0;
        g_ms_counter = 0;
        g_flags = (g_flags & ~FL_WAIT_RELEASE) + FL_WAIT_RELEASE;
        return;
    }
    g_flags = (g_flags & ~FL_WAIT_RELEASE) + FL_WAIT_RELEASE;
    g_ui_state = UI_NOTIFY_A;
}

/* ==========================================================================================
 *  app_main -- boot, then the superloop.
 * ========================================================================================== */
void app_main(void)
{
    HAL_Init();
    board_init();                                   /* clocks, GPIO, ADC, timers, IWDG */
    delay_loop(20);
    g_usage = cfg_load_usage();                      /* from the config page */
    HAL_NVIC_DisableIRQ(IRQ_DMA1_CH1);
    ram_0ec = (ram_0ec & ~NT_BOOT) + NT_BOOT;        /* boot splash */
    g_mode = MODE_NOTIFY;
    g_batt_pct = 0;
    g_mode_ms = 0;
    g_ms_counter = 13000;
    ram_0ec &= ~NT_SHORT;
    heater_set_a(0);
    heater_set_b(0);

    /* 10 battery samples 20 delay units apart; keep the highest % */
    for (g_boot_sample_i = 0; g_boot_sample_i < 10; g_boot_sample_i = g_boot_sample_i + 1) {
        delay_loop(20);
        g_adc_avg = batt_adc_sample();
        g_batt_pct_meas = (uint16_t)batt_pct_from_adc(FW_U16(0x20000130));
        if ((int)g_batt_pct_meas > (int)g_batt_pct)
            g_batt_pct = g_batt_pct_meas;
    }
    g_boot_sample_i = 0;
    ram_116 = 0;
    g_adc_ring_idx = 0;
    g_switch_pos = SW_MID;
    g_drain_step = 7000;
    g_charge_step = 36000;
    ram_1f6 = 0;
    ram_0e8 &= ~EV_BIT3;
    pls_init();
    display_power(0);

    for (;;) {
        switch (g_mode) {
        case MODE_IDLE:   mode_idle(); break;
        case MODE_FIRE:   fire_mode(); break;
        case MODE_NOTIFY: mode_notify(); break;
        default: break;
        }

        if (g_flags & FL_ADC_DUE) {                  /* battery sample ring, mean every 8 */
            g_flags &= ~FL_ADC_DUE;
            g_adc_ring[g_adc_ring_idx] = batt_adc_sample();
            g_adc_ring_idx = g_adc_ring_idx + 1;
            if (g_adc_ring_idx >= 8) {
                g_adc_avg = 0;
                for (g_adc_ring_idx = 0; g_adc_ring_idx < 8; g_adc_ring_idx = g_adc_ring_idx + 1)
                    g_adc_avg = g_adc_ring[g_adc_ring_idx] + g_adc_avg;
                g_adc_avg = g_adc_avg >> 3;
                g_adc_ring_idx = 0;
            }
            display_refresh();
        }

        if (g_flags & FL_20MS) {
            g_flags &= ~FL_20MS;
            HAL_IWDG_Refresh(FW_hiwdg);
            if (g_ui_state != UI_OFF && g_mode == MODE_IDLE)
                charger_poll(1);
        }
    }
}
