/*
 * mainloop.c -- module "core_b" of the XD0022 firmware: app_main (boot sequence + superloop),
 * clocks, the 2 kHz TIM16 tick and its dividers, STOP-mode sleep with LPTIM wake-ups, SWD pin
 * handling, the two mutual software watchdogs, draw-sensor debounce helpers, coil-resistance
 * and battery-level checks, sort / trimmed-mean helpers, asset-NOR header check.
 * Notes: tools/notes_core_b.md. Names to adopt: tools/proposed_core_b.txt.
 *
 * Left in asm (HAL / CMSIS): fn_0800727c fn_080072b0 (NVIC_SystemReset copies), fn_08007d18 ..
 * fn_08007f74 (HAL SPI DMA callbacks and SPI_End{Rx,RxTx}Transaction).
 *
 * (The REPLACES list must stay on one line: the Makefile reads it with sed.)
 */
/* REPLACES: draw_hold_count_ draw_release_ fn_08007430 fn_08007604 fn_08007620 PVD_IRQHandler fn_08007708 status_led_init_ fn_08007818 fn_08007830 fn_08007acc fn_08007b0c fn_08007b3c fn_08007c60 fn_08007fde swd_pins_on fn_0800821c fn_08008228 fn_08008288 fn_08008694 SystemClock_Config_sleep SysTick_Handler fn_080088a4 fn_08008958 TIM16_IRQHandler fn_08008d44 fn_08008d6c fn_08008d7c fn_08009008 fn_08009038 fn_08009128 fn_08009174 fn_080091ac fn_080092e8 fn_08009528 fn_08009758 fn_08009874 fn_080098e8 fn_08009a04 fn_08009a30 fn_08009c20 fn_08009c34 fn_08009c68 fn_08009e44 fn_08009ee0 fn_08009fb0 fn_0800a02c fn_0800a334 fn_0800a410 fn_0800a518 fn_0800a6e0 fn_0800a758 fn_0800ab2c spi2_init_ fn_0800ad84 fn_0800ad90 fn_0800adac fn_0800af74 fn_0800af88 fn_0800afa4 fn_0800afcc */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "mainloop.h"

#define PIN(n)  (1u << (n))

/* HAL constants (values as in the Puya HAL) */
#define RCC_OSCILLATORTYPE_HSI   0x02u
#define RCC_OSCILLATORTYPE_LSI   0x08u
#define RCC_HSI_ON               0x100u
#define RCC_HSICALIBRATION_24MHZ 0x8000u
#define RCC_LSI_ON               1u
#define RCC_PLL_OFF              1u
#define RCC_PLL_ON               2u
#define RCC_CLOCKTYPE_ALL        7u
#define RCC_SYSCLKSOURCE_HSI     0u
#define RCC_SYSCLKSOURCE_PLL     2u
#define FLASH_LATENCY_1          1u
#define RCC_PERIPHCLK_LPTIM      0x200u
#define RCC_LPTIMCLKSOURCE_LSI   0x40000u
#define PWR_LOWPOWERREGULATOR_ON 0x4000u
#define PWR_STOPENTRY_WFI        1u
#define TIM_CHANNEL_1            0x00u
#define TIM_CHANNEL_2            0x04u
#define TIM_CHANNEL_3            0x08u
#define GPIO_SPEED_HIGH          2u
#define GPIO_AF2_TIM1            2u
#define GPIO_AF13                0xDu
#define GPIO_AF0_SWD             0u
#define TIM16_IRQn               21
#define HSI_TRIM_24MHZ  (*(const volatile uint16_t *)0x1FFF0F10)   /* factory trim word */
#define PWR_CR1         (*(volatile uint32_t *)0x40007000)

/* ---- board values ---------------------------------------------------------------------------- */
#define SYSCLK_HZ            48000000u
#define TIM16_PRESCALER      47u       /* 48 MHz / 48 = 1 MHz */
#define TIM16_PERIOD         499u      /* / 500 -> 2 kHz update IRQ */
#define TIM16_IRQ_PRIO       3u
#define LPTIM_WAKE_ARR       0x66u     /* 102 counts @ LSI/128 (256 Hz) -> ~0.4 s per STOP slice */
#define SAT_U16              0xFFFAu   /* saturation limit of the 16-bit tick counters */
#define IDLE_SLEEP_10MS      700u      /* 7 s idle -> sleep */
#define IDLE_BOOT_10MS       550u      /* boot: 1.5 s until sleep */
#define IDLE_CHG_10MS        498u      /* re-armed while bit3 of 0xDD: 2 s */
#define IDLE_PA7_10MS        695u      /* PA7 low -> sleep 50 ms later */
#define FIRE_CUTOFF_10MS     1000u     /* 10 s firing -> cutoff */
#define PUFF_CUTOFF_1MS      6000u     /* draw_release_: 6 s continuous draw in state 4 */
#define WDOG_MAIN_10MS       500u      /* main loop stalled 5 s -> reset */
#define WDOG_TICK_LOOPS      30000u    /* 30000 main-loop passes without a 100 Hz tick -> reset */
#define USAGE_LIMIT          226000u   /* 0x372D0: g_usage_total >= this -> 0xDD bit0 */
#define CHG_THRESHOLD        370000u   /* 0x5A550: ram_0208 (charge / ADC sum) -> 0x22A */
#define BL_FULL              0xFA1u    /* backlight duty 4001 (TIM14 ARR 3999 -> 100 %) */

/* IEEE-754 double constants (bit patterns) */
#define D_0_6   0x3FE3333333333333ull
#define D_3_2   0x400999999999999Aull
#define D_3_96  0x400FAE147AE147AEull
#define D_3_84  0x400EB851EB851EB8ull
#define D_3_74  0x400DEB851EB851ECull
#define D_3_62  0x400CF5C28F5C28F6ull
#define D_3_5   0x400C000000000000ull
#define D_1_0   0x3FF0000000000000ull
#define F_1_0   0x3F800000u
#define F_1000  0x447A0000u

static inline void rcc_enable(volatile uint32_t *reg, uint32_t bit)
{
    *reg |= bit;
    (void)(*reg & bit);           /* HAL-style read-back after a clock enable */
}

static inline void gpio_cfg(GPIO_TypeDef *port, GPIO_InitTypeDef *g, uint32_t pin)
{
    g->Pin = pin;
    HAL_GPIO_Init(port, g);
}

/* ---- ARMCC fplib compares (fn_08000730 / fn_08000758 / fn_080007b8) ----------------------
 * They return in the flags: both operands are mapped to an order-REVERSING unsigned key
 * (x >= 0: 0x8000..0 - x; x < 0: unchanged) and compared with cmp. No NaN handling. */
