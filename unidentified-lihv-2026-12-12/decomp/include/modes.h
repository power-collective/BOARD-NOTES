/*
 * modes.h -- operating modes of the unidentified LiHV board (src/modes.c, src/fire.c):
 * RAM variables (correctly typed views of stock SRAM), flag bits, thresholds, and precise
 * prototypes of the functions this module owns and of the external ones it calls.
 *
 * All addresses are stock SRAM (see fw_ram.h); widths follow the stock accesses.
 */
#pragma once
#include <stdint.h>
#include "fw_ram.h"

/* ---- mode state ------------------------------------------------------------------------- */
#define g_ev            FW_U32(0x200000E8)  /* event bits EV_* (word RMW, byte tests)            */
#define g_fault         FW_U32(0x200000EC)  /* notify reasons NT_* (word RMW)                    */
#define g_fault_b0      FW_U8(0x200000EC)   /* prefire_check clears only the low byte            */
#define g_sys           FW_U32(0x200000F0)  /* SYS_* bits                                         */
#define g_mode          FW_U8(0x200000F4)   /* enum fw_mode, dispatched by app_main               */
#define g_sw_debounce   FW_U8(0x200000F5)   /* switch debounce count (> 50 reads to change)       */
#define g_sw_pos        FW_U8(0x200000F6)   /* enum sw_pos                                        */
#define g_idle_ms       FW_U32(0x200000F8)  /* idle/sleep timer: STOP when > 20000 (OFF: > 3000) */
#define g_liquid_pct    FW_U8(0x200000FD)   /* remaining-liquid % from g_usage_ms                 */
#define ram_0102_b      FW_U8(0x20000102)   /* cleared on charger unplug (user not in module)    */
#define ram_0104_h      FW_U16(0x20000104)  /* cleared on charger unplug (user not in module)    */
#define g_ui_tick_106   FW_U16(0x20000106)  /* UI counter, cleared by idle                        */
#define g_mode_ms       FW_U32(0x20000108)  /* ms since entering the current mode                */
#define g_puff_hi_ms    FW_U32(0x2000010C)  /* ms PA5 (puff) has been high (TIM16 ISR counts)    */
#define g_tap_gap_ms    FW_U16(0x20000110)  /* ms since the last tap while EV_TAP_WINDOW (TIM16)  */
#define g_tap_count     FW_U8(0x20000112)   /* taps counted with the switch OFF                  */
#define g_tap_combo     FW_U8(0x20000113)   /* 1 = >= 3 taps seen (unlock combo), cleared after 3s */
#define g_usage_ms      FW_U32(0x20000114)  /* lifetime heating time, ms (config page word 1)    */
#define g_coil_a_puffs  FW_U16(0x20000118)  /* single-coil alternation counters                  */
#define g_coil_b_puffs  FW_U16(0x2000011A)
#define g_lowv_ms       FW_U8(0x2000011C)   /* consecutive firing ms with battery < 3150 mV      */
#define g_batt_pct      FW_U16(0x2000011E)  /* displayed battery % (only moves slowly)           */
#define g_batt_pct_now  FW_U16(0x20000120)  /* battery % from the ladder, latest                 */
#define g_drain_acc     FW_U32(0x20000124)  /* fired ms since last displayed-% decrement         */
#define g_drain_step    FW_U32(0x20000128)  /* fired ms per 1 % decrement (7000 at boot)         */
#define g_charge_acc    FW_U32(0x2000012C)  /* charging ms (+10 per 20 ms poll) since last +1 %   */
#define g_charge_step   FW_U32(0x20000130)  /* charging ms per 1 % increment (36000 at boot)     */
#define g_resample_i    FW_U16(0x20000134)  /* loop counter of the 10-sample battery re-read     */
#define g_batt_mv       FW_U32(0x20000138)  /* battery mV, mean of 8 vdd_mv() samples            */
#define g_coil_check    FW_U32(0x20000140)  /* last coil_check() result: 0 / 800 / 9999          */
#define g_heater_pct    FW_U16(0x20000144)  /* last PWM duty from const_rms_pct                   */
#define g_ui_14a        FW_U16(0x2000014A)  /* UI animation counters (other module)               */
#define g_ui_14c        FW_U16(0x2000014C)
#define g_ui_14e        FW_U16(0x2000014E)
#define g_ui_150        FW_U16(0x20000150)
#define g_ui_152        FW_U8(0x20000152)
#define g_ui_154        FW_U16(0x20000154)
#define g_ui_156        FW_U8(0x20000156)
#define g_ui_158        FW_U16(0x20000158)
#define g_ui_15a        FW_U16(0x2000015A)
#define g_ui_15c        FW_U32(0x2000015C)
#define g_ui_160        FW_U16(0x20000160)
#define g_batt_mv_fire  FW_U32(0x20000164)  /* g_batt_mv latched at puff start (sag detection)   */
#define g_ui_state      FW_U8(0x2000016A)   /* screen selector passed to ui_dispatch (fn_080019c4) */
#define g_ui_172        FW_U16(0x20000172)
#define g_ui_178        FW_U16(0x20000178)
#define g_ui_17a        FW_U16(0x2000017A)
#define g_ui_17c        FW_U8(0x2000017C)
#define g_off_drawn     FW_U8(0x2000017D)   /* 1 = OFF screen drawn once since entering idle      */
#define g_ui_17e        FW_U8(0x2000017E)
#define g_flat_fire_ms  FW_U32(0x20000220)  /* ms fired while displayed % == 0; >= 60000 blocks   */
#define g_sw_zone       FW_U8(0x20000224)   /* PA2 coarse zone 1/2/3 (see sw_zone)                */
#define g_sw_zone_prev  FW_U8(0x20000225)

