/* REPLACES: draw_cnt2_clear wdt_feed_tick_side wdt_feed_loop_side exti_wake_disable draw_exti_init EXTI0_1_IRQHandler EXTI2_3_IRQHandler sleep_wake_sources_init draw_glitch_window_tick draw_event_window_tick usart2_pins_init heater_is_busy HardFault_Handler usart2_init LPTIM_TIM6_IRQHandler upload_poll NMI_Handler usart2_nvic_init button_debounce_tick clock_config PendSV_Handler SVC_Handler swd_pins_init tick_event_set ui_ram010_set sleep_park_pins SysTick_Handler wdt_check_loop_stall USART2_IRQHandler uart_frame_gap_tick uart_send3 uart_cmd_exit_upload uart_cmd_enter_upload meas_sample4 uart_upload_block board_gpio_init wait_ms delay_loop wait_ms_tick sys_sleep ui_ms_counter_tick ui_ram010_poll main wdt_check_tick_stall flag7f_bit7_set upload_timeout_tick */
/*
 * system.c -- RAZ XD0007 (N32G031) main loop and system services:
 *   main loop, board GPIO init, clock (re)configuration, STOP-mode sleep (pin parking, wake sources,
 *   re-init), EXTI wake handlers, the TIM6 time base (0.5 ms ISR -> 1 ms tick -> 11 ms slow tick),
 *   two software watchdogs (NVIC_SystemReset), SWD pin setup and the USART2 (PA2/PA3, 57600 8N1)
 *   factory link that uploads data blocks into the external SPI NOR flash.
 * See tools/notes_system.md for the hardware/protocol description.
 *
 * Time units: "ISR" = one TIM6 update interrupt (12101 TIM clocks, ~0.5 ms), "tick" = every 2nd ISR
 * (~1 ms), "slow tick" = every 11th tick (~11 ms).
 */
#include "n32g031.h"
#include "system.h"

/* ---- functions of other modules (stock asm or their C replacements) ---- */
extern void usart2_clock_enable(void);              /* RCC: enable USART2 APB1 clock                       */
extern void draw_idle_sample(void);              /* PA0 rising edge while awake: count glitch           */
extern uint32_t filter_trimmed_mean_u32(uint32_t *v, uint32_t n);
extern void flash_sector_erase(uint32_t addr);     /* SPI NOR: 4 KB sector erase (cmd 0x20)               */
extern void flash_write(const volatile uint8_t *buf, uint32_t addr, uint32_t len); /* SPI NOR program */
extern void lcd_spi_shutdown(void);              /* SPI1 (LCD) deinit                                   */
extern void flash_spi_power_down(void);              /* SPI2 (flash) deinit                                 */
extern void backlight_idle_dim(void);
extern void tick_timer_init(void);              /* timers + NVIC init                                  */
extern void pwm_init(void);              /* PWM timers / AF pins init                           */
extern void adc_start(void);              /* ADC init + start                                    */
extern void flash_spi_init(void);              /* SPI2 flash init                                     */
extern void lcd_spi_init(void);              /* SPI1 LCD init                                       */
extern void lcd_power_state_reset(void);
extern void batt_init_wake(void);
extern void batt_update_empty_flag(void);
extern void chg_disable(void);
extern float heater_measure_coil_ohms(void);
extern void heater_off(void);
extern void heater_duty_calc(void);
extern void heater_set_duty(uint16_t v);
extern void ui_anim_pace_reset(void);
extern void ui_anim_frame_reset(void);
extern void batt_ring_push(void);
extern void ui_screen_timer_tick(void);
extern void draw_debounce_tick(void);
extern void power_tick_set(uint32_t v);
extern void heater_stuck_watchdog(void);
extern void led_tick_count(void);
extern void ui_logo_pace_tick(void);
extern void led_fade_tick(void);
extern void led_breathe_from_on(void);
extern void ui_enter_screen(void);
extern void ui_anim_pace_tick(void);
extern void fire_draw_poll(void);
extern void lcd_power_on_blocking(void);              /* LCD controller init                                 */
extern void batt_init_cold(void);
extern void flash_load_usage(void);
extern void ui_draw_home(void);
extern void backlight_wake(void);
extern void power_poll(void);
extern void ui_dispatch(void);
extern void ui_check_version_request(void);

/* ---- own functions, forward ---- */
void uart_send3(const volatile uint8_t *p);
void delay_loop(uint32_t n);
void uart_cmd_exit_upload(volatile uint8_t *buf);
void uart_upload_block(volatile uint8_t *buf);
void swd_pins_init(void);
void draw_exti_init(void);
void usart2_nvic_init(void);
void usart2_pins_init(void);
void sleep_park_pins(void);
void sleep_wake_sources_init(void);
void draw_cnt2_clear(void);
void clock_config(uint32_t sysclk_hz, uint32_t src);
void exti_wake_disable(void);
void board_gpio_init(void);
void usart2_init(void);
void meas_sample4(void);
void wait_ms(uint32_t ms);
void wait_ms_tick(void);
void ui_ms_counter_tick(void);
void flag7f_bit7_set(uint32_t on);
void tick_event_set(void);
void upload_timeout_tick(void);
void draw_glitch_window_tick(void);
void ui_ram010_set(uint16_t v);
void wdt_check_loop_stall(void);
void draw_event_window_tick(void);
void wdt_feed_tick_side(void);
void button_debounce_tick(void);
void uart_frame_gap_tick(void);
void uart_cmd_enter_upload(void);
void ui_ram010_poll(void);
void wdt_feed_loop_side(void);
void wdt_check_tick_stall(void);
void sys_sleep(void);
void upload_poll(void);
int  heater_is_busy(void);

#define NVIC_INIT(p)  NVIC_Init((NVIC_InitType *)(p))
#define EXTI_INIT(p)  EXTI_InitPeripheral((EXTI_InitType *)(p))

/* Double compares go through the stock MicroLIB flag-setting helpers, as in the original (gcc's
 * own __aeabi_dcmp* would pull libgcc _arm_cmpdf2.o, which redefines them and breaks the link).
 * SYS_DCMP(name, helper, cc): int name(a, b) = "condition cc holds after helper(a, b)". */
