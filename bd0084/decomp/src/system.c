/*
 * system.c -- reset entry, app_main superloop, clocks, board bring-up (GPIO, RGB-LED pins,
 * display-bus pins), watchdog, LPTIM wake timer, STOP-mode sleep/wake, the interrupt handlers.
 * Notes: tools/notes_system.md.
 *
 * (The REPLACES list must stay on one line: the Makefile reads it with sed.)
 */
/* REPLACES: main fn_08007a98 fn_08007104 fn_08005c50 fn_08006574 fn_0800688c fn_08007148 fn_08002730 fn_08004e2c fn_080067fc fn_080068d0 SystemClock_Config SystemClock_Config_sleep tim16_init iwdg_init lptim_init reset_cause_capture swd_pins_on swd_pins_off delay_loop delay_unit SysTick_Handler TIM16_IRQHandler EXTI0_1_IRQHandler EXTI2_3_IRQHandler EXTI4_15_IRQHandler DMA1_Channel1_IRQHandler ADC_COMP_IRQHandler LPTIM1_IRQHandler RTC_IRQHandler */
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
#define TIM_CHANNEL_3            0x08u
#define TIM_CHANNEL_4            0x0Cu
#define GPIO_SPEED_HIGH          2u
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

/* push-pull output, then drive it to 'level' (used by the sleep pin set-ups) */
static inline void gpio_out(GPIO_TypeDef *port, GPIO_InitTypeDef *init, uint32_t pin, uint32_t level)
{
    gpio_cfg(port, init, pin);
    HAL_GPIO_WritePin(port, pin, level);
}

/* ==========================================================================================
 *  Reset entry and superloop
 * ========================================================================================== */

/* 08000438: entered from __main after scatter-load. Copies the 48-entry vector table from
 * 0x08000000 to SRAM 0x20000000, points VTOR there, runs app_main (never returns). */
int main(void)
{
    const volatile uint32_t *flash_vectors = (const volatile uint32_t *)0x08000000;
    volatile uint32_t *sram_vectors = (volatile uint32_t *)0x20000000;
    for (uint8_t i = 0; i < 48; i++)
        sram_vectors[i] = flash_vectors[i];
    SCB->VTOR = 0x20000000;
    fn_08007a98();
}

/* 08007A98: app_main.
 * Boot: HAL_Init, board_init, 20 delay units, cumulative counter from the config page, DMA1 ch1
 * IRQ off, state defaults, heaters 0 %, both RGB LEDs dark (PA4/PA3/PA1 low = LED 1 off,
 * PA10/PA9/PA8 high = LED 2 off), then 10 battery samples keeping the highest %, more defaults,
 * PLS916H init and blank frame. Mode starts at 2.
 * Loop: dispatch on g_mode (0/1/2); on FL_VDD_SAMPLE (every 1 ms) store a vdd_mv() sample, every
 * 8 samples average them into g_vdd_mv, then fn_08006244; on FL_TICK_20MS refresh the IWDG and,
 * in mode 0 with g_0164 != 4, run fn_08000ae4(1). */
void fn_08007a98(void)
{
    HAL_Init();
    fn_08007104();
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
    HAL_GPIO_WritePin(GPIOA, PIN(4), 0);
    HAL_GPIO_WritePin(GPIOA, PIN(3), 0);
    HAL_GPIO_WritePin(GPIOA, PIN(1), 0);
    HAL_GPIO_WritePin(GPIOA, PIN(10), 1);
    HAL_GPIO_WritePin(GPIOA, PIN(9), 1);
    HAL_GPIO_WritePin(GPIOA, PIN(8), 1);
    g_boot_i = 0;
    while (g_boot_i < BOOT_BATT_SAMPLES) {
        delay_loop(20);
        g_vdd_mv = vdd_mv();
        g_batt_pct_now = fn_08000abc((uint16_t)g_vdd_mv);
        if (g_batt_pct_now > g_batt_pct_max)
            g_batt_pct_max = g_batt_pct_now;
        g_boot_i++;
    }
    g_boot_i = 0;
    g_011a = 0;
    g_vdd_idx = 0;
    g_f6 = 0;
    g_0128 = 7000;
    g_0130 = 36000;
    g_pls_021e = 0;
    g_state_e8 &= ~0x08u;
    pls_init();
    pls_fill(0);
    g_state_f0 |= 0x08;

    for (;;) {
        switch (g_mode) {
        case 0: fn_08006a00(); break;
        case 1: fn_08005510(); break;
        case 2: fn_080020c0(); break;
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
            fn_08006244();
        }
        if (g_flags & FL_TICK_20MS) {
            g_flags &= ~FL_TICK_20MS;
            HAL_IWDG_Refresh((void *)HIWDG);
            if (g_0164 != 4 && g_mode == 0)
                fn_08000ae4(1);
        }
    }
}

