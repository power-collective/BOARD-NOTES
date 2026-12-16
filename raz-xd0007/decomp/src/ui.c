/* REPLACES: ui_screen_plugin ui_plugin_logo_step ui_draw_battery_icon ui_plugin_start ui_draw_home ui_home_juice ui_dispatch ui_screen_abort_dup ui_screen_abort_noheat ui_screen_abort ui_screen_version ui_screen_afterpuff ui_screen_puff_timeout ui_enter_screen ui_home_battery ui_screen_home lcd_power_state_reset ui_screen_timer_tick lcd_is_ready batt_update_empty_flag ui_check_version_request filter_trimmed_mean_u16 filter_trimmed_mean_u32 adc_filtered_sample ui_anim_pace_reset ui_anim_frame_reset ui_anim_pace_tick ui_logo_pace_tick */
/*
 * ui.c -- screens and animations on top of the LCD / image blitter.
 *
 * Screen = g_ui_screen (0..10), handler table ui_screen_table, dispatched by ui_dispatch from the main loop
 * once per "UI tick" (g_flags7f bit7, set by the TIM6 ISR on every 2nd TIM6 interrupt, ~0.5 ms if
 * TIM6 runs from the 48 MHz PCLK1: ARR 12100, PSC 0).
 * Entering a screen = set g_ui_screen, then ui_enter_screen (g_screen_ticks = 0, g_flags7f bit6 = "first pass").
 * g_screen_ticks = ticks since the screen was entered (TIM6 ISR, ui_screen_timer_tick); a handler does its one-time
 * drawing when g_screen_ticks >= 1 or 2 and bit6 is still set, and leaves after its own timeout.
 *
 * All images come from the external SPI NOR through lcd_draw_xflash(x, y, w, h, flash_offset)
 * (raw big-endian RGB565, w*h*2 bytes), on an 80x160 portrait screen, origin top-left.
 *
 * RAM used here (see tools/proposed_ui.txt):
 *   g_batt_level battery icon index 0..10      g_juice_icon_shown juice icon index last drawn   g_usage_cs usage counter
 *   g_usage_saved usage counter last saved      g_idle_ticks idle/sleep timer (5.5 ms)     g_puff_ticks puff timer
 *   g_lcd_power_state LCD power-up state (13=ready) g_ui_logo_frame logo-wipe frame              g_ui_logo_pace logo-wipe pacing
 *   g_vape_frame vape-animation frame          g_vape_pace vape-animation pacing        g_chg_anim_frame charge-anim frame
 */
#include "n32g031.h"
#include "fw_ram.h"
#include "ui.h"

/* ---- other modules (extern, by stock label) ---- */
void lcd_draw_xflash(int x, int y, int w, int h, uint32_t flash_addr);   /* lcd: blit image from SPI NOR */
void lcd_fill_rect(int x, int y, int w, int h, uint16_t color);        /* lcd: fill rectangle */
void lcd_draw_version_bitmap(void);                 /* lcd: draw firmware-version bitmap (MCU flash) */
void ui_puff_anim_step(void);                 /* vape animation: next 80x160 frame when g_vape_pace > 4 */
void lcd_power_on_step(void);                 /* LCD power-up state machine step (g_lcd_power_state) */
void backlight_off(void);                 /* backlight off (TIM3 CH1 = 0) */
void backlight_wake(void);                 /* backlight on (ramp to 100) unless g_flags81 bit6 */
uint8_t juice_level_index(void);              /* juice level 0..6 from usage counter g_usage_cs */
void flash_save_usage(void);                 /* spiflash: save usage counter record at 0xF8000 */
void chg_anim_step(void);                 /* charge animation: next battery frame (g_chg_anim_frame) */
void led_breathe_start(void);                 /* charger state machine poke */
void led_solid_on(void);                 /* charger state machine poke */
void heater_off(void);                 /* heater off (TIM8 CH1 = 0) */
void chg_measure_soon(void);                 /* reload a timer while the charger is connected (PB2 low) */

extern unsigned long long __aeabi_uidivmod(unsigned n, unsigned d);  /* stock microlib divide */

