/*
 * fw_ram.h -- the stock firmware's SRAM variables (XD0022 board), at fixed addresses.
 *
 * Layout (ARMCC scatter table at 0x0800CF34):
 *   0x20000000..0x200001D3  .data (compressed image at 0x0800CF54; 0x000..0x0BF = vector table copy)
 *   0x200001D4..0x20001147  .bss + stack (initial SP 0x20001148)
 *   0x20001200..0x200013FF  new C .data/.bss (link.ld RAMC)
 *
 * Naming: g_* / h* = understood, ram_XXXX = not yet understood (low 16 bits), width = smallest access
 * tools/ramscan.py saw. All volatile: the stock code reloads every variable and ISRs share them.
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
#define SystemCoreClock    FW_U32(0x200000C0)   /* HAL */
#define hlptim             FW_HANDLE(0x200001E8)   /* LPTIM1 handle */
#define hadc               FW_HANDLE(0x200002EC)   /* ADC handle (.DMA_Handle at +0x30 = &hdma_adc) */
#define g_adc_buf          FW_PTR(volatile uint16_t, 0x2000037C)   /* ADC DMA buffer, forward scan: [PA0 switch, PA3, PA4 coil sense, PB1 battery /2, VREFINT] */
#define hdma_adc           FW_HANDLE(0x200003CC)   /* DMA1 channel 1 handle for the ADC */
#define htim16             FW_HANDLE(0x20000410)   /* TIM16 handle (2 kHz tick, app IRQ handler) */
#define htim1              FW_HANDLE(0x20000450)   /* TIM1 handle (heater PWM PA8/PA9) */
#define htim3              FW_HANDLE(0x200004AC)   /* TIM3 handle (status LEDs PA5/PF3) */
#define htim14             FW_HANDLE(0x20000508)   /* TIM14 handle (backlight PF1) */
#define hspi1              FW_HANDLE(0x20000964)   /* SPI1 handle (ST7735 TFT) */
#define hspi2              FW_HANDLE(0x200009F8)   /* SPI2 handle (P25Q16 asset NOR) */
#define hdma_spi2          FW_HANDLE(0x20000A48)   /* DMA1 channel 2 handle used with SPI2 */
#define hiwdg              FW_HANDLE(0x20000CA4)   /* IWDG handle */

