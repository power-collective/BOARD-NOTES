/*
 * modes.h -- operating modes of the BD0084 board (src/modes.c, src/fire.c):
 * RAM variables (correctly typed views of stock SRAM), flag bits, thresholds, and precise
 * prototypes of the functions this module owns and of the external ones it calls.
 *
 * All addresses are stock SRAM (see fw_ram.h); widths follow the stock accesses.
 * The layout is BD0085's for 0x200000CC..0x20000160; differences are marked "(BD0085 ...)".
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
#define g_idle_ms       FW_U32(0x200000F8)  /* idle/sleep timer (TIM16 counts it up)             */
#define g_liquid_pct    FW_U8(0x200000FD)   /* remaining-liquid % from g_usage_ms                 */
#define ram_0102_b      FW_U8(0x20000102)   /* cleared on charger unplug (user not in module)    */
#define ram_0104_h      FW_U16(0x20000104)  /* cleared on charger unplug (user not in module)    */
#define g_ui_tick_106   FW_U16(0x20000106)  /* UI counter, cleared by idle                        */
#define g_mode_ms       FW_U32(0x20000108)  /* ms since entering the current mode                */
#define g_puff_hi_ms    FW_U32(0x2000010C)  /* ms PA5 (puff) has been high (TIM16 ISR counts)    */
#define g_tap_gap_ms    FW_U16(0x20000110)  /* ms since the last tap while EV_TAP_WINDOW (TIM16)  */
#define g_tap_count     FW_U8(0x20000112)   /* taps counted with the switch OFF                  */
#define g_tap_combo     FW_U8(0x20000113)   /* 1 = >= 3 taps seen (combo), cleared after 3 s     */
#define g_usage_ms      FW_U32(0x20000114)  /* lifetime heating time, ms (config page word 1)    */
#define g_coil_a_puffs  FW_U16(0x20000118)  /* single-coil alternation counters                  */
#define g_coil_b_puffs  FW_U16(0x2000011A)
#define g_lowv_ms       FW_U8(0x2000011C)   /* consecutive firing ms with battery < 3150 mV      */
#define g_batt_pct      FW_U16(0x2000011E)  /* displayed battery % (only moves slowly)           */
#define g_batt_pct_b    FW_U8(0x2000011E)   /* ... low byte (the 7-segment code reads a byte)     */
#define g_batt_pct_now  FW_U16(0x20000120)  /* battery % from the ladder, latest                 */
#define g_drain_acc     FW_U32(0x20000124)  /* fired ms since last displayed-% decrement         */
#define g_drain_step    FW_U32(0x20000128)  /* fired ms per 1 % decrement (7000 at boot)         */
#define g_charge_acc    FW_U32(0x2000012C)  /* charging ms (+10 per 20 ms poll) since last +1 %   */
#define g_charge_step   FW_U32(0x20000130)  /* charging ms per 1 % increment (36000 at boot)     */
#define g_resample_i    FW_U16(0x20000134)  /* loop counter of the 10-sample battery re-read     */
#define g_batt_mv       FW_U32(0x20000138)  /* battery mV, mean of 8 vdd_mv() samples            */
#define g_coil_check    FW_U32(0x20000140)  /* last coil_check() result: 0 / 800 / 9999          */
#define g_heater_pct    FW_U16(0x20000144)  /* last PWM duty from const_power_pct                 */
#define g_ui_14a        FW_U16(0x2000014A)  /* UI animation counters (display module)             */
#define g_ui_14e        FW_U16(0x2000014E)
#define g_ui_150        FW_U16(0x20000150)
#define g_ui_152        FW_U8(0x20000152)
#define g_ui_154        FW_U16(0x20000154)
#define g_ui_156        FW_U8(0x20000156)
#define g_ui_158        FW_U16(0x20000158)
#define g_ui_15a        FW_U16(0x2000015A)
#define g_ui_15c        FW_U32(0x2000015C)
#define g_ui_160        FW_U16(0x20000160)
#define g_ui_state      FW_U8(0x20000164)   /* screen selector passed to ui_dispatch fn_08001fb0 (BD0085 0x16A) */
#define g_ui_16c        FW_U16(0x2000016C)  /* cleared on switch-zone change (BD0085 0x172)       */
#define g_batt_mv_fire  FW_U32(0x20000170)  /* g_batt_mv latched at puff start (BD0085 0x164)     */
#define g_ui_178        FW_U16(0x20000178)
#define g_ui_17c        FW_U8(0x2000017C)   /* 1 = "show switch/charge" flag for the UI           */
#define g_off_drawn     FW_U8(0x2000017D)   /* 1 = OFF screen drawn since entering idle           */
#define g_awd_thr       FW_U32(0x20000224)  /* VDD-sag analog-watchdog threshold (adc_init)       */
#define g_flat_fire_ms  FW_U32(0x2000022C)  /* ms fired while displayed % == 0; >= 60000 blocks (BD0085 0x220) */
#define g_off_colour    FW_U8(0x20000230)   /* switch moved to OFF from: 1 = HIGH, 2 = LOW (UI)  */
#define g_sw_zone       FW_U8(0x20000231)   /* PA2 coarse zone 1/2/3 (BD0085 0x224)               */
#define g_sw_zone_prev  FW_U8(0x20000232)

