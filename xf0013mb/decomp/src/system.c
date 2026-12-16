/*
 * system.c -- reset entry, main loop, clocks, board bring-up, STOP-mode sleep and the small
 * interrupt handlers.
 *
 * (The REPLACES list must stay on one line: the Makefile reads it with sed.)
 */
/* REPLACES: main app_main board_init SystemClock_Config SystemClock_Config_sleep enter_sleep sleep_gpio_prepare gpio_init_board gpio_init_inputs gpio_park_a_ gpio_park_b_ iwdg_init iwdg_init_sleep lptim_wake_init lptim_wake_start_ reset_cause_capture HAL_GPIO_EXTI_Callback EXTI0_1_IRQHandler EXTI2_3_IRQHandler EXTI4_15_IRQHandler SysTick_Handler DMA1_Channel1_IRQHandler ADC_COMP_IRQHandler LPTIM1_IRQHandler IRQ2_Handler NMI_Handler HardFault_Handler SVC_Handler PendSV_Handler */
/*
 * ==========================================================================================
 *  HOW THE FIRMWARE RUNS: one 1 kHz tick, one event byte, one dispatcher loop
 * ==========================================================================================
 *
 *  SysTick fires every 1 ms (HAL tick, 48 MHz core). SysTick_Handler() bumps the HAL tick,
 *  then a private divider g_systick_div (0x200001CE), and sets "event" bits in
 *  g_events (0x200001C4). app_main() spins forever, and for each set bit clears it and runs
 *  that bit's task. There is no RTOS and no queue: if a task overruns its period, the
 *  extra events simply merge into one.
 *
 *    bit  macro      set when (d = divider after ++)  rate     task in app_main()
 *    ---  ---------  -------------------------------  -------  -------------------------------
 *     0   EV_1KHZ    every tick                       1 kHz    comms_tick()       dock link
 *     1   EV_200HZ   d % 5    == 0                    200 Hz   fire_state_machine() heater/draw
 *     2   EV_100HZ   d % 10   == 2                    100 Hz   IWDG refresh, g_usart_irq_count = 0
 *     3   EV_25HZ    d % 40   == 3                    25 Hz    led_tick()
 *     4   EV_10HZ    d % 100  == 5                    10 Hz    charge_poll()
 *     5   EV_1HZ     d % 1000 == 999                  1 Hz     gauge_tick(); sleep timer
 *     6   EV_10S     d reaches 10000 (then d = 1)     ~0.1 Hz  nothing (only cleared, and only
 *                                                              while g_gauge_flags (ram_26c) bit 1 is set)
 *     7   EV_SLEEP   not a tick event: "stay in STOP" flag, set before enter_sleep(), cleared
 *                    by HAL_GPIO_EXTI_Callback() on a wake pin.
 *
 *  The different remainders (0, 2, 3, 5, 999) stagger the slower tasks so that they do not
 *  all fall on the same millisecond. The divider runs 2..10000 and then restarts at 1, so the
 *  "10 s" event really has a 9.999 s period.
 *
 *  Sleep: every activity path (comms, fire, charge, LED) zeroes g_sleep_counter
 *  (0x200001D0). The 1 Hz task increments it; when it exceeds 1 (i.e. ~2 s with no
 *  activity) app_main() sets EV_SLEEP and calls enter_sleep(), which does not return until
 *  a wake pin fires (see enter_sleep()).
 *
 *  Adding features (e.g. a countdown timer): put your call in the matching rate block of
 *  app_main(), at the lines marked "USER HOOK". Keep hooks short (they share the loop with
 *  the 1 kHz comms task) and do not block. Anything that must run while the pod is asleep
 *  cannot live here: the loop is parked inside enter_sleep() then.
 * ==========================================================================================
 */
#include "fw.h"
#include "system.h"

/* ---- things still in asm that fw.h does not declare ------------------------------------- */
extern const uint32_t __app_vectors[48];   /* 0x08001000: the stock vector table (fw.S) */
#define CFG_SAVE(usage)  cfg_save(usage)
#define CFG_LOAD()       cfg_load()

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

