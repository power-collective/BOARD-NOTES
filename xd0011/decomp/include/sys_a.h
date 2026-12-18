/* sys_a.h -- types, RAM/MMIO views and prototypes for src/sys_a_tick_irq.c
 * (XD0011 module sys_a: TIM6 time base, EXTI handlers + STOP wake sources, MIC/fire state machine,
 *  charger-status debounce, coil-resistance measurement, LCD panel init, clock_config, small UI
 *  helpers). Names = tools/proposed_sys_a.txt. See tools/notes_sys_a.md. */
#pragma once
#include <stdint.h>
#include "fw_ram.h"

/* ARMCC (stock compiler) layout of the StdPeriph init structs whose members are enums: ARMCC makes
 * small enums one byte, gcc makes them int. Pass these (cast) to the stock NVIC_Init /
 * EXTI_InitPeripheral. */
typedef struct { uint8_t irq, prio, cmd; } sa_nvic_init_t;                  /* NVIC_InitType  (3 bytes) */
typedef struct { uint32_t line; uint8_t mode, trigger, cmd; } sa_exti_init_t; /* EXTI_InitType (8 bytes) */

/* ---- MMIO read directly by this module (width = stock access width) ---- */
#define SA_GPIOA_PID    FW_U32(0x40010810)   /* GPIOA input data: bit3 = PA3 MIC (high = draw)          */
#define SA_GPIOB_PID    FW_U32(0x40010C10)   /* GPIOB input data: bit1 = PB1 charger CHRG (low = charging) */
#define SA_SPI2_STS16   FW_U16(0x40014408)   /* SPI2 STS (halfword), bit7 = BUSY                         */
#define SA_RCC_CTRL     FW_U32(0x40021000)   /* RCC CTRL, bit25 = PLLRDF                                 */

