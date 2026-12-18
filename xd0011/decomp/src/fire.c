/* REPLACES: fnm1_08001424 fnm1_08001570 fnm1_080015dc fnm1_080023a8 adc_batt_raw adc_coil_raw fnm1_08002ab0 fnm1_08003e74 pwm_clocks_enable pwm_pins_init pwm_init fnm1_08004be8 fnm1_08004c04 fnm1_0800540c backlight_pwm_init tick_timer_base_init fnm1_08005530 tick_timer_clock_init fnm1_080056b4 tick_timer_nvic_init fnm1_08006228 heater_off_quiet fnm1_0800651c */
/*
 * fire.c -- PWM timers and heater gates, heater power selection, TIM6 tick timer, PA6 backlight
 * (wake / idle dim / off), the LCD power-up sequence, wake-EXTI disable.
 *
 * Hardware (SYSCLK 48 MHz; PCLK2 = 48 MHz; PCLK1 = HCLK/4 = 12 MHz after tick_timer_clock_init,
 * so the APB1 timer clock is 24 MHz):
 *   PB8  TIM8_CH1 (AF5)  PWM2, OC polarity LOW, PSC 8, ARR 2660 -> 2004 Hz. Coil gate "PB8 coil",
 *                        active HIGH: on-fraction = CCR / 2661 (0 = off).
 *   PA5  TIM1_CH3 (AF3)  identical set-up on TIM1. Coil gate "PA5 coil".
 *   PA6  TIM3_CH1 (AF2)  PWM2, polarity HIGH, PSC 8, ARR 4000 on 24 MHz -> 666 Hz. Backlight,
 *                        active low: brightness = CCR / 4001.
 *   TIM6                 PSC 0, ARR 12100 on 24 MHz -> update IRQ every 504 us, NVIC priority 2.
 * Heater power: fnm1_08006228 picks a target voltage per coil (battery <= 3.70 V: 3.3 V; battery
 * > 3.70 V: 3.5 V single, 3.0 V (PB8) + 3.5 V (PA5) dual) and fnm1_08006100 (ui module) turns it
 * into a constant-power duty: duty = 2661 * min(1, 1.04 * (target / Vbat)^2), Vbat = ADC * 0.001465.
 */
#include "n32g031.h"
#include "fire.h"
#include "stale.h"

/* ---- other modules ------------------------------------------------------------------------- */
extern void chg_enable(void);                          /* power.c: PB0 low (charging on) once     */
extern uint32_t fnm1_08006100(float target_v);         /* ui: duty (of 2661) for a target voltage */
extern void fnm1_080034ac(uint8_t cmd);                /* lcd: write command byte                 */
extern void fnm1_080034cc(uint8_t data);               /* lcd: write data byte                    */
extern void fnm1_080024d8(void);                       /* lcd: panel register init block          */
extern void fnm1_08003c68(void);                       /* lcd: MADCTL value for other panels      */
extern void lcd_fill_rect(int x, int y, int w, int h, uint32_t color);
extern void fnm1_08002f8c(void);                       /* lcd: main screen redraw                 */

/* ================================ heater gates ================================================ */

/* fnm1_080015dc -> heater_all_off: both gates off (TIM1 CCR3 = 0, TIM8 CCR1 = 0), charger back on,
 * shown puff time cleared. */
void fnm1_080015dc(void)
{
    TIM_SetCmp3(TIM1, 0);
    TIM_SetCmp1(TIM8, 0);
    chg_enable();
    g_puff_time_shown = 0;
}

/* fnm1_08004be8 -> heater_pb8_set_duty: TIM8 CCR1 = duty (PB8 coil), shown puff time cleared. */
void fnm1_08004be8(uint32_t duty)
{
    TIM_SetCmp1(TIM8, (uint16_t)duty);
    g_puff_time_shown = 0;
}

/* fnm1_08004c04 -> heater_pa5_set_duty: TIM1 CCR3 = duty (PA5 coil), shown puff time cleared. */
void fnm1_08004c04(uint32_t duty)
{
    TIM_SetCmp3(TIM1, (uint16_t)duty);
    g_puff_time_shown = 0;
}

/* heater_off_quiet: PB8 coil off (TIM8 CCR1 = 0), no charger hook. */
void heater_off_quiet(void)
{
    TIM_SetCmp1(TIM8, 0);
    g_puff_time_shown = 0;
}

