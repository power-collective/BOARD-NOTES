/*
 * system.c -- reset entry, app_main superloop, clocks, board bring-up, the 1 ms TIM16 tick,
 * watchdog, LPTIM wake timer, STOP-mode sleep/wake, the interrupt handlers, and the TIM MSP /
 * PWM-DMA callback (dead WS2812-style LED code). Notes: tools/notes_system.md.
 *
 * (The REPLACES list must stay on one line: the Makefile reads it with sed.)
 */
/* REPLACES: main fn_08006e20 board_init fn_08005904 fn_0800660c fn_0800243c fn_08004da0 SystemClock_Config SystemClock_Config_sleep tim16_init fn_08004c50 iwdg_init lptim_init reset_cause_capture swd_pins_on swd_pins_off delay_loop delay_unit SysTick_Handler TIM16_IRQHandler EXTI0_1_IRQHandler EXTI2_3_IRQHandler EXTI4_15_IRQHandler DMA1_Channel1_IRQHandler DMA1_Channel2_3_IRQHandler ADC_COMP_IRQHandler LPTIM1_IRQHandler RTC_IRQHandler fn_08004670 fn_08006d58 fn_08004a1c */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "system.h"

/* HAL constants (values as in the Puya HAL) */
#define RCC_OSCILLATORTYPE_HSI   0x02u
#define RCC_OSCILLATORTYPE_LSI   0x08u
#define RCC_HSI_ON               0x100u
#define RCC_HSICALIBRATION_24MHZ 0x8000u     /* HSI frequency select = 24 MHz */
#define RCC_LSI_ON               1u
#define RCC_PLL_OFF              1u
#define RCC_PLL_ON               2u
#define RCC_PLLSOURCE_HSI        0u
#define RCC_CLOCKTYPE_ALL        7u          /* SYSCLK | HCLK | PCLK1 */
#define RCC_SYSCLKSOURCE_HSI     0u
#define RCC_SYSCLKSOURCE_PLL     2u
#define FLASH_LATENCY_1          1u
#define RCC_PERIPHCLK_LPTIM      0x200u
#define RCC_LPTIMCLKSOURCE_LSI   0x40000u
#define IWDG_PRESCALER_32        3u
#define LPTIM_PRESCALER_DIV128   0xE00u
#define PWR_LOWPOWERREGULATOR_ON 0x4000u
#define PWR_STOPENTRY_WFI        1u
#define TIM_CHANNEL_2            0x04u
#define TIM_CHANNEL_3            0x08u
#define TIM_CHANNEL_4            0x0Cu
#define GPIO_SPEED_HIGH          2u
#define DMA_MEMORY_TO_PERIPH     0x10u
#define DMA_MINC_ENABLE          0x80u
#define DMA_PDATAALIGN_HALFWORD  0x100u
#define DMA_MDATAALIGN_BYTE      0u
#define DMA_CIRCULAR             0x20u
#define DMA_PRIORITY_VERY_HIGH   0x3000u
#define DMA_CHANNEL_MAP_TIM1_CH2 0x0Cu
#define HSI_TRIM_24MHZ  (*(const volatile uint16_t *)0x1FFF0F10)   /* factory trim word */

#define PIN(n)  (1u << (n))

/* ---- board values -------------------------------------------------------------------------- */
#define IWDG_RELOAD          4000u   /* 4000 / (32.768 kHz / 32) = ~3.9 s */
#define TIM16_PRESCALER      47u     /* 48 MHz / 48 = 1 MHz */
#define TIM16_PERIOD         1000u   /* ARR 1000 -> 1.001 ms per update */
#define TIM16_IRQ_PRIO       3u
#define LPTIM_IRQ_PRIO       1u
#define EXTI_IRQ_PRIO        1u
#define LPTIM_WAKE_ARR       0x66u   /* 102 counts @ LSI/128 = 256 Hz -> ~0.4 s */
#define TICK_20MS_DIV        20u
#define PUFF_MS_MAX          65000u
#define IDLE_MS_BOOT         13000u
#define BOOT_BATT_SAMPLES    10u
#define VDD_AVG_N            8u

