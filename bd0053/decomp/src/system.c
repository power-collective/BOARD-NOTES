/*
 * system.c -- reset entry, clocks, board bring-up, the 1 kHz TIM16 tick, watchdog, LPTIM wake
 * timer, STOP-mode sleep/wake and the small interrupt handlers / empty HAL weak callbacks.
 *
 * (The REPLACES list must stay on one line: the Makefile reads it with sed.)
 */
/* REPLACES: main board_init enter_sleep gpio_init sleep_park_pins sleep_wake_pins swd_pins_off swd_pins_on tim16_init HAL_TIM_PeriodElapsedCallback iwdg_init lptim_init board_init_stub EXTI0_1_IRQHandler EXTI2_3_IRQHandler EXTI4_15_IRQHandler HAL_GPIO_EXTI_Callback HAL_LPTIM_AutoReloadMatchCallback HAL_LPTIM_MspInit HAL_MspInit HAL_RTCEx_RTCEventCallback HAL_RTCEx_RTCEventErrorCallback HAL_RTC_AlarmAEventCallback SysTick_Handler reset_cause_capture SystemClock_Config SystemClock_Config_sleep */
/*
 * ==========================================================================================
 *  TIMING AND POWER OVERVIEW (BD0053_v05)
 * ==========================================================================================
 *
 *  Clocks: HSI 24 MHz (factory trim word at 0x1FFF0F10) -> PLL x2 -> SYSCLK = HCLK = PCLK =
 *  48 MHz, 1 flash wait state. LSI (~32.768 kHz) on, selected as LPTIM clock. (Older notes
 *  said 24 MHz: that is only the HSI input; TIM16 PSC 47 -> 1 MHz confirms 48 MHz.)
 *
 *  Time base: SysTick (HAL tick, 1 ms) only feeds uwTick. The application tick is TIM16:
 *  48 MHz / (47+1) = 1 MHz, ARR = 1000 -> update every 1.001 ms; HAL_TIM_PeriodElapsedCallback
 *  sets g_flags bit0 (every tick), bit5 (every tick, ADC sample due) and bit6 (every 20 ticks),
 *  and runs the PA3 puff timer.
 *
 *  Watchdog: IWDG, LSI / 32 = 1024 Hz, reload 4000 -> ~3.9 s. It is NOT re-programmed for
 *  sleep; instead LPTIM wakes the core every ~0.4 s during STOP to refresh it.
 *
 *  Sleep (enter_sleep): DMA/ADC/TIM16/TIM1 off, clocks to HSI 24 MHz (PLL off), pins parked,
 *  wake pins armed (PF0 falling = button, PA3 rising = puff sensor, PA2 both edges = switch
 *  line), SWD pins turned into floating inputs. Then a loop: arm LPTIM single-shot
 *  (LSI/128 = 256 Hz, ARR 102 -> ~0.4 s), STOP with low-power regulator (only if PA3 is low
 *  and PF0 is high, else leave at once), refresh the IWDG. Any EXTI interrupt clears
 *  ram_0e4 bit4 and so ends the loop; an LPTIM wake does not. After the loop: full board
 *  re-init (board_init) and SWD pins back to AF0.
 * ==========================================================================================
 */
#include "fw.h"

/* ---- HAL structures (Puya PY32F0 HAL layouts) -------------------------------------------- */
typedef struct {
    uint32_t OscillatorType;        /* 0x00 */
    uint32_t HSEState;              /* 0x04 */
    uint32_t HSEFreq;               /* 0x08 */
    uint32_t LSEState;              /* 0x0C */
    uint32_t LSEDriver;             /* 0x10 */
    uint32_t HSIState;              /* 0x14 */
    uint32_t HSIDiv;                /* 0x18 */
    uint32_t HSICalibrationValue;   /* 0x1C: trim | frequency select */
    uint32_t LSIState;              /* 0x20 */
    uint32_t PLLState;              /* 0x24 */
    uint32_t PLLSource;             /* 0x28 */
} RCC_OscInitTypeDef;

typedef struct {
    uint32_t ClockType;
    uint32_t SYSCLKSource;
    uint32_t AHBCLKDivider;
    uint32_t APB1CLKDivider;
} RCC_ClkInitTypeDef;

