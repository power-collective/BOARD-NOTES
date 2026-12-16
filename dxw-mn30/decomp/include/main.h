/* main.h -- board init (main_init) and the application main loop (main_loop).
 * See tools/notes_main.md for what the state variables mean. */
#ifndef MAIN_H
#define MAIN_H
#include <stdint.h>
#include "hidden.h"

/* ---- peripherals ---------------------------------------------------------------------------- */
#define REG32(a)        (*(volatile uint32_t *)(a))
#define RCC_APBENR1     REG32(0x4002103Cu)
#define RCC_APBENR1_PWREN (1u << 28)
#define IWDG_BASE       0x40003000u
#define GPIOA_IDR       REG32(0x50000010u)      /* PA5/PA4 = coil A/B sense */
#define GPIOB_BRR       REG32(0x50000428u)      /* PB1 */
#define GPIOF_IDR       REG32(0x50001410u)      /* PF1 = charger, PF2 = button, PF3 = draw sensor */

/* ---- stock RAM, named. V8 = also written by an interrupt (TIM1/TIM14 handler, HAL_TIM_PeriodElapsedCallback) ---- */
#define U8(a)   (*(uint8_t *)(a))
#define U16(a)  (*(uint16_t *)(a))
#define U32(a)  (*(uint32_t *)(a))
#define V8(a)   (*(volatile uint8_t *)(a))

