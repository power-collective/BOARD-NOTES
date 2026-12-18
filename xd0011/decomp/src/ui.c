/* REPLACES: fnm1_08000f8c fnm1_080020ac fnm1_0800239c lcd_is_ready batt_update_empty_flag fnm1_08002ff8 fnm1_08003f38 fnm1_08005148 filter_trimmed_mean_u16 fnm1_08005d8c fnm1_08005e80 fnm1_08005ff4 filter_trimmed_mean_u32 fnm1_08006100 fnm1_080063c8 fnm1_080063e4 fnm1_08006470 fnm1_08006654 fnm1_08006738 fnm1_08006860 fnm1_08006c28 fnm1_08006e04 fnm1_080070b8 ui_enter_screen fnm1_08007770 ui_state_prefire lcd_power_state_reset fnm1_08007b38 fnm1_08007b74 fnm1_08007be8 fnm1_08007c60 */
/*
 * ui.c -- XD0011 (module #1 image) screen state machine, battery gauge, heater-duty helpers, button
 * click logic and the run-time GPIO setup. Full description: tools/notes_ui.md.
 *
 * Screen = g_ui_screen (ram_006, 0..14). The dispatcher fnm1_08005374 (sys module) runs
 * ui_screen_table[g_ui_screen] (0x08007C8C, 15 entries) from the main loop once per UI tick
 * (g_ui_flags bit7, set every 1.008 ms by the TIM6 ISR). Entering a screen = set g_ui_screen, then
 * ui_enter_screen (g_ui_screen_ticks = 0, g_ui_flags bit6 "first pass").
 * Time bases (TIM6 at 24 MHz, ARR 12100 -> 504 us interrupt): UI tick 1.008 ms (g_ui_screen_ticks,
 * g_lcd_power_ticks), slow tick 10.08 ms (g_anim_pace, g_idle_ticks, g_puff_ticks, btn_click_tick).
 *
 * Left in asm (library, see tools/proposed_ui.txt): fnm1_08005cd6 = __ARM_common_switch8 (ARMCC switch
 * helper, table inline after the call), fnm1_08005cf2 = __scatterload_copy (MicroLIB word copy loop).
 *
 * Functions keep their stock labels; ui.h maps readable aliases (ui_screen_fire = fnm1_08007770 ...).
 */
#include "n32g031.h"
#include "n32g031_gpio.h"
#include "fw_ram.h"
#include "ui.h"
#include "stale.h"

/* stock MicroLIB / runtime helpers, called by their fw_m1.S names */
extern unsigned __aeabi_uidivmod(unsigned num, unsigned den);   /* r0 = quotient */
extern float fnm1_08000274(float a, float b);                    /* MicroLIB __aeabi_fdiv: a / b */
void GPIO_InitStruct(GPIO_InitType *s);
void GPIO_InitPeripheral(GPIO_Module *port, GPIO_InitType *s);
void GPIO_SetBits(GPIO_Module *port, uint16_t pins);
void GPIO_ResetBits(GPIO_Module *port, uint16_t pins);
void RCC_EnableAPB2PeriphClk(uint32_t periph, FunctionalState cmd);

/* rodata geometry tables (fw_m1.S labels) */
extern const ui_sprite_t Lm1_08007d30[];   /* battery gauge 40x38, 7 frames, flash 0xA000 + n*0xBE0 */

/* gcc -Os would fold the identical screen handlers 8 and 10 into one */
#define NO_ICF __attribute__((no_icf))
void fnm1_08006470(void) NO_ICF;
void fnm1_08005ff4(void) NO_ICF;

/* Compares through the stock flag-returning helpers, exactly as the ARMCC code branches on them
 * (libgcc's __aeabi_dcmp* would bring a second soft-float copy; NaN handling stays the stock one).
 *   CD_LO(a, b)  : __aeabi_cdcmple(a, b), C clear      ("a < b")
 *   CDR_LO(a, b) : __aeabi_cdrcmple(a, b), C clear     ("b < a")
 *   CFR_LO(a, b) : __aeabi_cfrcmple(a, b), C clear     ("b < a", floats) */
