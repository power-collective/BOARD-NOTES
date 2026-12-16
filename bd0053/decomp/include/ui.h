/*
 * ui.h -- display screens of the BD0053 (src/ui.c): UI sub-states, frame-buffer channel lists,
 * the gamma ramp and the 7-segment font. All tables are the stock read-only data in src/fw.S.
 *
 * The PLS916H frame buffer (g_pls_frame, 0x20000525) holds one brightness byte per LED channel.
 * Every screen element is a list of channel numbers that is filled with one brightness
 * (ui_fill / ui_fill). Brightness values are gamma[0..100] (2..255), 100, 150 and 255.
 */
#pragma once
#include <stdint.h>

/* ---- UI sub-state g_ui_state (0x2000014D), dispatched by ui_tick = ui_tick ------------ */
enum ui_state {
    UI_GRAPHIC_OFF   = 0,  /* main graphic off, -> UI_IDLE                                       */
    UI_WAVE_A        = 1,  /* 4-band wave over the main graphic (switch pos 1 / firing)          */
    UI_BOOST_INTRO   = 2,  /* gauge-B breathing + icon blink + icon sweep-in (switched to pos 2) */
    UI_WAVE_A_2      = 3,  /* same handler as UI_WAVE_A                                          */
    UI_POWER_OFF     = 4,  /* everything on, then rings fade out one by one (switched to pos 0)  */
    UI_GRAPHIC_ON    = 5,  /* main graphic full on, -> UI_IDLE                                   */
    UI_IDLE          = 6,  /* nothing animated; the frame keeps its contents                     */
    UI_GRAPHIC_FADE  = 7,  /* main graphic fades in over ~1.1 s, -> UI_IDLE                      */
    UI_ICON_RETRACT  = 8,  /* icon groups fade out last-to-first                                 */
    UI_WAVE_B        = 9,  /* 5-band travelling wave (8 phases)                                  */
    UI_BLINK_OFF     = 10, /* main graphic + icon off, -> UI_IDLE (blink screens, mode_notify)   */
    UI_BLINK_ON      = 11, /* main graphic + icon on,  -> UI_IDLE                                */
    UI_STATE_COUNT   = 12  /* >= 12: nothing (default of the switch)                             */
};

/* ---- read-only tables (labels in src/fw.S, all .global) ----------------------------------- */
extern const uint8_t ui_gamma[];   /* gamma[101]: 0..100 % -> 2..255                          */
extern const uint8_t L_08006d04[];   /* = gamma + 0x60; stock code loads 255 as L_08006d04[4]   */
extern const uint8_t L_08006d08[], L_08006d26[], L_08006d2e[], L_08006d40[], L_08006d4c[],
                     L_08006d5a[], ch_ring0[], L_08006d6a[], L_08006d7c[], L_08006d90[],
                     L_08006dac[], ch_gauge_a[], ch_gauge_b[], ch_wave_a0[], L_08006e0a[],
                     L_08006e1e[], L_08006e32[], L_08006e3e[], ch_graphic[], L_08006e90[],
                     L_08006eae[], L_08006eb6[], L_08006ed4[], L_08006ee2[], L_08006f00[],
                     L_08006f30[];

#define GAMMA               ui_gamma
#define GAMMA_MAX           100           /* GAMMA[100] = 255, GAMMA[0] = 2 ("dim", not off)  */

/* 7-segment font: bit0..6 = segments a..g in channel order pos+0..pos+6. */
#define SEG_FONT            (L_08006f30 + 1)  /* [10] 3F 06 5B 4F 66 6D 7D 07 7F 6F             */

