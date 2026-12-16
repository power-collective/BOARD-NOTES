/* REPLACES: led_pwm_init backlight_pwm_init heater_pwm_init tick_timer_base_init tick_timer_clock_init tick_timer_init tick_timer_nvic_init pwm_init pwm_clocks_enable pwm_pins_init backlight_idle_dim backlight_off backlight_wake heater_off heater_set_duty heater_off_quiet led_set_pwm heater_measure_coil_ohms heater_duty_start heater_duty_calc heater_duty_update heater_duty_update_vbat adc_batt_raw adc_coil_raw heater_stuck_watchdog fire_start fire_draw_poll draw_debounce_tick draw_idle_sample ui_state_firing ui_state_prefire ui_fire_anim_step ui_puff_anim_step led_fade_up_step led_fade_down_step led_fade_tick led_solid_on led_breathe_from_on led_wake led_breathe_start led_tick_count batt_ring_push usart2_clock_enable */
/*
 * fire.c -- PWM outputs, 1 kHz tick timer, draw detection, firing, heater regulation, coil check,
 * PA5 LED / PA6 backlight fades.
 *
 * Hardware (SYSCLK 48 MHz; PCLK2 = 48 MHz, PCLK1 = 12 MHz after tick_tim6_clock_init -> APB1 timer
 * clock 24 MHz):
 *   PA5  TIM1_CH3 (AF3)  PWM2, high polarity, PSC 8, ARR 4000 -> 1333 Hz. "LED": CCR 0 = pin high
 *                        all the time = off, CCR 4001 = pin low all the time = full on (active low).
 *   PA6  TIM3_CH1 (AF2)  same setup on the 24 MHz APB1 clock -> 666 Hz. Backlight, active low:
 *                        on-fraction = CCR / 4001.
 *   PB8  TIM8_CH1 (AF5)  PWM2, low polarity, PSC 8, ARR 10660 -> 500.3 Hz. Heater gate, active
 *                        HIGH: high-fraction = CCR / 10661 (0 = off, 10661 = 100 %).
 *   TIM6                 PSC 0, ARR 12100 on 24 MHz -> update IRQ every 504 us (1983 Hz), priority 2.
 *                        LPTIM_TIM6_IRQHandler runs a "fast tick" every 2nd IRQ (1.008 ms) and a
 *                        "slow tick" every 11th fast tick (11.09 ms).
 *   PA0  draw sensor input, high = drawing.     PB2 input, high = USB/charger present.
 *   ADC (g_adc_batt_raw/036/038 = injected ch1 PA1 battery/2, ch8 PB0 coil node/2, ch13 Vrefint).
 *     g_adc_lsb_10uv = 121000 / vrefint_raw = ADC LSB in units of 10 uV, so raw * 2 * g_adc_lsb_10uv / 100000 = volts.
 *
 * Draw -> fire -> stop:
 *   fast tick: draw_debounce_tick counts PA0-high ticks (g_draw_ticks) / PA0-low ticks (g_release_ticks).
 *   main loop (once per fast tick): fire_draw_poll: >= 2 ticks high -> fire_start once per draw:
 *     coil check (heater 100 % for 500 + 3x110 loop-delays, ADC trimmed means), short if R <= 0.6 ohm,
 *     open if R >= 3.0 ohm (or unmeasurable -> 9.9), else duty = 10661 * min(1, 1.011 * (3.4/Vbat)^2)
 *     i.e. constant power equal to 3.42 V DC; heater on; UI state 3 (firing screen).
 *   firing screen (UI state 3, every UI tick): re-regulates while the coil node reads > 2.0 V;
 *     on release (PA0 low >= 2 ticks) heater off, puff time (slow ticks * 1.1 = 1/100 s) added to
 *     the usage total g_usage_cs.  Slow-tick ISR cuts off at 905 slow ticks = 10.04 s.
 *   draw held > 20000 fast ticks (20.2 s; g1: 15000 = 15.1 s) -> lockout flag until release.
 */
#include "n32g031.h"
#include "fw_ram.h"
#include "fire.h"

/* ---- other modules ------------------------------------------------------------------------- */
extern void chg_enable(void);                      /* heater-off hook: charger pin (PC14) re-enable */
extern void delay_loop(uint16_t n);                /* busy-wait delay loop (n * ~20 nops) */
extern uint16_t filter_trimmed_mean_u16(uint16_t *a, int n);    /* sort a[n], mean of a[1..n-2] (drop min/max) */
extern void chg_disable(void);                      /* fire-start hook: charger pin release */
extern void meas_sample4(void);                      /* fire-start battery check (g_batt_rest_10uv) */
extern void ui_anim_pace_reset(void);                      /* g_vape_pace = 0 */
extern void ui_anim_frame_reset(void);                      /* g_vape_frame = 0 */
extern void chg_measure_soon(void);                      /* puff end: screen timeout reload (PB2 low) */
extern void lcd_power_on_step(void);                      /* UI state 2 screen step (sets g_lcd_power_state) */
extern void lcd_draw_xflash(int x, int y, int w, int h, uint32_t flash_addr); /* LCD blit from SPI flash */
extern void fw_NVIC_SystemReset(void) __asm__("NVIC_SystemReset");      /* stock (non-inline) copy */