typedef struct {                    /* hiwdg at 0x2000016C */
    IWDG_TypeDef *Instance;
    uint32_t Prescaler;
    uint32_t Reload;
} IWDG_HandleTypeDef;

typedef struct {                    /* hlptim at 0x20000250 (first part) */
    LPTIM_TypeDef *Instance;
    uint32_t Prescaler;
    uint32_t UpdateMode;
} LPTIM_HandleHead;

#define HIWDG   ((volatile IWDG_HandleTypeDef *)FW_hiwdg)
#define HLPTIM  ((volatile LPTIM_HandleHead *)FW_hlptim)
/* hlptim.Instance, re-read from RAM on each use like the stock code */
#define LPTIM_INST  (*(LPTIM_TypeDef *volatile *)FW_hlptim)
/* hadc.DMA_Handle (hadc + 0x30) */
#define HADC_DMA_HANDLE  (*(void *volatile *)((uint8_t *)FW_hadc + 0x30))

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
#define IWDG_PRESCALER_256       6u
#define LPTIM_PRESCALER_DIV128   0xE00u
#define LPTIM_UPDATE_IMMEDIATE   0u
#define PWR_LOWPOWERREGULATOR_ON 0x4000u     /* PWR_CR1.LPR */
#define PWR_STOPENTRY_WFI        1u
#define HSI_TRIM_24MHZ  (*(const volatile uint16_t *)0x1FFF0F10)   /* factory trim word */

#define PIN(n)  (1u << (n))
#define LPTIM_IER_ARRM   0x2u
#define LPTIM_CR_EN      0x1u
#define LPTIM_CR_SNGST   0x2u
#define RCC_CSR_RMVF_BIT (1u << 23)

/* HAL-style clock enable: set the bit, then read it back (the read is the delay the RM asks
 * for after enabling a peripheral clock; keeping it keeps the bus accesses identical). */
static inline void rcc_enable(volatile uint32_t *reg, uint32_t bit)
{
    *reg |= bit;
    (void)(*reg & bit);
}

/* ==========================================================================================
 *  Reset entry and main loop
 * ========================================================================================== */

/* 080011B4: entered from the ARMCC __main after scatter-load. Copies the 48-entry vector table
 * into SRAM at 0x20000000 and points VTOR there (the bootloader owns 0x08000000), then runs
 * the application. app_main() never returns. */
int main(void)
{
    uint32_t *sram_vectors = (uint32_t *)0x20000000;
    for (uint8_t i = 0; i < 48; i++)
        sram_vectors[i] = __app_vectors[i];
    SCB->VTOR = 0x20000000;
    app_main();
    return 0;
}

/* Test-and-clear one event bit (non-atomic read-modify-write, as in the stock code: a tick
 * that lands between the read and the write of another bit is not lost, because SysTick
 * only ever sets bits and we only clear the one we test). */
static inline int take_event(uint8_t bit)
{
    if (!(g_events & bit))
        return 0;
    g_events &= (uint8_t)~bit;
    return 1;
}

