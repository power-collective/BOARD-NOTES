/*
 * system.c -- BD0099 pod: reset entry, main loop, clocks, board bring-up, the PB6/PB7 one-wire
 * link to the base (TIM3 10 kHz), dock sensing, draw guard, STOP-mode sleep, small IRQ handlers.
 *
 * (The REPLACES list must stay on one line: the Makefile reads it with sed.)
 */
/* REPLACES: main app_main board_init gpio_init tim3_gpio_init pb5_exti_init enter_sleep fn_08004e38 fn_08005614 SystemClock_Config SystemClock_Config_sleep iwdg_init iwdg_init_sleep iwdg_task lptim_wake_init reset_cause_capture gpio_park_a_ gpio_park_b_ delay_loop delay_unit input_debounce pb6_gesture_task gesture_dispatch_ dfu_erase_boot_marker fn_08001f48 HAL_GPIO_EXTI_Callback SysTick_Handler TIM1_BRK_UP_TRG_COM_IRQHandler TIM3_IRQHandler LPTIM1_IRQHandler RTC_IRQHandler DMA1_Channel1_IRQHandler ADC_COMP_IRQHandler EXTI0_1_IRQHandler EXTI2_3_IRQHandler EXTI4_15_IRQHandler */
/*
 * ==========================================================================================
 *  HOW THE FIRMWARE RUNS
 * ==========================================================================================
 *  SysTick (1 kHz) sets event bits in g_events; app_main() tests-and-clears them in a loop:
 *
 *    bit  set when (d = g_tick_div after ++)  rate    task
 *     0   every tick                          1 kHz   (cleared only)
 *     1   d % 5 == 0                          200 Hz  fire_state_machine()
 *     2   d % 10 == 2                         100 Hz  iwdg_task() (draw guard) + IWDG refresh
 *     3   d % 40 == 3                         25 Hz   (cleared only)
 *     4   d % 100 == 5                        10 Hz   input_debounce() (dock sense, heartbeat)
 *     5   d % 1000 == 999                     1 Hz    g_idle_secs++ ; > 5 -> enter_sleep()
 *     6   d reaches 10000 (d = 1)             ~0.1 Hz cleared only while docked
 *     7   "stay in STOP" flag of enter_sleep(), cleared by HAL_GPIO_EXTI_Callback()
 *
 *  TIM3 (10 kHz) runs pb6_gesture_task(): the pulse-width one-wire link with the base on
 *  PB6 (sense) / PB7 (open-drain drive), including the 5 x long-pulse DFU trigger.
 * ==========================================================================================
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "system.h"

extern const uint32_t __app_vectors[48];   /* 0x08001000: the stock vector table (fw.S) */

/* ---- registers (raw addresses; RCC is G0-style) ------------------------------------------ */
#define REG32(a)        (*(volatile uint32_t *)(a))
#define RCC_AHBRSTR     REG32(0x40021028)
#define RCC_IOPENR      REG32(0x40021034)
#define RCC_AHBENR      REG32(0x40021038)
#define RCC_APBENR1     REG32(0x4002103C)
#define RCC_APBENR2     REG32(0x40021040)
#define RCC_CSR         REG32(0x40021060)
#define EXTI_PR         REG32(0x4002180C)
#define PWR_CR1         REG32(0x40007000)
#define GPIOA_IDR       REG32(0x50000010)
#define GPIOB_PUPDR     REG32(0x5000040C)
#define GPIOB_IDR       REG32(0x50000410)
#define PORTA           ((GPIO_TypeDef *)0x50000000)
#define PORTB           ((GPIO_TypeDef *)0x50000400)
#define PORTF           ((GPIO_TypeDef *)0x50001400)
#define SCB_VTOR        REG32(0xE000ED08)
#define PIN(n)          (1u << (n))

/* ---- HAL structures (Puya PY32F0 HAL layouts) -------------------------------------------- */
typedef struct {
    uint32_t OscillatorType, HSEState, HSEFreq, LSEState, LSEDriver, HSIState, HSIDiv,
             HSICalibrationValue, LSIState, PLLState, PLLSource;
} RCC_OscInitTypeDef;                                   /* 0x2C */
typedef struct { uint32_t ClockType, SYSCLKSource, AHBCLKDivider, APB1CLKDivider; } RCC_ClkInitTypeDef;
typedef struct {
    uint32_t PeriphClockSelection, reserved[3], LptimClockSelection, reserved2;
} RCC_PeriphCLKInitTypeDef;                             /* 0x18 */
typedef struct { uint32_t Instance, Prescaler, Reload; } IWDG_Head;
typedef struct { uint32_t Instance, Prescaler, UpdateMode; } LPTIM_Head;
typedef struct {
    uint32_t Instance, Prescaler, CounterMode, Period, ClockDivision, RepetitionCounter,
             AutoReloadPreload;
} TIM_Head;
typedef struct { uint32_t TypeErase, PageAddress, NbPages; } FLASH_EraseHead;