#define FLAG_HELPER(name, fn, T, ra_reg, rb_reg)                                   \
    static inline int name(T a, T b)                                               \
    {                                                                              \
        register T x __asm__(ra_reg) = a;                                          \
        register T y __asm__(rb_reg) = b;                                          \
        int r;                                                                     \
        __asm__ volatile("bl " fn "\n\t"                                           \
                         "bhs 1f\n\t"                                              \
                         "movs %[r], #1\n\t"                                       \
                         "b 2f\n"                                                  \
                         "1:\tmovs %[r], #0\n"                                     \
                         "2:"                                                      \
                         : [r] "=l"(r), "+r"(x), "+r"(y) : : "ip", "lr", "cc");    \
        return r;                                                                  \
    }
FLAG_HELPER(cd_lo, "__aeabi_cdcmple", double, "r0", "r2")
FLAG_HELPER(cdr_lo, "__aeabi_cdrcmple", double, "r0", "r2")
FLAG_HELPER(cfr_lo, "__aeabi_cfrcmple", float, "r0", "r1")

#define CHARGING()   (!(GPIOB->PID & 2))    /* PB1 = charger CHRG, low while charging */
#define V()          ((double)g_batt_volts)

/* ======================================================================================== */
/* small helpers                                                                            */
/* ======================================================================================== */

/* 0800713c ui_enter_screen: restart the screen timer, flag the first pass. Callers set g_ui_screen. */
void ui_enter_screen(void)
{
    g_ui_screen_ticks = 0;
    g_ui_flags = (g_ui_flags & ~0x40) + 0x40;
}

/* 080078d0 lcd_power_state_reset: LCD power-up restarts from state 0 (before STOP / after wake) */
void lcd_power_state_reset(void)
{
    g_lcd_power_ticks = 0;
    g_lcd_power_state = 0;
}

/* 08002f08 lcd_is_ready: LCD power-up sequence finished (state 13) */
__attribute__((noinline)) int lcd_is_ready(void)
{
    return g_lcd_power_state == 0xd ? 1 : 0;
}

/* 08002f1c batt_update_empty_flag: g_ui_flags bit3 = (battery gauge == 0) */
void batt_update_empty_flag(void)
{
    if (g_batt_gauge < 1)
        g_ui_flags = (g_ui_flags & ~8) + 8;
    else
        g_ui_flags &= ~8;
}

/* 08005148 ui_anim_reset: animation pacing and frame back to 0 */
void fnm1_08005148(void)
{
    g_anim_pace = 0;
    g_anim_frame = 0;
}

/* 080063c8 batt_measure_schedule: battery re-measure countdown = 2990, measurement flag cleared
 * (called whenever the heater is switched off by the UI) */
void fnm1_080063c8(void)
{
    g_batt_meas_delay = 0xbae;
    g_batt_meas_busy = 0;
}

/* 0800239c adc_vbat_raw: ADC word ram_038 (third injected channel) */
__attribute__((noinline)) uint16_t fnm1_0800239c(void)
{
    return ram_038;
}

/* 080020ac ui_draw_batt_gauge: battery gauge frame idx (0..6) at (84,3), 40x38, from Lm1_08007d30 */
void fnm1_080020ac(uint32_t idx)
{
    lcd_draw_xflash(UI_BATT_X, UI_BATT_Y, Lm1_08007d30[idx].w, Lm1_08007d30[idx].h, Lm1_08007d30[idx].addr);
}

/* 08005d10 filter_trimmed_mean_u16: bubble-sort a[0..n-1] ascending in place, mean of a[1..n-2] */
uint16_t filter_trimmed_mean_u16(uint16_t *a, int n)
{
    uint8_t i, j;
    uint32_t sum = 0;
    for (j = 0; j < n; j++)
        for (i = 0; n - 1 - j > i; i++)
            if (a[i] > a[i + 1]) {
                uint16_t t = a[i];
                a[i] = a[i + 1];
                a[i + 1] = t;
            }
    for (i = 1; n - 1 > i; i++)
        sum += a[i];
    return (uint16_t)__aeabi_uidivmod(sum, n - 2);
}