/* 08006818: boot, then the event dispatcher. See the table at the top of the file. */
void app_main(void)
{
    /* ---- boot ---------------------------------------------------------------------------- */
    __asm volatile ("cpsie i" ::: "memory");
    HAL_Init();
    reset_cause_capture();
    g_awd_high_raw = 1585;               /* AWD threshold default (VDD ~3.1 V) */
    board_init();
    g_mode |= 0x20;                         /* bit 5: dual coil */
    g_usage_counter = CFG_LOAD();           /* 0 if the config page is blank/invalid */
    g_usage_pct = usage_pct(g_usage_counter);
    ram_1d2 = 3780;                         /* read by prefire_check(); mV threshold? */
    led_set_mode(3, 1, 1000);               /* boot LED animation, 1 s */

    /* ---- dispatcher ---------------------------------------------------------------------- */
    for (;;) {
        if (take_event(EV_1KHZ)) {          /* 1 kHz */
            comms_tick();
            /* USER HOOK (1 kHz) */
        }
        if (take_event(EV_200HZ)) {         /* 200 Hz */
            fire_state_machine();
            /* USER HOOK (200 Hz, 5 ms) */
        }
        if (take_event(EV_100HZ)) {         /* 100 Hz */
            HAL_IWDG_Refresh(FW_hiwdg);     /* run-mode IWDG timeout is ~98 ms */
            g_usart_irq_count = 0;          /* USART storm guard window: > 100 IRQs per 10 ms re-inits the UART */
            /* USER HOOK (100 Hz, 10 ms) */
        }
        if (take_event(EV_25HZ)) {          /* 25 Hz */
            led_tick();
            /* USER HOOK (25 Hz, 40 ms) */
        }
        if (take_event(EV_10HZ)) {          /* 10 Hz */
            charge_poll();
            /* USER HOOK (10 Hz, 100 ms) -- e.g. a countdown timer in 0.1 s steps */
        }
        if (take_event(EV_1HZ)) {           /* 1 Hz */
            gauge_tick();
            /* USER HOOK (1 Hz) -- put it here, BEFORE the sleep check: enter_sleep() blocks */
            g_sleep_counter++;
            if (g_sleep_counter > 1) {      /* ~2 s without activity */
                g_sleep_counter = 0;
                g_events |= EV_SLEEP;
                enter_sleep();              /* returns after wake + full re-init */
            }
        }
        if ((g_events & EV_10S) && (g_gauge_flags & 0x02)) {   /* ~10 s: stock does nothing */
            g_events &= (uint8_t)~EV_10S;
            /* USER HOOK (10 s) -- note the stock only consumes this bit when g_gauge_flags bit 1
             * is set; use take_event(EV_10S) instead if you hook it. */
        }
    }
}

/* 08005E30: 1 ms tick. See the table at the top of the file. */
void SysTick_Handler(void)
{
    HAL_IncTick();
    g_systick_div++;
    g_events |= EV_1KHZ;
    uint32_t d = g_systick_div;
    if (d % 5 == 0)
        g_events |= EV_200HZ;
    if (d % 10 == 2)
        g_events |= EV_100HZ;
    if (d % 40 == 3)
        g_events |= EV_25HZ;
    if (d % 100 == 5)
        g_events |= EV_10HZ;
    if (d % 1000 == 999)
        g_events |= EV_1HZ;
    if (d >= 10000) {
        g_systick_div = 1;
        g_events |= EV_10S;
    }
}

/* 0800237C: keep the reset flags (RCC_CSR[31:24]: LPWR/WWDG/IWDG/SFT/POR/PIN/OBL) for the
 * dock reply, then clear them (RMVF) so the next reset reports only its own cause. */
void reset_cause_capture(void)
{
    g_reset_cause = 0;
    g_reset_cause = RCC->CSR & 0xFF000000u;
    RCC->CSR |= RCC_CSR_RMVF_BIT;
}

/* ==========================================================================================
 *  Clocks, watchdog, board bring-up
 * ========================================================================================== */

/* 08005E04: full peripheral bring-up; also re-run after every wake from STOP. */
void board_init(void)
{
    SystemClock_Config();
    iwdg_init(100);                         /* ~98 ms */
    gpio_init_board();
    heater_tim1_init();
    led_tim3_init();
    uart_init();
    adc_init();
    gpio_init_inputs();
    pb5_drive(1);
}

/* 08005CA8: run clocks. HSI at 24 MHz (factory trim) -> PLL x2 -> SYSCLK 48 MHz, AHB/APB /1,
 * one flash wait state. LSI on, and selected as the LPTIM clock (for the sleep wake timer). */
void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};
    RCC_PeriphCLKInitTypeDef pclk = {0};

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

/* 08005D88: sleep clocks. Switch SYSCLK to the HSI (24 MHz) first, then reconfigure the
 * oscillators with the PLL off (LSI stays on for LPTIM/IWDG). */