static inline uint64_t fp_dkey(uint64_t d)
{
    return ((int32_t)(uint32_t)(d >> 32) >= 0) ? 0x8000000000000000ull - d : d;
}
static inline uint32_t fp_fkey(uint32_t f)
{
    return ((int32_t)f >= 0) ? 0x80000000u - f : f;
}
/* fn_08000730(a, b) then "bls": a <= b */
static inline int d_le(uint64_t a, uint64_t b)  { return fp_dkey(b) <= fp_dkey(a); }
/* fn_08000758(a, b) then "bls": a >= b;  "bhs": a <= b */
static inline int d_ge(uint64_t a, uint64_t b)  { return fp_dkey(a) <= fp_dkey(b); }
static inline int d_rle(uint64_t a, uint64_t b) { return fp_dkey(a) >= fp_dkey(b); }
/* fn_080007b8(a, b) then "bhs": a <= b */
static inline int f_le(uint32_t a, uint32_t b)  { return fp_fkey(a) >= fp_fkey(b); }

/* ==========================================================================================
 *  app_main: boot sequence and superloop
 * ========================================================================================== */

/* 0800A518: app_main (called by main after the vector-table copy; never returns).
 * Boot: HAL_Init, 48 MHz clocks + LPTIM, IWDG, GPIO, TIM16 2 kHz tick, PWM timers; 200 ms;
 * PB0 low, 100 ms, PB2 high, 200 ms (IWDG kicked in between); display reset/init, NOR flash ID,
 * fn_08000e58, 10 ms; SPI2 + DMA, SPI1 display, fn_08002fbc; read 12 bytes of the asset NOR at
 * address 0 and reset unless they start with "XD0022V1"; battery sample + level, usage counter
 * from the config page; UI defaults; idle timer 550 (sleep 1.5 s after boot if nothing happens).
 * Loop: sleep when idle > 7 s (and not charging, no UI hold, UI state 0 or 4); UI tasks; the
 * 500 Hz task, UI dispatch, ... ; software watchdog; backlight hold; IWDG refresh. */
void fn_0800a518(void)
{
    HAL_Init();
    fn_08007830(SYSCLK_HZ, 0);
    iwdg_init();
    fn_08009528();                    /* GPIO */
    fn_08008d6c();                    /* TIM16 tick */
    fn_08007818();                    /* PWM timers */
    fn_08009c20(200);
    HAL_GPIO_WritePin(GPIOB, PIN(0), GPIO_PIN_RESET);
    HAL_IWDG_Refresh(hiwdg);
    fn_08009c20(100);
    HAL_GPIO_WritePin(GPIOB, PIN(2), GPIO_PIN_SET);
    HAL_IWDG_Refresh(hiwdg);
    fn_08009c20(200);
    fn_080065dc();
    fn_0800a6e0();
    fn_08000e58();
    fn_08009c20(10);
    fn_08007fde();
    fn_08006914();
    fn_08002fbc();
    fn_08007c60((uint32_t)NOR_HDR_BUF, 0, 12);
    if (fn_080013c0(NOR_HDR_BUF, L_0800b174, 8) != 0)
        NVIC_SystemReset();
    fn_08000fd4();
    fn_08007b0c();
    g_flags_db &= ~0x01u;
    fn_080079dc();
    if (g_ui_state == 0) {
        fn_0800638c();
        fn_080075a8();
    }
    g_flags_d9 |= 0x02;               /* arm the software watchdogs */
    g_flags_db |= 0x80;
    g_idle_10ms = IDLE_BOOT_10MS;
    fn_08000f0c();

    for (;;) {
        if (ram_00f9 == 0 && g_idle_10ms > IDLE_SLEEP_10MS && !(g_flags_dd & 0x08) &&
            fn_0800343c() == 0 && (g_ui_state == 0 || g_ui_state == 4)) {
            g_idle_10ms = 0;
            if (!(g_flags_dd & 0x08))
                fn_0800a02c();        /* sleep until woken */
        }
        fn_08009008();
        fn_08008868();                /* UI state dispatch */
        fn_0800a354();
        fn_080014a4();                /* g_wdog_main_10ms = 0 */
        fn_0800a758();
        if (ram_00f9 == 0) {
            if (g_bl_state == 2) {
                if (g_ui_state == 0)
                    fn_080014b0();
            } else if (g_flags_dd & 0x08) {
                g_idle_10ms = IDLE_CHG_10MS;
            }
        }
        fn_0800afa4();
        fn_08009874();
        HAL_IWDG_Refresh(hiwdg);
    }
}

/* 0800A6E0: read the 3-byte ID of the TFT panel (fn_0800aacc(4) = RDDID 0x04, bit-banged on the
 * panel's SCK/MOSI lines with CS PA15 -- not the asset NOR, whose JEDEC ID is 85 60 15) into
 * 0x20000155..157 and set the panel type in 0x20000154: 33 30 23 -> 0, 33 30 25 -> 1,
 * 83 76 0F -> 2, else unchanged. See display.c for the three init sequences. */
void fn_0800a6e0(void)
{
    fn_0800aacc(4);
    if (ram_0155 == 0x33 && ram_0156 == 0x30 && ram_0157 == 0x23) {
        ram_0154 = 0;
    } else if (ram_0155 == 0x33 && ram_0156 == 0x30 && ram_0157 == 0x25) {
        ram_0154 = 1;
    } else if (ram_0155 == 0x83 && ram_0156 == 0x76 && ram_0157 == 0x0F) {
        ram_0154 = 2;
    }
}

/* 08009008: main-loop task at 500 Hz (flag 0x20000106 set by the tick through fn_0800ad84). */
void fn_08009008(void)
{
    if (ram_0106 == 1) {
        ram_0106 = 0;
        fn_08000f74();
        fn_08006ae4();
    }
}

/* 0800A758: software watchdog, main-loop side: while armed, count main-loop passes; the 100 Hz
 * tick clears the count (fn_08001498). More than 30000 passes without a tick -> reset. */
void fn_0800a758(void)
{
    if (g_flags_d9 & 0x02) {
        uint32_t n = g_wdog_tick_loops + 1;
        g_wdog_tick_loops = n;
        if (n > WDOG_TICK_LOOPS) {
            g_wdog_tick_loops = 0;
            fn_0800727c();
        }
    }
}

/* 080088A4: software watchdog, tick side (100 Hz): while armed, if the main loop has not cleared
 * g_wdog_main_10ms (fn_080014a4) for more than 5 s -> reset. */
void fn_080088a4(void)
{
    if (g_flags_d9 & 0x02) {
        if (g_wdog_main_10ms > WDOG_MAIN_10MS) {
            g_wdog_main_10ms = 0;
            fn_0800727c();
        }
    }
}

/* 0800AFA4: second main-loop task at 500 Hz (0xDB bit3 set by the tick): PA7 debounce +
 * fn_08003258. */
void fn_0800afa4(void)
{
    if (g_flags_db & 0x08) {
        g_flags_db &= ~0x08u;
        fn_08009e44();
        fn_08003258();
    }
}

/* 08009874: while 0xDB bit4: toggle ram_0229 every 8 s (ram_0230 > 800 in 10 ms units) unless
 * ram_0228 == 1 (then just clear the timer), UI state 2/3 or firing. */
void fn_08009874(void)
{
    if (!(g_flags_db & 0x10))
        return;
    if (ram_0228 == 1) {
        ram_0230 = 0;
        return;
    }
    if (g_ui_state == 3 || g_ui_state == 2)
        return;
    if (g_flags_d8 & 0x20)
        return;
    if (ram_0230 > 800) {
        if (ram_0229 == 0) {
            ram_0229 = 1;
            ram_0230 = 0;
        } else {
            ram_0229 = 0;
            ram_0230 = 0;
        }
    }
}