/* fnm1_0800651c -> heater_pa5_off_quiet: PA5 coil off (TIM1 CCR3 = 0), no charger hook. */
void fnm1_0800651c(void)
{
    TIM_SetCmp3(TIM1, 0);
    g_puff_time_shown = 0;
}

/*
 * fnm1_08006228 -> heater_apply_power: compute and apply the duty for the coil(s) in use.
 *   single mode (0x140 == 0): coil 0x141 == 0 -> PB8 (TIM8), else PA5 (TIM1); target 3.3 V, or 3.5 V
 *   when the battery is above 3.70 V (0x142). dual mode: both coils; 3.3 V + 3.3 V, or 3.0 V (PB8) +
 *   3.5 V (PA5) above 3.70 V.
 */
void fnm1_08006228(void)
{
    if (g_coil_mode == 0) {
        if (g_coil_sel == 0) {
            if (g_vbat_hi != 0)
                g_duty_pb8 = fnm1_08006100(3.5f);
            else
                g_duty_pb8 = fnm1_08006100(3.3f);
            fnm1_08004be8(g_duty_pb8);
        } else {
            if (g_vbat_hi != 0)
                g_duty_pa5 = fnm1_08006100(3.5f);
            else
                g_duty_pa5 = fnm1_08006100(3.3f);
            fnm1_08004c04(g_duty_pa5);
        }
    } else {
        if (g_vbat_hi != 0) {
            g_duty_pb8 = fnm1_08006100(3.0f);
            g_duty_pa5 = fnm1_08006100(3.5f);
        } else {
            g_duty_pb8 = fnm1_08006100(3.3f);
            g_duty_pa5 = fnm1_08006100(3.3f);
        }
        fnm1_08004be8(g_duty_pb8);
        fnm1_08004c04(g_duty_pa5);
    }
}

/* adc_batt_raw (stock name from XD0007): returns the TV1 (PA1, rank 1) raw sample 0x20000034. */
uint16_t adc_batt_raw(void)
{
    return g_adc_tv1_raw;
}

/* adc_coil_raw (stock name from XD0007): returns the TV2 (PA2, rank 2) raw sample 0x20000036. */
uint16_t adc_coil_raw(void)
{
    return g_adc_tv2_raw;
}

/* =============================== timer / pin initialisation =================================== */
/*
 * The three PWM inits fill TIM_TimeBaseInitType / OCInitType. Stock never writes the time-base bytes
 * 9..13 (CapCh1/2/3FromCompEn, CapEtrClrFromCompEn, CapEtrSelFromTscEn), so TIM_InitTimeBase takes
 * CTRL1 bits 11..15 from stale stack. The C writes bytes 8..15 with the values a real boot gives
 * (STALE_PWM_TB_W2/W3 in include/stale.h, the same at boot and after every wake; measured with
 * tools/boottrace.py).
 */
#define PWM_POL_LOW  0x2u      /* OcPolarity */
#define PWM_CH3      0x100u    /* use TIM_InitOc3 / TIM_SetCmp3 */
static __attribute__((noinline)) void pwm_out_init_body(TIM_Module *tim, uint32_t period, uint32_t flags)
{
    union { TIM_TimeBaseInitType tb; uint32_t w[4]; } u;
    OCInitType oc;
    g_pwm_period = (uint16_t)period;
    u.tb.Prescaler = PWM_PRESCALER;
    u.tb.CntMode = 0;
    u.tb.Period = g_pwm_period;
    u.tb.ClkDiv = 0;
    u.w[2] = STALE_PWM_TB_W2;              /* RepetCnt = 0 + stale bytes 9..11: pinned real-boot value */
    u.w[3] = STALE_PWM_TB_W3;              /* stale bytes 12..15: pinned real-boot value */
    TIM_InitTimeBase(tim, &u.tb);
    TIM_InitOcStruct(&oc);
    oc.OcMode = 0x70;                      /* TIM_OCMODE_PWM2 */
    oc.OutputState = 1;
    oc.Pulse = 0;
    oc.OcPolarity = (uint16_t)(flags & 0xFF);
    if (flags & PWM_CH3)
        TIM_InitOc3(tim, &oc);
    else
        TIM_InitOc1(tim, &oc);
    TIM_Enable(tim, ENABLE);
    TIM_EnableCtrlPwmOutputs(tim, ENABLE);
    if (flags & PWM_CH3)
        TIM_SetCmp3(tim, 0);
    else
        TIM_SetCmp1(tim, 0);
}