/* ---- RAM (absolute stock addresses) ---- */
#define g_wake_reason      FW_U8 (0x20000000)  /* 1 = PA3 MIC (EXTI3), 2 = PB1 CHRG (EXTI1), 3 = PA7 button (EXTI7) */
#define g_ui_screen        FW_U8 (0x20000006)  /* UI screen / state request (0xB = 10 s cutoff screen)   */
#define g_flags19          FW_U8 (0x20000019)  /* b1 draw fault, b4 heater on, b5 fire active          */
#define g_flags1a          FW_U8 (0x2000001A)  /* b2 slow-tick event, b4 puff latched, b5 5-event flag, b6 PB1 high */
#define g_flags1b          FW_U8 (0x2000001B)  /* b0 charging (PB1 low, debounced), b2, b6 low-voltage flag */
#define g_flags1c          FW_U8 (0x2000001C)  /* b0 asleep (STOP) -> EXTI3 records wake reason 1, b6   */
#define g_chg_low_cnt      FW_U16(0x2000001E)  /* PB1 debounce: consecutive slow ticks low              */
#define g_chg_high_cnt     FW_U16(0x20000020)  /* PB1 debounce: consecutive slow ticks high             */
#define g_chg_evt_cnt      FW_U16(0x20000022)  /* debounced PB1 high->low edges in the current window   */
#define g_chg_window       FW_U16(0x20000024)  /* slow ticks since the window started (>1000 closes it) */
#define g_anim_frame       FW_U8 (0x20000026)  /* animation frame index                                  */
#define g_anim_pace        FW_U8 (0x20000027)  /* slow ticks since the last animation frame             */
#define g_tick_cnt_2a      FW_U16(0x2000002A)  /* free-running 1 ms counter (fnm1_08002f7c)              */
#define g_ram_02d          FW_U8 (0x2000002D)
#define g_adc_a            FW_U16(0x20000034)  /* ADC sample (adc_batt_raw)                              */
#define g_adc_b            FW_U16(0x20000036)  /* ADC sample (adc_coil_raw)                              */
#define g_adc_c            FW_U16(0x20000038)  /* ADC sample pushed into the ring at 0x20000D58         */
#define g_adc_ring_idx     FW_U8 (0x2000003C)
#define g_adc_ring         FW_PTR(volatile uint16_t, 0x20000D58) /* u16[8] */
#define g_tick_count       FW_U16(0x2000004E)  /* free-running 1 ms tick counter                         */
#define g_wdt_loop_stall   FW_U16(0x20000050)  /* slow ticks since the main loop fed it                  */
#define g_wdt_tick_stall   FW_U32(0x20000054)  /* main-loop passes since the slow tick fed it           */
#define g_tick_div2        FW_U8 (0x20000058)  /* TIM6 ISR /2 -> 1 ms tick                               */
#define g_tick_div4        FW_U8 (0x20000059)  /* TIM6 ISR /4 -> 2 ms task tick                          */
#define g_tick_div10       FW_U8 (0x2000005A)  /* 1 ms tick /10 -> 10 ms slow tick                       */
#define g_busy_timeout     FW_U16(0x2000005C)  /* 1 ms counter (sat. 0xFFFA), SPI/DMA busy-wait timeout */
#define g_gate_stuck_cnt   FW_U16(0x2000005E)  /* ticks with coil voltage while not firing              */
#define g_heater_busy      FW_U8 (0x20000062)
#define g_digit_10         FW_U8 (0x20000065)  /* digits of the shown number                             */
#define g_digit_1000       FW_U8 (0x20000066)
#define g_digit_100        FW_U8 (0x20000067)
#define g_digit_1          FW_U8 (0x20000068)
#define g_lcd_state        FW_U8 (0x20000069)
#define g_batt_state_cd    FW_U8 (0x200000CD)
#define g_batt_val_d0      FW_U32(0x200000D0)
#define g_postfire_hold    FW_U8 (0x200000D4)  /* 1 = in the 2 s hold-off after a puff                 */
#define g_postfire_cnt     FW_U16(0x200000D6)
#define g_batt_idle_cnt    FW_U16(0x200000D8)
#define g_panel_type       FW_U8 (0x200000F6)  /* LCD panel variant: 0, 1 (two gamma sets), 2 = none     */
#define g_ram_100          FW_U32(0x20000100)
#define g_ram_10a          FW_U16(0x2000010A)
#define g_ram_110          FW_U8 (0x20000110)
#define g_ram_111          FW_U8 (0x20000111)
#define g_fire_ticks       FW_U16(0x20000114)  /* slow ticks while firing (10 s cutoff)                  */
#define g_fire_x118        FW_U16(0x20000118)
#define g_idle_ticks       FW_U16(0x2000011A)  /* slow ticks of inactivity                               */
#define g_adc_lsb16        FW_U16(0x2000011C)  /* low half of the ADC LSB word (10 uV units)            */
#define g_vbat             FW_F32(0x2000012C)  /* volts (batt_read_volts)                                */
#define g_usage            FW_U32(0x20000134)  /* usage accumulator (juice gauge, 6 bars per 60000)      */
#define g_power_mode       FW_U8 (0x20000140)  /* 0 / non-zero: two output levels                        */
#define g_usage_x148       FW_U16(0x20000148)
#define g_mic_high_cnt     FW_U16(0x2000014A)  /* 1 ms ticks PA3 high (sat. 0xFFFA)                      */
#define g_mic_low_cnt      FW_U16(0x2000014C)  /* 1 ms ticks PA3 low  (sat. 0xFFFA)                      */
#define g_evt_win          FW_U16(0x2000014E)  /* slow ticks in the 2000-tick puff window                */
#define g_glitch_win       FW_U16(0x20000150)  /* 1 ms ticks in the 120 ms glitch window                 */
#define g_glitch_cnt       FW_U16(0x20000152)  /* MIC glitches (EXTI3 edge, PA3 already low)             */
#define g_puff_cnt         FW_U16(0x20000154)  /* puffs in the current window                            */
#define g_num_buf          FW_PTR(volatile uint8_t, 0x20000158)  /* 40 x 13 RGB565 composition buffer   */
#define g_glyph_buf        FW_PTR(volatile uint8_t, 0x20000958)  /* glyph read from the SPI NOR          */
#define g_batt_v_copy      FW_U32(0x200015AC)

