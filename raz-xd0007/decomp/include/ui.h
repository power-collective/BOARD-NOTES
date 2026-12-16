/* ui.h -- screen / animation layer types and constants (src/ui.c) */
#pragma once
#include <stdint.h>

/* One sprite descriptor in the rodata tables ui_batt_icons / ui_juice_icons / ui_backgrounds:
 * width, height (pixels) and byte offset of the raw big-endian RGB565 bitmap in the external SPI NOR.
 * Size in flash = w*h*2; no header is stored with the image. */
typedef struct {
    uint16_t w, h;
    uint32_t addr;
} ui_sprite_t;

/* Screen indices (g_ui_screen), i.e. slots of the handler table ui_screen_table dispatched by ui_dispatch */
enum {
    UI_SCR_HOME      = 0,   /* ui_screen_home: battery + juice icons, charge animation, blinkers */
    UI_SCR_WAKE      = 1,   /* lcd_power_on_task: LCD power-up sequence, then home (or plug-in screen) */
    UI_SCR_WAKE_FIRE = 2,   /* ui_state_prefire: LCD power-up sequence, then UI_SCR_FIRE */
    UI_SCR_FIRE      = 3,   /* ui_state_firing: heater on, vaping animation while the puff lasts */
    UI_SCR_PLUGIN    = 4,   /* ui_screen_plugin: charger plugged: background 0x97D00 + logo wipe */
    UI_SCR_ABORT     = 5,   /* ui_screen_abort: puff aborted by ADC protection: heater off, back home */
    UI_SCR_ABORT2    = 6,   /* ui_screen_abort_noheat: same without heater-off (never selected in stock code) */
    UI_SCR_ABORT3    = 7,   /* ui_screen_abort_dup: same as 5 (never selected in stock code) */
    UI_SCR_TIMEOUT   = 8,   /* ui_screen_puff_timeout: puff cut off at the max-puff time: heater off, back home */
    UI_SCR_VERSION   = 9,   /* ui_screen_version: black screen + firmware-version bitmap from MCU flash */
    UI_SCR_AFTERPUFF = 10,  /* ui_screen_afterpuff: vaping animation keeps running after the puff */
};

/* Screen geometry (portrait, as the stock code addresses it; panel column offset +24 lives in lcd) */
#define UI_W              80
#define UI_H              160
#define UI_ICON           72                    /* battery / juice icons are 72x72 */
#define UI_BATT_X         4
#define UI_BATT_Y         6
#define UI_JUICE_X        4
#define UI_JUICE_Y        82

/* External-flash image offsets used directly in code */
#define UI_IMG_PLUGIN_BG  0x00097D00u           /* 80x160 background of the plug-in screen */
#define UI_IMG_LOGO0      0x0009E100u           /* logo wipe frame 0, 35x87 */
#define UI_IMG_LOGO_SIZE  0x17CAu               /* 35*87*2 */
#define UI_LOGO_X         23
#define UI_LOGO_Y         14
#define UI_LOGO_W         35
#define UI_LOGO_H         87
#define UI_LOGO_FRAMES    29                    /* frames 0..28 */
