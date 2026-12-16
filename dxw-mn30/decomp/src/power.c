/* power.c -- coil outputs (PA6/PA3/PA1, active-low gates), coil check, software PWM,
 * button (PF2) and draw sensor (PF3) debouncing.
 *
 * Coil gates are active low; see tools/notes_power.md. */
/* REPLACES: button_debounce button_hold_tick coilB_check coilC_check coilA_check low_battery_indicate draw_sensor_tick coil_error_indicate coilB_duty_update coilC_duty_update coilA_duty_update coilB_pwm_tick coilC_pwm_tick coilA_pwm_tick pwm_start_puff coils_all_off pa5_analog pa5_input pa5_nopull pa5_pullup pa4_analog pa4_input pa4_nopull pa4_pullup pa2_analog pa2_input pa2_nopull pa2_pullup draw_release */
#include "power.h"

/* RAM is addressed as byte offsets from this base in the per-coil tables below. */
#define RB  ((uint8_t *)0x200000C0u)
#define O(a) ((a) - 0xC0u)

/* ---- sense-pin mode helpers (PA2 / PA4 / PA5) ---- */

/* MODER of PAn: analog (11) or input (00), one read-modify-write. */
static void sense_moder(uint32_t pin, int analog)
{
    uint32_t m = 3u << (2 * pin), v = GPIOA_MODER;
    GPIOA_MODER = analog ? (v | m) : (v & ~m);
}

/* PUPDR of PAn: clear (no pull); then, for pull-up, a second read-modify-write sets 01. */
static void sense_pupd(uint32_t pin, int up)
{
    GPIOA_PUPDR &= ~(3u << (2 * pin));
    if (up)
        GPIOA_PUPDR |= 1u << (2 * pin);
}

/* PA5 (coil 0 sense): analog */
void pa5_analog(void) { sense_moder(5, 1); }
/* PA5: input */
void pa5_input(void) { sense_moder(5, 0); }
/* PA5: no pull */
void pa5_nopull(void) { sense_pupd(5, 0); }
/* PA5: pull-up */
void pa5_pullup(void) { sense_pupd(5, 1); }
/* PA4 (coil 1 sense): analog */
void pa4_analog(void) { sense_moder(4, 1); }
/* PA4: input */
void pa4_input(void) { sense_moder(4, 0); }
/* PA4: no pull */
void pa4_nopull(void) { sense_pupd(4, 0); }
/* PA4: pull-up */
void pa4_pullup(void) { sense_pupd(4, 1); }
/* PA2 (coil 2 sense): analog */
void pa2_analog(void) { sense_moder(2, 1); }
/* PA2: input */
void pa2_input(void) { sense_moder(2, 0); }
/* PA2: no pull */
void pa2_nopull(void) { sense_pupd(2, 0); }
/* PA2: pull-up */
void pa2_pullup(void) { sense_pupd(2, 1); }

/* ---- all coils off / PWM state ---- */

/* All coils off: clear the PWM measure flags and the firing flag, then drive the three
 * gates HIGH (off) in the order PA6, PA3, PA1. */
void coils_all_off(void)
{
    PW8(0x0FA) = 0; PW8(0x0FB) = 0;
    PW8(0x10C) = 0; PW8(0x10E) = 0;
    PW8(0x118) = 0; PW8(0x11A) = 0;
    g_firing = 0;
    GPIOA_BSRR = PIN_GATE0;
    GPIOA_BSRR = PIN_GATE1;
    GPIOA_BSRR = PIN_GATE2;
}

/* Start of a puff: reset the three software-PWM channels to 95 % duty and set the firing flag. */
void pwm_start_puff(void)
{
    PW8(0x0FA) = 0; PW8(0x0FB) = 0; PW8(0x0F9) = 95; PW8(0x0F8) = 95; PW8(0x0F7) = 0;
    g_firing = 1;
    PW8(0x10C) = 0; PW8(0x10E) = 0; PW8(0x10B) = 95; PW8(0x10A) = 95; PW8(0x10D) = 0;
    PW8(0x118) = 0; PW8(0x11A) = 0; PW8(0x117) = 95; PW8(0x116) = 95; PW8(0x119) = 0;
}

