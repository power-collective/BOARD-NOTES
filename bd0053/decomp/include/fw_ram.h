/*
 * fw_ram.h -- the stock BD0053_v05 firmware's SRAM variables, at their fixed addresses.
 *
 * The asm in src/fw.S addresses these absolutely, so C replacements must use the very same
 * locations. Everything is volatile: the stock code (ARMCC, low optimisation) re-loads each
 * variable on every use and several are shared with ISRs, so this keeps C behaviour (and the
 * equivalence tests in tools/equiv.py) aligned with the original.
 *
 * Layout (ARMCC scatter table at 0x08006F9C):
 *   0x20000000..0x20000223  .data  (RLE-compressed image at 0x08006FBC; only 0x0C0 and
 *                                   0x204..0x223 are non-zero: SystemCoreClock and HAL tables)
 *   0x20000224..0x20000A77  .bss   (zeroed); the top of it is the stack (SP starts at 0x20000A78)
 *   0x20000C00..            free -- new C code's .data/.bss go here (see link.ld, RAMC)
 *
 * Naming: g_* = understood, ram_XXX = not yet understood (XXX = low address bits). Add
 * variables here as you identify them; check that the address is not already defined.
 * grep the address in src/fw.S (e.g. "0x2000014d") to find every user; tools/ramscan.py lists
 * which function touches which address.
 */
#pragma once
#include <stdint.h>

#define FW_U8(a)   (*(volatile uint8_t  *)(a))
#define FW_U16(a)  (*(volatile uint16_t *)(a))
#define FW_I16(a)  (*(volatile int16_t  *)(a))
#define FW_U32(a)  (*(volatile uint32_t *)(a))
#define FW_I32(a)  (*(volatile int32_t  *)(a))
#define FW_PTR(T, a) ((T *)(a))

/* ---- HAL globals ------------------------------------------------------------------------ */
#define SystemCoreClock     FW_U32(0x200000C0)   /* 8 MHz at reset (.data), 24 MHz after clock config */
#define uwTick              FW_U32(0x20000218)   /* ms counter, HAL_IncTick from SysTick */
#define uwTickPrio          FW_U32(0x2000021C)
#define uwTickFreq          FW_U32(0x20000220)

/* ---- flags ------------------------------------------------------------------------------ */
#define g_flags             FW_U32(0x200000CC)   /* TIM16 1 kHz callback: bit0 1 ms tick, bit5 ADC sample due,
                                                    bit6 20 ms (IWDG refresh) */
#define ram_0e4             FW_U32(0x200000E4)   /* sleep flags: bit4 "stay in STOP" set by enter_sleep, cleared by
                                                    any EXTI IRQ (= wake); bit3 cleared after every wake */
#define ram_0e0             FW_U32(0x200000E0)   /* zeroed after wake (enter_sleep); never read */
#define ram_188             FW_U32(0x20000188)   /* zeroed after wake (enter_sleep); never read */
#define g_reset_cause       FW_U32(0x2000015C)   /* RCC_CSR[31:24] at the last board init; never read */
#define ram_0e8             FW_U32(0x200000E8)   /* events (EV_* in modes.h): bit0 woke, bit1 puff armed, bit2 multi-puff
                                                    window (TIM16 counts ram_10c), bit4/bit7 switch changed */
#define ram_0ec             FW_U32(0x200000EC)   /* fire faults: bit0 short, 1 open, 2 low batt, 4 empty, 5 timeout (fire.h) */

/* ---- top-level state -------------------------------------------------------------------- */
#define g_mode              FW_U8 (0x200000F0)   /* 0 idle, 1 firing, 2 notify screen (NOT charging; boot starts in 2) */
#define g_switch_pos        FW_U8 (0x200000F2)   /* 3-way switch from PA2 ADC: 0 OFF (<300), 2 MID, 1 HIGH (>1000) */
#define g_ms_counter        FW_U32(0x200000F4)   /* ++ every ms (TIM16); zeroed while PA3 is high */
#define g_puff_ms           FW_U32(0x20000108)   /* ms PA3 (puff sensor) has been high, 0 when low, max 65000 */
#define ram_10c             FW_U16(0x2000010C)   /* ms counter while ram_0e8 bit2 */
#define g_ui_tick_div       FW_U8 (0x2000013E)   /* TIM16 callback: counts 0..19 -> g_flags bit6 */
#define g_ui_state          FW_U8 (0x2000014D)   /* display sub-state 0..13, see ui dispatcher ui_tick */
#define g_adc_avg           FW_U32(0x20000130)   /* app_main: mean of the 8 ring entries at 0x20000328 */
#define g_adc_ring          FW_PTR(volatile uint32_t, 0x20000328)  /* [8], filled at g_flags bit5 */
#define g_adc_ring_idx      FW_U8 (0x20000134)