void led_set_pwm(uint16_t ccr);
void heater_set_duty(uint32_t duty);
void heater_off_quiet(void);
void pwm_clocks_enable(void);
void pwm_pins_init(void);
void backlight_pwm_init(void);
void led_pwm_init(void);
void heater_pwm_init(void);
void tick_timer_base_init(void);
void tick_timer_clock_init(void);
void tick_timer_nvic_init(void);
void backlight_wake(void);
void heater_off(void);
void heater_duty_start(void);
void heater_duty_update(void);
void heater_duty_update_vbat(void);
void fire_start(void);
void ui_fire_anim_step(void);
void led_solid_on(void);
void led_breathe_from_on(void);
void led_wake(void);
void led_fade_up_step(int n, void (*cb)(uint16_t));
void led_fade_down_step(int n, void (*cb)(uint16_t));
uint16_t adc_batt_raw(void);
uint16_t adc_coil_raw(void);

#if defined(VARIANT_G1)
#define DRAW_LOCK_TICKS   15000    /* fast ticks (15.1 s) */
#define ANIM_DIV          8        /* firing animation: new frame after > 8 slow ticks */
#else
#define DRAW_LOCK_TICKS   20000    /* fast ticks (20.2 s) */
#define ANIM_DIV          4        /* new frame after > 4 slow ticks (5 x 11.09 ms = 55 ms) */
#endif

/*
 * Floating-point compares go through the stock MicroLIB flag-setting helpers (__aeabi_cdcmple,
 * __aeabi_cdrcmple, __aeabi_cfrcmple) exactly as the original does: gcc's own comparisons would pull
 * libgcc's _arm_cmpdf2.o / _arm_cmpsf2.o, which redefine those symbols and break the link.
 * FW_DCMP(name, helper, cc) defines int name(a, b) = "condition cc holds after helper(a, b)".
 */
#define FW_DCMP(name, helper, cc)                                                              \
    static inline __attribute__((always_inline)) int name(double a, double b)                  \
    {                                                                                          \
        register double ra __asm__("r0") = a;                                                  \
        register double rb __asm__("r2") = b;                                                  \
        int res;                                                                               \
        __asm__ volatile("bl " helper "\n\tb" cc " 1f\n\tmovs %0, #0\n\tb 2f\n1:\n\tmovs %0, #1\n2:" \
                         : "=&l"(res), "+r"(ra), "+r"(rb) : : "r12", "lr", "cc");             \
        return res;                                                                            \
    }
#define FW_FCMP(name, helper, cc)                                                              \
    static inline __attribute__((always_inline)) int name(float a, float b)                    \
    {                                                                                          \
        register float ra __asm__("r0") = a;                                                   \
        register float rb __asm__("r1") = b;                                                   \
        int res;                                                                               \
        __asm__ volatile("bl " helper "\n\tb" cc " 1f\n\tmovs %0, #0\n\tb 2f\n1:\n\tmovs %0, #1\n2:" \
                         : "=&l"(res), "+r"(ra), "+r"(rb) : : "r2", "r3", "r12", "lr", "cc"); \
        return res;                                                                            \
    }
FW_DCMP(d_gt, "__aeabi_cdcmple", "hi")    /* a > b   (or unordered) */
FW_DCMP(d_lt_r, "__aeabi_cdrcmple", "hi") /* b > a, i.e. a < b (or unordered) */
FW_DCMP(d_le_r, "__aeabi_cdrcmple", "hs") /* b >= a, i.e. a <= b (or unordered) */
FW_FCMP(f_le_r, "__aeabi_cfrcmple", "hs") /* b >= a, i.e. a <= b (or unordered) */

#define GPIO_PA0          (GPIOA->PID & 1u)
#define GPIO_PB2          (GPIOB->PID & 4u)

/* =============================== timer / pin initialisation =================================== */
/*
 * The three PWM init functions build their TIM_TimeBaseInitType / OCInitType in a stack frame laid
 * out exactly like the stock ARMCC one (push {lr}; sub sp,#0x24; OC struct at sp+4, time base at
 * sp+0x14). Stock never sets the CapCh1/2/3FromCompEn, CapEtrClrFromCompEn, CapEtrSelFromTscEn bools
 * (time-base bytes 9..13), so TIM_InitTimeBase takes them (CTRL1 bits 11..15) from stale stack bytes.
 * The frame keeps the stock layout (word stores only, so gcc emits the same push {lr}; sub sp,#0x24),
 * and the stale bytes are pinned to the values a real boot gives (PWM_TB_STALE7/8 below).
 * Those bits only route capture inputs / OCREF clear, which these PWM outputs do not use.
 */