static inline void rcc_enable(volatile uint32_t *reg, uint32_t bit)
{
    *reg |= bit;
    (void)(*reg & bit);         /* HAL-style read-back after a clock enable */
}

#define CLEAR(x)  __aeabi_memclr(&(x), sizeof(x))

static inline void gpio_cfg(GPIO_TypeDef *port, GPIO_InitTypeDef *init, uint32_t pin)
{
    init->Pin = pin;
    HAL_GPIO_Init(port, init);
}

/* ==========================================================================================
 *  Reset entry and superloop
 * ========================================================================================== */

/* 08000210: entered from __main after scatter-load. Copies the 48-entry vector table from
 * 0x08000000 to SRAM 0x20000000, points VTOR there, runs app_main (never returns). */
int main(void)
{
    const volatile uint32_t *flash_vectors = (const volatile uint32_t *)0x08000000;
    volatile uint32_t *sram_vectors = (volatile uint32_t *)0x20000000;
    for (uint8_t i = 0; i < 48; i++)
        sram_vectors[i] = flash_vectors[i];
    SCB->VTOR = 0x20000000;
    fn_08006e20();
}

/* 08006E20: app_main.
 * Boot: HAL_Init, board_init, 20 delay units, cumulative counter from the config page, DMA1 ch1
 * IRQ off (the ADC DMA runs circular without interrupts), state defaults, heaters 0 %, then 10
 * battery samples (vdd_mv -> % ladder) keeping the highest %, more defaults, PLS916H init and
 * blank frame. Mode starts at 2.
 * Loop: dispatch on g_mode (0/1/2); on FL_VDD_SAMPLE (every 1 ms) store a vdd_mv() sample, every
 * 8 samples average them into g_vdd_mv, then run fn_08001a10; on FL_TICK_20MS refresh the IWDG
 * and, in mode 0 with g_016a != 4, run fn_080008a0(1). */
void fn_08006e20(void)
{
    HAL_Init();
    board_init();
    delay_loop(20);
    g_puff_total = cfg_load();
    HAL_NVIC_DisableIRQ(DMA1_Channel1_IRQn);
    g_state_ec |= 0x08;
    g_mode = 2;
    g_batt_pct_max = 0;
    g_0108 = 0;
    g_idle_ms = IDLE_MS_BOOT;
    g_state_ec &= ~0x01u;
    heater_a_set_pct(0);
    heater_b_set_pct(0);
    g_017d = 1;
    g_boot_i = 0;
    while (g_boot_i < BOOT_BATT_SAMPLES) {
        delay_loop(20);
        g_vdd_mv = vdd_mv();
        g_batt_pct_now = fn_08000878((uint16_t)g_vdd_mv);
        if (g_batt_pct_now > g_batt_pct_max)
            g_batt_pct_max = g_batt_pct_now;
        g_boot_i++;
    }
    g_boot_i = 0;
    g_011a = 0;
    g_vdd_idx = 0;
    g_f6 = 2;
    g_0128 = 7000;
    g_0130 = 36000;
    g_021a = 0;
    g_state_e8 &= ~0x08u;
    pls_init();
    pls_fill(0);
    g_state_f0 |= 0x08;

    for (;;) {
        switch (g_mode) {
        case 0: fn_08005ed0(); break;
        case 1: fn_080050f0(); break;
        case 2: fn_08001d6c(); break;
        default: break;
        }
        if (g_flags & FL_VDD_SAMPLE) {
            g_flags &= ~FL_VDD_SAMPLE;
            g_vdd_hist[g_vdd_idx] = vdd_mv();
            g_vdd_idx++;
            if (g_vdd_idx >= VDD_AVG_N) {
                g_vdd_mv = 0;
                for (g_vdd_idx = 0; g_vdd_idx < VDD_AVG_N; g_vdd_idx++)
                    g_vdd_mv += g_vdd_hist[g_vdd_idx];
                g_vdd_mv >>= 3;
                g_vdd_idx = 0;
            }
            fn_08001a10();
        }
        if (g_flags & FL_TICK_20MS) {
            g_flags &= ~FL_TICK_20MS;
            HAL_IWDG_Refresh((void *)HIWDG);
            if (g_016a != 4 && g_mode == 0)
                fn_080008a0(1);
        }
    }
}