typedef struct {
    uint32_t PeriphClockSelection;  /* 0x00 */
    uint32_t reserved[3];           /* 0x04..0x0C: other peripherals' sources, unused */
    uint32_t LptimClockSelection;   /* 0x10 */
    uint32_t reserved2;             /* 0x14 */
} RCC_PeriphCLKInitTypeDef;

typedef struct {                    /* hiwdg at 0x2000035C */
    IWDG_TypeDef *Instance;
    uint32_t Prescaler;
    uint32_t Reload;
} IWDG_HandleTypeDef;

typedef struct {                    /* hlptim at 0x2000064C (first part) */
    LPTIM_TypeDef *Instance;
    uint32_t Prescaler;
    uint32_t UpdateMode;
} LPTIM_HandleHead;

typedef struct {                    /* htim16 at 0x20000224 (Instance + TIM_Base_InitTypeDef) */
    TIM_TypeDef *Instance;          /* 0x00 */
    uint32_t Prescaler;             /* 0x04 */
    uint32_t CounterMode;           /* 0x08 */
    uint32_t Period;                /* 0x0C */
    uint32_t ClockDivision;         /* 0x10 */
    uint32_t RepetitionCounter;     /* 0x14 */
    uint32_t AutoReloadPreload;     /* 0x18 */
} TIM_HandleHead;

#define HIWDG    ((volatile IWDG_HandleTypeDef *)FW_hiwdg)
#define HLPTIM   ((volatile LPTIM_HandleHead *)FW_hlptim)
#define HTIM16   ((volatile TIM_HandleHead *)FW_htim16)

/* HAL constants (values as in the Puya HAL) */
#define RCC_OSCILLATORTYPE_HSI   0x02u
#define RCC_OSCILLATORTYPE_LSI   0x08u
#define RCC_HSI_ON               0x100u
#define RCC_HSICALIBRATION_24MHZ 0x8000u     /* HSI frequency select field = 24 MHz */
#define RCC_LSI_ON               1u
#define RCC_PLL_OFF              1u
#define RCC_PLL_ON               2u
#define RCC_PLLSOURCE_HSI        0u
#define RCC_CLOCKTYPE_ALL        7u          /* SYSCLK | HCLK | PCLK1 */
#define RCC_SYSCLKSOURCE_HSI     0u
#define RCC_SYSCLKSOURCE_PLL     2u
#define FLASH_LATENCY_1          1u
#define RCC_PERIPHCLK_LPTIM      0x200u
#define RCC_LPTIMCLKSOURCE_LSI   0x40000u    /* CCIPR.LPTIMSEL = LSI */
#define IWDG_PRESCALER_32        3u
#define LPTIM_PRESCALER_DIV128   0xE00u
#define LPTIM_UPDATE_IMMEDIATE   0u
#define PWR_LOWPOWERREGULATOR_ON 0x4000u     /* PWR_CR1.LPR */
#define PWR_STOPENTRY_WFI        1u
#define TIM_CHANNEL_3            0x08u
#define TIM_CHANNEL_4            0x0Cu
#define GPIO_MODE_IT_RISING_FALLING 0x10310000u
#define GPIO_SPEED_HIGH          2u
#define HSI_TRIM_24MHZ  (*(const volatile uint16_t *)0x1FFF0F10)   /* factory trim word */

#define PIN(n)  (1u << (n))

/* ---- board values -------------------------------------------------------------------------- */
#define IWDG_RELOAD_RUN      4000u   /* 4000 / (32.768 kHz / 32) = ~3.9 s */
#define TIM16_PRESCALER      47u     /* 48 MHz / 48 = 1 MHz */
#define TIM16_PERIOD         1000u   /* ARR = 1000 -> 1001 us per update (~1 kHz) */
#define TIM16_IRQ_PRIO       3u
#define LPTIM_IRQ_PRIO       1u
#define EXTI_IRQ_PRIO        1u
#define LPTIM_WAKE_ARR       0x66u   /* 102 counts @ LSI/128 = 256 Hz -> ~0.4 s */
#define UI_TICK_DIV          20u     /* g_flags bit6 every 20 TIM16 ticks (~20 ms) */
#define PUFF_MS_MAX          65000u  /* g_puff_ms saturates here */

