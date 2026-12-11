/*
 * system.h -- BD0099 pod: main loop event flags, system-level RAM, precise prototypes for
 * src/system.c and for the non-HAL functions it calls (external, other modules / HAL in asm).
 * Include after fw.h with FW_NO_APP_PROTOS defined.
 */
#pragma once
#include <stdint.h>
#include "fw.h"

/* ---- bits of g_events (0x200001AC) --------------------------------------------------------
 * Bits 0..6 are set by SysTick_Handler() (1 kHz) and consumed by app_main(); bit 7 is the
 * "stay in STOP" flag of enter_sleep(). d = 1 ms divider g_tick_div after its increment. */
#define EV_TICK     0x01u   /* every tick              -> (only cleared)                    */
#define EV_200HZ    0x02u   /* d % 5    == 0           -> fire_state_machine()              */
#define EV_100HZ    0x04u   /* d % 10   == 2           -> iwdg_task() + IWDG refresh        */
#define EV_25HZ     0x08u   /* d % 40   == 3           -> (only cleared)                    */
#define EV_10HZ     0x10u   /* d % 100  == 5           -> input_debounce() (PA2 dock sense) */
#define EV_1HZ      0x20u   /* d % 1000 == 999         -> idle-seconds counter, sleep       */
#define EV_10S      0x40u   /* d reaches 10000, d = 1  -> cleared only while docked         */
#define EV_SLEEP    0x80u   /* set: enter_sleep() keeps re-entering STOP; EXTI wake clears  */

/* ---- system RAM block at 0x200001AC (fw_ram.h names them ram_01xx) ------------------------ */
#define g_sys_flags      FW_U8(0x200001AD)    /* bit1 cleared by input_debounce, bit2 cleared by enter_sleep */
#define g_pb5_edges      FW_U8(0x200001AF)    /* PB5 rising edges (EXTI4_15), for the lockout gesture */
#define g_pb5_low_ticks  FW_U8(0x200001B0)    /* 10 ms ticks PB5 low; 50 (0.5 s) resets the guards */
#define g_lock_window    FW_U16(0x200001B2)   /* 10 ms ticks since the edge window opened */
#define g_draw_hold      FW_U16(0x200001B4)   /* 10 ms ticks of continuous PB5 high (draw) */
#define g_tick_div       FW_U16(0x200001B6)   /* SysTick divider 1..10000 */
#define g_idle_secs      FW_U16(0x200001B8)   /* seconds without activity; > 5 -> sleep */
#define g_ram_01ba       FW_U16(0x200001BA)   /* = 3780 at boot (read by coil_check) */
#define g_usage_counter  FW_U32(0x200001C0)   /* cfg_load() result */
#define g_reset_cause    FW_U32(0x200000D0)   /* RCC_CSR[31:24] at boot */
#define g_power_base     FW_U16(0x200000DE)   /* power level chosen by fn_08005614 (3000/3100/3350) */
#define g_last_exti_pin  FW_U16(0x200000E4)   /* last pin mask seen by HAL_GPIO_EXTI_Callback */

/* 0x20000238 block (fire module's state; read here) */
#define g_fire_state     FW_U8(0x20000238)    /* != 0 enables the power-level change on a link class change */
#define g_locked         FW_U8(0x20000239)    /* draw lockout: PB5 does not fire/wake; cleared on dock */
#define g_ram_023c       FW_U16(0x2000023C)
#define g_ram_0240       FW_U16(0x20000240)   /* > 0: send link code 7 when the line comes up */

/* 0x20000244 block */
#define g_pwr_flags      FW_U8(0x20000244)    /* bit1 = docked/charging (PA2 low), bit2 = TIM1 update seen */
#define g_dock_low_cnt   FW_U8(0x20000245)    /* input_debounce: PA2-low ticks (sat. 5) */
#define g_dock_high_cnt  FW_U8(0x20000246)    /* input_debounce: PA2-high ticks (sat. 6) */
#define g_usage_pct      FW_U8(0x20000247)
#define g_batt_mv        FW_U16(0x20000248)   /* battery mV (battery_mv) */
#define g_awd_high_raw   FW_U16(0x2000024E)   /* ADC watchdog high threshold (VREFINT raw) */