extern const ui_sprite_t ui_batt_icons[];   /* 11 battery icons 72x72, flash 0x6400 + n*0x2880 */
extern const ui_sprite_t ui_juice_icons[];   /*  7 juice icons 72x72, flash 0x22180 + n*0x2880 */
extern const ui_sprite_t ui_backgrounds[];   /* full-screen backgrounds 80x160 ([0] = 0x0 home) */
extern void (*const ui_screen_table[11])(void);   /* screen handlers */

void ui_plugin_logo_step(void);
void ui_draw_battery_icon(uint32_t idx);
void ui_plugin_start(void);
void ui_draw_home(void);
void ui_home_juice(void);
void ui_home_battery(void);
void ui_enter_screen(void);
void ui_anim_frame_reset(void);
uint16_t filter_trimmed_mean_u16(uint16_t *a, int n);

/* gcc -Os would fold identical screen handlers (ui_screen_abort_dup == ui_screen_abort) into a call wrapper */
#define NO_ICF __attribute__((no_icf))
void ui_screen_abort(void) NO_ICF;
void ui_screen_abort_noheat(void) NO_ICF;
void ui_screen_abort_dup(void) NO_ICF;

#define PB2_HIGH()  (GPIOB->PID & 4)    /* PB2 low = charger connected */

/* 08006808 ui_enter_screen: restart the screen timer (g_screen_ticks = 0) and flag the first pass
 * (g_flags7f bit6). Callers set g_ui_screen just before. */
void ui_enter_screen(void)
{
    g_screen_ticks = 0;
    g_flags7f = (g_flags7f & ~0x40) + 0x40;
}

/* 08006d98 ui_tick_screen_timer: g_screen_ticks++ (TIM6 ISR, every UI tick) */
void ui_screen_timer_tick(void)
{
    g_screen_ticks = g_screen_ticks + 1;
}

/* 08006d84 lcd_power_state_reset: g_lcd_power_ms (state timer) = 0, g_lcd_power_state (LCD power-up state) = 0,
 * so the next wake screen runs the full reset / SLPOUT / init sequence again (before sleep). */
void lcd_power_state_reset(void)
{
    g_lcd_power_ms = 0;
    g_lcd_power_state = 0;
}

/* 08002ac4 lcd_is_ready: 1 when the LCD power-up state machine reached state 13 (panel on) */
int lcd_is_ready(void)
{
    return g_lcd_power_state == 0xd ? 1 : 0;
}

/* 08002ad8 batt_update_empty_flag: g_flags7f bit3 = (battery icon index == 0) */
void batt_update_empty_flag(void)
{
    if (g_batt_level < 1)
        g_flags7f = (g_flags7f & ~8) + 8;
    else
        g_flags7f &= ~8;
}

/* 080016fc ui_anim_pace_reset: g_vape_pace = 0 (vape animation pacing counter) */
void ui_anim_pace_reset(void)
{
    g_vape_pace = 0;
}

/* 08001708 ui_anim_frame_reset: g_vape_frame = 0 (vape animation restarts at frame 0) */
void ui_anim_frame_reset(void)
{
    g_vape_frame = 0;
}

/* 08002b48 ui_anim_pace_tick: g_vape_pace++ (TIM6 ISR, every 11th UI tick, ~5.5 ms) */
void ui_anim_pace_tick(void)
{
    g_vape_pace = g_vape_pace + 1;
}

/* 08002b58 ui_logo_pace_tick: g_ui_logo_pace++ (TIM6 ISR, every UI tick) */
void ui_logo_pace_tick(void)
{
    g_ui_logo_pace = g_ui_logo_pace + 1;
}

/* 08005934 filter_trimmed_mean_u16: bubble-sort a[0..n-1] ascending in place, return the mean of
 * a[1..n-2] (drops min and max), sum / (n-2) by the stock unsigned divide. u8 loop counters. */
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

/* 08005b80 filter_trimmed_mean_u32: same as filter_trimmed_mean_u16 for u32 samples */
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
    return (uint32_t)__aeabi_uidivmod(sum, n - 2);
}

/* 08002aac adc_filtered_sample: trimmed mean of the 8 samples ring g_batt_ring[8] (batt_ring_push) */
uint16_t adc_filtered_sample(void)
{
    return filter_trimmed_mean_u16((uint16_t *)0x20000172, 8);
}

/* 080020ec ui_draw_battery_icon: battery icon frame idx (0..10) from ui_batt_icons at (4,6), 72x72 */
void ui_draw_battery_icon(uint32_t idx)
{
    lcd_draw_xflash(UI_BATT_X, UI_BATT_Y, UI_ICON, UI_ICON, ui_batt_icons[idx].addr);
}