/* 2-digit 7-segment display state (new vs BD0085), multiplexed from the TIM1 10 kHz ISR */
#define g_seg           ((volatile uint8_t *)0x20000BEC)  /* [0] = SEG_* state, [1..6] = outputs */
#define SEG_STATE       0   /* 0 off, 1 error code "01"/"04", 2 battery %, 3 battery % blinking dot, 4 boot animation, >= 5 locked */
#define SEG_HUND_A      1   /* "1" of 100 (two segment drivers) */
#define SEG_HUND_B      2
#define SEG_ONES        3   /* 7-segment pattern, units digit */
#define SEG_TENS        4   /* 7-segment pattern, tens digit  */
#define SEG_DOT         5   /* indicator ("%" / charge)       */
#define SEG_BOOST       6   /* indicator: switch in LOW (dual coil) */
#define g_seg_ms        FW_U16(0x20000BF4)  /* ms in the current 7-seg state, wraps at 5000 */
#define g_bcd_tens      FW_U8(0x2000018D)   /* bcd_split outputs */
#define g_bcd_ones      FW_U8(0x2000018E)

/* ---- g_flags (0x200000CC) ---------------------------------------------------------------- */
#define FL_TICK_1MS      (1u << 0)  /* TIM16 1 ms tick: each mode runs one step per tick         */
#define FL_WAIT_RELEASE  (1u << 1)  /* PA5 must go low before the next puff may fire             */
#define FL_CHARGING      (1u << 2)  /* charger present (PF3 or PF0 low): no firing, % counts up  */
#define FL_CHG_LATCH     (1u << 4)  /* charger_poll edge detector                                 */
#define FL_ADC_DUE       (1u << 5)  /* app_main: take one battery sample + 7-seg step             */
#define FL_20MS          (1u << 6)  /* app_main: IWDG refresh + charger_poll                      */
#define FL_SCREEN_TL     (1u << 7)  /* idle "after puff / after switch" screen timeline running  */

/* ---- g_ev (0x200000E8) ------------------------------------------------------------------- */
#define EV_WOKE          (1u << 0)
#define EV_PUFF_ARMED    (1u << 1)
#define EV_TAP_WINDOW    (1u << 2)
#define EV_SW_CHANGED4   (1u << 4)
#define EV_COIL_B        (1u << 6)
#define EV_SW_CHANGED    (1u << 7)

/* ---- g_fault (0x200000EC) ---------------------------------------------------------------- */
#define NT_SHORT         (1u << 0)
#define NT_OPEN          (1u << 1)
#define NT_LOWBAT        (1u << 2)
#define NT_BOOT          (1u << 3)
#define NT_EMPTY         (1u << 4)
#define NT_CUTOFF        (1u << 5)

/* ---- g_sys (0x200000F0) ------------------------------------------------------------------ */
#define SYS_RESAMPLE_WAKE (1u << 2)
#define SYS_RESAMPLE_CHG (1u << 3)
#define SYS_RESAMPLE_SW  (1u << 4)
#define SYS_CHG_DONE_SCR (1u << 5)

enum fw_mode { MODE_IDLE = 0, MODE_FIRE = 1, MODE_NOTIFY = 2 };
enum sw_pos  { SW_OFF = 0, SW_HIGH = 1, SW_LOW = 2 };
#define SW_ADC_LOW       300
#define SW_ADC_HIGH      1000
#define SW_DEBOUNCE      50
#define SW_ZONE_SPLIT    200

#define BATT_FULL_MV         4200u
#define BATT_FULL_PCT        90
#define SLEEP_AFTER_MS       20000u
#define SLEEP_AFTER_OFF_MS   1600u      /* BD0085: 3000 */

/* ---- ARMCC runtime division (asm, pure): r0 = quotient, r1 = remainder ------------------ */
uint64_t __rt_uidivmod(uint32_t n, uint32_t d);     /* d == 0 -> q = 0xFFFFFFFF, r = n */
uint64_t __rt_idivmod(int32_t n, int32_t d);