/* ---- own functions (stock symbol names; descriptive aliases below = proposed names) ---- */
void     fnm1_08000eb8(void);  /* batt_task_tick */
void     fnm1_08000f64(void);  /* batt_sample_volts */
void     fnm1_080012dc(volatile uint8_t *dst, uint32_t x, uint32_t y, uint32_t h, uint32_t w,
                       const volatile uint8_t *src, uint32_t stride);  /* blit_rgb565 */
void     fnm1_08001338(uint32_t idx);  /* anim_charge_tick */
void     fnm1_080013b4(void);  /* chg_screen_reset */
void     fnm1_080013c0(void);  /* puff_cnt_clear */
void     fnm1_080013cc(void);  /* heater_state_clear */
void     fnm1_080013f4(void);  /* anim_pace_clear */
void     fnm1_08001400(void);  /* anim_frame_clear */
void     fnm1_0800140c(void);  /* wdt_feed_tick_side */
void     fnm1_08001418(void);  /* wdt_feed_loop_side */
void     fnm1_08001608(void);  /* adc_ring_push */
uint8_t  fnm1_08001664(void);  /* juice_bars */
void     draw_exti_init(void);  /* 08001694 (XD0007 name; here it is PA0 = unrouted pin) */
void     fnm1_080018cc(uint32_t v);  /* number_split_digits */
void     fnm1_08001df0(uint32_t n);  /* spi_delay */
void     fnm1_08001e04(uint32_t v);  /* draw_percent */
void     EXTI0_1_IRQHandler(void);
void     EXTI2_3_IRQHandler(void);
void     fnm1_08002224(void);  /* sleep_wake_sources_init */
void     fnm1_080023f4(void);  /* gate_stuck_watchdog */
void     draw_glitch_window_tick(void);
void     draw_event_window_tick(void);
void     fnm1_080024d8(void);  /* lcd_panel_regs_init */
void     fnm1_08002a00(void);  /* lcd_power_on */
uint32_t fnm1_08002edc(void);  /* spi2_is_busy */
int      heater_is_busy(void);
void     HardFault_Handler(void);
void     fnm1_08002f6c(void);  /* anim_pace_tick */
void     fnm1_08002f7c(void);  /* ms_counter_2a_tick */
void     LPTIM_TIM6_IRQHandler(void);
void     fnm1_0800369c(void);  /* lcd_clear */
void     fnm1_080036b0(void);  /* vbat_low_check */
void     fnm1_0800371c(void);  /* mic_glitch_sample */
float    fnm1_08003750(void);  /* coil_measure_ohms_1 */
float    fnm1_080038bc(void);  /* coil_measure_ohms_2 */
void     fnm1_08003a28(void);  /* mic_count_tick */
void     fnm1_08003a6c(void);  /* mic_fire_poll */
void     NMI_Handler(void);
void     fnm1_08003c84(void);  /* anim_fire_tick */
void     fnm1_08003d68(void);  /* chg_debounce_tick */
void     clock_config(uint32_t sysclk_hz, uint32_t src);
void     PendSV_Handler(void);

/* descriptive aliases (calls only; definitions use the stock symbol so REPLACES/equiv.py match) */
#define batt_task_tick           fnm1_08000eb8
#define batt_sample_volts        fnm1_08000f64
#define blit_rgb565              fnm1_080012dc
#define anim_charge_tick           fnm1_08001338
#define chg_screen_reset           fnm1_080013b4
#define puff_cnt_clear           fnm1_080013c0
#define heater_state_clear       fnm1_080013cc
#define anim_pace_clear          fnm1_080013f4
#define anim_frame_clear         fnm1_08001400
#define wdt_feed_tick_side       fnm1_0800140c
#define wdt_feed_loop_side       fnm1_08001418
#define adc_ring_push            fnm1_08001608
#define juice_bars               fnm1_08001664
#define number_split_digits      fnm1_080018cc
#define spi_delay                fnm1_08001df0
#define draw_percent             fnm1_08001e04
#define sleep_wake_sources_init  fnm1_08002224
#define gate_stuck_watchdog      fnm1_080023f4
#define lcd_panel_regs_init      fnm1_080024d8
#define lcd_power_on             fnm1_08002a00
#define spi2_is_busy             fnm1_08002edc
#define anim_pace_tick           fnm1_08002f6c
#define ms_counter_2a_tick       fnm1_08002f7c
#define lcd_clear                fnm1_0800369c
#define vbat_low_check           fnm1_080036b0
#define mic_glitch_sample        fnm1_0800371c
#define coil_measure_ohms_1      fnm1_08003750
#define coil_measure_ohms_2      fnm1_080038bc
#define mic_count_tick           fnm1_08003a28
#define mic_fire_poll            fnm1_08003a6c
#define anim_fire_tick           fnm1_08003c84
#define chg_debounce_tick        fnm1_08003d68