#if defined(VARIANT_W)
#define PWM_TB_STALE7 0x08005000u   /* stock time-base bytes 8..11 (byte 8 = RepetCnt = 0) */
#define PWM_TB_STALE8 0x080082B4u   /* stock time-base bytes 12..15 */
#elif defined(VARIANT_G1)
#define PWM_TB_STALE7 0x08004F00u
#define PWM_TB_STALE8 0x08007F74u
#else
#define PWM_TB_STALE7 0x08004F00u
#define PWM_TB_STALE8 0x08007F50u
#endif
#define PWM_FRAME_WORDS 11    /* gcc: push {lr}; sub sp,#0x2c; array at sp (fr[10] = time-base bytes 12..15), so &fr[2] = ARMCC sp+0 = entry SP - 0x28 */
static inline __attribute__((always_inline)) void pwm_init_common(TIM_Module *tim, uint32_t *fr,
                                                                  uint16_t period, uint16_t polarity, int ch3)
{
    g_pwm_period = period;
    fr[5] = PWM_PRESCALER;                         /* Prescaler = 8, CntMode = up */
    fr[6] = g_pwm_period;                               /* Period, ClkDiv = 0 */
    /* RepetCnt = 0; the Cap* bytes (9..13) are never written by stock. On a real boot they are always
     * the same two stale words (code addresses left by earlier calls), measured with
     * tools/boottrace.py. gcc callers leave other words there, so the stock values are pinned. */
    fr[7] = PWM_TB_STALE7;
    fr[8] = PWM_TB_STALE8;
    TIM_InitTimeBase(tim, (TIM_TimeBaseInitType *)&fr[5]);
    TIM_InitOcStruct((OCInitType *)&fr[1]);
    fr[1] = TIM_OCMODE_PWM2 | (1u << 16);          /* OcMode = PWM2, OutputState = enable */
    fr[2] &= 0xFFFFu;                              /* Pulse = 0 (OutputNState kept) */
    fr[3] = (fr[3] & 0xFFFF0000u) | polarity;      /* OcPolarity (OcNPolarity kept) */
    if (ch3)
        TIM_InitOc3(tim, (OCInitType *)&fr[1]);
    else
        TIM_InitOc1(tim, (OCInitType *)&fr[1]);
    TIM_Enable(tim, ENABLE);
    TIM_EnableCtrlPwmOutputs(tim, ENABLE);
}

/* led_pwm_init: TIM1 CH3 (PA5) PWM2/high, 48 MHz/9/4001 = 1333 Hz, CCR3 = 0 (LED off). */
void led_pwm_init(void)
{
    uint32_t fr[PWM_FRAME_WORDS];
    pwm_init_common(TIM1, &fr[2], PWM_LIGHT_PERIOD, TIM_OC_POLARITY_HIGH, 1);
    TIM_SetCmp3(TIM1, 0);
}

/* backlight_pwm_init: TIM3 CH1 (PA6) PWM2/high, 24 MHz/9/4001 = 666 Hz, CCR1 = 0 (backlight off). */
void backlight_pwm_init(void)
{
    uint32_t fr[PWM_FRAME_WORDS];
    pwm_init_common(TIM3, &fr[2], PWM_LIGHT_PERIOD, TIM_OC_POLARITY_HIGH, 0);
    TIM_SetCmp1(TIM3, 0);
}

/* heater_pwm_init: TIM8 CH1 (PB8) PWM2/low polarity, 48 MHz/9/10661 = 500.3 Hz. CCR1 stays at its
 * reset value 0 = PB8 low = heater off. g_pwm_period ends up holding 10660. */
void heater_pwm_init(void)
{
    uint32_t fr[PWM_FRAME_WORDS];
    pwm_init_common(TIM8, &fr[2], PWM_HEATER_PERIOD, TIM_OC_POLARITY_LOW, 0);
}

/* tick_tim6_timebase_init: TIM6 PSC 0, ARR 12100 (24 MHz -> 1983 Hz), update IRQ on, start. */
void tick_timer_base_init(void)
{
    TIM_TimeBaseInitType tb;          /* Cap* fields unused for TIM6 */
    tb.Period = TICK_TIM6_PERIOD;
    tb.Prescaler = 0;
    tb.ClkDiv = 0;
    tb.CntMode = 0;
    TIM_InitTimeBase(TIM6, &tb);
    TIM_ConfigPrescaler(TIM6, 0, TIM_PSC_RELOAD_MODE_IMMEDIATE);
    TIM_ConfigInt(TIM6, TIM_INT_UPDATE, ENABLE);
    TIM_Enable(TIM6, ENABLE);
}

/* tick_tim6_clock_init: PCLK1 = HCLK/4 (12 MHz, APB1 timers 24 MHz), TIM6 + GPIOA clocks on. */
void tick_timer_clock_init(void)
{
    RCC_ConfigPclk1(RCC_HCLK_DIV4);
    RCC_EnableAPB1PeriphClk(RCC_APB1_PERIPH_TIM6, ENABLE);
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOA, ENABLE);
}

/* tick_init: TIM6 tick timer + its interrupt. */
void tick_timer_init(void)
{
    tick_timer_clock_init();
    tick_timer_base_init();
    tick_timer_nvic_init();
}

/* tick_tim6_nvic_init: enable IRQ 20 (LPTIM_TIM6) at priority 2. */
void tick_timer_nvic_init(void)
{
    fire_nvic_init_t n;
    n.irq = LPTIM_TIM6_IRQn;
    n.prio = 2;
    n.cmd = 1;
    NVIC_Init((NVIC_InitType *)&n);
}

