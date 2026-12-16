/* display.c -- the charlieplexed LED display (9 pins, 68 LEDs) and its state machine.
 * Full LED map, scan order, states and timings: tools/notes_display.md. */
/* REPLACES: disp_pb8_out disp_pb8_hi disp_pb8_lo disp_pb6_out disp_pb6_hi disp_pb6_lo disp_pb5_out disp_pb5_hi disp_pb5_lo disp_pb4_out disp_pb4_hi disp_pb4_lo disp_pb3_out disp_pb3_hi disp_pb3_lo disp_pa15_out disp_pa15_hi disp_pa15_lo disp_pa11_out disp_pa11_hi disp_pa11_lo disp_pa9_out disp_pa9_hi disp_pa9_lo disp_pa8_out disp_pa8_hi disp_pa8_lo disp_scan_step disp_blank disp_clear_groups disp_show_levels disp_boot_anim_start disp_show_status disp_lamp_test disp_off disp_slow_tick disp_status_tick disp_poweron_tick */
#include "display.h"
#include "fw_ram.h"

/* ======================================================================================
 * Pin helpers. Each display pin has three: switch it to push-pull output (MODER = 01; the
 * idle state is analog/high-Z), drive it high (BSRR) = LED anode, drive it low (BRR) = cathode.
 * ====================================================================================== */
#define NOINLINE __attribute__((noinline))

static inline void mode_out(volatile uint32_t *moder, uint32_t pin)
{
    *moder &= ~(3u << (2 * pin));    /* two separate read-modify-writes, as stock */
    *moder |= 1u << (2 * pin);
}

/* PB8: output / high / low */
NOINLINE
void disp_pb8_out(void) { mode_out(&DISP_GPIOB_MODER, 8); }
void disp_pb8_hi(void) { disp_pb8_out(); DISP_GPIOB_BSRR = 1u << 8; }
void disp_pb8_lo(void) { disp_pb8_out(); DISP_GPIOB_BRR = 1u << 8; }
/* PB6: output / high / low */
NOINLINE
void disp_pb6_out(void) { mode_out(&DISP_GPIOB_MODER, 6); }
void disp_pb6_hi(void) { disp_pb6_out(); DISP_GPIOB_BSRR = 1u << 6; }
void disp_pb6_lo(void) { disp_pb6_out(); DISP_GPIOB_BRR = 1u << 6; }
/* PB5: output / high / low */
NOINLINE
void disp_pb5_out(void) { mode_out(&DISP_GPIOB_MODER, 5); }
void disp_pb5_hi(void) { disp_pb5_out(); DISP_GPIOB_BSRR = 1u << 5; }
void disp_pb5_lo(void) { disp_pb5_out(); DISP_GPIOB_BRR = 1u << 5; }
/* PB4: output / high / low */
NOINLINE
void disp_pb4_out(void) { mode_out(&DISP_GPIOB_MODER, 4); }
void disp_pb4_hi(void) { disp_pb4_out(); DISP_GPIOB_BSRR = 1u << 4; }
void disp_pb4_lo(void) { disp_pb4_out(); DISP_GPIOB_BRR = 1u << 4; }
/* PB3: output / high / low */
NOINLINE
void disp_pb3_out(void) { mode_out(&DISP_GPIOB_MODER, 3); }
void disp_pb3_hi(void) { disp_pb3_out(); DISP_GPIOB_BSRR = 1u << 3; }
void disp_pb3_lo(void) { disp_pb3_out(); DISP_GPIOB_BRR = 1u << 3; }
/* PA15: output / high / low */
NOINLINE
void disp_pa15_out(void) { mode_out(&DISP_GPIOA_MODER, 15); }
void disp_pa15_hi(void) { disp_pa15_out(); DISP_GPIOA_BSRR = 1u << 15; }
void disp_pa15_lo(void) { disp_pa15_out(); DISP_GPIOA_BRR = 1u << 15; }
/* PA11: output / high / low */
NOINLINE
void disp_pa11_out(void) { mode_out(&DISP_GPIOA_MODER, 11); }
void disp_pa11_hi(void) { disp_pa11_out(); DISP_GPIOA_BSRR = 1u << 11; }
void disp_pa11_lo(void) { disp_pa11_out(); DISP_GPIOA_BRR = 1u << 11; }
/* PA9: output / high / low */
NOINLINE
void disp_pa9_out(void) { mode_out(&DISP_GPIOA_MODER, 9); }
void disp_pa9_hi(void) { disp_pa9_out(); DISP_GPIOA_BSRR = 1u << 9; }
void disp_pa9_lo(void) { disp_pa9_out(); DISP_GPIOA_BRR = 1u << 9; }
/* PA8: output / high / low */
NOINLINE
void disp_pa8_out(void) { mode_out(&DISP_GPIOA_MODER, 8); }
void disp_pa8_hi(void) { disp_pa8_out(); DISP_GPIOA_BSRR = 1u << 8; }
void disp_pa8_lo(void) { disp_pa8_out(); DISP_GPIOA_BRR = 1u << 8; }

