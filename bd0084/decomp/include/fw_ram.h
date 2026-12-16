/*
 * fw_ram.h -- the stock firmware's SRAM variables (BD0084 board), at fixed addresses.
 *
 * Layout (ARMCC scatter table at 0x080080F8):
 *   0x20000000..0x20000787  .data (LZ-compressed image at 0x08008118; 0x000..0x0BF = vector table copy)
 *   0x20000788..0x20001077  .bss + stack (initial SP 0x20001078)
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
#define g_flags            FW_U32(0x200000CC)   /* TIM16 1 ms callback flags (bit0 = 1 ms tick), as on BD0085 */
#define htim16             FW_HANDLE(0x20000788)   /* TIM16 handle (1 ms tick) */
#define htim3              FW_HANDLE(0x20000808)   /* TIM3 handle (heater PWM CH3 PB0 / CH4 PB1) */
#define hrtc               FW_HANDLE(0x200008AC)   /* RTC handle */
#define hiwdg              FW_HANDLE(0x200008C0)   /* IWDG handle (~3.9 s) */
#define g_adc_buf          FW_PTR(volatile uint16_t, 0x200008CC)   /* ADC DMA buffer; backward scan of ch12, 7, 6, 2 -> [VREFINT, PA7, PA6, PA2] x4 (as BD0085) */
#define hadc               FW_HANDLE(0x2000091C)   /* ADC handle (.DMA_Handle at +0x30 = &hdma_adc) */
#define hdma_adc           FW_HANDLE(0x20000B1C)   /* DMA1 channel 1 handle for the ADC */
#define hlptim             FW_HANDLE(0x20000BB0)   /* LPTIM1 handle */
#define htim1              FW_HANDLE(0x20000C38)   /* TIM1 handle (10 kHz update interrupt; new vs BD0085) */

