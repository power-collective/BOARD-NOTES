/*
 * stale.h -- init-struct fields the stock ARMCC code never writes, pinned to the values a real boot gives.
 *
 * Stock leaves some GPIO_InitType / TIM_TimeBaseInitType / NVIC_InitType fields unset, so the library
 * init function reads whatever an earlier call left on the stack. On a real boot that is deterministic
 * (SRAM contents are fixed by the code path). The C port does not imitate ARMCC stack frames: it writes
 * these fields explicitly with the values stock really uses, measured with tools/boottrace.py
 * (whole-image boot, idle, STOP sleep and wake; identical stock vs C over 100000 ticks x 6 seeds,
 * idr-a 0x80 and 0x88).
 * Under random state (tools/equiv.py) the two builds therefore differ by design at these sites
 * (KNOWN entries "pinned real-boot value" in tools/args_*.py). The directed harnesses (tools/<module>_cov.py)
 * compare them exactly: tools/stale_plant.py writes these values into the stock struct before each call.
 */
#pragma once
#include <stdint.h>

/* ---- draw_exti_init (sys_a, PA0 EXTI0): GPIO_Pull / GPIO_Current / NVIC priority never written ---- */
#define STALE_EXTI0_PULL_BOOT   0u           /* board init from main: word left by gpio_init_run's caller frame */
#define STALE_EXTI0_PULL_WAKE   2u           /* board init after STOP (sys_sleep): PA14's pull-down from swd_pins_init */
#define STALE_EXTI0_CURRENT     1u           /* boot and wake */
#define STALE_EXTI0_NVIC_PRIO   2u           /* stock byte is 0x92 (scatter-table end 0x080092B4 left in r6 by
                                                __scatterload); NVIC_SetPriority keeps bits 1:0 -> IPR 0x80 */
void draw_exti_init_pull(uint32_t pull);     /* draw_exti_init with the GPIO_Pull value of the call path */
void board_gpio_init_pull(uint32_t exti_pull); /* gpio_init_run (fnm1_08005e80) for a given call path */

/* ---- backlight_pwm_init / heater PWM inits (fire): TIM time-base bytes 9..15 never written ----
 * Bytes 8..15 of TIM_TimeBaseInitType as two words (byte 8 = RepetCnt = 0 is written by stock).
 * Bytes 9..13 (Cap*FromCompEn) set CTRL1 bits 11..15 (TIM1/TIM8: 11..13, 15). Same at boot and wake. */
#define STALE_PWM_TB_W2         0x08005900u
#define STALE_PWM_TB_W3         0x080092B4u

/* ---- lcd_sda_input / lcd_sda_output (sys_b, PB5): GPIO_Pull / GPIO_Current never written ----
 * Only called by the boot-time LCD variant detection. Pull is ORed unshifted << 10 into GPIOB PUPD. */
#define STALE_SDA_PULL          0x080032EFu
#define STALE_SDA_CURRENT       1u

/* ---- sleep_pins_park (power, fnm1_08004c20): GPIO_Current never written before GPIO_InitStruct ----
 * The word is stock's stack slot 0x2000199C: the LR pushed by any pushing callee of a main-loop-level
 * function (one whose own sp is 0x200019A0 at its calls, e.g. anim_fire_tick 08003C84 or charge-display
 * 08006EB4). So it is the stock return address of the last such call before sleep. The C records that
 * address at those call sites (g_stale_park, set by STALE_PARK_MARK) and the park uses the record.
 * Measured (boottrace, 100000 ticks, seeds 0..5, idr-a 0x80/0x88, every sleep entry): the last writer is
 * always one of 08003CC7 / 08003CE5 (anim_fire_tick's lcd_draw_xflash, frame wrap / no wrap) or
 * 08006FE5 (08006EB4's chg_enable). Marked: all four lcd_draw_xflash sites of 08003C84 and all eight
 * calls of 08006EB4. Not marked (other main-loop-level callers that also write the slot in stock but
 * were never the last before a sleep in the traces): lcd_draw_home 08002F8C's draws (08002043, 080092B4),
 * 0800204C from 08007010/080070B8/08007900 (08002077, 0800209F). Alternate is unused (no AF mode). */
#define g_stale_park  (*(volatile uint32_t *)0x20001FF0u)   /* C-only, see g_xflash_last below */
#define STALE_PARK_MARK(ret)    (g_stale_park = (ret))
#define STALE_PARK_FIRE_WRAP0   0x08003CC7u   /* 08003CC2: power mode 0, frame wrapped           */
#define STALE_PARK_FIRE_NEXT0   0x08003CE5u   /* 08003CE0: power mode 0                          */
#define STALE_PARK_FIRE_WRAP1   0x08003D29u   /* 08003D24: power mode != 0, frame wrapped        */
#define STALE_PARK_FIRE_NEXT1   0x08003D47u   /* 08003D42: power mode != 0                       */
#define STALE_PARK_CHG_SHOW     0x08006F01u   /* 08006EFC: fnm1_080020ac, first charge frame     */
#define STALE_PARK_CHG_STEP     0x08006F07u   /* 08006F02: fnm1_08006354 (chg_level_step)        */
#define STALE_PARK_CHG_NEXT     0x08006F0Fu   /* 08006F0A: fnm1_080020ac, next charge frame      */
#define STALE_PARK_FULL_ON      0x08006F6Du   /* 08006F68: fnm1_080020ac(1)                      */
#define STALE_PARK_FULL_OFF     0x08006F81u   /* 08006F7C: fnm1_080020ac(0)                      */
#define STALE_PARK_BATT         0x08006F8Bu   /* 08006F86: fnm1_080020ac(batt level)             */
#define STALE_PARK_CHG_DISP     0x08006FB3u   /* 08006FAE: fnm1_08003e74                         */
#define STALE_PARK_CHG_ENABLE   0x08006FE5u   /* 08006FE0: chg_enable                            */

/* ---- lcd_spi_shutdown / flash_spi_power_down (sleep entry): Pull / Speed / Current never written ----
 * Their struct lies where the last lcd_draw_xflash call (always made from the main-loop level) kept
 * its frame: Pull = h << 16 | w, Speed = flash address, Current = x of that call. Those vary with the
 * animation frame, so lcd_draw_xflash records them here and the two shut-downs use the record.
 * C-only state at the top of RAMC, outside the RAM that tools/equiv.py compares (< 0x20001C00) and
 * above its stack (0x20001F00); the C .bss (RAMC from 0x200019B8) must stay below 0x20001FF0
 * (g_stale_park). */
typedef struct { uint32_t x, wh, addr; } stale_xflash_t;   /* wh, addr: same layout as lcd_sprite_t */
#define g_xflash_last  (*(volatile stale_xflash_t *)0x20001FF4u)