/* 08006084 filter_trimmed_mean_u32: same for u32 samples */
uint32_t filter_trimmed_mean_u32(uint32_t *a, int n)
{
    uint8_t i, j;
    uint32_t sum = 0;
    for (j = 0; j < n; j++)
        for (i = 0; n - 1 - j > i; i++)
            if (a[i] > a[i + 1]) {
                uint32_t t = a[i];
                a[i] = a[i + 1];
                a[i + 1] = t;
            }
    for (i = 1; n - 1 > i; i++)
        sum += a[i];
    return __aeabi_uidivmod(sum, n - 2);
}

/* ======================================================================================== */
/* battery gauge                                                                            */
/* ======================================================================================== */

/* 08000f8c batt_gauge_update (from the battery measurement fnm1_08001224): battery gauge level
 * g_batt_gauge 0..6 from the filtered battery voltage, with hysteresis. Going up needs the charger
 * (PB1 low); going down is free:
 *   level  up when V >  (and charging)   down when V <
 *     0       3.54                          -
 *     1       3.64                          3.50
 *     2       3.74                          3.60
 *     3       3.80                          3.70
 *     4       3.88                          3.76
 *     5       3.98                          3.84
 *     6        -                            3.94
 * One step per call. On a change the gauge is redrawn, but only with the LCD up, the charger absent
 * and a screen that shows the home gauges (not 1, 2, 3, 4, 5, 6, 14). Then the empty flag, clamp <= 6. */
void fnm1_08000f8c(void)
{
    uint8_t l = g_batt_gauge;
    if (l == 0) {
        if (cdr_lo(V(), 3.54) && CHARGING())
            g_batt_gauge = 1;
    } else if (l == 1) {
        if (cdr_lo(V(), 3.64)) {
            if (CHARGING())
                g_batt_gauge = 2;
        } else if (cd_lo(V(), 3.5))
            g_batt_gauge = 0;
    } else if (l == 2) {
        if (cdr_lo(V(), 3.74)) {
            if (CHARGING())
                g_batt_gauge = 3;
        } else if (cd_lo(V(), 3.6))
            g_batt_gauge = 1;
    } else if (l == 3) {
        if (cdr_lo(V(), 3.8)) {
            if (CHARGING())
                g_batt_gauge = 4;
        } else if (cd_lo(V(), 3.7))
            g_batt_gauge = 2;
    } else if (l == 4) {
        if (cdr_lo(V(), 3.88)) {
            if (CHARGING())
                g_batt_gauge = 5;
        } else if (cd_lo(V(), 3.76))
            g_batt_gauge = 3;
    } else if (l == 5) {
        if (cdr_lo(V(), 3.98)) {
            if (CHARGING())
                g_batt_gauge = 6;
        } else if (cd_lo(V(), 3.84))
            g_batt_gauge = 4;
    } else if (l == 6) {
        if (cd_lo(V(), 3.94))
            g_batt_gauge = 5;
    }

    if (g_batt_gauge != g_batt_gauge_shown) {
        g_batt_gauge_shown = g_batt_gauge;
        if (lcd_is_ready() && (GPIOB->PID & 2) &&
            g_ui_screen != 1 && g_ui_screen != 2 && g_ui_screen != 4 && g_ui_screen != 5 &&
            g_ui_screen != 3 && g_ui_screen != 6 && g_ui_screen != 0xe)
            ui_draw_batt_gauge(g_batt_gauge);
    }
    batt_update_empty_flag();
    if (g_batt_gauge > 6)
        g_batt_gauge = 6;
}

/* ======================================================================================== */
/* heater duty (called by the fire screen; kept here because the stock module split put it here)  */
/* ======================================================================================== */

/* 08006100 heater_duty_for_volts: PWM compare (of 2661 = 100 %) that gives an RMS coil voltage of
 * `volts` from the present battery voltage Vb = adc_vbat_raw() * 0.001465 V:
 *   Vb < volts : 2661 (full on)
 *   else       : 2661 * (float)(1.04 * volts^2 / Vb^2), truncated, clamped to 2661. */
