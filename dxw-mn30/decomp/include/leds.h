/* leds.h -- the bit-banged addressable RGB LED chain on PA7 (8 LEDs, WS2812-type timing).
 * See tools/notes_leds.md for the wire protocol and the meaning of the colour codes. */
#ifndef LEDS_H
#define LEDS_H
#include <stdint.h>
#include "hidden.h"

/* ---- GPIO (IOPORT, single-cycle on the Cortex-M0+) ---- */
#define LED_GPIOA_BSRR   (*(volatile uint32_t *)0x50000018u)   /* PA7 data line set   */
#define LED_GPIOA_BRR    (*(volatile uint32_t *)0x50000028u)   /* PA7 data line clear */
#define LED_GPIOB_BSRR   (*(volatile uint32_t *)0x50000418u)   /* PB0 set   (LED-side output, see notes) */
#define LED_GPIOB_BRR    (*(volatile uint32_t *)0x50000428u)   /* PB0 clear */
#define LED_PB0          (1u << 0)

/* ---- LED state block 0x20000135..0x2000015E ----
 * Plain RAM (no other bus master touches it), so it is accessed non-volatile through one base
 * pointer: gcc keeps one literal and uses ldrb/strb #imm5 offsets. The stock code reloads several
 * of these after its own stores; dropping those reloads changes nothing observable. */
#define LEDRAM           ((uint8_t *)0x20000140u)
#define led_mode         LEDRAM[0x00]   /* 0x20000140  6 = colour-sweep effect running             */
#define led_fx_tick      LEDRAM[0x01]   /* 0x20000141  slow-tick counter of the sweep effect        */
#define led_buf          (&LEDRAM[0x0C]) /* 0x2000014C  8 colour codes, one byte per LED            */
#define led_fx_last      LEDRAM[0x14]   /* 0x20000154  1 while the last sweep colour is shown       */
#define led_fx_phase     LEDRAM[0x15]   /* 0x20000155  sweep colour index 0..6                      */
#define led_fx_pos       LEDRAM[0x16]   /* 0x20000156  sweep LED position 0..4                      */
#define led_palette      (&LEDRAM[0x17]) /* 0x20000157  7 colour codes (initialised .data)          */
#define led_fx_period    LEDRAM[0x1E]   /* 0x2000015E  slow ticks per sweep step (10)               */
#define led_ram_135      (*(uint8_t *)0x20000135u)  /* >1: keep PB0 untouched on LED update        */
#define led_ram_13c      (*(uint8_t *)0x2000013Cu)  /* owned by the main loop                      */
#define led_ram_142      (*(uint8_t *)0x20000142u)  /* cleared with the effect state               */
#define led_ram_145      (*(uint8_t *)0x20000145u)
#define led_ram_147      (*(uint8_t *)0x20000147u)
#define led_ram_14b      (*(uint8_t *)0x2000014Bu)
#define led_ram_0d2      (*(uint8_t *)0x200000D2u)
#define led_ram_16d      (*(uint8_t *)0x2000016Du)  /* display / UI state (main loop)              */
#define led_ram_18d      (*(uint8_t *)0x2000018Du)
#define led_level_a      (*(uint8_t *)0x200007F4u)  /* bar level shown on LEDs 4..7                */
#define led_level_b      (*(uint8_t *)0x200007F5u)  /* bar level shown on LEDs 0..3                */

#define LED_N            8
#define LED_COLOUR_BAR   led_palette[5]             /* 0x2000015C: colour of the level bars        */

/* ---- hidden entry points (described from the call site only) ---- */
/* 0x08000C00: no arguments, r0 ignored. Its only readable call is at the start of
 * leds_fx_reset, the LED effect-state reset that runs after every bar display / all-off. */
static inline void hid_leds_reset_hook(void) { HCALL0(0x08000C00u); }

/* ---- functions of other modules called from here ---- */
void disp_scan_step(void);            /* display refresh step, called mid-frame after LED 4 */
void empty_handler_3d00(void);
void disp_show_status(uint32_t);

/* ---- this module ---- */
void leds_all_off(void);
void leds_show_levels(uint32_t a, uint32_t b);
void leds_sweep_start(void);
void leds_pb0_set(void);
void leds_pb0_clear(void);
void leds_fill(int from, int to, uint32_t val);
void leds_tx_frame(void);
void ws_tx_bit0(void);
void ws_tx_bit1(void);
void delay_loop(uint32_t n);
void leds_sweep_tick(void);
void leds_fx_stop(void);
void leds_fx_reset(void);
void ws_tx_bit(uint32_t bit);
void ws_tx_byte(uint32_t v);

#endif
