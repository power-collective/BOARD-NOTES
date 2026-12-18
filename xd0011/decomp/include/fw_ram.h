/*
 * fw_ram.h -- every SRAM location the stock XD0011 (module #1) firmware addresses directly, at its fixed
 * address. Generated from tools/ramscan.py output; rename as things are understood (keep the address).
 *
 * The asm in src/fw_m1.S uses these addresses absolutely, so C replacements must use them too.
 * Everything is volatile (ARMCC re-loads on every use and several are shared with ISRs).
 *
 * Layout (scatter table at 0x08009294): .data 0x20000000..0x200000FF (init image at 0x080092B4),
 * .bss 0x20000100..0x200019B7, stack top 0x200019B8. New C variables go in RAMC (see link.ld).
 *
 * Naming: ram_XXX = address 0x20000XXX, not yet understood; the comment lists every function that
 * accesses it with the access width.
 */
#pragma once
#include <stdint.h>

#define FW_U8(a)   (*(volatile uint8_t  *)(a))
#define FW_I8(a)   (*(volatile int8_t   *)(a))
#define FW_U16(a)  (*(volatile uint16_t *)(a))
#define FW_I16(a)  (*(volatile int16_t  *)(a))
#define FW_U32(a)  (*(volatile uint32_t *)(a))
#define FW_I32(a)  (*(volatile int32_t  *)(a))
#define FW_F32(a)  (*(volatile float    *)(a))
#define FW_PTR(T, a) ((T *)(a))