/* g_flags (0x200000CC) bits set by the TIM16 callback */
#define FL_TICK_1MS     0x01u
#define FL_ADC_SAMPLE   0x20u
#define FL_TICK_20MS    0x40u
/* ram_0e4 (0x200000E4): sleep/wake flags */
#define SLP_WAKE_DONE   0x08u   /* cleared after every wake (nothing else touches it) */
#define SLP_IN_STOP     0x10u   /* set before the STOP loop; cleared by any EXTI IRQ = wake */
/* ram_0e8 (0x200000E8) */
#define E8_COUNT_10C    0x04u   /* TIM16 callback counts ram_10c while set */

/* still in asm (declared in fw.h): adc_init ADC+DMA init, heater_tim1_init TIM1 PWM init
 * (CH2 PB3 / CH4 PA11, 48 MHz/48/500 = 2 kHz), chg_prog_release PF1 input no pull. */

/* HAL-style clock enable: set the bit, then read it back (the read is the delay the RM asks
 * for after enabling a peripheral clock; keeping it keeps the bus accesses identical). */
static inline void rcc_enable(volatile uint32_t *reg, uint32_t bit)
{
    *reg |= bit;
    (void)(*reg & bit);
}

/* zero a HAL init struct with the ARMCC runtime helper, as the stock code does */
#define CLEAR(x)  __aeabi_memclr(&(x), sizeof(x))

static inline void gpio_cfg(GPIO_TypeDef *port, GPIO_InitTypeDef *init, uint32_t pin)
{
    init->Pin = pin;
    HAL_GPIO_Init(port, init);
}

/* ==========================================================================================
 *  Reset entry
 * ========================================================================================== */

extern const uint32_t __app_vectors[48];   /* 0x08000000: the stock vector table (fw.S) */

/* 080001F0: entered from the ARMCC __main after scatter-load. Copies the 48-entry vector table
 * to SRAM 0x20000000 and points VTOR there (no bootloader on this board, so this is just a
 * habit of the vendor code; nothing patches the SRAM copy), then runs app_main(), which
 * never returns. */
int main(void)
{
    uint32_t *sram_vectors = (uint32_t *)0x20000000;
    for (uint8_t i = 0; i < 48; i++)
        sram_vectors[i] = __app_vectors[i];
    SCB->VTOR = 0x20000000;
    app_main();
    return 0;
}

/* ==========================================================================================
 *  Board bring-up
 * ========================================================================================== */

/* 0800613C: board_init -- full peripheral bring-up; also re-run after every wake from STOP
 * (so reset_cause_capture() runs again then; it reads 0 because the flags were cleared). */
void board_init(void)
{
    reset_cause_capture();
    SystemClock_Config();
    iwdg_init();                  /* IWDG ~3.9 s */
    gpio_init();                  /* GPIO */
    delay_loop(200);
    board_init_stub();                  /* empty */
    heater_tim1_init();                  /* TIM1 PWM */
    tim16_init();                  /* TIM16 1 kHz tick */
    adc_init();                  /* ADC + DMA */
    lptim_init();                  /* LPTIM (sleep wake timer) */
}

/* 08000818: empty stub called from board init (a removed init step). */
__attribute__((noipa))      /* keep the call and the symbol (an empty stub) */
void board_init_stub(void)
{
}

/* 080023EC: keep the reset flags RCC_CSR[31:24] (LPWR/WWDG/IWDG/SFT/POR/PIN/OBL) in
 * 0x2000015C, then clear them (RMVF, bit 23). The stored value is never read by this image. */
void reset_cause_capture(void)
{
    g_reset_cause = 0;
    g_reset_cause = RCC->CSR & 0xFF000000u;
    RCC->CSR |= RCC_CSR_RMVF;
}

/* 08005FE0: run clocks. HSI at 24 MHz (factory trim) -> PLL x2 -> SYSCLK 48 MHz, AHB/APB /1,
 * one flash wait state. LSI on, and selected as the LPTIM clock (sleep wake timer).
 * (Byte-identical to the XF0013MB firmware.) */
void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc;
    RCC_ClkInitTypeDef clk;                 /* every field set below */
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

    delay_loop(5);                          /* let the PLL settle */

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

/* 080060C0: sleep clocks. Switch SYSCLK to the HSI (24 MHz) first, then reconfigure the
 * oscillators with the PLL off (LSI stays on for LPTIM/IWDG). */