/* ---- not yet understood (tools/ramscan.py) ---------------------------------------------- */
#define ram_00e0  FW_U32(0x200000E0)   /* fn_08007148 */
#define ram_00e4  FW_U8(0x200000E4)   /* EXTI0_1_IRQHandler EXTI2_3_IRQHandler EXTI4_15_IRQHandler fn_08007148 */
#define ram_00e8  FW_U8(0x200000E8)   /* fn_08000ae4 fn_08000dd0 fn_080020c0 fn_08004ccc fn_08005510 fn_08006028 fn_08006a00 fn_080 */
#define ram_00ec  FW_U8(0x200000EC)   /* HAL_ADC_ConvHalfCpltCallback HAL_ADC_LevelOutOfWindowCallback fn_08000974 fn_080020c0 fn_0 */
#define ram_00f0  FW_U8(0x200000F0)   /* fn_08000ae4 fn_08000dd0 fn_0800120c fn_080020c0 fn_08006a00 fn_08007148 fn_08007a98 */
#define ram_00f4  FW_U8(0x200000F4)   /* fn_080020c0 fn_08005510 fn_08006a00 fn_08007a98 */
#define ram_00f5  FW_U8(0x200000F5)   /* fn_08000dd0 */
#define ram_00f6  FW_U8(0x200000F6)   /* fn_08000ae4 fn_08000dd0 fn_0800120c fn_08001950 fn_08001c10 fn_08001de4 fn_080020c0 fn_080 */
#define ram_00f8  FW_U32(0x200000F8)   /* fn_08000ae4 fn_08000dd0 fn_08001678 fn_08001950 fn_080020c0 fn_08004ccc fn_08006028 fn_080 */
#define ram_00fd  FW_U8(0x200000FD)   /* fn_08005510 fn_08006a00 */
#define ram_0102  FW_U8(0x20000102)   /* fn_08000ae4 */
#define ram_0104  FW_U16(0x20000104)   /* fn_08000ae4 */
#define ram_0106  FW_U16(0x20000106)   /* fn_08006a00 */
#define ram_0108  FW_U32(0x20000108)   /* fn_080020c0 fn_08005510 fn_08006a00 fn_08007990 fn_08007a98 */
#define ram_010c  FW_U32(0x2000010C)   /* fn_08004ccc fn_08006028 fn_08006a00 */
#define ram_0110  FW_U16(0x20000110)   /* fn_08004ccc fn_08006028 */
#define ram_0112  FW_U8(0x20000112)   /* fn_08006028 */
#define ram_0113  FW_U8(0x20000113)   /* fn_08006028 fn_08006a00 */
#define ram_0114  FW_U32(0x20000114)   /* fn_080020c0 fn_08005510 fn_08006a00 fn_08007a98 */
#define ram_0118  FW_U16(0x20000118)   /* fn_08005510 fn_08007a98 */
#define ram_011a  FW_U16(0x2000011A)   /* fn_08005510 fn_08007a98 */
#define ram_011c  FW_U8(0x2000011C)   /* fn_08006840 */
#define ram_011e  FW_U8(0x2000011E)   /* fn_08000ae4 fn_08000dd0 fn_0800120c fn_080020c0 fn_08005510 fn_08005f44 fn_08006244 fn_080 */
#define ram_0120  FW_U16(0x20000120)   /* fn_08000ae4 fn_08000dd0 fn_080020c0 fn_08006a00 fn_08007a98 */
#define ram_0124  FW_U32(0x20000124)   /* fn_08005510 fn_08006a00 */
#define ram_0128  FW_U32(0x20000128)   /* fn_08006a00 fn_08007a98 */
#define ram_012c  FW_U32(0x2000012C)   /* fn_08000ae4 fn_08006a00 */
#define ram_0130  FW_U32(0x20000130)   /* fn_08006a00 fn_08007a98 */
#define ram_0134  FW_U16(0x20000134)   /* fn_08000ae4 fn_08000dd0 fn_08006a00 */
#define ram_0138  FW_U16(0x20000138)   /* fn_0800046c fn_08000ae4 fn_08000dd0 fn_080020c0 fn_08005510 fn_08005f44 fn_08006840 fn_080 */
#define ram_013c  FW_U8(0x2000013C)   /* fn_08007a98 */
#define ram_0140  FW_U32(0x20000140)   /* fn_08005f44 */
#define ram_0144  FW_U16(0x20000144)   /* fn_08005510 */
#define ram_0146  FW_U8(0x20000146)   /* fn_08004ccc */
#define ram_014a  FW_U16(0x2000014A)   /* fn_08001678 fn_08001c10 fn_08001de4 fn_08005510 fn_08006a00 */
#define ram_014e  FW_U16(0x2000014E)   /* fn_08005510 */
#define ram_0150  FW_U16(0x20000150)   /* fn_08000ae4 fn_0800120c fn_08006a00 */
#define ram_0152  FW_U8(0x20000152)   /* fn_08005510 */
#define ram_0154  FW_U16(0x20000154)   /* fn_08006a00 */
#define ram_0156  FW_U8(0x20000156)   /* fn_08006a00 */
#define ram_0158  FW_U16(0x20000158)   /* fn_08006a00 */
#define ram_015a  FW_U16(0x2000015A)   /* fn_08004f70 fn_08006a00 */
#define ram_015c  FW_U32(0x2000015C)   /* fn_08000ae4 fn_08000dd0 fn_0800120c */
#define ram_0160  FW_U16(0x20000160)   /* fn_08000ae4 fn_08001950 */
#define ram_0164  FW_U8(0x20000164)   /* fn_08000ae4 fn_08000dd0 fn_08001678 fn_08001fb0 fn_080020c0 fn_08005510 fn_08006a00 fn_080 */
#define ram_016c  FW_U16(0x2000016C)   /* fn_08000dd0 */
#define ram_0170  FW_U32(0x20000170)   /* fn_08005510 fn_08006a00 */
#define ram_0178  FW_U16(0x20000178)   /* fn_08000ae4 fn_08005510 */
#define ram_017c  FW_U8(0x2000017C)   /* fn_08000dd0 fn_08004f70 fn_08006a00 */
#define ram_017d  FW_U8(0x2000017D)   /* fn_08000ae4 fn_08000dd0 fn_08001950 fn_08004f70 fn_08006a00 fn_08007a98 */
#define ram_0180  FW_U32(0x20000180)   /* reset_cause_capture */
#define ram_018a  FW_U8(0x2000018A)   /* bcd_split */
#define ram_018b  FW_U8(0x2000018B)   /* bcd_split */
#define ram_018c  FW_U8(0x2000018C)   /* bcd_split */
#define ram_018d  FW_U8(0x2000018D)   /* bcd_split fn_080018cc fn_08006190 */
#define ram_018e  FW_U8(0x2000018E)   /* bcd_split fn_080018cc fn_08006190 */
#define ram_01b0  FW_U32(0x200001B0)   /* fn_08007148 */
#define ram_021e  FW_U8(0x2000021E)   /* fn_08007a98 pls_init pls_send_chunk */
#define ram_021f  FW_U8(0x2000021F)   /* pls_send_chunk */
#define ram_0224  FW_U32(0x20000224)   /* fn_0800046c */
#define ram_022b  FW_U8(0x2000022B)   /* fn_08001c10 fn_08001de4 */
#define ram_022c  FW_U32(0x2000022C)   /* fn_08000ae4 fn_08005510 fn_08005f44 */
#define ram_0230  FW_U8(0x20000230)   /* fn_08000dd0 fn_08001678 */
#define ram_0231  FW_U8(0x20000231)   /* fn_08000dd0 */
#define ram_0232  FW_U8(0x20000232)   /* fn_08000dd0 */
#define ram_0746  FW_U8(0x20000746)   /* fn_08004f70 */
#define ram_0747  FW_U8(0x20000747)   /* fn_08001950 */
#define ram_0748  FW_U8(0x20000748)   /* fn_0800120c */
#define ram_0749  FW_U8(0x20000749)   /* fn_08001678 */
#define ram_074a  FW_U8(0x2000074A)   /* fn_08001c10 */
#define ram_074b  FW_U8(0x2000074B)   /* fn_08001de4 */
#define ram_074c  FW_U8(0x2000074C)   /* pls_cfg_pack0 pls_send_config */
#define ram_074d  FW_U8(0x2000074D)   /* pls_cfg_pack1 pls_send_config */
#define ram_074e  FW_U8(0x2000074E)   /* pls_cfg_pack2 pls_send_config */
#define ram_074f  FW_U8(0x2000074F)   /* pls_cfg_pack3 pls_send_config */
#define ram_0768  FW_U32(0x20000768)   /* HAL_GetTick HAL_IncTick */
#define ram_076c  FW_U32(0x2000076C)   /* HAL_InitTick HAL_RCC_ClockConfig HAL_RCC_OscConfig */
#define ram_0770  FW_U32(0x20000770)   /* HAL_IncTick HAL_InitTick */
#define ram_0774  FW_U16(0x20000774)   /* fn_0800651c fn_08006574 fn_080067fc */
#define ram_0776  FW_U16(0x20000776)   /* fn_0800651c fn_08006574 fn_080067fc */
#define ram_0778  FW_U8(0x20000778)   /* fn_08006634 */
#define ram_077a  FW_U8(0x2000077A)   /* TIM1_BRK_UP_TRG_COM_IRQHandler */
#define ram_077c  FW_U8(0x2000077C)   /* TIM1_BRK_UP_TRG_COM_IRQHandler */
#define ram_077e  FW_U8(0x2000077E)   /* TIM1_BRK_UP_TRG_COM_IRQHandler */
#define ram_0780  FW_U8(0x20000780)   /* TIM1_BRK_UP_TRG_COM_IRQHandler */
#define ram_0782  FW_U8(0x20000782)   /* TIM1_BRK_UP_TRG_COM_IRQHandler fn_080054f4 */
#define ram_0783  FW_U8(0x20000783)   /* TIM1_BRK_UP_TRG_COM_IRQHandler fn_080054f4 */
#define ram_0784  FW_U8(0x20000784)   /* TIM1_BRK_UP_TRG_COM_IRQHandler fn_080054f4 */
#define ram_0785  FW_U8(0x20000785)   /* TIM1_BRK_UP_TRG_COM_IRQHandler fn_08006120 */
#define ram_0786  FW_U8(0x20000786)   /* TIM1_BRK_UP_TRG_COM_IRQHandler fn_08006120 */
#define ram_0787  FW_U8(0x20000787)   /* TIM1_BRK_UP_TRG_COM_IRQHandler fn_08006120 */
#define ram_078c  FW_U32(0x2000078C)   /* tim16_init */
#define ram_0790  FW_U32(0x20000790)   /* tim16_init */
#define ram_0794  FW_U32(0x20000794)   /* tim16_init */
#define ram_0798  FW_U32(0x20000798)   /* tim16_init */
#define ram_079c  FW_U32(0x2000079C)   /* tim16_init */
#define ram_07a0  FW_U32(0x200007A0)   /* tim16_init */
#define ram_080c  FW_U32(0x2000080C)   /* fn_08007590 */
#define ram_0810  FW_U32(0x20000810)   /* fn_08007590 */
#define ram_0814  FW_U32(0x20000814)   /* fn_08007590 */
#define ram_0818  FW_U32(0x20000818)   /* fn_08007590 */
#define ram_081c  FW_U32(0x2000081C)   /* fn_08007590 */
#define ram_0820  FW_U32(0x20000820)   /* fn_08007590 */
#define ram_0864  FW_U32(0x20000864)   /* fn_08007590 */
#define ram_0868  FW_U32(0x20000868)   /* fn_08007590 */
#define ram_086c  FW_U32(0x2000086C)   /* fn_08007590 */
#define ram_0870  FW_U32(0x20000870)   /* fn_08007590 */
#define ram_0874  FW_U32(0x20000874)   /* fn_08007590 */
#define ram_0878  FW_U32(0x20000878)   /* fn_08007590 */
#define ram_087c  FW_U32(0x2000087C)   /* fn_08007590 */
#define ram_08c4  FW_U32(0x200008C4)   /* iwdg_init */
#define ram_08c8  FW_U32(0x200008C8)   /* iwdg_init */
#define ram_0920  FW_U32(0x20000920)   /* fn_0800046c */
#define ram_0924  FW_U32(0x20000924)   /* fn_0800046c */
#define ram_0928  FW_U32(0x20000928)   /* fn_0800046c */
#define ram_092c  FW_U32(0x2000092C)   /* fn_0800046c */
#define ram_0930  FW_U32(0x20000930)   /* fn_0800046c */
#define ram_0934  FW_U8(0x20000934)   /* fn_0800046c */
#define ram_0935  FW_U8(0x20000935)   /* fn_0800046c */
#define ram_0936  FW_U8(0x20000936)   /* fn_0800046c */
#define ram_0938  FW_U32(0x20000938)   /* fn_0800046c */
#define ram_093c  FW_U32(0x2000093C)   /* fn_0800046c */
#define ram_094c  FW_U32(0x2000094C)   /* DMA1_Channel1_IRQHandler */
#define ram_095c  FW_U32(0x2000095C)   /* fn_0800046c */
#define ram_0960  FW_U32(0x20000960)   /* fn_0800046c */
#define ram_09f4  FW_U32(0x200009F4)   /* cfg_save */
#define ram_09fc  FW_U32(0x200009FC)   /* cfg_save */
#define ram_0a00  FW_U32(0x20000A00)   /* cfg_load */
#define ram_0a04  FW_U32(0x20000A04)   /* cfg_load */
#define ram_0a08  FW_U32(0x20000A08)   /* cfg_load */
#define ram_0a74  FW_U8(0x20000A74)   /* pls_cfg_defaults pls_send_marker */
#define ram_0a75  FW_U8(0x20000A75)   /* pls_cfg_defaults pls_send_marker */
#define ram_0a76  FW_U8(0x20000A76)   /* pls_cfg_defaults pls_cfg_pack1 pls_fill pls_send_chunk */
#define ram_0a77  FW_U8(0x20000A77)   /* pls_cfg_defaults pls_cfg_pack1 pls_fill */
#define ram_0a78  FW_U8(0x20000A78)   /* pls_cfg_defaults pls_cfg_pack1 */
#define ram_0a79  FW_U8(0x20000A79)   /* pls_cfg_defaults pls_cfg_pack1 */
#define ram_0a7a  FW_U8(0x20000A7A)   /* pls_cfg_defaults pls_cfg_pack2 */
#define ram_0a7b  FW_U8(0x20000A7B)   /* pls_cfg_defaults pls_cfg_pack2 */
#define ram_0a7c  FW_U8(0x20000A7C)   /* pls_cfg_defaults pls_cfg_pack2 */
#define ram_0a7d  FW_U8(0x20000A7D)   /* pls_cfg_defaults pls_cfg_pack2 */
#define ram_0a7e  FW_U8(0x20000A7E)   /* pls_cfg_defaults pls_cfg_pack2 */
#define ram_0a7f  FW_U8(0x20000A7F)   /* pls_cfg_defaults pls_cfg_pack2 */
#define ram_0a80  FW_U8(0x20000A80)   /* pls_cfg_defaults pls_cfg_pack0 */
#define ram_0a81  FW_U8(0x20000A81)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a82  FW_U8(0x20000A82)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a83  FW_U8(0x20000A83)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a84  FW_U8(0x20000A84)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a85  FW_U8(0x20000A85)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a86  FW_U8(0x20000A86)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a87  FW_U8(0x20000A87)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0a88  FW_U8(0x20000A88)   /* pls_cfg_defaults pls_cfg_pack3 */
#define ram_0b04  FW_U8(0x20000B04)   /* fn_080018cc */
#define ram_0b20  FW_U32(0x20000B20)   /* HAL_ADC_MspInit */
#define ram_0b24  FW_U32(0x20000B24)   /* HAL_ADC_MspInit */
#define ram_0b28  FW_U32(0x20000B28)   /* HAL_ADC_MspInit */
#define ram_0b2c  FW_U32(0x20000B2C)   /* HAL_ADC_MspInit */
#define ram_0b30  FW_U32(0x20000B30)   /* HAL_ADC_MspInit */
#define ram_0b34  FW_U32(0x20000B34)   /* HAL_ADC_MspInit */
#define ram_0b38  FW_U32(0x20000B38)   /* HAL_ADC_MspInit */
#define ram_0b40  FW_U32(0x20000B40)   /* HAL_ADC_MspInit */
#define ram_0bb4  FW_U32(0x20000BB4)   /* lptim_init */
#define ram_0bb8  FW_U32(0x20000BB8)   /* lptim_init */
#define ram_0bc0  FW_U32(0x20000BC0)   /* fn_080026bc */
#define ram_0bd4  FW_U8(0x20000BD4)   /* HAL_FLASHEx_Erase HAL_FLASH_Program */
#define ram_0bd8  FW_U32(0x20000BD8)   /* FLASH_Program_Page_ FLASH_Program_Word_ */
#define ram_0bec  FW_U8(0x20000BEC)   /* fn_08006244 fn_08006610 */
#define ram_0bed  FW_U8(0x20000BED)   /* fn_08006174 fn_08006190 fn_08006244 fn_08006634 */
#define ram_0bee  FW_U8(0x20000BEE)   /* fn_08006174 fn_08006190 fn_08006244 fn_08006634 */
#define ram_0bef  FW_U8(0x20000BEF)   /* fn_08006174 fn_08006190 fn_08006244 fn_08006634 */
#define ram_0bf0  FW_U8(0x20000BF0)   /* fn_08006174 fn_08006190 fn_08006244 fn_08006634 */
#define ram_0bf1  FW_U8(0x20000BF1)   /* fn_08006174 fn_08006244 fn_08006634 */
#define ram_0bf2  FW_U8(0x20000BF2)   /* fn_08006174 fn_08006244 fn_080065e4 fn_08006634 */
#define ram_0bf4  FW_U16(0x20000BF4)   /* fn_08001678 fn_08006244 fn_08006610 */
#define ram_0c3c  FW_U32(0x20000C3C)   /* fn_08006988 */
#define ram_0c40  FW_U32(0x20000C40)   /* fn_08006988 */
#define ram_0c44  FW_U32(0x20000C44)   /* fn_08006988 */
#define ram_0c48  FW_U32(0x20000C48)   /* fn_08006988 */
#define ram_0c4c  FW_U32(0x20000C4C)   /* fn_08006988 */
#define ram_0c50  FW_U32(0x20000C50)   /* fn_08006988 */