#define ram_000  FW_U8 (0x20000000)   /* EXTI4_15_IRQHandler(w1)  Lm1_080020e6(w1)  Lm1_08002116(w1)  Lm1_08002bda(r1)  fnm1_08006904(w1) */
#define ram_006  FW_U8 (0x20000006)   /* Lm1_08000c36(r1,w1)  Lm1_08000cda(r1,w1)  Lm1_08000d12(r1,w1)  Lm1_08000d40(r1,w1)  Lm1_08000d78(r1,w1)  Lm1_08000db0(r1,w1)  Lm1_08001140(r1)  Lm1... */
#define ram_008  FW_U16(0x20000008)   /* fnm1_08004bac(w2)  fnm1_08006c48(r2,w2) */
#define ram_00c  FW_U16(0x2000000C)   /* Lm1_08006f8a(w2)  Lm1_08006fb4(r2,w2)  Lm1_08006fc6(r2) */
#define ram_00e  FW_U16(0x2000000E)   /* Lm1_0800602a(r2)  Lm1_08006416(r2)  Lm1_080064a6(r2)  Lm1_08006684(r2)  Lm1_0800675c(r2)  Lm1_0800678a(r2)  Lm1_0800710a(r2,w2)  Lm1_080077ec(w2)  ... */
#define ram_011  FW_U8 (0x20000011)   /* Lm1_08006f10(w1)  Lm1_08006fc6(w1)  Lm1_08007b9e(w1)  Lm1_08007c14(w1)  fnm1_08006eb4(r1,w1) */
#define ram_012  FW_U8 (0x20000012)   /* Lm1_08006392(w1)  Lm1_0800639e(w1)  Lm1_080063a8(r1,w1)  Lm1_08006f02(r1)  fnm1_08006354(r1,w1)  fnm1_08006eb4(w1) */
#define ram_014  FW_U16(0x20000014)   /* fnm1_08006eb4(r2,w2) */
#define ram_016  FW_U16(0x20000016)   /* Lm1_08006f16(r2,w2) */
#define ram_019  FW_U8 (0x20000019)   /* Lm1_08000c36(r1,w1)  Lm1_08000cda(r1,w1)  Lm1_08000d12(r1,w1)  Lm1_08000d40(r1,w1)  Lm1_08000d78(r1,w1)  Lm1_08000db0(r1,w1)  Lm1_080024b6(r1,w1)  ... */
#define ram_01a  FW_U8 (0x2000001A)   /* Lm1_0800363c(r1,w1)  Lm1_08003aa4(r1,w1)  Lm1_08003b16(r1,w1)  Lm1_08003dde(r1,w1)  Lm1_08003e10(r1,w1)  Lm1_08005a1c(r1,w1)  Lm1_080069e8(r1,w1)  ... */
#define ram_01b  FW_U8 (0x2000001B)   /* Lm1_080036e4(r1,w1)  Lm1_08003b16(r1,w1)  Lm1_08003dde(r1,w1)  Lm1_08003eba(r1)  Lm1_080041dc(r1,w1)  Lm1_08004216(r1,w1)  Lm1_08004e56(r1,w1)  Lm1... */
#define ram_01c  FW_U8 (0x2000001C)   /* Lm1_08001460(r1,w1)  Lm1_080014da(r1,w1)  Lm1_08002116(r1)  Lm1_08003eba(r1,w1)  Lm1_08006b90(r1,w1)  Lm1_08006f16(r1,w1)  Lm1_08006f6e(r1,w1)  Lm1... */
#define ram_01d  FW_U8 (0x2000001D)   /* Lm1_08004fea(r1,w1)  Lm1_08005984(r1,w1)  Lm1_08006b4c(r1,w1)  Lm1_080076dc(r1,w1)  Lm1_08007a04(r1,w1)  Lm1_08007a5c(r1,w1) */
#define ram_01e  FW_U16(0x2000001E)   /* Lm1_08003dde(w2)  fnm1_08003d68(r2,w2) */
#define ram_020  FW_U16(0x20000020)   /* Lm1_08003dde(r2,w2)  fnm1_08003d68(w2) */
#define ram_022  FW_U16(0x20000022)   /* Lm1_08003e10(r2)  Lm1_08003e44(w2)  fnm1_08003d68(r2,w2) */
#define ram_024  FW_U16(0x20000024)   /* Lm1_08003e10(r2,w2)  Lm1_08003e44(w2) */
#define ram_026  FW_U8 (0x20000026)   /* Lm1_08001378(r1,w1)  Lm1_08002fd6(w1)  Lm1_08003cc8(r1,w1)  Lm1_08003cf0(r1,w1)  Lm1_08003d2a(r1,w1)  Lm1_08004e30(r1,w1)  Lm1_08006704(r1,w1)  fnm... */
#define ram_027  FW_U8 (0x20000027)   /* Lm1_08002fd6(w1)  Lm1_08003cf0(r1,w1)  fnm1_08001338(r1,w1)  fnm1_080013f4(w1)  fnm1_08002f6c(r1,w1)  fnm1_08003c84(r1,w1)  fnm1_08004df4(r1,w1)  f... */
#define ram_02a  FW_U16(0x2000002A)   /* fnm1_08002f7c(r2,w2) */
#define ram_02d  FW_U8 (0x2000002D)   /* Lm1_08005336(r1,w1)  fnm1_080013b4(w1)  fnm1_08005228(r1,w1) */
#define ram_02e  FW_U16(0x2000002E)   /* Lm1_08005270(w2)  Lm1_08005336(w2)  fnm1_08005228(r2,w2) */
#define ram_032  FW_U16(0x20000032)   /* Lm1_080041dc(r2,w2) */
#define ram_034  FW_U16(0x20000034)   /* Lm1_08000c36(w2)  adc_batt_raw(r2)  fnm1_080023f4(r2)  fnm1_08003750(r2) */
#define ram_036  FW_U16(0x20000036)   /* Lm1_08000c36(w2)  adc_coil_raw(r2)  fnm1_080023f4(r2)  fnm1_080038bc(r2) */
#define ram_038  FW_U16(0x20000038)   /* Lm1_08000c36(r2,w2)  Lm1_0800163a(r2)  fnm1_08001608(r2)  fnm1_0800239c(r2)  fnm1_08003750(r2)  fnm1_080038bc(r2) */
#define ram_03a  FW_U16(0x2000003A)   /* Lm1_08000c36(w2) */
#define ram_03c  FW_U8 (0x2000003C)   /* Lm1_0800163a(r1,w1)  fnm1_08001608(r1,w1) */
#define ram_044  FW_U32(0x20000044)   /* Lm1_08000c36(r4)  Lm1_08000cda(r4)  Lm1_08000d40(r4)  Lm1_08000d78(r4)  meas_sample4(w4) */
#define ram_04e  FW_U16(0x2000004E)   /* Lm1_08003530(r2,w2) */
#define ram_050  FW_U16(0x20000050)   /* Lm1_08003590(r2,w2)  fnm1_08001418(w2)  wdt_check_loop_stall(r2,w2) */
#define ram_054  FW_U32(0x20000054)   /* fnm1_0800140c(w4)  wdt_check_tick_stall(r4,w4) */
#define ram_058  FW_U8 (0x20000058)   /* Lm1_08003530(r1,w1) */
#define ram_059  FW_U8 (0x20000059)   /* LPTIM_TIM6_IRQHandler(r1,w1) */
#define ram_05a  FW_U8 (0x2000005A)   /* Lm1_08003590(r1,w1) */
#define ram_05c  FW_U16(0x2000005C)   /* Lm1_08001bba(w2)  Lm1_08001c4c(w2)  Lm1_08001cc2(w2)  Lm1_08001cce(w2)  Lm1_08001d58(r2)  Lm1_08003530(r2,w2)  Lm1_080049b8(r2)  Lm1_08007348(w2)  ... */
#define ram_05e  FW_U16(0x2000005E)   /* Lm1_08002416(r2,w2)  Lm1_080069e8(w2)  fnm1_08004e84(w2) */
#define ram_060  FW_U16(0x20000060)   /* backlight_pwm_init(r2,w2)  fnm1_0800540c(r2,w2)  fnm1_08005530(r2,w2) */
#define ram_062  FW_U8 (0x20000062)   /* Lm1_08001460(r1,w1)  Lm1_080014da(r1,w1)  Lm1_08003eba(w1)  fnm1_080013cc(w1)  fnm1_080023a8(w1)  fnm1_08003e74(w1)  heater_is_busy(r1) */
#define ram_063  FW_U8 (0x20000063)   /* Lm1_08001460(r1,w1)  Lm1_080014da(r1,w1)  Lm1_08003eba(w1)  fnm1_08003e74(w1) */
#define ram_065  FW_U8 (0x20000065)   /* Lm1_08001f0c(r1)  fnm1_080018cc(w1)  fnm1_08001e04(r1) */
#define ram_066  FW_U8 (0x20000066)   /* fnm1_080018cc(w1) */
#define ram_067  FW_U8 (0x20000067)   /* fnm1_080018cc(w1)  fnm1_08001e04(r1) */
#define ram_068  FW_U8 (0x20000068)   /* Lm1_08001f0c(r1)  fnm1_080018cc(w1)  fnm1_08001e04(r1) */
#define ram_069  FW_U8 (0x20000069)   /* Lm1_08002a74(w1)  Lm1_08002acc(w1)  Lm1_08002ae2(w1)  Lm1_08002af2(w1)  Lm1_08002b08(w1)  Lm1_08002b18(w1)  Lm1_08002b28(w1)  Lm1_08002b38(w1)  Lm1... */
#define ram_06a  FW_U16(0x2000006A)   /* Lm1_08002acc(w2)  Lm1_08002ae2(r2)  Lm1_08002af2(w2)  Lm1_08002b08(r2)  Lm1_08002b28(r2)  Lm1_08002b38(w2)  Lm1_08002b56(r2)  Lm1_08002b98(w2)  Lm1... */
#define ram_06c  FW_U8 (0x2000006C)   /* chg_enable(r1,w1)  fnm1_08001544(r1,w1) */
#define ram_070  FW_U32(0x20000070)   /* Lm1_0800653e(r4)  wait_ms(w4)  wait_ms_tick(r4,w4) */
#define ram_074  FW_U32(0x20000074)   /* Lm1_0800311a(r4)  lcd_fill_rect(r4,w4) */
#define ram_078  FW_U32(0x20000078)   /* Lm1_08003102(r2)  lcd_fill_rect(w4) */
#define ram_07c  FW_U32(0x2000007C)   /* Lm1_0800311a(r2)  lcd_fill_rect(w4) */
#define ram_080  FW_U32(0x20000080)   /* Lm1_08003102(r4)  Lm1_0800311a(r4)  Lm1_0800313c(r4)  lcd_fill_rect(w4) */
#define ram_084  FW_U8 (0x20000084)   /* lcd_fill_rect(w1) */
#define ram_085  FW_U8 (0x20000085)   /* lcd_fill_rect(w1) */
#define ram_086  FW_U8 (0x20000086)   /* lcd_fill_rect(w1) */
#define ram_087  FW_U8 (0x20000087)   /* lcd_fill_rect(w1) */
#define ram_08c  FW_U32(0x2000008C)   /* Lm1_08004794(r4)  fnm1_0800472c(w4) */
#define ram_094  FW_U32(0x20000094)   /* Lm1_0800476e(r4)  Lm1_08004794(r4)  fnm1_0800472c(w4) */
#define ram_098  FW_U32(0x20000098)   /* Lm1_08004794(r4)  fnm1_0800472c(w4) */
#define ram_09c  FW_U32(0x2000009C)   /* fnm1_0800472c(w4) */
#define ram_0a8  FW_U32(0x200000A8)   /* fnm1_0800472c(w4) */
#define ram_0b4  FW_U32(0x200000B4)   /* Lm1_08001b62(r4)  Lm1_08001bc4(r4)  Lm1_08001c4c(r4,w4) */
#define ram_0b8  FW_U32(0x200000B8)   /* Lm1_08001af8(r4)  Lm1_08001b54(r4)  Lm1_08001bc4(r4)  Lm1_08001c24(r4)  Lm1_08001c3e(r4)  lcd_blit_xflash(w4) */
#define ram_0bc  FW_U32(0x200000BC)   /* Lm1_08001af8(r4)  Lm1_08001b54(r4)  Lm1_08001bc4(r4,w4)  Lm1_08001c24(r4)  Lm1_08001c3e(r4)  lcd_blit_xflash(w4) */
#define ram_0c0  FW_U32(0x200000C0)   /* Lm1_08001af8(w4)  Lm1_08001b54(w4)  Lm1_08001b62(r4)  Lm1_08001bc4(r4)  Lm1_08001c24(w4)  Lm1_08001c3e(w4)  Lm1_08001c4c(r4) */
#define ram_0c4  FW_U32(0x200000C4)   /* Lm1_08001ce8(w4)  lcd_blit_xflash(w4) */
#define ram_0cc  FW_U8 (0x200000CC)   /* Lm1_08001140(r1,w1) */
#define ram_0cd  FW_U8 (0x200000CD)   /* Lm1_08000edc(w1)  Lm1_08001254(r1,w1)  Lm1_080012ba(r1)  Lm1_08005984(r1)  Lm1_08006d22(r1)  Lm1_08006d70(r1)  Lm1_08006f16(r1)  Lm1_08006f8a(r1)  ... */
#define ram_0d0  FW_U32(0x200000D0)   /* Lm1_08000edc(w4)  Lm1_08001254(r4,w4)  Lm1_0800129a(r4)  Lm1_080012b0(r4,w4)  fnm1_08001224(r4,w4)  fnm1_08004e84(w4)  fnm1_080063c8(w4) */
#define ram_0d4  FW_U8 (0x200000D4)   /* Lm1_08000edc(r1,w1)  fnm1_08000eb8(w1) */
#define ram_0d6  FW_U16(0x200000D6)   /* Lm1_08000edc(r2,w2)  fnm1_08000eb8(w2) */
#define ram_0d8  FW_U16(0x200000D8)   /* Lm1_08000f16(r2,w2)  fnm1_08000eb8(w2) */
#define ram_0da  FW_U8 (0x200000DA)   /* fnm1_08005930(r1,w1)  fnm1_080075bc(w1) */
#define ram_0db  FW_U8 (0x200000DB)   /* fnm1_08005954(r1,w1)  fnm1_080075c8(w1) */
#define ram_0dc  FW_U8 (0x200000DC)   /* Lm1_080014ae(r1)  Lm1_08003eba(r1)  Lm1_08007a04(r1,w1)  Lm1_08007a4a(w1)  fnm1_08001424(r1)  fnm1_08002018(r1)  fnm1_08003e74(r1)  fnm1_08006ca0(w1) */
#define ram_0de  FW_U8 (0x200000DE)   /* Lm1_08007640(r1,w1)  Lm1_0800765e(r1,w1)  Lm1_08007690(w1)  Lm1_080076a2(w1)  Lm1_080076dc(r1)  Lm1_0800773c(w1)  Lm1_08007a04(r1)  Lm1_08007a5c(r1... */
#define ram_0e0  FW_U16(0x200000E0)   /* Lm1_08007640(r2)  Lm1_0800765e(r2)  Lm1_08007690(r2)  Lm1_080076a2(r2)  Lm1_080076dc(w2)  fnm1_08007618(r2,w2) */
#define ram_0e2  FW_U16(0x200000E2)   /* Lm1_0800765e(w2)  Lm1_080076bc(r2,w2)  Lm1_080076dc(r2,w2) */
#define ram_0e4  FW_U8 (0x200000E4)   /* Lm1_080067e6(r1,w1)  Lm1_08006846(w1) */
#define ram_0e6  FW_U16(0x200000E6)   /* Lm1_080067e6(r2)  Lm1_0800681e(w2)  fnm1_080067c4(r2,w2) */
#define ram_0e8  FW_U16(0x200000E8)   /* Lm1_080067e6(w2)  Lm1_0800680a(r2,w2)  Lm1_0800681e(r2,w2) */
#define ram_0ea  FW_U8 (0x200000EA)   /* Lm1_08007034(r1,w1)  Lm1_08007094(w1) */
#define ram_0ec  FW_U16(0x200000EC)   /* Lm1_08007034(r2)  Lm1_0800706c(w2)  fnm1_08007010(r2,w2) */
#define ram_0ee  FW_U16(0x200000EE)   /* Lm1_08007034(w2)  Lm1_08007058(r2,w2)  Lm1_0800706c(r2,w2) */
#define ram_0f0  FW_U8 (0x200000F0)   /* Lm1_08003f84(w1)  Lm1_08006896(w1)  Lm1_080068a6(r1)  Lm1_080068be(r1,w1)  Lm1_0800765e(r1,w1)  fnm1_08003f38(r1,w1) */
#define ram_0f2  FW_U8 (0x200000F2)   /* Lm1_08006896(w1)  Lm1_080068a6(w1)  Lm1_0800765e(w1)  fnm1_08006860(r1,w1) */
#define ram_0f4  FW_U16(0x200000F4)   /* Lm1_08006896(w2)  Lm1_080068a6(w2)  Lm1_0800765e(w2)  fnm1_08006860(r2,w2) */
#define ram_0f6  FW_U8 (0x200000F6)   /* Lm1_08002b66(r1)  Lm1_08006e68(w1)  fnm1_080024d8(r1)  fnm1_08002a00(r1)  fnm1_08006e14(w1) */
#define ram_0f7  FW_U8 (0x200000F7)   /* fnm1_08006e14(r1,w1)  fnm1_0800715c(w1) */
#define ram_0f8  FW_U8 (0x200000F8)   /* fnm1_08006e14(r1,w1)  fnm1_0800715c(w1) */
#define ram_0f9  FW_U8 (0x200000F9)   /* fnm1_08006e14(r1,w1)  fnm1_0800715c(w1) */
#define ram_100  FW_U32(0x20000100)   /* Lm1_08004f08(r4)  Lm1_08004f78(r4,w4)  Lm1_08004fb8(r4)  Lm1_080069e8(r4,w4)  Lm1_08006a7c(r4)  Lm1_08006ae2(r4,w4)  Lm1_08006b1e(r4)  fnm1_08004e8... */
#define ram_104  FW_U32(0x20000104)   /* Lm1_08004f08(r4)  Lm1_08004f78(r4,w4)  Lm1_08004fb8(r4)  Lm1_080069e8(r4,w4)  Lm1_08006a7c(r4)  Lm1_08006ae2(r4,w4)  Lm1_08006b1e(r4)  fnm1_08004e8... */
#define ram_10a  FW_U16(0x2000010A)   /* Lm1_08001460(r2,w2)  Lm1_080014da(r2,w2)  Lm1_08003eba(w2)  fnm1_080013cc(w2)  fnm1_080023a8(w2)  fnm1_08003e74(w2) */
#define ram_10d  FW_U8 (0x2000010D)   /* Lm1_08005270(r1)  Lm1_08005292(r1)  Lm1_080052a2(r1)  Lm1_080052b2(r1)  Lm1_080052c2(r1)  Lm1_080052d2(r1)  Lm1_080052e2(r1)  Lm1_080052f2(r1)  Lm1... */
#define ram_110  FW_U8 (0x20000110)   /* Lm1_08000f2c(r1)  Lm1_08000fa2(w1)  Lm1_08000fca(w1)  Lm1_08000ff2(w1)  Lm1_0800100e(w1)  Lm1_08001036(w1)  Lm1_08001052(w1)  Lm1_0800107a(w1)  Lm1... */
#define ram_111  FW_U8 (0x20000111)   /* Lm1_08000f2c(w1) */
#define ram_112  FW_U8 (0x20000112)   /* fnm1_0800417c(r1,w1) */
#define ram_114  FW_U16(0x20000114)   /* Lm1_080035c2(r2,w2)  Lm1_080035e2(r2)  Lm1_0800362a(w2)  Lm1_08004f3a(w2)  Lm1_08004fea(w2)  Lm1_08006684(w2)  Lm1_0800675c(w2)  Lm1_08006aac(w2)  ... */
#define ram_116  FW_U16(0x20000116)   /* Lm1_080077ec(r2,w2)  Lm1_08007836(r2) */
#define ram_118  FW_U16(0x20000118)   /* Lm1_080035e2(w2)  Lm1_08004f3a(w2)  Lm1_08004fea(w2)  Lm1_08006aac(w2)  Lm1_08006b4c(w2)  fnm1_080015dc(w2)  fnm1_08004be8(w2)  fnm1_08004c04(w2)  ... */
#define ram_11a  FW_U16(0x2000011A)   /* Lm1_08000edc(w2)  Lm1_080014ae(r2)  Lm1_08002c10(w2)  Lm1_08003590(r2,w2)  Lm1_0800362a(w2)  Lm1_08003aa4(w2)  Lm1_0800602a(w2)  Lm1_08006416(w2)  ... */
#define ram_11c  FW_U32(0x2000011C)   /* Lm1_08000c36(r4,w4)  Lm1_08005dbe(r4)  Lm1_08005dde(r4)  Lm1_08005e22(r4)  fnm1_08003750(r2)  fnm1_080038bc(r2)  fnm1_08005d8c(r4) */
#define ram_120  FW_U32(0x20000120)   /* Lm1_08000c36(r4,w4)  Lm1_08000cda(r4)  Lm1_08000d12(r4)  Lm1_08000d40(r4)  Lm1_08000d78(r4)  Lm1_08000db0(r4)  batt_read_volts(r4)  fnm1_080075f0(r... */
#define ram_124  FW_U32(0x20000124)   /* Lm1_08005dbe(w4)  Lm1_08005dde(w4)  fnm1_08005d8c(w4) */
#define ram_128  FW_U32(0x20000128)   /* Lm1_08005e22(w4) */
#define ram_12c  FW_U32(0x2000012C)   /* Lm1_08000fa2(r4)  Lm1_08000fca(r4)  Lm1_08000ff2(r4)  Lm1_0800100e(r4)  Lm1_08001036(r4)  Lm1_08001052(r4)  Lm1_0800107a(r4)  Lm1_08001098(r4)  Lm1... */
#define ram_130  FW_U16(0x20000130)   /* Lm1_08001460(w2)  Lm1_080014da(w2) */
#define ram_134  FW_U32(0x20000134)   /* Lm1_08001674(r4)  Lm1_080035fa(w4)  Lm1_0800361e(r4,w4)  Lm1_080041c4(r4)  Lm1_08004672(w4)  Lm1_080077ec(w4)  Lm1_08007836(r4,w4)  fnm1_08001664(r... */
#define ram_138  FW_U32(0x20000138)   /* Lm1_080041c4(r4,w4)  fnm1_0800417c(w4) */
#define ram_140  FW_U8 (0x20000140)   /* Lm1_08000c36(r1)  Lm1_080069e8(r1)  Lm1_08007034(w1)  Lm1_08007094(w1)  Lm1_080077ec(r1)  Lm1_08007972(w1)  Lm1_0800797e(r1,w1)  Lm1_080079b0(w1)  ... */
#define ram_141  FW_U8 (0x20000141)   /* Lm1_080061b8(r1,w1)  Lm1_080061f4(w1)  fnm1_08005d8c(r1)  fnm1_08006228(r1) */
#define ram_142  FW_U8 (0x20000142)   /* Lm1_08005dde(r1)  Lm1_08005e22(r1)  Lm1_08006266(r1)  Lm1_08006292(r1)  Lm1_08007602(w1)  fnm1_08006228(r1)  fnm1_080075f0(w1) */
#define ram_144  FW_U16(0x20000144)   /* Lm1_08005dde(r2,w2)  Lm1_08005e12(r2,w2)  Lm1_08006254(r2,w2)  Lm1_08006292(r2,w2)  Lm1_080062be(r2,w2)  fnm1_08006228(r2,w2) */
#define ram_146  FW_U16(0x20000146)   /* Lm1_08005e22(r2,w2)  Lm1_08005e56(r2,w2)  Lm1_08006266(r2,w2)  Lm1_08006280(r2,w2)  Lm1_08006292(r2,w2)  Lm1_080062be(r2,w2) */
#define ram_148  FW_U16(0x20000148)   /* Lm1_080035fa(r2,w2)  Lm1_080061b8(r2,w2)  Lm1_080061f4(w2)  Lm1_080077ec(r2,w2)  fnm1_080061a8(w2) */
#define ram_14a  FW_U16(0x2000014A)   /* Lm1_08003a4a(r2,w2)  Lm1_08003aa4(r2)  Lm1_08003b16(w2) */
#define ram_14c  FW_U16(0x2000014C)   /* Lm1_08003a80(w2)  Lm1_08003b16(r2,w2)  fnm1_08003a28(r2,w2) */
#define ram_14e  FW_U16(0x2000014E)   /* draw_event_window_tick(r2,w2) */
#define ram_150  FW_U16(0x20000150)   /* draw_glitch_window_tick(r2,w2) */
#define ram_152  FW_U16(0x20000152)   /* Lm1_0800246c(w2)  fnm1_0800371c(r2,w2) */
#define ram_154  FW_U16(0x20000154)   /* Lm1_080024ae(w2)  Lm1_080024b6(r2)  Lm1_08003aa4(r2,w2)  fnm1_080013c0(w2) */
#define ram_d68  FW_U16(0x20000D68)   /* Lm1_080050ea(w2)  flash_spi_init(w2)  fnm1_0800506c(w2) */
#define ram_d6a  FW_U16(0x20000D6A)   /* flash_spi_init(w2) */
#define ram_d6c  FW_U16(0x20000D6C)   /* flash_spi_init(w2) */
#define ram_d6e  FW_U16(0x20000D6E)   /* flash_spi_init(w2) */
#define ram_d70  FW_U16(0x20000D70)   /* flash_spi_init(w2) */
#define ram_d72  FW_U16(0x20000D72)   /* flash_spi_init(w2) */
#define ram_d74  FW_U16(0x20000D74)   /* flash_spi_init(w2) */
#define ram_d76  FW_U16(0x20000D76)   /* flash_spi_init(w2) */
#define ram_d78  FW_U16(0x20000D78)   /* flash_spi_init(w2) */
#define ram_1584  FW_U32(0x20001584)   /* Lm1_08001254(r4) */
#define ram_1588  FW_U32(0x20001588)   /* Lm1_08001254(r4) */
#define ram_15ac  FW_U32(0x200015AC)   /* Lm1_0800129a(w4)  fnm1_08000f64(w4) */
#define ram_15b0  FW_U32(0x200015B0)   /* Lm1_08001254(w4) */