uint16_t fnm1_08006100(float volts)
{
    unsigned raw = adc_vbat_raw();
    float vb = (float)((double)raw * 0.001465);
    float k;
    uint16_t d;
    if (cfr_lo(volts, vb)) {
        k = 1.0f;
    } else {
        float vb2 = vb * vb;
        float t2 = volts * volts;
        float q = fnm1_08000274(t2, vb2);
        k = (float)((double)q * 1.04);
    }
    d = (uint16_t)(unsigned)(2661.0f * k);
    if (d > 0xa65)
        d = 0xa65;
    return d;
}

/* 08005d8c heater_regulate (fire screen, every UI tick while firing): re-reads the coil sense words
 * (ram_034 / ram_036, scaled raw*2*g_adc_lsb) and re-applies the duty while the sense is > 200000.
 *   normal mode (g_power_mode 0): one channel (g_coil_sel) -> fnm1_08006228 (duty for the target);
 *   boost mode: coil 1 (TIM8 CH1) at 3.0 V (g_coil_volt_sel) or 3.3 V, coil 2 (TIM1 CH3) at 3.5 V or
 *   3.3 V, each re-computed by heater_duty_for_volts. */
void fnm1_08005d8c(void)
{
    if (g_power_mode == 0) {
        if (g_coil_sel == 0) {
            g_coil1_sense = adc_batt_raw() * 2 * g_adc_lsb;
            if (g_coil1_sense > 200000)
                fnm1_08006228();
        } else {
            g_coil1_sense = adc_coil_raw() * 2 * g_adc_lsb;
            if (g_coil1_sense > 200000)
                fnm1_08006228();
        }
    } else {
        g_coil1_sense = adc_batt_raw() * 2 * g_adc_lsb;
        if (g_coil1_sense > 200000) {
            if (g_coil_volt_sel != 0) {
                g_duty_tim8 = heater_duty_for_volts(3.0f);
                fnm1_08004be8(g_duty_tim8);
            } else {
                g_duty_tim8 = heater_duty_for_volts(3.3f);
                fnm1_08004be8(g_duty_tim8);
            }
        }
        g_coil2_sense = adc_coil_raw() * 2 * g_adc_lsb;
        if (g_coil2_sense > 200000) {
            if (g_coil_volt_sel != 0) {
                g_duty_tim1 = heater_duty_for_volts(3.5f);
                fnm1_08004c04(g_duty_tim1);
            } else {
                g_duty_tim1 = heater_duty_for_volts(3.3f);
                fnm1_08004c04(g_duty_tim1);
            }
        }
    }
}

/* ======================================================================================== */
/* GPIO set-up at boot and after every wake from STOP                                       */
/* ======================================================================================== */

/* 08005e80 gpio_init_run: clocks for GPIOA/B/C + AFIO (APB2 0x301d), SWD pins, then
 *   PA1 PA2 analog (TV1/TV2 sense), PB2 analog, PA0 input, PA5 open-drain high (coil gate off),
 *   PB4 open-drain high (static enable, driven low by main), PA12 push-pull high, PA4 high (the stock code configures
 *   PA12 a second time here and sets PA4's output latch), PB1 PB2 input pull-up, PC14 PC15 input,
 *   PB0 output (charger ISET), chg_enable, PA3 input pull-down (MIC), PB2 pull-up, PA7 input pull-up
 *   (button), PA4 push-pull low, then the MIC EXTI. The init struct is reused between calls exactly
 *   as the stock code does (fields not rewritten keep their previous value). */
/* Fallback for builds without src/sys_a_tick_irq.c (stock draw_exti_init in asm reads the stale
 * stack itself); the all-C build links sys_a's draw_exti_init_pull. */