#define SYS_DCMP(name, helper, cc)                                                             \
    static inline __attribute__((always_inline)) int name(double a, double b)                  \
    {                                                                                          \
        register double ra __asm__("r0") = a;                                                  \
        register double rb __asm__("r2") = b;                                                  \
        int res;                                                                               \
        __asm__ volatile("bl " helper "\n\tb" cc " 1f\n\tmovs %0, #0\n\tb 2f\n1:\n\tmovs %0, #1\n2:" \
                         : "=&l"(res), "+r"(ra), "+r"(rb) : : "r12", "lr", "cc");             \
        return res;                                                                            \
    }
SYS_DCMP(sys_d_gt, "__aeabi_cdcmple", "hi")     /* a > b  (or unordered) */
SYS_DCMP(sys_d_lt_r, "__aeabi_cdrcmple", "hi")  /* b > a, i.e. a < b (or unordered) */

/* ======================================================================================= */
/* small state helpers                                                                     */
/* ======================================================================================= */

/* draw_cnt2_clear: zero the draw-sensor event counter 0x2000016E (before STOP) */
__attribute__((noinline))
void draw_cnt2_clear(void) { g_draw_cnt2 = 0; }

/* wdt_feed_tick_side: main-loop-pass counter 0x20000050 = 0 (called every slow tick) */
__attribute__((noinline))
void wdt_feed_tick_side(void) { g_wdt_tick_stall = 0; }

/* wdt_feed_loop_side: slow-tick stall counter 0x2000004C = 0 (called every main-loop pass) */
__attribute__((noinline))
void wdt_feed_loop_side(void) { g_wdt_loop_stall = 0; }

/* sys_heater_busy: 1 if 0x2000005E (output active) is non-zero -- blocks sleep */
__attribute__((noinline))
int heater_is_busy(void) { return g_heater_req != 0 ? 1 : 0; }

/* tick_event_set: flags7e bit1 = 1 (every tick) */
void tick_event_set(void) { g_flags7e = (g_flags7e & ~2) + 2; }

/* set_ram010: 0x20000010 = v (called with 1 every tick; ui_ram010_poll consumes it) */
__attribute__((noinline))
void ui_ram010_set(uint16_t v) { g_ram010_tick_req = v; }

/* wait_tick_dec: wait_ms countdown, every tick */
void wait_ms_tick(void)
{
    if (g_delay_ms != 0)
        g_delay_ms = g_delay_ms - 1;
}

/* wait_ms: busy-wait n ticks (~1 ms each) using the TIM6 tick (hangs if the tick ISR is off) */
void wait_ms(uint32_t ms)
{
    g_delay_ms = ms;
    while (g_delay_ms != 0)
        ;
}

/* delay_loop: CPU busy loop, (n+1) x (19 nops + loop overhead) -- ~0.5 us/iteration at 48 MHz */
void delay_loop(uint32_t n)
{
    uint32_t m;
    __asm volatile ("nop");
    do {
        __asm volatile ("nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n"
                        "nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop");
        m = n;
        n = (n - 1) & 0xFFFF;
    } while (m != 0);
}

/* ui_ms_counter_tick: 0x20000078 saturating ms counter (stops at 0xFFFA) */
void ui_ms_counter_tick(void)
{
    if (g_lcd_power_ms < 0xFFFA)
        g_lcd_power_ms = g_lcd_power_ms + 1;
}

/* ui_ram010_poll: if 0x20000010 == 1 (set by tick) clear it and run fire_draw_poll (main loop) */
void ui_ram010_poll(void)
{
    if (g_ram010_tick_req == 1) {
        g_ram010_tick_req = 0;
        fire_draw_poll();
    }
}

/* flags7f_set_bit7: flags7f bit7 = on & 1 (tick sets it to 1) */
void flag7f_bit7_set(uint32_t on)
{
    g_flags7f = (g_flags7f & ~0x80) | ((on << 7) & 0x80);
}

/* draw_glitch_window: every tick. 120 ms window: >= 30 PA0 glitches in it -> flags7f bit1 (fault) */
void draw_glitch_window_tick(void)
{
    g_draw_win = g_draw_win + 1;
    if (g_draw_win > 120) {
        g_draw_win = 0;
        if (g_draw_glitch >= 30)
            g_flags7f = (g_flags7f & ~2) + 2;
        g_draw_glitch = 0;
    }
}

/* draw_event_window: every slow tick. counter 0x2000016E >= 50 -> flags7f bit1 (checked every
 * slow tick, counter cleared every 2000 slow ticks ~22 s) */
void draw_event_window_tick(void)
{
    g_draw_win2 = g_draw_win2 + 1;
    if (g_draw_win2 > 2000) {
        g_draw_win2 = 0;
        if (g_draw_cnt2 >= 50)
            g_flags7f = (g_flags7f & ~2) + 2;
        g_draw_cnt2 = 0;
    } else if (g_draw_cnt2 >= 50) {
        g_flags7f = (g_flags7f & ~2) + 2;
    }
}

/* ======================================================================================= */
/* software watchdogs                                                                      */
/* ======================================================================================= */

/* wdt_check_loop_stall: slow tick. If armed (flags80 bit1) and the main loop has not cleared
 * 0x2000004C for more than 50 (a, g1) / 500 (w) slow ticks: reset. Only variant w increments the
 * counter (in the tick ISR), so in a/g1 this never fires. */