/* 08002bc4 ui_draw_home: backlight off, home background (flash 0x0), battery icon g_batt_level,
 * juice icon juice_level_index() at (4,82), backlight on; g_flags81 bit1 = home screen drawn. */
void ui_draw_home(void)
{
    uint8_t lvl;
    g_flags81 = (g_flags81 & ~2) + 2;
    backlight_off();
    lcd_draw_xflash(0, 0, UI_W, UI_H, ui_backgrounds[0].addr);
    ui_draw_battery_icon(g_batt_level);
    lvl = juice_level_index();
    lcd_draw_xflash(UI_JUICE_X, UI_JUICE_Y, UI_ICON, UI_ICON, ui_juice_icons[lvl].addr);
    backlight_wake();
}

/* 0800210c ui_plugin_start: plug-in background (0x97D00) full screen, logo wipe frame 0 at
 * (23,14) 35x87, wipe-done flag (g_flags81 bit4) cleared. */
void ui_plugin_start(void)
{
    lcd_draw_xflash(0, 0, UI_W, UI_H, UI_IMG_PLUGIN_BG);
    g_ui_logo_frame = 0;
    g_flags81 &= ~0x10;
    lcd_draw_xflash(UI_LOGO_X, UI_LOGO_Y, UI_LOGO_W, UI_LOGO_H, g_ui_logo_frame * UI_IMG_LOGO_SIZE + UI_IMG_LOGO0);
}

/* 08001674 ui_plugin_logo_step: every 36 UI ticks (g_ui_logo_pace) draw the next logo-wipe frame
 * (g_ui_logo_frame 0..28); after frame 28 set g_flags81 bit4 (wipe finished). */
void ui_plugin_logo_step(void)
{
    if (g_ui_logo_pace > 0x23) {
        g_ui_logo_pace = 0;
        if (g_ui_logo_frame > 0x1c) {
            g_ui_logo_frame = 0;
            g_flags81 = (g_flags81 & ~0x10) + 0x10;
        } else {
            lcd_draw_xflash(UI_LOGO_X, UI_LOGO_Y, UI_LOGO_W, UI_LOGO_H, g_ui_logo_frame * UI_IMG_LOGO_SIZE + UI_IMG_LOGO0);
            g_ui_logo_frame = g_ui_logo_frame + 1;
        }
    }
}

/* 080015f4 ui_screen_plugin (screen 4, charger plugged in): first pass (tick >= 2) draws the
 * background + logo frame 0 and turns the backlight on; then steps the wipe; after 3000 ticks
 * (~1.5 s) back to home (redrawn). */
void ui_screen_plugin(void)
{
    if (g_screen_ticks >= 2 && (g_flags7f & 0x40)) {
        g_flags7f &= ~0x40;
        ui_plugin_start();
        backlight_wake();
        g_idle_ticks = 0;
    } else if (g_screen_ticks > 3000) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        ui_draw_home();
    } else if (g_screen_ticks > 0x23 && !(g_flags81 & 0x10)) {
        ui_plugin_logo_step();
    }
}

/* 08005e48 ui_screen_abort (screen 5, set by the ADC ISR protection): steps the LCD power-up;
 * first pass: heater off, chg_measure_soon, idle timer 0; after 10 ticks with the LCD ready, home
 * (drawn only if not already on screen). */
void ui_screen_abort(void)
{
    lcd_power_on_step();
    if (g_screen_ticks >= 2 && (g_flags7f & 0x40)) {
        g_flags7f &= ~0x40;
        heater_off();
        chg_measure_soon();
        g_idle_ticks = 0;
    } else if (g_screen_ticks > 10 && g_lcd_power_state == 0xd) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        if (!(g_flags81 & 2))
            ui_draw_home();
    }
}

/* 08005dd0 ui_screen_6 (unused screen 6): like screen 5 without the heater-off */
void ui_screen_abort_noheat(void)
{
    lcd_power_on_step();
    if (g_screen_ticks >= 2 && (g_flags7f & 0x40)) {
        g_flags7f &= ~0x40;
        g_idle_ticks = 0;
        chg_measure_soon();
    } else if (g_screen_ticks > 10 && g_lcd_power_state == 0xd) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        if (!(g_flags81 & 2))
            ui_draw_home();
    }
}