/* Error/stop: if no indication is running yet (0x14B == 0), reset the indicators,
 * start indication 0x10 and set the 0xF0 display code to 0x12. */
void coil_error_indicate(void)
{
    if (PW8(0x14B) == 0) {
        leds_fx_stop();
        hid_ind_0a58(0x10);
        PW8(0x14B) = 1;
        PW8(0x0F0) = 0x12;
    }
}

/* Low-battery indication: clear 0xDA, reset the indicators and start indication 0x10. */
void low_battery_indicate(void)
{
    PW8(0x0DA) = 0;
    leds_fx_stop();
    hid_ind_09e8(0x10);
}

/* Draw-sensor release: clear the fire request (0xEB), the draw counter and 0xEF. */
void draw_release(void)
{
    PW8(0x0EB) = 0;
    PW8(0x160) = 0;
    PW8(0x0EF) = 0;
}

/* ---- software PWM, one tick (called from the TIM1 update interrupt) ---- */

/* per-channel RAM: counter, latched duty, measure flag, sub-counter, on flag, duty */
enum { P_CNT, P_LATCH, P_FLAG, P_SUB, P_ON, P_DUTY };

/* 100-step PWM period. Gate ON (pin low) while cnt <= latched duty; after 5 ON ticks the
 * measure flag goes 1 (main loop samples the coil voltage then). Duty latched each period. */
static void pwm_tick(const uint8_t *o, uint32_t gate)
{
    uint8_t c = ++RB[o[P_CNT]];
    if (c <= RB[o[P_LATCH]]) {
        GPIOA_BRR = gate;
        if (RB[o[P_FLAG]] == 0 && ++RB[o[P_SUB]] >= 5) {
            RB[o[P_SUB]] = 0;
            RB[o[P_FLAG]]++;
        }
    } else {
        RB[o[P_ON]] = 0;
        GPIOA_BSRR = gate;
        RB[o[P_FLAG]] = 0;
        RB[o[P_SUB]] = 0;
    }
    if (c >= 100) {
        RB[o[P_CNT]] = 0;
        RB[o[P_LATCH]] = RB[o[P_DUTY]];
        RB[o[P_FLAG]] = 0;
    }
}

static const uint8_t pwm1[] = { O(0x10D), O(0x10A), O(0x10C), O(0x10E), O(0x0F3), O(0x10B) };
static const uint8_t pwm2[] = { O(0x119), O(0x116), O(0x118), O(0x11A), O(0x0F4), O(0x117) };
static const uint8_t pwm0[] = { O(0x0F7), O(0x0F8), O(0x0FA), O(0x0FB), O(0x0F2), O(0x0F9) };

/* PWM tick, coil 1 (PA3) */
void coilB_pwm_tick(void) { pwm_tick(pwm1, PIN_GATE1); }
/* PWM tick, coil 2 (PA1) */
void coilC_pwm_tick(void) { pwm_tick(pwm2, PIN_GATE2); }
/* PWM tick, coil 0 (PA6) */
void coilA_pwm_tick(void) { pwm_tick(pwm0, PIN_GATE0); }

/* ---- duty from target / measured voltage ---- */

/* duty% = target_mV * 100 / measured_mV, stored as a byte, clamped to 50..100. */
static void duty_calc(uint32_t tgt, uint32_t mv, uint32_t duty)
{
    uint8_t d = HID_UDIV(PW16(tgt) * 100u, PW16(mv));
    if (d < 50)
        d = 50;
    else if (d > 100)
        d = 100;
    PW8(duty) = d;
}

/* coil 1 (PA3): target 0x108, measured 0xC8 -> duty 0x10B */
void coilB_duty_update(void) { duty_calc(0x108, 0x0C8, 0x10B); }
/* coil 2 (PA1): target 0x112, measured 0x114 -> duty 0x117 */
void coilC_duty_update(void) { duty_calc(0x112, 0x114, 0x117); }
/* coil 0 (PA6): target 0xFE, measured 0xC6 -> duty 0xF9 */
void coilA_duty_update(void) { duty_calc(0x0FE, 0x0C6, 0x0F9); }