/* Two 2-digit readouts (+ "1" of 100 + a glyph). Channels = frame indices. */
#define RD1_TENS            0             /* battery %: tens digit ch 0..6                         */
#define RD1_ONES            8             /*            ones digit ch 8..14                        */
#define RD1_HUNDRED_A       7             /*            "1" of "100": ch 7 + 15                    */
#define RD1_HUNDRED_B       15
#define RD1_GLYPH_A         0x1C          /*            glyph ch 28,29,74,76 (battery symbol / %)  */
#define RD1_GLYPH_B         0x1D
#define RD1_GLYPH_C         0x4C
#define RD1_GLYPH_D         0x4A
#define RD2_TENS            0x28          /* liquid-remaining %: tens 40..46, ones 48..54,         */
#define RD2_ONES            0x30          /*   "1" at 47 + 55, glyph 60,61,112,113                 */
#define RD2_HUNDRED_A       0x2F
#define RD2_HUNDRED_B       0x37
#define RD2_GLYPH_A         0x3D
#define RD2_GLYPH_B         0x71
#define RD2_GLYPH_C         0x3C
#define RD2_GLYPH_D         0x70
#define DIGIT_POS_LIMIT     0x89          /* ui_digit ignores pos >= 137 (would overrun 144)        */

/* Channel lists (element: count). */
#define CH_ICON             (L_08006d08 + 1)  /* boost icon, 30 ch, steady order                  */
#define CH_ICON_SWEEP_IN    (L_08006ee2 + 1)  /* same 30 ch, order for the UI_BOOST_INTRO sweep    */
#define ICON_SWEEP_IN_GRP   (L_08006f00 + 1)  /* [8] 5,4,4,4,5,4,2,2                              */
#define CH_ICON_RETRACT     (L_08006e90 + 1)  /* same 30 ch, order for retract / blink            */
#define ICON_RETRACT_GRP    (L_08006eae + 1)  /* [8] 2,2,4,5,4,4,4,5                              */
#define CH_ICON_FIRE        (L_08006eb6 + 1)  /* 30 entries (ch 133 twice), firing sweep order    */
#define ICON_FIRE_GRP       (L_08006ed4 + 1)  /* [14] 2,2,2,2,2,3,3,2,1,1,1,2,3,4                 */
#define ICON_CH_COUNT       30
#define CH_GAUGE_A          ch_gauge_a        /* 14 ch: 30..39, 56..59                            */
#define GAUGE_A_COUNT       14
#define CH_GAUGE_B          ch_gauge_b        /* 12 ch: 18,16,17,27,26..19                        */
#define GAUGE_B_COUNT       12
#define CH_GRAPHIC          ch_graphic        /* main graphic, 48 ch (62..143 subset)             */
#define GRAPHIC_COUNT       48
/* UI_WAVE_A bands (subsets of the main graphic) */
#define CH_WAVE_A0          ch_wave_a0        /* 23 */
#define CH_WAVE_A1          (L_08006e0a + 1)  /* 20 */
#define CH_WAVE_A2          (L_08006e1e + 1)  /* 19 */
#define CH_WAVE_A3          L_08006e32        /* 12 */
#define CH_WAVE_A4          L_08006e3e        /* 16: 118..124,128,136..143 (moves every phase)    */
/* UI_WAVE_B bands */
#define CH_WAVE_B0          (L_08006d26 + 1)  /* 8  */
#define CH_WAVE_B1          (L_08006d2e + 1)  /* 17 */
#define CH_WAVE_B2          L_08006d40        /* 12 */
#define CH_WAVE_B3          L_08006d4c        /* 14 */
#define CH_WAVE_B4          L_08006d5a        /* 10 */
/* UI_POWER_OFF rings, faded out in this order. With gauge A they cover every channel except
 * gauge B (16..27), which stays at 255 until the final blank at 1600 ms. */
#define CH_RING0            ch_ring0        /* 6  */
#define CH_RING1            L_08006d6a        /* 19 */
#define CH_RING2            (L_08006d7c + 1)  /* 20 */
#define CH_RING3            (L_08006d90 + 1)  /* 27: incl. both readout glyphs 28,29,74,76,60,61,112,113 */
#define CH_RING4            L_08006dac        /* 46: 14 graphic ch + all digit segments 0..15, 40..55 */