/* 08005b04 ui_screen_7 (unused screen 7): identical code to screen 5 */
void ui_screen_abort_dup(void)
{
    lcd_power_on_step();
    if (g_screen_ticks >= 2 && (g_flags7f & 0x40)) {
        g_flags7f &= ~0x40;
        heater_off();
        chg_measure_soon();
        g_idle_ticks = 0;
    } else if (g_screen_ticks > 10 && g_lcd_power_state == 0xd) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        if (!(g_flags81 & 2))
            ui_draw_home();
    }
}

/* 08006798 ui_screen_puff_timeout (screen 8, set by the TIM6 ISR when a puff exceeds the max
 * time): first pass heater off, home redrawn if needed; after 10 ticks screen 0. */
void ui_screen_puff_timeout(void)
{
    if (g_screen_ticks >= 2 && (g_flags7f & 0x40)) {
        g_flags7f &= ~0x40;
        heater_off();
        chg_measure_soon();
        if (!(g_flags81 & 2))
            ui_draw_home();
        g_idle_ticks = 0;
    } else if (g_screen_ticks > 10) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        g_screen_ticks = 0;
    }
}

/* 08005fcc ui_screen_version (screen 9): first pass clears the screen to black and shows the
 * firmware-version bitmap; after 2000 ticks (~1 s) home + backlight. */
void ui_screen_version(void)
{
    if (g_screen_ticks >= 1 && (g_flags7f & 0x40)) {
        g_flags7f &= ~0x40;
        lcd_fill_rect(0, 0, UI_W, UI_H, 0);
        lcd_draw_version_bitmap();
    } else if (g_screen_ticks > 2000) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        g_screen_ticks = 0;
        ui_draw_home();
        backlight_wake();
    }
}

#if defined(VARIANT_G1)
#define AFTERPUFF_TICKS  3500   /* ~1.76 s */
#define AFTERPUFF_HALF   1750
#else
#define AFTERPUFF_TICKS  2500   /* ~1.26 s */
#define AFTERPUFF_HALF   1250
#endif

/* 080060a8 ui_screen_afterpuff (screen 10, entered by the fire screen when the puff ends): keeps
 * the 16-frame vaping animation running (ui_puff_anim_step) for 2500 ticks (g1: 3500), then puff timer
 * g_puff_ticks = 0 and home. g1 also clears the idle timer on every pass. The compare with the half
 * time is dead (both branches identical) but its read of g_screen_ticks is kept. */
void ui_screen_afterpuff(void)
{
    if (g_screen_ticks >= 1 && (g_flags7f & 0x40)) {
        g_flags7f &= ~0x40;
        ui_anim_frame_reset();
    } else if (g_screen_ticks > AFTERPUFF_TICKS) {
        g_idle_ticks = 0;
        g_ui_screen = 0;
        g_puff_ticks = 0;
        ui_draw_home();
    } else {
        (void)g_screen_ticks;          /* stock: if (g_screen_ticks >= AFTERPUFF_HALF) ... else ... (same code) */
        ui_puff_anim_step();
#if defined(VARIANT_G1)
        g_idle_ticks = 0;
#endif
    }
}

/* 0800661c ui_home_battery: battery part of the home screen.
 *  - every 350 passes: charger connected (PB2 low) -> charge animation: first time start at the
 *    current battery frame, then chg_anim_step advances g_chg_anim_frame; charger absent -> reset the anim.
 *  - charger absent: battery frame g_batt_level redrawn every pass; at frame <= 1 instead blink frames
 *    1/0, toggling every 501 passes (g_flags82 bit1).
 *  - charger present: backlight on (unless charged, g_flags81 bit5), and once per plug-in go to the
 *    plug-in screen 4 (latch g_flags80 bit7). Charger absent for > 20 passes: unlatch, clear the
 *    charged flag, notify the charger logic. */