/* ---- coil check ---- */

typedef struct {
    uint8_t ms;       /* settle delay before the check, ms */
    uint8_t gate;     /* gate pin mask on GPIOA */
    uint8_t sense;    /* sense pin number on GPIOA == its ADC channel */
    uint8_t fault;    /* bit in g_coil_faults */
    uint8_t state;    /* RAM offsets (from 0x200000C0): result code, */
    uint8_t on;       /*   "on" flag cleared before the measurement, */
    uint8_t mv;       /*   measured sense voltage in mV */
} coil_t;

static const coil_t coil1 = { 10, PIN_GATE1, 4, 2, O(0x107), O(0x0F3), O(0x0C8) };
static const coil_t coil2 = { 10, PIN_GATE2, 2, 4, O(0x110), O(0x0F4), O(0x114) };
static const coil_t coil0 = {  5, PIN_GATE0, 5, 1, O(0x0FC), O(0x0F2), O(0x0C6) };

/* Result code: 5 = short / too low a load (fault), 30 = no coil (open, fault), 10 = OK.
 * 1) gate on 35 us: sense low -> output shorted -> all off, error, 5.
 * 2) gate off, sense pull-up, 40 us: sense still high -> nothing on the output -> 30.
 * 3) gate on 40 us, ADC the sense node and VREFINT; node/VDD <= 93.5 % -> 5, else 10. */
/* Step 3 of the check: gate on, sample, gate off. Returns node/VDD in per mille. */
static __attribute__((noinline)) uint32_t coil_measure(const coil_t *c)
{
    uint16_t v;

    sense_pupd(c->sense, 0);
    GPIOA_BRR = c->gate;
    hid_delay_us(40);
    sense_moder(c->sense, 1);
    RB[c->on] = 0;
    g_vdd_raw = hid_adc_read(12);
    g_vbat_load_mv = HID_UDIV(4914000u, g_vdd_raw);
    g_sense_raw = hid_adc_read(c->sense);
    v = HID_UDIV(g_sense_raw * 1200u, g_vdd_raw);
    *(uint16_t *)(RB + c->mv) = v;
    GPIOA_BSRR = c->gate;
    v = HID_UDIV(v * 1000u, g_vbat_load_mv);
    g_check_ratio = v;
    return v;
}

static void coil_check(const coil_t *c)
{
    uint32_t sm = 1u << c->sense;
    uint8_t code = 5;

    hid_delay_ms(c->ms);
    sense_moder(c->sense, 0);
    GPIOA_BRR = c->gate;
    hid_delay_us(35);
    if (!(GPIOA_IDR & sm)) {
        GPIOA_BSRR = c->gate;
        coils_all_off();
        coil_error_indicate();
    } else {
        GPIOA_BSRR = c->gate;
        sense_pupd(c->sense, 1);
        hid_delay_us(40);
        if (GPIOA_IDR & sm) {
            RB[c->state] = 30;
            g_coil_faults |= c->fault;
            sense_pupd(c->sense, 0);
            return;
        }
        if (coil_measure(c) > 935)
            code = 10;
    }
    RB[c->state] = code;
    if (code == 5)
        g_coil_faults |= c->fault;
}

/* Coil check, coil 1 (gate PA3, sense PA4) */
void coilB_check(void) { coil_check(&coil1); }
/* Coil check, coil 2 (gate PA1, sense PA2) */
void coilC_check(void) { coil_check(&coil2); }
/* Coil check, coil 0 (gate PA6, sense PA5) */
void coilA_check(void) { coil_check(&coil0); }

/* ---- button PF2 ---- */

#define BTN  (GPIOF_IDR & PF_BUTTON)

/* Button debounce (main loop). 0x128 = last raw level. On a level change: store the level,
 * wait 2 ms, and if it held: press -> 0x129 = 1, click count 0x12A++ (first click clears the
 * click-window timer 0x12B), 0x12F = 0; release -> 0x129 = 0, and unless the press was a hold
 * (0x12D) 0x12E = 1 (release event), 0x12F = 0. Hold counter 0x12C restarts on either edge.
 * If it bounced, 0x128 is re-read from the pin. */
