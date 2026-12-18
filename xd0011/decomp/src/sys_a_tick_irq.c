/* REPLACES: fnm1_08000eb8 fnm1_08000f64 fnm1_080012dc fnm1_08001338 fnm1_080013b4 fnm1_080013c0 fnm1_080013cc fnm1_080013f4 fnm1_08001400 fnm1_0800140c fnm1_08001418 fnm1_08001608 fnm1_08001664 draw_exti_init fnm1_080018cc fnm1_08001df0 fnm1_08001e04 EXTI0_1_IRQHandler EXTI2_3_IRQHandler fnm1_08002224 fnm1_080023f4 draw_glitch_window_tick draw_event_window_tick fnm1_080024d8 fnm1_08002a00 fnm1_08002edc heater_is_busy HardFault_Handler fnm1_08002f6c fnm1_08002f7c LPTIM_TIM6_IRQHandler fnm1_0800369c fnm1_080036b0 fnm1_0800371c fnm1_08003750 fnm1_080038bc fnm1_08003a28 fnm1_08003a6c NMI_Handler fnm1_08003c84 fnm1_08003d68 clock_config PendSV_Handler */
/*
 * sys_a_tick_irq.c -- XD0011 (N32G031) module sys_a: the lower-address half of the "system" bucket.
 *
 *   * TIM6 time base (LPTIM_TIM6_IRQHandler): 504 us ISR -> /4 2 ms task request, /2 1 ms tick,
 *     /10 10 ms slow tick (10 s fire cutoff, usage accumulator, software watchdogs, charger debounce)
 *   * EXTI handlers and the STOP-mode wake sources (PA3 MIC rising, PB1 CHRG falling, PA7 button falling)
 *   * MIC (PA3) debounce counters, glitch/puff windows and the fire start/stop state machine
 *   * PB1 charger-status debounce (the XD0007 "button" debounce, moved to PB1)
 *   * coil-resistance measurement on each of the two heater channels
 *   * LCD panel power-on and register init (two panel gamma variants), screen clear
 *   * clock_config (RCC re-init after STOP; identical to XD0007), fault/NMI/PendSV handlers
 *   * UI helpers: animation pacing, idle/fire animations from the SPI NOR, 3-digit "%" number
 *
 * Definitions use the stock symbol names (fnm1_<addr>) so REPLACES / equiv.py match; the descriptive
 * names (= tools/proposed_sys_a.txt) are given in each comment and as aliases in include/sys_a.h.
 * Time units: "ISR" = one TIM6 update (12101 clocks of 24 MHz = 504 us), "tick" = 2 ISRs (1.008 ms),
 * "slow tick" = 10 ticks (10.08 ms). See tools/notes_sys_a.md.
 */
#include "n32g031.h"
#include "sys_a.h"
#include "stale.h"

#define NVIC_INIT(p)  NVIC_Init((NVIC_InitType *)(p))
#define EXTI_INIT(p)  EXTI_InitPeripheral((EXTI_InitType *)(p))

/* Floating-point compares go through the stock MicroLIB flag-setting helpers, as in the original
 * (gcc's own comparisons would pull libgcc _arm_cmp[sd]f2.o, which redefine them and break the link).
 * SA_DCMP/SA_FCMP(name, helper, cc): int name(a, b) = "condition cc holds after helper(a, b)". */
#define SA_DCMP(name, helper, cc)                                                              \
    static inline __attribute__((always_inline)) int name(double a, double b)                  \
    {                                                                                          \
        register double ra __asm__("r0") = a;                                                  \
        register double rb __asm__("r2") = b;                                                  \
        int res;                                                                               \
        __asm__ volatile("bl " helper "\n\tb" cc " 1f\n\tmovs %0, #0\n\tb 2f\n1:\n\tmovs %0, #1\n2:" \
                         : "=&l"(res), "+r"(ra), "+r"(rb) : : "r12", "lr", "cc");             \
        return res;                                                                            \
    }
#define SA_FCMP(name, helper, cc)                                                              \
    static inline __attribute__((always_inline)) int name(float a, float b)                    \
    {                                                                                          \
        register float ra __asm__("r0") = a;                                                   \
        register float rb __asm__("r1") = b;                                                   \
        int res;                                                                               \
        __asm__ volatile("bl " helper "\n\tb" cc " 1f\n\tmovs %0, #0\n\tb 2f\n1:\n\tmovs %0, #1\n2:" \
                         : "=&l"(res), "+r"(ra), "+r"(rb) : : "r2", "r3", "r12", "lr", "cc"); \
        return res;                                                                            \
    }
SA_DCMP(sa_d_gt, "__aeabi_cdcmple", "hi")     /* a > b  (or unordered) */
SA_DCMP(sa_d_lt_r, "__aeabi_cdrcmple", "hi")  /* b > a, i.e. a < b (or unordered) */
SA_FCMP(sa_f_le_r, "__aeabi_cfrcmple", "hs")  /* b >= a, i.e. a <= b (or unordered) */

/* a |= bit, written the way ARMCC does it (RAM only, so just for readability of the diff) */
#define SET_BIT8(v, b)  ((v) = (uint8_t)(((v) & ~(b)) + (b)))

/* ======================================================================================= */
/* small state helpers                                                                     */
/* ======================================================================================= */

