/*
 * fw_app.h -- GUESSED prototypes for every application function in src/fw.S, so that C code can
 * call anything by name. Signatures marked ? are guesses from the board notes.
 *
 * A module that defines or calls one of these with a precise signature must NOT see the guess:
 *     #define FW_NO_APP_PROTOS
 *     #include "fw.h"          // register map, HAL prototypes, SRAM variables
 *     #include "mymodule.h"    // its own precise prototypes (own functions + what it calls)
 * fw.h includes this file unless FW_NO_APP_PROTOS is defined.
 */
#pragma once
#include <stdint.h>
/* ---- application and remaining functions (asm or C, same names either way) ---------------- */
void     Reset_Handler(void);
void     Default_Handler(void);
void     main(void);
void     adc_init(void);
void     ADC_COMP_IRQHandler(void);
void     fn_08000454(void);  /* ? */
void     ADC_DMAConvCplt(void);  /* ? library code, masked match with bd0053 */
void     ADC_DMAError(void);  /* ? library code, masked match with bd0053 */
void     ADC_DMAHalfConvCplt(void);  /* ? */
void     fn_08000572(void);  /* ? */
void     fn_08000600(void);  /* ? */
void     fn_0800067c(void);  /* ? */
void     fn_080006ba(void);  /* ? */
void     nvm_program_page(uint32_t addr, const uint32_t *data);   /* ? */
void     fn_0800070c(void);  /* ? */
void     fn_0800073c(void);  /* ? */
void     fn_0800075e(void);  /* ? */
void     draw_icon(int x, int y, int which);                    /* ? */
void     draw_digit(int x, int y, int digit, uint32_t rgb888);    /* ? */
void     batt_sample_task(void);  /* ? every 8 loops: IWDG refresh, battery_read (samples < 2400 mV discarded), average */
void     draw_number(int x, int y, int value, uint32_t rgb888);   /* ? */
uint32_t batt_pct_from_mv(uint32_t mv);                /* ? */
void     ui_battery_screen(void);  /* ? UI state 8: battery-% screen from the mV ladders at 0x080091A0 */
void     pod_power_task(void);  /* ? asserts PA6, waits 50 ticks, needs ch9 > 2400 mV for 50 consecutive ticks, re-as */
void     ui_housekeeping(void);  /* ? per-loop UI bookkeeping */
void     session_task(void);  /* ? largest function (1888 B): pod power on/off, nvm load/save, mV thresholds 1500/3 */
void     button_task(void);  /* ? PA0 polled each loop; press/hold thresholds 5/10/13 ticks */
uint32_t ch9_read(void);                                /* ? millivolts-scaled ch9 */
void     fn_08001bb4(void);  /* ? */
void     lcd_clear(void);   /* ? */
void     batt_gauge_update(void);  /* ? battery gauge % with hysteresis (NVM pct decremented/incremented here), timers 3 */
void     fn_08002104(void);  /* ? */
void     fn_080022d0(void);  /* ? */
void     DMA1_Channel1_IRQHandler(void);
void     DMA1_Channel2_3_IRQHandler(void);
void     DMA_SetConfig(void);  /* ? library code, exact match with bd0053 */
void     delay_loop(uint32_t n);
void     pod_power_off(void);
void     bl_on(void);
void     EXTI0_1_IRQHandler(void);
void     EXTI2_3_IRQHandler(void);
void     EXTI4_15_IRQHandler(void);
void     pod_power_on(void);
void     ui_state2(void);  /* ? UI state 2: fill-only screen, bl_on, timing 750/5000 */
void     FLASH_Program_Page_(void);  /* ? library code, masked match with bd0053 */
void     FLASH_Program_Word_(void);  /* ? library code, masked match with bd0053 */
void     FLASH_PageErase_(void);  /* ? library code, exact match with bd0053 */
void     FLASH_SectorErase_(void);  /* ? library code, exact match with bd0053 */
void     FLASH_WaitForLastOperation(void);  /* ? library code, masked match with bd0053 */
void     fn_0800278c(void);  /* ? */
void     fn_08002840(void);  /* ? */
void     fn_080028c4(void);  /* ? */
void     reset_cause_capture(void);
uint16_t rgb888_to_565(uint32_t rgb888);                     /* ? */
void     fill_rect(int x, int y, int w, int h, uint32_t rgb888);   /* ? */
void     adc_calibrate(void);   /* ? */
void     HAL_ADC_MspDeInit(void);  /* ? weak stub */
void     HAL_LPTIM_AutoReloadMatchCallback_(void);  /* ? weak stub (the only callback HAL_LPTIM_IRQHandler calls) */
void     HAL_LPTIM_MspInit(void);  /* ? weak stub */
void     HAL_MspInit(void);  /* ? weak stub */
void     fn_080048b2(void);  /* ? */
void     HAL_SPI_MspDeInit(void);  /* ? weak stub */
void     fn_08004b38(void);  /* ? */
void     fn_08004ce0(void);  /* ? */
void     fn_08004ce2(void);  /* ? */
void     fn_08004ea8(void);  /* ? */
void     fn_080050f4(void);  /* ? */
void     fn_080050f6(void);  /* ? */
void     HAL_SYSCFG_4498_(void);  /* ? library code, exact match with bd0053 */
void     fn_08005154(void);  /* ? */
void     fn_08005156(void);  /* ? */
void     HAL_TIM_Base_MspDeInit(void);  /* ? weak stub */
void     fn_08005246(void);  /* ? */
void     fn_08005410(void);  /* ? */
void     fn_08005412(void);  /* ? */
void     fn_0800567c(void);  /* ? */
void     fn_08005890(void);  /* ? */
void     HardFault_Handler(void);
void     iwdg_init(void);
void     lcd_cmd(uint8_t cmd);
void     lcd_data(uint8_t data);
void     fn_08005b24(void);  /* ? */
void     spi_enable(SPI_TypeDef *spi);
uint32_t spi_busy(SPI_TypeDef *spi);
uint32_t spi_txe(SPI_TypeDef *spi);
void     spi_send(SPI_TypeDef *spi, uint8_t b);
void     LPTIM1_IRQHandler(void);
void     lptim_init(void);
void     gpio_lowpower_exti(void);
void     NMI_Handler(void);
void     NVIC_SetPriority_(void);  /* ? library code, exact match with bd0053 */
void     lcd_init(void);
void     ui_state1(void);  /* ? UI state 1: three-colour bar screen (0xD6B8/0x8A6B8/0x1076B8) */
void     fn_08006584(void);  /* ? */
void     fn_080065ac(void);  /* ? */
void     fn_080065e4(void);  /* ? */
void     PendSV_Handler(void);
void     gpio_init(void);
void     ui_state4_boot(void);  /* ? UI state 4: initial state at boot; drops PB0/PF1 low, reads a pin */
void     nvm_write(void);
void     nvm_format(void);
void     nvm_load(const uint32_t *rec);   /* ? */
void     nvm_find_latest(void);
void     RCC_GetHSIFreq_(void);  /* ? library code, masked match with bd0053 */
void     fn_08006c00(void);  /* ? */
void     fn_08006c10(void);  /* ? */
void     fn_08006c2a(void);  /* ? */
void     fn_08006c44(void);  /* ? */
void     lcd_fill_dma(void);   /* ? */
void     fn_08006cd0(void);  /* ? */
void     fn_08006d20(void);  /* ? */
void     spi2_init(void);
void     fn_08006d9c(void);  /* ? */
void     fn_08006dc4(void);  /* ? */
void     fn_08006dd2(void);  /* ? */
void     fn_08006de0(void);  /* ? */
void     fn_08006e60(void);  /* ? */
void     fn_08006ec8(void);  /* ? */
void     fn_08006f56(void);  /* ? */
void     SPI_WaitFlagStateUntilTimeout_(void);  /* ? HAL_GetTick + SystemCoreClock based wait (order vs 0x08007094 unverified) */
void     SPI_WaitFifoStateUntilTimeout_(void);  /* ? HAL_GetTick + SystemCoreClock based wait (order vs 0x08006FC0 unverified) */
void     SVC_Handler(void);
void     ui_state7(void);  /* ? UI state 7: timed screen (tick/250, tick/25 phases) */
void     ui_home(void);  /* ? UI state 0 (1456 B): home screen; owns the sleep decision (idle_ctr >= 1900 or h */
void     fn_080079e0(void);  /* ? */
void     SystemClock_Config(void);
void     clock_to_hsi(void);
void     clocks_init(void);
void     SysTick_Handler(void);
void     enter_stop(void);
void     SystemInit(void);
void     spi1_init(void);
void     TIM16_IRQHandler(void);
void     tim16_init(void);
void     TIM17_IRQHandler(void);
void     tim17_init(void);
void     TIM1_BRK_UP_TRG_COM_IRQHandler(void);
void     TIM_Base_SetConfig(void);  /* ? library code, exact match with bd0053 */
void     pod_link_task(void);  /* ? 3-state, from the 10 kHz TIM17 tick: builds the 7-byte 80 C5 .. sum8 00 reply at */
void     uart_rx_mode(void);
void     uart_tx_mode(void);
void     fn_08008492(void);  /* ? */
void     UART_DMAAbortOnError(void);  /* ? library code, masked match with xf0013mb */
void     UART_EndRxTransfer(void);  /* ? library code, exact match with xf0013mb */
void     UART_EndTransmit_IT(void);  /* ? library code, masked match with xf0013mb */
void     uart2_init(void);
void     UART_Receive_IT(void);  /* ? */
void     UART_SetConfig(void);  /* ? library code, masked match with xf0013mb */
void     UART_Transmit_IT(void);  /* ? */
void     USART2_IRQHandler(void);
void     uart_rearm_rx(void);
void     delay_inner(uint32_t n);   /* ? */
uint32_t battery_read(void);                            /* millivolts */
void     lcd_write_cmd(uint8_t cmd);
void     lcd_write_data(uint8_t data);
void     app_main(void);                              /* never returns */