/* ==========================================================================================
 *  Clocks and board bring-up
 * ========================================================================================== */

/* 08007830: SystemClock_Config: HSI 24 MHz (factory trim) -> PLL x2 -> SYSCLK 48 MHz, AHB/APB /1,
 * 1 wait state; LSI on and selected for LPTIM; then lptim_init. SYSCFG and PWR clocks on.
 * The two arguments (48000000, 0) are not used. */
void fn_08007830(uint32_t sysclk_hz, uint32_t unused)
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
    osc.PLLSource           = 0;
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

    lptim_init();
}

/* 080087B8: sleep clocks: SYSCLK to HSI 24 MHz, then oscillators with the PLL off (LSI on). */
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
    osc.PLLSource           = 0;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK)
        Error_Handler();
}

/* 08009528: GPIO bring-up. Clocks A/B/F; SWD pins (PA13/PA14) back to AF0; analog PA0 PA3 PA4
 * PB1 (switch ladder, coil sense, battery); outputs driven HIGH: PF3 PA5 (status LEDs, active low:
 * off), PB0, PB2; inputs with pull-up PA1 PA6; PA11 output (pull-up) driven HIGH; inputs with pull-up PA0 PA5 PA7 PA10 (sic: after the
 * analog / output setup above) and PA1; PA2 input pull-down (draw sensor); then the EXTI set-up
 * fn_080016ac. (GPIO_InitTypeDef.Alternate is never set: no AF mode is used here.) */
void fn_08009528(void)
{
    GPIO_InitTypeDef g;

    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOAEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOBEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOFEN);
    swd_pins_on();

    g.Mode = GPIO_MODE_ANALOG; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(0) | PIN(3));
    gpio_cfg(GPIOA, &g, PIN(4));
    gpio_cfg(GPIOB, &g, PIN(1));

    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOF, &g, PIN(3));
    gpio_set(GPIOF, PIN(3));
    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(5));
    gpio_set(GPIOA, PIN(5));
    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOB, &g, PIN(0));
    gpio_set(GPIOB, PIN(0));
    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOB, &g, PIN(2));
    gpio_set(GPIOB, PIN(2));

    g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_PULLUP; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(1) | PIN(6));
    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_PULLUP; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(11));
    gpio_set(GPIOA, PIN(11));
    g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_PULLUP; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(0) | PIN(5) | PIN(7) | PIN(10));
    g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_PULLUP; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(1));
    g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_PULLDOWN; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(2));

    fn_080016ac();
}

/* 080081CA: PA13 / PA14 to AF0 (SWCLK / SWDIO): the debug port works again. Called at every
 * GPIO bring-up (boot and each wake); fn_08008288 turns both pins into plain inputs before STOP. */
void swd_pins_on(void)
{
    GPIO_InitTypeDef g = {0};

    g.Mode = GPIO_MODE_AF_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH; g.Alternate = GPIO_AF0_SWD;
    gpio_cfg(GPIOA, &g, PIN(13));
    g.Mode = GPIO_MODE_AF_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH; g.Alternate = GPIO_AF0_SWD;
    gpio_cfg(GPIOA, &g, PIN(14));
}

/* 08007818: PWM timers: clocks, pins, TIM1 (heaters), TIM3 (status LEDs), TIM14 (backlight). */
void fn_08007818(void)
{
    fn_08007708();
    status_led_init_();
    fn_08008b50();
    fn_08008be8();
    fn_080088d4();
}

/* 08007708: TIM1, TIM14 and TIM3 clocks on. */
void fn_08007708(void)
{
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_TIM1EN);
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_TIM14EN);
    rcc_enable(&RCC->APBENR1, RCC_APBENR1_TIM3EN);
}

/* 0800776C: PWM pins: PA8 / PA9 AF2 (TIM1 CH1/CH2, heaters A/B), PF3 / PA5 AF13 (TIM3, status
 * LEDs), PF1 AF13 (TIM14 CH1, backlight). GPIOA/B clocks on. */
void status_led_init_(void)
{
    GPIO_InitTypeDef g = {0};

    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOAEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOBEN);
    g.Mode = GPIO_MODE_AF_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH; g.Alternate = GPIO_AF2_TIM1;
    gpio_cfg(GPIOA, &g, PIN(8));
    gpio_cfg(GPIOA, &g, PIN(9));
    g.Alternate = GPIO_AF13;
    gpio_cfg(GPIOF, &g, PIN(3));
    gpio_cfg(GPIOA, &g, PIN(5));
    g.Alternate = GPIO_AF13;
    gpio_cfg(GPIOF, &g, PIN(1));
}

/* 08008D6C: TIM16 tick: clock, time base + start, NVIC. */
void fn_08008d6c(void)
{
    fn_08008d44();
    fn_08008958();
    fn_08008d7c();
}

/* 08008D44: TIM16 clock on. */
void fn_08008d44(void)
{
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_TIM16EN);
}

/* 08008958: TIM16 time base: 48 MHz / 48 / 500 = 2 kHz update interrupt, started. */
void fn_08008958(void)
{
    HTIM16_H->Instance          = TIM16;
    HTIM16_H->Period            = TIM16_PERIOD;
    HTIM16_H->Prescaler         = TIM16_PRESCALER;
    HTIM16_H->ClockDivision     = 0;
    HTIM16_H->CounterMode       = 0;
    HTIM16_H->RepetitionCounter = 0;
    HTIM16_H->AutoReloadPreload = 0;
    if (HAL_TIM_Base_Init(htim16) != HAL_OK)          /* HAL_TIM_Base_Init */
        Error_Handler();
    if (HAL_TIM_Base_Start_IT(htim16) != HAL_OK)
        Error_Handler();
}