__attribute__((weak)) void draw_exti_init_pull(uint32_t pull)
{
    (void)pull;
    draw_exti_init();
}
void board_gpio_init_pull(uint32_t exti_pull)
{
    GPIO_InitType s;
    RCC_EnableAPB2PeriphClk(0x301d, ENABLE);
    swd_pins_init();
    GPIO_InitStruct(&s);
    s.Pin = 6;
    s.GPIO_Mode = 3;
    GPIO_InitPeripheral(GPIOA, &s);
    s.Pin = 4;
    s.GPIO_Mode = 3;
    GPIO_InitPeripheral(GPIOB, &s);
    s.GPIO_Mode = 0;
    s.GPIO_Speed = 0;
    s.Pin = 1;
    GPIO_InitPeripheral(GPIOA, &s);
    s.Pin = 0x20;
    s.GPIO_Speed = 0;
    s.GPIO_Mode = 0x11;
    GPIO_InitPeripheral(GPIOA, &s);
    GPIO_SetBits(GPIOA, 0x20);
    s.Pin = 0x10;
    s.GPIO_Speed = 0;
    s.GPIO_Mode = 0x11;
    GPIO_InitPeripheral(GPIOB, &s);
    GPIO_SetBits(GPIOB, 0x10);
    s.Pin = 0x1000;
    s.GPIO_Speed = 0;
    s.GPIO_Mode = 1;
    GPIO_InitPeripheral(GPIOA, &s);
    GPIO_SetBits(GPIOA, 0x1000);
    s.Pin = 0x1000;
    s.GPIO_Speed = 0;
    s.GPIO_Mode = 1;
    GPIO_InitPeripheral(GPIOA, &s);
    GPIO_SetBits(GPIOA, 0x10);
    s.GPIO_Mode = 0;
    s.GPIO_Speed = 0;
    s.GPIO_Pull = 1;
    s.Pin = 6;
    GPIO_InitPeripheral(GPIOB, &s);
    s.GPIO_Mode = 0;
    s.GPIO_Speed = 0;
    s.Pin = 0xc000;
    GPIO_InitPeripheral(GPIOC, &s);
    s.Pin = 1;
    s.GPIO_Speed = 0;
    s.GPIO_Mode = 1;
    GPIO_InitPeripheral(GPIOB, &s);
    chg_enable();
    GPIO_InitStruct(&s);
    s.GPIO_Mode = 0;
    s.GPIO_Speed = 0;
    s.GPIO_Pull = 2;
    s.Pin = 8;
    GPIO_InitPeripheral(GPIOA, &s);
    s.GPIO_Mode = 0;
    s.GPIO_Speed = 0;
    s.GPIO_Pull = 1;
    s.Pin = 4;
    GPIO_InitPeripheral(GPIOB, &s);
    s.Pin = 0x80;
    GPIO_InitPeripheral(GPIOA, &s);
    s.Pin = 0x10;
    s.GPIO_Speed = 0;
    s.GPIO_Mode = 1;
    GPIO_InitPeripheral(GPIOA, &s);
    GPIO_ResetBits(GPIOA, 0x10);
    draw_exti_init_pull(exti_pull);
}
/* draw_exti_init reads GPIO_Pull from stale stack: 0 on this boot path (main), 2 after a STOP wake
 * (sys_sleep calls board_gpio_init_pull(STALE_EXTI0_PULL_WAKE) directly). See include/stale.h. */
void fnm1_08005e80(void)
{
    board_gpio_init_pull(STALE_EXTI0_PULL_BOOT);
}

/* ======================================================================================== */
/* button click logic (TIM6 slow tick, 10.08 ms)                                            */
/* ======================================================================================== */

/* 08003f38 btn_clicks_eval: >= 5 clicks in one window -> power-off screen 5 (from the screens 0, 3,
 * 8, 9, 10, 14); the click count is cleared in any case. */
void fnm1_08003f38(void)
{
    if (g_btn_clicks >= 5) {
        g_btn_clicks = 0;
        if (g_ui_screen == 0 || g_ui_screen == 9 || g_ui_screen == 8 || g_ui_screen == 3 ||
            g_ui_screen == 0xa || g_ui_screen == 0xe) {
            g_ui_screen = 5;
            ui_enter_screen();
        }
    } else {
        g_btn_clicks = 0;
    }
}