#define HIWDG   ((volatile IWDG_Head *)hiwdg)
#define HLPTIM  ((volatile LPTIM_Head *)hlptim)
#define HTIM3   ((volatile TIM_Head *)htim3)
#define HADC_DMA_HANDLE (*(void *volatile *)((uint8_t *)hadc + 0x30))
#define HSI_TRIM_24MHZ  (*(const volatile uint16_t *)0x1FFF0F10)

/* HAL-style clock enable: set the bit, read it back (the RM's post-enable delay). */
static inline void rcc_enable(volatile uint32_t *reg, uint32_t bit)
{
    *reg |= bit;
    (void)(*reg & bit);
}

/* ==========================================================================================
 *  Reset entry and main loop
 * ========================================================================================== */

/* 080011B4: copy the 48-entry vector table to SRAM 0x20000000, VTOR there, run the app. */
int main(void)
{
    uint32_t *sram_vectors = (uint32_t *)0x20000000;
    for (uint8_t i = 0; i < 48; i++)
        sram_vectors[i] = __app_vectors[i];
    SCB_VTOR = 0x20000000;
    app_main();
    return 0;
}

static inline int take_event(uint8_t bit)
{
    if (!(g_events & bit))
        return 0;
    g_events &= (uint8_t)~bit;
    return 1;
}

/* 08005774: boot, then the event dispatcher (table at the top of the file). */
void app_main(void)
{
    __asm volatile ("cpsie i" ::: "memory");
    HAL_Init();
    reset_cause_capture();
    g_awd_high_raw = 1694;                  /* ADC watchdog: VREFINT raw at ~2.9 V */
    board_init();
    g_link_class = 1;
    g_usage_counter = cfg_load();
    g_usage_pct = usage_pct(g_usage_counter);
    g_ram_01ba = 3780;

    for (;;) {
        take_event(EV_TICK);
        if (take_event(EV_200HZ))
            fire_state_machine();
        if (take_event(EV_100HZ)) {
            iwdg_task();
            HAL_IWDG_Refresh(hiwdg);
        }
        take_event(EV_25HZ);
        if (take_event(EV_10HZ))
            input_debounce();
        if (take_event(EV_1HZ)) {
            g_idle_secs++;
            if ((int)g_idle_secs > 5) {     /* ~6 s without activity */
                g_idle_secs = 0;
                g_events = (uint8_t)((g_events & ~EV_SLEEP) + EV_SLEEP);
                enter_sleep();
            }
        }
        if ((g_events & EV_10S) && (g_pwr_flags & 0x02))
            g_events &= (uint8_t)~EV_10S;
    }
}

/* 08005054: 1 ms tick. */
void SysTick_Handler(void)
{
    HAL_IncTick();
    g_tick_div++;
    g_events = (uint8_t)((g_events & ~EV_TICK) + EV_TICK);
    if ((int)g_tick_div % 5 == 0)
        g_events = (uint8_t)((g_events & ~EV_200HZ) + EV_200HZ);
    if ((int)g_tick_div % 10 == 2)
        g_events = (uint8_t)((g_events & ~EV_100HZ) + EV_100HZ);
    if ((int)g_tick_div % 40 == 3)
        g_events = (uint8_t)((g_events & ~EV_25HZ) + EV_25HZ);
    if ((int)g_tick_div % 100 == 5)
        g_events = (uint8_t)((g_events & ~EV_10HZ) + EV_10HZ);
    if ((int)g_tick_div % 1000 == 999)
        g_events = (uint8_t)((g_events & ~EV_1HZ) + EV_1HZ);
    if ((int)g_tick_div >= 10000) {
        g_tick_div = 1;
        g_events = (uint8_t)((g_events & ~EV_10S) + EV_10S);
    }
}

/* 0800207C: keep RCC_CSR[31:24] (reset flags), then clear them (RMVF). */
void reset_cause_capture(void)
{
    g_reset_cause = 0;
    g_reset_cause = RCC_CSR & 0xFF000000u;
    RCC_CSR |= PIN(23);
}

/* ==========================================================================================
 *  Clocks, watchdog, board bring-up
 * ========================================================================================== */

/* 0800502C: full bring-up; also re-run after every wake from STOP. */
void board_init(void)
{
    SystemClock_Config();
    iwdg_init(100);                         /* ~98 ms */
    gpio_init();
    heater_tim1_init();
    tim3_gpio_init();
    adc_init();
    pb5_exti_init();
    pa3_enable_write(1);
}

/* 08004ED0: HSI 24 MHz (factory trim) -> PLL x2 = 48 MHz, AHB/APB /1, 1 wait state; LSI on
 * and selected for LPTIM. */