void wdt_check_loop_stall(void)
{
    if (g_flags80 & 2) {
#if defined(VARIANT_W)
        if (g_wdt_loop_stall > 500) {
#else
        if (g_wdt_loop_stall > 50) {
#endif
            g_wdt_loop_stall = 0;
            NVIC_SystemReset();
        }
    }
}

/* wdt_check_tick_stall: main loop. If armed and more than 30000 main-loop passes happened
 * without a slow tick (TIM6 ISR dead): reset. */
void wdt_check_tick_stall(void)
{
    if (g_flags80 & 2) {
        uint32_t n = g_wdt_tick_stall + 1;
        g_wdt_tick_stall = n;
        if (n > 30000) {
            g_wdt_tick_stall = 0;
            NVIC_SystemReset();
        }
    }
}

/* ======================================================================================= */
/* exception handlers                                                                      */
/* ======================================================================================= */

void NMI_Handler(void) { }
void SVC_Handler(void) { }
void PendSV_Handler(void) { }
void SysTick_Handler(void) { }

/* HardFault_Handler: inlined NVIC_SystemReset -- any fault reboots the chip */
void HardFault_Handler(void)
{
    __asm volatile ("nop");
    NVIC_SystemReset();
}

/* exti0_1_isr: EXTI0 = PA0 draw sensor rising edge. Asleep (flags82 bit0): record wake reason 1;
 * awake: draw_idle_sample (counts glitches, i.e. edges where PA0 is already low again). EXTI1 cleared. */
void EXTI0_1_IRQHandler(void)
{
    if (EXTI_GetITStatus(1)) {
        EXTI_ClrITPendBit(1);
        if (g_flags82 & 1)
            g_wake_reason = 1;
        else
            draw_idle_sample();
    }
    if (EXTI_GetITStatus(2))
        EXTI_ClrITPendBit(2);
}

/* exti2_3_isr: EXTI2 = PB2 button falling edge (enabled only for sleep): wake reason 2 */
void EXTI2_3_IRQHandler(void)
{
    if (EXTI_GetITStatus(4)) {
        EXTI_ClrITPendBit(4);
        g_wake_reason = 2;
    }
    if (EXTI_GetITStatus(8))
        EXTI_ClrITPendBit(8);
}

/* ======================================================================================= */
/* GPIO / EXTI / NVIC configuration                                                        */
/* ======================================================================================= */

/* swd_pins_init: PA13 (SWDIO) AF0 AF_PP pull-up, PA14 (SWCLK) AF0 AF_PP pull-down.
 * Naked shim with the stock frame (push {lr}; sub sp,#0x1c; struct at sp+4): the struct it leaves
 * on the stack is what draw_exti_init, called later from board_gpio_init at the same stack depth,
 * reads as its uninitialised GPIO_Pull (= 2, pull-down for PA0) and GPIO_Current (= 1). */
void __attribute__((noinline, used)) sys_swd_pins_body(GPIO_InitType *g)
{
    GPIO_InitStruct(g);
    g->Pin = GPIO_PIN_13;
    g->GPIO_Speed = 0;
    g->GPIO_Pull = GPIO_PULL_UP;
    g->GPIO_Mode = GPIO_MODE_AF_PP;
    g->GPIO_Alternate = 0;
    GPIO_InitPeripheral(GPIOA, g);
    g->Pin = GPIO_PIN_14;
    g->GPIO_Pull = GPIO_PULL_DOWN;
    GPIO_InitPeripheral(GPIOA, g);
}
__attribute__((naked))
void swd_pins_init(void)
{
    __asm volatile ("push {lr}\n\t"
                    "sub sp, #0x1c\n\t"
                    "add r0, sp, #4\n\t"
                    "bl sys_swd_pins_body\n\t"
                    "add sp, #0x1c\n\t"
                    "pop {pc}");
}

/* draw_exti_init: PA0 input, EXTI0 rising+falling edge interrupt (line cfg), GPIO mode IT_RISING,
 * NVIC EXTI0_1 enabled.
 * Stock quirk: GPIO_Pull, GPIO_Current and the NVIC priority are never written: they are stale
 * stack bytes of the caller (whatever the previous callees left there). To keep that behaviour the
 * function is a naked shim that builds the stock frame (push {lr}; sub sp,#0x24: NVIC struct at
 * sp+0, EXTI struct at sp+4, GPIO struct at sp+0xc) and lets the C body fill it in place. */
struct sys_frame_18d4 {
    sys_nvic_init_t nvic;          /* sp+0   (prio never written) */
    uint8_t pad;
    sys_exti_init_t exti;          /* sp+4   */
    GPIO_InitType gpio;            /* sp+0xc (Pull, Current, Alternate never written) */
};
void __attribute__((noinline, used)) sys_draw_exti_init_body(struct sys_frame_18d4 *f)
{
    f->gpio.GPIO_Mode = 0;
    f->gpio.GPIO_Speed = 0;
    f->gpio.GPIO_Mode = GPIO_MODE_IT_RISING;
    f->gpio.Pin = GPIO_PIN_0;
    GPIO_InitPeripheral(GPIOA, &f->gpio);
    f->exti.line = 1;
    f->exti.mode = 0;              /* interrupt */
    f->exti.trigger = 0x10;        /* rising+falling */
    f->exti.cmd = 1;
    EXTI_INIT(&f->exti);
    GPIO_ConfigEXTILine(0, 0);     /* EXTI0 <- PA0 */
    f->nvic.irq = 6;               /* EXTI0_1 */
    /* Stock never writes the priority: it is a stale stack byte (left by GPIO_InitPeripheral's
     * register save). On a real boot it gives NVIC level 3 in images a/g1 and level 2 in w
     * (measured with tools/boottrace.py). gcc leaves a different byte, so pin the stock result. */
#if defined(VARIANT_W)
    f->nvic.prio = 2;
#else
    f->nvic.prio = 3;
#endif
    f->nvic.cmd = 1;
    NVIC_INIT(&f->nvic);
}
__attribute__((naked))
void draw_exti_init(void)
{
    __asm volatile ("push {lr}\n\t"
                    "sub sp, #0x24\n\t"
                    "mov r0, sp\n\t"
                    "bl sys_draw_exti_init_body\n\t"
                    "add sp, #0x24\n\t"
                    "pop {pc}");
}

/* exti_wake_disable: after wake: EXTI lines 0+2 disabled (falling, LineCmd=DISABLE), EXTI0 <- PA0,
 * NVIC EXTI0_1 and EXTI2_3 disabled. (Stock also maps EXTI6 <- PB6 here, harmless.) */
void exti_wake_disable(void)
{
    struct { sys_nvic_init_t nvic; uint8_t pad; sys_exti_init_t exti; } f;
    f.exti.line = 5;
    f.exti.mode = 0;
    f.exti.trigger = 0x0C;
    f.exti.cmd = 0;
    EXTI_INIT(&f.exti);
    GPIO_ConfigEXTILine(0, 0);
    f.nvic.irq = 6;
    f.nvic.prio = 1;
    f.nvic.cmd = 0;
    NVIC_INIT(&f.nvic);
    GPIO_ConfigEXTILine(1, 6);
    f.nvic.irq = 7;
    f.nvic.prio = 1;
    f.nvic.cmd = 0;
    NVIC_INIT(&f.nvic);
}

/* sleep_wake_sources_init: STOP wake sources. PA0 input pull-down, EXTI0 rising (draw);
 * PB2 input pull-up, EXTI2 falling (button). NVIC EXTI0_1 / EXTI2_3 priority 1 enabled. */
void sleep_wake_sources_init(void)
{
    struct { sys_nvic_init_t nvic; uint8_t pad; sys_exti_init_t exti; GPIO_InitType gpio; } f;
    GPIO_InitStruct(&f.gpio);
    f.gpio.GPIO_Mode = GPIO_MODE_INPUT;
    f.gpio.GPIO_Speed = 0;
    f.gpio.GPIO_Pull = GPIO_PULL_DOWN;
    f.gpio.Pin = GPIO_PIN_0;
    GPIO_InitPeripheral(GPIOA, &f.gpio);
    f.gpio.GPIO_Mode = GPIO_MODE_INPUT;
    f.gpio.GPIO_Speed = 0;
    f.gpio.GPIO_Pull = GPIO_PULL_UP;
    f.gpio.Pin = GPIO_PIN_2;
    GPIO_InitPeripheral(GPIOB, &f.gpio);
    f.exti.line = 1;
    f.exti.mode = 0;
    f.exti.trigger = 0x08;         /* rising */
    f.exti.cmd = 1;
    EXTI_INIT(&f.exti);
    f.exti.line = 4;
    f.exti.mode = 0;
    f.exti.trigger = 0x0C;         /* falling */
    f.exti.cmd = 1;
    EXTI_INIT(&f.exti);
    GPIO_ConfigEXTILine(0, 0);     /* EXTI0 <- PA0 */
    f.nvic.irq = 6;
    f.nvic.prio = 1;
    f.nvic.cmd = 1;
    NVIC_INIT(&f.nvic);
    GPIO_ConfigEXTILine(1, 2);     /* EXTI2 <- PB2 */
    f.nvic.irq = 7;
    f.nvic.prio = 1;
    f.nvic.cmd = 1;
    NVIC_INIT(&f.nvic);
}

/* usart2_pins_init: PA2 = USART2_TX, PA3 = USART2_RX (AF4, AF push-pull, no pull) */
void usart2_pins_init(void)
{
    GPIO_InitType g;
    GPIO_InitStruct(&g);
    g.Pin = GPIO_PIN_2;
    g.GPIO_Mode = GPIO_MODE_AF_PP;
    g.GPIO_Alternate = 4;
    GPIO_InitPeripheral(GPIOA, &g);
    g.Pin = GPIO_PIN_3;
    g.GPIO_Alternate = 4;
    GPIO_InitPeripheral(GPIOA, &g);
}

/* usart2_nvic_init: NVIC USART2 (IRQ 17) priority 0 enabled */
void usart2_nvic_init(void)
{
    sys_nvic_init_t n;
    n.irq = 17;
    n.prio = 0;
    n.cmd = 1;
    NVIC_INIT(&n);
}

/* usart2_init: 57600 8N1, RX+TX, RX-not-empty interrupt, flags cleared, enabled */
void usart2_init(void)
{
    usart2_clock_enable();
    usart2_nvic_init();
    usart2_pins_init();
    g_usart2_init->BaudRate = 57600;
    g_usart2_init->WordLength = 0;
    g_usart2_init->StopBits = 0;
    g_usart2_init->Parity = 0;
    g_usart2_init->HardwareFlowControl = 0;
    g_usart2_init->Mode = 0x0C;
    USART_Init(USART2, g_usart2_init);
    USART_ConfigInt(USART2, 0x525, ENABLE);   /* USART_INT_RXDNE */
    USART_ClrFlag(USART2, 0x20);              /* RXDNE */
    USART_ClrFlag(USART2, 0x40);              /* TXC */
    USART_Enable(USART2, ENABLE);
}

/* board_gpio_init: clocks for AFIO/GPIOA/B/C/..., SWD pins, then the run-mode pin states:
 *   PA1, PA7, PB0 analog (ADC); PA5 OD high; PB4 OD high; PA4 out high (display power);
 *   PA12 out, PA4 set again; PB1, PB2 inputs; PC15 input; PC14 out low (charge enable);
 *   PA0 input pull-down; PB2 input pull-up; PB1 out pull-up low; then PA0 EXTI (draw_exti_init). */
void board_gpio_init(void)
{
    GPIO_InitType g;
    RCC_EnableAPB2PeriphClk(0x301D, ENABLE);
    swd_pins_init();
    GPIO_InitStruct(&g);
    g.Pin = GPIO_PIN_1 | GPIO_PIN_7;
    g.GPIO_Mode = GPIO_MODE_ANALOG;
    GPIO_InitPeripheral(GPIOA, &g);
    g.Pin = GPIO_PIN_0;
    g.GPIO_Mode = GPIO_MODE_ANALOG;
    GPIO_InitPeripheral(GPIOB, &g);
    g.Pin = GPIO_PIN_5;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_OD;
    GPIO_InitPeripheral(GPIOA, &g);
    GPIO_SetBits(GPIOA, GPIO_PIN_5);
    g.Pin = GPIO_PIN_4;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_OD;
    GPIO_InitPeripheral(GPIOB, &g);
    GPIO_SetBits(GPIOB, GPIO_PIN_4);
    g.Pin = GPIO_PIN_4;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOA, &g);
    GPIO_SetBits(GPIOA, GPIO_PIN_4);
    g.Pin = GPIO_PIN_12;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOA, &g);
    GPIO_SetBits(GPIOA, GPIO_PIN_4);          /* stock sets PA4 again (not PA12) */
    g.GPIO_Mode = GPIO_MODE_INPUT;
    g.GPIO_Speed = 0;
    g.Pin = GPIO_PIN_1 | GPIO_PIN_2;
    GPIO_InitPeripheral(GPIOB, &g);
    g.GPIO_Mode = GPIO_MODE_INPUT;
    g.GPIO_Speed = 0;
    g.Pin = GPIO_PIN_15;
    GPIO_InitPeripheral(GPIOC, &g);
    g.Pin = GPIO_PIN_14;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOC, &g);
    GPIO_ResetBits(GPIOC, GPIO_PIN_14);
    GPIO_InitStruct(&g);
    g.GPIO_Mode = GPIO_MODE_INPUT;
    g.GPIO_Speed = 0;
    g.GPIO_Pull = GPIO_PULL_DOWN;
    g.Pin = GPIO_PIN_0;
    GPIO_InitPeripheral(GPIOA, &g);
    g.GPIO_Mode = GPIO_MODE_INPUT;
    g.GPIO_Speed = 0;
    g.GPIO_Pull = GPIO_PULL_UP;
    g.Pin = GPIO_PIN_2;
    GPIO_InitPeripheral(GPIOB, &g);
    g.Pin = GPIO_PIN_1;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOB, &g);
    GPIO_ResetBits(GPIOB, GPIO_PIN_1);
    draw_exti_init();
}