/* 08006860 btn_click_tick (TIM6 ISR, every 10.08 ms): the click window opened by a press
 * (fnm1_08007618 sets g_btn_click_win = 1, g_btn_clicks++) lasts 50 ticks (~0.5 s):
 *   window over, button (PA7) released -> btn_clicks_eval; still held -> clicks discarded;
 *   5 clicks before that -> btn_clicks_eval at once;
 *   >= 1 click on the off screen 4 (and g_ui_flags1b bit6 clear) -> screen 6 (switch on). */
void fnm1_08006860(void)
{
    if (g_btn_click_win == 1) {
        uint16_t t = (uint16_t)(g_btn_click_ticks + 1);
        g_btn_click_ticks = t;
        if (t >= 0x32) {
            if (GPIOA->PID & 0x80) {
                g_btn_click_ticks = 0;
                g_btn_click_win = 0;
                btn_clicks_eval();
            } else {
                g_btn_click_ticks = 0;
                g_btn_click_win = 0;
                g_btn_clicks = 0;
            }
        } else if (g_btn_clicks >= 5) {
            g_btn_click_ticks = 0;
            g_btn_click_win = 0;
            btn_clicks_eval();
        } else if (g_btn_clicks >= 1 && g_ui_screen == 4 && !(g_ui_flags1b & 0x40)) {
            g_ui_screen = 6;
            g_btn_clicks = 0;
            ui_enter_screen();
        }
    }
}

/* ======================================================================================== */
/* screen handlers (ui_screen_table 0x08007C8C)                                             */
/* ======================================================================================== */

/* 08006e04 screen 0 ui_screen_home: battery part, juice part, strip animation (all sys module) */
void fnm1_08006e04(void)
{
    fnm1_08006eb4();
    fnm1_0800417c();
    fnm1_08003c84();
}

/* 08002ff8 screen 1 ui_screen_wake (after a wake from STOP by button/charger): LCD power-up step;
 * when the panel is up: idle timer 0, home, full redraw, backlight on. */
void fnm1_08002ff8(void)
{
    fnm1_08002ab0();
    if (g_lcd_power_state == 0xd) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        fnm1_08002f8c();
        fnm1_08003e74();
    }
}

/* 08007880 screen 2 ui_state_prefire (wake by a puff): LCD power-up step; when up: fire screen 3 and
 * g_ui_flags1b bit2 (fire screen turns the backlight on); meanwhile keep the heater going. */
void ui_state_prefire(void)
{
    fnm1_08002ab0();
    if (g_lcd_power_state == 0xd) {
        g_ui_screen = 3;
        g_ui_flags1b = (g_ui_flags1b & ~4) + 4;
    } else if (g_ui_flags & 0x20) {
        g_idle_ticks = 0;
        fnm1_08006228();
    }
}

/* 08007770 screen 3 ui_screen_fire: while firing (g_ui_flags bit5): idle 0, track the puff timer,
 * full-screen animation step, heater regulation (+ backlight if bit2 of g_ui_flags1b). The puff
 * continues while MIC (PA3) is high. At the end: heater off, after-puff screen 14 (entered inline),
 * g_puff_len = puff length, usage += length (normal mode, also g_usage_mode0) or length*1.67 (boost). */
void fnm1_08007770(void)
{
    if (g_ui_flags & 0x20) {
        g_idle_ticks = 0;
        if (g_puff_ticks_seen != g_puff_ticks)
            g_puff_ticks_seen = g_puff_ticks;
        fnm1_08004df4();
        if (!(g_ui_flags1b & 4)) {
            heater_regulate();
        } else {
            heater_regulate();
            fnm1_08003e74();
        }
    }
    if ((GPIOA->PID & 8) && (g_ui_flags & 0x20))
        return;
    if (g_ui_flags & 0x20) {
        g_ui_flags &= ~0x20;
        fnm1_080015dc();
        batt_measure_schedule();
    }
    g_idle_ticks = 0;
    g_ui_flags = (g_ui_flags & ~0x40) + 0x40;
    g_ui_screen_ticks = 0;
    g_ui_screen = 0xe;
    g_puff_len = g_puff_ticks;
    if (g_power_mode == 0) {
        g_usage_total = g_usage_total + g_puff_len;
        g_usage_mode0 = g_usage_mode0 + g_puff_len;
    } else {
        uint16_t add = (uint16_t)(unsigned)((double)(unsigned)g_puff_len * 1.67);
        g_usage_total = add + g_usage_total;
    }
}