/* chg_screen_reset: 0x2000002D ("charging screen started", set by fnm1_08005228) = 0 */
__attribute__((noinline))
void fnm1_080013b4(void) { g_ram_02d = 0; }
/* puff_cnt_clear: puff counter of the 2000-slow-tick window = 0 */
__attribute__((noinline))
void fnm1_080013c0(void) { g_puff_cnt = 0; }
/* heater_state_clear: heater-busy flag 0x62 = 0, flags1c bit6 = 0, 0x2000010A = 0 */
__attribute__((noinline))
void fnm1_080013cc(void)
{
    g_heater_busy = 0;
    g_flags1c &= ~0x40;
    g_ram_10a = 0;
}
/* anim_pace_clear / anim_frame_clear */
__attribute__((noinline))
void fnm1_080013f4(void) { g_anim_pace = 0; }
__attribute__((noinline))
void fnm1_08001400(void) { g_anim_frame = 0; }
/* wdt_feed_tick_side: main-loop-pass counter 0x20000054 = 0 (every slow tick) */
__attribute__((noinline))
void fnm1_0800140c(void) { g_wdt_tick_stall = 0; }
/* wdt_feed_loop_side: slow-tick counter 0x20000050 = 0 (main loop) */
__attribute__((noinline))
void fnm1_08001418(void) { g_wdt_loop_stall = 0; }
/* anim_pace_tick: every slow tick */
__attribute__((noinline))
void fnm1_08002f6c(void) { g_anim_pace = g_anim_pace + 1; }
/* ms_counter_2a_tick: every 1 ms tick */
__attribute__((noinline))
void fnm1_08002f7c(void) { g_tick_cnt_2a = g_tick_cnt_2a + 1; }
/* heater_is_busy: 1 if 0x20000062 != 0 */
__attribute__((noinline))
int heater_is_busy(void) { return g_heater_busy != 0 ? 1 : 0; }

/* spi2_is_busy: SPI2 STS (halfword read) bit7 BUSY -> 1 / 0 */
__attribute__((noinline))
uint32_t fnm1_08002edc(void)
{
    return (SA_SPI2_STS16 & 0x80) == 0x80 ? 1 : 0;
}

/* spi_delay: while (n) n--;  (exact stock loop: b/subs/cmp/bne) */
__attribute__((noinline))
void fnm1_08001df0(uint32_t n)
{
    __asm__ volatile("b 2f\n1:\n\tsub %0, %0, #1\n2:\n\tcmp %0, #0\n\tbne 1b" : "+l"(n) : : "cc");
}

/* ======================================================================================= */
/* exception handlers                                                                      */
/* ======================================================================================= */

void NMI_Handler(void) { }
void PendSV_Handler(void) { }

/* HardFault_Handler: inlined NVIC_SystemReset -- any fault reboots the chip */
void HardFault_Handler(void)
{
    __asm volatile ("nop");
    NVIC_SystemReset();
}

/* EXTI0_1_IRQHandler: EXTI0 (PA0, unrouted on this board) only cleared; EXTI1 = PB1 charger
 * status falling edge: wake reason 2 (set whether asleep or not). */
void EXTI0_1_IRQHandler(void)
{
    if (EXTI_GetITStatus(1))
        EXTI_ClrITPendBit(1);
    if (EXTI_GetITStatus(2)) {
        EXTI_ClrITPendBit(2);
        g_wake_reason = 2;
    }
}

/* EXTI2_3_IRQHandler: EXTI2 only cleared; EXTI3 = PA3 MIC rising edge. Asleep (flags1c bit0):
 * wake reason 1; awake: mic_glitch_sample. */
void EXTI2_3_IRQHandler(void)
{
    if (EXTI_GetITStatus(4))
        EXTI_ClrITPendBit(4);
    if (EXTI_GetITStatus(8)) {
        EXTI_ClrITPendBit(8);
        if (g_flags1c & 1)
            g_wake_reason = 1;
        else
            mic_glitch_sample();
    }
}

/* ======================================================================================= */
/* GPIO / EXTI / NVIC configuration                                                        */
/* ======================================================================================= */

/* draw_exti_init (XD0007 name kept): PA0 GPIO mode IT_RISING, EXTI0 rising+falling interrupt,
 * EXTI0 <- PA0, NVIC EXTI0_1 enabled. On XD0011 PA0 is unrouted (README routing test) and the
 * EXTI0 interrupt is only acknowledged: a vestige of the XD0007 draw sensor.
 * Stock quirk: GPIO_Pull, GPIO_Current, GPIO_Alternate and the NVIC priority are never written --
 * stale stack. The C writes the values a real boot gives (include/stale.h, measured with
 * tools/boottrace.py): Pull 0 at boot but 2 after a STOP wake (the caller passes it, see
 * board_gpio_init_pull), Current 1, NVIC priority 2. Alternate is not read (no AF mode). */
void draw_exti_init_pull(uint32_t pull)
{
    struct { sa_nvic_init_t nvic; uint8_t pad; sa_exti_init_t exti; GPIO_InitType gpio; } f;
    f.gpio.GPIO_Speed = 0;
    f.gpio.GPIO_Mode = GPIO_MODE_IT_RISING;   /* 0x10110000 */
    f.gpio.Pin = GPIO_PIN_0;
    f.gpio.GPIO_Pull = pull;                  /* pinned real-boot value (stale in stock) */
    f.gpio.GPIO_Current = STALE_EXTI0_CURRENT;/* pinned real-boot value (stale in stock) */
    f.gpio.GPIO_Alternate = 0;                /* not read for this mode */
    GPIO_InitPeripheral(GPIOA, &f.gpio);
    f.exti.line = 1;
    f.exti.mode = 0;              /* interrupt */
    f.exti.trigger = 0x10;        /* rising + falling */
    f.exti.cmd = 1;
    EXTI_INIT(&f.exti);
    GPIO_ConfigEXTILine(0, 0);     /* EXTI0 <- PA0 */
    f.nvic.irq = 6;               /* EXTI0_1 */
    f.nvic.prio = STALE_EXTI0_NVIC_PRIO;      /* pinned real-boot value (stale in stock) */
    f.nvic.cmd = 1;
    NVIC_INIT(&f.nvic);
}
void draw_exti_init(void)
{
    draw_exti_init_pull(STALE_EXTI0_PULL_BOOT);
}