/* ==========================================================================================
 *  Board bring-up
 * ========================================================================================== */

/* 08007104: board_init -- full peripheral bring-up; also re-run after every wake from STOP. */
void fn_08007104(void)
{
    reset_cause_capture();
    SystemClock_Config();
    iwdg_init();
    fn_08005c50();          /* gpio_init */
    delay_loop(200);
    fn_08000ab8();          /* empty stub */
    fn_08006988();          /* TIM1 10 kHz time base (LED soft-PWM / display scan) */
    fn_0800688c();          /* RGB LED pins */
    fn_08007590();          /* TIM3 PWM (heaters) */
    tim16_init();
    fn_0800046c();          /* ADC + DMA */
    lptim_init();
    fn_08006574();          /* display bus pins */
}

/* 080026F0: keep RCC_CSR[31:24] (reset flags) in g_reset_cause, then clear them (RMVF). */
void reset_cause_capture(void)
{
    g_reset_cause = 0;
    g_reset_cause = RCC->CSR & 0xFF000000u;
    RCC->CSR |= RCC_CSR_RMVF;
}

/* 08006FA8: HSI 24 MHz (factory trim) -> PLL x2 -> SYSCLK 48 MHz, AHB/APB /1, 1 wait state;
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

/* 08007088: sleep clocks: SYSCLK to HSI 24 MHz, then oscillators with the PLL off (LSI on). */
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

/* 08004D94: IWDG, LSI / 32 = 1024 Hz, reload 4000 -> ~3.9 s (same in run and sleep). */
void iwdg_init(void)
{
    HIWDG->Instance  = IWDG;
    HIWDG->Prescaler = IWDG_PRESCALER_32;
    HIWDG->Reload    = IWDG_RELOAD;
    if (HAL_IWDG_Init((void *)HIWDG) != HAL_OK)
        Error_Handler();
}

/* 08004DD0: LPTIM1 clock on, LSI / 128 = 256 Hz, IRQ priority 1 and enabled. Period and start
 * are set per STOP cycle in fn_08007148. */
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

/* 08007378: TIM16 time base 48 MHz / 48 / 1000 -> update IRQ every 1.001 ms, priority 3. */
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
    if (fn_080047f0((void *)HTIM16) != HAL_OK)          /* HAL_TIM_Base_Init */
        Error_Handler();
    HAL_NVIC_SetPriority(TIM16_IRQn, TIM16_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(TIM16_IRQn);
    if (HAL_TIM_Base_Start_IT((void *)HTIM16) != HAL_OK)
        Error_Handler();
}

/* 08005C50: gpio_init -- GPIOA/B/F and ADC clocks on, then:
 *   PB0 AF1 TIM3_CH3, PB1 AF1 TIM3_CH4 (heater PWM)
 *   PA5 input pull-down (puff sensor, active high)
 *   PF3, PF0 inputs pull-up (active-low inputs; STOP is refused while either is low)
 *   PA7, PA6, PA2 analog (ADC ch7, ch6, ch2)
 * Unlike BD0085 there is no PB6/PB7 output set-up and no PA8 output here (PB6 is a display-bus
 * line set up by fn_08006574, PA8 is an RGB LED cathode set up by fn_0800688c).
 * The init struct is reused, so unset fields keep the previous call's values (as in stock). */
void fn_08005c50(void)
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
}

