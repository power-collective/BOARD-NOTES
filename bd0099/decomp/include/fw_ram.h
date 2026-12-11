/*
 * fw_ram.h -- the stock BD0099 pod application's SRAM variables, at their fixed addresses.
 *
 * The asm in src/fw.S addresses these absolutely, so C replacements must use the very same
 * locations. Everything is volatile: the stock code (ARMCC, low optimisation) re-loads each
 * variable on every use and several are shared with ISRs.
 *
 * Layout (ARMCC scatter table at 0x08005A2C):
 *   0x20000000..0x200000E7  .data (RLE-compressed image at 0x08005A4C; 0x000..0x0BF = vector table
 *                           copy that main() points VTOR at)
 *   0x200000E8..0x20000727  .bss + stack (initial SP 0x20000728)
 *   0x20000800..0x20000FFF  new C .data/.bss (link.ld RAMC)
 *
 * Naming: g_* / h* = understood, ram_XXXX = not yet understood (low 16 address bits), width = the
 * smallest access tools/ramscan.py saw. A trailing _ = uncertain.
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
#define SystemCoreClock    FW_U32(0x200000CC)   /* HAL clock (heater_tim1_init computes ARR/PSC from it) */
#define g_duty             FW_U16(0x200000DA)   /* heater duty value passed to heater_set_duty */
#define g_setpoint         FW_U16(0x200000E0)   /* heater power setpoint */
#define htim1              FW_HANDLE(0x20000100)   /* TIM1 handle (heater PWM CH4 on PA1) */
#define hiwdg              FW_HANDLE(0x20000154)   /* IWDG handle (~98.6 ms) */
#define hadc               FW_HANDLE(0x20000160)   /* ADC handle (.DMA_Handle at +0x30 = &hdma_adc) */
#define g_events           FW_U8(0x200001AC)   /* event-flag byte: SysTick sets bits, app_main dispatches (bit1 fire state machine, bit2 IWDG, bit4 debounce, bit5/7 sleep) */
#define g_adc_buf          FW_PTR(volatile uint16_t, 0x200001C4)   /* ADC DMA buffer (ch0 PA0 + ch12 VREFINT, 2 rounds; slot order unconfirmed) */
#define hdma_adc           FW_HANDLE(0x200001E4)   /* DMA handle for the ADC (DMA1_Channel1; .DmaBaseAddress at +0x3C) */
#define hlptim             FW_HANDLE(0x20000228)   /* LPTIM1 handle (sleep wake timer) */
#define htim3              FW_HANDLE(0x200002E4)   /* TIM3 handle (10 kHz time base) */

