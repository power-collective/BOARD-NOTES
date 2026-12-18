/*
 * sys_b.h -- XD0011 (N32G031) module sys_b: main loop, STOP sleep + wake, watchdogs, delays,
 * tick helpers, button debounce, charger/battery polls, usage record load/save, software
 * 3-wire LCD ID read, chunked SPI-NOR DMA read.  Implementation: src/mainloop.c.
 *
 * The C functions keep the stock symbol names (fnm1_<addr>), because the remaining asm calls
 * them by those names. The descriptive names (tools/proposed_sys_b.txt) are aliases below.
 */
#pragma once
#include <stdint.h>
#include "fw_ram.h"

/* ---------------- named RAM (addresses as in fw_ram.h; see tools/notes_sys_b.md) -------------- */
#define g_wake_reason      FW_U8 (0x20000000)  /* EXTI ISRs: 1 MIC PA3, 2 CHRG PB1, 3 button PA7       */
#define g_ui_screen        FW_U8 (0x20000006)  /* UI screen index into ui_screen_table (0..14)          */
#define g_tick_req         FW_U16(0x20000008)  /* set to 1 every tick, consumed by tick_req_poll        */
#define g_chg_disp_div     FW_U16(0x2000000C)  /* charge-complete debounce (batt_charge_display_poll)   */
#define g_anim_ticks       FW_U16(0x2000000E)  /* free-running tick counter (UI animation pacing)       */
#define g_chg_shown        FW_U8 (0x20000011)  /* 1 = charging level is being shown                    */
#define g_chg_level        FW_U8 (0x20000012)  /* charging animation level (0..6)                      */
#define g_chg_anim_div     FW_U16(0x20000014)  /* charging animation divider (450 calls)                */
#define g_chg_full_div     FW_U16(0x20000016)  /* not-charging low-batt blink divider (500 calls)       */
#define g_flags19          FW_U8 (0x20000019)
#define g_flags1a          FW_U8 (0x2000001A)
#define g_flags1b          FW_U8 (0x2000001B)
#define g_flags1c          FW_U8 (0x2000001C)
#define g_flags1d          FW_U8 (0x2000001D)
#define g_chg_anim_ctr     FW_U8 (0x20000026)
#define g_chg_anim_pace    FW_U8 (0x20000027)
#define g_chg_on           FW_U8 (0x2000002D)  /* 1 = charger CHRG (PB1) debounced active             */
#define g_chg_debounce     FW_U16(0x2000002E)
#define g_juice_blink      FW_U16(0x20000032)
#define g_meas4            FW_U32(0x20000044)  /* meas_sample4 result                                  */
#define g_wdt_loop_stall   FW_U16(0x20000050)  /* ++ every slow tick, main loop clears (fnm1_08001418) */
#define g_wdt_tick_stall   FW_U32(0x20000054)  /* ++ every main pass, slow tick clears (fnm1_0800140c) */
#define g_heater_req       FW_U16(0x2000005E)
#define g_lcd_power_ms     FW_U16(0x2000006A)  /* saturating ms counter (ui_ms_counter_tick)           */
#define g_delay_ms         FW_U32(0x20000070)  /* wait_ms countdown                                    */
#define g_xr_nchunks       FW_U32(0x2000008C)
#define g_xr_chunk         FW_U32(0x20000094)
#define g_xr_rest          FW_U32(0x20000098)
#define g_xr_9c            FW_U32(0x2000009C)
#define g_xr_addr          FW_U32(0x200000A8)
#define g_coil1_ohm        FW_F32(0x20000100)
#define g_coil2_ohm        FW_F32(0x20000104)
#define g_batt_level       FW_U8 (0x20000110)  /* battery level 0..6 (batt_level_from_volts)           */
#define g_juice_level      FW_U8 (0x20000112)
#define g_fire_ms          FW_U16(0x20000114)  /* slow ticks while firing (10 s cutoff in the ISR)     */
#define g_ram118           FW_U16(0x20000118)
#define g_idle             FW_U16(0x2000011A)  /* slow ticks since activity (sleep > 500)              */
#define g_ram120           FW_U32(0x20000120)
#define g_batt_volts       FW_F32(0x2000012C)
#define g_usage            FW_U32(0x20000134)  /* usage record (SPI NOR 0x3FF000, LE u32 + 0xBB tag)  */
#define g_usage_saved      FW_U32(0x20000138)
#define g_mode140          FW_U8 (0x20000140)
#define g_mode141          FW_U8 (0x20000141)
#define g_mode142          FW_U8 (0x20000142)
#define g_fire_accum       FW_U16(0x20000148)
#define g_batt_pct         FW_U8 (0x2000010D)  /* battery percent 0..100                               */
#define g_lock_cd          FW_U8 (0x200000CD)  /* non-zero: locked / special mode (no sleep, no polls) */
#define g_batt_req         FW_U8 (0x200000DA)  /* set every 4th ISR -> batt_poll measures              */
#define g_pct_req          FW_U8 (0x200000DB)  /* set every tick  -> batt_percent_update               */
#define g_ram0dc           FW_U8 (0x200000DC)
#define g_btn_state        FW_U8 (0x200000DE)  /* button state machine 0..4                            */
#define g_btn_press        FW_U16(0x200000E0)
#define g_btn_release      FW_U16(0x200000E2)
#define g_btn_clicks       FW_U8 (0x200000F0)
#define g_btn_click_new    FW_U8 (0x200000F2)
#define g_btn_click_gap    FW_U16(0x200000F4)
#define g_lcd_variant      FW_U8 (0x200000F6)  /* 0 = ID 33 30 25 on both 04h and D3h, 1 = otherwise    */
#define g_lcd_id0          FW_U8 (0x200000F7)  /* 3 ID bytes read by lcd_sw_read_id                     */
#define g_lcd_id1          FW_U8 (0x200000F8)
#define g_lcd_id2          FW_U8 (0x200000F9)
#define g_linebuf          FW_PTR(uint8_t, 0x20000158)           /* 2 KB LCD line buffer               */
#define g_xflash_spi_init  0x20000D68                            /* SPI_InitType used for SPI2         */