typedef void (*pinfn_t)(void);
static pinfn_t const pin_hi[DISP_NPIN] = {
    disp_pb8_hi, disp_pb6_hi, disp_pb5_hi, disp_pb4_hi, disp_pb3_hi,
    disp_pa15_hi, disp_pa11_hi, disp_pa9_hi, disp_pa8_hi,
};
static pinfn_t const pin_lo[DISP_NPIN] = {
    disp_pb8_lo, disp_pb6_lo, disp_pb5_lo, disp_pb4_lo, disp_pb3_lo,
    disp_pa15_lo, disp_pa11_lo, disp_pa9_lo, disp_pa8_lo,
};

/* Blank: all 9 display pins to analog (high-Z), output latches high. */
void disp_blank(void)
{
    DISP_GPIOB_MODER |= DISP_MODER_AN_B;
    DISP_GPIOA_MODER |= DISP_MODER_AN_A;
    DISP_GPIOA_BSRR = DISP_PINS_A;
    DISP_GPIOB_BSRR = DISP_PINS_B;
}

/* ======================================================================================
 * The scan. LED map: a row is one cathode pin c driven low; its "slot" s = 0..7 is the s-th of
 * the other 8 pins in the order PB8 PB6 PB5 PB4 PB3 PA15 PA11 PA9 PA8 (skipping c). Bit s of
 * a row mask drives that anode high. The stock code lights the anodes in increasing slot order.
 * ====================================================================================== */
static void anodes(uint32_t c, uint32_t row)
{
    for (uint32_t s = 0; row; s++, row >>= 1)
        if (row & 1)
            pin_hi[s + (s >= c)]();
}

/* Level 0..100 -> which of 5 bar LEDs: <=t0, <=25, <=50, <=75, more (t0 = 0, or 10 for 0x200000DA). */
static uint32_t level5(uint32_t v, uint32_t t0)
{
    if (v <= t0) return 0;
    if (v <= 25) return 1;
    if (v <= 50) return 2;
    if (v <= 75) return 3;
    return 4;
}

static const uint8_t row17a_part[3] = { 0x03, 0x0C, 0x70 };

/* Display refresh step (TIM1 callback every 2nd period, and once mid-transmit of the WS2812
 * chain): blank, then light row d_step (0..13) and advance. 14 steps = one frame. */