void SystemClock_Config_sleep(void)
{
    RCC_OscInitTypeDef osc;
    RCC_ClkInitTypeDef clk;                 /* every field set below */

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

/* 08004A88: iwdg_init -- IWDG, LSI (32.768 kHz) / 32 = 1024 Hz, reload 4000 -> ~3.9 s.
 * Used both awake and asleep (STOP wakes every ~0.4 s via LPTIM to refresh it). */
void iwdg_init(void)
{
    HIWDG->Instance  = IWDG;
    HIWDG->Prescaler = IWDG_PRESCALER_32;
    HIWDG->Reload    = IWDG_RELOAD_RUN;
    if (HAL_IWDG_Init(FW_hiwdg) != HAL_OK)
        Error_Handler();
}

/* 08004AC4: lptim_init -- LPTIM1 clock on, LSI / 128 = 256 Hz, NVIC priority 1, IRQ on.
 * The period (ARR) and the single-shot start are done per STOP cycle in enter_sleep(). */
void lptim_init(void)
{
    rcc_enable(&RCC->APBENR1, RCC_APBENR1_LPTIMEN);
    HLPTIM->Instance   = LPTIM1;
    HLPTIM->Prescaler  = LPTIM_PRESCALER_DIV128;
    HLPTIM->UpdateMode = LPTIM_UPDATE_IMMEDIATE;
    if (HAL_LPTIM_Init(FW_hlptim) != HAL_OK)
        Error_Handler();
    HAL_NVIC_SetPriority(LPTIM1_IRQn, LPTIM_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(LPTIM1_IRQn);
}

/* 08006384: tim16_init -- TIM16 time base: 48 MHz / 48 = 1 MHz, ARR 1000 -> update IRQ every
 * 1.001 ms (priority 3), started with HAL_TIM_Base_Start_IT. */
void tim16_init(void)
{
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_TIM16EN);
    HTIM16->Instance          = TIM16;
    HTIM16->Period            = TIM16_PERIOD;
    HTIM16->Prescaler         = TIM16_PRESCALER;
    HTIM16->ClockDivision     = 0;
    HTIM16->CounterMode       = 0;      /* up */
    HTIM16->RepetitionCounter = 0;
    HTIM16->AutoReloadPreload = 0;
    if (HAL_TIM_Base_Init(FW_htim16) != HAL_OK)
        Error_Handler();
    HAL_NVIC_SetPriority(TIM16_IRQn, TIM16_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(TIM16_IRQn);
    if (HAL_TIM_Base_Start_IT(FW_htim16) != HAL_OK)
        Error_Handler();
}

/* 080049D0: TIM16 update callback, ~1 kHz (the only TIM with update IRQ; the
 * handle argument is not checked).
 *   g_flags bit5 (ADC sample due) and bit0 (1 ms tick) every call;
 *   g_ui_tick_div counts to 20 -> g_flags bit6 (~20 ms; app_main refreshes the IWDG there);
 *   g_ms_counter++ every ms;
 *   PA3 (puff sensor, active high): low -> g_puff_ms = 0; high -> g_puff_ms++ (saturating at
 *     65000) and g_ms_counter = 0 (only while not saturated);
 *   ram_0e8 bit2 set -> ram_10c++. */
void HAL_TIM_PeriodElapsedCallback(void *htim)
{
    g_flags |= FL_ADC_SAMPLE;
    g_flags |= FL_TICK_1MS;
    g_ui_tick_div++;
    g_ms_counter++;
    if (g_ui_tick_div >= UI_TICK_DIV) {
        g_flags |= FL_TICK_20MS;
        g_ui_tick_div = 0;
    }
    if (HAL_GPIO_ReadPin(GPIOA, PIN(3)) == 0) {
        g_puff_ms = 0;
    } else if (g_puff_ms < PUFF_MS_MAX) {
        g_puff_ms++;
        g_ms_counter = 0;
    }
    if (FW_U8(0x200000E8) & E8_COUNT_10C)
        ram_10c++;
}

/* 08005504: gpio_init -- run-mode pin setup (port A/B/F and ADC clocks on).
 *   PA11 AF2 = TIM1_CH4, PB3 AF1 = TIM1_CH2 (heater PWM outputs)
 *   PA9, PA10, PA12 push-pull outputs, driven high (written PA10, PA12, PA9)
 *   PA3 input pull-down  (puff sensor, active high)
 *   PF0 input pull-up    (button, active low)
 *   PB5 input pull-up
 *   PB1, PB0, PA2 analog (ADC ch9, ch8, ch2)
 *   PA15 push-pull output, driven low */
void gpio_init(void)
{
    GPIO_InitTypeDef init;

    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOAEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOBEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOFEN);
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_ADCEN);

    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    init.Alternate = 2;                                 /* AF2: TIM1_CH4 */
    gpio_cfg(GPIOA, &init, PIN(11));
    init.Alternate = 1;                                 /* AF1: TIM1_CH2 */
    gpio_cfg(GPIOB, &init, PIN(3));

    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(9));
    gpio_cfg(GPIOA, &init, PIN(10));
    gpio_cfg(GPIOA, &init, PIN(12));
    HAL_GPIO_WritePin(GPIOA, PIN(10), 1);
    HAL_GPIO_WritePin(GPIOA, PIN(12), 1);
    HAL_GPIO_WritePin(GPIOA, PIN(9), 1);

    init.Mode = GPIO_MODE_INPUT; init.Pull = GPIO_PULLDOWN; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(3));
    init.Mode = GPIO_MODE_INPUT; init.Pull = GPIO_PULLUP; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOF, &init, PIN(0));
    gpio_cfg(GPIOB, &init, PIN(5));

    init.Mode = GPIO_MODE_ANALOG; init.Pull = GPIO_NOPULL;
    gpio_cfg(GPIOB, &init, PIN(1));
    gpio_cfg(GPIOB, &init, PIN(0));
    gpio_cfg(GPIOA, &init, PIN(2));

    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(15));
    HAL_GPIO_WritePin(GPIOA, PIN(15), 0);
}

