/* system.h -- types/macros for src/system.c (main loop, clocks, sleep, tick ISR, USART2 link) */
#pragma once
#include <stdint.h>
#include "fw_ram.h"

/* ARMCC (stock compiler) layout of the StdPeriph init structs whose members are enums: ARMCC makes
 * small enums one byte, gcc makes them int, so the vendor typedefs have the wrong layout for the
 * stock-compiled NVIC_Init / EXTI_InitPeripheral. Pass these (cast) instead. */
typedef struct { uint8_t irq, prio, cmd; } sys_nvic_init_t;                 /* NVIC_InitType  (3 bytes) */
typedef struct { uint32_t line; uint8_t mode, trigger, cmd; } sys_exti_init_t; /* EXTI_InitType (8 bytes) */

/* ---- MMIO accessed directly (width matters: the stock code uses these exact access sizes) ---- */
#define SYS_GPIOA_PID   FW_U32(0x40010810)   /* GPIOA input data (bit0 = PA0 draw sensor)              */
#define SYS_GPIOB_PID   FW_U32(0x40010C10)   /* GPIOB input data (bit2 = PB2 button, active low)       */
#define SYS_RCC_CTRL    FW_U32(0x40021000)   /* RCC CTRL, bit25 = PLLRDF                               */
#define SYS_USART2_STS  FW_U16(0x40004400)   /* USART2 STS (halfword access), 0x80 TXDE, 0x40 TXC      */
#define SYS_USART2_DAT  FW_U16(0x40004404)   /* USART2 DAT                                             */

/* ---- RAM fields (absolute addresses; names = proposed, see tools/proposed_system.txt) ---- */
#define g_wake_reason        FW_U8 (0x20000000)  /* 1 = woken by PA0 (draw), 2 = woken by PB2 (button)   */
#define g_btn_low_cnt        FW_U16(0x20000020)  /* PB2 debounce: consecutive slow ticks low            */
#define g_btn_high_cnt       FW_U16(0x20000022)  /* PB2 debounce: consecutive slow ticks high           */
#define g_btn_press_cnt      FW_U16(0x20000024)  /* debounced PB2 presses in the current window         */
#define g_btn_window         FW_U16(0x20000026)  /* slow ticks since first press of the window          */
#define g_isr_tick_cnt       FW_U16(0x2000004A)  /* free-running 1 ms tick counter                      */
#define g_wdt_loop_stall     FW_U16(0x2000004C)  /* slow ticks since main loop last ran (w only counts)  */
#define g_wdt_tick_stall     FW_U32(0x20000050)  /* main-loop passes since the slow tick last ran       */
#define g_tick_div2          FW_U8 (0x20000055)  /* TIM6 ISR /2 prescaler                               */
#define g_tick_div11         FW_U8 (0x20000056)  /* 1 ms tick /11 prescaler (slow tick)                 */
#define g_busy_timeout       FW_U16(0x20000058)  /* ms counter; SPI/DMA busy-waits reset chip when >50 */
#define g_heater_req         FW_U8 (0x2000005E)  /* non-zero: output/heater active (blocks sleep)       */
#define g_uart_frame_type    FW_U8 (0x20000060)  /* 0 none, 1 data frame (>=133 B), 2 command (<=3 B)  */
#undef  g_uart_reply   /* fw_ram.h has it untyped; typed view for this module */
#define g_uart_reply         FW_PTR(volatile uint8_t, 0x20000061) /* 3-byte reply buffer ('o','k',0)   */
#define g_uart_rx_idx        FW_U16(0x20000068)  /* next RX byte index into g_uart_rx_buf              */
#define g_upload_idle_ms     FW_U32(0x2000006C)  /* ms since last RX byte (upload-mode timeout)         */
#define g_uart_gap           FW_U8 (0x20000070)  /* TIM6 ISRs since last RX byte (frame end = >6)       */
#define g_upload_mode        FW_U8 (0x2000007C)  /* 1 = flash upload mode (normal UI suspended)         */
#define g_flags7e            FW_U8 (0x2000007E)  /* bit0 frame ready, bit1 tick event                  */
#define g_flags7f            FW_U8 (0x2000007F)  /* bit0 RX in progress, bit1 draw fault, bit5 ..., bit7 */
#define g_flags80            FW_U8 (0x20000080)  /* bit1 watchdogs armed, bit2 slow tick, bit4, bit6 PB2 up */
#define g_flags81            FW_U8 (0x20000081)  /* bit0 PB2 pressed (debounced), bit1                  */
#define g_flags82            FW_U8 (0x20000082)  /* bit0 = asleep (STOP) - EXTI0 records wake reason    */
#define g_upload_csum_calc   FW_U32(0x20000094)  /* 16-bit sum of the received data block               */
#define g_upload_csum_rx     FW_U32(0x20000098)  /* checksum sent in the frame                          */
#define g_upload_sector      FW_U32(0x200000A0)  /* current 4 KB sector being written                   */
#define g_upload_started     FW_U8 (0x200000A4)  /* 0 = next good block erases sector 0 first           */
#define g_upload_page        FW_U32(0x200000A8)  /* 128-byte block counter (flash addr = page*128)      */
#define g_upload_len         FW_U16(0x200000B0)  /* data length byte of the frame                       */
#define g_delay_ms           FW_U32(0x200000B8)  /* wait_ms countdown, decremented by the 1 ms tick     */
#define g_ui_state           FW_U8 (0x20000124)  /* UI/power state (2 = ...), cleared before sleep      */
#define g_coil_value         FW_F32(0x2000012C)  /* float measured on draw-wake (coil ohms?)            */
#undef  g_uart_rx_buf   /* fw_ram.h has it untyped; typed view for this module */
#define g_uart_rx_buf        FW_PTR(volatile uint8_t, 0x20000194) /* 257-byte USART2 RX frame buffer    */
#undef  g_usart2_init   /* fw_ram.h has it untyped; typed view for this module */
#define g_usart2_init        FW_PTR(USART_InitType, 0x20000184)

/* struct at 0x20000138 (shared with other modules): fields used here */
#define g_fire_ticks         FW_U16(0x2000013C)  /* +4  slow ticks while flags7f bit5                    */
#define g_fire_x140          FW_U16(0x20000140)  /* +8                                                   */
#define g_idle_ticks         FW_U16(0x20000142)  /* +0xa slow ticks of inactivity: >500 -> sleep         */
#define g_meas_x148          FW_U32(0x20000148)  /* +0x10 sampled 4x by meas_sample4                      */
#define g_total_x158         FW_U32(0x20000158)  /* +0x20 accumulator (+1000 per 10 s cutoff)            */
/* struct at 0x20000164: draw-sensor statistics */
#define g_draw_win           FW_U16(0x2000016A)  /* +6  1 ms ticks in the 120 ms glitch window           */
#define g_draw_glitch        FW_U16(0x2000016C)  /* +8  PA0 glitches (EXTI rise, already low) in window  */
#define g_draw_win2          FW_U16(0x20000168)  /* +4  slow ticks in the 2000-slow-tick window          */
#define g_draw_cnt2          FW_U16(0x2000016E)  /* +0xa event counter checked every 2000 slow ticks     */