/* ==========================================================================================
 *  Board bring-up
 * ========================================================================================== */

/* 080065D4: full peripheral bring-up; also re-run after every wake from STOP. */
void board_init(void)
{
    reset_cause_capture();
    SystemClock_Config();
    iwdg_init();
    fn_08005904();          /* gpio_init */
    delay_loop(200);
    fn_08000874();          /* empty stub */
    fn_080068b8();          /* TIM3 PWM (heaters) */
    tim16_init();
    fn_08000244();          /* ADC + DMA */
    lptim_init();
}

/* 080023FC: keep RCC_CSR[31:24] (reset flags) in g_reset_cause, then clear them (RMVF). */
void reset_cause_capture(void)
{
    g_reset_cause = 0;
    g_reset_cause = RCC->CSR & 0xFF000000u;
    RCC->CSR |= RCC_CSR_RMVF;
}

/* 08006478: HSI 24 MHz (factory trim) -> PLL x2 -> SYSCLK 48 MHz, AHB/APB /1, 1 wait state;
 * LSI on and selected for LPTIM. SYSCFG and PWR clocks on. */
void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc;
    RCC_ClkInitTypeDef clk;
    RCC_PeriphCLKInitTypeDef pclk;

    CLEAR(osc);
    CLEAR(pclk);

    rcc_enable(&RCC->APBENR2, RCC_APBENR2_SYSCFGEN);
    rcc_enable(&RCC->APBENR1, RCC_APBENR1_PWREN);

    osc.OscillatorType      = RCC_OSCILLATORTYPE_HSI | RCC_OSCILLATORTYPE_LSI;
    osc.HSIState            = RCC_HSI_ON;
    osc.HSIDiv              = 0;
    osc.HSICalibrationValue = (HSI_TRIM_24MHZ & 0x1FFF) | RCC_HSICALIBRATION_24MHZ;
    osc.HSEState            = 0;
    osc.LSIState            = RCC_LSI_ON;
    osc.LSEState            = 0;
    osc.PLLState            = RCC_PLL_ON;
    osc.PLLSource           = RCC_PLLSOURCE_HSI;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK)
        Error_Handler();

    delay_loop(5);

    clk.ClockType      = RCC_CLOCKTYPE_ALL;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLL;
    clk.AHBCLKDivider  = 0;
    clk.APB1CLKDivider = 0;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_1) != HAL_OK)
        Error_Handler();

    pclk.PeriphClockSelection = RCC_PERIPHCLK_LPTIM;
    pclk.LptimClockSelection  = RCC_LPTIMCLKSOURCE_LSI;
    if (HAL_RCCEx_PeriphCLKConfig(&pclk) != HAL_OK)
        Error_Handler();
}

/* 08006558: sleep clocks: SYSCLK to HSI 24 MHz, then oscillators with the PLL off (LSI on). */
void SystemClock_Config_sleep(void)
{
    RCC_OscInitTypeDef osc;
    RCC_ClkInitTypeDef clk;

    CLEAR(osc);

    clk.ClockType      = RCC_CLOCKTYPE_ALL;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_HSI;
    clk.AHBCLKDivider  = 0;
    clk.APB1CLKDivider = 0;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_1) != HAL_OK)
        Error_Handler();

    osc.OscillatorType      = RCC_OSCILLATORTYPE_HSI | RCC_OSCILLATORTYPE_LSI;
    osc.HSIState            = RCC_HSI_ON;
    osc.HSIDiv              = 0;
    osc.HSICalibrationValue = (HSI_TRIM_24MHZ & 0x1FFF) | RCC_HSICALIBRATION_24MHZ;
    osc.HSEState            = 0;
    osc.LSIState            = RCC_LSI_ON;
    osc.LSEState            = 0;
    osc.PLLState            = RCC_PLL_OFF;
    osc.PLLSource           = RCC_PLLSOURCE_HSI;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK)
        Error_Handler();
}

