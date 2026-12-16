/*
 * led.h -- RGB status LED: colour indices and pattern modes (see src/led.c).
 *
 * Hardware: common-anode RGB LED on TIM3 PWM at 1 kHz, a pin low lights its channel.
 *   logical channel 1 = PA6 = TIM3_CH3 (AF1)   probably red   (low battery, every fault blink)
 *   logical channel 2 = PA5 = TIM3_CH2 (AF13)  probably green (battery >= 60 %)
 *   logical channel 3 = PA4 = TIM3_CH1 (AF13)  probably blue  (battery 30..59 %)
 * The physical colours are inferred from usage and are NOT verified on hardware.
 */
#pragma once
#include <stdint.h>

/* ---- colour index -----------------------------------------------------------------------
 * The colour argument of led_show()/led_solid() is a small enumeration, NOT a bit mask:
 * values 1..3 are single channels and 4..7 are the pair and triple mixes. Anything else
 * (0, >= 8) leaves every channel dark. */
enum led_colour {
    LED_COLOUR_OFF     = 0,
    LED_COLOUR_RED     = 1,   /* ch1 (PA6)               */
    LED_COLOUR_GREEN   = 2,   /* ch2 (PA5)               */
    LED_COLOUR_BLUE    = 3,   /* ch3 (PA4)               */
    LED_COLOUR_YELLOW  = 4,   /* ch1 + ch2               */
    LED_COLOUR_CYAN    = 5,   /* ch2 + ch3               */
    LED_COLOUR_MAGENTA = 6,   /* ch1 + ch3               */
    LED_COLOUR_WHITE   = 7,   /* ch1 + ch2 + ch3         */
};

/* ---- pattern mode (g_led_mode, 0x200000F2) ----------------------------------------------
 * led_tick() runs at 25 Hz (one tick = 40 ms) and renders the pattern for the current mode.
 *
 * Modes 0..3 are "background" modes: untimed, and any led_set_mode() call replaces them.
 * Modes >= 4 are "timed" modes: led_tick() counts g_led_timer up to g_led_duration
 * (= duration_ms / 40) and then falls back to CHARGING (if PF1 is low = charger present)
 * or OFF, clearing the dock status byte g_status as it does so. While a timed mode runs,
 * led_set_mode() ignores every request (only comms_tick's dock-inhibit path, which writes
 * g_led_mode = 0 directly, can cut it short). Entering a timed mode also aborts any draw
 * (g_fire_state = 0) and every tick of modes 4..7 resets g_sleep_counter so the pod stays
 * awake until the blink has finished.
 *
 * "battery colour": red if battery < 30 %, blue if < 60 %, else green (g_batt_pct).
 *
 *  mode  pattern                            set by (stock firmware)
 *  0     all off                            led_tick timeout when not charging; dock inhibit
 *  1     breathe, battery colour            charge_poll (charger attached),
 *                                           post_draw_led (charging and battery < 100 %)
 *  2     breathe, battery colour            fire_state_machine (while heating)
 *  3     solid, battery colour              app_main (boot), charge_poll (charger removed),
 *                                           post_draw_led (not charging, or battery full)
 *  4..7  1 Hz red blink, timed              4: draw cut off at 10 s (2 s)
 *                                           5: open / no coil at pre-fire check (3 s)
 *                                           6: battery too low / sagging (5 s)
 *                                           7: coil short (8 s)
 *  >= 8  timed, but led_tick leaves TIM3    never used by the stock firmware: free for a
 *        untouched                          modified build that drives the LED itself
 */
enum led_mode {
    LED_MODE_OFF          = 0,
    LED_MODE_CHARGING     = 1,
    LED_MODE_DRAWING      = 2,
    LED_MODE_BATTERY      = 3,
    LED_MODE_FAULT_TIMEOUT = 4,
    LED_MODE_FAULT_OPEN   = 5,
    LED_MODE_FAULT_LOWBAT = 6,
    LED_MODE_FAULT_SHORT  = 7,
    LED_MODE_CUSTOM       = 8,   /* first mode with no stock pattern */

    LED_MODE_FIRST_TIMED  = 4,   /* modes >= this time out and lock led_set_mode() */
};

#define LED_TICK_MS        40    /* led_tick() is called from the 25 Hz event */