void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};
    RCC_PeriphCLKInitTypeDef pclk = {0};

    rcc_enable(&RCC_APBENR2, PIN(0));       /* SYSCFG */
    rcc_enable(&RCC_APBENR1, PIN(28));      /* PWR */

    osc.OscillatorType      = 0x0A;         /* HSI | LSI */
    osc.HSIState            = 0x100;
    osc.HSIDiv              = 0;
    osc.HSICalibrationValue = (HSI_TRIM_24MHZ & 0x1FFF) | 0x8000;   /* 24 MHz trim */
    osc.HSEState            = 0;
    osc.LSIState            = 1;
    osc.LSEState            = 0;
    osc.PLLState            = 2;            /* on */
    osc.PLLSource           = 0;            /* HSI */
    if (HAL_RCC_OscConfig(&osc) != HAL_OK)
        Error_Handler();

    delay_loop(5);

    clk.ClockType      = 7;
    clk.SYSCLKSource   = 2;                 /* PLL */
    clk.AHBCLKDivider  = 0;
    clk.APB1CLKDivider = 0;
    if (HAL_RCC_ClockConfig(&clk, 1) != HAL_OK)
        Error_Handler();

    pclk.PeriphClockSelection = 0x200;      /* LPTIM */
    pclk.LptimClockSelection  = 0x40000;    /* LSI */
    if (HAL_RCCEx_PeriphCLKConfig(&pclk) != HAL_OK)
        Error_Handler();
}

/* 08004FB0: sleep clocks: SYSCLK = HSI 24 MHz, then PLL off (LSI stays on). */
void SystemClock_Config_sleep(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk;

    clk.ClockType      = 7;
    clk.SYSCLKSource   = 0;                 /* HSI */
    clk.AHBCLKDivider  = 0;
    clk.APB1CLKDivider = 0;
    if (HAL_RCC_ClockConfig(&clk, 1) != HAL_OK)
        Error_Handler();

    osc.OscillatorType      = 0x0A;
    osc.HSIState            = 0x100;
    osc.HSIDiv              = 0;
    osc.HSICalibrationValue = (HSI_TRIM_24MHZ & 0x1FFF) | 0x8000;
    osc.HSEState            = 0;
    osc.LSIState            = 1;
    osc.LSEState            = 0;
    osc.PLLState            = 1;            /* off */
    osc.PLLSource           = 0;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK)
        Error_Handler();
}

/* 080043BC: run watchdog, LSI/32 = 1 kHz, board_init passes 100 (~98 ms). */
void iwdg_init(uint32_t reload)
{
    HIWDG->Instance  = 0x40003000;
    HIWDG->Prescaler = 3;
    HIWDG->Reload    = reload;
    if (HAL_IWDG_Init(hiwdg) != HAL_OK)
        Error_Handler();
}

/* 080043E4: sleep watchdog, LSI/256 = 128 Hz, reload 125 * seconds capped at 0xFFF.
 * enter_sleep passes 5 -> 625 = ~4.9 s. */
void iwdg_init_sleep(uint32_t seconds)
{
    int reload = (int)(125u * seconds);
    if (reload > 0xFFF)
        reload = 0xFFF;
    HIWDG->Instance  = 0x40003000;
    HIWDG->Prescaler = 6;
    HIWDG->Reload    = (uint32_t)reload;
    if (HAL_IWDG_Init(hiwdg) != HAL_OK)
        Error_Handler();
}

/* 08004BFC: GPIO/ADC/DMA/SYSCFG clocks; PB6/PB7 plain inputs, unused pins pulled down,
 * PA2 (dock sense) input pull-up, PA0 analog (ADC ch0). The init struct is only partly
 * written (Alternate never), exactly as stock; no mode used here reads Alternate. */
void gpio_init(void)
{
    GPIO_InitTypeDef init;

    __asm volatile ("nop");
    rcc_enable(&RCC_IOPENR, PIN(0));        /* GPIOA */
    rcc_enable(&RCC_IOPENR, PIN(1));        /* GPIOB */
    rcc_enable(&RCC_IOPENR, PIN(5));        /* GPIOF */
    rcc_enable(&RCC_APBENR2, PIN(20));      /* ADC */
    rcc_enable(&RCC_AHBENR, PIN(0));        /* DMA */
    rcc_enable(&RCC_APBENR2, PIN(0));       /* SYSCFG */

    init.Mode  = GPIO_MODE_INPUT;
    init.Speed = 2;
    init.Pull  = GPIO_NOPULL;
    init.Pin   = PIN(6) | PIN(7);           /* PB6 link sense, PB7 link drive (re-set by tim3_gpio_init) */
    HAL_GPIO_Init(PORTB, &init);
    init.Pull  = GPIO_PULLDOWN;
    init.Pin   = PIN(4) | PIN(5) | PIN(6) | PIN(7) | PIN(12);   /* PA4-7, PA12 unused */
    HAL_GPIO_Init(PORTA, &init);
    init.Pin   = PIN(0) | PIN(1) | PIN(4);  /* PF0, PF1, PF4 unused */
    HAL_GPIO_Init(PORTF, &init);

    init.Mode  = GPIO_MODE_INPUT;
    init.Pull  = GPIO_PULLUP;
    init.Speed = 2;
    init.Pin   = PIN(2);                    /* PA2: dock sense, low = on the base */
    HAL_GPIO_Init(PORTA, &init);

    init.Mode  = GPIO_MODE_ANALOG;
    init.Pull  = GPIO_NOPULL;
    init.Pin   = PIN(0);                    /* PA0: ADC ch0 (coil sense) */
    HAL_GPIO_Init(PORTA, &init);
}