/* 08004D08: IWDG, LSI / 32 = 1024 Hz, reload 4000 -> ~3.9 s (same in run and sleep). */
void iwdg_init(void)
{
    HIWDG->Instance  = IWDG;
    HIWDG->Prescaler = IWDG_PRESCALER_32;
    HIWDG->Reload    = IWDG_RELOAD;
    if (HAL_IWDG_Init((void *)HIWDG) != HAL_OK)
        Error_Handler();
}

/* 08004D44: LPTIM1 clock on, LSI / 128 = 256 Hz, IRQ priority 1 and enabled. Period and start
 * are set per STOP cycle in fn_0800660c. */
void lptim_init(void)
{
    rcc_enable(&RCC->APBENR1, RCC_APBENR1_LPTIMEN);
    HLPTIM->Instance   = LPTIM1;
    HLPTIM->Prescaler  = LPTIM_PRESCALER_DIV128;
    HLPTIM->UpdateMode = 0;
    if (HAL_LPTIM_Init((void *)HLPTIM) != HAL_OK)
        Error_Handler();
    HAL_NVIC_SetPriority(LPTIM1_IRQn, LPTIM_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(LPTIM1_IRQn);
}

/* 0800683C: TIM16 time base 48 MHz / 48 / 1000 -> update IRQ every 1.001 ms, priority 3. */
void tim16_init(void)
{
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_TIM16EN);
    HTIM16->Instance          = TIM16;
    HTIM16->Period            = TIM16_PERIOD;
    HTIM16->Prescaler         = TIM16_PRESCALER;
    HTIM16->ClockDivision     = 0;
    HTIM16->CounterMode       = 0;
    HTIM16->RepetitionCounter = 0;
    HTIM16->AutoReloadPreload = 0;
    if (fn_08004634((void *)HTIM16) != HAL_OK)          /* HAL_TIM_Base_Init */
        Error_Handler();
    HAL_NVIC_SetPriority(TIM16_IRQn, TIM16_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(TIM16_IRQn);
    if (HAL_TIM_Base_Start_IT((void *)HTIM16) != HAL_OK)
        Error_Handler();
}

/* 08004C50: HAL_TIM_PeriodElapsedCallback (TIM16 only; the handle is not checked), 1 kHz.
 *   g_flags bit5 (vdd sample due) and bit0 (1 ms) every tick; bit6 every 20 ticks;
 *   g_idle_ms++ every tick;
 *   PA5 (puff sensor, active high): low -> g_puff_ms = 0; high -> g_puff_ms++ (saturating at
 *   65000) and g_idle_ms = 0 (only while not saturated);
 *   g_state_e8 bit2 -> g_ms_e8b2++. */
void fn_08004c50(void *htim)
{
    g_flags |= FL_VDD_SAMPLE;
    g_flags |= FL_TICK_1MS;
    g_tick20_div++;
    g_idle_ms++;
    if (g_tick20_div >= TICK_20MS_DIV) {
        g_flags |= FL_TICK_20MS;
        g_tick20_div = 0;
    }
    if (HAL_GPIO_ReadPin(GPIOA, PIN(5)) == 0) {
        g_puff_ms = 0;
    } else if (g_puff_ms < PUFF_MS_MAX) {
        g_puff_ms++;
        g_idle_ms = 0;
    }
    if (FW_U8(0x200000E8) & 0x04)
        g_ms_e8b2++;
}

/* 08005904: gpio_init -- GPIOA/B/F and ADC clocks on, then:
 *   PB0 AF1 TIM3_CH3, PB1 AF1 TIM3_CH4 (heater PWM)
 *   PB6, PB7 push-pull outputs, driven high (PLS916H lines; PB7 written first)
 *   PA5 input pull-down (puff sensor, active high)
 *   PF3, PF0 inputs pull-up (active-low inputs; STOP is refused while either is low)
 *   PA7, PA6, PA2 analog (ADC ch7, ch6, ch2)
 *   PA8 push-pull output, driven low (driven high in sleep)
 * The init struct is reused, so unset fields keep the previous call's values (as in stock). */
void fn_08005904(void)
{
    GPIO_InitTypeDef init;

    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOAEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOBEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOFEN);
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_ADCEN);

    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    init.Alternate = 1;
    gpio_cfg(GPIOB, &init, PIN(0));
    init.Alternate = 1;
    gpio_cfg(GPIOB, &init, PIN(1));

    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOB, &init, PIN(6));
    gpio_cfg(GPIOB, &init, PIN(7));
    HAL_GPIO_WritePin(GPIOB, PIN(7), 1);
    HAL_GPIO_WritePin(GPIOB, PIN(6), 1);

    init.Mode = GPIO_MODE_INPUT; init.Pull = GPIO_PULLDOWN; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(5));
    init.Mode = GPIO_MODE_INPUT; init.Pull = GPIO_PULLUP; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOF, &init, PIN(3));
    gpio_cfg(GPIOF, &init, PIN(0));

    init.Mode = GPIO_MODE_ANALOG; init.Pull = GPIO_NOPULL;
    gpio_cfg(GPIOA, &init, PIN(7));
    init.Mode = GPIO_MODE_ANALOG; init.Pull = GPIO_NOPULL;
    gpio_cfg(GPIOA, &init, PIN(6));
    init.Mode = GPIO_MODE_ANALOG; init.Pull = GPIO_NOPULL;
    gpio_cfg(GPIOA, &init, PIN(2));

    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(8));
    HAL_GPIO_WritePin(GPIOA, PIN(8), 0);
}