void SystemClock_Config_sleep(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk;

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

/* 08004A44: run-mode watchdog. LSI (32.768 kHz) / 32 = 1024 Hz; board_init() passes
 * reload = 100, i.e. ~98 ms. Refreshed by the 100 Hz task. */
void iwdg_init(uint32_t reload)
{
    HIWDG->Instance  = IWDG;
    HIWDG->Prescaler = IWDG_PRESCALER_32;
    HIWDG->Reload    = reload;
    if (HAL_IWDG_Init(FW_hiwdg) != HAL_OK)
        Error_Handler();
}

/* 08004A6C: sleep watchdog. LSI / 256 = 128 Hz, reload = 125 * seconds capped at 0xFFF.
 * enter_sleep() passes 5 -> 625 counts = ~4.9 s. */
void iwdg_init_sleep(uint32_t seconds)
{
    int reload = (int)(125u * seconds);
    if (reload > 0xFFF)
        reload = 0xFFF;
    HIWDG->Instance  = IWDG;
    HIWDG->Prescaler = IWDG_PRESCALER_256;
    HIWDG->Reload    = (uint32_t)reload;
    if (HAL_IWDG_Init(FW_hiwdg) != HAL_OK)
        Error_Handler();
}

/* 08005A00: GPIO ports A/B/F, DMA, SYSCFG and ADC clocks on; park the unused pins; PF1 as
 * charge-detect input; PA0/PA7 analog for the coil-voltage ADC channels. */
void gpio_init_board(void)
{
    GPIO_InitTypeDef init;                  /* .Alternate is never set: not used by these modes */

    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOAEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOBEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOFEN);
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_ADCEN);
    rcc_enable(&RCC->AHBENR, RCC_AHBENR_DMAEN);
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_SYSCFGEN);

    init.Mode  = GPIO_MODE_INPUT;
    init.Speed = 2;
    init.Pull  = GPIO_NOPULL;
    init.Pin   = PIN(3);                    /* PA3: unused, input no pull */
    HAL_GPIO_Init(GPIOA, &init);
    init.Pull  = GPIO_PULLDOWN;
    init.Pin   = PIN(0);                    /* PF0: unused, input pull-down */
    HAL_GPIO_Init(GPIOF, &init);
    init.Pin   = PIN(7);                    /* PB7: unused, input pull-down */
    HAL_GPIO_Init(GPIOB, &init);

    init.Mode  = GPIO_MODE_INPUT;
    init.Pull  = GPIO_PULLUP;
    init.Speed = 2;
    init.Pin   = PIN(1);                    /* PF1: charge detect (low = charging) */
    HAL_GPIO_Init(GPIOF, &init);

    HAL_NVIC_EnableIRQ(EXTI4_15_IRQn);
    HAL_NVIC_SetPriority(EXTI4_15_IRQn, 1, 0);

    init.Pin   = PIN(7);                    /* PA7: coil sense, ADC ch7 */
    init.Mode  = GPIO_MODE_ANALOG;
    init.Pull  = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &init);
    init.Pin   = PIN(0);                    /* PA0: coil sense, ADC ch0 */
    HAL_GPIO_Init(GPIOA, &init);
}

/* 08004AA8: PA12, the draw (puff) sensor, as a plain input with NO pull (run mode). */
void gpio_init_inputs(void)
{
    GPIO_InitTypeDef init;
    init.Mode  = GPIO_MODE_INPUT;
    init.Pull  = GPIO_NOPULL;
    init.Speed = 2;
    init.Pin   = PIN(12);
    HAL_GPIO_Init(GPIOA, &init);
}

/* 08005C00: wake path: PA13/PA14 back to AF0 (SWDIO/SWCLK) so SWD works again. */
void gpio_park_a_(void)
{
    GPIO_InitTypeDef init = {0};
    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = 2; init.Alternate = 0;
    init.Pin  = PIN(13);
    HAL_GPIO_Init(GPIOA, &init);
    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = 2; init.Alternate = 0;
    init.Pin  = PIN(14);
    HAL_GPIO_Init(GPIOA, &init);
}