/* sleep_park_pins: before STOP. ADC and TIM6 deinit, SPI1/SPI2 deinit, then every pin parked
 * (see notes_system.md table), TIM3/TIM1/TIM8 deinit.
 * Stock quirk: GPIO_Current is never written (stale stack byte) until the GPIO_InitStruct near the
 * end; naked shim with the stock frame (push {lr}; sub sp,#0x1c; struct at sp+4), body fills it. */
struct sys_frame_45ac { GPIO_InitType g; };
void __attribute__((noinline, used)) sys_park_pins_body(struct sys_frame_45ac *pf)
{
#define f (*pf)
    ADC_DeInit(ADC);
    TIM_DeInit(TIM6);
    lcd_spi_shutdown();
    flash_spi_power_down();
    /* GPIO_Current is never written by stock (stale word, ORed into DS): it is 1 on every
     * real sleep entry (measured with tools/boottrace.py). Pinned, see notes_system.md. */
    f.g.GPIO_Current = 1;
    f.g.Pin = GPIO_PIN_0 | GPIO_PIN_1;
    f.g.GPIO_Speed = 0;
    f.g.GPIO_Pull = GPIO_PULL_DOWN;
    f.g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOB, &f.g);                 /* PB0, PB1 out low pull-down */
    GPIO_ResetBits(GPIOB, GPIO_PIN_0 | GPIO_PIN_1);
    f.g.Pin = GPIO_PIN_15;
    GPIO_InitPeripheral(GPIOC, &f.g);                 /* PC15 out low */
    GPIO_ResetBits(GPIOC, GPIO_PIN_15);
    f.g.Pin = GPIO_PIN_8;
    GPIO_InitPeripheral(GPIOB, &f.g);                 /* PB8 (heater gate) out low */
    GPIO_ResetBits(GPIOB, GPIO_PIN_8);
    f.g.Pin = GPIO_PIN_12;
    GPIO_InitPeripheral(GPIOA, &f.g);                 /* PA12 out low */
    GPIO_ResetBits(GPIOA, GPIO_PIN_12);
    f.g.Pin = GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11;
    GPIO_InitPeripheral(GPIOA, &f.g);                 /* PA8..PA11 (flash bus) out low */
    GPIO_ResetBits(GPIOA, GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11);
    f.g.Pin = GPIO_PIN_15;
    GPIO_InitPeripheral(GPIOA, &f.g);                 /* PA15 (LCD CS) out low */
    GPIO_ResetBits(GPIOA, GPIO_PIN_15);
    f.g.Pin = GPIO_PIN_3 | GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7;
    GPIO_InitPeripheral(GPIOB, &f.g);                 /* PB3,5,6,7 (LCD bus) out low */
    GPIO_ResetBits(GPIOB, GPIO_PIN_3 | GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7);
    f.g.Pin = GPIO_PIN_4;
    GPIO_InitPeripheral(GPIOA, &f.g);                 /* PA4 (LCD power) out low */
    GPIO_ResetBits(GPIOA, GPIO_PIN_4);
    f.g.Pin = GPIO_PIN_14;
    GPIO_InitPeripheral(GPIOC, &f.g);                 /* PC14 (charge enable) out low */
    GPIO_ResetBits(GPIOC, GPIO_PIN_14);
    f.g.Pin = GPIO_PIN_5;
    f.g.GPIO_Pull = GPIO_PULL_UP;
    f.g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOA, &f.g);                 /* PA5 (LED) out high pull-up */
    GPIO_SetBits(GPIOA, GPIO_PIN_5);
    f.g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    f.g.GPIO_Pull = 0;
    f.g.GPIO_Speed = 0;
    f.g.Pin = GPIO_PIN_4;
    GPIO_InitPeripheral(GPIOB, &f.g);                 /* PB4 out high */
    GPIO_SetBits(GPIOB, GPIO_PIN_4);
    f.g.Pin = GPIO_PIN_2 | GPIO_PIN_3;
    f.g.GPIO_Pull = GPIO_PULL_DOWN;
    f.g.GPIO_Speed = 0;
    f.g.GPIO_Mode = GPIO_MODE_OUTPUT_OD;
    GPIO_InitPeripheral(GPIOA, &f.g);                 /* PA2, PA3 (USART2) OD high (released) */
    GPIO_SetBits(GPIOA, GPIO_PIN_2 | GPIO_PIN_3);
    f.g.Pin = GPIO_PIN_8;
    f.g.GPIO_Speed = 0;
    f.g.GPIO_Pull = GPIO_PULL_DOWN;
    f.g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOB, &f.g);                 /* PB8 again: out low */
    GPIO_ResetBits(GPIOB, GPIO_PIN_8);
    f.g.Pin = GPIO_PIN_13 | GPIO_PIN_14;
    f.g.GPIO_Speed = 0;
    f.g.GPIO_Pull = 0;
    f.g.GPIO_Mode = GPIO_MODE_INPUT;
    GPIO_InitPeripheral(GPIOA, &f.g);                 /* PA13/PA14 (SWD) input floating */
    f.g.Pin = GPIO_PIN_6;
    f.g.GPIO_Speed = 0;
    f.g.GPIO_Pull = 0;
    f.g.GPIO_Mode = GPIO_MODE_OUTPUT_OD;
    GPIO_InitPeripheral(GPIOA, &f.g);                 /* PA6 (backlight) OD high = off */
    GPIO_SetBits(GPIOA, GPIO_PIN_6);
    GPIO_InitStruct(&f.g);
    f.g.Pin = GPIO_PIN_1 | GPIO_PIN_7;
    f.g.GPIO_Speed = 0;
    f.g.GPIO_Pull = GPIO_PULL_DOWN;
    f.g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOA, &f.g);                 /* PA1, PA7 (ADC) out low */
    GPIO_ResetBits(GPIOA, GPIO_PIN_1 | GPIO_PIN_7);
    f.g.Pin = GPIO_PIN_0;
    f.g.GPIO_Mode = GPIO_MODE_OUTPUT_PP;
    GPIO_InitPeripheral(GPIOB, &f.g);                 /* PB0 out low */
    GPIO_ResetBits(GPIOB, GPIO_PIN_0);
    TIM_DeInit(TIM3);
    TIM_DeInit(TIM1);
    TIM_DeInit(TIM8);