/* 08007b38 screen 4 ui_screen_off ("off": LCD dark unless charging). After a wake from STOP while on
 * this screen g_ui_flags1c bit5 asks for the LCD power-up first; otherwise the charge-full check
 * (fnm1_08007af8) and the charge display (fnm1_08005228). */
void fnm1_08007b38(void)
{
    if (g_ui_flags1c & 0x20) {
        fnm1_08002ab0();
        if (g_lcd_power_state == 0xd)
            g_ui_flags1c &= ~0x20;
    } else {
        fnm1_08007af8();
        fnm1_08005228();
    }
}

/* 08007b74 screen 5 ui_screen_poweroff (5 clicks): first pass clears the screen; next pass (>= 2 ticks)
 * idle timer = 200 (sleep soon), charge animation off, backlight off, clear again, charge display off,
 * screen 4 (not via ui_enter_screen). */
void fnm1_08007b74(void)
{
    if (g_ui_flags & 0x40) {
        g_ui_flags &= ~0x40;
        g_ui_screen_ticks = 0;
        g_idle_ticks = 0;
        fnm1_0800369c();
    } else if (g_ui_screen_ticks >= 2 && !(g_ui_flags & 0x40)) {
        g_idle_ticks = 0xc8;
        g_chg_anim_on = 0;
        fnm1_080023a8();
        fnm1_0800369c();
        fnm1_080013b4();
        g_ui_screen = 4;
    }
}

/* 08007c60 screen 6 ui_screen_poweron_wake (click on screen 4): LCD power-up step; when up: screen 7 */
void fnm1_08007c60(void)
{
    fnm1_08002ab0();
    if (g_lcd_power_state == 0xd) {
        g_idle_ticks = 0;
        g_ui_screen = 7;
        ui_enter_screen();
    }
}

/* 08007be8 screen 7 ui_screen_poweron: first pass resets the animation; second pass: clear the screen,
 * full home redraw, backlight on, home screen 0. */
void fnm1_08007be8(void)
{
    if (g_ui_flags & 0x40) {
        g_ui_flags &= ~0x40;
        g_ui_screen_ticks = 0;
        ui_anim_reset();
        g_idle_ticks = 0;
    } else if (!(g_ui_flags & 0x40)) {
        g_idle_ticks = 0;
        g_ui_flags &= ~2;
        g_chg_anim_on = 0;
        g_ui_screen = 0;
        fnm1_0800369c();
        fnm1_08002f8c();
        ui_anim_reset();
        fnm1_08003e74();
    }
}

/* 08006470 screen 8 ui_screen_abort (ADC ISR protection tripped during a puff): LCD power-up step;
 * first pass (>= 2 ticks): heater off, re-measure battery, idle 0; after > 10 ticks with the LCD up:
 * home, redrawn only if the fire animation had overdrawn it (g_ui_flags1b bit1). No error picture. */
void fnm1_08006470(void)
{
    fnm1_08002ab0();
    if (g_ui_screen_ticks >= 2 && (g_ui_flags & 0x40)) {
        g_ui_flags &= ~0x40;
        fnm1_080015dc();
        batt_measure_schedule();
        g_idle_ticks = 0;
    } else if (g_ui_screen_ticks > 10 && g_lcd_power_state == 0xd) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        if (g_ui_flags1b & 2) {
            fnm1_0800369c();
            fnm1_08002f8c();
            ui_anim_reset();
            g_ui_flags1b &= ~2;
        }
    }
}