/* 08005C50: sleep path: PA14 then PA13 to input pull-down (SWD is lost while asleep). */
void gpio_park_b_(void)
{
    GPIO_InitTypeDef init = {0};
    init.Mode  = GPIO_MODE_INPUT;
    init.Pull  = GPIO_PULLDOWN;
    init.Speed = 2;
    init.Pin   = PIN(14);
    HAL_GPIO_Init(GPIOA, &init);
    init.Pin   = PIN(13);
    HAL_GPIO_Init(GPIOA, &init);
}

/* ==========================================================================================
 *  Sleep (STOP mode)
 * ========================================================================================== */

/* 08005468: sleep pin setup: re-park the unused pins, keep PB5 asserted, drop SWD, arm PF1
 * (charge detect) as a falling-edge wake source, and enable the three EXTI interrupts. */
void sleep_gpio_prepare(void)
{
    GPIO_InitTypeDef init = {0};

    init.Mode  = GPIO_MODE_INPUT;
    init.Speed = 2;
    init.Pull  = GPIO_NOPULL;
    init.Pin   = PIN(3);                    /* PA3 */
    HAL_GPIO_Init(GPIOA, &init);
    init.Pull  = GPIO_PULLDOWN;
    init.Pin   = PIN(0);                    /* PF0 */
    HAL_GPIO_Init(GPIOF, &init);
    init.Pin   = PIN(7);                    /* PB7 */
    HAL_GPIO_Init(GPIOB, &init);

    pb5_drive(1);
    gpio_park_b_();

    EXTI->PR = PIN(12);                     /* clear stale PA12 / line-1 pending flags */
    EXTI->PR = PIN(1);

    init.Mode  = GPIO_MODE_IT_FALLING;
    init.Pull  = GPIO_PULLUP;
    init.Speed = 2;
    init.Pin   = PIN(1);                    /* PF1: wake when a charger is plugged in */
    HAL_GPIO_Init(GPIOF, &init);

    HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_SetPriority(EXTI0_1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI2_3_IRQn);
    HAL_NVIC_SetPriority(EXTI2_3_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI4_15_IRQn);
    HAL_NVIC_SetPriority(EXTI4_15_IRQn, 1, 0);
}

/* 08004E90 draw_sensor_exti() STAYS IN ASM (not in the REPLACES list). What it does:
 *
 *   PA12 (draw sensor) for sleep. Not charging (ram_261 == 0): rising-edge EXTI, no pull, so
 *   a puff wakes the pod. Charging: plain input, so a puff does not wake it.
 *
 * Why it is not ported: the stock code fills only some fields of its GPIO_InitTypeDef. In the
 * charging branch .Pull (and .Speed) are never written, and HAL_GPIO_Init does use .Pull, so
 * the PA12 pull setting is whatever lay on the stack. gcc cannot reproduce "stack garbage at
 * this exact offset" (its prologue pushes registers into those slots), so the differential
 * test cannot pass and the asm is kept.
 *
 * On the real device the garbage is deterministic: enter_sleep() calls led_pins_park()
 * immediately before draw_sensor_exti(), both from the same stack pointer, and both have the
 * same frame shape (push {lr}; sub sp, #0x14; struct at sp). So the struct still holds
 * led_pins_park()'s last init: Pull = GPIO_NOPULL, Speed = 2. The C equivalent of the real
 * behaviour is therefore the version below. Use it if you port draw_sensor_exti() (and
 * remember the dependency if you port led_pins_park(), or call anything between the two in
 * enter_sleep()).
 */
#if 0
void draw_sensor_exti(void)
{
    GPIO_InitTypeDef init = {0};
    init.Pin = PIN(12);
    if (ram_261) {                          /* charging: no wake on puff */
        init.Mode  = GPIO_MODE_INPUT;
        init.Pull  = GPIO_NOPULL;           /* de facto (left over from led_pins_park) */
        init.Speed = 2;
    } else {                                /* rising-edge wake */
        init.Mode  = GPIO_MODE_IT_RISING;
        init.Pull  = GPIO_NOPULL;
    }
    HAL_GPIO_Init(GPIOA, &init);
}
#endif