/* 08005C3C: swd_pins_off -- PA14 (SWCLK) then PA13 (SWDIO) to floating inputs before STOP. */
void swd_pins_off(void)
{
    GPIO_InitTypeDef init;
    CLEAR(init);
    init.Mode  = GPIO_MODE_INPUT;
    init.Pull  = GPIO_NOPULL;
    init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(14));
    gpio_cfg(GPIOA, &init, PIN(13));
}

/* 08005BEC: swd_pins_on -- after an EXTI wake: PA13, PA14 back to AF0 (SWDIO/SWCLK). */
void swd_pins_on(void)
{
    GPIO_InitTypeDef init;
    CLEAR(init);
    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    init.Alternate = 0;
    gpio_cfg(GPIOA, &init, PIN(13));
    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    init.Alternate = 0;
    gpio_cfg(GPIOA, &init, PIN(14));
}

/* 080011D2: busy-wait n delay units (n = 0 returns at once). */
void delay_loop(uint32_t n)
{
    while (n--)
        delay_unit();
}

/* 08006CA8: one delay unit: 44 iterations of a nop loop (~a few us at 48 MHz). */
void delay_unit(void)
{
    for (uint8_t i = 0; i < 0x2C; i++)
        __asm__ volatile("nop");
}

/* ==========================================================================================
 *  Sleep (STOP mode)
 * ========================================================================================== */

/* 0800243C: sleep_park_pins -- push-pull outputs, one at a time, driven low:
 * PB8 PB7 PB6 PB5 PB4 PB3 PB2, PA15 PA12 PA11 PA10 PA9, PA8 (driven HIGH), PA4 PA3 PA1 PA0, PF2.
 * (PF2 is NRST on this part, so the GPIO setting has no effect there.) */
void fn_0800243c(void)
{
    static const struct { GPIO_TypeDef *port; uint16_t pin; uint8_t level; } park[] = {
        { GPIOB, PIN(8), 0 }, { GPIOB, PIN(7), 0 }, { GPIOB, PIN(6), 0 }, { GPIOB, PIN(5), 0 },
        { GPIOB, PIN(4), 0 }, { GPIOB, PIN(3), 0 }, { GPIOB, PIN(2), 0 },
        { GPIOA, PIN(15), 0 }, { GPIOA, PIN(12), 0 }, { GPIOA, PIN(11), 0 }, { GPIOA, PIN(10), 0 },
        { GPIOA, PIN(9), 0 }, { GPIOA, PIN(8), 1 }, { GPIOA, PIN(4), 0 }, { GPIOA, PIN(3), 0 },
        { GPIOA, PIN(1), 0 }, { GPIOA, PIN(0), 0 },
        { GPIOF, PIN(2), 0 },
    };
    GPIO_InitTypeDef init;
    init.Mode  = GPIO_MODE_OUTPUT_PP;
    init.Pull  = GPIO_NOPULL;
    init.Speed = GPIO_SPEED_HIGH;
    for (unsigned i = 0; i < sizeof park / sizeof park[0]; i++) {
        gpio_cfg(park[i].port, &init, park[i].pin);
        HAL_GPIO_WritePin(park[i].port, park[i].pin, park[i].level);
    }
}