/* ---- PB6/PB7 one-wire link state, 0x200002D4 (driven by TIM3 at 10 kHz) ------------------- */
#define g_link_flags     FW_U8(0x200002D4)    /* LF_* below */
#define g_link_ack       FW_U8(0x200002D5)    /* 1 after a TX data pulse was released */
#define g_link_class     FW_U8(0x200002D6)    /* last RX data class (1 short / 2 medium) */
#define g_link_ram_02d7  FW_U8(0x200002D7)    /* zeroed by link_send, otherwise unused */
#define g_link_state     FW_U8(0x200002D8)    /* RX or TX state 0..6 */
#define g_link_code      FW_U8(0x200002D9)    /* TX code 1..8 (pulse = code x 10 ms, 7 -> 70 ms) */
#define g_link_long_cnt  FW_U8(0x200002DA)    /* consecutive RX frames with a > 40 ms data pulse */
#define g_link_holdoff   FW_U16(0x200002DC)   /* 100 ms ticks until the next docked heartbeat */
#define g_link_high      FW_U16(0x200002DE)   /* 0.1 ms ticks PB6 high (sat. 5005) */
#define g_link_low       FW_U16(0x200002E0)   /* 0.1 ms ticks PB6 low (sat. 5005) */
#define g_link_tx_len    FW_U16(0x200002E2)   /* TX data pulse length in 0.1 ms ticks */
#define LF_LINE_DEAD   0x01u   /* line was low >= 500 ms (pod off the base) */
#define LF_LINK_UP     0x02u   /* a TX was acknowledged */
#define LF_PB6         0x04u   /* PB6 level sampled this tick */
#define LF_TX          0x08u   /* transmitting (RX state machine paused) */
#define LINK_SAT       5005u   /* 500.5 ms */

/* ---- handles (fw_ram.h) -------------------------------------------------------------------- */
#define H_HAL_IRQ2     ((void *)0x20000140)  /* handle passed to the RTC-vector HAL handler */

/* ---- functions of src/system.c ------------------------------------------------------------ */
int      main(void);
void     app_main(void);
void     board_init(void);
void     gpio_init(void);
void     tim3_gpio_init(void);
void     pb5_exti_init(void);
void     enter_sleep(void);
void     fn_08004e38(uint32_t code);           /* link_send: start a TX of code 1..8 */
void     fn_08005614(void);                     /* power level from link class + usage */
void     SystemClock_Config(void);
void     SystemClock_Config_sleep(void);
void     iwdg_init(uint32_t reload);
void     iwdg_init_sleep(uint32_t seconds);
void     iwdg_task(void);
void     lptim_wake_init(void);
void     reset_cause_capture(void);
void     gpio_park_a_(void);
void     gpio_park_b_(void);
void     delay_loop(uint32_t n);
void     delay_unit(void);
void     input_debounce(void);
void     pb6_gesture_task(void);
void     gesture_dispatch_(void *htim);         /* = HAL_TIM_PeriodElapsedCallback */
void     dfu_erase_boot_marker(void);
void     fn_08001f48(void);                     /* sleep: stop TIM3, PB6 both-edge wake */
void     HAL_GPIO_EXTI_Callback(uint32_t pin);
void     SysTick_Handler(void);
void     TIM1_BRK_UP_TRG_COM_IRQHandler(void);
void     TIM3_IRQHandler(void);
void     LPTIM1_IRQHandler(void);
void     RTC_IRQHandler(void);
void     DMA1_Channel1_IRQHandler(void);
void     ADC_COMP_IRQHandler(void);
void     EXTI0_1_IRQHandler(void);
void     EXTI2_3_IRQHandler(void);
void     EXTI4_15_IRQHandler(void);

/* ---- HAL in asm, not declared in fw.h ------------------------------------------------------ */
HAL_StatusTypeDef fn_08003ebc(void *htim);      /* HAL_TIM_Base_Start_IT (DIER.UIE, CEN unless trigger mode) */
HAL_StatusTypeDef fn_08003ee8(void *htim);      /* HAL_TIM_Base_Stop_IT (DIER.UIE off, CEN off if no CCxE/CCxNE) */
void     hal_irq2_irqhandler(void *h);          /* HAL handler on the RTC vector */

/* ---- EXTERNAL application functions (fire module) ------------------------------------------ */
void     fire_state_machine(void);
void     heater_tim1_init(void);
void     adc_init(void);
uint32_t cfg_load(void);                        /* usage counter from 0x0800F000, 0 if invalid */
uint8_t  usage_pct(uint32_t counter);
void     pa3_enable_write(uint32_t on);         /* PA3 open-drain: on != 0 -> low */
void     fn_08004ba8(void);                     /* sleep: TIM1 PWM stop/deinit, clock off, PA1 high */
void     fn_080046fc(void);                     /* sleep: PB5 rising-edge wake (unless g_locked) */
void     fn_08004768(uint32_t period);          /* LPTIM single shot, ARR = period << 8 (256 Hz) */
void     fn_080047c0(void);                     /* sleep: PA3, SWD park, PA2 falling-edge wake */