/* 08001824: LPTIM1 for the sleep wake timer: LSI / 128 = 256 Hz, interrupt priority 1. */
void lptim_wake_init(void)
{
    HLPTIM->Instance   = LPTIM1;
    HLPTIM->Prescaler  = LPTIM_PRESCALER_DIV128;
    HLPTIM->UpdateMode = LPTIM_UPDATE_IMMEDIATE;
    if (HAL_LPTIM_Init(FW_hlptim) != HAL_OK)
        Error_Handler();
    HAL_NVIC_SetPriority(LPTIM1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(LPTIM1_IRQn);
    rcc_enable(&RCC->APBENR1, RCC_APBENR1_LPTIMEN);
}

/* 0800541C: start one LPTIM single-shot period: auto-reload-match interrupt on, enable,
 * ARR = 0xFFFF (65535 / 256 Hz = ~256 s), wait a little, then SNGSTRT. */
void lptim_wake_start_(void)
{
    LPTIM_INST->IER |= LPTIM_IER_ARRM;
    LPTIM_INST->CR  |= LPTIM_CR_EN;
    LPTIM_INST->ARR  = 0xFFFF;
    delay_loop(15);                         /* the enable must sync to the LPTIM clock */
    LPTIM_INST->CR  |= LPTIM_CR_SNGST;
}

/* 08005F08: go to sleep; returns only after a wake pin fired and the board is re-initialised.
 *
 *  1. Clear g_mode bit 2, derive the ADC watchdog threshold, save the usage counter to flash.
 *  2. Park pins, stop DMA (reset pulse + clock off) and the ADC, park heater/LED pins, turn
 *     the dock pin PA2 into a rising-edge wake source, set PA12 up as a wake source.
 *  3. Drop to HSI 24 MHz with the PLL off, stretch the IWDG to ~4.9 s, set up LPTIM.
 *  4. EV_SLEEP = (PA12 low, i.e. no draw in progress) || charging. If a draw is in progress
 *     and not charging, the loop below is skipped and the board re-inits at once.
 *  5. While EV_SLEEP: arm LPTIM, enter STOP (low-power regulator, WFI), refresh the IWDG on
 *     every wake-up. HAL_GPIO_EXTI_Callback() clears EV_SLEEP on PA2 / PF1 / PA12 (the
 *     latter only when not charging); other wake-ups (LPTIM) just go round again.
 *  6. Undo: LPTIM IRQ + clock off, PWR VOS back to normal range, EXTI IRQs off, full
 *     board_init(), SWD pins back.
 */
void enter_sleep(void)
{
    g_mode &= (uint8_t)~0x04;

    int awd = 4914000 / ((int)g_batt_mv - 1050);  /* Vref raw at VDD = battery - 1.05 V */
    g_awd_high_raw = (uint16_t)awd;
    if ((int)g_awd_high_raw > 1585)
        g_awd_high_raw = 1585;

    CFG_SAVE(g_usage_counter);
    sleep_gpio_prepare();

    HAL_DMA_DeInit(FW_hdma_adc);
    RCC->AHBRSTR |= RCC_AHBRSTR_DMARST;     /* DMA reset pulse */
    RCC->AHBRSTR &= ~RCC_AHBRSTR_DMARST;
    RCC->AHBENR  &= ~RCC_AHBENR_DMAEN;
    delay_loop(10);
    HAL_ADC_DeInit(FW_hadc);
    RCC->APBENR2 &= ~RCC_APBENR2_ADCEN;

    heater_pins_park();
    usart_wake_exti();
    led_pins_park();
    draw_sensor_exti();                     /* must directly follow led_pins_park(): see
                                               the note at draw_sensor_exti() above */

    SystemClock_Config_sleep();
    iwdg_init_sleep(5);
    lptim_wake_init();

    int stay_asleep = !(GPIOA->IDR & PIN(12)) || ram_261 != 0;
    g_events = (uint8_t)((g_events & ~EV_SLEEP) | (stay_asleep ? EV_SLEEP : 0));

    while (g_events & EV_SLEEP) {
        HAL_ResumeTick();
        LPTIM_INST->CR &= ~LPTIM_CR_EN;     /* stop LPTIM so lptim_wake_start_ restarts it */
        lptim_wake_start_();
        HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI);
        HAL_SuspendTick();
        if (HAL_IWDG_Refresh(FW_hiwdg) != HAL_OK)
            Error_Handler();
    }

    HAL_NVIC_DisableIRQ(LPTIM1_IRQn);
    RCC->APBENR1 &= ~RCC_APBENR1_LPTIMEN;
    PWR->CR1 &= ~PWR_CR1_VOS_Msk;
    HAL_NVIC_DisableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_DisableIRQ(EXTI2_3_IRQn);
    HAL_NVIC_DisableIRQ(EXTI4_15_IRQn);
    board_init();
    gpio_park_a_();
    delay_loop(5);
}

