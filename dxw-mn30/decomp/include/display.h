/* display.h -- the charlieplexed LED display on 9 pins: PB8 PB6 PB5 PB4 PB3 PA15 PA11 PA9 PA8.
 * See tools/notes_display.md for the full LED map, scan order, display states and timings. */
#ifndef DISPLAY_H
#define DISPLAY_H
#include <stdint.h>
#include "hidden.h"

/* ---- GPIO (IOPORT) ---- */
#define DISP_GPIOA_MODER  (*(volatile uint32_t *)0x50000000u)
#define DISP_GPIOA_BSRR   (*(volatile uint32_t *)0x50000018u)
#define DISP_GPIOA_BRR    (*(volatile uint32_t *)0x50000028u)
#define DISP_GPIOB_MODER  (*(volatile uint32_t *)0x50000400u)
#define DISP_GPIOB_BSRR   (*(volatile uint32_t *)0x50000418u)
#define DISP_GPIOB_BRR    (*(volatile uint32_t *)0x50000428u)
#define DISP_PINS_A       ((1u << 8) | (1u << 9) | (1u << 11) | (1u << 15))          /* 0x8B00 */
#define DISP_PINS_B       ((1u << 3) | (1u << 4) | (1u << 5) | (1u << 6) | (1u << 8))  /* 0x0178 */
#define DISP_MODER_AN_A   0xC0CF0000u   /* MODER=11 (analog, high-Z) for PA8 PA9 PA11 PA15 */
#define DISP_MODER_AN_B   0x00033FC0u   /* MODER=11 for PB3 PB4 PB5 PB6 PB8 */

/* Pin index used by the LED map (scan order of the anodes inside every cathode row). */
enum { P_B8, P_B6, P_B5, P_B4, P_B3, P_A15, P_A11, P_A9, P_A8, DISP_NPIN };

/* ---- display RAM ----
 * Plain RAM written by the main loop and read by the scan (timer interrupt) -- accessed non-volatile:
 * the scan runs in the TIM1 callback (or with interrupts off from the LED transmit), so nothing can
 * change these between its reads; the stock code's repeated reloads are not observable. */