/* 08008D7C: TIM16 IRQ priority 3, enabled. */
void fn_08008d7c(void)
{
    HAL_NVIC_SetPriority(TIM16_IRQn, TIM16_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(TIM16_IRQn);
}

/* 08007FDE: asset NOR: SPI2 pins/clocks, SPI2 + DMA handles, NOR descriptor. */
void fn_08007fde(void)
{
    spi2_init_();
    fn_08007b8c();
    fn_08007620();
}

/* 08007620: NOR descriptor at 0x20000A8C: base 0, address mask 0x3FFFFF, 3 address bytes,
 * two counters cleared. */
void fn_08007620(void)
{
    ram_0aa0 = 0;
    ram_0a8c = 0;
    ram_0a90 = 0x003FFFFF;
    ram_0a94 = 3;
    ram_0a98 = 0;
}

/* 0800ABD8: SPI2 bring-up for the asset NOR: SYSCFG, GPIOA/B/F, SPI2, DMA1 clocks; PB8 output
 * (CS) driven high; PB6 AF3 = SPI2_MISO, PB7 AF1 = SPI2_MOSI, PF0 AF3 = SPI2_SCK (PY32F030 datasheet AF tables); all with
 * pull-down, very high speed. */
void spi2_init_(void)
{
    GPIO_InitTypeDef g = {0};

    rcc_enable(&RCC->APBENR2, RCC_APBENR2_SYSCFGEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOAEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOBEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOFEN);
    rcc_enable(&RCC->APBENR1, RCC_APBENR1_SPI2EN);
    rcc_enable(&RCC->AHBENR, RCC_AHBENR_DMAEN);

    g.Pull = GPIO_PULLDOWN; g.Pin = PIN(8); g.Mode = GPIO_MODE_OUTPUT_PP; g.Speed = 3;
    HAL_GPIO_Init(GPIOB, &g);                                 /* PB8: NOR CS */
    HAL_GPIO_WritePin(GPIOB, PIN(8), GPIO_PIN_SET);
    g.Mode = GPIO_MODE_AF_PP; g.Speed = 3; g.Alternate = 3;
    gpio_cfg(GPIOB, &g, PIN(6));                              /* PB6 AF3 */
    g.Mode = GPIO_MODE_AF_PP; g.Speed = 3; g.Alternate = 1;
    gpio_cfg(GPIOB, &g, PIN(7));                              /* PB7 AF1 */
    g.Pin = PIN(0); g.Mode = GPIO_MODE_AF_PP; g.Speed = 3; g.Alternate = 3;
    HAL_GPIO_Init(GPIOF, &g);                                 /* PF0 AF3 */
}

/* 08007B0C: usage counter from the config page: copy 0x0800FF00..0F, and if the record starts
 * with the magic 0xBBAA55BB, g_usage_total = record[1], else 0. */
void fn_08007b0c(void)
{
    fn_08007acc();
    if (g_cfg_copy[0] == CFG_MAGIC)
        g_usage_total = g_cfg_copy[1];
    else
        g_usage_total = 0;
}

/* 08007ACC: copy the 4-word config record at 0x0800FF00 to 0x20000CB0. */
void fn_08007acc(void)
{
    g_cfg_copy[0] = CFG_RECORD[0];
    g_cfg_copy[1] = CFG_RECORD[1];
    g_cfg_copy[2] = CFG_RECORD[2];
    g_cfg_copy[3] = CFG_RECORD[3];
}

/* 08007C60: read len bytes of the asset NOR at nor_addr into dst, in chunks of at most 0xFFFF
 * (fn_0800ad18 takes a 16-bit length). Chunk count / size / rest kept in 0x20000180..19C. */
void fn_08007c60(uint32_t dst, uint32_t nor_addr, uint32_t len)
{
    ram_0190 = 0;
    ram_019c = nor_addr;
    ram_0180 = (uint32_t)__rt_uidivmod(len, 0xFFFF);
    if (ram_0180 != 0) {
        ram_0188 = 0xFFFF;
        ram_018c = (uint32_t)(__rt_uidivmod(len, ram_0188) >> 32);
        for (uint8_t i = 0; i < ram_0180; i++)
            fn_0800ad18(ram_0188 * i + dst, ram_0188 * i + nor_addr, (uint16_t)ram_0188);
        if (ram_018c != 0)
            fn_0800ad18(ram_0188 * ram_0180 + dst, ram_0188 * ram_0180 + nor_addr,
                        (uint16_t)ram_018c);
    } else {
        fn_0800ad18(dst, nor_addr, (uint16_t)len);
    }
}

/* ==========================================================================================
 *  TIM16 tick (2 kHz) and the counters it drives
 * ========================================================================================== */

/* 08008834: SysTick (1 kHz HAL tick). */
void SysTick_Handler(void)
{
    HAL_IncTick();
}

/* 080089A0: TIM16 update IRQ, 2 kHz.
 *   every tick:      HAL_TIM_IRQHandler, fn_08001620
 *   /4  (500 Hz):    0xDB bit3 and 0x106 = 1 (two main-loop task requests), 0xDB bit4,
 *                    backlight fade step (fn_0800a410), fn_0800635c
 *   /2  (1 kHz):     6 s puff cutoff check, ms counter 0x12E, delay_ms countdown, counters
 *                    0x152 / 0xE0, 0xD8 bit7, fn_080027bc, PA2 hold counters, 0xF2 = 1,
 *                    fn_08002760, counter 0x13C
 *   /20 (100 Hz):    main-loop watchdog counter, idle timer, firing timer (10 s cutoff, usage
 *                    accumulation), 0xDC bit3, watchdog check, fn_080027f8, 0xD9 bit2,
 *                    clears the main-loop pass counter, PA? toggle counter, fn_0800633c */
void TIM16_IRQHandler(void)
{
    HAL_TIM_IRQHandler(htim16);
    fn_08001620();

    uint8_t d4 = (uint8_t)(ram_0139 + 1);
    ram_0139 = d4;
    if (d4 > 3) {
        ram_0139 = 0;
        fn_0800af88(1);
        fn_080098e8(1);
        fn_0800ad84(1);
        fn_0800a410();
        fn_0800635c();
    }

    uint8_t d2 = (uint8_t)(ram_0138 + 1);
    ram_0138 = d2;
    if (d2 <= 1)
        return;
    ram_0138 = 0;
    draw_release_();
    ram_012e++;
    fn_08009c68();
    fn_0800a334();
    fn_0800afcc();
    fn_0800ad90(1);
    fn_080027bc();
    draw_hold_count_();
    fn_0800821c(1);
    fn_08002760();
    if (ram_013c < SAT_U16)
        ram_013c++;

    uint8_t d10 = (uint8_t)(ram_013a + 1);
    ram_013a = d10;
    if (d10 <= 9)
        return;
    ram_013a = 0;
    g_wdog_main_10ms++;
    if (g_idle_10ms < SAT_U16)
        g_idle_10ms++;
    if (g_flags_d8 & 0x20) {                      /* firing */
        if (g_fire_10ms < SAT_U16)
            g_fire_10ms++;
        if (g_fire_10ms > FIRE_CUTOFF_10MS) {
            ram_01fe = FIRE_CUTOFF_10MS;
            if (ram_0228 == 0) {
                g_usage_total += 1000;
                ram_0230 += 1000;
            } else {
                g_usage_total += 0x686;
            }
            g_fire_10ms = 0;
            g_idle_10ms = 0;
            g_ui_state = 0x0B;
            fn_0800aaac();
        }
    }
    ram_00dc |= 0x08;
    fn_080088a4();
    fn_080027f8();
    g_flags_d9 |= 0x04;
    fn_08001498();                                /* g_wdog_tick_loops = 0 */
    fn_08007430();
    fn_0800633c();
}

/* 08009C68: 1 kHz: count g_delay_ms down to 0. */
void fn_08009c68(void)
{
    if (g_delay_ms != 0)
        g_delay_ms = g_delay_ms - 1;
}

/* 08009C20: delay_ms: wait until the 1 kHz tick has counted ms down (TIM16 must run). */
void fn_08009c20(uint32_t ms)
{
    g_delay_ms = ms;
    while (g_delay_ms != 0)
        ;
}

/* 08009C34: busy delay: n + 1 passes of 19 NOPs (~25 cycles, ~0.5 us at 48 MHz each). */
void fn_08009c34(uint32_t n)
{
    for (;;) {
        __asm volatile("nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n"
                       "nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n");
        uint32_t was = n;
        n = (uint16_t)(n - 1);
        if (was == 0)
            break;
    }
}

/* 0800A334: 1 kHz: saturating counter 0x20000152. */
void fn_0800a334(void)
{
    if (ram_0152 < SAT_U16)
        ram_0152++;
}

/* 0800AFCC: 1 kHz: free-running counter 0x200000E0. */
void fn_0800afcc(void)
{
    ram_00e0++;
}

/* 0800AF88: 0xDB bit3 = on (500 Hz task request, consumed by fn_0800afa4). */
void fn_0800af88(uint32_t on)
{
    g_flags_db = (g_flags_db & ~0x08u) | ((on << 3) & 0x08u);
}

/* 080098E8: 0xDB bit4 = on. */
void fn_080098e8(uint32_t on)
{
    g_flags_db = (g_flags_db & ~0x10u) | ((on << 4) & 0x10u);
}

/* 0800AD90: 0xD8 bit7 = on. */
void fn_0800ad90(uint32_t on)
{
    g_flags_d8 = (g_flags_d8 & ~0x80u) | ((on << 7) & 0x80u);
}

/* 0800AD84: 0x20000106 = v (500 Hz main-loop task request, see fn_08009008). */
__attribute__((noinline)) void fn_0800ad84(uint32_t v)
{
    ram_0106 = (uint8_t)v;
}

/* 0800821C: 0x200000F2 = v. */
__attribute__((noinline)) void fn_0800821c(uint32_t v)
{
    ram_00f2 = (uint16_t)v;
}

/* 08006FC8: 1 kHz: PA2 (draw sensor) level counters: low -> 0x246++ (saturating), and after
 * 500 ms low clear 0x24E and 0x248; high -> 0x244++ (saturating). */
void draw_hold_count_(void)
{
    if (HAL_GPIO_ReadPin(GPIOA, PIN(2)) == 0) {
        if (ram_0246 < SAT_U16)
            ram_0246++;
        if (ram_0246 > 500) {
            ram_024e = 0;
            ram_0248 = 0;
        }
    } else {
        if (ram_0244 < SAT_U16)
            ram_0244++;
    }
}

/* 08007020: 1 kHz, puff cutoff: in UI state 4 (and 0xF9 == 0, 0xDD bit3 clear) count PA2 high
 * time in 0x162 (a low level for > 2 ms resets it); more than 6000 ms -> UI state 0x0C. Outside
 * state 4 both counters are cleared. */
void draw_release_(void)
{
    if (g_ui_state != 4) {
        ram_0162 = 0;
        ram_0160 = 0;
        return;
    }
    if (ram_00f9 != 0 || (g_flags_dd & 0x08))
        return;
    if (HAL_GPIO_ReadPin(GPIOA, PIN(2)) == 0) {
        uint16_t lo = (uint16_t)(ram_0160 + 1);
        ram_0160 = lo;
        if (lo > 2) {
            ram_0162 = 0;
            ram_0160 = 0;
        }
    } else {
        ram_0160 = 0;
        uint16_t hi = (uint16_t)(ram_0162 + 1);
        ram_0162 = hi;
        if (hi > PUFF_CUTOFF_1MS) {
            ram_0162 = 0;
            g_ui_state = 0x0C;
            fn_0800aaac();
        }
    }
}

/* 08007430: 100 Hz: debounce of the input reported in 0xDD bit3 (3 samples): rising edge ->
 * 0xDA bit0 = 1 and, if 0xD9 bit6 was set (level was low), count an edge in 0xEE and clear
 * 0xD9 bit6 / 0xD8 bit1; falling -> 0xD9 bit6 = 1, 0xDA bit0 = 0. With edges counted, after
 * 10 s: 5 or more edges -> 0xD9 bit5; then restart. Only while 0xF9 == 0. */
void fn_08007430(void)
{
    if (ram_00f9 == 0) {
        if (g_flags_dd & 0x08) {
            ram_00ea++;
            if (ram_00ea > 2) {
                ram_00ec = 0;
                g_flags_da |= 0x01;
                if ((g_flags_da & 0x01) && (g_flags_d9 & 0x40)) {
                    ram_00ee++;
                    g_flags_d9 &= ~0x40u;
                    g_flags_d8 &= ~0x02u;
                }
            }
        } else {
            ram_00ec++;
            if (ram_00ec > 2) {
                ram_00ea = 0;
                g_flags_d9 |= 0x40;
                g_flags_da &= ~0x01u;
            }
        }
    }
    if (ram_00ee > 0) {
        ram_00f0++;
        if (ram_00f0 > 1000) {
            if (ram_00ee >= 5)
                g_flags_d9 |= 0x20;
            ram_00f0 = 0;
            ram_00ee = 0;
        }
    }
}

/* 0800A410: backlight state machine, 500 Hz (TIM14 duty via fn_08008230):
 *   0 idle; 1 full on (4001) -> 2; 2 hold until 0x21A (hold timer, counted elsewhere) is 0 -> 0;
 *   3 start breathing -> 4; 4 fade (fn_08001330 step 10) until 0x1C4 >= 200 -> 5;
 *   5 fade back (fn_08001378) until 0x1C4 == 0 -> 4; 6 off -> 0. */
void fn_0800a410(void)
{
    switch (g_bl_state) {
    case 0:
        break;
    case 1:
        fn_08008230(BL_FULL);
        ram_021a = BL_FULL;
        g_bl_state = 2;
        break;
    case 2:
        if (ram_021a < 1)
            g_bl_state = 0;
        break;
    case 3:
        g_bl_state = 4;
        ram_01c2 = 0;
        ram_01c4 = 0;
        break;
    case 4:
        fn_08001330(10, fn_08008230);
        if (ram_01c4 >= 200) {
            g_bl_state = 5;
            ram_01c2 = 0;
        }
        break;
    case 5:
        fn_08001378(10, fn_08008230);
        if (ram_01c4 <= 0) {
            g_bl_state = 4;
            ram_01c2 = 0;
        }
        break;
    case 6:
        ram_021a = 0;
        fn_08008230(0);
        g_bl_state = 0;
        break;
    default:
        break;
    }
}

/* ==========================================================================================
 *  Sleep (STOP mode) and wake
 * ========================================================================================== */

/* 0800A02C: sleep. Disarm the software watchdogs, stop the UI, de-initialise everything and park
 * the pins (fn_08008288: SWD pins become inputs -> the debug port is dead while asleep), disable
 * the EXTI0_1 IRQ, clear EXTI 0..2, SYSCLK to HSI. Then loop: resume SysTick, PWR clock, PWR_CR1
 * bit9, restart LPTIM1 (single shot, ARR 102 @ 256 Hz = 0.4 s, ARRM interrupt), STOP with the
 * low-power regulator (WFI), suspend SysTick, kick the IWDG -- until something clears g_stop_loop
 * (the EXTI wake callback). Wake: 48 MHz clocks, fn_08001580, short delay, full GPIO / TIM16 /
 * PWM / display / NOR / SPI1 bring-up (SWD pins back to AF0), battery sample and level,
 * fn_0800347c, fn_08009128; 0xDB bit5 (awake). If the UI was idle (state 0): state 1, wait,
 * and if PA2 (draw) is still high twice 200 loops apart, run the same coil check as
 * fn_08008694 and start firing (state 2). Re-arm the software watchdogs. */
void fn_0800a02c(void)
{
    volatile uint32_t tmp;

    g_flags_d9 &= ~0x02u;
    g_flags_db &= ~0x80u;
    fn_0800270c();
    fn_08008288();
    fn_08001be0();
    exti_sleep_config();
    ram_00d5 = 0;
    g_flags_da &= ~0x02u;
    g_flags_db &= ~0x20u;
    g_flags_db |= 0x01;
    SystemClock_Config_sleep();
    g_stop_loop = 1;
    while (g_stop_loop != 0) {
        HAL_ResumeTick();
        RCC->APBENR1 |= RCC_APBENR1_PWREN;
        tmp = RCC->APBENR1 & RCC_APBENR1_PWREN;
        PWR_CR1 |= 0x200;
        LPTIM1->CR &= ~1u;                       /* disable */
        LPTIM1->CR |= 1u;                        /* enable */
        delay_loop(0x10);
        LPTIM1->CR |= 2u;                        /* SNGSTRT */
        LPTIM1->IER |= 2u;                       /* ARRMIE */
        LPTIM1->ARR = LPTIM_WAKE_ARR;
        HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI);
        HAL_SuspendTick();
        if (HAL_IWDG_Refresh(hiwdg) != HAL_OK)
            Error_Handler();
    }
    (void)tmp;

    fn_08007830(SYSCLK_HZ, 0);
    fn_08001580();
    fn_08009c34(0x14);
    g_flags_db &= ~0x01u;
    fn_08009528();
    fn_08008d6c();
    fn_08007818();
    HAL_GPIO_WritePin(GPIOB, PIN(0), GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOB, PIN(2), GPIO_PIN_SET);
    fn_08000e58();
    fn_08007fde();
    fn_08006914();
    g_idle_10ms = 0;
    fn_08009174();
    fn_0800347c();
    fn_0800af74();
    fn_08009128();
    fn_08000f0c();
    g_flags_db |= 0x20;

    if (g_ui_state != 0) {
        g_flags_db |= 0x20;
    } else {
        g_ui_state = 1;
        fn_08009c34(500);
        ram_00d0 = 0;
        if (HAL_GPIO_ReadPin(GPIOA, PIN(2)) != 0) {
            fn_08009c34(200);
            if (HAL_GPIO_ReadPin(GPIOA, PIN(2)) != 0 && !(g_flags_d8 & 0x02) &&
                !(g_flags_d9 & 0x10)) {
                g_flags_d9 |= 0x10;
                if (!(g_flags_d8 & 0x08) && !(g_flags_d8 & 0x10)) {
                    g_flags_d8 |= 0x10;
                    fn_0800154c();
                    fn_08009038();
                    ram_013e = 0;
                    g_coil_a = fn_08006b90();
                    g_coil_b = fn_08006dac();
                    if (d_le(fn_08000708(g_coil_a), D_0_6) || d_le(fn_08000708(g_coil_b), D_0_6) ||
                        d_ge(fn_08000708(g_coil_a), D_3_2) || d_ge(fn_08000708(g_coil_b), D_3_2)) {
                        fn_080015f8();
                    } else {
                        fn_08008228();
                        g_fire_10ms = 0;
                        fn_08001480();
                        fn_0800148c();
                        g_flags_da &= ~0x02u;
                        g_flags_d8 |= 0x20;
                        g_ui_state = 2;
                    }
                }
            }
        }
    }
    g_flags_d9 |= 0x02;
}