/* sleep_wake_sources_init: STOP wake sources.
 *   PA3 (MIC) input pull-down, PB1 (charger CHRG) input pull-up, PA7 (button) input pull-up.
 *   g_ui_screen == 0: EXTI3 rising (MIC) + EXTI1/EXTI7 falling; else only EXTI1/EXTI7 falling
 *   (a draw cannot wake the device while a screen is pending).
 *   EXTI1 <- PB1 (NVIC EXTI0_1 prio 1), [EXTI3 <- PA3 (NVIC EXTI2_3 prio 1)], EXTI7 <- PA7
 *   (NVIC EXTI4_15 prio 1). */
void fnm1_08002224(void)
{
    struct { sa_nvic_init_t nvic; uint8_t pad; sa_exti_init_t exti; GPIO_InitType gpio; } f;
    int mic = (g_ui_screen == 0);
    GPIO_InitStruct(&f.gpio);
    f.gpio.GPIO_Mode = GPIO_MODE_INPUT;
    f.gpio.GPIO_Speed = 0;
    f.gpio.GPIO_Pull = GPIO_PULL_DOWN;
    f.gpio.Pin = GPIO_PIN_3;
    GPIO_InitPeripheral(GPIOA, &f.gpio);         /* PA3 MIC: input pull-down */
    f.gpio.GPIO_Mode = GPIO_MODE_INPUT;
    f.gpio.GPIO_Speed = 0;
    f.gpio.GPIO_Pull = GPIO_PULL_UP;
    f.gpio.Pin = GPIO_PIN_1;
    GPIO_InitPeripheral(GPIOB, &f.gpio);         /* PB1 CHRG: input pull-up */
    f.gpio.Pin = GPIO_PIN_7;
    GPIO_InitPeripheral(GPIOA, &f.gpio);         /* PA7 button: input pull-up */
    if (mic) {
        f.exti.line = 8;                         /* EXTI3 */
        f.exti.mode = 0;
        f.exti.trigger = 0x08;                   /* rising */
        f.exti.cmd = 1;
        EXTI_INIT(&f.exti);
    }
    f.exti.line = 0x82;                          /* EXTI1 | EXTI7 */
    f.exti.mode = 0;
    f.exti.trigger = 0x0C;                       /* falling */
    f.exti.cmd = 1;
    EXTI_INIT(&f.exti);
    GPIO_ConfigEXTILine(1, 1);                   /* EXTI1 <- PB1 */
    f.nvic.irq = 6;
    f.nvic.prio = 1;
    f.nvic.cmd = 1;
    NVIC_INIT(&f.nvic);
    if (mic) {
        GPIO_ConfigEXTILine(0, 3);               /* EXTI3 <- PA3 */
        f.nvic.irq = 7;
        f.nvic.prio = 1;
        f.nvic.cmd = 1;
        NVIC_INIT(&f.nvic);
    }
    GPIO_ConfigEXTILine(0, 7);                   /* EXTI7 <- PA7 */
    f.nvic.irq = 8;
    f.nvic.prio = 1;
    f.nvic.cmd = 1;
    NVIC_INIT(&f.nvic);
}

/* ======================================================================================= */
/* clocks                                                                                  */
/* ======================================================================================= */

/* clock_config(sysclk_hz, src): byte-identical to XD0007 (see its notes_system.md). RCC_DeInit,
 * HSI (src 0) or HSE (src 1) -- hangs if it does not stabilise --, PLL = src/2 x8 (32 MHz, 1 WS)
 * or x12 (48 MHz, 2 WS), any other frequency hangs; HCLK = SYSCLK, PCLK2 = HCLK, PCLK1 = HCLK/2;
 * switch SYSCLK to PLL and wait. */
void clock_config(uint32_t sysclk_hz, uint32_t src)
{
    uint32_t outdiv = 0, latency, pclk2, pclk1, mul = 0;
    RCC_DeInit();
    if (src == 0) {
        RCC_ConfigHsi(RCC_HSI_ENABLE);
        if (RCC_WaitHsiStable() != SUCCESS)
            for (;;) ;
    } else if (src == 1) {
        RCC_ConfigHse(RCC_HSE_ENABLE);
        if (RCC_WaitHseStable() != SUCCESS)
            for (;;) ;
    }
    if (sysclk_hz == 32000000) {
        latency = 1;
        if (src == 0 || src == 1)
            mul = RCC_PLL_MUL_8;
        pclk1 = RCC_HCLK_DIV2;
        pclk2 = RCC_HCLK_DIV1;
    } else if (sysclk_hz == 48000000) {
        latency = 2;
        if (src == 0 || src == 1)
            mul = RCC_PLL_MUL_12;
        pclk1 = RCC_HCLK_DIV2;
        pclk2 = RCC_HCLK_DIV1;
    } else {
        for (;;) ;
    }
    FLASH_SetLatency(latency);
    RCC_ConfigHclk(RCC_SYSCLK_DIV1);
    RCC_ConfigPclk2(pclk2);
    RCC_ConfigPclk1(pclk1);
    if (src == 1)
        RCC_ConfigPll(RCC_PLL_SRC_HSE, mul, RCC_PLL_PRE_2, outdiv);
    else
        RCC_ConfigPll(RCC_PLL_SRC_HSI, mul, RCC_PLL_PRE_2, outdiv);
    RCC_EnablePll(ENABLE);
    while ((SA_RCC_CTRL & (1u << 25)) == 0)
        ;
    RCC_ConfigSysclk(2);                      /* PLL */
    while (RCC_GetSysclkSrc() != 0x4000)
        ;
}