/* fnm1_0800540c -> heater_pa5_pwm_init: TIM1 CH3 (PA5) PWM2/low polarity, 48 MHz/9/2661 = 2004 Hz, CCR3 = 0. */
void fnm1_0800540c(void)
{
    pwm_out_init_body(TIM1, PWM_HEATER_PERIOD, PWM_CH3 | PWM_POL_LOW);
}

/* backlight_pwm_init: TIM3 CH1 (PA6) PWM2/high polarity, 24 MHz/9/4001 = 666 Hz, CCR1 = 0. */
void backlight_pwm_init(void)
{
    pwm_out_init_body(TIM3, PWM_BL_PERIOD, 0);
}

/* fnm1_08005530 -> heater_pb8_pwm_init: TIM8 CH1 (PB8) PWM2/low polarity, 2004 Hz, CCR1 = 0. */
void fnm1_08005530(void)
{
    pwm_out_init_body(TIM8, PWM_HEATER_PERIOD, PWM_POL_LOW);
}

/* tick_timer_base_init: TIM6 PSC 0, ARR 12100 (24 MHz -> 1983 Hz), update IRQ on, start. */
void tick_timer_base_init(void)
{
    TIM_TimeBaseInitType tb;          /* TIM_InitTimeBase reads only Prescaler/Period for TIM6 */
    tb.Period = TICK_TIM6_PERIOD;
    tb.Prescaler = 0;
    tb.ClkDiv = 0;
    tb.CntMode = 0;
    TIM_InitTimeBase(TIM6, &tb);
    TIM_ConfigPrescaler(TIM6, 0, 1);          /* TIM_PSC_RELOAD_MODE_IMMEDIATE */
    TIM_ConfigInt(TIM6, 1, ENABLE);           /* TIM_INT_UPDATE */
    TIM_Enable(TIM6, ENABLE);
}

/* tick_timer_clock_init: PCLK1 = HCLK/4 (12 MHz, APB1 timers 24 MHz), TIM6 + GPIOA clocks on. */
void tick_timer_clock_init(void)
{
    RCC_ConfigPclk1(RCC_HCLK_DIV4);
    RCC_EnableAPB1PeriphClk(0x10, ENABLE);    /* TIM6 */
    RCC_EnableAPB2PeriphClk(0x4, ENABLE);     /* GPIOA */
}

/* fnm1_080056b4 -> tick_timer_init: TIM6 clock, time base, NVIC. */
void fnm1_080056b4(void)
{
    tick_timer_clock_init();
    tick_timer_base_init();
    tick_timer_nvic_init();
}

/* tick_timer_nvic_init: IRQ 20 (LPTIM_TIM6) priority 2, enable. */
void tick_timer_nvic_init(void)
{
    fire_nvic_init_t n;
    n.irq = 20;
    n.prio = 2;
    n.cmd = 1;
    NVIC_Init((NVIC_InitType *)&n);
}

/* pwm_init: clocks, TIM3 (backlight), TIM1 (PA5 coil), TIM8 (PB8 coil), then the AF pins. */
void pwm_init(void)
{
    pwm_clocks_enable();
    backlight_pwm_init();
    fnm1_0800540c();
    fnm1_08005530();
    pwm_pins_init();
}

/* pwm_clocks_enable: TIM1, TIM8 (APB2) and TIM3 (APB1) clocks. */
void pwm_clocks_enable(void)
{
    RCC_EnableAPB2PeriphClk(1u << 12, ENABLE);   /* TIM1 */
    RCC_EnableAPB2PeriphClk(1u << 13, ENABLE);   /* TIM8 */
    RCC_EnableAPB1PeriphClk(2, ENABLE);          /* TIM3 */
}

/* pwm_pins_init: PA5 = TIM1_CH3 (AF3), PB8 = TIM8_CH1 (AF5), PA6 = TIM3_CH1 (AF2); AF push-pull,
 * GPIO_Current = 1, pull/speed at GPIO_InitStruct defaults. */