/* ---- not yet understood (tools/ramscan.py) ---------------------------------------------- */
#define ram_00cc  FW_U32(0x200000CC)   /* DMA1_Channel2_3_IRQHandler */
#define ram_00d0  FW_U32(0x200000D0)   /* fn_0800a02c */
#define ram_00d4  FW_U8(0x200000D4)   /* HAL_GPIO_EXTI_Callback fn_0800a02c */
#define ram_00d5  FW_U8(0x200000D5)   /* HAL_GPIO_EXTI_Callback fn_08003074 fn_0800a02c */
#define ram_00d6  FW_U8(0x200000D6)   /* TIM16_IRQHandler draw_debounce_ draw_release_ fn_08001008 fn_080016f8 fn_08003074 fn_08003 */
#define ram_00d8  FW_U8(0x200000D8)   /* DMA1_Channel1_IRQHandler TIM16_IRQHandler draw_debounce_ fn_08000f74 fn_08001620 fn_080016 */
#define ram_00d9  FW_U8(0x200000D9)   /* TIM16_IRQHandler draw_debounce_ fn_08002760 fn_08007430 fn_0800791c fn_080088a4 fn_0800a02 */
#define ram_00da  FW_U8(0x200000DA)   /* draw_debounce_ fn_0800638c fn_08006ae4 fn_08007430 fn_0800753c fn_080075a8 fn_0800791c fn_ */
#define ram_00db  FW_U8(0x200000DB)   /* HAL_GPIO_EXTI_Callback fn_08003074 fn_08003258 fn_080079dc fn_08009874 fn_080098e8 fn_0800 */
#define ram_00dc  FW_U8(0x200000DC)   /* TIM16_IRQHandler fn_08003258 fn_08009364 fn_0800a8ac */
#define ram_00dd  FW_U8(0x200000DD)   /* draw_release_ fn_08001008 fn_080014b0 fn_0800154c fn_08002074 fn_080024f0 fn_0800270c fn_0 */
#define ram_00de  FW_U16(0x200000DE)   /* fn_0800a8ac */
#define ram_00e0  FW_U16(0x200000E0)   /* fn_080096dc fn_08009b00 fn_08009b78 fn_08009d50 fn_08009dd0 fn_0800aa3c fn_0800aaac fn_080 */
#define ram_00e3  FW_U8(0x200000E3)   /* fn_0800a790 fn_0800a8ac fn_0800b02c */
#define ram_00e4  FW_U8(0x200000E4)   /* fn_08009a5c fn_0800a790 fn_0800a8ac */
#define ram_00e6  FW_U16(0x200000E6)   /* fn_0800a790 fn_0800a8ac fn_0800afdc */
#define ram_00e8  FW_U16(0x200000E8)   /* fn_0800a8ac */
#define ram_00ea  FW_U16(0x200000EA)   /* fn_08007430 */
#define ram_00ec  FW_U16(0x200000EC)   /* fn_08007430 */
#define ram_00ee  FW_U16(0x200000EE)   /* fn_08007430 */
#define ram_00f0  FW_U16(0x200000F0)   /* fn_08007430 */
#define ram_00f2  FW_U16(0x200000F2)   /* fn_0800821c fn_0800a354 */
#define ram_00f8  FW_U8(0x200000F8)   /* fn_08001008 */
#define ram_00f9  FW_U8(0x200000F9)   /* draw_release_ fn_08001218 fn_0800154c fn_08007430 fn_08009ad4 fn_0800a518 fn_0800a790 fn_0 */
#define ram_00fc  FW_U32(0x200000FC)   /* fn_08001218 fn_08009ad4 */
#define ram_0100  FW_U8(0x20000100)   /* fn_08000f74 */
#define ram_0102  FW_U16(0x20000102)   /* fn_08000f74 */
#define ram_0106  FW_U8(0x20000106)   /* fn_08009008 fn_0800ad84 */
#define ram_0108  FW_U8(0x20000108)   /* fn_0800148c fn_080085c4 */
#define ram_0109  FW_U8(0x20000109)   /* fn_08001480 fn_0800633c fn_080085c4 */
#define ram_010a  FW_U8(0x2000010A)   /* fn_0800146c fn_080072e4 */
#define ram_010b  FW_U8(0x2000010B)   /* fn_0800146c fn_080072e4 */
#define ram_010c  FW_U8(0x2000010C)   /* fn_0800638c fn_080072e4 fn_08007b3c */
#define ram_010d  FW_U8(0x2000010D)   /* fn_0800633c fn_0800635c fn_0800638c fn_080072e4 fn_08007b3c */
#define ram_0110  FW_U16(0x20000110)   /* fn_0800791c */
#define ram_0114  FW_U8(0x20000114)   /* fn_08001620 */
#define ram_011c  FW_U32(0x2000011C)   /* fn_080016f8 fn_08009038 */
#define ram_0124  FW_U16(0x20000124)   /* fn_08003258 */
#define ram_0126  FW_U16(0x20000126)   /* fn_08003258 */
#define ram_0128  FW_U16(0x20000128)   /* fn_08003258 */
#define ram_012e  FW_U16(0x2000012E)   /* TIM16_IRQHandler */
#define ram_0130  FW_U16(0x20000130)   /* TIM16_IRQHandler fn_080014a4 fn_080088a4 */
#define ram_0134  FW_U32(0x20000134)   /* fn_08001498 fn_0800a758 */
#define ram_0138  FW_U8(0x20000138)   /* TIM16_IRQHandler */
#define ram_0139  FW_U8(0x20000139)   /* TIM16_IRQHandler */
#define ram_013a  FW_U8(0x2000013A)   /* TIM16_IRQHandler */
#define ram_013c  FW_U16(0x2000013C)   /* TIM16_IRQHandler */
#define ram_013e  FW_U16(0x2000013E)   /* fn_08002760 fn_08008694 fn_0800a02c */
#define ram_0142  FW_U8(0x20000142)   /* fn_080014b0 fn_0800270c fn_0800343c fn_0800753c fn_080075a8 */
#define ram_0143  FW_U8(0x20000143)   /* fn_080014b0 fn_0800753c fn_080075a8 */
#define ram_0144  FW_U8(0x20000144)   /* fn_0800154c fn_08007604 */
#define ram_0148  FW_U32(0x20000148)   /* fn_08009c20 fn_08009c68 */
#define ram_0151  FW_U8(0x20000151)   /* fn_08002fbc fn_08003074 fn_08003468 fn_080063e0 fn_080096dc fn_08009b00 fn_08009b78 fn_080 */
#define ram_0152  FW_U16(0x20000152)   /* fn_08003074 fn_0800a334 fn_0800af74 */
#define ram_0154  FW_U8(0x20000154)   /* fn_08001960 fn_08002854 fn_08002fbc fn_08003074 fn_0800a6e0 */
#define ram_0155  FW_U8(0x20000155)   /* fn_0800a6e0 fn_0800aacc */
#define ram_0156  FW_U8(0x20000156)   /* fn_0800a6e0 fn_0800aacc */
#define ram_0157  FW_U8(0x20000157)   /* fn_0800a6e0 fn_0800aacc */
#define ram_0160  FW_U16(0x20000160)   /* draw_release_ */
#define ram_0162  FW_U16(0x20000162)   /* draw_release_ */
#define ram_016a  FW_U8(0x2000016A)   /* fn_08009e44 */
#define ram_016c  FW_U16(0x2000016C)   /* fn_08009e44 */
#define ram_016e  FW_U16(0x2000016E)   /* fn_08009e44 */
#define ram_0180  FW_U32(0x20000180)   /* fn_08007c60 */
#define ram_0188  FW_U32(0x20000188)   /* fn_08007c60 */
#define ram_018c  FW_U32(0x2000018C)   /* fn_08007c60 */
#define ram_0190  FW_U32(0x20000190)   /* fn_08007c60 */
#define ram_019c  FW_U32(0x2000019C)   /* fn_08007c60 */
#define ram_01c0  FW_U8(0x200001C0)   /* fn_0800a3ac fn_0800a3d0 fn_0800a404 fn_0800a410 fn_0800a4cc fn_0800a4e0 fn_0800a518 */
#define ram_01c2  FW_U16(0x200001C2)   /* fn_08001330 fn_08001378 fn_0800a410 */
#define ram_01c4  FW_U16(0x200001C4)   /* fn_08001330 fn_08001378 fn_0800a410 */
#define ram_01c6  FW_U16(0x200001C6)   /* fn_08001330 fn_08001378 */
#define ram_01c8  FW_U32(0x200001C8)   /* HAL_GetTick HAL_IncTick */
#define ram_01cc  FW_U32(0x200001CC)   /* HAL_InitTick HAL_RCC_ClockConfig HAL_RCC_OscConfig */
#define ram_01d0  FW_U32(0x200001D0)   /* HAL_IncTick HAL_InitTick */
#define ram_01ec  FW_U32(0x200001EC)   /* lptim_init */
#define ram_01f0  FW_U32(0x200001F0)   /* lptim_init */
#define ram_01f8  FW_U8(0x200001F8)   /* fn_08001008 fn_080017bc fn_0800347c fn_0800638c fn_08007b3c fn_080091ac fn_08009a5c fn_080 */
#define ram_01f9  FW_U8(0x200001F9)   /* fn_0800791c */
#define ram_01fa  FW_U16(0x200001FA)   /* TIM16_IRQHandler fn_08008694 fn_08009d50 fn_08009dd0 fn_0800a02c fn_0800ae00 */
#define ram_01fc  FW_U16(0x200001FC)   /* fn_0800ae00 */
#define ram_01fe  FW_U16(0x200001FE)   /* TIM16_IRQHandler fn_080015f8 fn_08008258 fn_08009bf4 fn_0800ae00 */
#define ram_0200  FW_U16(0x20000200)   /* TIM16_IRQHandler draw_debounce_ fn_080014b0 fn_08003074 fn_08003258 fn_080096dc fn_08009b0 */
#define ram_0204  FW_U32(0x20000204)   /* DMA1_Channel1_IRQHandler fn_08009364 */
#define ram_0208  FW_U32(0x20000208)   /* DMA1_Channel1_IRQHandler fn_080016f8 fn_08006400 fn_08009038 fn_0800adac */
#define ram_020c  FW_U32(0x2000020C)   /* fn_08009364 */
#define ram_0210  FW_U32(0x20000210)   /* fn_08009364 */
#define ram_0214  FW_U32(0x20000214)   /* fn_08000fd4 fn_08001008 fn_08001218 fn_080017bc fn_08006ae4 fn_08009174 fn_080091ac fn_080 */
#define ram_0218  FW_U8(0x20000218)   /* fn_080079dc fn_08009128 */
#define ram_021a  FW_U16(0x2000021A)   /* fn_080014b0 fn_080026f8 fn_0800753c fn_0800a3d0 fn_0800a410 fn_0800a4e0 */
#define ram_021c  FW_U32(0x2000021C)   /* TIM16_IRQHandler fn_0800167c fn_0800791c fn_08007b0c fn_08008798 fn_0800adac fn_0800ae00 */
#define ram_0220  FW_U32(0x20000220)   /* fn_0800791c */
#define ram_0228  FW_U8(0x20000228)   /* TIM16_IRQHandler fn_08001c14 fn_08002090 fn_080024f0 fn_08003258 fn_080072e4 fn_080079dc f */
#define ram_0229  FW_U8(0x20000229)   /* fn_08009364 fn_08009874 fn_08009904 */
#define ram_022a  FW_U8(0x2000022A)   /* fn_08009364 fn_08009904 fn_0800adac */
#define ram_022c  FW_U16(0x2000022C)   /* fn_08009364 fn_08009904 */
#define ram_022e  FW_U16(0x2000022E)   /* fn_08009364 fn_08009904 */
#define ram_0230  FW_U16(0x20000230)   /* TIM16_IRQHandler fn_08009874 fn_0800ae00 */
#define ram_0234  FW_U32(0x20000234)   /* fn_08008694 fn_0800a02c */
#define ram_0238  FW_U32(0x20000238)   /* fn_08008694 fn_0800a02c */
#define ram_023e  FW_U16(0x2000023E)   /* fn_080014b0 fn_0800270c fn_0800753c fn_080075a8 */
#define ram_0244  FW_U16(0x20000244)   /* draw_debounce_ draw_hold_count_ */
#define ram_0246  FW_U16(0x20000246)   /* draw_debounce_ draw_hold_count_ */
#define ram_0248  FW_U16(0x20000248)   /* draw_hold_count_ fn_080027f8 */
#define ram_024a  FW_U16(0x2000024A)   /* fn_080027bc */
#define ram_024c  FW_U16(0x2000024C)   /* fn_080027bc fn_08006b5c */
#define ram_024e  FW_U16(0x2000024E)   /* draw_debounce_ draw_hold_count_ fn_080027f8 */
#define ram_02b8  FW_U32(0x200002B8)   /* fn_08000fd4 fn_08001218 fn_08009174 */
#define ram_02bc  FW_U32(0x200002BC)   /* fn_08000fd4 fn_08001218 fn_08009174 */
#define ram_02c0  FW_U32(0x200002C0)   /* fn_08001218 */
#define ram_02c4  FW_U32(0x200002C4)   /* fn_08001218 */
#define ram_02d0  FW_U16(0x200002D0)   /* fn_08003258 fn_080079dc fn_08009128 */
#define ram_02d2  FW_U16(0x200002D2)   /* fn_08002748 fn_08002760 fn_08006b90 */
#define ram_02d4  FW_U16(0x200002D4)   /* fn_08002754 fn_08002760 fn_08006dac */
#define ram_02d6  FW_U16(0x200002D6)   /* DMA1_Channel1_IRQHandler fn_08001620 fn_080026ec fn_08006b90 fn_08006dac */
#define ram_02d8  FW_U16(0x200002D8)   /* DMA1_Channel1_IRQHandler fn_08006b90 fn_08006dac */
#define ram_02f0  FW_U32(0x200002F0)   /* fn_08000a24 */
#define ram_02f4  FW_U32(0x200002F4)   /* fn_08000a24 */
#define ram_02f8  FW_U32(0x200002F8)   /* fn_08000a24 */
#define ram_02fc  FW_U32(0x200002FC)   /* fn_08000a24 */
#define ram_0300  FW_U32(0x20000300)   /* fn_08000a24 */
#define ram_0304  FW_U8(0x20000304)   /* fn_08000a24 */
#define ram_0305  FW_U8(0x20000305)   /* fn_08000a24 */
#define ram_0306  FW_U8(0x20000306)   /* fn_08000a24 */
#define ram_0308  FW_U32(0x20000308)   /* fn_08000a24 */
#define ram_030c  FW_U32(0x2000030C)   /* fn_08000a24 */
#define ram_031c  FW_U32(0x2000031C)   /* DMA1_Channel1_IRQHandler */
#define ram_03d0  FW_U32(0x200003D0)   /* HAL_ADC_MspInit */
#define ram_03d4  FW_U32(0x200003D4)   /* HAL_ADC_MspInit */
#define ram_03d8  FW_U32(0x200003D8)   /* HAL_ADC_MspInit */
#define ram_03dc  FW_U32(0x200003DC)   /* HAL_ADC_MspInit */
#define ram_03e0  FW_U32(0x200003E0)   /* HAL_ADC_MspInit */
#define ram_03e4  FW_U32(0x200003E4)   /* HAL_ADC_MspInit */
#define ram_03e8  FW_U32(0x200003E8)   /* HAL_ADC_MspInit */
#define ram_03f0  FW_U32(0x200003F0)   /* HAL_ADC_MspInit */
#define ram_0414  FW_U32(0x20000414)   /* fn_08008958 */
#define ram_0418  FW_U32(0x20000418)   /* fn_08008958 */
#define ram_041c  FW_U32(0x2000041C)   /* fn_08008958 */
#define ram_0420  FW_U32(0x20000420)   /* fn_08008958 */
#define ram_0424  FW_U32(0x20000424)   /* fn_08008958 */
#define ram_0428  FW_U32(0x20000428)   /* fn_08008958 */
#define ram_0454  FW_U32(0x20000454)   /* fn_08008b50 */
#define ram_0458  FW_U32(0x20000458)   /* fn_08008b50 */
#define ram_045c  FW_U32(0x2000045C)   /* fn_08008b50 */
#define ram_0460  FW_U32(0x20000460)   /* fn_08008b50 */
#define ram_0464  FW_U32(0x20000464)   /* fn_08008b50 */
#define ram_0468  FW_U32(0x20000468)   /* fn_08008b50 */
#define ram_0490  FW_U32(0x20000490)   /* fn_08008b50 */
#define ram_0494  FW_U32(0x20000494)   /* fn_08008b50 */
#define ram_0498  FW_U32(0x20000498)   /* fn_08008b50 */
#define ram_049c  FW_U32(0x2000049C)   /* fn_08008b50 */
#define ram_04a0  FW_U32(0x200004A0)   /* fn_08008b50 */
#define ram_04a4  FW_U32(0x200004A4)   /* fn_08008b50 */
#define ram_04a8  FW_U32(0x200004A8)   /* fn_08008b50 */
#define ram_04b0  FW_U32(0x200004B0)   /* fn_08008be8 */
#define ram_04b4  FW_U32(0x200004B4)   /* fn_08008be8 */
#define ram_04b8  FW_U32(0x200004B8)   /* fn_08008be8 */
#define ram_04bc  FW_U32(0x200004BC)   /* fn_08008be8 */
#define ram_04c0  FW_U32(0x200004C0)   /* fn_08008be8 */
#define ram_04c4  FW_U32(0x200004C4)   /* fn_08008be8 */
#define ram_04ec  FW_U32(0x200004EC)   /* fn_08008be8 */
#define ram_04f0  FW_U32(0x200004F0)   /* fn_08008be8 */
#define ram_04f4  FW_U32(0x200004F4)   /* fn_08008be8 */
#define ram_04f8  FW_U32(0x200004F8)   /* fn_08008be8 */
#define ram_04fc  FW_U32(0x200004FC)   /* fn_08008be8 */
#define ram_0500  FW_U32(0x20000500)   /* fn_08008be8 */
#define ram_0504  FW_U32(0x20000504)   /* fn_08008be8 */
#define ram_050c  FW_U32(0x2000050C)   /* fn_080088d4 */
#define ram_0510  FW_U32(0x20000510)   /* fn_080088d4 */
#define ram_0514  FW_U32(0x20000514)   /* fn_080088d4 */
#define ram_0518  FW_U32(0x20000518)   /* fn_080088d4 */
#define ram_051c  FW_U32(0x2000051C)   /* fn_080088d4 */
#define ram_0520  FW_U32(0x20000520)   /* fn_080088d4 */
#define ram_0548  FW_U32(0x20000548)   /* fn_080088d4 */
#define ram_054c  FW_U32(0x2000054C)   /* fn_080088d4 */
#define ram_0550  FW_U32(0x20000550)   /* fn_080088d4 */
#define ram_0554  FW_U32(0x20000554)   /* fn_080088d4 */
#define ram_0558  FW_U32(0x20000558)   /* fn_080088d4 */
#define ram_055c  FW_U32(0x2000055C)   /* fn_080088d4 */
#define ram_0560  FW_U32(0x20000560)   /* fn_080088d4 */
#define ram_0968  FW_U32(0x20000968)   /* spi_init_variant_ */
#define ram_096c  FW_U32(0x2000096C)   /* spi_init_variant_ */
#define ram_0970  FW_U32(0x20000970)   /* spi_init_variant_ */
#define ram_0974  FW_U32(0x20000974)   /* spi_init_variant_ */
#define ram_0978  FW_U32(0x20000978)   /* spi_init_variant_ */
#define ram_097c  FW_U32(0x2000097C)   /* spi_init_variant_ */
#define ram_0980  FW_U32(0x20000980)   /* spi_init_variant_ */
#define ram_0984  FW_U32(0x20000984)   /* spi_init_variant_ */
#define ram_09a4  FW_U32(0x200009A4)   /* DMA1_Channel2_3_IRQHandler fn_08006448 */
#define ram_09b4  FW_U32(0x200009B4)   /* fn_08006448 */
#define ram_09b8  FW_U32(0x200009B8)   /* fn_08006448 */
#define ram_09bc  FW_U32(0x200009BC)   /* fn_08006448 */
#define ram_09c0  FW_U32(0x200009C0)   /* fn_08006448 */
#define ram_09c4  FW_U32(0x200009C4)   /* fn_08006448 */
#define ram_09c8  FW_U32(0x200009C8)   /* fn_08006448 */
#define ram_09cc  FW_U32(0x200009CC)   /* fn_08006448 */
#define ram_09d0  FW_U32(0x200009D0)   /* fn_08006448 */
#define ram_09d8  FW_U32(0x200009D8)   /* fn_08006448 */
#define ram_09fc  FW_U32(0x200009FC)   /* fn_08007b8c fn_08007bec */
#define ram_0a00  FW_U32(0x20000A00)   /* fn_08007b8c fn_08007bec */
#define ram_0a04  FW_U32(0x20000A04)   /* fn_08007b8c fn_08007bec */
#define ram_0a08  FW_U32(0x20000A08)   /* fn_08007b8c fn_08007bec */
#define ram_0a0c  FW_U32(0x20000A0C)   /* fn_08007b8c fn_08007bec */
#define ram_0a10  FW_U32(0x20000A10)   /* fn_08007b8c fn_08007bec */
#define ram_0a14  FW_U32(0x20000A14)   /* fn_08007b8c fn_08007bec */
#define ram_0a18  FW_U32(0x20000A18)   /* fn_08007b8c fn_08007bec */
#define ram_0a3c  FW_U32(0x20000A3C)   /* DMA1_Channel2_3_IRQHandler */
#define ram_0a4c  FW_U32(0x20000A4C)   /* fn_080054c4 */
#define ram_0a50  FW_U32(0x20000A50)   /* fn_080054c4 */
#define ram_0a54  FW_U32(0x20000A54)   /* fn_080054c4 */
#define ram_0a58  FW_U32(0x20000A58)   /* fn_080054c4 */
#define ram_0a5c  FW_U32(0x20000A5C)   /* fn_080054c4 */
#define ram_0a60  FW_U32(0x20000A60)   /* fn_080054c4 */
#define ram_0a64  FW_U32(0x20000A64)   /* fn_080054c4 */
#define ram_0a6c  FW_U32(0x20000A6C)   /* fn_080054c4 */
#define ram_0a8c  FW_U32(0x20000A8C)   /* fn_08007620 */
#define ram_0a90  FW_U32(0x20000A90)   /* fn_08007620 */
#define ram_0a94  FW_U8(0x20000A94)   /* fn_08007620 */
#define ram_0a98  FW_U32(0x20000A98)   /* fn_08007620 */
#define ram_0aa0  FW_U32(0x20000AA0)   /* fn_08007620 */
#define ram_0ca8  FW_U32(0x20000CA8)   /* iwdg_init */
#define ram_0cac  FW_U32(0x20000CAC)   /* iwdg_init */
#define ram_0cb0  FW_U32(0x20000CB0)   /* fn_08007acc fn_08007b0c fn_08008798 */
#define ram_0cb4  FW_U32(0x20000CB4)   /* fn_08007acc fn_08007b0c fn_08008798 */
#define ram_0cb8  FW_U32(0x20000CB8)   /* fn_08007acc */
#define ram_0cbc  FW_U32(0x20000CBC)   /* fn_08007acc */
#define ram_0d30  FW_U8(0x20000D30)   /* HAL_FLASHEx_Erase HAL_FLASH_Program */
#define ram_0d34  FW_U32(0x20000D34)   /* FLASH_Program_Page_ FLASH_Program_Word_ */