/* ======================================================================================= */
/* MIC (PA3) and charger status (PB1)                                                      */
/* ======================================================================================= */

/* mic_glitch_sample (EXTI3 while awake): PA3 already low at the edge and ~1 us later -> glitch++ */
void fnm1_0800371c(void)
{
    if ((SA_GPIOA_PID & 8) != 0)
        return;
    delay_loop(2);
    if ((SA_GPIOA_PID & 8) != 0)
        return;
    g_glitch_cnt = g_glitch_cnt + 1;
}

/* mic_count_tick (1 ms tick): PA3 low -> low counter++, high -> high counter++ (both sat. 0xFFFA;
 * cleared by mic_fire_poll) */
void fnm1_08003a28(void)
{
    if ((SA_GPIOA_PID & 8) == 0) {
        if (g_mic_low_cnt < 0xFFFA)
            g_mic_low_cnt = g_mic_low_cnt + 1;
    } else {
        if (g_mic_high_cnt < 0xFFFA)
            g_mic_high_cnt = g_mic_high_cnt + 1;
    }
}

/* mic_fire_poll (main loop): the puff state machine.
 *   PA3 high: low counter = 0; high for > 20000 ticks (20.2 s) -> draw fault (flags19 bit1);
 *     high for >= 2 ticks: idle = 0, and if no fault and not already latched: latch (flags1a bit4),
 *     puff counter++, fire start (fnm1_08004e84); if firing started (flags19 bit5): screen 1 -> 2,
 *     screen 2 stays, any other -> screen 3 + fnm1_08003e74.
 *   PA3 low for >= 2 ticks: both counters 0, flags19 bit4, flags1b bit2, latch cleared; if firing:
 *     flags19 bit5 cleared and fire stop (fnm1_080015dc). */
void fnm1_08003a6c(void)
{
    int high = (SA_GPIOA_PID & 8) != 0;
    if (high) {
        g_mic_low_cnt = 0;
        if (g_mic_high_cnt > 20000) {
            SET_BIT8(g_flags19, 2);
        } else if (g_mic_high_cnt > 1) {
            g_idle_ticks = 0;
            if ((g_flags19 & 2) || (g_flags1a & 0x10))
                return;
            SET_BIT8(g_flags1a, 0x10);
            g_puff_cnt = g_puff_cnt + 1;
            fnm1_08004e84();
            if (!(g_flags19 & 0x20))
                return;
            if (g_ui_screen == 1) {
                g_ui_screen = 2;
            } else if (g_ui_screen != 2) {
                g_ui_screen = 3;
                fnm1_08003e74();
            }
        }
    } else {
        if (g_mic_low_cnt <= 1)
            return;
        g_mic_low_cnt = 0;
        g_mic_high_cnt = 0;
        g_flags19 &= ~0x10;
        g_flags1b &= ~4;
        g_flags1a &= ~0x10;
        if (g_flags19 & 0x20) {
            g_flags19 &= ~0x20;
            fnm1_080015dc();
        }
    }
}

/* draw_glitch_window_tick (1 ms tick): 120-tick window; >= 30 MIC glitches -> flags19 bit1 */
void draw_glitch_window_tick(void)
{
    g_glitch_win = g_glitch_win + 1;
    if (g_glitch_win > 120) {
        g_glitch_win = 0;
        if (g_glitch_cnt >= 30)
            SET_BIT8(g_flags19, 2);
        g_glitch_cnt = 0;
    }
}

/* draw_event_window_tick (slow tick): puff counter >= 50 -> flags19 bit1 (checked every slow tick;
 * counter cleared every 2000 slow ticks = 20.2 s) */
void draw_event_window_tick(void)
{
    g_evt_win = g_evt_win + 1;
    if (g_evt_win > 2000) {
        g_evt_win = 0;
        if (g_puff_cnt >= 50)
            SET_BIT8(g_flags19, 2);
        g_puff_cnt = 0;
    } else if (g_puff_cnt >= 50) {
        SET_BIT8(g_flags19, 2);
    }
}

/* chg_debounce_tick (slow tick; only while 0x200000CD == 0): PB1 (charger CHRG, active low)
 * 3 slow ticks low -> charging (flags1b bit0); an edge after a debounced high (flags1a bit6)
 * counts in 0x20000022 and clears the draw fault (flags19 bit1). 3 slow ticks high -> not
 * charging. Window: once an edge is counted, after 1000 slow ticks (10.1 s) >= 5 edges set
 * flags1a bit5; counters cleared. (XD0007 button_debounce_tick, here on PB1.) */
void fnm1_08003d68(void)
{
    if (g_batt_state_cd == 0) {
        if ((SA_GPIOB_PID & 2) == 0) {
            g_chg_low_cnt = g_chg_low_cnt + 1;
            if (g_chg_low_cnt > 2) {
                g_chg_high_cnt = 0;
                g_flags1b = (uint8_t)(((g_flags1b >> 1) << 1) + 1);
                if ((g_flags1b & 1) && (g_flags1a & 0x40)) {
                    g_chg_evt_cnt = g_chg_evt_cnt + 1;
                    g_flags1a &= ~0x40;
                    g_flags19 &= ~2;
                }
            }
        } else {
            g_chg_high_cnt = g_chg_high_cnt + 1;
            if (g_chg_high_cnt > 2) {
                g_chg_low_cnt = 0;
                SET_BIT8(g_flags1a, 0x40);
                g_flags1b = (uint8_t)((g_flags1b >> 1) << 1);
            }
        }
    }
    if (g_chg_evt_cnt > 0) {
        g_chg_window = g_chg_window + 1;
        if (g_chg_window > 1000) {
            if (g_chg_evt_cnt >= 5)
                SET_BIT8(g_flags1a, 0x20);
            g_chg_window = 0;
            g_chg_evt_cnt = 0;
        }
    }
}