/* 08008288: de-initialise for STOP and park the pins: DMA1 ch1 / SPI2 DMA / 0x200009B4 handles,
 * DMA1 reset + clock off, ADC de-init + clock off, TIM16 IRQ off + de-init + clock off, SPI1
 * (fn_08006888) and SPI2 (fn_0800ab2c) off. Pins (gpio_clr = BRR = low, gpio_set = BSRR = high):
 * PA7 PA10 inputs; PA6 input; PF0 PB6 PB7 PB8 (NOR bus and CS) outputs LOW; PA12 PA15 PB3 PB4
 * PB5 (TFT bus, CS, RESET, D/C) outputs LOW; PA11 HIGH; PB2 LOW; PB0 HIGH; PA8 PA9 (heater
 * gates) LOW; PA14 and PA13 inputs (SWD off); PF3 PA5 PF1 (LEDs, backlight; active low) HIGH = off. TIM1 CH1/CH2, TIM3 CH3, TIM14 CH1 stopped, de-initialised,
 * clocks off. */
void fn_08008288(void)
{
    GPIO_InitTypeDef g = {0};

    HAL_DMA_DeInit(hdma_adc);
    HAL_DMA_DeInit(hdma_spi2);
    HAL_DMA_DeInit(FW_HANDLE(0x200009B4));
    RCC->AHBRSTR |= RCC_AHBRSTR_DMARST;
    RCC->AHBRSTR &= ~RCC_AHBRSTR_DMARST;
    RCC->AHBENR &= ~RCC_AHBENR_DMAEN;
    delay_loop(10);
    HAL_ADC_DeInit(hadc);
    RCC->APBENR2 &= ~RCC_APBENR2_ADCEN;
    HAL_NVIC_DisableIRQ(TIM16_IRQn);
    HAL_TIM_Base_DeInit(htim16);                          /* HAL_TIM_Base_DeInit */
    RCC->APBENR2 &= ~RCC_APBENR2_TIM16EN;
    fn_08006888();
    fn_0800ab2c();

    g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_PULLUP; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(7) | PIN(10));
    g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(6));

    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOF, &g, PIN(0));
    gpio_cfg(GPIOB, &g, PIN(6));
    gpio_cfg(GPIOB, &g, PIN(7));
    gpio_cfg(GPIOB, &g, PIN(8));
    gpio_clr(GPIOF, PIN(0));
    gpio_clr(GPIOB, PIN(6));
    gpio_clr(GPIOB, PIN(7));
    gpio_clr(GPIOB, PIN(8));

    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(12));
    gpio_clr(GPIOA, PIN(12));
    gpio_cfg(GPIOA, &g, PIN(15));
    gpio_clr(GPIOA, PIN(15));
    gpio_cfg(GPIOB, &g, PIN(3));
    gpio_clr(GPIOB, PIN(3));
    gpio_cfg(GPIOB, &g, PIN(4));
    gpio_clr(GPIOB, PIN(4));
    gpio_cfg(GPIOB, &g, PIN(5));
    gpio_clr(GPIOB, PIN(5));

    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_PULLUP; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(11));
    gpio_set(GPIOA, PIN(11));
    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOB, &g, PIN(2));
    gpio_clr(GPIOB, PIN(2));
    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOB, &g, PIN(0));
    gpio_set(GPIOB, PIN(0));
    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(8) | PIN(9));
    gpio_clr(GPIOA, PIN(8) | PIN(9));

    g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(14));                 /* SWDIO -> input */
    gpio_cfg(GPIOA, &g, PIN(13));                 /* SWCLK -> input */

    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOF, &g, PIN(3));
    gpio_set(GPIOF, PIN(3));
    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &g, PIN(5));
    gpio_set(GPIOA, PIN(5));
    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOF, &g, PIN(1));
    gpio_set(GPIOF, PIN(1));

    HAL_TIM_PWM_Stop(htim1, TIM_CHANNEL_1);
    HAL_TIM_PWM_Stop(htim1, TIM_CHANNEL_2);
    HAL_TIM_PWM_DeInit(htim1);                           /* HAL_TIM_PWM_DeInit */
    RCC->APBENR2 &= ~RCC_APBENR2_TIM1EN;
    HAL_TIM_PWM_Stop(htim3, TIM_CHANNEL_3);
    HAL_TIM_PWM_DeInit(htim3);
    RCC->APBENR1 &= ~RCC_APBENR1_TIM3EN;
    HAL_TIM_PWM_Stop(htim14, TIM_CHANNEL_1);
    HAL_TIM_PWM_DeInit(htim14);
    RCC->APBENR2 &= ~RCC_APBENR2_TIM14EN;
}

