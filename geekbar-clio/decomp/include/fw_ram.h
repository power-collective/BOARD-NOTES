/*
 * fw_ram.h -- the stock Geekbar Clio Platinum battery-pod firmware's SRAM variables, at their fixed
 * addresses.
 *
 * The asm in src/fw.S addresses these absolutely, so C replacements must use the very same
 * locations. Everything is volatile: the stock code (ARMCC, low optimisation) re-loads each
 * variable on every use and several are shared with ISRs, so this keeps C behaviour (and the
 * equivalence tests in tools/equiv.py) aligned with the original.
 *
 * Layout (ARMCC scatter table at 0x08009254):
 *   0x20000000..0x200006F7  .data  (RLE-compressed image at 0x08009274; 0x000..0x0BF is the vector
 *                                   table copy that main() points VTOR at)
 *   0x200006F8..0x20001B97  .bss   (zeroed) -- the Keil STACK area is the top of it, initial SP 0x20001B98
 *   0x20001B98..0x20001FFF  never touched by stock code -> new C .data/.bss (see link.ld, RAMC)
 *
 * Naming: g_* / h* = understood, ram_XXXX = not yet understood (XXXX = low 16 address bits), a trailing _
 * = uncertain. Generated from tools/ramscan.py (width = smallest access seen) plus the board notes;
 * refine as you port. grep the address in src/fw.S (e.g. "0x2000034c") to find every user.
 */
#pragma once
#include <stdint.h>

#define FW_U8(a)   (*(volatile uint8_t  *)(a))
#define FW_U16(a)  (*(volatile uint16_t *)(a))
#define FW_I16(a)  (*(volatile int16_t  *)(a))
#define FW_U32(a)  (*(volatile uint32_t *)(a))
#define FW_I32(a)  (*(volatile int32_t  *)(a))
#define FW_PTR(T, a) ((T *)(a))
#define FW_HANDLE(a) ((void *)(a))