/* ======================================================================================= */
/* ADC / heater / battery                                                                  */
/* ======================================================================================= */

/* adc_ring_push (every ISR, not while the heater is on): ADC sample 0x20000038 -> u16 ring[8] at
 * 0x20000D58 (index 0x2000003C, wraps after 8) */
void fnm1_08001608(void)
{
    if (g_flags19 & 0x10)
        return;
    if (g_adc_ring_idx > 7) {
        g_adc_ring_idx = 0;
        g_adc_ring[g_adc_ring_idx] = g_adc_c;
    } else {
        g_adc_ring[g_adc_ring_idx] = g_adc_c;
    }
    g_adc_ring_idx = g_adc_ring_idx + 1;
}

/* gate_stuck_watchdog (1 ms tick, not while the heater is on): ADC 0x34 or 0x36 > 1000 counts
 * in 0x2000005E; > 30 such ticks (never decays) -> NVIC_SystemReset */
void fnm1_080023f4(void)
{
    if (g_flags19 & 0x10)
        return;
    if (g_adc_a > 1000 || g_adc_b > 1000) {
        g_gate_stuck_cnt = g_gate_stuck_cnt + 1;
        if (g_gate_stuck_cnt > 30) {
            g_gate_stuck_cnt = 0;
            fnm1_08003c4c();
        }
    }
}

/* juice_bars: 6 - usage/60000 (0 once usage >= 340000) */
uint8_t fnm1_08001664(void)
{
    uint8_t n;
    if (g_usage >= 340000) {
        n = 0;
    } else {
        unsigned long long qr = __aeabi_uidivmod_q(g_usage, 60000);
        n = (uint8_t)(6 - (uint32_t)qr);
    }
    return n;
}

/* batt_task_tick (main loop, every 2 ms task request): while firing: hold-off armed, counters and
 * idle cleared. After the puff: 1000 passes (~2 s) hold-off, then 0xCD = 0, 0xD0 = 1100, idle 0.
 * Otherwise: 0xD8 counts to 10000 (~20 s), afterwards 0x111 = 0x110 every pass; battery update
 * fnm1_08001224 + fnm1_080075f0. */
void fnm1_08000eb8(void)
{
    if (g_flags19 & 0x20) {
        g_postfire_hold = 1;
        g_postfire_cnt = 0;
        g_batt_idle_cnt = 0;
        g_idle_ticks = 0;
        return;
    }
    if (g_postfire_hold == 1) {
        g_postfire_cnt = g_postfire_cnt + 1;
        if (g_postfire_cnt > 1000) {
            g_postfire_hold = 0;
            g_batt_state_cd = 0;
            g_batt_val_d0 = 1100;
            g_idle_ticks = 0;
            g_postfire_cnt = 0;
        }
        return;
    }
    if (g_batt_idle_cnt < 10000)
        g_batt_idle_cnt = g_batt_idle_cnt + 1;
    else
        g_ram_111 = g_ram_110;
    fnm1_08001224();
    fnm1_080075f0();
}

/* batt_sample_volts: wait 1 ms, Vbat -> 0x2000012C and 0x200015AC, then fnm1_08005bb0 */
void fnm1_08000f64(void)
{
    wait_ms(1);
    g_vbat = batt_read_volts();
    FW_F32(0x200015AC) = g_vbat;
    fnm1_08005bb0();
}

/* vbat_low_check (main loop with batt_task_tick): hysteresis on Vbat (0x2000012C):
 * >= 2.5 and flags1b bit6 -> clear bit6, redraw (fnm1_08004684); <= 2.4 -> set bit6. */
void fnm1_080036b0(void)
{
    if (!sa_d_lt_r((double)g_vbat, 2.5)) {
        if (g_flags1b & 0x40) {
            g_flags1b &= ~0x40;
            fnm1_08004684();
        }
    } else if (!sa_d_gt((double)g_vbat, 2.4)) {
        SET_BIT8(g_flags1b, 0x40);
    }
}

/* coil_measure_ohms_N: heater gate N on at duty 0xA65, ~250 us settle, 4 samples ~55 us apart of
 * ADC 0x38 (A), the gate's sense ADC (B: 0x34 for gate 1, 0x36 for gate 2) and the ADC LSB (C),
 * trimmed means, gate off.  Va = A*2*C/1e5 V, Vb = B*2*C/1e5 V,  R = Vb / ((Va - Vb) / 0.025).
 * Returns 9.9 if Vb >= Va (no current: open coil). Float/double exactly as stock. */
