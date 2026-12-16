/*
 * fw_ram.h -- the stock firmware's SRAM variables, at their fixed addresses.
 *
 * The asm in src/fw.S addresses these absolutely, so C replacements must use the very same
 * locations. Everything is declared volatile: the stock code (ARMCC, low optimisation) re-loads
 * each variable on every use and several are shared with ISRs, so this keeps C behaviour
 * (and the equivalence tests in tools/equiv.py) aligned with the original.
 *
 * Layout (from the ARMCC scatter table at 0x08006B20):
 *   0x20000000..0x200000FF  .data  (initialised from 0x08006B40; 0x000-0x0BF = SRAM vector copy)
 *   0x20000100..0x200007A7  .bss   (zeroed); the top of it is the stack (SP starts at 0x200007A8)
 *   0x20000800..            free -- new C code's .data/.bss go here (see link.ld, RAMC)
 *
 * Names ending in an underscore, and ram_XXX names, are not yet understood; rename them when
 * you learn what they are (grep the address in src/fw.S: e.g. "0x200001c5").
 */
#pragma once
#include <stdint.h>

#define FW_U8(a)   (*(volatile uint8_t  *)(a))
#define FW_U16(a)  (*(volatile uint16_t *)(a))
#define FW_U32(a)  (*(volatile uint32_t *)(a))
#define FW_PTR(T, a) ((T *)(a))

/* ---- HAL globals (.data) ---------------------------------------------------------------- */
#define uwTick              FW_U32(0x200000C0)   /* ms counter, HAL_IncTick */
#define uwTickPrio          FW_U32(0x200000C4)
#define uwTickFreq          FW_U32(0x200000C8)
#define SystemCoreClock     FW_U32(0x200000CC)   /* 8 MHz at reset, 48 MHz after clock config */

/* ---- misc system ------------------------------------------------------------------------ */
#define g_reset_cause       FW_U32(0x200000D0)   /* RCC_CSR high byte at boot */
#define ram_0d9             FW_U8 (0x200000D9)   /* adc_conv_done */

/* ---- heater (TIM1, PA1 = coil A / CH4, PB6 = coil B / CH3) ------------------------------- */
#define g_heater_arr        FW_U16(0x200000DA)   /* TIM1 ARR cache (2 kHz period) */
#define ram_0dc             FW_U16(0x200000DC)   /* heater_off writes */
#define g_target_a_mv       FW_U16(0x200000DE)   /* RMS target coil A, init 3500 */
#define g_target_b_mv       FW_U16(0x200000E0)   /* RMS target coil B, init 3500 */
#define g_set_a_mv          FW_U16(0x200000E2)   /* current setpoint coil A, init 3500 */
#define g_set_b_mv          FW_U16(0x200000E4)   /* current setpoint coil B, init 3500 */
#define ram_0e8             FW_U16(0x200000E8)   /* HAL_GPIO_EXTI_Callback */

/* ---- LED (TIM3 1 kHz; PA6 = ch1, PA5 = ch2, PA4 = ch3; common anode) --------------------- */
#define g_led_arr           FW_U16(0x200000EE)   /* TIM3 ARR cache */
#define ram_0f0             FW_U8 (0x200000F0)   /* = low byte of g_led_breath_max (really a u16) */
#define g_led_mode          FW_U8 (0x200000F2)   /* enum led_mode (include/led.h); >=4 timed, >=8 stock leaves TIM3 alone */
#define g_led_timer         FW_U16(0x200000F4)   /* 25 Hz ticks spent in the current timed mode */
#define g_led_duration      FW_U16(0x200000F6)   /* timed-mode length in 25 Hz ticks (duration_ms / 40) */
#define ram_0f8             FW_U32(0x200000F8)   /* = g_led_breath_level */
#define ram_0fc             FW_U8 (0x200000FC)   /* = g_led_breath_rising */
#define FW_I32(a)           (*(volatile int32_t *)(a))
#define g_led_breath_max    FW_U16(0x200000F0)   /* breathing peak level, init 220 (duty = level^2) */
#define g_led_breath_level  FW_I32(0x200000F8)   /* breathing level 0..g_led_breath_max (signed) */
#define g_led_breath_rising FW_U8 (0x200000FC)   /* breathing direction: 1 up, 0 down; init 1 */