/* ---------------- descriptive aliases of the own functions ----------------------------------- */
#define usage_save_poll           fnm1_0800417c
#define usage_load                fnm1_08004628
#define ui_draw_home              fnm1_08004684
#define flag1a_bit5_clear         fnm1_0800470c
#define xflash_read_chunked       fnm1_0800472c
#define lcd_sw_read_byte          fnm1_08004a30
#define tick_req_set              fnm1_08004bac
#define fire_power_setup          fnm1_08004bb8
#define lcd_linebuf_fill          fnm1_08004bc0
#define fire_try_start            fnm1_08004e84
#define xflash_dma_read           fnm1_0800506c
#define charger_poll              fnm1_08005228
#define ui_dispatch               fnm1_08005374
#define btn_cancel_flag1b5        fnm1_080053b0
#define batt_poll                 fnm1_08005930
#define batt_percent_update       fnm1_08005954
#define lcd_sw_write_cmd          fnm1_08005ab0
#define xflash_wait_idle          fnm1_08005b84
#define batt_level_from_volts     fnm1_08005bb0
#define fire_accum_toggle_poll    fnm1_080061a8
#define flag1c_bit4_set           fnm1_0800620c
#define chg_level_step            fnm1_08006354
#define sys_sleep                 fnm1_08006904
#define tick_req_poll             fnm1_08006c48
#define sys_main                  fnm1_08006ca0
#define lcd_detect_variant        fnm1_08006e14
#define batt_charge_display_poll  fnm1_08006eb4
#define lcd_sw_read_id            fnm1_0800715c
#define lcd_sda_input             fnm1_0800756c
#define lcd_sda_output            fnm1_08007594
#define batt_req_set              fnm1_080075bc
#define pct_req_set               fnm1_080075c8
#define mode142_update            fnm1_080075f0
#define button_debounce_tick      fnm1_08007618
#define flag1c_bit3_set           fnm1_080078e4
#define anim_tick_count           fnm1_08007ae8

/* ---------------- own functions (stock symbol names) ----------------------------------------- */
__attribute__((noinline)) void SVC_Handler(void);
__attribute__((noinline)) void SysTick_Handler(void);
__attribute__((noinline)) void swd_pins_init(void);
__attribute__((noinline)) void wdt_check_loop_stall(void);
__attribute__((noinline)) void wdt_check_tick_stall(void);
__attribute__((noinline)) void meas_sample4(void);
__attribute__((noinline)) void wait_ms(uint32_t ms);
__attribute__((noinline)) void delay_loop(uint32_t n);
__attribute__((noinline)) void wait_ms_tick(void);
__attribute__((noinline)) void ui_ms_counter_tick(void);
__attribute__((noinline)) void flag7f_bit7_set(uint32_t on);
__attribute__((noinline)) void fnm1_0800417c(void);
__attribute__((noinline)) void fnm1_08004628(void);
__attribute__((noinline)) void fnm1_08004684(void);
__attribute__((noinline)) void fnm1_0800470c(void);
__attribute__((noinline)) void fnm1_0800472c(uint32_t buf, uint32_t addr, uint32_t len);
__attribute__((noinline)) uint32_t fnm1_08004a30(void);
__attribute__((noinline)) void fnm1_08004bac(uint32_t v);
__attribute__((noinline)) void fnm1_08004bb8(void);
__attribute__((noinline)) void fnm1_08004bc0(uint32_t color);
__attribute__((noinline)) void fnm1_08004e84(void);
__attribute__((noinline)) void fnm1_0800506c(uint32_t addr, uint32_t buf, uint32_t len);
__attribute__((noinline)) void fnm1_08005228(void);
__attribute__((noinline)) void fnm1_08005374(void);
__attribute__((noinline)) void fnm1_080053b0(void);
__attribute__((noinline)) void fnm1_08005930(void);
__attribute__((noinline)) void fnm1_08005954(void);
__attribute__((noinline)) void fnm1_08005ab0(uint32_t b);
__attribute__((noinline)) uint32_t fnm1_08005b84(void);
__attribute__((noinline)) void fnm1_08005bb0(void);
__attribute__((noinline)) void fnm1_080061a8(void);
__attribute__((noinline)) void fnm1_0800620c(uint32_t on);
__attribute__((noinline)) void fnm1_08006354(void);
__attribute__((noinline)) void fnm1_08006904(void);
__attribute__((noinline)) void fnm1_08006c48(void);
__attribute__((noinline)) void fnm1_08006ca0(void);
__attribute__((noinline)) void fnm1_08006e14(void);
__attribute__((noinline)) void fnm1_08006eb4(void);
__attribute__((noinline)) void fnm1_0800715c(uint32_t cmd);
__attribute__((noinline)) void fnm1_0800756c(void);
__attribute__((noinline)) void fnm1_08007594(void);
__attribute__((noinline)) void fnm1_080075bc(uint32_t v);
__attribute__((noinline)) void fnm1_080075c8(uint32_t v);
__attribute__((noinline)) void fnm1_080075f0(void);
__attribute__((noinline)) void fnm1_08007618(void);
__attribute__((noinline)) void fnm1_080078e4(uint32_t on);
__attribute__((noinline)) void fnm1_08007ae8(void);