/* ---- named variables and HAL handles ---------------------------------------------------- */
#define g_vectors_ram        FW_PTR(volatile uint32_t, 0x20000000)   /* vector table copy (VTOR points here) */
#define SystemCoreClock      FW_U32(0x200000C0)   /* 8 MHz at reset (.data), 48 MHz after SystemClock_Config */
#define g_rx_timeout         FW_U8(0x200000CA)   /* inter-byte timeout counter, reset per received byte */
#define g_rx_enable          FW_U8(0x2000016E)   /* gates the USART2 ISR so the transmitter ignores its own echo */
#define g_flags              FW_U32(0x200001CC)   /* bit1 pod connected, bit6 sleep inhibit (charger) */
#define g_hold_ctr           FW_U8(0x200001E3)   /* button hold counter; >= 11 -> sleep */
#define g_charger_flag       FW_U8(0x200001E5)   /* charger status (EXTI 11 clears it) */
#define g_reset_flags        FW_U32(0x200001F8)   /* RCC_CSR copy (reset_cause_capture); bit 29 = IWDGRSTF */
#define g_mode               FW_U8(0x200001FD)   /* user mode 0..3 (TX byte 3) */
#define g_idle_ctr           FW_U32(0x200002C0)   /* 250 Hz idle counter; >= 1900 (7.6 s) -> enter_stop */
#define g_pod_w2             FW_U32(0x200002D4)   /* pod frame bytes 2 / 3..4 */
#define g_ui_state           FW_U32(0x20000324)   /* UI state 0..8 (switch in app_main) */
#define g_batt_pct           FW_U32(0x2000034C)   /* battery gauge % (hysteresis, persisted in NVM) */
#define g_batt_pct_hi        FW_U16(0x2000034E)   /* batt_sample_task */
#define g_pod_pct            FW_U32(0x20000352)   /* pod frame byte 1 (percentage, clamped <= 100) */
#define g_batt_mv            FW_U32(0x2000036C)   /* battery millivolts (battery_read average) */
#define g_pod_id             FW_U32(0x20000374)   /* pod frame bytes 5..8 big-endian (pod identity) */
#define g_pod_level          FW_U32(0x20000378)   /* 5-step gauge from the pod frame */
#define g_display_timeout    FW_U32(0x2000037C)   /* 7000 ms at init, 40000 live */
#define g_display_timeout2   FW_U32(0x20000384)   /* 36000 / 35000 */
#define g_rect_count         FW_U32(0x2000042C)   /* fill_rect / lcd_fill_dma / 0x080028C4 bookkeeping */
#define g_rect_idx           FW_U32(0x20000434)   /* fill_rect / 0x08002840 bookkeeping */
#define g_nvm_pct            FW_U32(0x20000450)   /* NVM record field 1: battery gauge % (0..100), RAM copy */
#define g_nvm_mode           FW_U32(0x20000454)   /* NVM record field 2: user mode 0..3 (TX byte 3 to the pod) */
#define g_nvm_f3             FW_U32(0x20000458)   /* NVM record field 3 */
#define g_nvm_f4             FW_U32(0x2000045C)   /* NVM record field 4 */
#define g_nvm_f5             FW_U32(0x20000460)   /* NVM record field 5 */
#define g_nvm_f6             FW_U32(0x20000464)   /* NVM record field 6 */
#define g_nvm_slot           FW_U32(0x200004E8)   /* current NVM slot address / index (nvm_find_latest, nvm_write) */
#define g_nvm_slot2          FW_U32(0x200004EC)   /* nvm_format / nvm_find_latest */
#define uwTick               FW_U32(0x200006EC)   /* ms counter, HAL_IncTick from SysTick */
#define uwTickPrio           FW_U32(0x200006F0)
#define uwTickFreq           FW_U32(0x200006F4)
#define g_pod                FW_PTR(volatile uint8_t, 0x20000704)   /* pod struct: [6..7] power state, [8] into TX byte 4; zeroed on first valid frame */
#define g_link_stats         FW_PTR(volatile uint8_t, 0x200007B4)   /* pod link state block; [26] goes into TX byte 2 */
#define g_tx_buf             FW_PTR(volatile uint8_t, 0x200007DC)   /* battery -> pod reply: 80 C5 x mode flags sum8 00 */
#define g_rx_buf             FW_PTR(volatile uint8_t, 0x20000804)   /* USART2 receive assembly buffer */
#define g_rx_frame           FW_PTR(volatile uint8_t, 0x20000818)   /* last complete pod -> battery frame (5C .. 33) */
#define g_adc_copy           FW_PTR(volatile uint16_t, 0x20000840)   /* HAL_ADC_ConvCpltCallback copy of the ADC buffer */
#define htim1                FW_HANDLE(0x20000860)   /* TIM1 handle (clocked, otherwise dormant) */
#define htim16               FW_HANDLE(0x20000960)   /* TIM16 handle (250 Hz tick) */
#define htim17               FW_HANDLE(0x200009A0)   /* TIM17 handle (10 kHz, pod_link_task) */
#define huart2               FW_HANDLE(0x200009E0)   /* USART2 handle (pod link, 57600 8E1) */
#define hiwdg                FW_HANDLE(0x20000AC4)   /* IWDG handle (.Instance = IWDG 0x40003000) */
#define g_adc_buf            FW_PTR(volatile uint16_t, 0x20000AD0)   /* DMA circular buffer: even index = ch5 (PA5, battery), odd = ch9 (PB1) */
#define hadc                 FW_HANDLE(0x20000B20)   /* ADC handle (.Instance = ADC1 0x40012400; .DMA_Handle at +0x30 = &hdma_adc) */
#define hdma_adc             FW_HANDLE(0x20000B60)   /* DMA handle for the ADC (.Instance = DMA1_Channel1 0x40020008; .DmaBaseAddress at +0x3C = DMA1) */
#define g_rect_queue         FW_PTR(volatile uint8_t, 0x20000BE4)   /* fill_rect / lcd_fill_dma work area (rectangle queue?) */
#define hspi1                FW_HANDLE(0x20000FD4)   /* SPI1 handle (display: PB3 SCK, MOSI PB6/PB7) */
#define g_warm_record        FW_PTR(volatile uint32_t, 0x200010B0)   /* SRAM warm-restore record: +0x20 magic 0x55AA55AA .. trailer 0x12345678 (survives an IWDG reset) */
#define hdma_adc_msp_        FW_HANDLE(0x200012C0)   /* DMA handle referenced by HAL_ADC_MspInit and enter_stop */
#define hlptim               FW_HANDLE(0x20001354)   /* LPTIM1 handle */
#define h_spi2_or_dma_       FW_HANDLE(0x20001578)   /* passed to HAL_SPI_Init from spi2_init AND to HAL_DMA_IRQHandler from DMA1_Channel2_3_IRQHandler -- type unresolved */
#define hdma_spi_b_          FW_HANDLE(0x200015C8)   /* DMA handle set up in HAL_SPI_MspInit */
#define hdma_spi_a_          FW_HANDLE(0x2000160C)   /* DMA handle set up in HAL_SPI_MspInit */
#define g_lcd_param          FW_PTR(volatile uint8_t, 0x20001768)   /* LCD command parameter buffer (big-endian 16-bit pairs for CASET/RASET) */
#define g_flash_scratch      FW_U32(0x2000177C)   /* HAL_FLASH program/erase scratch */