/* 0800688C: rgb_led_pins_init -- PA1 PA3 PA4 PA8 PA9 PA10 push-pull outputs (one HAL call), then
 * LED 1 duties (0x20000782..784) = 0 and LED 2 duties (0x20000785..787) = 0. The TIM1 10 kHz ISR
 * soft-PWMs LED 1 on PA4/PA3/PA1 (active high) and LED 2 on PA10/PA9/PA8 (active low). */
void fn_0800688c(void)
{
    GPIO_InitTypeDef init;
    CLEAR(init);
    init.Pin   = PIN(1) | PIN(3) | PIN(4) | PIN(8) | PIN(9) | PIN(10);
    init.Mode  = GPIO_MODE_OUTPUT_PP;
    init.Speed = GPIO_SPEED_HIGH;
    init.Pull  = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &init);
    fn_080054f4(0, 0, 0);
    fn_08006120(0, 0, 0);
}

/* 08006574: disp_pins_init -- collect the display-bus pins from the flash table (PA15, PB3, PB4,
 * PB5, PB6) into a GPIOA and a GPIOB mask (0x20000774 / 0x20000776), then fn_0800651c floats
 * them (inputs, no pull, ODR 0). */
void fn_08006574(void)
{
    g_disp_mask_a = 0;
    g_disp_mask_b = 0;
    for (uint8_t i = 0; i < DISP_PIN_COUNT; i++) {
        if (DISP_PINS[i].port == GPIOA)
            g_disp_mask_a |= DISP_PINS[i].pin;
        else if (DISP_PINS[i].port == GPIOB)
            g_disp_mask_b |= DISP_PINS[i].pin;
    }
    fn_0800651c();
}

/* 08005F0C: swd_pins_off -- PA14 (SWCLK) then PA13 (SWDIO) to floating inputs before STOP. */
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

/* 08005EBC: swd_pins_on -- after an EXTI wake: PA13, PA14 back to AF0 (SWDIO/SWCLK). */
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

/* 080011EA: busy-wait n delay units (n = 0 returns at once). */
void delay_loop(uint32_t n)
{
    while (n--)
        delay_unit();
}

/* 08007980: one delay unit: 44 iterations of a nop loop (~a few us at 48 MHz). */
void delay_unit(void)
{
    for (uint8_t i = 0; i < 0x2C; i++)
        __asm__ volatile("nop");
}

/* ==========================================================================================
 *  Sleep (STOP mode)
 * ========================================================================================== */

/* 08002730: sleep_park_pins -- push-pull outputs, one at a time:
 * PB8 PB7 PB2 low; PA12 PA11 low; PA10 PA9 PA8 high (LED 2 off); PA4 PA3 PA1 low (LED 1 off);
 * LED duties zeroed; PA0 low; PF2 low (NRST on this part: no effect).
 * The display-bus pins (PA15, PB3..PB6) are not parked here (fn_080067fc pulls them down). */
void fn_08002730(void)
{
    GPIO_InitTypeDef init;
    init.Mode  = GPIO_MODE_OUTPUT_PP;
    init.Pull  = GPIO_NOPULL;
    init.Speed = GPIO_SPEED_HIGH;
    gpio_out(GPIOB, &init, PIN(8), 0);
    gpio_out(GPIOB, &init, PIN(7), 0);
    gpio_out(GPIOB, &init, PIN(2), 0);
    gpio_out(GPIOA, &init, PIN(12), 0);
    gpio_out(GPIOA, &init, PIN(11), 0);
    gpio_out(GPIOA, &init, PIN(10), 1);
    gpio_out(GPIOA, &init, PIN(9), 1);
    gpio_out(GPIOA, &init, PIN(8), 1);
    gpio_out(GPIOA, &init, PIN(4), 0);
    gpio_out(GPIOA, &init, PIN(3), 0);
    gpio_out(GPIOA, &init, PIN(1), 0);
    fn_080054f4(0, 0, 0);
    fn_08006120(0, 0, 0);
    gpio_out(GPIOA, &init, PIN(0), 0);
    gpio_out(GPIOF, &init, PIN(2), 0);
}

/* 080068D0: sleep_rgb_led_pins_off -- PA4 PA3 PA1 outputs low, PA10 PA9 PA8 outputs high
 * (both RGB LEDs dark). */