#undef f
}
__attribute__((naked))
void sleep_park_pins(void)
{
    __asm volatile ("push {lr}\n\t"
                    "sub sp, #0x1c\n\t"
                    "add r0, sp, #4\n\t"
                    "bl sys_park_pins_body\n\t"
                    "add sp, #0x1c\n\t"
                    "pop {pc}");
}

/* ======================================================================================= */
/* clocks                                                                                  */
/* ======================================================================================= */

/* clock_config(sysclk_hz, src): RCC_DeInit, start HSI (src 0) or HSE (src 1) -- hang if it does
 * not stabilise --, PLL = src/2 x8 (32 MHz, 1 wait state) or x12 (48 MHz, 2 WS), any other
 * frequency hangs; HCLK = SYSCLK, PCLK2 = HCLK, PCLK1 = HCLK/2; switch SYSCLK to PLL and wait.
 * Only called as clock_config(48000000, 0). (src outside 0/1 would pass a stale PLL multiplier.) */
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
    while ((SYS_RCC_CTRL & (1u << 25)) == 0)
        ;
    RCC_ConfigSysclk(2);                      /* PLL */
    while (RCC_GetSysclkSrc() != 0x4000)
        ;
}

/* ======================================================================================= */
/* sleep                                                                                   */
/* ======================================================================================= */

