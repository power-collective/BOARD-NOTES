/* leds.c -- the addressable RGB LED chain on PA7 (8 LEDs, WS2812-type single-wire protocol).
 *
 * REPLACES: leds_all_off leds_show_levels leds_sweep_start leds_pb0_set leds_pb0_clear leds_fill leds_tx_frame ws_tx_bit0 ws_tx_bit1 delay_loop leds_sweep_tick leds_fx_stop leds_fx_reset ws_tx_bit ws_tx_byte */
/*
 * Data model: led_buf (0x2000014C) holds one colour code 0..7 per LED. leds_tx_frame turns every code
 * into 3 wire bytes (24 bits per LED): code bit k selects byte k, "on" = the dimmed pattern 0x1B
 * (0x0B for the third byte of code 7, and the first byte of code 7 is off). See tools/notes_leds.md.
 *
 * Timing: ws_tx_bit0 / ws_tx_bit1 send one wire bit each, and the NOP count is the encoding.
 * They and the delay delay_loop are naked functions whose body is the stock instruction
 * sequence, so their cycle counts are exactly stock. ws_tx_byte keeps the stock back-to-back
 * calls for its constant bytes (the bit-to-bit low time includes the bl/bx of the caller).
 */
#include "leds.h"

#define IRQ_OFF() __asm volatile("cpsid i" ::: "memory")
#define IRQ_ON()  __asm volatile("cpsie i" ::: "memory")

/* ------------------------------------------------------------------ wire-bit primitives */

/* Send a 0 bit on PA7: high for 7 cycles (292 ns at 24 MHz), then low; 6 NOPs of low tail.
 * Exact stock instruction sequence (the NOP count is the protocol), clobbers r0, r1. */
__attribute__((naked)) void ws_tx_bit0(void)
{
    __asm volatile(
        ".syntax unified\n\t"
        "movs r0, #0x80\n\t" "movs r1, #5\n\t" "lsls r1, r1, #28\n\t" "str r0, [r1, #0x18]\n\t"
        ".rept 3\n\t" ".inst.n 0xbf00\n\t" ".endr\n\t"
        "movs r0, #0x80\n\t" "movs r1, #5\n\t" "lsls r1, r1, #28\n\t" "str r0, [r1, #0x28]\n\t"
        ".rept 6\n\t" ".inst.n 0xbf00\n\t" ".endr\n\t"
        "bx lr\n\t"
        ".syntax divided\n\t");
}

/* Send a 1 bit on PA7: high for 16 cycles (667 ns at 24 MHz), then low; 2 NOPs of low tail.
 * Exact stock instruction sequence, clobbers r0, r1. */
__attribute__((naked)) void ws_tx_bit1(void)
{
    __asm volatile(
        ".syntax unified\n\t"
        "movs r0, #0x80\n\t" "movs r1, #5\n\t" "lsls r1, r1, #28\n\t" "str r0, [r1, #0x18]\n\t"
        ".rept 12\n\t" ".inst.n 0xbf00\n\t" ".endr\n\t"
        "movs r0, #0x80\n\t" "movs r1, #5\n\t" "lsls r1, r1, #28\n\t" "str r0, [r1, #0x28]\n\t"
        ".rept 2\n\t" ".inst.n 0xbf00\n\t" ".endr\n\t"
        "bx lr\n\t"
        ".syntax divided\n\t");
}

/* Busy-wait: n iterations of 7 cycles (+9). Called with n = 5 between wire bytes (44 cycles).
 * Exact stock instruction sequence; returns with r0 = 0xFFFF, clobbers r1, r2. */
__attribute__((naked)) void delay_loop(uint32_t n)
{
    __asm volatile(
        ".syntax unified\n"
        "b 2f\n"
        "1:\n\t" ".inst.n 0xbf00\n"
        "2:\n\t" "mov r1, r0\n\t" "subs r2, r0, #1\n\t" "uxth r0, r2\n\t" "cmp r1, #0\n\t" "bne 1b\n\t"
        "bx lr\n\t"
        ".syntax divided\n\t");
}

/* Send one wire bit: bit != 0 -> 1 bit, else 0 bit. */
void ws_tx_bit(uint32_t bit)
{
    if (bit)
        ws_tx_bit1();
    else
        ws_tx_bit0();
}

#define W0 ws_tx_bit0()
#define W1 ws_tx_bit1()

/* Send one "byte" as 8 wire bits. The constants are hand-unrolled patterns (wire order shown,
 * which a WS2812 reads MSB first): 0x00 -> 00000000, 0xFF -> 00011011 (= 0x1B, the dimmed "on"
 * level), 0xD0 -> 00001011 (0x0B), 0xC0 -> 00000011, 0x48 -> 00010010. Anything else goes out
 * bit 0 first. leds_tx_frame only ever passes 0x00, 0xFF and 0xD0. The constant paths are straight
 * runs of calls, as in stock, so the low time between bits is the stock one. */
__attribute__((optimize("no-crossjumping")))
void ws_tx_byte(uint32_t v)
{
    if (v == 0) {
        W0; W0; W0; W0; W0; W0; W0; W0;
    } else if (v == 0xFF) {
        W0; W0; W0; W1; W1; W0; W1; W1;
    } else if (v == 0xD0) {
        W0; W0; W0; W0; W1; W0; W1; W1;
    } else if (v == 0xC0) {
        W0; W0; W0; W0; W0; W0; W1; W1;
    } else if (v == 0x48) {
        W0; W0; W0; W1; W0; W0; W1; W0;
    } else {
        /* never reached by this firmware; a loop instead of stock's unrolled calls */
        for (uint32_t k = 0; k < 8; k++)
            ws_tx_bit((v >> k) & 1);
    }
}