/* pwm_init: clocks, TIM3 (backlight), TIM1 (LED), TIM8 (heater), then the three AF pins. */
void pwm_init(void)
{
    pwm_clocks_enable();
    backlight_pwm_init();
    led_pwm_init();
    heater_pwm_init();
    pwm_pins_init();
}

/* pwm_clocks_enable: TIM1, TIM8 (APB2) and TIM3 (APB1) clocks. */
void pwm_clocks_enable(void)
{
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_TIM1, ENABLE);
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_TIM8, ENABLE);
    RCC_EnableAPB1PeriphClk(RCC_APB1_PERIPH_TIM3, ENABLE);
}

/* pwm_pins_init: PA5 = TIM1_CH3 (AF3), PB8 = TIM8_CH1 (AF5), PA6 = TIM3_CH1 (AF2); AF push-pull,
 * low drive strength (GPIO_DC_LOW), pull/speed left at GPIO_InitStruct defaults. */
void pwm_pins_init(void)
{
    GPIO_InitType g;
    GPIO_InitStruct(&g);
    g.Pin = GPIO_PIN_5;
    g.GPIO_Mode = GPIO_MODE_AF_PP;
    g.GPIO_Current = GPIO_DC_LOW;
    g.GPIO_Alternate = 3;
    GPIO_InitPeripheral(GPIOA, &g);
    g.Pin = GPIO_PIN_8;
    g.GPIO_Mode = GPIO_MODE_AF_PP;
    g.GPIO_Current = GPIO_DC_LOW;
    g.GPIO_Alternate = 5;
    GPIO_InitPeripheral(GPIOB, &g);
    g.Pin = GPIO_PIN_6;
    g.GPIO_Mode = GPIO_MODE_AF_PP;
    g.GPIO_Current = GPIO_DC_LOW;
    g.GPIO_Alternate = 2;
    GPIO_InitPeripheral(GPIOA, &g);
}

/* usart2_clock_enable: APB1 USART2 clock on. */
void usart2_clock_enable(void)
{
    RCC_EnableAPB1PeriphClk(RCC_APB1_PERIPH_USART2, ENABLE);
}

/* ================================== backlight / LED ========================================== */

/*
 * backlight_idle_dim (main loop): g_idle_ticks counts slow ticks (11.09 ms) since the last draw.
 * After 300 ticks (3.3 s) brightness falls 1 % per 2 ticks: level = 100 - (idle-299)/2, 0 at
 * idle = 499 (5.5 s). Only ever lowers g_backlight_level_min (current level); applies duty 4000 - 40*(100-level)
 * to both PA6 backlight (TIM3 CCR1) and PA5 LED (TIM1 CCR3).
 */
void backlight_idle_dim(void)
{
    uint8_t x;
    uint16_t duty;
    if (g_idle_ticks <= 299)
        return;
    x = (uint8_t)(((int)g_idle_ticks - 299) / 2);
    if (x > 100)
        x = 100;
    duty = (uint16_t)(4000 - 40 * x);
    g_backlight_level = (uint8_t)(100 - x);
    if (g_backlight_level_min <= g_backlight_level)
        return;
    g_backlight_level_min = g_backlight_level;
    g_backlight_ccr = duty;
    g_led_ccr_shadow = duty;
    TIM_SetCmp1(TIM3, g_backlight_ccr);
    led_set_pwm(g_led_ccr_shadow);
}

/* backlight_off: level 0, TIM3 CCR1 = 0 (PA6 high = backlight off). */
void backlight_off(void)
{
    g_backlight_level = 0;
    g_backlight_ccr = 0;
    TIM_SetCmp1(TIM3, g_backlight_ccr);
}

/* backlight_wake: if dimmed (< 100 %) and not suppressed (0x81 bit6): LED wake, level 100 %,
 * TIM3 CCR1 = 4001 (PA6 low all the time = full brightness). */
void backlight_wake(void)
{
    if (g_backlight_level >= 100)
        return;
    if (g_flags81 & F81_NO_BL_WAKE)
        return;
    led_wake();
    g_backlight_level = 100;
    g_backlight_level_min = g_backlight_level;
    g_backlight_ccr = PWM_LIGHT_FULL;
    TIM_SetCmp1(TIM3, g_backlight_ccr);
}

/* led_set_pwm: TIM1 CCR3 (PA5). 0 = off, 4001 = full on. Also the fade callback. */
void led_set_pwm(uint16_t ccr)
{
    TIM_SetCmp3(TIM1, ccr);
}

/* led_fade_up_step(n, cb): every n-th LED tick (g_led_ticks % n == 0) level g_led_level += 1 (max 200),
 * cb(g_led_level * 20). */
void led_fade_up_step(int n, void (*cb)(uint16_t))
{
    if ((int)g_led_ticks % n != 0)
        return;
    if (g_led_level < 200)
        g_led_level = g_led_level + 1;
    g_led_ccr = (uint16_t)(g_led_level * 20);
    cb(g_led_ccr);
}

