/* power.h -- coil outputs, coil check, software PWM, button (PF2), draw sensor (PF3).
 *
 * Coils (gate active LOW, sense pin = coil node, also its ADC channel):
 *   coil 0  gate PA6  sense PA5 / ADC_IN5   select bit 0 of g_coil_mask (0x200007F9)
 *   coil 1  gate PA3  sense PA4 / ADC_IN4   select bit 1
 *   coil 2  gate PA1  sense PA2 / ADC_IN2   select bit 2
 * See tools/notes_power.md. */
#ifndef POWER_H
#define POWER_H
#include <stdint.h>
#include "hidden.h"

/* GPIO (IOPORT bus) */
#define GPIOA_BASE   0x50000000u
#define GPIOB_BASE   0x50000400u
#define GPIOF_BASE   0x50001400u
#define GP_MODER     0x00u
#define GP_PUPDR     0x0Cu
#define GP_IDR       0x10u
#define GP_BSRR      0x18u
#define GP_BRR       0x28u
#define GPIO_REG(base, off)  (*(volatile uint32_t *)((base) + (off)))
#define GPIOA_MODER  GPIO_REG(GPIOA_BASE, GP_MODER)
#define GPIOA_PUPDR  GPIO_REG(GPIOA_BASE, GP_PUPDR)
#define GPIOA_IDR    GPIO_REG(GPIOA_BASE, GP_IDR)
#define GPIOA_BSRR   GPIO_REG(GPIOA_BASE, GP_BSRR)
#define GPIOA_BRR    GPIO_REG(GPIOA_BASE, GP_BRR)
#define GPIOB_BSRR   GPIO_REG(GPIOB_BASE, GP_BSRR)
#define GPIOF_IDR    GPIO_REG(GPIOF_BASE, GP_IDR)

#define PIN_GATE0    (1u << 6)   /* PA6 */
#define PIN_GATE1    (1u << 3)   /* PA3 */
#define PIN_GATE2    (1u << 1)   /* PA1 */
#define PF_BUTTON    (1u << 2)   /* PF2, active low, pull-up */
#define PF_DRAW      (1u << 3)   /* PF3, active high, driven externally */
#define PB_PB1       (1u << 1)

/* Stock RAM, non-volatile views (end-state equivalence only; the stock code reloads every
 * access because it was compiled without optimisation, not because of volatility). */
#define PW8(a)   (*(uint8_t *)(0x20000000u + (a)))
#define PW16(a)  (*(uint16_t *)(0x20000000u + (a)))

#define g_vdd_raw      PW16(0x104)   /* ADC ch12 (VREFINT) raw */
#define g_vbat_load_mv       PW16(0x0DE)   /* 4914000 / raw = VDD in mV */
#define g_sense_raw    PW16(0x0CA)   /* ADC raw of the sense pin */
#define g_check_ratio  PW16(0x138)   /* sense mV * 1000 / VDD mV (per mille) */
#define g_coil_faults   PW8(0x7FA)    /* fault bits: 1 = coil0 (PA6), 2 = coil1 (PA3), 4 = coil2 (PA1) */
#define g_coil_mask     PW8(0x7F9)
#define g_firing       PW8(0x0F6)

/* Hidden entry points (described from the call sites only) */
static inline void hid_delay_ms(uint32_t n)  { HCALL1(0x080013D4u, n); }   /* 2/5/10; debounce */
static inline void hid_delay_us(uint32_t n)  { HCALL1(0x08000718u, n); }   /* 35/40/15 */
static inline uint32_t hid_adc_read(uint32_t ch) { return HCALL1(0x08000C40u, ch); } /* ch 2/4/5/12 */
static inline void hid_ind_09e8(uint32_t code) { HCALL1(0x080009E8u, code); }
static inline void hid_ind_0a58(uint32_t code) { HCALL1(0x08000A58u, code); }

/* Readable functions owned by other modules */
void leds_fx_stop(void);
void disp_lamp_test(void);
void disp_boot_anim_start(void);

/* This module */
void button_debounce(void);  void button_hold_tick(void);
void coilB_check(void);  void coilC_check(void);  void coilA_check(void);
void low_battery_indicate(void);  void draw_sensor_tick(void);  void coil_error_indicate(void);
void coilB_duty_update(void);  void coilC_duty_update(void);  void coilA_duty_update(void);
void coilB_pwm_tick(void);  void coilC_pwm_tick(void);  void coilA_pwm_tick(void);
void pwm_start_puff(void);  void coils_all_off(void);
void pa5_analog(void);  void pa5_input(void);  void pa5_nopull(void);  void pa5_pullup(void);
void pa4_analog(void);  void pa4_input(void);  void pa4_nopull(void);  void pa4_pullup(void);
void pa2_analog(void);  void pa2_input(void);  void pa2_nopull(void);  void pa2_pullup(void);
void draw_release(void);

#endif