/* ---- this module (modes.c) --------------------------------------------------------------- */
void     fn_08006a00(void);                 /* mode_idle */
void     fn_08000dd0(void);                 /* switch_poll */
void     fn_08000ae4(int unused);           /* charger_poll (app_main passes 1) */
void     fn_080020c0(void);                 /* mode_notify */
void     fn_08006028(void);                 /* tap_detect */
void     fn_0800115c(void);                 /* charge_pins_drive */
void     fn_08002030(void);                 /* charge_pins_release */
uint8_t  fn_08000abc(int mv);               /* batt_pct_from_mv */
void     fn_08006244(void);                 /* seg_task (7-segment state machine, 1 ms) */
void     fn_08006190(int value, int on);    /* seg_show_number */
void     fn_08006220(int on);               /* seg_fill */
void     fn_080065e4(int on);               /* seg_boost_dot */
uint32_t vdd_mv(void);
uint32_t switch_adc_avg(void);
void     cfg_blank_check(void);
void     cfg_erase_page(void);
void     cfg_program(void);
void     cfg_verify(void);
void     cfg_save(uint32_t usage_ms);
uint32_t cfg_load(void);

/* ---- fire.c ------------------------------------------------------------------------------ */
void     fn_08005510(void);                 /* mode_fire */
int      fn_08005f44(void);                 /* prefire_check: 1 = may fire */
uint32_t fn_08000974(void);                 /* coil_check: 0 short / 800 ok / 9999 open */
uint16_t fn_080006bc(uint32_t slot);        /* adc_trimmed_mean */
int      fn_08006840(void);                 /* lowv_guard: 0 = cut off */
void     fn_08007990(void);                 /* fire_time_weight */
uint8_t  fn_08000d28(int target_mv, int batt_mv);   /* const_power_pct */
void     heater_a_set_pct(int pct);
void     heater_b_set_pct(int pct);
void     fn_08002718(uint32_t ccr);         /* tim3_ccr3_set */
void     fn_08002724(uint32_t ccr);         /* tim3_ccr4_set */
void     fn_08005d84(void);                 /* heaters_off */
void     fn_0800046c(void);                 /* adc_init */
void     fn_080026bc(uint32_t ch, uint32_t high, uint32_t low, uint32_t it);  /* adc_awd_config */
void     fn_0800085c(void *hdma);           /* ADC_DMAHalfConvCplt */
void     fn_08007590(void);                 /* tim3_pwm_init */
void     HAL_ADC_ConvHalfCpltCallback(void *h);
void     HAL_ADC_LevelOutOfWindowCallback(void *h);

/* ---- external (other modules / HAL clones), precise as far as known ---------------------- */
void     delay_loop(uint32_t n);            /* n x delay_unit */
void     Error_Handler(void);
void     bcd_split(uint32_t v);             /* digits -> 0x2000018A..0x2000018E */
uint8_t  liquid_remaining_pct(uint32_t usage_ms);  /* 100 - (usage - 80000) / 27000, 0 when <= 0 */
void     fn_08001fb0(uint8_t state);        /* ui_dispatch: 0 -> 7-seg battery, 1 -> fn_08004f70, 4 -> fn_08001678 */
void     fn_08004f30(void);                 /* home screen: switch colour + 7-seg battery, or all off */
void     fn_08001c10(void);                 /* fire animation step */
void     fn_08001de4(void);                 /* post-puff screen step */
void     fn_0800120c(void);                 /* charging animation step */
void     fn_08001950(void);                 /* idle home animation step */
void     fn_08007148(void);                 /* enter_sleep (STOP), returns after wake */
void     fn_080054f4(uint8_t r, uint8_t g, uint8_t b);  /* RGB LED colour (0x20000782..784) */
void     fn_08006120(uint8_t r, uint8_t g, uint8_t b);  /* 2nd RGB LED: clears 0x20000785..787 */
void     fn_08006610(uint8_t state, int restart);       /* 7-seg state (kept if current >= 5) */
void     fn_08006174(void);                 /* 7-seg outputs [1..6] off */
void     fn_080011fe(void);                 /* RGB LED off */
void     fn_0800160c(uint8_t sw_pos, int level);  /* RGB LED in the switch colour (level > 0) or off */
void     fn_08001fec(uint8_t sw_pos, int level);  /* 2nd RGB LED (no effect: callee ignores its args) */
void     fn_080018cc(uint8_t pct, int level);     /* liquid % on the display */
int      fn_08004b84(void *htim);           /* HAL_TIM_PWM_Init */