#define D8(a)             (*(uint8_t *)(a))
#define d_lock            D8(0x20000135u)  /* >1: scan only blanks (display suppressed); 1->2 on display off */
#define d_step            D8(0x20000161u)  /* scan step 0..13 (row being lit)                       */
#define d_enable          D8(0x20000162u)  /* 0: scan parks at step 0, display dark                 */
#define d_state           D8(0x2000016Du)  /* display state: 0 idle, 1 levels, 3 status, 5 boot anim */
#define d_ticks           D8(0x2000016Eu)  /* slow ticks spent in the current state                  */
#define d_timeout         D8(0x2000016Fu)  /* state length in slow ticks                             */
#define d_170             D8(0x20000170u)  /* only ever cleared                                       */
#define d_sweeps          D8(0x20000171u)  /* boot animation: completed sweeps (3)                    */
#define d_blink_n         D8(0x20000172u)  /* blink toggles left (main loop)                          */
#define d_blink_cnt       D8(0x20000173u)  /* blink sub-counter (main loop)                           */
#define d_blink_per       D8(0x20000174u)  /* blink half-period, in 5-main-tick units                 */
#define d_175             D8(0x20000175u)  /* written only (0), never read by readable code           */
#define d_blink_batt      D8(0x20000176u)  /* blink request: battery row (0x178 + 0x179)              */
/* LED groups: one byte each, see the map in notes_display.md */
#define d_177             D8(0x20000177u)  /* 5 LEDs  cathode PA11, anodes PB8 PB6 PB5 PB4 PB3       */
#define d_178             D8(0x20000178u)  /* 5 LEDs  cathode PA15, anodes PB4 PB3 PA11 PA9 PA8 (battery bar) */
#define d_179             D8(0x20000179u)  /* flag: 3 LEDs cathode PA11, anodes PA15 PA9 PA8          */
#define d_17a             D8(0x2000017Au)  /* 7 LEDs  cathode PB8, anodes PB6 PB5 PB4 PB3 PA15 PA11 PA9 */
#define d_17b             D8(0x2000017Bu)  /* 5 LEDs  cathode PB6, anodes PB8 PB5 PB4 PB3 PA15 (bar 1) */
#define d_17c             D8(0x2000017Cu)  /* flag: 3 LEDs cathode PB6, anodes PA11 PA9 PA8           */
#define d_17d             D8(0x2000017Du)  /* 5 LEDs  cathode PB4, anodes PB8 PB6 PB5 PB3 PA15        */
#define d_17e             D8(0x2000017Eu)  /* 5 LEDs  (bar 2): bits0-1 cathode PB3 -> PA11 PA9, bits2-4 cathode PA15 -> PB8 PB6 PB5 */
#define d_17f             D8(0x2000017Fu)  /* flag: 2 LEDs cathode PB4, anodes PA11 PA9               */
#define d_180             D8(0x20000180u)  /* flag: 4 LEDs cathode PA8, anodes PB8 PB6 PB5 PB4        */
#define d_181             D8(0x20000181u)  /* flag: 1 of 4 LEDs cathode PA8 selected by d_sel_a      */
#define d_182             D8(0x20000182u)  /* 5 LEDs  cathode PB5, anodes PB8 PB6 PB4 PB3 PA15        */
#define d_183             D8(0x20000183u)  /* 5 LEDs  cathode PB3, anodes PB8 PB6 PB5 PB4 PA15 (bar 3) */
#define d_184             D8(0x20000184u)  /* flag: 2 LEDs cathode PB5, anodes PA11 PA9               */
#define d_185             D8(0x20000185u)  /* flag: 4 LEDs cathode PA9, anodes PB8 PB6 PB5 PB4        */
#define d_186             D8(0x20000186u)  /* flag: 1 of 4 LEDs cathode PA9 selected by d_sel_b      */
#define d_blink_all       D8(0x20000187u)  /* blink request: 0x177 + 0x178 + 0x179                    */
#define d_blink_fault     D8(0x20000188u)  /* blink request: channel icons named by 0x200007FA        */
#define d_blink_sel       D8(0x20000189u)  /* blink request: selector 0x181 / 0x186                   */
#define d_bars_raw        D8(0x2000018Au)  /* 1: bar bytes are raw LED masks; else they show levels  */
#define d_blink_low       D8(0x2000018Bu)  /* blink request: empty bars / low battery                 */
#define d_18d             D8(0x2000018Du)  /* request flag cleared on display off (main loop / LEDs)  */
#define d_batt_pct        D8(0x200000DAu)  /* level shown on bar 0x178 (thresholds 10/25/50/75); 0xBC at boot */
#define d_lvl_1           D8(0x200007F6u)  /* 0..100, shown on bar 0x17B  (survives warm reset)       */
#define d_lvl_2           D8(0x200007F7u)  /* 0..100, shown on bar 0x17E                              */
#define d_lvl_3           D8(0x200007F8u)  /* 0..100, shown on bar 0x183                              */
#define d_sel_a           D8(0x200007F4u)  /* 0..3, selector shown by 0x181 (also WS2812 bar A)       */
#define d_sel_b           D8(0x200007F5u)  /* 0..3, selector shown by 0x186 (also WS2812 bar B)       */
/* owned by other modules, read or reset here */
#define d_0d2             D8(0x200000D2u)
#define d_0e2             D8(0x200000E2u)
#define d_0e3             D8(0x200000E3u)
#define d_0e4             D8(0x200000E4u)
#define d_boot_done       D8(0x2000013Cu)  /* 1 once the power-on display sequence is over          */
#define d_boot_ticks      (*(uint16_t *)0x2000013Eu)  /* main ticks since power-on (u16)            */
#define d_led_mode        D8(0x20000140u)  /* WS2812 effect mode (6 = sweep running)                */
#define d_14b             D8(0x2000014Bu)

/* ---- hidden entry points (described from the call sites only) ----
 * 0x08000750 / 0x08000778 are always called back to back, with no meaningful argument (r0/r1 hold
 * leftovers of the preceding flag test at all three call sites) and r0 ignored. Here they run once,
 * when the boot animation switches the bars to level mode while the battery byte 0x200000DA still
 * holds its boot value 0xBC; the main loop calls the same pair around battery checks. */
static inline void hid_batt_update(void) { HCALL0(0x08000750u); }
static inline void hid_batt_update2(void) { HCALL0(0x08000778u); }

/* ---- functions of other modules called from here ---- */
void leds_fx_stop(void);                 /* LEDs/UI: all WS2812 off + LED state reset            */
void leds_show_levels(uint32_t a, uint32_t b); /* LEDs: show two 0..3 bar levels on the WS2812 chain */
void leds_sweep_start(void);                 /* LEDs: start the colour-sweep effect                  */

/* ---- this module ---- */
void disp_blank(void);
void disp_scan_step(void);
void disp_clear_groups(void);
void disp_lamp_test(void);
void disp_off(void);
void disp_show_levels(void);
void disp_boot_anim_start(void);
void disp_show_status(uint32_t timeout);
void disp_slow_tick(void);
void disp_status_tick(void);
void disp_poweron_tick(void);

#endif
