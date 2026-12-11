/*
 * fw_app.h -- GUESSED prototypes for every application function in src/fw.S, so that C code can
 * call anything by name. Signatures marked ? are guesses.
 *
 * A module that defines or calls one of these with a precise signature must NOT see the guess:
 *     #define FW_NO_APP_PROTOS
 *     #include "fw.h"
 *     #include "mymodule.h"    // precise prototypes: own functions + what it calls
 */
#pragma once
#include <stdint.h>

void     Reset_Handler(void);  /* ? */
void     fn_080010e0(void);  /* ? */
void     fn_080010e2(void);  /* ? */
void     fn_080010e4(void);  /* ? */
void     fn_080010e6(void);  /* ? */
void     fn_080010e8(void);  /* ? */
void     Default_Handler(void);  /* ? shared by WWDG_IRQHandler, PVD_IRQHandler, FLASH_IRQHandler, RCC_IRQHandler, DMA */
void     main(void);  /* ? library code, xf0013mb masked */
void     ADC_COMP_IRQHandler(void);  /* ? */
void     ADC_Enable(void);  /* ? library code, xf0013mb masked */
void     ADC_DMAConvCplt(void);  /* ? library code, xf0013mb masked */
void     ADC_DMAHalfConvCplt(void);  /* ? library code, xf0013mb masked */
void     fn_0800130c(void);  /* ? */
void     ADC_Disable(void);  /* ? library code, xf0013mb masked */
void     ADC_DelayFromClock_(void);  /* ? library code, xf0013mb exact */
void     adc_init(void);  /* ? ADC1 ch0 (PA0) + ch12 (VREFINT), VREFEN, circular DMA into 0x200001C4; handle 0x */
void     battery_mv(void);  /* ? battery mV = 4914000 / raw VREFINT (VDD = raw cell) */
void     dfu_erase_boot_marker(void);  /* ? library code, xf0013mb masked */
void     lptim_wake_init(void);  /* ? library code, xf0013mb masked */
void     pb6_gesture_task(void);  /* ? PB6 (bootloader UART pad "TX2") service gesture: 5 assertions > 400 ms erase the */
void     tim3_gpio_init(void);  /* ? GPIO + TIM3 10 kHz time base */
void     pa3_enable_write(void);  /* ? PA3 open-drain active-low enable / power gate */
void     heater_duty_from_ratio(void);  /* ? library code, xf0013mb masked */
void     input_debounce(void);  /* ? event-flag bit 4 handler */
void     DMA1_Channel1_IRQHandler(void);  /* ? */
void     DMA_SetConfig(void);  /* ? library code, xf0013mb exact */
void     delay_loop(void);  /* ? library code, bd0053 masked */
void     coil_check(void);  /* ? open/short coil detector: briefly drives the coil, averages 4 ADC samples; err5  */
void     EXTI0_1_IRQHandler(void);  /* ? */
void     EXTI2_3_IRQHandler(void);  /* ? */
void     EXTI4_15_IRQHandler(void);  /* ? */
void     fn_08001f48(void);  /* ? */
void     FLASH_Program_Page_(void);  /* ? library code, xf0013mb masked */
void     fn_08001ff0(void);  /* ? */
void     fn_08001ffa(void);  /* ? */
void     fn_08001ffc(void);  /* ? */
void     fn_08001ffe(void);  /* ? */
void     FLASH_Program_Word_(void);  /* ? library code, xf0013mb masked */
void     FLASH_SectorErase_(void);  /* ? library code, xf0013mb exact */
void     FLASH_WaitForLastOperation(void);  /* ? library code, xf0013mb masked */
void     reset_cause_capture(void);  /* ? library code, xf0013mb exact */
void     fn_0800274c(void);  /* ? */
void     fn_080031cc(void);  /* ? */
void     fn_0800323c(void);  /* ? */
void     fn_0800323e(void);  /* ? */
void     fn_08003d3c(void);  /* ? */
void     fn_08003d3e(void);  /* ? */
void     hal_irq2_irqhandler(void);  /* ? library code, xf0013mb exact */
void     fn_08003dba(void);  /* ? */
void     hal_syscfg_4498(void);  /* ? library code, xf0013mb exact */
void     fn_08003e2c(void);  /* ? */
void     fn_08003e2e(void);  /* ? */
void     fn_08003eb8(void);  /* ? */
void     fn_08003eba(void);  /* ? */
void     fn_08003ebc(void);  /* ? */
void     fn_08003ee8(void);  /* ? */
void     fn_08003f28(void);  /* ? */
void     fn_080040f2(void);  /* ? */
void     fn_08004290(void);  /* ? */
void     fn_08004292(void);  /* ? */
void     fn_08004294(void);  /* ? */
void     gesture_dispatch_(void);  /* ? calls pb6_gesture_task off the main state machine */
void     fn_080043b4(void);  /* ? */
void     HardFault_Handler(void);  /* ? */
void     iwdg_init(void);  /* ? library code, xf0013mb masked */
void     iwdg_init_sleep(void);  /* ? library code, xf0013mb masked */
void     pb5_exti_init(void);  /* ? PB5 draw sensor: EXTI rising, re-armed on wake */
void     fire_state_machine(void);  /* ? main state machine (event bit 1): PB5 draw -> coil_check -> heater_compute_duty  */
void     fn_080046fc(void);  /* ? */
void     LPTIM1_IRQHandler(void);  /* ? */
void     fn_08004768(void);  /* ? */
void     fn_080047c0(void);  /* ? */
void     iwdg_task(void);  /* ? event bit 2: IWDG refresh */
void     NMI_Handler(void);  /* ? */
void     NVIC_SetPriority_(void);  /* ? library code, xf0013mb exact */
void     heater_compute_duty(void);  /* ? constant-power duty = (ARR/100) x f(setpoint, batt mV), LUT 1000*sqrt(1-i/100) a */
void     heater_off(void);  /* ? explicit heater off (CCR4 = ARR) */
void     heater_set_duty(void);  /* ? TIM1 CCR4 = ARR - v (PA1, idle-high P-FET: v = 0 is off) */
void     heater_tim1_init(void);  /* ? TIM1 CH4 PWM1 on PA1 (AF13), ~3000 Hz from SystemCoreClock, MOE; handle 0x200001 */
void     fn_08004ba8(void);  /* ? */
void     PendSV_Handler(void);  /* ? */
void     gpio_init(void);  /* ? GPIO clocks + pins */
void     cfg_load(void);  /* ? library code, xf0013mb masked */
void     RCC_GetHSIFreq_(void);  /* ? library code, xf0013mb masked */
void     RTC_IRQHandler(void);  /* ? */
void     gpio_park_a_(void);  /* ? library code, xf0013mb masked */
void     gpio_park_b_(void);  /* ? library code, xf0013mb masked */
void     SVC_Handler(void);  /* ? */
void     fn_08004e38(void);  /* ? */
void     SystemClock_Config(void);  /* ? library code, xf0013mb masked */
void     SystemClock_Config_sleep(void);  /* ? library code, xf0013mb masked */
void     board_init(void);  /* ? clocks, IWDG (0x64 ~ 98.6 ms), gpio_init, heater TIM1, TIM3, ADC, PB5 EXTI, PA3  */
void     SysTick_Handler(void);  /* ? */
void     enter_sleep(void);  /* ? sleep entry (event bit 5 counter -> bit 7): LPTIM wake timer, IWDG re-init for s */
void     SystemInit(void);  /* ? library code, xf0013mb exact */
void     TIM1_BRK_UP_TRG_COM_IRQHandler(void);  /* ? */
void     TIM3_IRQHandler(void);  /* ? */
void     TIM_Base_SetConfig(void);  /* ? library code, xf0013mb exact */
void     TIM_CCxChannelCmd(void);  /* ? library code, xf0013mb exact */
void     TIM_OC1_SetConfig(void);  /* ? library code, xf0013mb exact */
void     TIM_OC2_SetConfig(void);  /* ? library code, xf0013mb exact */
void     TIM_OC3_SetConfig(void);  /* ? library code, xf0013mb exact */
void     TIM_OC4_SetConfig(void);  /* ? library code, xf0013mb exact */
void     delay_unit(void);  /* ? library code, xf0013mb exact */
void     fn_08005614(void);  /* ? */
void     adc_sort_average(void);  /* ? sorts the samples and averages the middle two */
void     usage_pct(void);  /* ? library code, xf0013mb masked */
void     app_main(void);  /* ? event-flag dispatcher on byte 0x200001AC (bits 0..7), never returns */
