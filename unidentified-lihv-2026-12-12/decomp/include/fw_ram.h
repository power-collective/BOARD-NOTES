/*
 * fw_ram.h -- the stock firmware's SRAM variables (unidentified LiHV board), at fixed addresses.
 *
 * Layout (ARMCC scatter table at 0x0800737C):
 *   0x20000000..0x20000763  .data (RLE-compressed image at 0x0800739C; 0x000..0x0BF = vector table copy)
 *   0x20000764..0x200011B7  .bss + stack (initial SP 0x200011B8)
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
#define g_flags            FW_U32(0x200000CC)   /* TIM16 1 ms callback flags (bit0 = 1 ms tick), as on BD0053 */
#define htim16             FW_HANDLE(0x20000764)   /* TIM16 handle (1 ms tick) */
#define htim3              FW_HANDLE(0x200007E4)   /* TIM3 handle (heater PWM CH3 PB0 / CH4 PB1) */
#define hrtc               FW_HANDLE(0x20000888)   /* RTC handle */
#define hiwdg              FW_HANDLE(0x2000089C)   /* IWDG handle (~3.9 s) */
#define g_adc_buf          FW_PTR(volatile uint16_t, 0x200008A8)   /* ADC DMA buffer; backward scan of ch12, 7, 6, 2 -> [VREFINT, PA7, PA6, PA2] x4 */
#define hadc               FW_HANDLE(0x200008F8)   /* ADC handle (.DMA_Handle at +0x30 = &hdma_adc) */
#define hdma_adc           FW_HANDLE(0x20000AF8)   /* DMA1 channel 1 handle for the ADC */
#define hlptim             FW_HANDLE(0x20000B8C)   /* LPTIM1 handle */
#define htim_ws            FW_HANDLE(0x20000BC8)   /* TIM1 CH2 handle of a dead WS2812-style DMA driver (never initialised) */
#define hdma_ws            FW_HANDLE(0x20000C08)   /* its DMA1 channel 2 handle */