/* timing */
#define g_tick          V8(0x200000CCu)  /* ++ in the TIM1 update interrupt; main works every 100 */
#define g_div10         U8(0x200000CDu)  /* /10 divider of the 100-tick work ("slow tick") */
#define g_div5          U8(0x200000CEu)  /* /5 divider: blink engine */
#define g_spin          U8(0x20000134u)  /* 0..6 rotating counter, not read elsewhere */
/* battery */
#define g_vref_raw      U16(0x20000104u) /* ADC count of VREFINT (1.2 V) */
#define g_vbat_mv       U16(0x200000D8u) /* 4914000 / vref_raw = Vdd in mV */
#define g_vbat_load_mv  U16(0x200000DEu) /* same, measured while firing */
#define g_vbat_ok       U8(0x20000133u)  /* boot: latched when vbat >= 3200 mV on the charger */
#define g_batt_level    U8(0x200000DAu)  /* 188 at boot, 0 = empty (cut-off); >10 = no warning */
/* sense ADC per coil */
#define g_sense_raw     U16(0x200000CAu)
#define g_coilA_mv     U16(0x200000C6u)
#define g_coilB_mv     U16(0x200000C8u)
#define g_coilC_mv     U16(0x20000114u)
#define g_coilA_target_mv       U16(0x200000FEu) /* set by hidden code after the coil check; 0 = no coil */
#define g_coilB_target_mv       U16(0x20000108u)
#define g_coilC_target_mv       U16(0x20000112u)
#define g_coilA_state         V8(0x200000FCu)  /* coil status: 5 short, 10 ok, 30 open (>=30 refuses) */
#define g_coilB_state         V8(0x20000107u)
#define g_coilC_state         V8(0x20000110u)
#define g_coilA_measure           V8(0x200000FAu)  /* PWM on-time steps since fire start (1 = measure now) */
#define g_coilB_measure           V8(0x2000010Cu)
#define g_coilC_measure           V8(0x20000118u)
#define g_measA         U8(0x20000106u)  /* a sense sample is ready: recompute the duty */
#define g_measB         U8(0x2000010Fu)
#define g_measC         U8(0x2000011Bu)
#define g_coilA_on          V8(0x200000F2u)  /* coil may be driven by the PWM interrupt */
#define g_coilB_on          V8(0x200000F3u)
#define g_coilC_on          V8(0x200000F4u)
#define g_firing        V8(0x200000F6u)  /* PWM running (pwm_start_puff sets, coils_all_off clears) */
#define g_coiltimeA     U8(0x20000130u)  /* slow ticks fired, per coil */
#define g_coiltimeB     U8(0x20000131u)
#define g_coiltimeC     U8(0x20000132u)
#define g_firetime      U16(0x200000DCu) /* slow ticks fired, any coil */
/* draw / session */
#define g_puff_request          V8(0x200000EBu)  /* 2 = draw detected (TIM interrupt), 0 = none */
#define g_session       U8(0x200000ECu)  /* 2 = inside a draw session (coils checked) */
#define g_puff_len      U8(0x200000EDu)  /* slow ticks into this draw, saturates at 150 */
#define g_puff_lock     U8(0x200000D2u)  /* 1 after the 80-slow-tick cut-off */
#define g_draw_inhibit  V8(0x200000EFu)  /* 1 at boot: draw ignored until released */
#define g_err_hold      U8(0x200000F0u)  /* slow-tick countdown; draw ignored while non-zero */
#define g_err_show      U8(0x2000014Bu)  /* fault display active (coil_error_indicate) */
#define g_fault_show     V8(0x200000F5u)  /* 100-tick countdown, at 1 -> fault display */
#define g_awake         U8(0x200000F1u)  /* slow-tick countdown keeping the board awake */
#define g_idle_cnt      V8(0x200000E1u)  /* 100-tick counter, at 40 -> PB1 low */
#define g_chg_poll      U8(0x200000EAu)  /* 100-tick counter, at 40 -> charger poll */
#define g_chg_recheck   U8(0x200000E9u)  /* poll the charger on the next idle pass */
#define g_pf1_charger           V8(0x200000E2u)  /* 1 = charging */
#define g_chg_e3        V8(0x200000E3u)  /* charger sub-state */
#define g_chg_e4        V8(0x200000E4u)  /* charger display countdown */
#define g_uptime        U16(0x200000E6u) /* slow ticks */
#define g_warm_boot     U8(0x200000EEu)
#define g_boot_done         U8(0x2000013Cu)  /* 0 during the power-on intro */
#define g_boot_pa5_hi   U8(0x200000D5u)  /* GPIO snapshot at boot (not read again) */
#define g_boot_pa5_lo   U8(0x200000D3u)
#define g_boot_pa4_hi   U8(0x200000D6u)
#define g_boot_pa4_lo   U8(0x200000D4u)
/* button (button_debounce / button_hold_tick) */
#define g_btn_last      U8(0x20000128u)  /* 1 = released */
#define g_btn_down      U8(0x20000129u)
#define g_clicks        U8(0x2000012Au)
#define g_click_win     U8(0x2000012Bu)  /* slow ticks since the first click */
#define g_released      U8(0x2000012Eu)  /* a short press was released */
#define g_release_wait  U8(0x2000012Fu)  /* slow ticks since that release */
#define g_lock_a        U8(0x2000011Eu)  /* both set/cleared by the long hold */
#define g_lock          U8(0x2000011Fu)
#define g_stealth       U8(0x20000135u)  /* toggled by 3 clicks */
#define g_adj_ind       U8(0x2000011Cu)  /* 2 = coil B level just changed, 3 = coil C */
#define g_adj_timer     U8(0x2000011Du)
/* display state (LED modules) */
#define g_led_anim      U8(0x20000140u)
#define g_led_dirty     U8(0x20000162u)
#define g_disp_mode     U8(0x2000016Du)
#define g_disp_timeout  U8(0x2000016Fu)
#define g_blink_left     U8(0x20000172u)
#define g_blink_cnt     U8(0x20000173u)
#define g_blink_half  U8(0x20000174u)
#define g_blink_1       U8(0x20000176u)
#define g_blink_2       U8(0x20000187u)
#define g_blink_fault   U8(0x20000188u)
#define g_blink_adj     U8(0x20000189u)
#define g_blink_low    U8(0x2000018Bu)
#define g_seg(a)        U8(0x20000000u + (a)) /* 0x177..0x186: LED segment states */
#define g_after_fire    U8(0x2000018Du)
#define g_18c           U8(0x2000018Cu)
/* handles */
#define IWDG_HANDLE     0x2000019Cu      /* {Instance, Prescaler, Reload} */
#define EXTI_HANDLE     0x20000120u
#define EXTI_CFG        0x20000298u      /* {Line, Mode} */
/* warm-reset block 0x200007F0..0x200007FF (outside .data/.bss: survives a reset) */
#define WARM_MAGIC      0x5555AAAAu
#define g_magic         U32(0x200007F0u)
#define g_magic_inv     U32(0x200007FCu)
#define g_levelB        U8(0x200007F4u)  /* 0..3, coil B (PA3) */
#define g_levelC        U8(0x200007F5u)  /* 0..3, coil C (PA1) */
#define g_7f6           U8(0x200007F6u)  /* 100 at cold boot, never written by readable code */
#define g_7f7           U8(0x200007F7u)
#define g_7f8           U8(0x200007F8u)
#define g_coils         U8(0x200007F9u)  /* bit0 A (PA6), bit1 B (PA3), bit2 C (PA1) */
#define g_faults        V8(0x200007FAu)  /* per-coil fault bits, same layout */