/* ---- functions of other modules / library (stock asm or their C replacements) ---- */
extern void     fnm1_08001224(void);                 /* battery state update (power)                    */
extern void     fnm1_080075f0(void);
extern void     wait_ms(uint32_t ms);                /* busy-wait on the 1 ms tick                      */
extern float    batt_read_volts(void);               /* (double)u32@0x20000120 / 100000.0               */
extern void     fnm1_08005bb0(void);
extern void     lcd_draw_xflash(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t addr);
extern void     lcd_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
extern void     fnm1_08004bc0(uint32_t v);           /* fill 0x20000158[0x800] with RGB565 colour (BE) */
extern void     fnm1_0800472c(volatile uint8_t *dst, uint32_t xflash_addr, uint32_t len); /* SPI NOR read */
extern void     fnm1_08006600(uint32_t x, uint32_t y, uint32_t w, uint32_t h, volatile uint8_t *buf); /* LCD blit RAM */
extern void     fnm1_080034ac(uint32_t cmd);         /* LCD: write command byte                         */
extern void     fnm1_080034cc(uint32_t data);        /* LCD: write data byte                            */
extern void     fnm1_08004684(void);                 /* redraw home screen (juice bars etc.)            */
extern void     fnm1_08004be8(uint32_t duty);        /* heater gate 1 on at duty (coil measurement)     */
extern void     fnm1_08004c04(uint32_t duty);        /* heater gate 2 on at duty                        */
extern void     heater_off_quiet(void);
extern void     fnm1_0800651c(void);                 /* heater gate 2 off                               */
extern uint32_t filter_trimmed_mean_u16(volatile uint16_t *v, uint32_t n);
extern float    fnm1_08000274(float a, float b);     /* MicroLIB __aeabi_fdiv (a / b), unnamed in fw_m1.S */
extern float    __aeabi_fsub(float a, float b);
extern void     fnm1_08004e84(void);                 /* fire start                                      */
extern void     fnm1_08003e74(void);
extern void     fnm1_080015dc(void);                 /* fire stop                                       */
extern void     delay_loop(uint32_t n);
extern void     fnm1_08007618(void);
extern void     fnm1_080078e4(uint32_t v);
extern void     fnm1_0800620c(uint32_t v);
extern void     fnm1_080075bc(uint32_t v);           /* 0x200000DA = v (2 ms task request)              */
extern void     wait_ms_tick(void);
extern void     ui_ms_counter_tick(void);
extern void     fnm1_08007ae8(void);
extern void     flag7f_bit7_set(uint32_t on);
extern void     fnm1_08004bac(uint32_t v);
extern void     fnm1_080075c8(uint32_t v);
extern void     ui_enter_screen(void);
extern void     wdt_check_loop_stall(void);
extern void     fnm1_08006860(void);
extern void     fnm1_08003c4c(void) __attribute__((noreturn));  /* NVIC_SystemReset (CMSIS, out of line, copy 1) */
extern void     fnm1_08003c68(void) __attribute__((noreturn));  /* NVIC_SystemReset (CMSIS, out of line, copy 2) */
/* MicroLIB __aeabi_uidivmod (stock): quotient in r0, remainder in r1 = low/high word of a u64 */
extern unsigned long long __aeabi_uidivmod_q(uint32_t n, uint32_t d) __asm__("__aeabi_uidivmod");