/* 08004DA0: sleep_wake_pins -- STOP-mode pin state and wake sources.
 *   fn_08001cdc: PA0, PF1 inputs, no pull; PA8 high;
 *   PB0, PB1 (heater PWM pins) as outputs driven high (gates off);
 *   clear stale EXTI pending lines 3, 0, 5, 2;
 *   PF3 and PF0 EXTI falling, pull-up; PA5 EXTI rising, pull-down; PA2 EXTI both edges, no pull;
 *   EXTI0_1 / EXTI2_3 / EXTI4_15 IRQs on, priority 1. */
void fn_08004da0(void)
{
    GPIO_InitTypeDef init;
    CLEAR(init);

    fn_08001cdc();
    HAL_GPIO_WritePin(GPIOA, PIN(8), 1);

    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOB, &init, PIN(0));
    HAL_GPIO_WritePin(GPIOB, PIN(0), 1);
    gpio_cfg(GPIOB, &init, PIN(1));
    HAL_GPIO_WritePin(GPIOB, PIN(1), 1);

    EXTI->PR = PIN(3);
    EXTI->PR = PIN(0);
    EXTI->PR = PIN(5);
    EXTI->PR = PIN(2);

    init.Mode = GPIO_MODE_IT_FALLING; init.Pull = GPIO_PULLUP; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOF, &init, PIN(3));
    gpio_cfg(GPIOF, &init, PIN(0));
    init.Mode = GPIO_MODE_IT_RISING; init.Pull = GPIO_PULLDOWN; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(5));
    init.Mode = GPIO_MODE_IT_RISING_FALLING; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(2));

    HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_SetPriority(EXTI0_1_IRQn, EXTI_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(EXTI2_3_IRQn);
    HAL_NVIC_SetPriority(EXTI2_3_IRQn, EXTI_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(EXTI4_15_IRQn);
    HAL_NVIC_SetPriority(EXTI4_15_IRQn, EXTI_IRQ_PRIO, 0);
}

/* 0800660C: enter_sleep -- called from the mode-0 handler; returns after a wake + full re-init.
 *  1. ADC DMA de-init, DMA clock off, DMA reset pulse; ADC de-init, ADC clock off.
 *  2. TIM16 IRQ off, de-init, clock off.
 *  3. PWM stop CH3/CH4 + PWM de-init on the never-initialised handle at 0x200007A4, TIM1 clock
 *     off (BD0053 leftover: the heater timer here is TIM3, which is left running).
 *  4. HSI 24 MHz clocks, park pins, arm wake pins, set SLP_IN_STOP, SWD pins -> inputs.
 *  5. While SLP_IN_STOP: resume SysTick, PWR clock on, PWR_CR1.VOS, LPTIM restart single-shot
 *     with ARR 102 (~0.4 s) and ARRM IRQ; STOP (low-power regulator, WFI) only if PA5 is low and
 *     PF3 and PF0 are high, else clear SLP_IN_STOP; suspend SysTick, refresh the IWDG.
 *     EXTI handlers clear SLP_IN_STOP (= real wake); an LPTIM wake does not.
 *  6. VOS off, EXTI IRQs off, board_init, clear SLP_WAKE_DONE, zero two write-only words, SWD
 *     pins back to AF0, and if g_state_f0 bit3: PA0/PF1 driven high again (fn_08001134). */
void fn_0800660c(void)
{
    HAL_DMA_DeInit(hdma_adc);
    RCC->AHBENR &= ~RCC_AHBENR_DMAEN;
    delay_loop(10);
    RCC->AHBRSTR |= RCC_AHBRSTR_DMARST;
    RCC->AHBRSTR &= ~RCC_AHBRSTR_DMARST;
    HAL_ADC_DeInit(hadc);
    RCC->APBENR2 &= ~RCC_APBENR2_ADCEN;

    HAL_NVIC_DisableIRQ(TIM16_IRQn);
    fn_080045e4((void *)HTIM16);                       /* HAL_TIM_Base_DeInit */
    RCC->APBENR2 &= ~RCC_APBENR2_TIM16EN;

    HAL_TIM_PWM_Stop(HTIM1_, TIM_CHANNEL_3);
    HAL_TIM_PWM_Stop(HTIM1_, TIM_CHANNEL_4);
    fn_08004990(HTIM1_);                               /* HAL_TIM_PWM_DeInit */
    RCC->APBENR2 &= ~RCC_APBENR2_TIM1EN;

    SystemClock_Config_sleep();
    fn_0800243c();
    fn_08004da0();
    g_sleep_flags |= SLP_IN_STOP;
    swd_pins_off();

    while (FW_U8(0x200000E4) & SLP_IN_STOP) {
        HAL_ResumeTick();
        rcc_enable(&RCC->APBENR1, RCC_APBENR1_PWREN);
        PWR->CR1 |= PWR_CR1_VOS;
        LPTIM1->CR &= ~LPTIM_CR_ENABLE;
        LPTIM1->CR |= LPTIM_CR_ENABLE;
        delay_loop(10);
        LPTIM1->CR |= LPTIM_CR_SNGSTRT;
        LPTIM1->IER |= LPTIM_IER_ARRMIE;
        LPTIM1->ARR = LPTIM_WAKE_ARR;
        if (HAL_GPIO_ReadPin(GPIOA, PIN(5)) == 0 && HAL_GPIO_ReadPin(GPIOF, PIN(3)) == 1 &&
            HAL_GPIO_ReadPin(GPIOF, PIN(0)) == 1)
            HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI);
        else
            g_sleep_flags &= ~SLP_IN_STOP;
        HAL_SuspendTick();
        if (HAL_IWDG_Refresh((void *)HIWDG) != HAL_OK)
            Error_Handler();
    }

    PWR->CR1 &= ~PWR_CR1_VOS;
    HAL_NVIC_DisableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_DisableIRQ(EXTI2_3_IRQn);
    HAL_NVIC_DisableIRQ(EXTI4_15_IRQn);
    board_init();
    g_sleep_flags &= ~SLP_WAKE_DONE;
    g_sleep_e0 = 0;
    g_sleep_1ac = 0;
    swd_pins_on();
    if (FW_U8(0x200000F0) & 0x08)
        fn_08001134();
}