/* 0800242C: sleep_park_pins -- before STOP, every unused / output pin becomes a push-pull
 * output driven low, one at a time: PB8 PB7 PB6 PB4 PB3, PB2, PA15 PA12 PA5 PA4 PA6 PA1 PA0,
 * PF3 PF2. (.Alternate is never set: HAL_GPIO_Init only uses it for AF modes.) */
void sleep_park_pins(void)
{
    static const struct { GPIO_TypeDef *port; uint16_t pin; } park[] = {
        { GPIOB, PIN(8) }, { GPIOB, PIN(7) }, { GPIOB, PIN(6) }, { GPIOB, PIN(4) },
        { GPIOB, PIN(3) }, { GPIOB, PIN(2) },
        { GPIOA, PIN(15) }, { GPIOA, PIN(12) }, { GPIOA, PIN(5) }, { GPIOA, PIN(4) },
        { GPIOA, PIN(6) }, { GPIOA, PIN(1) }, { GPIOA, PIN(0) },
        { GPIOF, PIN(3) }, { GPIOF, PIN(2) },
    };
    GPIO_InitTypeDef init;
    init.Mode  = GPIO_MODE_OUTPUT_PP;
    init.Pull  = GPIO_NOPULL;
    init.Speed = GPIO_SPEED_HIGH;
    for (unsigned i = 0; i < sizeof park / sizeof park[0]; i++) {
        gpio_cfg(park[i].port, &init, park[i].pin);
        HAL_GPIO_WritePin(park[i].port, park[i].pin, 0);
    }
}

/* 08004B20: sleep_wake_pins -- STOP-mode pin state and wake sources.
 *   PF1 input no pull (chg_prog_release);
 *   PA15 high; PA11 and PB3 (heater PWM pins) as outputs driven high;
 *   clear stale EXTI pending lines 0, 3, 2;
 *   PF0 EXTI falling, pull-up       (button press)
 *   PA3 EXTI rising, pull-down      (puff sensor)
 *   PA2 EXTI both edges, no pull    (PA2 line, the ADC "switch" input in run mode)
 *   EXTI0_1 / EXTI2_3 / EXTI4_15 IRQs on, priority 1 (4_15 has no line configured). */