void button_debounce(void)
{
    if (!((PW8(0x128) == 0 && BTN) || (PW8(0x128) == 1 && !BTN)))
        return;
    PW8(0x128) = 0;
    if (BTN)
        PW8(0x128) = 1;
    hid_delay_ms(2);
    if ((PW8(0x128) == 0 && !BTN) || (PW8(0x128) == 1 && BTN)) {
        PW8(0x12C) = 0;
        if (BTN) {
            PW8(0x129) = 0;
            if (PW8(0x12D) != 1) {
                PW8(0x12E) = 1;
                PW8(0x12F) = 0;
            }
            PW8(0x12D) = 0;
        } else {
            PW8(0x129) = 1;
            if (PW8(0x12A) == 0)
                PW8(0x12B) = 0;
            PW8(0x12F) = 0;
            PW8(0x12A)++;
        }
    } else {
        PW8(0x128) = 1;
        if (!BTN)
            PW8(0x128) = 0;
    }
}

/* Long-press detector (every 10th main-loop pass). While held, count 0x12C up to 100; at 28
 * the press becomes a hold (0x12D = 1) and toggles 0x11F: 0 -> 1 runs the "on" sequence
 * (indicators reset, indication 0x10, disp_lamp_test, display tables cleared), 1 -> 0 runs
 * disp_boot_anim_start. Both reset the coil selection 0x7F9 to 1 and clear 0x7F4/0x7F5. */
void button_hold_tick(void)
{
    if (PW8(0x129) != 1 || PW8(0x12C) >= 100)
        return;
    if (++PW8(0x12C) != 28)
        return;
    PW8(0x12D) = 1;
    PW8(0x11C) = 0; PW8(0x11D) = 0; PW8(0x135) = 0;
    if (PW8(0x11F) == 0) {
        PW8(0x11F) = 1; PW8(0x11E) = 1;
        g_coil_mask = 1; PW8(0x7F4) = 0; PW8(0x7F5) = 0;
        leds_fx_stop();
        hid_ind_09e8(0x10);
        disp_lamp_test();
        PW8(0x177) = 0; PW8(0x179) = 0; PW8(0x178) = 0;
    } else {
        PW8(0x11E) = 0; PW8(0x11F) = 0;
        g_coil_mask = 1; PW8(0x7F4) = 0; PW8(0x7F5) = 0;
        disp_boot_anim_start();
    }
}

/* ---- draw sensor PF3 (every 2nd TIM1 update) ---- */

/* Two saturating (250) counters: 0x160 = ticks with PF3 high (drawing), 0x15F = ticks low.
 * 50 low ticks -> release (draw_release). With no error/indication pending (0xF0, 0xEF), 50
 * high ticks request a puff (0xEB = 2); if 0xE2 is set instead, PB1 goes high, 0xE1 = 0, and
 * after 200 high ticks the request is raised and 0xE2..0xE4 cleared. */
void draw_sensor_tick(void)
{
    if (!(GPIOF_IDR & PF_DRAW)) {
        PW8(0x160) = 0;
        if (PW8(0x15F) < 250)
            PW8(0x15F)++;
    } else {
        PW8(0x15F) = 0;
        if (PW8(0x160) < 250)
            PW8(0x160)++;
    }
    if (PW8(0x15F) >= 50)
        draw_release();
    if (PW8(0x0F0) != 0 || PW8(0x0EF) != 0 || PW8(0x160) < 50)
        return;
    if (PW8(0x0E2) == 0) {
        if (PW8(0x0EB) == 0)
            PW8(0x0EB) = 2;
        return;
    }
    GPIOB_BSRR = PB_PB1;
    PW8(0x0E1) = 0;
    if (PW8(0x160) >= 200 && PW8(0x0EB) == 0) {
        PW8(0x0EB) = 2;
        PW8(0x0E2) = 0; PW8(0x0E3) = 0; PW8(0x0E4) = 0;
    }
}