/* ---------------- other modules (stock asm or their C replacements) -------------------------- */
/* sys_a */
extern void fnm1_08000eb8(void);            /* battery ADC poll                                       */
extern void fnm1_08000f64(void);            /* battery init (reads volts, level)                     */
extern void fnm1_080013c0(void);            /* 0x20000154 = 0 before STOP                             */
extern void fnm1_080013cc(void);
extern void fnm1_080013f4(void);            /* 0x20000027 = 0                                         */
extern void fnm1_08001400(void);            /* 0x20000026 = 0                                         */
extern void fnm1_08001418(void);            /* wdt feed (loop side): 0x20000050 = 0                   */
extern int  fnm1_08001664(void);            /* juice level from the usage record                     */
extern void fnm1_08001338(uint32_t lvl);    /* charge level icon                                     */
extern void fnm1_08001df0(uint32_t n);      /* short CPU delay                                       */
extern void fnm1_08001e04(uint32_t pct);    /* charging screen percent                               */
extern void fnm1_08002224(void);            /* STOP wake sources (EXTI)                              */
extern uint32_t fnm1_08002e90(void *gpio, uint32_t pin);   /* GPIO input bit                         */
extern void fnm1_08003a6c(void);            /* draw / fire poll                                      */
extern void fnm1_080036b0(void);            /* battery check after measurement                        */
extern float fnm1_08003750(void);           /* coil 1 resistance (ohm)                                */
extern float fnm1_080038bc(void);           /* coil 2 resistance (ohm)                                */
extern void clock_config(uint32_t hz, uint32_t src);
extern int  heater_is_busy(void);
extern void fnm1_08001570(void);            /* after wake: EXTI lines off                            */
/* fire / power */
extern void fnm1_08001424(void);
extern void fnm1_08001544(void);
extern void fnm1_080015dc(void);            /* heater shut-down (coil fault)                          */
extern void fnm1_080023a8(void);            /* TIM3 CH1 (backlight PA6) = 0, 0x62 = 0                 */
extern void fnm1_08003e74(void);
extern void fnm1_08004c20(void);            /* park pins for STOP                                     */
extern void fnm1_080056b4(void);            /* TIM6 tick init (clock, base, NVIC)                    */
extern void fnm1_08006228(void);
extern void pwm_init(void);
extern void adc_start(void);
extern void chg_enable(void);
/* ui */
extern void fnm1_08005e80(void);            /* board GPIO init                                       */
extern void fnm1_080020ac(uint32_t lvl);    /* battery icon                                          */
extern void fnm1_08002f8c(void);
extern void lcd_power_state_reset(void);
extern void batt_update_empty_flag(void);
extern void (*const ui_screen_table[])(void);
/* lcd / flash */
extern void fnm1_08001ff0(uint32_t on);
extern void fnm1_0800324c(void);            /* LCD power-up / reset                                  */
extern void fnm1_08002a00(void);            /* LCD controller init                                   */
extern void fnm1_0800369c(void);
extern void fnm1_0800515c(void);            /* usage record write-back                               */
extern void fnm1_080065c4(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void *img);
extern uint32_t fnm1_08002edc(void);        /* SPI2 busy                                              */
extern void fnm1_08007900(void);
extern void lcd_draw_xflash(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t addr);
extern void flash_read(volatile void *buf, uint32_t addr, uint32_t len);
extern void flash_spi_init(void);
extern void lcd_spi_init(void);
extern void flash_dma_read_end(void);
extern void xflash_dma_setup(uint32_t buf, uint32_t len, uint32_t dir);
extern void spi2_xfer(uint32_t b);
extern uint32_t filter_trimmed_mean_u32(uint32_t *v, uint32_t n);
/* ROM tables (global labels in fw_m1.S) */
extern const uint32_t Lm1_08007e50[];
extern const uint32_t Lm1_08007e88[];
extern const uint8_t Lm1_080090b4[];
extern const uint8_t Lm1_08008ed4[];