void pwm_pins_init(void)
{
    GPIO_InitType g;
    GPIO_InitStruct(&g);
    g.Pin = GPIO_PIN_5;
    g.GPIO_Mode = GPIO_MODE_AF_PP;
    g.GPIO_Current = 1;
    g.GPIO_Alternate = 3;
    GPIO_InitPeripheral(GPIOA, &g);
    g.Pin = GPIO_PIN_8;
    g.GPIO_Mode = GPIO_MODE_AF_PP;
    g.GPIO_Current = 1;
    g.GPIO_Alternate = 5;
    GPIO_InitPeripheral(GPIOB, &g);
    g.Pin = GPIO_PIN_6;
    g.GPIO_Mode = GPIO_MODE_AF_PP;
    g.GPIO_Current = 1;
    g.GPIO_Alternate = 2;
    GPIO_InitPeripheral(GPIOA, &g);
}

/* fnm1_08001570 -> wake_exti_disable (wake-up path fnm1_08006904): EXTI lines 1, 3, 7 (PB1 CHRG,
 * PA3 MIC, PA7 button), falling edge, interrupt mode, line DISABLED; ports selected; NVIC IRQ 6
 * (EXTI0_1), 7 (EXTI2_3), 8 (EXTI4_15) at priority 1 DISABLED. */
void fnm1_08001570(void)
{
    fire_exti_init_t e;
    fire_nvic_init_t n;
    e.line = 0x8A;
    e.mode = 0;                       /* EXTI_Mode_Interrupt */
    e.trigger = 0x0C;                 /* EXTI_Trigger_Falling */
    e.cmd = 0;                        /* DISABLE */
    EXTI_InitPeripheral((EXTI_InitType *)&e);
    GPIO_ConfigEXTILine(1, 1);        /* PB1 */
    n.irq = 6;
    n.prio = 1;
    n.cmd = 0;
    NVIC_Init((NVIC_InitType *)&n);
    GPIO_ConfigEXTILine(0, 3);        /* PA3 */
    n.irq = 7;
    n.prio = 1;
    n.cmd = 0;
    NVIC_Init((NVIC_InitType *)&n);
    GPIO_ConfigEXTILine(0, 7);        /* PA7 */
    n.irq = 8;
    n.prio = 1;
    n.cmd = 0;
    NVIC_Init((NVIC_InitType *)&n);
}

/* ================================== backlight ================================================ */

/*
 * fnm1_08001424 -> backlight_idle_dim (main loop): only while the backlight is on (0x1C bit6).
 * x = (idle - 299) / 2 for idle > 299 ticks, capped at 100; level = 100 - x.
 *   table 0 (0xDC == 0): duty 1200 - 12x;  table 1: duty 4000 - 40x.
 * The level only goes down (g_bl_level_min); at duty 0 the backlight-on flag clears.
 */
void fnm1_08001424(void)
{
    uint8_t x;
    uint16_t duty;
    if (!(g_flags1c & F1C_BL_ON))
        return;
    if (g_bl_type == 0) {
        if (g_idle_ticks <= 299)
            return;
        x = (uint8_t)(((int)g_idle_ticks - 299) / 2);
        if (x > 100)
            x = 100;
        duty = (uint16_t)(1200 - 12 * x);
    } else if (g_bl_type == 1) {
        if (g_idle_ticks <= 299)
            return;
        x = (uint8_t)(((int)g_idle_ticks - 299) / 2);
        if (x > 100)
            x = 100;
        duty = (uint16_t)(4000 - 40 * x);
    } else {
        return;
    }
    g_bl_level = (uint8_t)(100 - x);
    if (g_bl_level_min <= g_bl_level)
        return;
    g_bl_level_min = g_bl_level;
    g_bl_ccr = duty;
    g_bl_ccr_copy = duty;
    TIM_SetCmp1(TIM3, g_bl_ccr);
    if (g_bl_ccr == 0)
        g_flags1c &= ~F1C_BL_ON;
}

/* fnm1_080023a8 -> backlight_off: on-flag clear, level 0, TIM3 CCR1 = 0. */
void fnm1_080023a8(void)
{
    g_flags1c &= ~F1C_BL_ON;
    g_bl_level = 0;
    g_bl_ccr = 0;
    TIM_SetCmp1(TIM3, g_bl_ccr);
}