/* led_fade_down_step(n, cb): every n-th LED tick level -= 1 (min 0), cb(level * 20). */
void led_fade_down_step(int n, void (*cb)(uint16_t))
{
    if ((int)g_led_ticks % n != 0)
        return;
    if (g_led_level > 0)
        g_led_level = g_led_level - 1;
    g_led_ccr = (uint16_t)(g_led_level * 20);
    cb(g_led_ccr);
}

/*
 * led_fade_tick (fast tick, 1.008 ms): PA5 LED state machine in g_led_state.
 *   1 -> full on (CCR 4001), state 2.   2: stays on until idle dimming drives g_led_ccr_shadow to 0 -> 0.
 *   3 -> breathe: 4 = ramp up 0..4000 in 200 steps every 10 ticks (2.0 s),
 *        5 = ramp down every 3 ticks (0.6 s), back to 4.   6 -> off, state 0.
 */
void led_fade_tick(void)
{
    switch (g_led_state) {
    case LED_OFF:
        break;
    case LED_ON_REQ:
        led_set_pwm(PWM_LIGHT_FULL);
        g_led_ccr_shadow = PWM_LIGHT_FULL;
        g_led_state = LED_ON;
        break;
    case LED_ON:
        if (g_led_ccr_shadow < 1)
            g_led_state = LED_OFF;
        break;
    case LED_BREATHE_REQ:
        g_led_state = LED_BREATHE_UP;
        g_led_ticks = 0;
        g_led_level = 0;
        break;
    case LED_BREATHE_UP:
        led_fade_up_step(10, led_set_pwm);
        if (g_led_level >= 200) {
            g_led_state = LED_BREATHE_DOWN;
            g_led_ticks = 0;
        }
        break;
    case LED_BREATHE_DOWN:
        led_fade_down_step(3, led_set_pwm);
        if (g_led_level <= 0) {
            g_led_state = LED_BREATHE_UP;
            g_led_ticks = 0;
        }
        break;
    case LED_OFF_REQ:
        led_set_pwm(0);
        g_led_state = LED_OFF;
        break;
    default:
        break;
    }
}

/* led_solid_on: if breathing, switch to full on (state 2). */
void led_solid_on(void)
{
    if (g_led_state == LED_BREATHE_UP || g_led_state == LED_BREATHE_DOWN) {
        led_set_pwm(PWM_LIGHT_FULL);
        g_led_ccr_shadow = PWM_LIGHT_FULL;
        g_led_state = LED_ON;
    }
}

/* led_breathe_from_on: state 2 (on) -> 3 (start breathing). */
void led_breathe_from_on(void)
{
    if (g_led_state == LED_ON)
        g_led_state = LED_BREATHE_REQ;
}

/* led_wake: state 0 -> 1 (turn on). (The state-1 branch re-stores 1: no effect.) */
void led_wake(void)
{
    if (g_led_state == LED_OFF)
        g_led_state = LED_ON_REQ;
    else if (g_led_state == LED_ON_REQ) {
        if (g_led_ccr_shadow < PWM_LIGHT_FULL)
            g_led_state = LED_ON_REQ;
    }
}

/* led_breathe_start: state 0 or 2 -> 3 (start breathing). */
void led_breathe_start(void)
{
    if (g_led_state == LED_OFF || g_led_state == LED_ON)
        g_led_state = LED_BREATHE_REQ;
}

/* led_tick_count (fast tick): LED fade tick counter g_led_ticks, saturates at 60000. */
void led_tick_count(void)
{
    if (g_led_ticks < 60000)
        g_led_ticks = g_led_ticks + 1;
}

/* ===================================== heater ================================================ */

/* heater_off: TIM8 CCR1 = 0 (PB8 low), charger hook, clear displayed puff time g_puff_time_shown. */
void heater_off(void)
{
    TIM_SetCmp1(TIM8, 0);
    chg_enable();
    g_puff_time_shown = 0;
}

/* heater_set_duty: TIM8 CCR1 = duty (of 10661); duty 0 also runs the heater-off hook. */
void heater_set_duty(uint32_t duty)
{
    TIM_SetCmp1(TIM8, (uint16_t)duty);
    if (duty == 0)
        chg_enable();
    g_puff_time_shown = 0;
}

/* heater_off_quiet: TIM8 CCR1 = 0 without the charger hook (end of the coil measurement). */
void heater_off_quiet(void)
{
    TIM_SetCmp1(TIM8, 0);
    g_puff_time_shown = 0;
}

/* adc_batt_raw: last battery ADC sample (PA1 = Vbat/2). */
__attribute__((noinline)) uint16_t adc_batt_raw(void)
{
    return g_adc_batt_raw;
}

/* adc_coil_raw: last coil-node ADC sample (PB0, /2 divider). */
__attribute__((noinline)) uint16_t adc_coil_raw(void)
{
    return g_adc_coil_raw;
}