/* 0800342C: called by HAL_GPIO_EXTI_IRQHandler for each pending line. A wake pin clears
 * EV_SLEEP so enter_sleep() leaves its STOP loop:
 *   PA2  (mask 0x0004) dock line activity
 *   PF1  (mask 0x0002) charger plugged in
 *   PA12 (mask 0x1000) puff -- only when not charging (ram_261 == 0)
 * The pin mask is always remembered in g_last_exti_pin. */
void HAL_GPIO_EXTI_Callback(uint32_t pin)
{
    if (pin == PIN(2) || (pin == PIN(12) && ram_261 == 0) || pin == PIN(1))
        g_events &= (uint8_t)~EV_SLEEP;
    g_last_exti_pin = (uint16_t)pin;
}

/* ==========================================================================================
 *  Interrupt handlers
 * ========================================================================================== */

/* 0800217C: EXTI lines 0-1 (line 1 = PF1 charge detect). */
void EXTI0_1_IRQHandler(void)
{
    if (EXTI->PR & PIN(0))
        HAL_GPIO_EXTI_IRQHandler(PIN(0));
    if (EXTI->PR & PIN(1))
        HAL_GPIO_EXTI_IRQHandler(PIN(1));
}

/* 080021A8: EXTI lines 2-3 (line 2 = PA2 dock wake). */
void EXTI2_3_IRQHandler(void)
{
    if (EXTI->PR & PIN(2))
        HAL_GPIO_EXTI_IRQHandler(PIN(2));
}

/* 080021C4: EXTI lines 4-15. Line 12 = PA12 draw sensor: also counts edges in
 * g_pa12_edge_count. Line 7 is serviced too (PB7 is never set up as EXTI). */
void EXTI4_15_IRQHandler(void)
{
    if (EXTI->PR & PIN(12)) {
        g_pa12_edge_count++;
        HAL_GPIO_EXTI_IRQHandler(PIN(12));
    }
    if (EXTI->PR & PIN(7))
        HAL_GPIO_EXTI_IRQHandler(PIN(7));
}

/* 08001FEC: ADC DMA channel; the handle is taken from hadc.DMA_Handle. */
void DMA1_Channel1_IRQHandler(void)
{
    HAL_DMA_IRQHandler(HADC_DMA_HANDLE);
}

/* 080011EC */
void ADC_COMP_IRQHandler(void)
{
    HAL_ADC_IRQHandler(FW_hadc);
}

/* 0800540C: the sleep wake timer. */
void LPTIM1_IRQHandler(void)
{
    HAL_LPTIM_IRQHandler(FW_hlptim);
}

/* 08005BF0: vector slot 18 (RTC on the PY32F030). */
void IRQ2_Handler(void)
{
    hal_irq2_irqhandler(FW_h_irq2);
}

/* 0800551C */
void NMI_Handler(void)
{
}

/* 08004A40: hang; the IWDG then resets the chip. */
void HardFault_Handler(void)
{
    __asm volatile ("nop");
    for (;;)
        ;
}

/* 08005C88 */
void SVC_Handler(void)
{
}

/* 080059FC */
void PendSV_Handler(void)
{
}