/* 0800AB2C: SPI2 off: DMA handle and SPI2 de-init, SPI2 reset pulse, clock off, PF0 PB6 PB7 PB8
 * inputs (speed 3, Alternate 3), no pull.
 * Stock never sets GPIO_InitTypeDef.Pull here and reads a stale stack word. Its only caller,
 * fn_08008288, calls fn_08006888 (SPI1 off) just before, whose own GPIO_InitTypeDef sits at the
 * same stack address with Pull = 0, so on the real firmware Pull is always GPIO_NOPULL; the C
 * sets that explicitly (equiv.py's random stack makes this function KNOWN in isolation). */
void fn_0800ab2c(void)
{
    GPIO_InitTypeDef g;

    g.Pull = GPIO_NOPULL;

    HAL_DMA_DeInit(hdma_spi2);
    HAL_SPI_DeInit(hspi2);
    RCC->APBRSTR1 |= RCC_APBRSTR1_SPI2RST;
    RCC->APBRSTR1 &= ~RCC_APBRSTR1_SPI2RST;
    RCC->APBENR1 &= ~RCC_APBENR1_SPI2EN;
    g.Mode = GPIO_MODE_INPUT; g.Speed = 3; g.Alternate = 3;
    gpio_cfg(GPIOF, &g, PIN(0));
    g.Mode = GPIO_MODE_INPUT; g.Speed = 3; g.Alternate = 3;
    gpio_cfg(GPIOB, &g, PIN(6));
    g.Mode = GPIO_MODE_INPUT; g.Speed = 3; g.Alternate = 3;
    gpio_cfg(GPIOB, &g, PIN(7));
    g.Mode = GPIO_MODE_INPUT; g.Speed = 3; g.Alternate = 3;
    gpio_cfg(GPIOB, &g, PIN(8));
}