static inline __attribute__((always_inline)) float coil_measure(int gate)
{
    uint16_t a[4], b[4], c[4];
    uint32_t ma, mb, mc, va, vb;
    float fa, fb, d, s;
    int i;

    if (gate == 1)
        fnm1_08004be8(0xA65);
    else
        fnm1_08004c04(0xA65);
    delay_loop(500);
    for (i = 0; i < 4; i++) {
        a[i] = g_adc_c;
        b[i] = (gate == 1) ? g_adc_a : g_adc_b;
        c[i] = g_adc_lsb16;
        if (i < 3)
            delay_loop(0x6E);
    }
    ma = filter_trimmed_mean_u16(a, 4);
    mb = filter_trimmed_mean_u16(b, 4);
    mc = filter_trimmed_mean_u16(c, 4);
    delay_loop(200);
    if (gate == 1)
        heater_off_quiet();
    else
        fnm1_0800651c();
    va = (ma << 1) * mc;
    vb = (mb << 1) * mc;
    fa = (float)((double)va / 100000.0);
    fb = (float)((double)vb / 100000.0);
    if (sa_f_le_r(fa, fb))
        return 9.9f;
    d = fa - fb;
    s = (float)((double)d / 0.025);
    return fnm1_08000274(fb, s);
}
float fnm1_08003750(void) { return coil_measure(1); }
float fnm1_080038bc(void) { return coil_measure(2); }

/* ======================================================================================= */
/* time base                                                                               */
/* ======================================================================================= */

/* LPTIM_TIM6_IRQHandler: TIM6 update (504 us).
 *   every ISR: adc_ring_push
 *   every 4th ISR (2.02 ms): fnm1_08007618, fnm1_080078e4(1), fnm1_0800620c(1), fnm1_080075bc(1)
 *   every 2nd ISR (1 ms tick): tick services
 *   every 10th tick (10 ms slow tick): loop-stall counter, idle, 10 s fire cutoff (+usage),
 *     watchdog, puff window, slow-tick flag, feeds, charger debounce, animation pace, fnm1_08006860 */
void LPTIM_TIM6_IRQHandler(void)
{
    uint8_t d;
    if (!TIM_GetIntStatus(TIM6, 1))
        return;
    TIM_ClrIntPendingBit(TIM6, 1);
    adc_ring_push();
    d = g_tick_div4 + 1;
    g_tick_div4 = d;
    if (d > 3) {
        g_tick_div4 = 0;
        fnm1_08007618();
        fnm1_080078e4(1);
        fnm1_0800620c(1);
        fnm1_080075bc(1);
    }
    d = g_tick_div2 + 1;
    g_tick_div2 = d;
    if (d <= 1)
        return;
    g_tick_div2 = 0;
    /* ---- 1 ms tick ---- */
    g_tick_count = g_tick_count + 1;
    wait_ms_tick();
    ui_ms_counter_tick();
    fnm1_08007ae8();
    flag7f_bit7_set(1);
    draw_glitch_window_tick();
    mic_count_tick();
    fnm1_08004bac(1);
    gate_stuck_watchdog();
    ms_counter_2a_tick();
    fnm1_080075c8(1);
    if (g_busy_timeout < 0xFFFA)
        g_busy_timeout = g_busy_timeout + 1;
    d = g_tick_div10 + 1;
    g_tick_div10 = d;
    if (d <= 9)
        return;
    g_tick_div10 = 0;
    /* ---- slow tick (10 ms) ---- */
    g_wdt_loop_stall = g_wdt_loop_stall + 1;
    if (g_idle_ticks < 0xFFFA)
        g_idle_ticks = g_idle_ticks + 1;
    if (g_flags19 & 0x20) {
        if (g_fire_ticks < 0xFFFA)
            g_fire_ticks = g_fire_ticks + 1;
        if (g_fire_ticks > 1000) {               /* 10.08 s cutoff */
            g_fire_x118 = 1000;
            if (g_power_mode == 0) {
                g_usage = g_usage + 1000;
                g_usage_x148 = g_usage_x148 + 1000;
            } else {
                g_usage = g_usage + 0x686;       /* 1670 */
            }
            g_fire_ticks = 0;
            g_idle_ticks = 0;
            g_ui_screen = 0x0B;
            ui_enter_screen();
        }
    }
    wdt_check_loop_stall();
    draw_event_window_tick();
    SET_BIT8(g_flags1a, 4);
    wdt_feed_tick_side();
    chg_debounce_tick();
    anim_pace_tick();
    fnm1_08006860();
}

/* ======================================================================================= */
/* LCD                                                                                     */
/* ======================================================================================= */

/* lcd_panel_regs_init: panel register set (0xFF 0xA5 unlock ... 0xFF 0x00 lock), 53 command/data
 * pairs; panel type 0 and 1 differ only in registers 0x87..0x89. Type 2: nothing; any other
 * value: NVIC_SystemReset. */
static const uint8_t sa_panel_regs[2][54][2] = {
#define SA_PANEL_REGS(r87, r88, r89) {                                                          \
    {0xFF,0xA5},{0x3E,0x08},{0x3A,0x65},{0x82,0x00},{0x98,0x00},{0x63,0x0F},{0x64,0x0F},        \
    {0xB4,0x34},{0xB5,0x30},{0x83,0x13},{0x86,0x04},{0x87,r87},{0x88,r88},{0x89,r89},           \
    {0x93,0x63},{0x96,0x81},{0xC3,0x10},{0xE6,0x00},{0x99,0x01},{0x44,0x00},{0x70,0x07},        \
    {0x71,0x19},{0x72,0x1A},{0x73,0x13},{0x74,0x19},{0x75,0x1D},{0x76,0x47},{0x77,0x0A},        \
    {0x78,0x07},{0x79,0x47},{0x7A,0x05},{0x7B,0x09},{0x7C,0x0D},{0x7D,0x0C},{0x7E,0x0C},        \
    {0x7F,0x08},{0xA0,0x0B},{0xA1,0x36},{0xA2,0x09},{0xA3,0x0D},{0xA4,0x08},{0xA5,0x23},        \
    {0xA6,0x3B},{0xA7,0x04},{0xA8,0x07},{0xA9,0x38},{0xAA,0x0A},{0xAB,0x12},{0xAC,0x0C},        \
    {0xAD,0x07},{0xAE,0x2F},{0xAF,0x07},{0xFF,0x00},                                            \
    {0x00,0x00} /* end marker (command 0x00 is never sent) */ }
    SA_PANEL_REGS(0x16, 0x25, 0x2F),
    SA_PANEL_REGS(0x19, 0x2F, 0x36),