/* 08001B60: link pins (PB6 input, PB7 open-drain driven high = released) and TIM3 as a
 * 10 kHz update interrupt (48 MHz / 48 / 100) that runs pb6_gesture_task(). */
void tim3_gpio_init(void)
{
    GPIO_InitTypeDef init = {0};

    init.Mode  = GPIO_MODE_INPUT;
    init.Pull  = GPIO_NOPULL;
    init.Speed = 2;
    init.Pin   = PIN(6);
    HAL_GPIO_Init(PORTB, &init);
    HAL_GPIO_WritePin(PORTB, PIN(7), GPIO_PIN_SET);
    init.Mode  = GPIO_MODE_OUTPUT_OD;
    init.Pull  = GPIO_NOPULL;
    init.Speed = 2;
    init.Pin   = PIN(7);
    HAL_GPIO_Init(PORTB, &init);

    __asm volatile ("nop");
    rcc_enable(&RCC_APBENR1, PIN(1));       /* TIM3 */
    HAL_NVIC_EnableIRQ(TIM3_IRQn);
    HAL_NVIC_SetPriority(TIM3_IRQn, 1, 0);

    HTIM3->Instance          = 0x40000400;
    HTIM3->Period            = 99;
    HTIM3->Prescaler         = 47;
    HTIM3->ClockDivision     = 0;
    HTIM3->CounterMode       = 0;
    HTIM3->RepetitionCounter = 0;
    HTIM3->AutoReloadPreload = 0;
    if (HAL_TIM_Base_Init(htim3) != HAL_OK)
        Error_Handler();
    if (fn_08003ebc(htim3) != HAL_OK)       /* HAL_TIM_Base_Start_IT */
        Error_Handler();

    g_link_state = 1;
    g_link_flags &= (uint8_t)~LF_TX;
}

/* 08004420: PB5 (draw sensor) rising-edge EXTI, no pull; EXTI4_15 priority 1. */
void pb5_exti_init(void)
{
    GPIO_InitTypeDef init;

    EXTI_PR    = PIN(5);
    init.Mode  = GPIO_MODE_IT_RISING;
    init.Pull  = GPIO_NOPULL;
    init.Speed = 2;
    init.Pin   = PIN(5);
    HAL_GPIO_Init(PORTB, &init);
    HAL_NVIC_EnableIRQ(EXTI4_15_IRQn);
    HAL_NVIC_SetPriority(EXTI4_15_IRQn, 1, 0);
}

/* 08004DAC: wake path: PA13/PA14 back to AF0 (SWD). */
void gpio_park_a_(void)
{
    GPIO_InitTypeDef init = {0};
    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = 2; init.Alternate = 0;
    init.Pin  = PIN(13);
    HAL_GPIO_Init(PORTA, &init);
    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = 2; init.Alternate = 0;
    init.Pin  = PIN(14);
    HAL_GPIO_Init(PORTA, &init);
}

/* 08004DFC: sleep path: PA14 then PA13 to input pull-down (SWD lost while asleep). */
void gpio_park_b_(void)
{
    GPIO_InitTypeDef init = {0};
    init.Mode  = GPIO_MODE_INPUT;
    init.Pull  = GPIO_PULLDOWN;
    init.Speed = 2;
    init.Pin   = PIN(14);
    HAL_GPIO_Init(PORTA, &init);
    init.Pin   = PIN(13);
    HAL_GPIO_Init(PORTA, &init);
}

/* 08005604: 44-iteration busy wait. */
void delay_unit(void)
{
    for (uint8_t i = 0; i < 44; i++)
        __asm volatile ("nop");
}

/* 08001DEE: n x delay_unit(). */
void delay_loop(uint32_t n)
{
    while (n--)
        delay_unit();
}

/* 08001F48 (sleep): stop and de-init TIM3 (link tick), TIM3 clock off, PB6 as both-edge EXTI
 * wake source, PB7 released to a plain input. */