__attribute__((optimize("no-jump-tables")))
void disp_scan_step(void)
{
    uint32_t step, c, m, row = 0;
    uint32_t raw;

    disp_blank();
    if (d_lock > 1)
        return;
    step = d_step;
    raw = d_bars_raw == 1;
    switch (step) {
    case 0:
        if (!d_enable)
            return;                       /* parked: stays at step 0 */
        /* fall through */
    case 1:
    case 2:                               /* cathode PB8, 0x17a split over 3 steps (2+2+3 LEDs) */
        c = P_B8;
        row = d_17a & row17a_part[step];
        break;
    case 3:                               /* cathode PB6: bar 1 + 3-LED icon */
        c = P_B6;
        m = d_17b & 0x1F;
        if (m)
            row = raw ? m : 1u << level5(d_lvl_1, 0);
        if (d_17c)
            row |= 0xE0;
        break;
    case 4:                               /* cathode PB5, 0x182 bits 0-3 */
        c = P_B5;
        row = d_182 & 0x0F;
        break;
    case 5:                               /* cathode PB5, 0x182 bit 4 + 2-LED icon */
        c = P_B5;
        row = (d_182 & 0x10) | (d_184 ? 0x60 : 0);
        break;
    case 6:                               /* cathode PB3: bar 3 + bar 2 LEDs 0-1 */
        c = P_B3;
        m = d_183 & 0x1F;
        if (m)
            row = raw ? m : 1u << level5(d_lvl_3, 0);
        m = d_17e & 0x03;
        if (m && (raw || d_lvl_2 <= 25))
            row |= raw ? m << 5 : 0x20u << level5(d_lvl_2, 0);
        break;
    case 7:                               /* cathode PB4, 0x17d bits 0-2 */
        c = P_B4;
        row = d_17d & 0x07;
        break;
    case 8:                               /* cathode PB4, 0x17d bits 3-4 + 2-LED icon */
        c = P_B4;
        row = (d_17d & 0x18) | (d_17f ? 0x60 : 0);
        break;
    case 9:                               /* cathode PA15: bar 2 LEDs 2-4 + battery bar */
        c = P_A15;
        m = d_17e & 0x1C;
        if (m && (raw || d_lvl_2 > 25))
            row = raw ? m >> 2 : 1u << (level5(d_lvl_2, 0) - 2);
        m = d_178 & 0x1F;
        if (m)
            row |= raw ? m << 3 : 8u << level5(d_batt_pct, 10);
        break;
    case 10:                              /* cathode PA11, 0x177 */
        c = P_A11;
        row = d_177 & 0x1F;
        break;
    case 11:                              /* cathode PA11, 3-LED icon */
        c = P_A11;
        row = d_179 ? 0xE0 : 0;
        break;
    case 12:                              /* cathode PA9 / PA8: one-of-4 selector, then 4 LEDs */
    case 13: {
        uint32_t sel = step == 12 ? d_186 : d_181;
        uint32_t fix = step == 12 ? d_185 : d_180;
        uint32_t lv = step == 12 ? d_sel_b : d_sel_a;
        c = step == 12 ? P_A9 : P_A8;
        if (sel || fix) {
            pin_lo[c]();
            if (sel && lv < 4)
                anodes(c, 0x10u << lv);
            if (fix)
                anodes(c, 0x0F);
        }
        d_step = step == 13 ? 0 : step + 1;   /* end of frame */
        return;
    }
    default:
        return;                           /* out of range: stuck until display off resets it */
    }
    if (row) {
        pin_lo[c]();
        anodes(c, row);
    }
    d_step = step + 1;
}

/* ======================================================================================
 * Display state
 * ====================================================================================== */

/* Clear every LED group and blink request: 0x20000172..0x2000018B = 0, then blink half-period
 * 0x20000174 = 5. (Stock clears the same 25 bytes one by one in a scattered order.) */
void disp_clear_groups(void)
{
    volatile uint8_t *p = &d_blink_n;     /* volatile: keeps gcc from calling memset */
    do
        *p++ = 0;
    while (p <= &d_blink_low);
    d_blink_per = 5;
}

/* Lamp test: every LED group fully on (bars as raw masks only show this when d_bars_raw == 1;
 * in level mode each bar shows its single level LED). */
void disp_lamp_test(void)
{
    d_177 = 0x1F;
    d_178 = 0x1F;
    d_179 = 1;
    d_17a = 0x7F;
    d_17b = 0x1F;
    d_17c = 1;
    d_17d = 0x1F;
    d_17e = 0x1F;
    d_17f = 1;
    d_180 = 1;
    d_181 = 1;
    d_182 = 0x1F;
    d_183 = 0x1F;
    d_184 = 1;
    d_185 = 1;
    d_186 = 1;
    d_175 = 0;
}

/* Display off: clear the LED groups and the state machine, blank the pins. A lock value of 1
 * becomes 2 (from then on the scan only blanks). */
void disp_off(void)
{
    disp_clear_groups();
    d_enable = 0;
    d_step = 0;
    d_ticks = 0;
    d_timeout = 0;
    d_170 = 0;
    d_sweeps = 0;
    d_state = 0;
    d_18d = 0;
    disp_blank();
    d_0d2 = 0;
    d_14b = 0;
    if (d_lock == 1)
        d_lock = 2;
}

/* State 1, "show levels": lamp test pattern (bars in level mode), WS2812 bars show the two
 * selectors, for d_timeout = 100 slow ticks (callers may shorten it to 50). */