#undef SA_PANEL_REGS
};
/* The loop keeps a single callee-saved register (push {r4, lr}) so the stack depth at the LCD
 * command/data calls equals stock: those primitives DMA their byte from a stack slot, and the slot
 * address is written to the DMA memory-address register. */
void fnm1_080024d8(void)
{
    const uint8_t *p;
    uint32_t t = g_panel_type;
    if (t == 2)
        return;
    if (t > 2)
        fnm1_08003c68();
    p = sa_panel_regs[t][0];
    do {
        fnm1_080034ac(p[0]);
        fnm1_080034cc(p[1]);
        p += 2;
    } while (p[0] != 0);
}

/* Stack depth at the LCD calls. The LCD primitives put a byte / their arguments on the stack and
 * hand its address to the DMA, so the stack depth at the call is observable (DMA CMAR). Stock
 * callers with a 5th (stack) argument keep it in the slot of a pushed scratch register (frame 8);
 * gcc needs a 16-byte frame for that. Where it matters the call is made from a naked shim with the
 * stock frame (lcd_clear, anim_fire_tick); lcd_power_on's final fill is the one exception (KNOWN: 8 bytes deeper). */

/* lcd_fill_rect(x, y, w, h, colour 0) from a naked helper, so lcd_power_on itself has no stack
 * arguments and keeps the stock 8-byte frame for all its LCD command/data calls. */
__attribute__((naked, noinline)) static void sa_fill_rect_black(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    __asm volatile ("mov r12, r0\n\t"
                    "push {r0, lr}\n\t"
                    "movs r0, #0\n\t"
                    "str r0, [sp]\n\t"
                    "mov r0, r12\n\t"
                    "bl lcd_fill_rect\n\t"
                    "pop {r0, pc}");
}

/* lcd_power_on: PB6 (LCD RESET) high/low/high 10 ms each, PA15 (LCD CS) low, SLPOUT (0x11),
 * 120 ms, panel registers, MADCTL (0x36) = 0x80 (types 0/1; 2: no data; else reset), DISPON
 * (0x29), 10 ms, RAMWR (0x2C), fill 128 x 160 black, 0x20000069 = 0x0D. */
void fnm1_08002a00(void)
{
    uint32_t t;
    GPIO_SetBits(GPIOB, GPIO_PIN_6);
    wait_ms(10);
    GPIO_ResetBits(GPIOB, GPIO_PIN_6);
    wait_ms(10);
    GPIO_SetBits(GPIOB, GPIO_PIN_6);
    wait_ms(10);
    GPIO_ResetBits(GPIOA, GPIO_PIN_15);
    fnm1_080034ac(0x11);
    wait_ms(0x78);
    lcd_panel_regs_init();
    fnm1_080034ac(0x36);
    t = g_panel_type;
    if (t == 0 || t == 1)
        fnm1_080034cc(0x80);
    else if (t != 2)
        fnm1_08003c68();
    fnm1_080034ac(0x29);
    wait_ms(10);
    fnm1_080034ac(0x2C);
    sa_fill_rect_black(0, 0, 0x80, 0xA0);     /* 8 bytes deeper than stock here (KNOWN) */
    g_lcd_state = 0x0D;
}

/* lcd_clear: lcd_fill_rect(0, 0, 128, 160, colour 0). Naked: the stock frame (push {r3, lr},
 * colour in the r3 slot) is the stack depth lcd_fill_rect's DMA source sits at. */
__attribute__((naked))
void fnm1_0800369c(void)
{
    __asm volatile ("push {r3, lr}\n\t"
                    "movs r0, #0\n\t"
                    "movs r3, #0xa0\n\t"
                    "movs r2, #0x80\n\t"
                    "mov r1, r0\n\t"
                    "str r0, [sp]\n\t"
                    "bl lcd_fill_rect\n\t"
                    "pop {r3, pc}");
}

/* blit_rgb565(dst, x, y, h, w, src, stride): copy an h x w RGB565 tile (2 bytes/pixel) from src
 * into a frame buffer of 'stride' pixels per row at (x, y). Index types exactly as stock: the row
 * counter is u16 compared signed with h, the byte counter u16 compared unsigned with 2*w. */
void fnm1_080012dc(volatile uint8_t *dst, uint32_t x, uint32_t y, uint32_t h, uint32_t w,
                   const volatile uint8_t *src, uint32_t stride)
{
    uint16_t row, i;
    uint32_t rb = w << 1, di;
    for (row = 0; (int32_t)row < (int32_t)h; row++) {
        di = ((y + row) * stride << 1) + (x << 1);
        for (i = 0; (uint32_t)i < rb; i++) {
            dst[di] = src[row * rb + i];
            di++;
        }
    }
}

/* number_split_digits(v): v %= 10000 -> thousands 0x66, hundreds 0x67, tens 0x65, ones 0x68 */
void fnm1_080018cc(uint32_t v)
{
    unsigned long long qr;
    qr = __aeabi_uidivmod_q(v, 10000);
    v = (uint32_t)(qr >> 32);
    g_digit_1000 = (uint8_t)__aeabi_uidivmod_q(v, 1000);
    v = (uint32_t)(__aeabi_uidivmod_q(v, 1000) >> 32);
    g_digit_100 = (uint8_t)__aeabi_uidivmod_q(v, 100);
    v = (uint32_t)(__aeabi_uidivmod_q(v, 100) >> 32);
    g_digit_10 = (uint8_t)__aeabi_uidivmod_q(v, 10);
    g_digit_1 = (uint8_t)(__aeabi_uidivmod_q(v, 10) >> 32);
}