void fn_08001f48(void)
{
    GPIO_InitTypeDef init = {0};

    fn_08003ee8(htim3);                     /* HAL_TIM_Base_Stop_IT */
    HAL_TIM_Base_DeInit(htim3);
    HAL_NVIC_DisableIRQ(TIM3_IRQn);
    RCC_APBENR1 &= ~PIN(1);
    EXTI_PR    = PIN(6);
    init.Mode  = GPIO_MODE_IT_RISING_FALLING;
    init.Pull  = GPIO_NOPULL;
    init.Pin   = PIN(6);
    HAL_GPIO_Init(PORTB, &init);
    init.Mode  = GPIO_MODE_INPUT;
    init.Pull  = GPIO_NOPULL;
    init.Pin   = PIN(7);
    HAL_GPIO_Init(PORTB, &init);
    HAL_NVIC_SetPriority(EXTI4_15_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI4_15_IRQn);
}

/* ==========================================================================================
 *  Dock sense, draw guard
 * ========================================================================================== */

/* 08001CA8, 10 Hz: PA2 low = sitting on the base (charging). Docked: after 4 ticks set
 * g_pwr_flags bit1, clear the draw lockout; send a heartbeat (link code 1) whenever the
 * hold-off runs out. Undocked for 5 ticks (after having been docked): battery > 4270 mV ->
 * send code 8 ("full"), else mark the line dead (LF_LINE_DEAD). */
void input_debounce(void)
{
    if (!(GPIOA_IDR & PIN(2))) {            /* PA2 low: docked */
        if ((int)g_dock_low_cnt < 5)
            g_dock_low_cnt++;
        if ((int)g_dock_low_cnt < 3) {
            g_pwr_flags &= (uint8_t)~0x02;
        } else if (g_dock_low_cnt == 4) {
            g_dock_high_cnt = 0;
            g_locked = 0;
            g_pb5_edges = 0;
            g_pwr_flags = (uint8_t)((g_pwr_flags & ~0x02) + 0x02);
        }
        g_sys_flags &= (uint8_t)~0x02;
        if ((int)g_link_holdoff > 0) {
            g_link_holdoff--;
        } else {
            g_idle_secs = 0;
            g_link_holdoff = 10;
            fn_08004e38(1);                 /* heartbeat */
        }
    } else {                                /* PA2 high: off the base */
        if ((int)g_dock_high_cnt < 6)
            g_dock_high_cnt++;
        if (g_dock_high_cnt == 5 && g_dock_low_cnt != 0) {
            g_dock_low_cnt = 0;
            g_idle_secs = 0;
            if ((int)g_batt_mv > 4270) {
                fn_08004e38(8);
                g_link_flags &= (uint8_t)~LF_LINE_DEAD;
            } else {
                g_link_flags = (uint8_t)((g_link_flags & ~LF_LINE_DEAD) + LF_LINE_DEAD);
            }
        }
        g_pwr_flags &= (uint8_t)~0x02;
    }
}

/* 0800482C, 100 Hz (event bit 2; the IWDG refresh follows in app_main): the draw guard.
 * Unless locked out: more than 30 PB5 rising edges with the window between 4 and 7 s ->
 * lockout; window past 7 s -> restart. PB5 high continuously for 14 s -> lockout + sleep.
 * PB5 low for 0.5 s resets edges, window and hold time. */
void iwdg_task(void)
{
    if (g_locked != 0)
        return;
    g_lock_window++;
    if ((int)g_pb5_edges > 30 && (int)g_lock_window > 400 && (int)g_lock_window <= 700) {
        g_lock_window = 0;
        g_pb5_edges = 0;
        g_locked = 1;
    } else if ((int)g_lock_window > 700) {
        g_pb5_edges = 0;
        g_lock_window = 0;
    }
    if (GPIOB_IDR & PIN(5)) {               /* drawing */
        g_pb5_low_ticks = 0;
        g_idle_secs = 0;
        if ((int)g_draw_hold < 1500)
            g_draw_hold++;
        if (g_draw_hold == 1400) {          /* 14 s */
            g_draw_hold = 0;
            g_locked = 1;
            enter_sleep();
        }
    } else {
        g_pb5_low_ticks++;
        if ((int)g_pb5_low_ticks >= 50) {
            g_pb5_low_ticks = 0;
            g_pb5_edges = 0;
            g_draw_hold = 0;
            g_lock_window = 0;
        }
    }
}

/* ==========================================================================================
 *  PB6/PB7 one-wire link with the base (TIM3, 10 kHz: counters are 0.1 ms)
 * ========================================================================================== */

/* 08005614: power level. Link class 2 and link up: 3350 (usage <= 20000) or 3100 (worn);
 * otherwise 3000. Copied to g_setpoint. */