/* ---- not yet understood (tools/ramscan.py): ram_XXXX, width = smallest access seen; users listed ---- */
#define ram_00c8      FW_U8(0x200000C8)   /* session_task */
#define ram_00c9      FW_U8(0x200000C9)   /* session_task */
#define ram_00cc      FW_U8(0x200000CC)   /* USART2_IRQHandler app_main session_task */
#define ram_00d0      FW_U32(0x200000D0)   /* fn_08002104 */
#define ram_00d4      FW_U32(0x200000D4)   /* fn_08002104 */
#define ram_00d8      FW_U32(0x200000D8)   /* fn_08002104 */
#define ram_00dc      FW_U32(0x200000DC)   /* fn_08002104 */
#define ram_010a      FW_U8(0x2000010A)   /* pod_power_task */
#define ram_0164      FW_U8(0x20000164)   /* HAL_UART_RxCpltCallback HAL_UART_TxCpltCallback USART2_IRQHandler app_main pod_link_task */
#define ram_0166      FW_U8(0x20000166)   /* fn_08001bb4 */
#define ram_0168      FW_U16(0x20000168)   /* fn_08001bb4 */
#define ram_016a      FW_U8(0x2000016A)   /* session_task */
#define ram_016c      FW_U8(0x2000016C)   /* session_task */
#define ram_0170      FW_U16(0x20000170)   /* pod_link_task */
#define ram_0178      FW_U32(0x20000178)   /* pod_link_task */
#define ram_017c      FW_U32(0x2000017C)   /* pod_link_task */
#define ram_0180      FW_U32(0x20000180)   /* USART2_IRQHandler enter_stop */
#define ram_0188      FW_U32(0x20000188)   /* USART2_IRQHandler */
#define ram_0190      FW_U8(0x20000190)   /* HAL_UART_RxCpltCallback HAL_UART_TxCpltCallback USART2_IRQHandler pod_link_task */
#define ram_0198      FW_U8(0x20000198)   /* EXTI0_1_IRQHandler EXTI2_3_IRQHandler EXTI4_15_IRQHandler HAL_TIM_PeriodElapsedCallback ap */
#define ram_019c      FW_U8(0x2000019C)   /* HAL_TIM_PeriodElapsedCallback pod_power_task session_task */
#define ram_01a0      FW_U8(0x200001A0)   /* USART2_IRQHandler app_main button_task session_task ui_home ui_state1 ui_state7 */
#define ram_01a4      FW_U8(0x200001A4)   /* ui_home ui_state1 */
#define ram_01a8      FW_U32(0x200001A8)   /* HAL_TIM_PeriodElapsedCallback */
#define ram_01ac      FW_U8(0x200001AC)   /* HAL_TIM_PeriodElapsedCallback app_main ui_housekeeping */
#define ram_01b0      FW_U8(0x200001B0)   /* EXTI0_1_IRQHandler EXTI2_3_IRQHandler EXTI4_15_IRQHandler HAL_TIM_PeriodElapsedCallback ap */
#define ram_01b4      FW_U32(0x200001B4)   /* USART2_IRQHandler enter_stop fn_08001bb4 ui_housekeeping */
#define ram_01c6      FW_U16(0x200001C6)   /* HAL_TIM_PeriodElapsedCallback button_task enter_stop session_task ui_battery_screen ui_hom */
#define ram_01d4      FW_U8(0x200001D4)   /* HAL_TIM_PeriodElapsedCallback USART2_IRQHandler app_main button_task ui_home ui_state4_boo */
#define ram_01d8      FW_U8(0x200001D8)   /* HAL_ADC_ConvCpltCallback */
#define ram_01d9      FW_U8(0x200001D9)   /* HAL_ADC_ConvCpltCallback */
#define ram_01dc      FW_U8(0x200001DC)   /* session_task ui_housekeeping */
#define ram_01e0      FW_U16(0x200001E0)   /* ui_housekeeping */
#define ram_01e2      FW_U8(0x200001E2)   /* ui_home */
#define ram_01e4      FW_U8(0x200001E4)   /* ui_housekeeping */
#define ram_01e6      FW_U8(0x200001E6)   /* ui_housekeeping */
#define ram_01e7      FW_U8(0x200001E7)   /* USART2_IRQHandler app_main button_task fn_08001bb4 session_task ui_battery_screen ui_home  */
#define ram_0214      FW_U8(0x20000214)   /* fn_08001bb4 ui_housekeeping */
#define ram_0215      FW_U8(0x20000215)   /* ui_housekeeping */
#define ram_0224      FW_U32(0x20000224)   /* HAL_TIM_PeriodElapsedCallback enter_stop */
#define ram_0228      FW_U32(0x20000228)   /* HAL_TIM_PeriodElapsedCallback button_task enter_stop ui_battery_screen ui_housekeeping ui_ */
#define ram_0234      FW_U32(0x20000234)   /* pod_link_task */
#define ram_0244      FW_U32(0x20000244)   /* app_main */
#define ram_0254      FW_U32(0x20000254)   /* USART2_IRQHandler */
#define ram_0258      FW_U32(0x20000258)   /* USART2_IRQHandler */
#define ram_025d      FW_U8(0x2000025D)   /* ui_housekeeping */
#define ram_0278      FW_U32(0x20000278)   /* USART2_IRQHandler session_task ui_battery_screen ui_home ui_housekeeping ui_state7 */
#define ram_027c      FW_U32(0x2000027C)   /* USART2_IRQHandler session_task ui_battery_screen ui_home ui_housekeeping ui_state2 ui_stat */
#define ram_0280      FW_U32(0x20000280)   /* USART2_IRQHandler app_main button_task enter_stop fn_08001bb4 session_task ui_battery_scre */
#define ram_0284      FW_U32(0x20000284)   /* HAL_TIM_PeriodElapsedCallback */
#define ram_0288      FW_U32(0x20000288)   /* HAL_TIM_PeriodElapsedCallback */
#define ram_0290      FW_U32(0x20000290)   /* app_main */
#define ram_0294      FW_U32(0x20000294)   /* HAL_TIM_PeriodElapsedCallback */
#define ram_0298      FW_U32(0x20000298)   /* HAL_TIM_PeriodElapsedCallback */
#define ram_029c      FW_U32(0x2000029C)   /* USART2_IRQHandler app_main pod_link_task session_task ui_home ui_state1 ui_state2 ui_state */
#define ram_02a0      FW_U32(0x200002A0)   /* ui_state2 */
#define ram_02ac      FW_U32(0x200002AC)   /* HAL_TIM_PeriodElapsedCallback button_task */
#define ram_02b0      FW_U32(0x200002B0)   /* HAL_TIM_PeriodElapsedCallback button_task */
#define ram_02bc      FW_U32(0x200002BC)   /* button_task */
#define ram_02c8      FW_U32(0x200002C8)   /* HAL_TIM_PeriodElapsedCallback button_task */
#define ram_02cc      FW_U16(0x200002CC)   /* fn_08002104 */
#define ram_02d0      FW_U16(0x200002D0)   /* app_main batt_gauge_update battery_read session_task ui_housekeeping */
#define ram_02fd      FW_U8(0x200002FD)   /* ui_housekeeping */
#define ram_030a      FW_U16(0x2000030A)   /* USART2_IRQHandler */
#define ram_0310      FW_U32(0x20000310)   /* HAL_UART_RxCpltCallback pod_link_task */
#define ram_0320      FW_U32(0x20000320)   /* enter_stop */
#define ram_033c      FW_U16(0x2000033C)   /* app_main */
#define ram_033e      FW_U16(0x2000033E)   /* app_main */
#define ram_0342      FW_U16(0x20000342)   /* HAL_TIM_PeriodElapsedCallback */
#define ram_0344      FW_U16(0x20000344)   /* fn_08002104 */
#define ram_0346      FW_U16(0x20000346)   /* fn_08002104 */
#define ram_0350      FW_U16(0x20000350)   /* app_main session_task ui_state1 */
#define ram_0354      FW_U16(0x20000354)   /* app_main ui_home */
#define ram_0356      FW_U16(0x20000356)   /* app_main ui_home */
#define ram_035c      FW_U8(0x2000035C)   /* HAL_TIM_PeriodElapsedCallback button_task session_task */
#define ram_0368      FW_U8(0x20000368)   /* USART2_IRQHandler app_main pod_link_task session_task ui_battery_screen ui_housekeeping ui */
#define ram_036a      FW_U16(0x2000036A)   /* HAL_TIM_PeriodElapsedCallback app_main */
#define ram_0370      FW_U32(0x20000370)   /* app_main batt_gauge_update nvm_write session_task ui_state1 */
#define ram_0380      FW_U32(0x20000380)   /* app_main batt_gauge_update nvm_write session_task */
#define ram_038b      FW_U8(0x2000038B)   /* app_main */
#define ram_0390      FW_U8(0x20000390)   /* HAL_TIM_PeriodElapsedCallback */
#define ram_0392      FW_U16(0x20000392)   /* HAL_TIM_PeriodElapsedCallback */
#define ram_03b4      FW_U32(0x200003B4)   /* battery_read */
#define ram_03c4      FW_U32(0x200003C4)   /* enter_stop */
#define ram_043d      FW_U8(0x2000043D)   /* ui_state4_boot */
#define ram_043e      FW_U8(0x2000043E)   /* ui_state4_boot */
#define ram_043f      FW_U8(0x2000043F)   /* app_main batt_gauge_update */
#define ram_0440      FW_U8(0x20000440)   /* USART2_IRQHandler */
#define ram_0441      FW_U8(0x20000441)   /* ui_home */
#define ram_0442      FW_U8(0x20000442)   /* ui_home */
#define ram_04f0      FW_U32(0x200004F0)   /* nvm_find_latest */
#define ram_06f8      FW_U8(0x200006F8)   /* fn_08001bb4 */
#define ram_06fc      FW_U32(0x200006FC)   /* fn_08001bb4 */
#define ram_0700      FW_U32(0x20000700)   /* fn_08001bb4 */
#define ram_0706      FW_U16(0x20000706)   /* pod_power_task session_task */
#define ram_0708      FW_U16(0x20000708)   /* pod_power_task session_task */
#define ram_070a      FW_U8(0x2000070A)   /* pod_power_off session_task */
#define ram_070b      FW_U8(0x2000070B)   /* pod_power_off pod_power_on pod_power_task session_task */
#define ram_070c      FW_U8(0x2000070C)   /* USART2_IRQHandler enter_stop fn_08001bb4 pod_link_task pod_power_task session_task ui_home */
#define ram_07a2      FW_U16(0x200007A2)   /* HAL_TIM_PeriodElapsedCallback batt_sample_task */
#define ram_07a4      FW_U16(0x200007A4)   /* HAL_TIM_PeriodElapsedCallback batt_sample_task */
#define ram_07a6      FW_U16(0x200007A6)   /* HAL_TIM_PeriodElapsedCallback batt_sample_task */
#define ram_07a8      FW_U16(0x200007A8)   /* batt_sample_task */
#define ram_07ac      FW_U16(0x200007AC)   /* batt_sample_task */
#define ram_07ae      FW_U16(0x200007AE)   /* batt_sample_task */
#define ram_07b0      FW_U16(0x200007B0)   /* batt_sample_task */
#define ram_07ce      FW_U8(0x200007CE)   /* USART2_IRQHandler app_main fn_08001bb4 pod_link_task session_task ui_home */
#define ram_07cf      FW_U8(0x200007CF)   /* session_task */
#define ram_07d4      FW_U8(0x200007D4)   /* enter_stop pod_power_task session_task ui_housekeeping ui_state1 ui_state7 */
#define ram_07dd      FW_U8(0x200007DD)   /* pod_link_task */
#define ram_07de      FW_U8(0x200007DE)   /* pod_link_task */
#define ram_07df      FW_U8(0x200007DF)   /* pod_link_task */
#define ram_07e0      FW_U8(0x200007E0)   /* pod_link_task */
#define ram_07e1      FW_U8(0x200007E1)   /* pod_link_task */
#define ram_07e2      FW_U8(0x200007E2)   /* pod_link_task */
#define ram_07f0      FW_U8(0x200007F0)   /* USART2_IRQHandler */
#define ram_0810      FW_U8(0x20000810)   /* USART2_IRQHandler */
#define ram_0819      FW_U8(0x20000819)   /* USART2_IRQHandler */
#define ram_081a      FW_U8(0x2000081A)   /* USART2_IRQHandler */
#define ram_081b      FW_U8(0x2000081B)   /* USART2_IRQHandler */
#define ram_081c      FW_U8(0x2000081C)   /* USART2_IRQHandler */
#define ram_081d      FW_U8(0x2000081D)   /* USART2_IRQHandler */
#define ram_081e      FW_U8(0x2000081E)   /* USART2_IRQHandler */
#define ram_081f      FW_U8(0x2000081F)   /* USART2_IRQHandler */
#define ram_0820      FW_U8(0x20000820)   /* USART2_IRQHandler */
#define ram_0821      FW_U8(0x20000821)   /* USART2_IRQHandler */
#define ram_0822      FW_U8(0x20000822)   /* USART2_IRQHandler */
#define ram_0964      FW_U32(0x20000964)   /* tim16_init */
#define ram_0968      FW_U32(0x20000968)   /* tim16_init */
#define ram_096c      FW_U32(0x2000096C)   /* tim16_init */
#define ram_0970      FW_U32(0x20000970)   /* tim16_init */
#define ram_0974      FW_U32(0x20000974)   /* tim16_init */
#define ram_0978      FW_U32(0x20000978)   /* tim16_init */
#define ram_09a4      FW_U32(0x200009A4)   /* tim17_init */
#define ram_09a8      FW_U32(0x200009A8)   /* tim17_init */
#define ram_09ac      FW_U32(0x200009AC)   /* tim17_init */
#define ram_09b0      FW_U32(0x200009B0)   /* tim17_init */
#define ram_09b4      FW_U32(0x200009B4)   /* tim17_init */
#define ram_09b8      FW_U32(0x200009B8)   /* tim17_init */
#define ram_09e4      FW_U32(0x200009E4)   /* uart2_init */
#define ram_09e8      FW_U32(0x200009E8)   /* uart2_init */
#define ram_09ec      FW_U32(0x200009EC)   /* uart2_init */
#define ram_09f0      FW_U32(0x200009F0)   /* uart2_init */
#define ram_09f4      FW_U32(0x200009F4)   /* uart2_init */
#define ram_09f8      FW_U32(0x200009F8)   /* uart2_init */
#define ram_0ac8      FW_U32(0x20000AC8)   /* iwdg_init */
#define ram_0acc      FW_U32(0x20000ACC)   /* iwdg_init */
#define ram_0b24      FW_U32(0x20000B24)   /* adc_init */
#define ram_0b28      FW_U32(0x20000B28)   /* adc_init */
#define ram_0b2c      FW_U32(0x20000B2C)   /* adc_init */
#define ram_0b30      FW_U32(0x20000B30)   /* adc_init */
#define ram_0b34      FW_U32(0x20000B34)   /* adc_init */
#define ram_0b38      FW_U8(0x20000B38)   /* adc_init */
#define ram_0b39      FW_U8(0x20000B39)   /* adc_init */
#define ram_0b3a      FW_U8(0x20000B3A)   /* adc_init */
#define ram_0b3c      FW_U32(0x20000B3C)   /* adc_init */
#define ram_0b40      FW_U32(0x20000B40)   /* adc_init */
#define ram_0b50      FW_U32(0x20000B50)   /* DMA1_Channel1_IRQHandler */
#define ram_0b64      FW_U32(0x20000B64)   /* adc_init */
#define ram_0b68      FW_U32(0x20000B68)   /* adc_init */
#define ram_0be6      FW_U16(0x20000BE6)   /* rgb888_to_565 */
#define ram_0be8      FW_U16(0x20000BE8)   /* rgb888_to_565 */
#define ram_0bea      FW_U16(0x20000BEA)   /* rgb888_to_565 */
#define ram_0bec      FW_U32(0x20000BEC)   /* rgb888_to_565 */
#define ram_0bf0      FW_U32(0x20000BF0)   /* fill_rect fn_08002840 rgb888_to_565 */
#define ram_0bf4      FW_U16(0x20000BF4)   /* fn_080028c4 */
#define ram_0bf6      FW_U16(0x20000BF6)   /* fn_080028c4 */
#define ram_0bf8      FW_U16(0x20000BF8)   /* fn_080028c4 */
#define ram_0bfa      FW_U16(0x20000BFA)   /* fn_080028c4 */
#define ram_0bfc      FW_U32(0x20000BFC)   /* fn_080028c4 */
#define ram_0c00      FW_U32(0x20000C00)   /* fn_080028c4 */
#define ram_0fd8      FW_U32(0x20000FD8)   /* spi1_init */
#define ram_0fdc      FW_U32(0x20000FDC)   /* spi1_init */
#define ram_0fe0      FW_U32(0x20000FE0)   /* spi1_init */
#define ram_0fe4      FW_U32(0x20000FE4)   /* spi1_init */
#define ram_0fe8      FW_U32(0x20000FE8)   /* spi1_init */
#define ram_0fec      FW_U32(0x20000FEC)   /* spi1_init */
#define ram_0ff0      FW_U32(0x20000FF0)   /* spi1_init */
#define ram_0ff4      FW_U32(0x20000FF4)   /* spi1_init */
#define ram_1024      FW_U32(0x20001024)   /* ui_battery_screen ui_home ui_state1 ui_state7 */
#define ram_1028      FW_U32(0x20001028)   /* ui_battery_screen ui_home ui_state1 ui_state7 */
#define ram_102c      FW_U32(0x2000102C)   /* ui_battery_screen ui_home ui_state1 ui_state7 */
#define ram_1030      FW_U8(0x20001030)   /* ui_battery_screen ui_home ui_state1 ui_state7 */
#define ram_1032      FW_U8(0x20001032)   /* ui_state1 ui_state7 */
#define ram_1074      FW_U32(0x20001074)   /* HAL_TIM_PeriodElapsedCallback */
#define ram_10b4      FW_U32(0x200010B4)   /* nvm_write */
#define ram_10b8      FW_U32(0x200010B8)   /* nvm_write */
#define ram_10bc      FW_U32(0x200010BC)   /* nvm_write */
#define ram_10c0      FW_U32(0x200010C0)   /* nvm_write */
#define ram_10c4      FW_U32(0x200010C4)   /* nvm_write */
#define ram_10c8      FW_U32(0x200010C8)   /* nvm_write */
#define ram_10cc      FW_U32(0x200010CC)   /* nvm_write */
#define ram_10d0      FW_U32(0x200010D0)   /* app_main nvm_load */
#define ram_10d4      FW_U32(0x200010D4)   /* nvm_load */
#define ram_10d8      FW_U32(0x200010D8)   /* nvm_load */
#define ram_10dc      FW_U32(0x200010DC)   /* nvm_load */
#define ram_10e0      FW_U32(0x200010E0)   /* nvm_load */
#define ram_10e4      FW_U32(0x200010E4)   /* nvm_load */
#define ram_10e8      FW_U32(0x200010E8)   /* nvm_load */
#define ram_10ec      FW_U32(0x200010EC)   /* app_main nvm_load */
#define ram_12b0      FW_U32(0x200012B0)   /* nvm_find_latest */
#define ram_12b4      FW_U32(0x200012B4)   /* nvm_find_latest */
#define ram_12c4      FW_U32(0x200012C4)   /* HAL_ADC_MspInit */
#define ram_12c8      FW_U32(0x200012C8)   /* HAL_ADC_MspInit */
#define ram_12cc      FW_U32(0x200012CC)   /* HAL_ADC_MspInit */
#define ram_12d0      FW_U32(0x200012D0)   /* HAL_ADC_MspInit */
#define ram_12d4      FW_U32(0x200012D4)   /* HAL_ADC_MspInit */
#define ram_12d8      FW_U32(0x200012D8)   /* HAL_ADC_MspInit */
#define ram_12dc      FW_U32(0x200012DC)   /* HAL_ADC_MspInit */
#define ram_12e4      FW_U32(0x200012E4)   /* HAL_ADC_MspInit */
#define ram_1358      FW_U32(0x20001358)   /* lptim_init */
#define ram_135c      FW_U32(0x2000135C)   /* lptim_init */
#define ram_1378      FW_U8(0x20001378)   /* fn_080065e4 */
#define ram_1379      FW_U8(0x20001379)   /* fn_080065e4 */
#define ram_137a      FW_U8(0x2000137A)   /* fn_080065e4 */
#define ram_137b      FW_U8(0x2000137B)   /* fn_080065e4 */
#define ram_157c      FW_U32(0x2000157C)   /* spi2_init */
#define ram_1580      FW_U32(0x20001580)   /* spi2_init */
#define ram_1584      FW_U32(0x20001584)   /* spi2_init */
#define ram_1588      FW_U32(0x20001588)   /* spi2_init */
#define ram_158c      FW_U32(0x2000158C)   /* spi2_init */
#define ram_1590      FW_U32(0x20001590)   /* spi2_init */
#define ram_1594      FW_U32(0x20001594)   /* spi2_init */
#define ram_1598      FW_U32(0x20001598)   /* spi2_init */
#define ram_15b8      FW_U32(0x200015B8)   /* DMA1_Channel2_3_IRQHandler */
#define ram_15bc      FW_U32(0x200015BC)   /* DMA1_Channel2_3_IRQHandler */
#define ram_15c1      FW_U8(0x200015C1)   /* fn_080028c4 */
#define ram_15cc      FW_U32(0x200015CC)   /* HAL_SPI_MspInit */
#define ram_15d0      FW_U32(0x200015D0)   /* HAL_SPI_MspInit */
#define ram_15d4      FW_U32(0x200015D4)   /* HAL_SPI_MspInit */
#define ram_15d8      FW_U32(0x200015D8)   /* HAL_SPI_MspInit */
#define ram_15dc      FW_U32(0x200015DC)   /* HAL_SPI_MspInit */
#define ram_15e0      FW_U32(0x200015E0)   /* HAL_SPI_MspInit */
#define ram_15e4      FW_U32(0x200015E4)   /* HAL_SPI_MspInit */
#define ram_15ec      FW_U32(0x200015EC)   /* HAL_SPI_MspInit */
#define ram_1610      FW_U32(0x20001610)   /* HAL_SPI_MspInit */
#define ram_1614      FW_U32(0x20001614)   /* HAL_SPI_MspInit */
#define ram_1618      FW_U32(0x20001618)   /* HAL_SPI_MspInit */
#define ram_161c      FW_U32(0x2000161C)   /* HAL_SPI_MspInit */
#define ram_1620      FW_U32(0x20001620)   /* HAL_SPI_MspInit */
#define ram_1624      FW_U32(0x20001624)   /* HAL_SPI_MspInit */
#define ram_1628      FW_U32(0x20001628)   /* HAL_SPI_MspInit */
#define ram_1630      FW_U32(0x20001630)   /* HAL_SPI_MspInit */
#define ram_1650      FW_U32(0x20001650)   /* fn_08006584 */
#define ram_1654      FW_U32(0x20001654)   /* fn_08006584 */
#define ram_1658      FW_U8(0x20001658)   /* fn_08006584 fn_080065ac */
#define ram_165c      FW_U32(0x2000165C)   /* fn_08006584 */
#define ram_1660      FW_U16(0x20001660)   /* fn_080065e4 */
#define ram_1664      FW_U32(0x20001664)   /* fn_08006584 */
#define ram_1769      FW_U8(0x20001769)   /* fn_0800278c lcd_clear */
#define ram_176a      FW_U8(0x2000176A)   /* fn_0800278c lcd_clear */
#define ram_176b      FW_U8(0x2000176B)   /* fn_0800278c lcd_clear */
#define ram_1780      FW_U32(0x20001780)   /* FLASH_Program_Page_ FLASH_Program_Word_ */