/*
 * heater_measure_coil_ohms: heater 100 % on, wait ~500 loop units, take 4 samples (110 apart) of
 * battery (A), coil node (B) and LSB (C); trimmed means; heater off.
 *   Va = A*2*C/1e5 V, Vb = B*2*C/1e5 V;  R = Vb / ((Va - Vb) / 0.028)   (28 mOhm shunt / source R)
 * Returns 9.9 if Va <= Vb (no current: open coil). Float/double exactly as stock.
 */
float heater_measure_coil_ohms(void)
{
    uint16_t a[4], b[4], c[4];
    uint32_t ma, mb, mc, va, vb;
    float fa, fb, d, s;
    int i;

    heater_set_duty(PWM_HEATER_FULL);
    delay_loop(500);
    for (i = 0; i < 4; i++) {
        a[i] = g_adc_batt_raw;
        b[i] = g_adc_coil_raw;
        c[i] = fire_vref_lsb16;
        if (i < 3)
            delay_loop(110);
    }
    ma = filter_trimmed_mean_u16(a, 4);
    mb = filter_trimmed_mean_u16(b, 4);
    mc = filter_trimmed_mean_u16(c, 4);
    delay_loop(200);
    heater_off_quiet();
    va = ma * 2 * mc;
    vb = mb * 2 * mc;
    fa = (float)((double)va / 100000.0);
    fb = (float)((double)vb / 100000.0);
    if (f_le_r(fa, fb))                 /* Vb >= Va: no measurable current */
        return 9.9f;
    d = fa - fb;
    s = (float)((double)d / 0.028);
    return fb / s;
}

/* duty = 10661 * k, k = 1 if Vbat < 3.4 V else 1.011 * 3.4^2 / Vbat^2 (constant 3.42 V-equivalent
 * power), Vbat = raw * 0.001465 V. Shared tail of the four regulation functions. */
static inline __attribute__((always_inline)) uint32_t heater_duty_from_vbat(float vbat, float target)
{
    float k;
    if (f_le_r(target, vbat)) {         /* Vbat >= 3.4 V */
        float v2 = vbat * vbat;
        float t2 = target * target;
        k = (float)((double)(t2 / v2) * 1.011);
    } else {
        k = 1.0f;
    }
    return (uint32_t)(10661.0f * k);
}

static inline __attribute__((always_inline)) float vbat_from_raw(uint32_t raw)
{
    return (float)((double)raw * 0.001465);
}

/* heater_duty_start (fire start): Vbat -> g_vbat_volts, g_vbat_above_4v = (Vbat > 4.0 V), duty -> g_heater_duty_start and
 * g_heater_duty (clamped to 10661). */
void heater_duty_start(void)
{
    uint32_t raw = adc_batt_raw();
    float vbat = vbat_from_raw(raw);
    float target;
    fire_vbat_f = vbat;
    if (d_le_r((double)vbat, 4.0))      /* Vbat <= 4.0 V */
        g_vbat_above_4v = 0;
    else
        g_vbat_above_4v = 1;
    if (g_vbat_above_4v == 1)
        target = 3.4f;
    else
        target = 3.4f;
    g_heater_duty_start = (uint16_t)heater_duty_from_vbat(vbat, target);
    if (g_heater_duty_start > PWM_HEATER_FULL)
        g_heater_duty_start = PWM_HEATER_FULL;
    g_heater_duty = g_heater_duty_start;
}

/* heater_duty_calc: as heater_duty_start without storing Vbat (used by sys_sleep). */
void heater_duty_calc(void)
{
    uint32_t raw = adc_batt_raw();
    float vbat = vbat_from_raw(raw);
    float target;
    if (d_le_r((double)vbat, 4.0))      /* Vbat <= 4.0 V */
        g_vbat_above_4v = 0;
    else
        g_vbat_above_4v = 1;
    if (g_vbat_above_4v == 1)
        target = 3.4f;
    else
        target = 3.4f;
    g_heater_duty_start = (uint16_t)heater_duty_from_vbat(vbat, target);
    if (g_heater_duty_start > PWM_HEATER_FULL)
        g_heater_duty_start = PWM_HEATER_FULL;
    g_heater_duty = g_heater_duty_start;
}

/* heater_duty_update: recompute duty from the present Vbat -> g_heater_duty and the TIM8 compare. */
void heater_duty_update(void)
{
    uint32_t raw = adc_batt_raw();
    float vbat = vbat_from_raw(raw);
    float target;
    if (g_vbat_above_4v == 1)
        target = 3.4f;
    else
        target = 3.4f;
    g_heater_duty = (uint16_t)heater_duty_from_vbat(vbat, target);
    if (g_heater_duty > PWM_HEATER_FULL)
        g_heater_duty = PWM_HEATER_FULL;
    heater_set_duty(g_heater_duty);
}

/* heater_duty_update_vbat: as heater_duty_update, also storing Vbat in g_vbat_volts. */
void heater_duty_update_vbat(void)
{
    uint32_t raw = adc_batt_raw();
    float vbat = vbat_from_raw(raw);
    float target;
    fire_vbat_f = vbat;
    if (g_vbat_above_4v == 1)
        target = 3.4f;
    else
        target = 3.4f;
    g_heater_duty = (uint16_t)heater_duty_from_vbat(vbat, target);
    if (g_heater_duty > PWM_HEATER_FULL)
        g_heater_duty = PWM_HEATER_FULL;
    heater_set_duty(g_heater_duty);
}