/* ==========================================================================================
 *  TIM MSP and the dead TIM1-CH2 DMA LED driver
 * ========================================================================================== */

/* 08004670: HAL_TIM_Base_MspInit. Only acts for the LED-strip handle at 0x20000BC8 (compared by
 * handle address); called from HAL_TIM_Base_Init for htim16 it does nothing. */
void fn_08004670(void *htim)
{
    if (htim == (void *)HTIM_WS)
        fn_08006d58(htim);
}

/* 08006D58: LED-strip DMA set-up: DMA and SYSCFG clocks on; DMA1 channel 2, memory -> TIM CCR,
 * memory byte / peripheral half-word, memory increment, circular, very high priority, request
 * TIM1_CH2 (SYSCFG_CFGR3); linked as htim->hdma[CC2]. Unreachable in this image. */
void fn_08006d58(void *htim)
{
    volatile TIM_HandleHead *h = htim;
    rcc_enable(&RCC->AHBENR, RCC_AHBENR_DMAEN);
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_SYSCFGEN);
    HDMA_WS->Instance            = DMA1_Channel2;
    HDMA_WS->Direction           = DMA_MEMORY_TO_PERIPH;
    HDMA_WS->PeriphInc           = 0;
    HDMA_WS->MemInc              = DMA_MINC_ENABLE;
    HDMA_WS->PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    HDMA_WS->MemDataAlignment    = DMA_MDATAALIGN_BYTE;
    HDMA_WS->Mode                = DMA_CIRCULAR;
    HDMA_WS->Priority            = DMA_PRIORITY_VERY_HIGH;
    fn_08002f64((void *)HDMA_WS, DMA_CHANNEL_MAP_TIM1_CH2);   /* HAL_DMA_ChannelMap */
    h->hdma[2] = (void *)HDMA_WS;
    HDMA_WS->Parent = htim;
    HAL_DMA_Init(h->hdma[2]);
}