/* sample_meas_x4: read 0x20000148 four times ~40 us apart, filter_trimmed_mean_u32(samples, 4) -> 0x20000040 */
void meas_sample4(void)
{
    uint32_t s[4];
    s[0] = g_meas_x148;
    delay_loop(0x50);
    s[1] = g_meas_x148;
    delay_loop(0x50);
    s[2] = g_meas_x148;
    delay_loop(0x50);
    s[3] = g_meas_x148;
    FW_U32(0x20000040) = filter_trimmed_mean_u32(s, 4);
}

/* sys_sleep: idle -> STOP mode -> wake -> full re-init (see notes_system.md). Returns awake. */
void sys_sleep(void)
{
    float v;
    g_flags80 &= ~2;                          /* disarm watchdogs */
    backlight_idle_dim();
    sleep_park_pins();                            /* park all pins, peripherals off */
    sleep_wake_sources_init();                            /* wake sources: PA0 rise, PB2 fall */
    g_wake_reason = 0;
    g_ui_state = 0;
    g_flags81 &= ~2;
    g_flags82 = (g_flags82 & ~1) | 1;         /* asleep */
    draw_cnt2_clear();
    PWR_EnterSTOPMode(PWR_STOPENTRY_WFI);
    /* ---- woken by EXTI0 (PA0) or EXTI2 (PB2) ---- */
    clock_config(48000000, 0);                 /* HSI -> PLL 48 MHz */
    exti_wake_disable();                            /* disable wake EXTIs */
    delay_loop(0x14);
    g_flags82 &= ~1;                          /* awake */
    board_gpio_init();
    tick_timer_init();
    pwm_init();
    GPIO_ResetBits(GPIOB, GPIO_PIN_4);
    GPIO_SetBits(GPIOA, GPIO_PIN_4);          /* display power on */
    adc_start();
    flash_spi_init();
    lcd_spi_init();
    usart2_init();
    g_idle_ticks = 0;
    g_ui_screen = 1;
    lcd_power_state_reset();
    batt_init_wake();
    batt_update_empty_flag();
    delay_loop(500);
    if ((SYS_GPIOA_PID & 1) != 0) {           /* draw sensor active after ~250 us */
        delay_loop(200);
        if ((SYS_GPIOA_PID & 1) != 0 && !(g_flags7f & 2) && !(g_flags80 & 0x10)) {
            g_flags80 = (g_flags80 & ~0x10) + 0x10;
            if (!(g_flags7f & 8) && !(g_flags7f & 0x10)) {
                g_flags7f = (g_flags7f & ~0x10) + 0x10;
                chg_disable();
                meas_sample4();
                g_heater_stuck_cnt = 0;
                v = heater_measure_coil_ohms();
                g_coil_value = v;
                if (!sys_d_gt((double)g_coil_value, 0.6)) {          /* v <= 0.6 */
                    heater_off();
                    g_flags7f &= ~0x20;
                } else if (!sys_d_lt_r((double)g_coil_value, 3.0)) { /* v >= 3.0 */
                    heater_off();
                    g_flags7f &= ~0x20;
                } else {
                    heater_duty_calc();
                    heater_set_duty(g_heater_duty_start);
                    g_fire_x140 = 0;
                    g_fire_ticks = 0;
                    ui_anim_pace_reset();
                    ui_anim_frame_reset();
                    g_flags81 &= ~2;
                    g_flags7f = (g_flags7f & ~0x20) + 0x20;
                    g_ui_screen = 2;
                }
            }
        }
    }
    g_flags80 = (g_flags80 & ~2) + 2;         /* re-arm watchdogs */
}

/* ======================================================================================= */
/* time base                                                                               */
/* ======================================================================================= */