/*
 * heater_stuck_watchdog (fast tick): while no draw is being handled, every tick with the coil
 * node ADC > 1000 counts in g_heater_stuck_cnt (never decays; reset only at fire start); more than 30 such
 * ticks -> NVIC_SystemReset (puts PB8 back to a reset-state input = heater off).
 */
void heater_stuck_watchdog(void)
{
    if (g_flags7f & F7F_DRAW)
        return;
    if (g_adc_coil_raw <= 1000)
        return;
    g_heater_stuck_cnt = g_heater_stuck_cnt + 1;
    if (g_heater_stuck_cnt <= 30)
        return;
    g_heater_stuck_cnt = 0;
    fw_NVIC_SystemReset();
}

/*
 * fire_start: called once per draw. Refused (only backlight wake) while the battery is empty (0x7F bit3, level g_batt_level == 0).
 * Coil check -> short (R <= 0.6) / open (R >= 3.0): heater off + backlight wake, no firing.
 * Otherwise LED solid (no USB), duty from Vbat, heater on, puff timers cleared, firing flag set.
 */
void fire_start(void)
{
    if (g_flags7f & F7F_BATT_EMPTY) {
        backlight_wake();
        return;
    }
    if (g_flags7f & F7F_DRAW)
        return;
    g_flags7f |= F7F_DRAW;
    g_heater_stuck_cnt = 0;
    chg_disable();
    meas_sample4();
    fire_coil_ohms = heater_measure_coil_ohms();
    if (!d_gt((double)fire_coil_ohms, 0.6)) {      /* short: R <= 0.6 ohm */
        heater_off();
        backlight_wake();
        return;
    }
    if (!d_lt_r((double)fire_coil_ohms, 3.0)) {    /* open: R >= 3.0 ohm */
        heater_off();
        backlight_wake();
        return;
    }
    if (!GPIO_PB2)
        led_solid_on();
    heater_duty_start();
    heater_set_duty(g_heater_duty_start);
    g_puff_time_shown = 0;
    g_puff_ticks = 0;
    ui_anim_pace_reset();
    ui_anim_frame_reset();
    g_flags81 &= (uint8_t)~F81_CLR_ON_FIRE1;
    g_flags7f |= F7F_FIRING;
    g_flags81 &= (uint8_t)~F81_CLR_ON_FIRE3;
}

/*
 * fire_draw_poll (main loop, once per fast tick):
 *   PA0 high: release counter cleared; held > 20000 ticks (g1 15000) -> lockout flag; held >= 2
 *     ticks -> idle timer cleared and, once per draw (0x80 bit4), puff count g_puff_count++ and
 *     fire_start; if firing: UI state 1->2, 4->3, 2 stays, anything else -> 3 + backlight wake.
 *   PA0 low >= 2 ticks: counters and draw flags cleared; if firing, heater off.
 */
void fire_draw_poll(void)
{
    int drawing = 0;
    if (GPIO_PA0)
        drawing = 1;
    if (drawing) {
        g_release_ticks = 0;
        if (g_draw_ticks > DRAW_LOCK_TICKS) {
            g_flags7f |= F7F_DRAW_LOCK;
            return;
        }
        if (g_draw_ticks <= 1)
            return;
        g_idle_ticks = 0;
        if (g_flags7f & F7F_DRAW_LOCK)
            return;
        if (g_flags80 & F80_DRAW_SEEN)
            return;
        g_flags80 |= F80_DRAW_SEEN;
        g_puff_count = g_puff_count + 1;
        fire_start();
        if (!(g_flags7f & F7F_FIRING))
            return;
        if (g_ui_screen == 1) {
            g_ui_screen = 2;
            return;
        }
        if (g_ui_screen == 2)
            return;
        if (g_ui_screen == 4) {
            g_ui_screen = 3;
            return;
        }
        g_ui_screen = 3;
        backlight_wake();
    } else {
        if (g_release_ticks <= 1)
            return;
        g_release_ticks = 0;
        g_draw_ticks = 0;
        g_flags7f &= (uint8_t)~F7F_DRAW;
        g_flags81 &= (uint8_t)~F81_PREFIRE;
        g_flags80 &= (uint8_t)~F80_DRAW_SEEN;
        if (g_flags7f & F7F_FIRING) {
            g_flags7f &= (uint8_t)~F7F_FIRING;
            heater_off();
        }
    }
}

/* draw_debounce_tick (fast tick): PA0 low -> g_release_ticks++ (released ticks), high -> g_draw_ticks++ (held
 * ticks); both saturate at 0xFFFA. */
void draw_debounce_tick(void)
{
    if (!GPIO_PA0) {
        if (g_release_ticks < 0xFFFA)
            g_release_ticks = g_release_ticks + 1;
    } else {
        if (g_draw_ticks < 0xFFFA)
            g_draw_ticks = g_draw_ticks + 1;
    }
}