/* glyph table at 0x08007CC8 (stock address; it moves in C builds, so reached via the label): {u16 w, u16 h, u32 SPI NOR address} x 12 = digits 0..9, [10] narrow
 * "1" (hundreds), [11] "%" */
struct sa_glyph { uint16_t w, h; uint32_t addr; };
extern const uint8_t Lm1_08007d08[];             /* stock literal points at entry 8 of the table */
#define SA_GLYPHS ((const struct sa_glyph *)(Lm1_08007d08 - 0x40))

/* blit of one glyph from the glyph buffer into the 40 x 13 number buffer: same loop and index
 * types as blit_rgb565(g_num_buf, x, 0, 13, w, g_glyph_buf, 40). A separate 2-argument function
 * keeps draw_percent free of stack arguments, so its frame (and the stack depth of the LCD calls
 * below it) can equal the stock 24 bytes. */
static void __attribute__((noinline)) sa_blit_glyph(uint32_t x, uint32_t w)
{
    fnm1_080012dc(g_num_buf, x, 0, 13, w, g_glyph_buf, 40);
}

static inline __attribute__((always_inline)) void sa_load_glyph(uint32_t g)
{
    const struct sa_glyph *e = &SA_GLYPHS[g];
    fnm1_0800472c(g_glyph_buf, e->addr, (uint32_t)(e->w * e->h) << 1);
}

/* draw_percent(v): battery percentage on the charging screen. Split v into digits, clear the 40 x 13 buffer (fnm1_08004bc0), draw [1]
 * (only if the hundreds digit is non-zero), tens, ones and "%" into it and blit it to the LCD at
 * (42, 114). */
void fnm1_08001e04(uint32_t v)
{
    number_split_digits(v);
    fnm1_08004bc0(0);
    if (g_digit_100 > 0) {
        sa_load_glyph(10);
        sa_blit_glyph(0, 5);
    }
    sa_load_glyph(g_digit_10);
    sa_blit_glyph(6, 10);
    sa_load_glyph(g_digit_1);
    sa_blit_glyph(0x11, 10);
    sa_load_glyph(11);
    sa_blit_glyph(0x1B, 13);
    fnm1_08006600(0x2A, 0x72, 0x28, 0x0D, g_num_buf);
}

extern const uint32_t Lm1_08007dd0[];            /* idle animation base addresses (rodata in fw_m1.S) */

/* anim_charge_tick(idx): charging screen (fnm1_08005228); idx = battery-percent decade.
 * Every > 60 slow ticks (~0.6 s) draw the next of 11 frames (42 x 68 at
 * (43, 33), 0x1650 bytes each) of animation idx (table at 0x08007DD0 of SPI NOR base addresses) */
void fnm1_08001338(uint32_t idx)
{
    const uint32_t *tab = Lm1_08007dd0;
    if (g_anim_pace <= 60)
        return;
    g_anim_pace = 0;
    if (g_anim_frame > 10) {
        g_anim_frame = 0;
        lcd_draw_xflash(0x2B, 0x21, 0x2A, 0x44, tab[idx] + g_anim_frame * 0x1650);
    } else {
        lcd_draw_xflash(0x2B, 0x21, 0x2A, 0x44, tab[idx] + g_anim_frame * 0x1650);
        g_anim_frame = g_anim_frame + 1;
    }
}

/* anim_fire_tick: firing animation, every > 4 slow ticks (~50 ms) the next of 29 frames (120 x 32
 * at (4, 86), 0x1E00 bytes each) from SPI NOR 0x1E4B0 (power mode 0) or 0x54AB0 (mode != 0).
 * C body returns the frame address (0 = nothing to draw); the naked shim keeps the stock frame
 * (push {r3, lr}, address in the r3 slot) for lcd_draw_xflash. */
uint32_t __attribute__((noinline, used)) sa_anim_fire_body(void)
{
    uint32_t base = (g_power_mode == 0) ? 0x1E4B0 : 0x54AB0, addr;
    if (g_anim_pace <= 4)
        return 0;
    g_anim_pace = 0;
    /* STALE_PARK_MARK: stock return address of the lcd_draw_xflash call drawn (include/stale.h) */
    if (g_anim_frame > 0x1C) {
        g_anim_frame = 0;
        addr = g_anim_frame * 0x1E00 + base;
        STALE_PARK_MARK(g_power_mode == 0 ? STALE_PARK_FIRE_WRAP0 : STALE_PARK_FIRE_WRAP1);
    } else {
        addr = g_anim_frame * 0x1E00 + base;
        g_anim_frame = g_anim_frame + 1;      /* stock: after the draw (RAM only) */
        STALE_PARK_MARK(g_power_mode == 0 ? STALE_PARK_FIRE_NEXT0 : STALE_PARK_FIRE_NEXT1);
    }
    return addr;
}
__attribute__((naked))
void fnm1_08003c84(void)
{
    __asm volatile ("push {r3, lr}\n\t"
                    "bl sa_anim_fire_body\n\t"
                    "cmp r0, #0\n\t"
                    "beq 1f\n\t"
                    "str r0, [sp]\n\t"
                    "movs r3, #0x20\n\t"
                    "movs r2, #0x78\n\t"
                    "movs r1, #0x56\n\t"
                    "movs r0, #4\n\t"
                    "bl lcd_draw_xflash\n"
                    "1:\n\t"
                    "pop {r3, pc}");
}