/* ---- not yet understood (tools/ramscan.py) ---------------------------------------------- */
#define ram_00e0  FW_U32(0x200000E0)   /* fn_0800660c */
#define ram_00e4  FW_U8(0x200000E4)   /* EXTI0_1_IRQHandler EXTI2_3_IRQHandler EXTI4_15_IRQHandler fn_0800660c */
#define ram_00e8  FW_U8(0x200000E8)   /* fn_080008a0 fn_08000ddc fn_08001d6c fn_08004c50 fn_080050f0 fn_08005d58 fn_08005ed0 fn_080 */
#define ram_00ec  FW_U8(0x200000EC)   /* HAL_ADC_ConvHalfCpltCallback HAL_ADC_LevelOutOfWindowCallback fn_08000730 fn_08001d6c fn_0 */
#define ram_00f0  FW_U8(0x200000F0)   /* fn_080008a0 fn_08000ddc fn_0800131c fn_08001d6c fn_080050f0 fn_08005ed0 fn_0800660c fn_080 */
#define ram_00f4  FW_U8(0x200000F4)   /* fn_08001d6c fn_080050f0 fn_08005ed0 fn_08006e20 */
#define ram_00f5  FW_U8(0x200000F5)   /* fn_08000ddc */
#define ram_00f6  FW_U8(0x200000F6)   /* fn_080008a0 fn_08000ddc fn_0800131c fn_08001890 fn_0800190c fn_08001998 fn_08001d6c fn_080 */
#define ram_00f8  FW_U32(0x200000F8)   /* fn_080008a0 fn_08000ddc fn_08001818 fn_08001d6c fn_08004c50 fn_08005d58 fn_08005ed0 fn_080 */
#define ram_00fd  FW_U8(0x200000FD)   /* fn_080050f0 fn_08005ed0 */
#define ram_0102  FW_U8(0x20000102)   /* fn_080008a0 */
#define ram_0104  FW_U16(0x20000104)   /* fn_080008a0 */
#define ram_0106  FW_U16(0x20000106)   /* fn_08005ed0 */
#define ram_0108  FW_U32(0x20000108)   /* fn_08001d6c fn_080050f0 fn_08005ed0 fn_08006cb8 fn_08006e20 */
#define ram_010c  FW_U32(0x2000010C)   /* fn_08004c50 fn_08005d58 fn_08005ed0 */
#define ram_0110  FW_U16(0x20000110)   /* fn_08004c50 fn_08005d58 */
#define ram_0112  FW_U8(0x20000112)   /* fn_08005d58 */
#define ram_0113  FW_U8(0x20000113)   /* fn_08005d58 fn_08005ed0 */
#define ram_0114  FW_U32(0x20000114)   /* fn_0800131c fn_08001d6c fn_08004ea8 fn_0800507c fn_080050f0 fn_08005ed0 fn_08006e20 */
#define ram_0118  FW_U16(0x20000118)   /* fn_080050f0 fn_08006e20 */
#define ram_011a  FW_U16(0x2000011A)   /* fn_080050f0 fn_08006e20 */
#define ram_011c  FW_U8(0x2000011C)   /* fn_08005e84 */
#define ram_011e  FW_U8(0x2000011E)   /* fn_080008a0 fn_08000b68 fn_08000ddc fn_0800131c fn_08001d6c fn_08004ea8 fn_080050f0 fn_080 */
#define ram_0120  FW_U16(0x20000120)   /* fn_080008a0 fn_08000ddc fn_08001d6c fn_08005ed0 fn_08006e20 */
#define ram_0124  FW_U32(0x20000124)   /* fn_080050f0 fn_08005ed0 */
#define ram_0128  FW_U32(0x20000128)   /* fn_08005ed0 fn_08006e20 */
#define ram_012c  FW_U32(0x2000012C)   /* fn_080008a0 fn_08005ed0 */
#define ram_0130  FW_U32(0x20000130)   /* fn_08005ed0 fn_08006e20 */
#define ram_0134  FW_U16(0x20000134)   /* fn_080008a0 fn_08000ddc fn_08005ed0 */
#define ram_0138  FW_U16(0x20000138)   /* fn_08000244 fn_080008a0 fn_08000ddc fn_08001d6c fn_080050f0 fn_08005c74 fn_08005e84 fn_080 */
#define ram_013c  FW_U8(0x2000013C)   /* fn_08006e20 */
#define ram_0140  FW_U32(0x20000140)   /* fn_08005c74 */
#define ram_0144  FW_U16(0x20000144)   /* fn_080050f0 */
#define ram_0146  FW_U8(0x20000146)   /* fn_08004c50 */
#define ram_014a  FW_U16(0x2000014A)   /* fn_080015ac fn_08001890 fn_080050f0 fn_08005ed0 */
#define ram_014c  FW_U16(0x2000014C)   /* fn_0800190c fn_080050f0 fn_08005ed0 */
#define ram_014e  FW_U16(0x2000014E)   /* fn_080050f0 */
#define ram_0150  FW_U16(0x20000150)   /* fn_080008a0 fn_0800131c fn_08005ed0 */
#define ram_0152  FW_U8(0x20000152)   /* fn_080050f0 */
#define ram_0154  FW_U16(0x20000154)   /* fn_08005ed0 */
#define ram_0156  FW_U8(0x20000156)   /* fn_08005ed0 */
#define ram_0158  FW_U16(0x20000158)   /* fn_08005ed0 */
#define ram_015a  FW_U16(0x2000015A)   /* fn_08004f00 fn_08005ed0 */
#define ram_015c  FW_U32(0x2000015C)   /* fn_080008a0 fn_08000ddc fn_0800131c */
#define ram_0160  FW_U16(0x20000160)   /* fn_080008a0 fn_08001818 fn_08005ed0 */
#define ram_0164  FW_U32(0x20000164)   /* fn_080050f0 fn_08005ed0 */
#define ram_0168  FW_U16(0x20000168)   /* fn_08000b68 */
#define ram_016a  FW_U8(0x2000016A)   /* fn_080008a0 fn_08000ddc fn_080015ac fn_080019c4 fn_08001d6c fn_080050f0 fn_08005ed0 fn_080 */
#define ram_0172  FW_U16(0x20000172)   /* fn_08000ddc */
#define ram_0178  FW_U16(0x20000178)   /* fn_080008a0 fn_080050f0 */
#define ram_017a  FW_U16(0x2000017A)   /* fn_080050f0 */
#define ram_017c  FW_U8(0x2000017C)   /* fn_08000ddc fn_08004f00 */
#define ram_017d  FW_U8(0x2000017D)   /* fn_080008a0 fn_08001818 fn_08005ed0 fn_08006e20 */
#define ram_017e  FW_U8(0x2000017E)   /* fn_08001890 fn_08005ed0 */
#define ram_0180  FW_U32(0x20000180)   /* reset_cause_capture */
#define ram_01ac  FW_U32(0x200001AC)   /* fn_0800660c */
#define ram_021a  FW_U8(0x2000021A)   /* fn_08006e20 pls_init pls_send_chunk */
#define ram_021b  FW_U8(0x2000021B)   /* pls_send_chunk */
#define ram_0220  FW_U32(0x20000220)   /* fn_080008a0 fn_080050f0 fn_08005c74 */
#define ram_0224  FW_U8(0x20000224)   /* fn_08000ddc */
#define ram_0225  FW_U8(0x20000225)   /* fn_08000ddc */
#define ram_06cc  FW_U8(0x200006CC)   /* bcd_split */
#define ram_06cd  FW_U8(0x200006CD)   /* bcd_split */
#define ram_06ce  FW_U8(0x200006CE)   /* bcd_split */
#define ram_06cf  FW_U8(0x200006CF)   /* bcd_split fn_080011f0 fn_08001270 fn_080016a4 fn_08001734 */
#define ram_06d0  FW_U8(0x200006D0)   /* bcd_split fn_080011f0 fn_08001270 fn_080016a4 fn_08001734 */
#define ram_073c  FW_U8(0x2000073C)   /* pls_cfg_pack0 pls_send_config */
#define ram_073d  FW_U8(0x2000073D)   /* pls_cfg_pack1 pls_send_config */
#define ram_073e  FW_U8(0x2000073E)   /* pls_cfg_pack2 pls_send_config */
#define ram_073f  FW_U8(0x2000073F)   /* pls_cfg_pack3 pls_send_config */
#define ram_0758  FW_U32(0x20000758)   /* HAL_IncTick fn_080038b0 */
#define ram_075c  FW_U32(0x2000075C)   /* HAL_InitTick HAL_RCC_ClockConfig HAL_RCC_OscConfig */
#define ram_0760  FW_U32(0x20000760)   /* HAL_IncTick HAL_InitTick */
#define ram_0768  FW_U32(0x20000768)   /* tim16_init */
#define ram_076c  FW_U32(0x2000076C)   /* tim16_init */
#define ram_0770  FW_U32(0x20000770)   /* tim16_init */
#define ram_0774  FW_U32(0x20000774)   /* tim16_init */
#define ram_0778  FW_U32(0x20000778)   /* tim16_init */
#define ram_077c  FW_U32(0x2000077C)   /* tim16_init */
#define ram_07e8  FW_U32(0x200007E8)   /* fn_080068b8 */
#define ram_07ec  FW_U32(0x200007EC)   /* fn_080068b8 */
#define ram_07f0  FW_U32(0x200007F0)   /* fn_080068b8 */
#define ram_07f4  FW_U32(0x200007F4)   /* fn_080068b8 */
#define ram_07f8  FW_U32(0x200007F8)   /* fn_080068b8 */
#define ram_07fc  FW_U32(0x200007FC)   /* fn_080068b8 */
#define ram_0840  FW_U32(0x20000840)   /* fn_080068b8 */
#define ram_0844  FW_U32(0x20000844)   /* fn_080068b8 */
#define ram_0848  FW_U32(0x20000848)   /* fn_080068b8 */
#define ram_084c  FW_U32(0x2000084C)   /* fn_080068b8 */
#define ram_0850  FW_U32(0x20000850)   /* fn_080068b8 */
#define ram_0854  FW_U32(0x20000854)   /* fn_080068b8 */
#define ram_0858  FW_U32(0x20000858)   /* fn_080068b8 */
#define ram_08a0  FW_U32(0x200008A0)   /* iwdg_init */
#define ram_08a4  FW_U32(0x200008A4)   /* iwdg_init */
#define ram_08fc  FW_U32(0x200008FC)   /* fn_08000244 */
#define ram_0900  FW_U32(0x20000900)   /* fn_08000244 */
#define ram_0904  FW_U32(0x20000904)   /* fn_08000244 */
#define ram_0908  FW_U32(0x20000908)   /* fn_08000244 */
#define ram_090c  FW_U32(0x2000090C)   /* fn_08000244 */
#define ram_0910  FW_U8(0x20000910)   /* fn_08000244 */
#define ram_0911  FW_U8(0x20000911)   /* fn_08000244 */
#define ram_0912  FW_U8(0x20000912)   /* fn_08000244 */
#define ram_0914  FW_U32(0x20000914)   /* fn_08000244 */
#define ram_0918  FW_U32(0x20000918)   /* fn_08000244 */
#define ram_0928  FW_U32(0x20000928)   /* DMA1_Channel1_IRQHandler */
#define ram_0938  FW_U32(0x20000938)   /* fn_08000244 */
#define ram_093c  FW_U32(0x2000093C)   /* fn_08000244 */
#define ram_09d0  FW_U32(0x200009D0)   /* cfg_save */
#define ram_09d8  FW_U32(0x200009D8)   /* cfg_save */
#define ram_09dc  FW_U32(0x200009DC)   /* cfg_load */
#define ram_09e0  FW_U32(0x200009E0)   /* cfg_load */
#define ram_09e4  FW_U32(0x200009E4)   /* cfg_load */
#define ram_0a50  FW_U8(0x20000A50)   /* pls_cfg_defaults pls_send_marker */
#define ram_0a51  FW_U8(0x20000A51)   /* pls_cfg_defaults pls_send_marker */
#define ram_0a52  FW_U8(0x20000A52)   /* pls_cfg_defaults pls_cfg_pack1 pls_fill pls_send_chunk */
#define ram_0a53  FW_U8(0x20000A53)   /* pls_cfg_defaults pls_cfg_pack1 pls_fill */
#define ram_0a54  FW_U8(0x20000A54)   /* pls_cfg_defaults pls_cfg_pack1 */
#define ram_0a55  FW_U8(0x20000A55)   /* pls_cfg_defaults pls_cfg_pack1 */
#define ram_0a56  FW_U8(0x20000A56)   /* pls_cfg_defaults pls_cfg_pack2 */
#define ram_0a57  FW_U8(0x20000A57)   /* pls_cfg_defaults pls_cfg_pack2 */
#define ram_0a58  FW_U8(0x20000A58)   /* pls_cfg_defaults pls_cfg_pack2 */
#define ram_0a59  FW_U8(0x20000A59)   /* pls_cfg_defaults pls_cfg_pack2 */
#define ram_0a5a  FW_U8(0x20000A5A)   /* pls_cfg_defaults pls_cfg_pack2 */
#define ram_0a5b  FW_U8(0x20000A5B)   /* pls_cfg_defaults pls_cfg_pack2 */
#define ram_0a5c  FW_U8(0x20000A5C)   /* pls_cfg_defaults pls_cfg_pack0 */
#define ram_0a5d  FW_U8(0x20000A5D)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a5e  FW_U8(0x20000A5E)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a5f  FW_U8(0x20000A5F)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a60  FW_U8(0x20000A60)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a61  FW_U8(0x20000A61)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a62  FW_U8(0x20000A62)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a63  FW_U8(0x20000A63)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a64  FW_U8(0x20000A64)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0aab  FW_U8(0x20000AAB)   /* fn_080011f0 */
#define ram_0aac  FW_U8(0x20000AAC)   /* fn_080016a4 */
#define ram_0abb  FW_U8(0x20000ABB)   /* fn_08001270 */
#define ram_0abc  FW_U8(0x20000ABC)   /* fn_080011f0 fn_08001270 */
#define ram_0ac0  FW_U8(0x20000AC0)   /* fn_080011f0 */
#define ram_0ac1  FW_U8(0x20000AC1)   /* fn_08001270 */
#define ram_0adb  FW_U8(0x20000ADB)   /* fn_08001734 */
#define ram_0afc  FW_U32(0x20000AFC)   /* HAL_ADC_MspInit */
#define ram_0b00  FW_U32(0x20000B00)   /* HAL_ADC_MspInit */
#define ram_0b04  FW_U32(0x20000B04)   /* HAL_ADC_MspInit */
#define ram_0b08  FW_U32(0x20000B08)   /* HAL_ADC_MspInit */
#define ram_0b0c  FW_U32(0x20000B0C)   /* HAL_ADC_MspInit */
#define ram_0b10  FW_U32(0x20000B10)   /* HAL_ADC_MspInit */
#define ram_0b14  FW_U32(0x20000B14)   /* HAL_ADC_MspInit */
#define ram_0b1c  FW_U32(0x20000B1C)   /* HAL_ADC_MspInit */
#define ram_0b90  FW_U32(0x20000B90)   /* lptim_init */
#define ram_0b94  FW_U32(0x20000B94)   /* lptim_init */
#define ram_0b9c  FW_U32(0x20000B9C)   /* fn_080023c8 */
#define ram_0bb0  FW_U8(0x20000BB0)   /* HAL_FLASHEx_Erase HAL_FLASH_Program */
#define ram_0bb4  FW_U32(0x20000BB4)   /* FLASH_Program_Page_ FLASH_Program_Word_ */
#define ram_0bf0  FW_U32(0x20000BF0)   /* DMA1_Channel2_3_IRQHandler */
#define ram_0c08  FW_U32(0x20000C08)   /* fn_08006d58 */
#define ram_0c0c  FW_U32(0x20000C0C)   /* fn_08006d58 */
#define ram_0c10  FW_U32(0x20000C10)   /* fn_08006d58 */
#define ram_0c14  FW_U32(0x20000C14)   /* fn_08006d58 */
#define ram_0c18  FW_U32(0x20000C18)   /* fn_08006d58 */
#define ram_0c1c  FW_U32(0x20000C1C)   /* fn_08006d58 */
#define ram_0c20  FW_U32(0x20000C20)   /* fn_08006d58 */
#define ram_0c24  FW_U32(0x20000C24)   /* fn_08006d58 */