/* ---- USART ISR state -------------------------------------------------------------------- */
#define ram_0fe             FW_U8 (0x200000FE)   /* = g_usart_storm_resets */
#define g_usart_irq_count   FW_U8 (0x200000FD)   /* USART1 IRQs this 10 ms window; app_main zeroes it at 100 Hz, >100 -> re-init USART */
#define g_usart_storm_resets FW_U8(0x200000FE)   /* times the storm guard re-initialised USART1 (never read) */

/* ---- HAL handles (.bss) -- layouts follow the Puya/STM32 HAL ----------------------------- */
#define FW_pFlash           ((void *)0x20000100)
#define FW_htim1            ((void *)0x20000118)
#define FW_h_irq2           ((void *)0x20000158)
#define FW_hiwdg            ((void *)0x2000016C)
#define FW_hadc             ((void *)0x20000178)
#define FW_adc_chconf       ((void *)0x200001B8)
#define FW_hdma_adc         ((void *)0x2000020C)
#define FW_hlptim           ((void *)0x20000250)
#define FW_htim3            ((void *)0x20000300)
#define FW_huart1           ((void *)0x20000358)

/* ---- system flags / counters ------------------------------------------------------------ */
#define g_events            FW_U8 (0x200001C4)   /* SysTick event bits: 0 1kHz,1 200Hz,2 100Hz,3 25Hz,4 10Hz,5 1Hz,6 10s */
#define g_mode              FW_U8 (0x200001C5)   /* bit5: 1 = dual coil (dock byte 2) */
#define g_fault_latch       FW_U8 (0x200001C6)   /* set-only, reply byte 5 */
#define ram_1c7             FW_U8 (0x200001C7)   /* charge / EXTI */
#define ram_1ce             FW_U16(0x200001CE)   /* SysTick divider */
#define g_pa12_edge_count   FW_U8 (0x200001C7)   /* alias of ram_1c7: ++ per PA12 (draw sensor) EXTI, cleared by charge_poll */
#define g_systick_div       FW_U16(0x200001CE)   /* alias of ram_1ce: ms divider, 2..10000 then back to 1 */
#define g_last_exti_pin     FW_U16(0x200000E8)   /* alias of ram_0e8: pin mask of the last EXTI callback */
#define g_sleep_counter     FW_U16(0x200001D0)   /* 1 Hz; > 1 -> enter_sleep() */
#define ram_1d2             FW_U16(0x200001D2)
#define ram_1d4             FW_U16(0x200001D4)   /* draw timer? */
#define g_usage_counter     FW_U32(0x200001D8)   /* total draw time, 0.1 s units, saved at 0x0800F000 */
#define g_adc_dma           FW_PTR(volatile uint16_t, 0x200001DC)  /* [4 rounds][Vref, PA7, PA0] */
#define g_adc_avg           FW_PTR(volatile uint8_t,  0x200001F4)  /* adc_median4: 6-byte records */

/* ---- fire / draw state ------------------------------------------------------------------ */
#define g_fire_state        FW_U8 (0x20000260)
#define ram_261             FW_U8 (0x20000261)   /* draw / charging flags */
#define ram_262             FW_U8 (0x20000262)
#define ram_263             FW_U8 (0x20000263)
#define ram_264             FW_U16(0x20000264)
#define ram_268             FW_U16(0x20000268)