/* 08004A1C: HAL_TIM_PWM_PulseFinishedCallback: for the LED-strip handle, CCR2 = 0 and stop the
 * CH2 PWM DMA (end of a frame). Never fires here (the handle is never initialised). */
void fn_08004a1c(void *htim)
{
    if (htim == (void *)HTIM_WS) {
        HTIM_WS->Instance->CCR2 = 0;
        fn_08004b44((void *)HTIM_WS, TIM_CHANNEL_2);   /* HAL_TIM_PWM_Stop_DMA */
    }
}

/* ==========================================================================================
 *  Interrupt handlers
 * ========================================================================================== */

/* 08006602: SysTick: HAL ms tick only. */
void SysTick_Handler(void)
{
    HAL_IncTick();
}

/* 0800682C: TIM16 update -> HAL_TIM_IRQHandler -> fn_08004c50. */
void TIM16_IRQHandler(void)
{
    HAL_TIM_IRQHandler((void *)HTIM16);
}

/* 08001D14: EXTI lines 0-1: line 0 = PF0 wake. Ends the STOP loop. */
void EXTI0_1_IRQHandler(void)
{
    g_sleep_flags &= ~SLP_IN_STOP;
    HAL_GPIO_EXTI_IRQHandler(PIN(0));
}

/* 08001D30: EXTI lines 2-3: line 2 = PA2 (both edges), line 3 = PF3 (falling). */
void EXTI2_3_IRQHandler(void)
{
    g_sleep_flags &= ~SLP_IN_STOP;
    HAL_GPIO_EXTI_IRQHandler(PIN(2));
    HAL_GPIO_EXTI_IRQHandler(PIN(3));
}

/* 08001D50: EXTI lines 4-15: line 5 = PA5 (puff, rising). */
void EXTI4_15_IRQHandler(void)
{
    g_sleep_flags &= ~SLP_IN_STOP;
    HAL_GPIO_EXTI_IRQHandler(PIN(5));
}

/* 08001188: DMA1 channel 1 (ADC) -> HAL_DMA_IRQHandler(hadc.DMA_Handle). The IRQ is disabled
 * in app_main, so this does not run. */
void DMA1_Channel1_IRQHandler(void)
{
    HAL_DMA_IRQHandler((void *)HADC_DMA_HANDLE);
}

/* 08001198: DMA1 channels 2-3 -> HAL_DMA_IRQHandler(htim_ws.hdma[CC2]) (dead LED-strip DMA). */
void DMA1_Channel2_3_IRQHandler(void)
{
    HAL_DMA_IRQHandler(HTIM_WS->hdma[2]);
}

/* 080004F8: ADC -> HAL_ADC_IRQHandler(hadc). */
void ADC_COMP_IRQHandler(void)
{
    HAL_ADC_IRQHandler(hadc);
}

/* 08004D34: LPTIM1 -> HAL_LPTIM_IRQHandler(hlptim) (clears ARRM; only purpose: wake from STOP). */
void LPTIM1_IRQHandler(void)
{
    HAL_LPTIM_IRQHandler((void *)HLPTIM);
}

/* 08005BDC: RTC -> HAL RTC IRQ handler on hrtc. The RTC is never initialised (dead). */
void RTC_IRQHandler(void)
{
    HAL_RTC_IRQHandler_(hrtc);
}