/* ---- g_flags (0x200000CC) ---------------------------------------------------------------- */
#define FL_TICK_1MS      (1u << 0)  /* TIM16 1 ms tick: each mode runs one step per tick         */
#define FL_WAIT_RELEASE  (1u << 1)  /* PA5 must go low before the next puff may fire             */
#define FL_CHARGING      (1u << 2)  /* charger present (PF3 or PF0 low): no firing, % counts up  */
#define FL_CHG_LATCH     (1u << 4)  /* charger_poll edge detector                                 */
#define FL_ADC_DUE       (1u << 5)  /* app_main: take one battery sample                          */
#define FL_20MS          (1u << 6)  /* app_main: IWDG refresh + charger_poll                      */
#define FL_SCREEN_TL     (1u << 7)  /* idle "after puff / after switch" screen timeline running  */

/* ---- g_ev (0x200000E8) ------------------------------------------------------------------- */
#define EV_WOKE          (1u << 0)  /* set after returning from STOP                              */
#define EV_PUFF_ARMED    (1u << 1)  /* PA5 low > 20 ms: the next press counts as a tap            */
#define EV_TAP_WINDOW    (1u << 2)  /* multi-tap window open (TIM16 counts g_tap_gap_ms)          */
#define EV_SW_CHANGED4   (1u << 4)  /* set with EV_SW_CHANGED                                     */
#define EV_COIL_B        (1u << 6)  /* single-coil mode: this puff uses coil B (PB1)              */
#define EV_SW_CHANGED    (1u << 7)  /* switch moved / tap combo screen                            */

/* ---- g_fault (0x200000EC): reason for MODE_NOTIFY ---------------------------------------- */
#define NT_SHORT         (1u << 0)  /* coil check < 300, or in-fire short (ADC half-callback/AWD) */
#define NT_OPEN          (1u << 1)  /* coil check > 2200 (9999 = no coil)                         */
#define NT_LOWBAT        (1u << 2)  /* battery too low at fire / 9 ms < 3150 mV while firing      */
#define NT_BOOT          (1u << 3)  /* power-on splash (app_main)                                 */
#define NT_EMPTY         (1u << 4)  /* liquid estimate <= 5 % after a puff                        */
#define NT_CUTOFF        (1u << 5)  /* puff reached 9 s                                           */

/* ---- g_sys (0x200000F0) ------------------------------------------------------------------ */
#define SYS_BIT0         (1u << 0)  /* cleared at puff start (user not in module)                 */
#define SYS_RESAMPLE_CHG (1u << 3)  /* re-read battery % on the next charger attach               */
#define SYS_RESAMPLE_WAKE (1u << 2) /* re-read battery % after the next wake from STOP            */
#define SYS_RESAMPLE_SW  (1u << 4)  /* re-read battery % on the next switch-zone change (set with
                                       SYS_RESAMPLE_WAKE at the end of the boot splash)        */
#define SYS_CHG_DONE_SCR (1u << 5)  /* charger unplug: show 30 s screen (g_idle_ms = 30000)       */

/* ---- g_mode ------------------------------------------------------------------------------ */
enum fw_mode { MODE_IDLE = 0, MODE_FIRE = 1, MODE_NOTIFY = 2 };