/* ---- not yet understood (tools/ramscan.py) ---------------------------------------------- */
#define ram_00c0  FW_U32(0x200000C0)   /* HAL_GetTick HAL_IncTick */
#define ram_00c4  FW_U32(0x200000C4)   /* HAL_InitTick HAL_RCC_ClockConfig HAL_RCC_OscConfig */
#define ram_00c8  FW_U32(0x200000C8)   /* HAL_IncTick HAL_InitTick */
#define ram_00d0  FW_U32(0x200000D0)   /* reset_cause_capture */
#define ram_00d9  FW_U8(0x200000D9)   /* battery_mv */
#define ram_00dc  FW_U16(0x200000DC)   /* heater_off */
#define ram_00de  FW_U16(0x200000DE)   /* fire_state_machine fn_08005614 heater_compute_duty */
#define ram_00e4  FW_U16(0x200000E4)   /* HAL_GPIO_EXTI_Callback */
#define ram_00e8  FW_U8(0x200000E8)   /* HAL_FLASHEx_Erase */
#define ram_00ec  FW_U32(0x200000EC)   /* FLASH_Program_Page_ FLASH_Program_Word_ */
#define ram_0104  FW_U32(0x20000104)   /* heater_tim1_init */
#define ram_0108  FW_U32(0x20000108)   /* heater_tim1_init */
#define ram_010c  FW_U32(0x2000010C)   /* heater_tim1_init */
#define ram_0110  FW_U32(0x20000110)   /* heater_tim1_init */
#define ram_0114  FW_U32(0x20000114)   /* heater_tim1_init */
#define ram_0118  FW_U32(0x20000118)   /* heater_tim1_init */
#define ram_0158  FW_U32(0x20000158)   /* iwdg_init iwdg_init_sleep */
#define ram_0164  FW_U32(0x20000164)   /* adc_init */
#define ram_0168  FW_U32(0x20000168)   /* adc_init */
#define ram_016c  FW_U32(0x2000016C)   /* adc_init */
#define ram_0170  FW_U32(0x20000170)   /* adc_init */
#define ram_0174  FW_U32(0x20000174)   /* adc_init */
#define ram_0178  FW_U8(0x20000178)   /* adc_init */
#define ram_0179  FW_U8(0x20000179)   /* adc_init */
#define ram_017a  FW_U8(0x2000017A)   /* adc_init */
#define ram_017c  FW_U32(0x2000017C)   /* adc_init */
#define ram_0180  FW_U32(0x20000180)   /* adc_init */
#define ram_0190  FW_U32(0x20000190)   /* DMA1_Channel1_IRQHandler */
#define ram_01a0  FW_U32(0x200001A0)   /* adc_init */
#define ram_01a4  FW_U32(0x200001A4)   /* adc_init */
#define ram_01a8  FW_U32(0x200001A8)   /* adc_init */
#define ram_01ad  FW_U8(0x200001AD)   /* battery_mv coil_check enter_sleep fire_state_machine fn_0800274c input_debounce */
#define ram_01ae  FW_U8(0x200001AE)   /* coil_check fire_state_machine fn_0800274c */
#define ram_01af  FW_U8(0x200001AF)   /* EXTI4_15_IRQHandler input_debounce iwdg_task */
#define ram_01b0  FW_U8(0x200001B0)   /* iwdg_task */
#define ram_01b2  FW_U16(0x200001B2)   /* iwdg_task */
#define ram_01b4  FW_U16(0x200001B4)   /* iwdg_task */
#define ram_01b6  FW_U16(0x200001B6)   /* SysTick_Handler */
#define ram_01b8  FW_U16(0x200001B8)   /* app_main fire_state_machine heater_compute_duty input_debounce iwdg_task pb6_gesture_task */
#define ram_01ba  FW_U16(0x200001BA)   /* app_main coil_check */
#define ram_01bc  FW_U16(0x200001BC)   /* fire_state_machine */
#define ram_01c0  FW_U32(0x200001C0)   /* app_main fire_state_machine fn_08005614 */
#define ram_01e8  FW_U32(0x200001E8)   /* HAL_ADC_MspInit */
#define ram_01ec  FW_U32(0x200001EC)   /* HAL_ADC_MspInit */
#define ram_01f0  FW_U32(0x200001F0)   /* HAL_ADC_MspInit */
#define ram_01f4  FW_U32(0x200001F4)   /* HAL_ADC_MspInit */
#define ram_01f8  FW_U32(0x200001F8)   /* HAL_ADC_MspInit */
#define ram_01fc  FW_U32(0x200001FC)   /* HAL_ADC_MspInit */
#define ram_0200  FW_U32(0x20000200)   /* HAL_ADC_MspInit */
#define ram_0208  FW_U32(0x20000208)   /* HAL_ADC_MspInit */
#define ram_022c  FW_U32(0x2000022C)   /* lptim_wake_init */
#define ram_0230  FW_U32(0x20000230)   /* lptim_wake_init */
#define ram_0238  FW_U8(0x20000238)   /* battery_mv coil_check fire_state_machine fn_0800274c heater_compute_duty pb6_gesture_task */
#define ram_0239  FW_U8(0x20000239)   /* HAL_GPIO_EXTI_Callback enter_sleep fire_state_machine fn_080046fc input_debounce iwdg_task */
#define ram_023a  FW_U8(0x2000023A)   /* fire_state_machine */
#define ram_023b  FW_U8(0x2000023B)   /* fire_state_machine */
#define ram_023c  FW_U16(0x2000023C)   /* fire_state_machine pb6_gesture_task */
#define ram_0240  FW_U16(0x20000240)   /* fire_state_machine pb6_gesture_task */
#define ram_0244  FW_U8(0x20000244)   /* TIM1_BRK_UP_TRG_COM_IRQHandler app_main battery_mv input_debounce */
#define ram_0245  FW_U8(0x20000245)   /* input_debounce */
#define ram_0246  FW_U8(0x20000246)   /* input_debounce */
#define ram_0247  FW_U8(0x20000247)   /* app_main fire_state_machine */
#define ram_0248  FW_U16(0x20000248)   /* battery_mv coil_check enter_sleep fire_state_machine input_debounce */
#define ram_024a  FW_U16(0x2000024A)   /* fire_state_machine fn_0800274c */
#define ram_024c  FW_U16(0x2000024C)   /* battery_mv coil_check heater_compute_duty */
#define ram_024e  FW_U16(0x2000024E)   /* adc_init app_main enter_sleep */
#define ram_0250  FW_U32(0x20000250)   /* fire_state_machine */
#define ram_0260  FW_U32(0x20000260)   /* cfg_load */
#define ram_0264  FW_U32(0x20000264)   /* cfg_load */
#define ram_0268  FW_U32(0x20000268)   /* cfg_load */
#define ram_02d4  FW_U8(0x200002D4)   /* fire_state_machine fn_08004e38 fn_08005614 input_debounce pb6_gesture_task tim3_gpio_init */
#define ram_02d5  FW_U8(0x200002D5)   /* pb6_gesture_task */
#define ram_02d6  FW_U8(0x200002D6)   /* app_main fn_08005614 pb6_gesture_task */
#define ram_02d7  FW_U8(0x200002D7)   /* fn_08004e38 */
#define ram_02d8  FW_U8(0x200002D8)   /* fn_08004e38 pb6_gesture_task tim3_gpio_init */
#define ram_02d9  FW_U8(0x200002D9)   /* fn_08004e38 pb6_gesture_task */
#define ram_02da  FW_U8(0x200002DA)   /* pb6_gesture_task */
#define ram_02dc  FW_U16(0x200002DC)   /* fn_08004e38 input_debounce */
#define ram_02de  FW_U16(0x200002DE)   /* pb6_gesture_task */
#define ram_02e0  FW_U16(0x200002E0)   /* pb6_gesture_task */
#define ram_02e2  FW_U16(0x200002E2)   /* pb6_gesture_task */
#define ram_02e8  FW_U32(0x200002E8)   /* tim3_gpio_init */
#define ram_02ec  FW_U32(0x200002EC)   /* tim3_gpio_init */
#define ram_02f0  FW_U32(0x200002F0)   /* tim3_gpio_init */
#define ram_02f4  FW_U32(0x200002F4)   /* tim3_gpio_init */
#define ram_02f8  FW_U32(0x200002F8)   /* tim3_gpio_init */
#define ram_02fc  FW_U32(0x200002FC)   /* tim3_gpio_init */