/* btn_debounce: PB2 button (active low), every slow tick. 3 slow ticks low -> pressed (flags81
 * bit0); a press after a debounced release (flags80 bit6) counts in 0x20000024 and clears
 * flags7f bit1. 3 slow ticks high -> released. Window: once a press is counted, after 1000 slow
 * ticks (~11 s) >= 5 presses set flags80 bit5; counters cleared. */
void button_debounce_tick(void)
{
    if ((SYS_GPIOB_PID & 4) == 0) {
        g_btn_low_cnt = g_btn_low_cnt + 1;
        if (g_btn_low_cnt > 2) {
            g_btn_high_cnt = 0;
            g_flags81 = (g_flags81 & ~1) | 1;
            if ((g_flags81 & 1) && (g_flags80 & 0x40)) {
                g_btn_press_cnt = g_btn_press_cnt + 1;
                g_flags80 &= ~0x40;
                g_flags7f &= ~2;
            }
        }
    } else {
        g_btn_high_cnt = g_btn_high_cnt + 1;
        if (g_btn_high_cnt > 2) {
            g_btn_low_cnt = 0;
            g_flags80 = (g_flags80 & ~0x40) + 0x40;
            g_flags81 &= ~1;
        }
    }
    if (g_btn_press_cnt != 0) {
        g_btn_window = g_btn_window + 1;
        if (g_btn_window > 1000) {
            if (g_btn_press_cnt >= 5)
                g_flags80 = (g_flags80 & ~0x20) + 0x20;
            g_btn_window = 0;
            g_btn_press_cnt = 0;
        }
    }
}

/* tim6_isr: TIM6 update (~0.5 ms). Every ISR: UART frame-gap timer, batt_ring_push. Every 2nd ISR
 * (1 ms tick): tick services. Every 11th tick (slow tick): idle/fire counters, watchdogs, button. */
void LPTIM_TIM6_IRQHandler(void)
{
    if (!TIM_GetIntStatus(TIM6, 1))
        return;
    TIM_ClrIntPendingBit(TIM6, 1);
    uart_frame_gap_tick();
    batt_ring_push();
    {
        uint8_t d = g_tick_div2 + 1;
        g_tick_div2 = d;
        if (d <= 1)
            return;
    }
    g_tick_div2 = 0;
    /* ---- 1 ms tick ---- */
    g_isr_tick_cnt = g_isr_tick_cnt + 1;
    wait_ms_tick();
    ui_ms_counter_tick();
    ui_screen_timer_tick();
    flag7f_bit7_set(1);
    tick_event_set();
    upload_timeout_tick();
    draw_glitch_window_tick();
    draw_debounce_tick();
    ui_ram010_set(1);
    power_tick_set(1);
    heater_stuck_watchdog();
    led_tick_count();
    ui_logo_pace_tick();
    led_fade_tick();
    if (g_busy_timeout < 0xFFFA)
        g_busy_timeout = g_busy_timeout + 1;
    {
        uint8_t d = g_tick_div11 + 1;
        g_tick_div11 = d;
        if (d <= 10)
            return;
    }
    g_tick_div11 = 0;
    /* ---- slow tick (11 ms) ---- */
#if defined(VARIANT_W)
    g_wdt_loop_stall = g_wdt_loop_stall + 1;
#endif
    if (g_idle_ticks < 0xFFFA)
        g_idle_ticks = g_idle_ticks + 1;
    if (g_flags7f & 0x20) {
        if (g_fire_ticks < 0xFFFA)
            g_fire_ticks = g_fire_ticks + 1;
        if (g_fire_ticks > 905) {             /* ~10 s */
            g_fire_x140 = 1000;
            g_total_x158 = g_total_x158 + 1000;
            g_fire_ticks = 0;
            g_idle_ticks = 0;
            if ((SYS_GPIOB_PID & 4) == 0)
                led_breathe_from_on();
            g_ui_screen = 8;
            ui_enter_screen();
        }
    }
    wdt_check_loop_stall();
    draw_event_window_tick();
    g_flags80 = (g_flags80 & ~4) + 4;
    wdt_feed_tick_side();
    button_debounce_tick();
    ui_anim_pace_tick();
}

/* ======================================================================================= */
/* USART2 factory link                                                                     */
/* ======================================================================================= */

/* usart2_isr: RX byte -> g_uart_rx_buf[idx++] (idx wraps after 256 -> 257-byte buffer). First
 * byte of a frame sets flags7f bit0 (frame in progress). Every byte clears the inter-byte gap
 * timer, the upload timeout and the sleep idle counter. */
void USART2_IRQHandler(void)
{
    uint8_t c;
    if (!USART_GetIntStatus(USART2, 0x525))
        return;
    c = (uint8_t)USART_ReceiveData(USART2);
    g_uart_rx_buf[g_uart_rx_idx] = c;
    if (g_uart_rx_idx == 0) {
        g_flags7f = (g_flags7f & ~1) | 1;
        g_uart_gap = 0;
    } else {
        g_uart_gap = 0;
    }
    g_uart_rx_idx = g_uart_rx_idx + 1;
    if (g_uart_rx_idx > 256)
        g_uart_rx_idx = 0;
    g_upload_idle_ms = 0;
    g_idle_ticks = 0;
}

/* uart_frame_timer: every TIM6 ISR. After >6 ISRs (~3.5 ms) of RX silence the frame ends:
 * <=3 bytes -> command frame (type 2), >=133 bytes -> data frame (type 1), else type unchanged;
 * flags7e bit0 = frame ready; RX index reset. */
void uart_frame_gap_tick(void)
{
    if (!(g_flags7f & 1))
        return;
    g_uart_gap = g_uart_gap + 1;
    if (g_uart_gap <= 6)
        return;
    if (g_uart_rx_idx <= 3)
        g_uart_frame_type = 2;
    else if (g_uart_rx_idx >= 0x85)
        g_uart_frame_type = 1;
    g_flags7e = (g_flags7e & ~1) | 1;
    g_flags7f &= ~1;
    g_uart_rx_idx = 0;
    g_uart_gap = 0;
}