void fn_08005614(void)
{
    if ((int)(g_link_class & 3) > 1 && (g_link_flags & LF_LINK_UP)) {
        if (g_usage_counter > 20000)
            g_power_base = 3100;
        else
            g_power_base = 3100 + 250;
    } else {
        g_power_base = 3100 - 100;
    }
    g_setpoint = g_power_base;
}

/* 08004E38: link_send(code): start a TX of `code` (1..8; data pulse code x 10 ms, 7 = 70 ms),
 * pull-up on PB6/PB7 line (PB7 PUPDR = 01), set the heartbeat hold-off for that code. */
void fn_08004e38(uint32_t code)
{
    g_link_code  = (uint8_t)code;
    g_link_state = 1;
    g_link_flags = (uint8_t)((g_link_flags & ~LF_TX) + LF_TX);
    g_link_ram_02d7 = 0;
    GPIOB_PUPDR = (GPIOB_PUPDR & ~(3u << 14)) | (1u << 14);
    switch (code) {
    case 1: g_link_holdoff = 10; break;
    case 2: g_link_holdoff = 70; break;
    case 3: g_link_holdoff = 50; break;
    case 4: g_link_holdoff = 30; break;
    case 5: g_link_holdoff = 50; break;
    case 6: g_link_holdoff = 50; break;
    case 7: g_link_holdoff = 10; break;
    case 8: g_link_holdoff = 10; break;
    default: break;
    }
}

#define PB7_DRIVE_LOW()  HAL_GPIO_WritePin(PORTB, PIN(7), GPIO_PIN_RESET)
#define PB7_RELEASE()    HAL_GPIO_WritePin(PORTB, PIN(7), GPIO_PIN_SET)

/* 080017B0, 10 kHz: the link state machine. See notes_system.md for the frame format.
 * RX frame from the base: low 2..4 ms, high 2.5..3.5 ms, data low: <= 15 ms class 1,
 * 15..40 ms class 2, > 40 ms "long". 5 consecutive long frames erase the boot marker and
 * reset into the bootloader (DFU). The pod acks each frame with a 2 ms low on PB7. */