/* 08009A04: PA11 output (pull-up) driven LOW (gpio_clr = BRR). */
void fn_08009a04(void)
{
    GPIO_InitTypeDef g;

    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_PULLUP; g.Speed = GPIO_SPEED_HIGH;
    g.Pin = PIN(11);
    HAL_GPIO_Init(GPIOA, &g);
    gpio_clr(GPIOA, PIN(11));
}

/* 08009A30: PA11 output (pull-up) driven HIGH (gpio_set = BSRR). */
void fn_08009a30(void)
{
    GPIO_InitTypeDef g;

    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_PULLUP; g.Speed = GPIO_SPEED_HIGH;
    g.Pin = PIN(11);
    HAL_GPIO_Init(GPIOA, &g);
    gpio_set(GPIOA, PIN(11));
}

/* 08007604: once (latch 0x20000144): PA11 high (fn_08009a30). */
void fn_08007604(void)
{
    if (ram_0144 == 0) {
        fn_08009a30();
        ram_0144 = 1;
    }
}

/* 08007700: PVD IRQ -> HAL PVD handler. */
void PVD_IRQHandler(void)
{
    fn_0800482c();
}

/* ==========================================================================================
 *  Draw start: coil check
 * ========================================================================================== */

/* 08008694: start of a puff (from draw_debounce_). If the fault latch 0xD8 bit3 is set just run
 * fn_080075a8; if a fire request (bit4) is already pending do nothing. Otherwise latch bit4, run
 * fn_0800154c and the averaged sample fn_08009038, clear 0x13E, measure both coils
 * (fn_08006b90 / fn_08006dac, ohms as float) and require 0.6 < R < 3.2 for both; out of range ->
 * fn_080015f8 (fault). In range: fn_08008228, fire timer 0, firing (0xD8 bit5), UI state 2. */
void fn_08008694(void)
{
    if (g_flags_d8 & 0x08) {
        fn_080075a8();
        return;
    }
    if (g_flags_d8 & 0x10)
        return;
    g_flags_d8 |= 0x10;
    fn_0800154c();
    fn_08009038();
    ram_013e = 0;
    g_coil_a = fn_08006b90();
    g_coil_b = fn_08006dac();
    if (d_le(fn_08000708(g_coil_a), D_0_6) || d_le(fn_08000708(g_coil_b), D_0_6) ||
        d_ge(fn_08000708(g_coil_a), D_3_2) || d_ge(fn_08000708(g_coil_b), D_3_2)) {
        fn_080015f8();
        return;
    }
    fn_08008228();
    g_fire_10ms = 0;
    fn_08001480();
    fn_0800148c();
    g_flags_da &= ~0x02u;
    g_flags_d8 |= 0x20;
    g_ui_state = 2;
}

/* 08008228: fn_08009904. */
__attribute__((noinline)) void fn_08008228(void)
{
    fn_08009904();
}

/* 08009038: four samples of ram_0208 (~40 us apart), trimmed mean (drop min and max) ->
 * ram_011c. */
void fn_08009038(void)
{
    uint32_t s[4];

    s[0] = ram_0208;
    fn_08009c34(0x50);
    s[1] = ram_0208;
    fn_08009c34(0x50);
    s[2] = ram_0208;
    fn_08009c34(0x50);
    s[3] = ram_0208;
    ram_011c = fn_08009758(s, 4);
}

/* 08009758: sort a[0..n) ascending (bubble sort, 8-bit indices) and return the mean of
 * a[1..n-1) (drop min and max): sum / (n - 2). */
uint32_t fn_08009758(uint32_t *a, int n)
{
    uint32_t sum = 0;
    uint8_t i, j;

    for (j = 0; (int)j < n; j++) {
        for (i = 0; n - 1 - (int)j > (int)i; i++) {
            if (a[i] > a[i + 1]) {
                uint32_t t = a[i];
                a[i] = a[i + 1];
                a[i + 1] = t;
            }
        }
    }
    for (i = 1; n - 1 > (int)i; i++)
        sum += a[i];
    return (uint32_t)__rt_uidivmod(sum, (uint32_t)(n - 2));
}