void ui_home_battery(void)
{
    uint16_t t = g_ui_charge_anim_div + 1;
    g_ui_charge_anim_div = t;
    if (t >= 350) {
        g_ui_charge_anim_div = 0;
        if (!PB2_HIGH()) {
            if (g_ui_charge_anim_on == 0) {
                g_ui_charge_anim_on = 1;
                g_chg_anim_frame = g_batt_level;
                ui_draw_battery_icon(g_chg_anim_frame);
            } else {
                chg_anim_step();
                ui_draw_battery_icon(g_chg_anim_frame);
            }
        } else {
            g_ui_charge_anim_on = 0;
        }
    }
    if (PB2_HIGH()) {
        if (g_batt_level <= 1) {
            uint16_t u = g_ui_lowbatt_blink_div + 1;
            g_ui_lowbatt_blink_div = u;
            if (u > 500) {
                g_ui_lowbatt_blink_div = 0;
                if (!(g_flags82 & 2)) {
                    g_flags82 = (g_flags82 & ~2) + 2;
                    ui_draw_battery_icon(1);
                } else {
                    g_flags82 &= ~2;
                    ui_draw_battery_icon(0);
                }
            }
        } else {
            ui_draw_battery_icon(g_batt_level);
        }
    }
    if (!PB2_HIGH()) {
        g_ui_unplug_debounce = 0;
        if (!(g_flags81 & 0x20)) {
            backlight_wake();
            led_breathe_start();
        }
        if (!(g_flags80 & 0x80)) {
            g_flags80 = (g_flags80 & ~0x80) + 0x80;
            g_ui_screen = 4;
            ui_enter_screen();
        }
    } else {
        if (g_ui_unplug_debounce < 200)
            g_ui_unplug_debounce = g_ui_unplug_debounce + 1;
        if (g_ui_unplug_debounce > 0x14) {
            g_ui_charge_anim_on = 0;
            g_flags80 &= ~0x80;
            g_flags81 &= ~0x20;
            led_solid_on();
        }
    }
}

/* 080039c4 ui_home_juice: juice part of the home screen, once per UI tick (g_flags80 bit2).
 * Level drop -> save the usage record to flash, remember it, draw the new juice icon at (4,82);
 * otherwise save the record whenever the usage counter changed. Level <= 1: blink juice frames
 * 1/0 every 51 passes (g_flags81 bit7). */
void ui_home_juice(void)
{
    uint8_t lvl;
    if (!(g_flags80 & 4))
        return;
    g_flags80 &= ~4;
    lvl = juice_level_index();
    if (g_juice_icon_shown != lvl && g_juice_icon_shown > lvl) {
        flash_save_usage();
        g_juice_icon_shown = lvl;
        g_usage_saved = g_usage_cs;
        lcd_draw_xflash(UI_JUICE_X, UI_JUICE_Y, UI_ICON, UI_ICON, ui_juice_icons[lvl].addr);
    } else {
        uint32_t saved = g_usage_saved;
        if (saved != g_usage_cs) {
            g_usage_saved = g_usage_cs;
            flash_save_usage();
        }
    }
    if (lvl <= 1) {
        g_ui_lowjuice_blink_div = g_ui_lowjuice_blink_div + 1;
        if (g_ui_lowjuice_blink_div > 0x32) {
            g_ui_lowjuice_blink_div = 0;
            if (!(g_flags81 & 0x80)) {
                g_flags81 = (g_flags81 & ~0x80) + 0x80;
                lcd_draw_xflash(UI_JUICE_X, UI_JUICE_Y, UI_ICON, UI_ICON, ui_juice_icons[1].addr);
            } else {
                g_flags81 &= ~0x80;
                lcd_draw_xflash(UI_JUICE_X, UI_JUICE_Y, UI_ICON, UI_ICON, ui_juice_icons[0].addr);
            }
        }
    }
}

/* 080065d8 ui_screen_home (screen 0): battery part then juice part */
void ui_screen_home(void)
{
    ui_home_battery();
    ui_home_juice();
}

/* 080040c4 ui_check_version_request: g_flags80 bit5 (5 quick PB2 pulses, button_debounce_tick) -> screen 9 */
void ui_check_version_request(void)
{
    if (g_flags80 & 0x20) {
        g_flags80 &= ~0x20;
        g_ui_screen = 9;
        ui_enter_screen();
    }
}

/* 08004a60 ui_dispatch: once per UI tick (g_flags7f bit7) run the handler of screen g_ui_screen (<= 10) */
void ui_dispatch(void)
{
    if (g_flags7f & 0x80) {
        g_flags7f &= ~0x80;
        if (g_ui_screen <= 10)
            ui_screen_table[g_ui_screen]();
    }
}