/* ---- display screens / animations (src/ui.c; all counters count 1 ms UI ticks) ----------- */
#define g_bcd               FW_PTR(volatile uint8_t, 0x200001F8)   /* [5] bcd_split: 10^4,10^3,10^2,10^1,10^0 digits */
#define g_ui_ramp_ms        FW_U16(0x20000142)   /* gauge-B breathing / power-off wipe timeline (ms or 2 ms steps) */
#define g_fire_bar_ms       FW_U16(0x20000144)   /* firing bar: 0..100 ms fade of the current gauge-A segment */
#define g_chg_breath_ms     FW_U16(0x20000146)   /* charging screen: gauge-A breathing 0..2000 ms */
#define g_fire_bar_seg      FW_U8 (0x20000148)   /* firing bar: gauge-A segment being lit, 0..13 */
#define g_ui_div            FW_U16(0x2000014E)   /* wave / fade-in animations: tick divider */
#define g_ui_level          FW_U16(0x20000150)   /* wave / fade-in animations: 0..100 (or 0..50) ramp step */
#define g_ui_phase          FW_U8 (0x20000152)   /* wave animations: which band group is moving (0..3 / 0..7) */
#define g_sweep_div         FW_U16(0x20000154)   /* icon sweep: 2 ms tick divider */
#define g_sweep_level       FW_U16(0x20000156)   /* icon sweep: 0..100 fade of the current icon group */
#define g_sweep_step        FW_U16(0x20000158)   /* icon sweep: group index (0..15 / 0..13 / 8..0) */

/* ---- operating modes (src/modes.c, bit meanings in include/modes.h) --------------------- */
#define g_switch_debounce   FW_U8 (0x200000F1)   /* switch_poll: consecutive out-of-band switch reads, acts at >50 */
#define g_liquid_level      FW_U8 (0x200000F9)   /* liquid_remaining_pct(g_usage) cached at fire start (remaining %, <=5 = empty?) */
#define g_mode_ms           FW_U32(0x20000104)   /* ms since the current mode / screen timeline started (idle wraps 60000->20000) */
#define g_puff_count        FW_U8 (0x2000010E)   /* puff_combo_poll: puffs in the current multi-puff window */
#define g_triple_puff       FW_U8 (0x2000010F)   /* 1 = 3+ short puffs seen (switch pos 0); dropped after 3 s idle */
#define g_usage             FW_U32(0x20000110)   /* accumulated heating time, loaded from the config page at boot */
#define g_boot_sample_i     FW_U16(0x20000114)   /* app_main: boot battery sampling loop index 0..9 */
#define g_drain_acc         FW_U32(0x20000120)   /* firing adds heat time; idle takes g_drain_step per 1 % */
#define g_drain_step        FW_U32(0x20000124)   /* units per displayed battery % while discharging */
#define g_charge_acc        FW_U32(0x20000128)   /* +10 per charger poll (every 20 ms while charging) */
#define g_charge_step       FW_U32(0x2000012C)   /* units per displayed battery % while charging */
#define g_batt_pct          FW_U16(0x2000011A)   /* displayed battery %, follows g_batt_pct_meas slowly */
#define g_batt_pct_meas     FW_U16(0x2000011C)   /* batt_pct_from_mv(g_adc_avg): battery % from the measured voltage */
/* firing (src/fire.c) */
#define g_coil_b_puffs      FW_U16(0x20000116)   /* puffs on PA11 (coil B) in single-coil positions; 0x114 counts PB3 */
#define g_lowbatt_ms        FW_U8 (0x20000118)   /* consecutive firing ms with g_adc_avg < 2950 mV (cut at 9) */
#define g_coil_check        FW_U32(0x20000138)   /* last pre-fire coil check: 0 short, 800 ok, 9999 open */
#define g_heater_duty       FW_U16(0x2000013C)   /* last heater duty % from heater_duty_from_ratio */

/* ---- HAL handles (.bss) -- layouts follow the Puya/STM32 HAL ----------------------------- */
#define FW_htim16           ((void *)0x20000224) /* TIM16, 1 kHz update interrupt */
#define FW_htim1            ((void *)0x20000264) /* TIM1, heater PWM CH2 (PB3) / CH4 (PA11) */
#define FW_htim1_oc         ((void *)0x200002E4) /* TIM_OC_InitTypeDef used for TIM1 channels */
#define FW_hrtc             ((void *)0x20000348) /* RTC IRQ handler's handle */
#define FW_hiwdg            ((void *)0x2000035C)
#define g_adc_dma           FW_PTR(volatile uint16_t, 0x20000368)  /* ADC DMA buffer, 16 x u16:
                                                    4 rounds of [ch12 VREFINT, ch9 PB1, ch8 PB0, ch2 PA2]:
                                                    backward scan (Init.ScanConvMode = 2 @0800034e);
                                                    switch_adc_avg averages word 3 = PA2 switch */
#define FW_hadc             ((void *)0x200003B8)
#define FW_adc_chconf       ((void *)0x200003F8) /* ADC_ChannelConfTypeDef */
#define FW_hdma_adc         ((void *)0x200005B8)
#define FW_hlptim           ((void *)0x2000064C)

/* ---- config page image (0x0800F000) ------------------------------------------------------ */
#define g_cfg_ram           FW_PTR(volatile uint32_t, 0x20000490)  /* [0] 0x55AA55AA, [1] value, [2] 0x12345678 */

/* ---- PLS916H LED array driver ----------------------------------------------------------- */
#define g_pls_cfg           FW_PTR(volatile uint8_t, 0x20000510)   /* driver defaults struct */
#define g_pls_frame         FW_PTR(volatile uint8_t, 0x20000525)   /* 144 channel brightness bytes */
#define g_pls_cfg_packed    FW_PTR(volatile uint8_t, 0x200001FD)   /* 4 packed config bytes */
#define g_pls_tx_pos        FW_U8 (0x200001F6)   /* next frame byte to send; 0 = start new frame */
#define g_pls_tx_sum        FW_U8 (0x200001F7)   /* running sum8 of the data bytes sent so far */