/* 080092E8: 16-bit variant: sort, return the mean of a[2..n-2) (drop 2 min and 2 max):
 * sum / (n - 4). */
uint16_t fn_080092e8(uint16_t *a, int n)
{
    uint32_t sum = 0;
    uint8_t i, j;

    for (j = 0; (int)j < n; j++) {
        for (i = 0; n - 1 - (int)j > (int)i; i++) {
            if (a[i] > a[i + 1]) {
                uint16_t t = a[i];
                a[i] = a[i + 1];
                a[i + 1] = t;
            }
        }
    }
    for (i = 2; n - 2 > (int)i; i++)
        sum += a[i];
    return (uint16_t)__rt_uidivmod(sum, (uint32_t)(n - 4));
}

/* 08009EE0: double variant: sort a[0..n), return the mean of a[k..n-k) (drop k at each end).
 * Uses the ARMCC fplib (dadd, i2d, ddiv). */
uint64_t fn_08009ee0(uint64_t *a, int k, int n)
{
    uint64_t sum = 0;
    uint8_t j, i;
    uint32_t m;

    for (j = 0; (int)j < n; j++) {
        for (i = 0; n - 1 - (int)j > (int)i; i++) {
            if (!d_rle(a[i], a[i + 1])) {          /* a[i] > a[i+1] */
                uint64_t t = a[i];
                a[i] = a[i + 1];
                a[i + 1] = t;
            }
        }
    }
    /* first index is k itself (not truncated), later ones are 8-bit */
    for (m = (uint32_t)k; n - k > (int)m; m = (uint8_t)(m + 1))
        sum = fn_08000338(a[m], sum);
    return fn_08000570(sum, fn_08000660(n - (k << 1)));
}

/* 08009FB0: constant-power duty in 1/1000: target voltage v (float) against the battery voltage
 * Vb (fn_08006400): v > Vb -> 1.0, else (v / Vb)^2 (times a calibration factor 1.0, in double);
 * returns min(1000, 1000 * ratio). */
uint16_t fn_08009fb0(uint32_t v_target)
{
    uint32_t vb = fn_08006400();
    uint32_t ratio;

    if (!f_le(v_target, vb)) {
        ratio = F_1_0;
    } else {
        uint32_t vb2 = fn_08000242(vb, vb);
        uint32_t v2 = fn_08000242(v_target, v_target);
        uint32_t q = fn_080002bc(v2, vb2);
        ratio = fn_08000780(fn_080004a0(fn_08000708(q), D_1_0));
    }
    uint16_t duty = (uint16_t)fn_080006a4(fn_08000242(F_1000, ratio));
    if (duty > 1000)
        duty = 1000;
    return duty;
}

/* ==========================================================================================
 *  Battery, usage, misc
 * ========================================================================================== */

/* 08009174: battery measurement after wake: 1 ms, fn_08003450 (16-bit trimmed sample), battery
 * voltage (fn_08006400, float) -> g_batt_v and as double at 0x200002B8, fn_08003218 (PA6
 * check), battery level fn_080091ac. */
void fn_08009174(void)
{
    fn_08009c20(1);
    fn_08003450();
    g_batt_v = fn_08006400();
    uint64_t d = fn_08000708(g_batt_v);
    ram_02bc = (uint32_t)(d >> 32);
    ram_02b8 = (uint32_t)d;
    fn_08003218();
    fn_080091ac();
}

/* 080091AC: battery bars from g_batt_v: >= 3.96 V -> 5, >= 3.84 -> 4, >= 3.74 -> 3, >= 3.62 -> 2,
 * > 3.5 -> 1, else 0. */
void fn_080091ac(void)
{
    if (d_ge(fn_08000708(g_batt_v), D_3_96))
        g_batt_bars = 5;
    else if (d_ge(fn_08000708(g_batt_v), D_3_84))
        g_batt_bars = 4;
    else if (d_ge(fn_08000708(g_batt_v), D_3_74))
        g_batt_bars = 3;
    else if (d_ge(fn_08000708(g_batt_v), D_3_62))
        g_batt_bars = 2;
    else if (!d_rle(fn_08000708(g_batt_v), D_3_5))
        g_batt_bars = 1;
    else if (d_le(fn_08000708(g_batt_v), D_3_5))
        g_batt_bars = 0;
}

/* 08009128: after wake: if 2000 < ram_02d0 <= 3200 (and >= 300): ram_0218 = 2, and from UI state
 * 0 go to state 4. */
void fn_08009128(void)
{
    if (ram_02d0 < 300)
        return;
    if (ram_02d0 > 3200)
        return;
    if (ram_02d0 <= 2000)
        return;
    ram_0218 = 2;
    if (g_ui_state == 0) {
        g_ui_state = 4;
        fn_0800aaac();
    }
}

/* 0800AF74: clear 0x20000152 (1 kHz counter) and 0x20000151. */
void fn_0800af74(void)
{
    ram_0152 = 0;
    ram_0151 = 0;
}

/* 0800ADAC: usage limit: g_usage_total >= 226000 -> 0xDD bit0 = 1; else bit0 = 0 and
 * ram_022a = (ram_0208 > 370000). */
void fn_0800adac(void)
{
    if (g_usage_total >= USAGE_LIMIT) {
        g_flags_dd |= 0x01;
    } else {
        g_flags_dd &= ~0x01u;
        if (ram_0208 > CHG_THRESHOLD)
            ram_022a = 1;
        else
            ram_022a = 0;
    }
}

/* 08007B3C: UI refresh: 0xDA bit1, fn_0800270c, fn_080024f0, fn_08002074(g_batt_bars),
 * fn_08001c14(fn_0800167c()), fn_080075a8, clear 0x10D / 0x10C. */
void fn_08007b3c(void)
{
    g_flags_da |= 0x02;
    fn_0800270c();
    fn_080024f0();
    fn_08002074(g_batt_bars);
    int n = fn_0800167c();
    fn_08001c14(n);
    fn_080075a8();
    ram_010d = 0;
    ram_010c = 0;
}

/* 08009E44: 500 Hz (main loop): PA7 debounce. Low for > 5 samples (and 0x16A == 0): 0x16A = 1 and the idle
 * timer jumps to 695 (sleep 50 ms later). High for > 2 samples: clear both counters, and
 * 0x16A 1/2/3 -> 0. Counters saturate at 60000. */
void fn_08009e44(void)
{
    if (HAL_GPIO_ReadPin(GPIOA, PIN(7)) == 0) {
        if (ram_016c < 60000)
            ram_016c++;
        if (ram_016c > 5 && ram_016a == 0) {
            ram_016a = 1;
            ram_016e = 0;
            g_idle_10ms = IDLE_PA7_10MS;
        }
    } else {
        if (ram_016e < 60000)
            ram_016e++;
        if (ram_016e > 2) {
            ram_016e = 0;
            ram_016c = 0;
            if (ram_016a == 1 || ram_016a == 2 || ram_016a == 3)
                ram_016a = 0;
        }
    }
}