/* ---- hidden entry points, named from their call sites ---------------------------------------- */
static inline void     hid_boot0(void)          { HCALL0(0x08001760u); }
static inline void     hid_boot1(void)          { HCALL0(0x08000604u); }
static inline void     hid_boot2(void)          { HCALL0(0x080003A0u); }
static inline void     hid_boot3(void)          { HCALL0(0x080006B0u); }
static inline void     hid_boot4(void)          { HCALL0(0x08000580u); }
static inline void     hid_exti_config(uint32_t h, uint32_t cfg) { HCALL2(0x08001400u, h, cfg); }
static inline void     hid_delay_ms(uint32_t n) { HCALL1(0x080013D4u, n); }
static inline void     hid_delay_us(uint32_t n) { HCALL1(0x08000718u, n); }
static inline uint32_t hid_iwdg_init(uint32_t h) { return HCALL1(0x080016E0u, h); }
static inline void     hid_iwdg_refresh(uint32_t h) { HCALL1(0x08001738u, h); }
static inline void     hid_error(void)          { HCALL0(0x080002A0u); }
static inline uint32_t hid_adc_read(uint32_t ch) { return HCALL1(0x08000C40u, ch); }
static inline uint32_t hid_adc_read2(uint32_t ch) { return HCALL1(0x08000CF8u, ch); }
static inline void     hid_tick_coilA(void)     { HCALL0(0x08000A90u); }
static inline void     hid_tick_coilB(void)     { HCALL0(0x08000ABCu); }
static inline void     hid_tick_coilC(void)     { HCALL0(0x08000AE8u); }
static inline void     hid_09e8(uint32_t x)     { HCALL1(0x080009E8u, x); }
static inline void     hid_0a20(uint32_t x)     { HCALL1(0x08000A20u, x); }
static inline void     hid_0a58(uint32_t x)     { HCALL1(0x08000A58u, x); }
static inline void     hid_pb1_off(void)        { HCALL0(0x08000B40u); }
static inline void     hid_batt_update(void)    { HCALL0(0x08000750u); }
static inline void     hid_batt_update2(void)   { HCALL0(0x08000778u); }
static inline void     hid_sleep_prepare(void)  { HCALL0(0x0800035Cu); }
static inline void     hid_sleep_resume(void)   { HCALL0(0x08000378u); }
static inline void     hid_coilA_setup(void)    { HCALL0(0x08000E60u); }
static inline void     hid_coilB_setup(void)    { HCALL0(0x08000DA8u); }
static inline void     hid_coilC_setup(void)    { HCALL0(0x08000E04u); }

/* ---- readable functions in other modules (stock asm) ----------------------------------------- */
void HAL_NVIC_EnableIRQ(uint32_t irqn);                 /* NVIC enable */
void HAL_NVIC_SetPriority(uint32_t irqn, uint32_t p, uint32_t s); /* NVIC priority */
void HAL_TIM_Base_Start_IT(uint32_t htim);                 /* timer start with interrupt */
void button_debounce(void);                          /* button debounce */
void button_hold_tick(void);                          /* long-hold handler (lock) */
void coilB_check(void);                          /* coil B check (PA3/PA4) */
void coilC_check(void);                          /* coil C check (PA1/PA2) */
void coilA_check(void);                          /* coil A check (PA6/PA5) */
void low_battery_indicate(void);                          /* low battery: level 0, LEDs off */
void leds_show_levels(uint32_t hi, uint32_t lo);      /* show the two level bars */
void leds_sweep_start(void);
void disp_blank(void);                          /* GPIO idle state */
void coil_error_indicate(void);                          /* fault display */
void disp_show_levels(void);                          /* show levels */
void disp_lamp_test(void);
void coilB_duty_update(void);                          /* coil B duty */
void coilC_duty_update(void);                          /* coil C duty */
void coilA_duty_update(void);                          /* coil A duty */
void pwm_start_puff(void);                          /* start PWM on all enabled coils */
void coils_all_off(void);                          /* stop firing, all gates off */
void disp_slow_tick(void);
void leds_sweep_tick(void);
void disp_status_tick(void);
void disp_off(void);
void disp_poweron_tick(void);                          /* power-on intro step */
void pa5_analog(void);                          /* PA5 analog */
void pa5_input(void);                          /* PA5 input */
void pa4_analog(void);                          /* PA4 analog */
void pa4_input(void);                          /* PA4 input */
void pa2_analog(void);                          /* PA2 analog */
void pa2_input(void);                          /* PA2 input */
void adc_init(void);                          /* ADC init */
void leds_fx_stop(void);                          /* LEDs off / stop animation */
void sys_sleep_until_wake(void);                          /* sleep until a wake event */

void main_init(void) __attribute__((noreturn));
void main_loop(void) __attribute__((noreturn));

#endif