void pb6_gesture_task(void)
{
    uint32_t lvl = (HAL_GPIO_ReadPin(PORTB, PIN(6)) << 2) & LF_PB6;
    g_link_flags = (uint8_t)((g_link_flags & ~LF_PB6) | lvl);

    if (g_link_flags & LF_PB6) {
        if ((int)g_link_high < (int)LINK_SAT)
            g_link_high++;
        if (g_link_high == LINK_SAT) {      /* line idle high >= 0.5 s */
            g_link_low = 0;
            g_link_state = 1;
            if ((g_link_flags & LF_LINE_DEAD) && (int)g_ram_0240 > 0) {
                fn_08004e38(7);
                g_link_flags &= (uint8_t)~LF_LINE_DEAD;
            }
        }
    } else {
        if ((int)g_link_low < (int)LINK_SAT)
            g_link_low++;
        if (g_link_low == LINK_SAT) {       /* line low >= 0.5 s: off the base */
            g_link_high = 0;
            g_link_state = 0;
            g_link_flags = (uint8_t)((g_link_flags & ~LF_LINE_DEAD) + LF_LINE_DEAD);
            g_link_long_cnt = 0;
            if (g_link_flags & LF_LINK_UP)
                g_link_flags &= (uint8_t)~LF_LINK_UP;
        }
    }

    if (!(g_link_flags & LF_TX)) {
        /* ---- receive ---- */
        switch (g_link_state) {
        case 0:                             /* wait for 10 ms of idle-high */
            if ((int)g_link_high > 100)
                g_link_state = 1;
            break;
        default:
        case 1:                             /* idle: wait for the sync low */
            if (!(g_link_flags & LF_PB6)) {
                g_link_state = 2;
                g_link_high = 0;
                g_link_low = 0;
                g_idle_secs = 0;
            }
            break;
        case 2:                             /* sync low 2..4 ms */
            if ((g_link_flags & LF_PB6) && (int)g_link_low > 20 && (int)g_link_low < 40) {
                g_link_state = 3;
                g_link_high = 0;
            }
            break;
        case 3:                             /* gap high 2.5..3.5 ms */
            if (!(g_link_flags & LF_PB6) && (int)g_link_high > 25 && (int)g_link_high < 35) {
                g_link_state = 4;
                g_link_low = 0;
            }
            break;
        case 4:                             /* data low: measure it */
            if (g_link_flags & LF_PB6) {
                g_link_state = 5;
                g_link_high = 0;
                if ((int)g_link_low > 400) {        /* > 40 ms: long */
                    g_link_long_cnt++;
                    if ((int)g_link_long_cnt >= 5) {
                        g_link_long_cnt = 0;
                        dfu_erase_boot_marker();
                        HAL_NVIC_SystemReset();
                    }
                } else {
                    uint8_t cls;
                    g_link_long_cnt = 0;
                    cls = (int)g_link_low > 150 ? 2 : 1;
                    if (g_ram_023c != 0 && g_fire_state != 0 && (int)(g_link_class & 3) != cls)
                        fn_08005614();
                    g_link_class = cls;
                }
            }
            break;
        case 5:                             /* 1.2 ms after the data, ack low */
            if ((int)g_link_high >= 12) {
                PB7_DRIVE_LOW();
                g_link_state = 6;
                g_link_low = 0;
            }
            break;
        case 6:                             /* ack 2 ms, release */
            if ((int)g_link_low > 20) {
                g_link_high = 0;
                g_link_state = 1;
                PB7_RELEASE();
            }
            break;
        }
    } else {
        /* ---- transmit ---- */
        switch (g_link_state) {
        default:
        case 1:                             /* start: sync low */
            g_link_state = 2;
            PB7_DRIVE_LOW();
            g_link_low = 0;
            break;
        case 2:                             /* sync 3 ms */
            if ((int)g_link_low >= 30) {
                PB7_RELEASE();
                g_link_state = 3;
                g_link_high = 0;
            }
            break;
        case 3:                             /* gap 3 ms, then data low */
            if ((int)g_link_high >= 30) {
                g_link_state = 4;
                g_link_low = 0;
                if (g_link_code == 7)
                    g_link_tx_len = 700;
                else
                    g_link_tx_len = (uint16_t)(g_link_code * 100);
                PB7_DRIVE_LOW();
            }
            break;
        case 4:                             /* data low code x 10 ms */
            if ((int)g_link_low >= (int)g_link_tx_len) {
                g_link_state = 5;
                g_link_high = 0;
                PB7_RELEASE();
                g_link_ack = 1;
            }
            break;
        case 5: {                           /* wait for the base's ack (0.8..3 ms after) */
            GPIOB_PUPDR = GPIOB_PUPDR & ~(3u << 14);
            __asm volatile ("nop");
            if (!(g_link_flags & LF_PB6) && (int)g_link_high >= 8 && (int)g_link_high <= 30) {
                g_link_state = 6;
                g_link_low = 0;
            } else if ((int)g_link_high > 1000) {   /* no ack in 100 ms */
                g_link_flags &= (uint8_t)~LF_LINK_UP;
                g_link_state = 1;
                g_link_flags &= (uint8_t)~LF_TX;
            }
            break;
        }
        case 6:                             /* ack low 0.8..3 ms: link up */
            if ((g_link_flags & LF_PB6) && (int)g_link_low >= 8 && (int)g_link_low <= 30) {
                g_link_state = 1;
                g_link_high = 0;
                g_link_low = 0;
                g_link_flags &= (uint8_t)~LF_TX;
                if (!(g_link_flags & LF_LINK_UP)) {
                    g_link_flags = (uint8_t)((g_link_flags & ~LF_LINK_UP) + LF_LINK_UP);
                    g_link_flags &= (uint8_t)~LF_TX;
                }
            }
            break;
        }
    }
}

/* 080043A0: HAL_TIM_PeriodElapsedCallback: TIM3 -> link tick. */
void gesture_dispatch_(void *htim)
{
    if (htim == htim3)
        pb6_gesture_task();
}

/* 08001708: erase the boot-marker page 0x08000F80 (all 0xA5 = valid app); the stock
 * bootloader then stays in AN3155 on PB6 after reset. */
void dfu_erase_boot_marker(void)
{
    FLASH_EraseHead erase = { 2 /* page */, 0x08000F80, 1 };
    uint32_t page_error;

    if (HAL_FLASH_Unlock() != HAL_OK)
        Error_Handler();
    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK)
        Error_Handler();
    if (HAL_FLASH_Lock() != HAL_OK)
        Error_Handler();
    if (page_error != 0xFFFFFFFFu)
        Error_Handler();
}

/* ==========================================================================================
 *  Sleep (STOP mode)
 * ========================================================================================== */