void fn_080068d0(void)
{
    GPIO_InitTypeDef init;
    init.Mode  = GPIO_MODE_OUTPUT_PP;
    init.Pull  = GPIO_NOPULL;
    init.Speed = GPIO_SPEED_HIGH;
    gpio_out(GPIOA, &init, PIN(4), 0);
    gpio_out(GPIOA, &init, PIN(3), 0);
    gpio_out(GPIOA, &init, PIN(1), 0);
    gpio_out(GPIOA, &init, PIN(10), 1);
    gpio_out(GPIOA, &init, PIN(9), 1);
    gpio_out(GPIOA, &init, PIN(8), 1);
}

/* 080067FC: sleep_disp_pins_pulldown -- display-bus pins (masks from fn_08006574) to inputs with
 * pull-down, GPIOA group then GPIOB group. */
void fn_080067fc(void)
{
    GPIO_InitTypeDef init;
    CLEAR(init);
    init.Mode = GPIO_MODE_INPUT;
    init.Pull = GPIO_PULLDOWN;
    gpio_cfg(GPIOA, &init, g_disp_mask_a);
    gpio_cfg(GPIOB, &init, g_disp_mask_b);
}

/* 08004E2C: sleep_wake_pins -- STOP-mode pin state and wake sources.
 *   fn_08002030: PA0, PF1 inputs, no pull;
 *   PB0, PB1 (heater PWM pins) as outputs driven high (gates off);
 *   clear stale EXTI pending lines 3, 0, 5, 2;
 *   PF3 and PF0 EXTI falling, pull-up; PA5 EXTI rising, pull-down;
 *   RGB LED pins dark (fn_080068d0), display-bus pins pulled down (fn_080067fc);
 *   PA2 EXTI both edges, no pull;
 *   EXTI0_1 / EXTI2_3 / EXTI4_15 IRQs on, priority 1. */