void sleep_wake_pins(void)
{
    GPIO_InitTypeDef init;
    CLEAR(init);

    chg_prog_release();
    HAL_GPIO_WritePin(GPIOA, PIN(15), 1);

    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(11));
    HAL_GPIO_WritePin(GPIOA, PIN(11), 1);
    gpio_cfg(GPIOB, &init, PIN(3));
    HAL_GPIO_WritePin(GPIOB, PIN(3), 1);

    EXTI->PR = PIN(0);
    EXTI->PR = PIN(3);
    EXTI->PR = PIN(2);

    init.Mode = GPIO_MODE_IT_FALLING; init.Pull = GPIO_PULLUP; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOF, &init, PIN(0));
    init.Mode = GPIO_MODE_IT_RISING; init.Pull = GPIO_PULLDOWN; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(3));
    init.Mode = GPIO_MODE_IT_RISING_FALLING; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(2));

    HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_SetPriority(EXTI0_1_IRQn, EXTI_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(EXTI2_3_IRQn);
    HAL_NVIC_SetPriority(EXTI2_3_IRQn, EXTI_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(EXTI4_15_IRQn);
    HAL_NVIC_SetPriority(EXTI4_15_IRQn, EXTI_IRQ_PRIO, 0);
}

/* 080057E4: swd_pins_off -- PA14 then PA13 (SWCLK/SWDIO) to floating inputs before STOP.
 * SWD is therefore unusable while the board sleeps; swd_pins_on() restores it. */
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

/* 08005794: swd_pins_on -- wake path: PA13/PA14 back to AF0 (SWDIO/SWCLK). */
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

/* ==========================================================================================
 *  Sleep (STOP mode)
 * ========================================================================================== */

/* 08006174: enter_sleep -- called by the app state machine (mode_idle) after the idle
 * timeout; returns after a wake and a full re-init.
 *
 *  1. ADC DMA de-init, DMA clock off, DMA reset pulse; ADC de-init + clock off.
 *  2. TIM16 IRQ off, de-init, clock off.
 *  3. TIM1: PWM_Stop on CH3 and CH4, PWM de-init, clock off. NB: the PWM runs on CH2 (PB3)
 *     and CH4 (PA11) (see heater_tim1_init); CH3 is stopped instead of CH2 -- a stock slip,
 *     harmless because the TIM1 clock is gated and PB3 is re-made a GPIO next.
 *  4. Clocks to HSI 24 MHz (PLL off); park pins (sleep_park_pins), arm wake pins (sleep_wake_pins),
 *     set SLP_IN_STOP, drop SWD (swd_pins_off).
 *  5. While SLP_IN_STOP: resume SysTick, PWR clock on, PWR_CR1.VOS = 1 (lower core voltage
 *     in STOP), restart LPTIM (disable, enable, delay, SNGSTRT), ARRM IRQ on, ARR = 102
 *     (~0.4 s). If PA3 (puff) is low and PF0 (button) is high: STOP, low-power regulator,
 *     WFI. Otherwise clear SLP_IN_STOP (an input is already active: don't sleep).
 *     Then suspend SysTick and refresh the IWDG (~3.9 s timeout).
 *     An EXTI wake (PF0 / PA2 / PA3) clears SLP_IN_STOP in its IRQ handler; an LPTIM wake
 *     leaves it set, so the loop just refreshes the IWDG and stops again.
 *  6. VOS back to normal, EXTI IRQs off, board_init() (full init, incl. clocks/IWDG),
 *     clear SLP_WAKE_DONE, zero ram_0e0 / ram_188, SWD pins back to AF0.
 */
void enter_sleep(void)
{
    HAL_DMA_DeInit(FW_hdma_adc);
    RCC->AHBENR &= ~RCC_AHBENR_DMAEN;
    delay_loop(10);
    RCC->AHBRSTR |= RCC_AHBRSTR_DMARST;
    RCC->AHBRSTR &= ~RCC_AHBRSTR_DMARST;
    HAL_ADC_DeInit(FW_hadc);
    RCC->APBENR2 &= ~RCC_APBENR2_ADCEN;

    HAL_NVIC_DisableIRQ(TIM16_IRQn);
    HAL_TIM_Base_DeInit(FW_htim16);
    RCC->APBENR2 &= ~RCC_APBENR2_TIM16EN;

    HAL_TIM_PWM_Stop(FW_htim1, TIM_CHANNEL_3);
    HAL_TIM_PWM_Stop(FW_htim1, TIM_CHANNEL_4);
    HAL_TIM_PWM_DeInit(FW_htim1);
    RCC->APBENR2 &= ~RCC_APBENR2_TIM1EN;

    SystemClock_Config_sleep();
    sleep_park_pins();
    sleep_wake_pins();
    ram_0e4 |= SLP_IN_STOP;
    swd_pins_off();

    while (FW_U8(0x200000E4) & SLP_IN_STOP) {
        HAL_ResumeTick();
        rcc_enable(&RCC->APBENR1, RCC_APBENR1_PWREN);
        PWR->CR1 |= PWR_CR1_VOS;
        LPTIM1->CR &= ~LPTIM_CR_ENABLE;
        LPTIM1->CR |= LPTIM_CR_ENABLE;
        delay_loop(10);                     /* enable must sync to the LPTIM clock */
        LPTIM1->CR |= LPTIM_CR_SNGSTRT;
        LPTIM1->IER |= LPTIM_IER_ARRMIE;
        LPTIM1->ARR = LPTIM_WAKE_ARR;
        if (HAL_GPIO_ReadPin(GPIOA, PIN(3)) == 0 && HAL_GPIO_ReadPin(GPIOF, PIN(0)) == 1)
            HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI);
        else
            ram_0e4 &= ~SLP_IN_STOP;
        HAL_SuspendTick();
        if (HAL_IWDG_Refresh(FW_hiwdg) != HAL_OK)
            Error_Handler();
    }

    PWR->CR1 &= ~PWR_CR1_VOS;
    HAL_NVIC_DisableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_DisableIRQ(EXTI2_3_IRQn);
    HAL_NVIC_DisableIRQ(EXTI4_15_IRQn);
    board_init();
    ram_0e4 &= ~SLP_WAKE_DONE;
    ram_0e0 = 0;
    ram_188 = 0;
    swd_pins_on();
}