/* fnm1_08003e74 -> backlight_wake: unless suppressed (0x1B bit6): table 0 -> level 60, CCR 1200;
 * table 1 -> level 100, CCR 4001 (always low = full). Sets the on-flag 0x1C bit6. */
void fnm1_08003e74(void)
{
    if (g_bl_type == 0) {
        if (g_flags1b & F1B_NO_BL_WAKE)
            return;
        g_bl_level = 60;
        g_bl_level_min = g_bl_level;
        g_bl_ccr = 1200;
    } else if (g_bl_type == 1) {
        if (g_flags1b & F1B_NO_BL_WAKE)
            return;
        g_bl_level = 100;
        g_bl_level_min = g_bl_level;
        g_bl_ccr = 4001;
    } else {
        return;
    }
    TIM_SetCmp1(TIM3, g_bl_ccr);
    g_flags1c = (g_flags1c & ~F1C_BL_ON) + F1C_BL_ON;
}

/* ================================ LCD power-up sequence ======================================= */
/*
 * fnm1_08002ab0 -> lcd_power_step (UI tick): state g_lcd_pwr_state, timer g_lcd_pwr_ms (ms):
 *   0 RST (PB6) high          -> 1     1 wait > 5          -> 2     2 RST low  -> 3
 *   3 wait >= 20              -> 4     4 RST high          -> 5     5 wait >= 5 -> 6
 *   6 CS (PA15) low, SLPOUT   -> 7     7 wait > 50         -> 9     (8 unused)
 *   9 panel init, MADCTL (0x80 for panel 0/1, none for 2, fnm1_08003c68 else), DISPON -> 10
 *  10 wait > 10 -> 11        11 clear 128x160 black -> 12
 *  12 wait > 10: redraw (screen 1 + wake flag) / backlight wake (screens 1/2/3), idle = 0 -> 13 (ready)
 */
void fnm1_08002ab0(void)
{
    switch (g_lcd_pwr_state) {
    case 0:
        GPIO_SetBits(GPIOB, 0x40);
        g_lcd_pwr_state = 1;
        g_lcd_pwr_ms = 0;
        break;
    case 1:
        if (g_lcd_pwr_ms > 5)
            g_lcd_pwr_state = 2;
        break;
    case 2:
        GPIO_ResetBits(GPIOB, 0x40);
        g_lcd_pwr_state = 3;
        g_lcd_pwr_ms = 0;
        break;
    case 3:
        if (g_lcd_pwr_ms >= 20)
            g_lcd_pwr_state = 4;
        break;
    case 4:
        GPIO_SetBits(GPIOB, 0x40);
        g_lcd_pwr_state = 5;
        break;
    case 5:
        if (g_lcd_pwr_ms >= 5)
            g_lcd_pwr_state = 6;
        break;
    case 6:
        GPIO_ResetBits(GPIOA, 0x8000);
        fnm1_080034ac(0x11);
        g_lcd_pwr_state = 7;
        g_lcd_pwr_ms = 0;
        break;
    case 7:
        if (g_lcd_pwr_ms > 50)
            g_lcd_pwr_state = 9;
        break;
    case 9:
        fnm1_080024d8();
        fnm1_080034ac(0x36);
        switch (g_lcd_panel) {
        case 0:
            fnm1_080034cc(0x80);
            break;
        case 1:
            fnm1_080034cc(0x80);
            break;
        case 2:
            break;
        default:
            fnm1_08003c68();
            break;
        }
        fnm1_080034ac(0x29);
        g_lcd_pwr_state = 10;
        g_lcd_pwr_ms = 0;
        break;
    case 10:
        if (g_lcd_pwr_ms > 10)
            g_lcd_pwr_state = 11;
        break;
    case 11:
        lcd_fill_rect(0, 0, 128, 160, 0);
        g_lcd_pwr_state = 12;
        g_lcd_pwr_ms = 0;
        break;
    case 12:
        if (g_lcd_pwr_ms > 10) {
            if (g_ui_screen == 1) {
                if (g_wake_src == 1) {
                    fnm1_08002f8c();
                    fnm1_08003e74();
                }
            } else if (g_ui_screen == 2 || g_ui_screen == 3) {
                fnm1_08003e74();
            }
            g_lcd_pwr_state = 13;
            g_lcd_pwr_ms = 0;
            g_idle_ticks = 0;
        }
        break;
    default:
        break;
    }
}