/* 080063e4 screen 9 ui_screen_abort_noheat (never selected): as 8 without heater-off */
void fnm1_080063e4(void)
{
    fnm1_08002ab0();
    if (g_ui_screen_ticks >= 2 && (g_ui_flags & 0x40)) {
        g_ui_flags &= ~0x40;
        g_idle_ticks = 0;
        batt_measure_schedule();
    } else if (g_ui_screen_ticks > 10 && g_lcd_power_state == 0xd) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        if (g_ui_flags1b & 2) {
            fnm1_0800369c();
            fnm1_08002f8c();
            ui_anim_reset();
            g_ui_flags1b &= ~2;
        }
    }
}

/* 08005ff4 screen 10 ui_screen_abort_dup (never selected): same code as screen 8 */
void fnm1_08005ff4(void)
{
    fnm1_08002ab0();
    if (g_ui_screen_ticks >= 2 && (g_ui_flags & 0x40)) {
        g_ui_flags &= ~0x40;
        fnm1_080015dc();
        batt_measure_schedule();
        g_idle_ticks = 0;
    } else if (g_ui_screen_ticks > 10 && g_lcd_power_state == 0xd) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        if (g_ui_flags1b & 2) {
            fnm1_0800369c();
            fnm1_08002f8c();
            ui_anim_reset();
            g_ui_flags1b &= ~2;
        }
    }
}

/* 080070b8 screen 11 ui_screen_puff_timeout (TIM6 ISR: puff > 1000 slow ticks = 10.08 s; it already
 * added 1000 (boost 1670) to the usage): first pass (>= 2 ticks): heater off, re-measure battery,
 * home redrawn if overdrawn; after > 4 ticks: home. */
void fnm1_080070b8(void)
{
    if (g_ui_screen_ticks >= 2 && (g_ui_flags & 0x40)) {
        g_ui_flags &= ~0x40;
        fnm1_080015dc();
        batt_measure_schedule();
        if (g_ui_flags1b & 2) {
            fnm1_0800369c();
            fnm1_08002f8c();
            g_ui_flags1b &= ~2;
        }
        g_idle_ticks = 0;
    } else if (g_ui_screen_ticks > 4) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        ui_anim_reset();
        g_ui_screen_ticks = 0;
    }
}

/* 08006654 screen 12 ui_screen_version (button held 10 s): first pass (>= 1 tick) black screen, version
 * bitmap, backlight on; after 3000 ticks (~3 s) black, home redraw. */
void fnm1_08006654(void)
{
    if (g_ui_screen_ticks >= 1 && (g_ui_flags & 0x40)) {
        g_ui_flags &= ~0x40;
        fnm1_0800369c();
        fnm1_0800663c();
        fnm1_08003e74();
    } else if (g_ui_screen_ticks > 3000) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        g_puff_ticks = 0;
        lcd_fill_rect(0, 0, UI_W, UI_H, 0);
        ui_anim_reset();
        fnm1_08002f8c();
    }
}

/* 08006c28 screen 13 ui_screen_redraw (button held 1 s on home: brightness toggled): full home redraw
 * (shows the new brightness icon) and backlight at the new level, home. */
void fnm1_08006c28(void)
{
    g_idle_ticks = 0;
    g_ui_screen = 0;
    fnm1_08002f8c();
    fnm1_08003e74();
}

/* 08006738 screen 14 ui_screen_afterpuff: the full-screen animation runs on for 2500 ticks (~2.5 s)
 * after the puff (idle timer held at 0), then puff timer 0, black, home redraw. The stock compare
 * with 1250 is dead (both branches identical). */
void fnm1_08006738(void)
{
    if (g_ui_screen_ticks >= 1 && (g_ui_flags & 0x40)) {
        g_ui_flags &= ~0x40;
    } else if (g_ui_screen_ticks > 2500) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        g_puff_ticks = 0;
        lcd_fill_rect(0, 0, UI_W, UI_H, 0);
        ui_anim_reset();
        fnm1_08002f8c();
    } else {
        (void)g_ui_screen_ticks;     /* stock: if (ticks >= 1250) ... else ... (same code) */
        fnm1_080066c8();
        g_idle_ticks = 0;
    }
}