/* draw_idle_sample: PA0 low, and still low after a short delay -> g_idle_samples++. */
void draw_idle_sample(void)
{
    if (GPIO_PA0)
        return;
    delay_loop(1);
    if (GPIO_PA0)
        return;
    g_idle_samples = g_idle_samples + 1;
}

/* batt_ring_push (every TIM6 IRQ): when no draw is handled, store the battery ADC sample in the
 * 8-entry ring at 0x20000172 (index g_batt_ring_idx; on wrap stores at [0] and continues at 1). */
void batt_ring_push(void)
{
    if (g_flags7f & F7F_DRAW)
        return;
    if (g_batt_ring_idx > 7) {
        g_batt_ring_idx = 0;
        fire_batt_ring[g_batt_ring_idx] = g_adc_batt_raw;
        g_batt_ring_idx = g_batt_ring_idx + 1;
    } else {
        fire_batt_ring[g_batt_ring_idx] = g_adc_batt_raw;
        g_batt_ring_idx = g_batt_ring_idx + 1;
    }
}

/* ===================================== UI states ============================================= */

/* ui_fire_anim_step: after > 4 slow-tick counts (g1: > 8) show the next 80x160 frame of the
 * firing animation: 16 frames at SPI-flash 0x033D00 + n * 0x6400 (frame 0 shown twice per loop).
 * Note: gcc's frame here is 16 bytes (ARMCC: 8), so the blit's on-stack DMA buffer sits 8 bytes
 * lower -- the only difference to stock (KNOWN in tools/args_fire.py, checked by fire_cov.py). */
void ui_fire_anim_step(void)
{
    if (g_vape_pace <= ANIM_DIV)
        return;
    g_vape_pace = 0;
    if (g_vape_frame > 15) {
        g_vape_frame = 0;
        lcd_draw_xflash(0, 0, 80, 160, g_vape_frame * 0x6400u + 0x33D00u);
    } else {
        lcd_draw_xflash(0, 0, 80, 160, g_vape_frame * 0x6400u + 0x33D00u);
        g_vape_frame = g_vape_frame + 1;
    }
}

/* ui_puff_anim_step: identical copy used by UI state 10 (post-puff screen). */
void ui_puff_anim_step(void)
{
    if (g_vape_pace <= ANIM_DIV)
        return;
    g_vape_pace = 0;
    if (g_vape_frame > 15) {
        g_vape_frame = 0;
        lcd_draw_xflash(0, 0, 80, 160, g_vape_frame * 0x6400u + 0x33D00u);
    } else {
        lcd_draw_xflash(0, 0, 80, 160, g_vape_frame * 0x6400u + 0x33D00u);
        g_vape_frame = g_vape_frame + 1;
    }
}

/*
 * ui_state_firing (UI state 3): while firing: idle timer 0, displayed puff time g_puff_time_shown =
 * g_puff_ticks, animation; coil-node volts*1e5 -> g_coil_v_e5 and, when > 200000 (2.0 V), duty re-regulated
 * from Vbat. When PA0 drops or firing stopped: heater off, LED breathe (no USB), puff time
 * g_puff_time_cs = g_puff_ticks * 1.1 (slow ticks -> 1/100 s) added to the usage total g_usage_cs, UI state 10.
 */
void ui_state_firing(void)
{
    if (g_flags7f & F7F_FIRING) {
        g_idle_ticks = 0;
        if (g_puff_time_shown != g_puff_ticks)
            g_puff_time_shown = g_puff_ticks;
        ui_fire_anim_step();
        if (!(g_flags81 & F81_PREFIRE)) {
            g_coil_v_e5 = (uint32_t)adc_coil_raw() * 2 * g_adc_lsb_10uv;
            if (g_coil_v_e5 > 200000)
                heater_duty_update_vbat();
        } else {
            g_coil_v_e5 = (uint32_t)adc_coil_raw() * 2 * g_adc_lsb_10uv;
            if (g_coil_v_e5 > 200000)
                heater_duty_update();
            backlight_wake();
            led_solid_on();
        }
    }
    if (GPIO_PA0 && (g_flags7f & F7F_FIRING))
        return;
    if (g_flags7f & F7F_FIRING) {
        g_flags7f &= (uint8_t)~F7F_FIRING;
        heater_off();
        chg_measure_soon();
    }
    if (!GPIO_PB2)
        led_breathe_from_on();
    g_idle_ticks = 0;
    g_flags7f |= F7F_PUFF_DONE;
    g_screen_ticks = 0;
    g_ui_screen = 10;
    g_puff_time_cs = (uint16_t)(uint32_t)((double)g_puff_ticks * 1.1);
    g_usage_cs = g_usage_cs + g_puff_time_cs;
}

/* ui_state_prefire (UI state 2): screen step; when it reports 13 go to the firing screen with
 * the pre-fire flag, otherwise keep regulating while firing. */
void ui_state_prefire(void)
{
    lcd_power_on_step();
    if (g_lcd_power_state == 13) {
        g_ui_screen = 3;
        g_flags81 |= F81_PREFIRE;
    } else if (g_flags7f & F7F_FIRING) {
        g_idle_ticks = 0;
        heater_duty_update();
    }
}