/* 08001754: LPTIM1 = LSI / 128 = 256 Hz, IRQ priority 1, clock on. */
void lptim_wake_init(void)
{
    HLPTIM->Instance   = 0x40007C00;
    HLPTIM->Prescaler  = 0xE00;
    HLPTIM->UpdateMode = 0;
    if (HAL_LPTIM_Init(hlptim) != HAL_OK)
        Error_Handler();
    HAL_NVIC_SetPriority(LPTIM1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(LPTIM1_IRQn);
    __asm volatile ("nop");
    rcc_enable(&RCC_APBENR1, PIN(31));
}

/* 0800512C: sleep; returns after a wake pin fired and the board was re-initialised.
 *  1. clear g_sys_flags bit2; ADC watchdog threshold = 4914000 / (batt mV - 1050), max 1694
 *  2. PA3/SWD park + PA2 falling-edge wake; DMA reset + clock off; ADC de-init + clock off;
 *     TIM1/PA1 off; TIM3 off + PB6 both-edge wake; PB5 rising-edge wake (unless locked)
 *  3. HSI 24 MHz without PLL, IWDG ~4.9 s, LPTIM
 *  4. EV_SLEEP = PB5 low || locked; loop: LPTIM 4 s single shot, STOP (LPR, WFI), IWDG refresh
 *  5. LPTIM IRQ + clock off, PWR_CR1 bit 9 off, EXTI0_1/2_3 IRQs off, board_init, SWD back */
void enter_sleep(void)
{
    g_sys_flags &= (uint8_t)~0x04;
    g_awd_high_raw = (uint16_t)(4914000 / ((int)g_batt_mv - 1050));
    if ((int)g_awd_high_raw > 1694)
        g_awd_high_raw = 1694;

    fn_080047c0();
    HAL_DMA_DeInit(hdma_adc);
    RCC_AHBRSTR |= PIN(0);
    RCC_AHBRSTR &= ~PIN(0);
    RCC_AHBENR  &= ~PIN(0);
    delay_loop(10);
    HAL_ADC_DeInit(hadc);
    RCC_APBENR2 &= ~PIN(20);
    fn_08004ba8();
    fn_08001f48();
    fn_080046fc();
    SystemClock_Config_sleep();
    iwdg_init_sleep(5);
    lptim_wake_init();

    int stay = !(GPIOB_IDR & PIN(5)) || g_locked != 0;
    g_events = (uint8_t)((g_events & ~EV_SLEEP) | ((stay << 7) & EV_SLEEP));

    while (g_events >> 7) {
        HAL_ResumeTick();
        fn_08004768(4);                     /* 4 x 256 / 256 Hz = 4 s */
        HAL_PWR_EnterSTOPMode(1u << 14, 1);
        HAL_SuspendTick();
        if (HAL_IWDG_Refresh(hiwdg) != HAL_OK)
            Error_Handler();
    }

    HAL_NVIC_DisableIRQ(LPTIM1_IRQn);
    RCC_APBENR1 &= ~PIN(31);
    PWR_CR1 &= ~PIN(9);
    HAL_NVIC_DisableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_DisableIRQ(EXTI2_3_IRQn);
    board_init();
    gpio_park_a_();
}

/* 08002E9C: wake sources: PB6 (link line), PA2 (dock), PB5 (draw) unless locked out. */
void HAL_GPIO_EXTI_Callback(uint32_t pin)
{
    if (pin == PIN(6) || (g_locked == 0 && pin == PIN(5)) || pin == PIN(2))
        g_events &= (uint8_t)~EV_SLEEP;
    g_last_exti_pin = (uint16_t)pin;
}

/* ==========================================================================================
 *  Interrupt handlers
 * ========================================================================================== */

/* 08001EE8: nothing on lines 0-1. */
void EXTI0_1_IRQHandler(void)
{
}

/* 08001EEC: line 2 = PA2 dock wake. */
void EXTI2_3_IRQHandler(void)
{
    if (EXTI_PR & PIN(2))
        HAL_GPIO_EXTI_IRQHandler(PIN(2));
}

/* 08001F08: line 6 = PB6 link wake; line 5 = PB5 draw sensor (edges counted). */
void EXTI4_15_IRQHandler(void)
{
    if (EXTI_PR & PIN(6))
        HAL_GPIO_EXTI_IRQHandler(PIN(6));
    if (EXTI_PR & PIN(5)) {
        g_pb5_edges++;
        HAL_GPIO_EXTI_IRQHandler(PIN(5));
    }
}

/* 080052B0: TIM1 update (3 kHz heater PWM period): HAL, then g_pwr_flags bit2. */
void TIM1_BRK_UP_TRG_COM_IRQHandler(void)
{
    HAL_TIM_IRQHandler(htim1);
    g_pwr_flags = (uint8_t)((g_pwr_flags & ~0x04) + 0x04);
}

/* 080052D0 */
void TIM3_IRQHandler(void)
{
    HAL_TIM_IRQHandler(htim3);
}

/* 08004758 */
void LPTIM1_IRQHandler(void)
{
    HAL_LPTIM_IRQHandler(hlptim);
}

/* 08004D9C: vector slot 18 (RTC). */
void RTC_IRQHandler(void)
{
    hal_irq2_irqhandler(H_HAL_IRQ2);
}

/* 08001DB4: hadc.DMA_Handle. */
void DMA1_Channel1_IRQHandler(void)
{
    HAL_DMA_IRQHandler(HADC_DMA_HANDLE);
}

/* 080011EC */
void ADC_COMP_IRQHandler(void)
{
    HAL_ADC_IRQHandler(hadc);
}