/* ==========================================================================================
 *  Interrupt handlers and empty HAL weak callbacks
 * ========================================================================================== */

/* 08001D8C: EXTI lines 0-1. Line 0 = PF0 (button) wake. Ends the STOP loop. Line 1 is not
 * serviced (never configured). */
void EXTI0_1_IRQHandler(void)
{
    ram_0e4 &= ~SLP_IN_STOP;
    HAL_GPIO_EXTI_IRQHandler(PIN(0));
}

/* 08001DA8: EXTI lines 2-3. Line 2 = PA2 (both edges), line 3 = PA3 (puff, rising). */
void EXTI2_3_IRQHandler(void)
{
    ram_0e4 &= ~SLP_IN_STOP;
    HAL_GPIO_EXTI_IRQHandler(PIN(2));
    HAL_GPIO_EXTI_IRQHandler(PIN(3));
}

/* 08001DC8: EXTI lines 4-15. No line 4..15 is ever configured as EXTI, so this cannot fire;
 * it clears no pending bit (would re-enter forever if one were set). */
void EXTI4_15_IRQHandler(void)
{
    ram_0e4 &= ~SLP_IN_STOP;
}

/* 08003578: HAL_GPIO_EXTI_Callback (weak, empty). HAL_GPIO_EXTI_IRQHandler has already
 * cleared the EXTI pending bit before calling it. */
void HAL_GPIO_EXTI_Callback(uint32_t pin)
{
}

/* 08003878: HAL_LPTIM_AutoReloadMatchCallback (weak, empty). The LPTIM IRQ only wakes the
 * core from STOP; HAL_LPTIM_IRQHandler clears ARRM. */
void HAL_LPTIM_AutoReloadMatchCallback(void *hlptim)
{
}

/* 080038E8: HAL_LPTIM_MspInit (weak, empty), called from HAL_LPTIM_Init. */
void HAL_LPTIM_MspInit(void *hlptim)
{
}

/* 080038EA: HAL_MspInit (weak, empty), called from HAL_Init. */
void HAL_MspInit(void)
{
}

/* 080043B0: HAL_RTCEx_RTCEventCallback (weak, empty): RTC second flag (CRL.SECF).
 * The RTC is never initialised in this image (hrtc 0x20000348 stays 0), so the RTC IRQ
 * handler (0x08005784 -> 0x080043B4) is dead code. */
void HAL_RTCEx_RTCEventCallback(void *hrtc)
{
}

/* 080043B2: HAL_RTCEx_RTCEventErrorCallback (weak, empty): second flag with overflow (OWF). */
void HAL_RTCEx_RTCEventErrorCallback(void *hrtc)
{
}

/* 0800442E: HAL_RTC_AlarmAEventCallback (weak, empty): alarm flag (CRL.ALRF). */
void HAL_RTC_AlarmAEventCallback(void *hrtc)
{
}

/* 0800616A: SysTick: only the HAL ms tick (the application tick is TIM16). */
void SysTick_Handler(void)
{
    HAL_IncTick();
}