/* ---- g_sw_pos: 3-way switch on PA2 (ADC ch2, 4-sample mean) ------------------------------ */
enum sw_pos {
    SW_OFF  = 0,   /* 300 .. 1000 counts: no firing, OFF screen, STOP after 3 s, tap counting   */
    SW_HIGH = 1,   /* > 1000 (live: 4095): single coil, alternating A/B                         */
    SW_LOW  = 2,   /* < 300: both coils (dual)                                                  */
};
#define SW_ADC_LOW       300
#define SW_ADC_HIGH      1000
#define SW_DEBOUNCE      50
#define SW_ZONE_SPLIT    200

/* ---- battery ----------------------------------------------------------------------------- */
#define BATT_FULL_MV         4200u  /* 0x1068: after a re-read above this, show >= 90 %          */
#define BATT_FULL_PCT        90
#define SLEEP_AFTER_MS       20000u
#define SLEEP_AFTER_OFF_MS   3000u

/* ---- this module (modes.c) --------------------------------------------------------------- */
void     fn_08005ed0(void);                 /* mode_idle */
void     fn_08000ddc(void);                 /* switch_poll */
void     fn_080008a0(void);                 /* charger_poll (stock passes r0 = 1, unused) */
void     fn_08001d6c(void);                 /* mode_notify */
void     fn_08005d58(void);                 /* tap_detect */
void     fn_08001134(void);                 /* charge_pins_drive */
void     fn_08001cdc(void);                 /* charge_pins_release */
uint8_t  fn_08000878(int mv);               /* batt_pct_from_mv */
void     fn_080011e6(void);                 /* leds_off */
uint32_t vdd_mv(void);
uint32_t switch_adc_avg(void);
void     cfg_blank_check(void);
void     cfg_erase_page(void);
void     cfg_program(void);
void     cfg_verify(void);
void     cfg_save(uint32_t usage_ms);
uint32_t cfg_load(void);

/* ---- fire.c ------------------------------------------------------------------------------ */
void     fn_080050f0(void);                 /* mode_fire */
int      fn_08005c74(void);                 /* prefire_check: 1 = may fire */
uint32_t fn_08000730(void);                 /* coil_check: 0 short / 800 ok / 9999 open */
uint16_t fn_08000478(uint32_t slot);        /* adc_trimmed_mean */
int      fn_08005e84(void);                 /* lowv_guard: 0 = cut off */
void     fn_08006cb8(void);                 /* fire_time_weight */
void     heater_a_set_pct(int pct);
void     heater_b_set_pct(int pct);
void     fn_08002424(uint32_t ccr);         /* tim3_ccr3_set */
void     fn_08002430(uint32_t ccr);         /* tim3_ccr4_set */
void     fn_08005a98(void);                 /* heaters_off */
void     fn_08000244(void);                 /* adc_init */
void     fn_080023c8(uint32_t ch, uint32_t high, uint32_t low, uint32_t it);  /* adc_awd_config */
void     fn_08000618(void *hdma);           /* ADC_DMAHalfConvCplt */
void     fn_080068b8(void);                 /* tim3_pwm_init */
void     HAL_ADC_ConvHalfCpltCallback(void *h);
void     HAL_ADC_LevelOutOfWindowCallback(void *h);

/* ---- external (other modules / HAL clones), precise as far as known ---------------------- */
void     delay_loop(uint32_t n);            /* n x delay_unit */
void     Error_Handler(void);
uint8_t  fn_08000b3c(int target_mv, int batt_mv);  /* const_rms_pct: 107*(t/b)^2, 100 if b<=t */
uint8_t  fn_08001670(uint32_t usage_ms);    /* liquid_pct: 100 - (usage-80000)/23000 */
void     fn_08001494(uint32_t rgb);         /* set 27 LEDs to one 0xRRGGBB colour */
void     fn_080019c4(uint8_t state);        /* ui_dispatch */
void     fn_080014f0(uint8_t sw_pos, uint8_t level);
void     fn_080011f0(uint8_t pct, uint8_t level);
void     fn_080016a4(uint8_t pct, uint8_t level);
void     fn_08001270(uint8_t a, uint8_t level);
void     fn_08001734(uint8_t a, uint8_t level);
void     fn_08005ab8(uint8_t level);
void     fn_08004ea8(void);                 /* draw home screen */
void     fn_08001890(void);
void     fn_08001998(void);
void     fn_0800190c(void);
void     fn_0800131c(void);
void     fn_08001818(void);
void     fn_0800660c(void);                 /* enter_sleep (STOP) */
void     pls_init(void);
void     pls_fill(uint8_t v);
int      fn_080049e0(void *htim);           /* HAL_TIM_PWM_Init */