void disp_show_levels(void)
{
    disp_off();
    disp_lamp_test();
    leds_fx_stop();
    leds_show_levels(d_sel_a, d_sel_b);
    d_state = 1;
    d_timeout = 100;
    d_enable = 1;
}

/* State 5, power-on animation: WS2812 colour sweep, all icons on, the four bars empty and in
 * raw-mask mode (disp_slow_tick runs a light across them), 100 slow ticks. */
void disp_boot_anim_start(void)
{
    leds_sweep_start();
    disp_off();
    disp_lamp_test();
    d_178 = 0;
    d_17b = 0;
    d_17e = 0;
    d_183 = 0;
    d_state = 5;
    d_bars_raw = 1;
    d_timeout = 100;
    d_enable = 1;
}

/* State 3, status for `timeout` ticks of disp_status_tick: everything on (bars in level mode); if a
 * bar level is 0 or the battery byte is <= 10, also start the "low" blink (40 toggles). */
void disp_show_status(uint32_t timeout)
{
    disp_off();
    disp_lamp_test();
    if (!d_lvl_1 || !d_lvl_2 || !d_lvl_3 || d_batt_pct <= 10) {
        d_blink_low = 1;
        d_blink_n = 40;
    }
    d_state = 3;
    d_timeout = (uint8_t)timeout;
    d_enable = 1;
}

/* Shift a one-LED runner along a 5-LED bar: x = x << 1 (8-bit), 0 -> 1. */
static uint32_t runner(uint8_t *p)
{
    uint32_t v = (uint8_t)(*p << 1);
    if (!v)
        v = 1;
    *p = v;
    return v;
}

/* Slow display tick (every 10 main-loop ticks): runs states 1 and 5, then may start the
 * battery-row blink (state 0, flag 0x200000E2 == 1, nothing else on the display). */
void disp_slow_tick(void)
{
    if (d_state == 1) {
        if (++d_ticks >= d_timeout) {
            disp_off();
            leds_fx_stop();
        }
    } else if (d_state == 5) {
        d_ticks++;
        if (d_sweeps < 3) {
            if (d_178 < 16) {             /* battery bar runner, copied to bars 2 and 3 */
                uint32_t v = runner(&d_178);
                d_17e = v;
                d_183 = v;
            }
            if (runner(&d_17b) > 16) {    /* bar 1 runner ran off the end: one sweep done */
                uint32_t v = ++d_sweeps < 3 ? 0 : 0x10;
                d_178 = v;
                d_17b = v;
                d_17e = v;
                d_183 = v;
            }
        }
        if ((int)d_timeout - 0x46 == (int)d_ticks) {   /* 70 ticks before the end: show levels */
            d_bars_raw = 0;
            if (d_batt_pct == 0xBC) {
                hid_batt_update();
                hid_batt_update2();
            }
            d_178 = 0x1F;
            d_17b = 0x1F;
            d_17e = 0x1F;
            d_183 = 0x1F;
        }
        if (d_ticks >= d_timeout) {
            leds_fx_stop();
            disp_off();
        }
    }
    if (d_state || d_0d2 || d_led_mode == 6 || d_blink_fault || d_blink_all || d_blink_sel ||
        d_0e2 != 1)
        return;
    if (d_0e3 && !d_0e4) {
        disp_off();
        leds_fx_stop();
        return;
    }
    if (d_0e4)
        d_0e4--;
    /* (stock re-tests d_state != 0 here and would call disp_off: dead, it is 0) */
    leds_fx_stop();
    d_177 = 0x1F;
    d_blink_batt = 1;
    d_blink_n = 20;
    d_blink_per = 10;
    d_175 = 0;
    d_enable = 1;
}

/* State-3 tick (every 5 main-loop ticks): count up and switch the display off at d_timeout. */
void disp_status_tick(void)
{
    if (d_state == 3 && ++d_ticks >= d_timeout) {
        leds_fx_stop();
        disp_off();
    }
}

/* Power-on sequence tick (main loop, while 0x2000013C == 0): at main tick 6 start the boot
 * animation; at tick 720 mark the sequence done and switch everything off. */
void disp_poweron_tick(void)
{
    uint32_t t = (uint16_t)(d_boot_ticks + 1);
    d_boot_ticks = t;
    if (t == 6)
        disp_boot_anim_start();
    if (d_boot_ticks >= 720) {
        d_boot_done = 1;
        leds_fx_stop();
        disp_off();
    }
}