/* ------------------------------------------------------------------ frame */

/* Transmit the whole chain: for each of the 8 LEDs, 3 wire bytes chosen by bits 0..2 of its
 * colour code (bit set -> 0xFF pattern; code 7 -> byte0 0x00, byte2 0xD0), each byte followed by
 * delay(5). After LED 4 the display refresh step runs (callers have IRQs disabled). */
void leds_tx_frame(void)
{
    for (uint32_t led = 0; led < LED_N; led++) {
        for (uint32_t k = 0; k < 3; k++) {
            uint32_t v = 0;
            if ((led_buf[led] >> k) & 1) {
                v = 0xFF;
                if (led_buf[led] == 7) {
                    if (k == 2)
                        v = 0xD0;
                    else if (k == 0)
                        v = 0;
                }
            }
            ws_tx_byte(v);
            delay_loop(5);
        }
        if (led == 4)
            disp_scan_step();
    }
}

/* Fill led_buf[from..to] with val (index wraps as a byte after the first step). */
void leds_fill(int from, int to, uint32_t val)
{
    int i = from;
    while (i <= to) {
        led_buf[i] = (uint8_t)val;
        i = (uint8_t)(i + 1);
    }
}

/* PB0 high (BSRR). Called when an LED effect stops, and from the hidden region. */
void leds_pb0_set(void)
{
    LED_GPIOB_BSRR = LED_PB0;
}

/* PB0 low (BRR) before an LED update, unless ram 0x20000135 > 1. */
void leds_pb0_clear(void)
{
    if (led_ram_135 <= 1)
        LED_GPIOB_BRR = LED_PB0;
}

/* Reset the LED effect state (after a frame was sent by a bar display / all-off). */
void leds_fx_reset(void)
{
    hid_leds_reset_hook();
    led_ram_147 = 0;
    led_ram_145 = 0;
    led_fx_tick = 0;
    led_ram_142 = 0;
    led_fx_pos = 0;
    led_fx_last = 0;
    led_fx_phase = 0;
}

/* All LEDs off: PB0 low, codes = 0, send a frame with IRQs off, reset the effect state. */
void leds_all_off(void)
{
    leds_pb0_clear();
    leds_fill(0, 7, 0);
    led_fx_last = 0;
    IRQ_OFF();
    leds_tx_frame();
    IRQ_ON();
    leds_fx_reset();
}

/* Show two bar levels in the bar colour (palette[5], 0x2000015C): level a (0..3) lights LEDs
 * 4..4+a, level b lights LEDs 0..b; a level > 3 leaves its half dark. Sends the frame. */
void leds_show_levels(uint32_t a, uint32_t b)
{
    leds_pb0_clear();
    leds_fill(0, 7, 0);
    led_fx_last = 0;
    if (a <= 3)
        for (uint32_t i = 0; i <= a; i++)
            led_buf[4 + i] = LED_COLOUR_BAR;
    if (b <= 3)
        for (uint32_t i = 0; i <= b; i++)
            led_buf[i] = LED_COLOUR_BAR;
    IRQ_OFF();
    leds_tx_frame();
    IRQ_ON();
    leds_fx_reset();
}

/* Start the colour-sweep effect: all off, mode 6, 10 slow ticks per step. */
void leds_sweep_start(void)
{
    leds_all_off();
    led_mode = 6;
    led_fx_period = 10;
}

/* Stop the LED effect: reset its state, mode 0, display hook, clear 0x200000D2 / 0x2000014B,
 * step period back to 10, PB0 high. */
void leds_fx_stop(void)
{
    leds_fx_reset();
    led_mode = 0;
    empty_handler_3d00();
    led_ram_0d2 = 0;
    led_ram_14b = 0;
    led_fx_period = 10;
    leds_pb0_set();
}

/* Colour-sweep effect, one call per main-loop slow tick (only while led_mode == 6).
 * Every led_fx_period ticks: pos 0..3 paints LED pos and pos+4 in palette[phase] (the frame is
 * cleared first at phase 0 pos 0), pos 4 just re-sends; then next phase. After phase 6 the tick
 * counter is parked at 11; when it reaches 22 the effect ends (or restarts if 0x2000016D == 2). */
void leds_sweep_tick(void)
{
    if (led_mode != 6)
        return;
    uint8_t t = led_fx_tick + 1;
    led_fx_tick = t;
    if (t == led_fx_period) {
        led_fx_tick = 0;
        if (led_fx_phase == 0 && led_fx_pos == 0)
            leds_fill(0, 7, 0);
        uint32_t pos = led_fx_pos;
        if (pos <= 3) {
            uint8_t c = led_palette[led_fx_phase];
            led_buf[pos] = c;
            led_buf[pos + 4] = c;
        }
        if (led_fx_phase == 6)
            led_fx_last = 1;
        IRQ_OFF();
        leds_tx_frame();
        IRQ_ON();
        if (++led_fx_pos > 4) {
            led_fx_phase++;
            led_fx_last = 0;
            led_fx_pos = 0;
            if (led_fx_phase > 6) {
                led_fx_phase = 0;
                led_fx_tick = 11;
            }
        }
    }
    if (led_fx_tick < 22)
        return;
    if (led_ram_18d == 1) {
        leds_fx_stop();
        leds_show_levels(led_level_a, led_level_b);
        disp_show_status(200);
    } else if (led_ram_16d == 2) {
        led_fx_tick = 0;
    } else if (led_ram_16d == 5 || led_ram_13c == 0) {
        leds_fx_stop();
        leds_show_levels(led_level_a, led_level_b);
    } else {
        leds_fx_stop();
    }
}