/* ---- battery gauge ---------------------------------------------------------------------- */
#define ram_26c             FW_U8 (0x2000026C)
#define ram_26d             FW_U8 (0x2000026D)
#define ram_26e             FW_U8 (0x2000026E)
#define g_batt_pct          FW_U8 (0x2000026F)   /* reply byte 3 */
#define ram_270             FW_U8 (0x20000270)
#define g_usage_pct         FW_U8 (0x20000271)   /* reply byte 4 */
#define g_batt_mv           FW_U16(0x20000272)   /* 4914000 / Vref raw */
#define ram_274             FW_U16(0x20000274)   /* resting battery mV? */
#define ram_276             FW_U16(0x20000276)
#define ram_278             FW_U32(0x20000278)
#define ram_27c             FW_U32(0x2000027C)
#define g_cfg_ram           FW_PTR(volatile uint32_t, 0x20000280)  /* config page image */

/* Aliases for the battery block above (src/power.c). The block is one struct in the stock
 * code, based at 0x2000026C: flags, two charger debounce counters, shown/instant %, mV, the
 * ADC-watchdog threshold and two "coulomb" accumulators. */
#define g_gauge_flags       FW_U8 (0x2000026C)   /* = ram_26c: GAUGE_* bits, see power.c */
#define g_chg_lo_count      FW_U8 (0x2000026D)   /* = ram_26d: PF1-low samples (0..4), 3 = charger in */
#define g_chg_hi_count      FW_U8 (0x2000026E)   /* = ram_26e: PF1-high samples (0..6), 5 = charger out */
#define g_batt_pct_now      FW_U8 (0x20000270)   /* = ram_270: batt_pct_from_mv(g_batt_mv), 0..100 step 5 */
#define g_awd_high_raw      FW_U16(0x20000276)   /* = ram_276: ADC watchdog high threshold (Vref counts) */
#define g_gauge_dis_acc     FW_U32(0x20000278)   /* = ram_278: draw time since last % step down, 0.1 s */
#define g_gauge_chg_acc     FW_U32(0x2000027C)   /* = ram_27c: charge time since last % step up (+100 / 0.1 s) */
#define g_lowbatt_count     FW_U8 (0x200000D9)   /* = ram_0d9: adc_conv_done low-voltage trip counter */
#define g_adc_snap          FW_PTR(volatile uint16_t, 0x200001F4)  /* = g_adc_avg as u16[4][3]: copy of g_adc_dma */
#define g_cfg_magic0        FW_U32(0x20000280)   /* cfg image word 0: 0x55AA55AA when written */
#define g_cfg_usage         FW_U32(0x20000284)   /* cfg image word 1: usage counter to save */
#define g_cfg_magic1        FW_U32(0x20000288)   /* cfg image word 2: 0x12345678 */
#define g_cfg_rd            FW_PTR(volatile uint32_t, 0x2000028C)  /* cfg_load: copy of flash words 0..2 */

/* ---- dock link (comms block at 0x20000340, UART handle at +0x18) ------------------------- */
#define g_comms             FW_U8 (0x20000340)   /* bit2 inhibit, bit3 link up */
#define ram_342             FW_U8 (0x20000342)   /* = g_rx_idx */
#define g_dfu_7f_run        FW_U8 (0x20000341)   /* consecutive 0x7F bytes (6 -> erase boot marker, reset) */
#define g_rx_idx            FW_U8 (0x20000342)   /* poll frame write index, 0 = waiting for 0xC5 */
#define g_tx_buf            FW_PTR(volatile uint8_t, 0x20000343)   /* 10-byte reply */
#define g_rx_buf            FW_PTR(volatile uint8_t, 0x2000034D)   /* 6-byte poll */
#define g_status            FW_U8 (0x20000353)   /* reply byte 2 status flags */
#define ram_354             FW_U16(0x20000354)   /* = g_link_timer */
#define g_link_timer        FW_U16(0x20000354)   /* 1 kHz ticks since last valid poll; >500 -> link down */
#define g_tx_state          FW_U8 (0x20000356)