void fn_08004e2c(void)
{
    GPIO_InitTypeDef init;
    CLEAR(init);

    fn_08002030();

    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_out(GPIOB, &init, PIN(0), 1);
    gpio_out(GPIOB, &init, PIN(1), 1);

    EXTI->PR = PIN(3);
    EXTI->PR = PIN(0);
    EXTI->PR = PIN(5);
    EXTI->PR = PIN(2);

    init.Mode = GPIO_MODE_IT_FALLING; init.Pull = GPIO_PULLUP; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOF, &init, PIN(3));
    gpio_cfg(GPIOF, &init, PIN(0));
    init.Mode = GPIO_MODE_IT_RISING; init.Pull = GPIO_PULLDOWN; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(5));

    fn_080068d0();
    fn_080067fc();

    init.Mode = GPIO_MODE_IT_RISING_FALLING; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(2));

    HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_SetPriority(EXTI0_1_IRQn, EXTI_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(EXTI2_3_IRQn);
    HAL_NVIC_SetPriority(EXTI2_3_IRQn, EXTI_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(EXTI4_15_IRQn);
    HAL_NVIC_SetPriority(EXTI4_15_IRQn, EXTI_IRQ_PRIO, 0);
}

/* 08007148: enter_sleep -- called from the mode-0 handler; returns after a wake + full re-init.
 *  1. ADC DMA de-init, DMA clock off, DMA reset pulse; ADC de-init, ADC clock off.
 *  2. TIM16 IRQ off, de-init, clock off.
 *  3. PWM stop CH3/CH4 + PWM de-init on the never-initialised handle at 0x200007C8, then TIM1
 *     clock off (this stops the real TIM1 10 kHz interrupt; its handle 0x20000C38 is untouched).
 *  4. HSI 24 MHz clocks, park pins, arm wake pins, set SLP_IN_STOP, SWD pins -> inputs.
 *  5. While SLP_IN_STOP: resume SysTick, PWR clock on, PWR_CR1.VOS, LPTIM restart single-shot
 *     with ARR 102 (~0.4 s) and ARRM IRQ; STOP (low-power regulator, WFI) only if PA5 is low and
 *     PF3 and PF0 are high, else clear SLP_IN_STOP; suspend SysTick, refresh the IWDG.
 *  6. VOS off, EXTI IRQs off, board_init, clear SLP_WAKE_DONE, zero two write-only words, SWD
 *     pins back to AF0, and if g_state_f0 bit3: PA0/PF1 driven high again (fn_0800115c). */
void fn_08007148(void)
{
    HAL_DMA_DeInit(hdma_adc);
    RCC->AHBENR &= ~RCC_AHBENR_DMAEN;
    delay_loop(10);
    RCC->AHBRSTR |= RCC_AHBRSTR_DMARST;
    RCC->AHBRSTR &= ~RCC_AHBRSTR_DMARST;
    HAL_ADC_DeInit(hadc);
    RCC->APBENR2 &= ~RCC_APBENR2_ADCEN;

    HAL_NVIC_DisableIRQ(TIM16_IRQn);
    fn_080047a0((void *)HTIM16);                       /* HAL_TIM_Base_DeInit */
    RCC->APBENR2 &= ~RCC_APBENR2_TIM16EN;

    HAL_TIM_PWM_Stop(HTIM_UNUSED, TIM_CHANNEL_3);
    HAL_TIM_PWM_Stop(HTIM_UNUSED, TIM_CHANNEL_4);
    fn_08004b34(HTIM_UNUSED);                          /* HAL_TIM_PWM_DeInit */
    RCC->APBENR2 &= ~RCC_APBENR2_TIM1EN;

    SystemClock_Config_sleep();
    fn_08002730();
    fn_08004e2c();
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
    fn_08007104();
    g_sleep_flags &= ~SLP_WAKE_DONE;
    g_sleep_e0 = 0;
    g_sleep_1b0 = 0;
    swd_pins_on();
    if (FW_U8(0x200000F0) & 0x08)
        fn_0800115c();
}

/* ==========================================================================================
 *  Interrupt handlers
 * ========================================================================================== */

/* 0800713E: SysTick: HAL ms tick only. */
void SysTick_Handler(void)
{
    HAL_IncTick();
}

/* 08007368: TIM16 update -> HAL_TIM_IRQHandler -> fn_08004ccc (1 ms callback). */
void TIM16_IRQHandler(void)
{
    HAL_TIM_IRQHandler((void *)HTIM16);
}

/* 08002068: EXTI lines 0-1: line 0 = PF0 wake. Ends the STOP loop. */
void EXTI0_1_IRQHandler(void)
{
    g_sleep_flags &= ~SLP_IN_STOP;
    HAL_GPIO_EXTI_IRQHandler(PIN(0));
}

/* 08002084: EXTI lines 2-3: line 2 = PA2 (both edges), line 3 = PF3 (falling). */
void EXTI2_3_IRQHandler(void)
{
    g_sleep_flags &= ~SLP_IN_STOP;
    HAL_GPIO_EXTI_IRQHandler(PIN(2));
    HAL_GPIO_EXTI_IRQHandler(PIN(3));
}

/* 080020A4: EXTI lines 4-15: line 5 = PA5 (puff, rising). */
void EXTI4_15_IRQHandler(void)
{
    g_sleep_flags &= ~SLP_IN_STOP;
    HAL_GPIO_EXTI_IRQHandler(PIN(5));
}

/* 080011B0: DMA1 channel 1 (ADC) -> HAL_DMA_IRQHandler(hadc.DMA_Handle). The IRQ is disabled
 * in app_main, so this does not run. */
void DMA1_Channel1_IRQHandler(void)
{
    HAL_DMA_IRQHandler((void *)HADC_DMA_HANDLE);
}

/* 0800073C: ADC -> HAL_ADC_IRQHandler(hadc). */
void ADC_COMP_IRQHandler(void)
{
    HAL_ADC_IRQHandler(hadc);
}

/* 08004DC0: LPTIM1 -> HAL_LPTIM_IRQHandler(hlptim) (clears ARRM; only purpose: wake from STOP). */
void LPTIM1_IRQHandler(void)
{
    HAL_LPTIM_IRQHandler((void *)HLPTIM);
}

/* 08005E4C: RTC -> HAL RTC IRQ handler on hrtc. The RTC is never initialised (dead). */
void RTC_IRQHandler(void)
{
    HAL_RTC_IRQHandler_(hrtc);
}