/* uart_send3: transmit exactly 3 bytes (polling TXDE, then TXC; TXC cleared after each) */
void uart_send3(const volatile uint8_t *p)
{
    uint8_t i;
    for (i = 0; i < 3; i++) {
        while ((SYS_USART2_STS & 0x80) != 0x80)
            ;
        SYS_USART2_DAT = p[i];
        while ((SYS_USART2_STS & 0x40) != 0x40)
            ;
        USART_ClrFlag(USART2, 0x40);
    }
}

/* uart_cmd_exit_upload: in upload mode, command frame 01 01 EE -> reply "ok\0", leave upload mode */
void uart_cmd_exit_upload(volatile uint8_t *buf)
{
    if (g_uart_frame_type != 2)
        return;
    if (buf[0] == 1 && buf[1] == 1 && buf[2] == 0xEE) {
        g_upload_started = 0;
        g_uart_reply[0] = 'o';
        g_uart_reply[1] = 'k';
        uart_send3(g_uart_reply);
        g_upload_mode = 0;
    }
    g_uart_frame_type = 0;
}

/* uart_cmd_enter_upload: normal mode (main loop), command frame 01 01 AA -> reply "ok\0", enter
 * upload mode (normal UI loop suspended until 01 01 EE or 10 s RX silence) */
void uart_cmd_enter_upload(void)
{
    if (g_uart_frame_type != 2)
        return;
    if (g_uart_rx_buf[0] == 1 && g_uart_rx_buf[1] == 1 && g_uart_rx_buf[2] == 0xAA) {
        g_upload_started = 0;
        g_uart_reply[0] = 'o';
        g_uart_reply[1] = 'k';
        uart_send3(g_uart_reply);
        g_upload_mode = 1;
    }
    g_uart_frame_type = 0;
}

/* uart_data_block: in upload mode, data frame = 128 data bytes, length byte L (offset 128),
 * u32 LE checksum (offset 129..132) = 16-bit sum of the first L bytes. Bad checksum: reply
 * 55 AA 00 (block dropped). Good: first block erases flash sector 0, each block is programmed at
 * page*128 (128 bytes, regardless of L), every 32 blocks the next 4 KB sector is erased.
 * Always replies "ok\0" at the end. */
void uart_upload_block(volatile uint8_t *buf)
{
    uint32_t v;
    uint16_t sum;
    int i, n;
    if (g_uart_frame_type != 1)
        return;
    v = (uint32_t)g_uart_rx_buf[0x84] << 24;
    v += (uint32_t)g_uart_rx_buf[0x83] << 16;
    v += (uint32_t)g_uart_rx_buf[0x82] << 8;
    v += g_uart_rx_buf[0x81];
    g_upload_csum_rx = v;
    g_upload_len = g_uart_rx_buf[0x80];
    n = g_upload_len;
    sum = 0;
    for (i = 0; i < n; i++)
        sum = (uint16_t)(sum + buf[i]);
    g_upload_csum_calc = sum;
    if (g_upload_csum_calc != g_upload_csum_rx) {
        g_uart_reply[0] = 0x55;
        g_uart_reply[1] = 0xAA;
        uart_send3(g_uart_reply);
    } else {
        if (g_upload_started == 0) {
            flash_sector_erase(0);                   /* erase sector 0 */
            g_upload_started = 1;
            g_upload_page = 0;
            g_upload_sector = 0;
        }
        flash_write(buf, g_upload_page << 7, 0x80);
        g_upload_page = g_upload_page + 1;
        if ((FW_U8(0x200000A8) & 0x1F) == 0) {  /* stock reads the low byte only */
            g_upload_sector = g_upload_sector + 1;
            flash_sector_erase(g_upload_sector << 12);
        }
    }
    g_uart_frame_type = 0;
    g_uart_reply[0] = 'o';
    g_uart_reply[1] = 'k';
    uart_send3(g_uart_reply);
}

/* upload_poll: main loop while in upload mode: on frame-ready run the exit command check and
 * the data block handler on the RX buffer */
void upload_poll(void)
{
    if (g_flags7e & 1) {
        g_flags7e &= ~1;
        uart_cmd_exit_upload(g_uart_rx_buf);
        uart_upload_block(g_uart_rx_buf);
    }
}

/* upload_timeout_tick: every tick in upload mode; > 10000 ms without RX -> leave upload mode */
void upload_timeout_tick(void)
{
    if (g_upload_mode != 1)
        return;
    g_upload_idle_ms = g_upload_idle_ms + 1;
    if (g_upload_idle_ms > 10000) {
        g_upload_mode = 0;
        g_upload_started = 0;
        g_uart_frame_type = 0;
    }
}

/* ======================================================================================= */
/* main                                                                                    */
/* ======================================================================================= */

/* main: init, then the super-loop. Sleep when idle > 500 slow ticks (~5.5 s), PB2 button
 * released, no output active and g_ui_screen == 0. */
int main(void)
{
    board_gpio_init();
    tick_timer_init();
    pwm_init();
    GPIO_ResetBits(GPIOB, GPIO_PIN_4);
    GPIO_SetBits(GPIOA, GPIO_PIN_4);          /* display power on */
    adc_start();
    wait_ms(500);
    flash_spi_init();
    lcd_spi_init();
    lcd_power_on_blocking();
    usart2_init();
    batt_init_cold();
    flash_load_usage();
    g_flags82 &= ~1;
    ui_draw_home();
    g_idle_ticks = 0;
    backlight_wake();
    g_flags80 = (g_flags80 & ~2) + 2;         /* arm watchdogs */
    for (;;) {
        if (g_idle_ticks > 500 && (SYS_GPIOB_PID & 4) != 0 && heater_is_busy() == 0 && g_ui_screen == 0) {
            g_idle_ticks = 0;
            if ((SYS_GPIOB_PID & 4) != 0)
                sys_sleep();
        }
        if (g_upload_mode == 0) {
            uart_cmd_enter_upload();
            power_poll();
            ui_dispatch();
            ui_ram010_poll();
            wdt_feed_loop_side();
            wdt_check_tick_stall();
            if (g_ui_state == 2) {
                if (g_ui_screen == 0)
                    backlight_idle_dim();
            } else if ((SYS_GPIOB_PID & 4) == 0) {
                g_idle_ticks = 299;           /* button held: stay awake */
            }
            ui_check_version_request();
        } else {
            upload_poll();
        }
    }
}
