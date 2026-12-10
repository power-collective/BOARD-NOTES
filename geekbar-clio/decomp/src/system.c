/*
 * system.c -- reset entry, main superloop, clocks, board bring-up, the 250 Hz / 10 kHz timer
 * ticks, STOP-mode sleep/wake and the interrupt entry stubs.
 *
 * (The REPLACES list must stay on one line: the Makefile reads it with sed.)
 */
/* REPLACES: main app_main clocks_init SystemClock_Config clock_to_hsi gpio_init enter_stop gpio_lowpower_exti fn_08006cd0 fn_08006d20 lptim_init tim16_init tim17_init HAL_TIM_PeriodElapsedCallback delay_loop delay_inner SysTick_Handler TIM16_IRQHandler TIM17_IRQHandler TIM1_BRK_UP_TRG_COM_IRQHandler EXTI0_1_IRQHandler EXTI2_3_IRQHandler EXTI4_15_IRQHandler DMA1_Channel1_IRQHandler DMA1_Channel2_3_IRQHandler ADC_COMP_IRQHandler LPTIM1_IRQHandler */
/*
 * ==========================================================================================
 *  TIMING AND POWER OVERVIEW (Geekbar Clio Platinum battery pod)
 * ==========================================================================================
 *
 *  Clocks: HSI 24 MHz (factory trim word 0x1FFF0F10) -> PLL x2 -> SYSCLK = HCLK = PCLK =
 *  48 MHz, 1 flash wait state. LSI on and selected as the LPTIM clock. SysTick 1 ms (HAL tick).
 *
 *  Ticks: TIM16 48 MHz/48/4000 = 250 Hz (4 ms): all the application counters, the button
 *  sampler (PA0) and the "battery sample due" flag. TIM17 48 MHz/24/200 = 10 kHz: pod_link_task
 *  (the single-wire UART link state machine). Both go through HAL_TIM_IRQHandler ->
 *  HAL_TIM_PeriodElapsedCallback, which tells them apart by .Instance.
 *
 *  Watchdog: IWDG LSI/32, reload 4000 -> ~3.9 s (iwdg_init, asm). Refreshed in app_main at the
 *  top of every loop and once more per tick (WF_KICK), and twice per STOP wake.
 *
 *  Sleep (enter_stop, called by ui_home): DMA/ADC/SPI1/SPI2/USART2/TIM16/TIM17 off, HSI only,
 *  pins parked (gpio_lowpower_exti), EXTI wake on PA0 (button), PA3 (pod line), PA11 (charger),
 *  SWD pins floating; STOP (low-power regulator, WFI) as long as PA11 is high; LPTIM is armed
 *  with ARR 0x66 each round (~0.4 s at LSI/128) and IWDG refreshed after each wake-up. Any EXTI
 *  wake clears SF_IN_STOP and ends the loop; then full clocks_init(), backlight on, UI state 0.
 * ==========================================================================================
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "system.h"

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

static inline void gpio_out(GPIO_TypeDef *port, GPIO_InitTypeDef *init, uint32_t pin, uint32_t level)
{
    gpio_cfg(port, init, pin);
    HAL_GPIO_WritePin(port, pin, level);
}

/* ==========================================================================================
 *  Reset entry
 * ========================================================================================== */

/* 0800020C: entered from the ARMCC __main after scatter-load. Copies the 48-entry vector table
 * from flash to SRAM 0x20000000 and points VTOR there (the image is built bootloader-ready;
 * no bootloader is installed), then runs app_main(), which never returns. */
int main(void)
{
    const uint32_t *flash_vectors = (const uint32_t *)0x08000000;
    for (uint8_t i = 0; i < 48; i++)
        g_vectors_ram[i] = flash_vectors[i];
    SCB->VTOR = 0x20000000;
    app_main();
    return 0;
}

/* ==========================================================================================
 *  Main program
 * ========================================================================================== */

/* 08008D40: app_main -- never returns.
 *
 *  Init: HAL_Init, clocks_init (everything), PA8 low, DMA1_CH1 IRQ off, gauge % = 0, intro
 *  phase on (MF_INTRO), nvm_find_latest, a 0x14-byte block at 0x200007A0 cleared.
 *  Warm restore: if the last reset was an IWDG reset (RCC_CSR.IWDGRSTF captured by
 *  reset_cause_capture) and the SRAM record at 0x200010B0 still carries magic 0x55AA55AA at
 *  +0x20 and trailer 0x12345678 at +0x3C, the gauge %, user mode and two counters come back from
 *  the RAM copy of the NVM record and the intro phase is skipped. Otherwise (cold boot): mode 1,
 *  one battery sample, gauge clamped to 100, NVM record loaded from flash and written back,
 *  tens digit of the gauge cached.
 *  Then: a few UI timers reset, display timeouts 7000 / 36000, UI state 4 (boot screen),
 *  SF_STARTUP set, backlight on.
 *
 *  Loop, every iteration:
 *    IWDG refresh;
 *    unless MF_INTRO: button_task, ui_housekeeping, session_task, pod_power_task;
 *    UI state switch: 0 ui_home, 1 ui_state1, 2 ui_state2, 4 ui_state4_boot, 7 ui_state7,
 *      8 ui_battery_screen (3, 5, 6, >= 9: nothing);
 *    if TF_TICK (set at 250 Hz by TIM16): clear it, fn_08001bb4, g_batt_cycles++, one
 *      battery_read(); samples > 2400 mV are kept (index advances), others overwritten next
 *      time; after 8 kept samples: average -> g_batt_avg_mv, and the pod watchdog: while a pod
 *      is present (g_flags bit1) count cycles, and after more than 60 (~2 s with no frame) drop
 *      the pod: clear link state, frame buffers, pod %, and go to UI state 2 with
 *      g_link_stats[0x20]/ram_01e7 set to 0/6 (no charger) or 3/8 (charger, gauge zeroed);
 *    if WF_KICK (set every tick): clear it, IWDG refresh;
 *    fn_080028c4 (display queue flush). */
void app_main(void)
{
    HAL_Init();
    clocks_init();
    HAL_GPIO_WritePin(GPIOA, PIN(8), GPIO_PIN_RESET);
    HAL_NVIC_DisableIRQ(DMA1_Channel1_IRQn);
    g_batt_pct16 = 0;
    ram_0280 = 0;
    g_misc_flags &= ~MISC_BIT3;
    HAL_IWDG_Refresh(hiwdg);
    ram_0164 = 0;
    g_mode_flags |= MF_INTRO;
    HAL_IWDG_Refresh(hiwdg);
    nvm_find_latest();
    HAL_IWDG_Refresh(hiwdg);
    g_misc_ctr16 = 0;
    __aeabi_memclr((void *)g_blk_07a0, 0x14);

    if ((g_reset_flags & RCC_CSR_IWDGRSTF) && g_warm_record[0x20 / 4] == WARM_MAGIC &&
            g_warm_record[0x3C / 4] == WARM_TRAILER) {
        /* warm restart after a watchdog reset: SRAM survived */
        g_batt_pct16 = FW_U16(0x20000450);          /* g_nvm_pct */
        g_mode       = FW_U8(0x20000454);           /* g_nvm_mode */
        ram_0380     = g_nvm_f3;
        ram_0370     = g_nvm_f4;
        g_mode_flags &= ~MF_INTRO;
    } else {
        g_mode = 1;
        batt_sample_task();
        g_nvm_pct = 0;
        if (g_batt_pct16 >= 100)
            g_batt_pct16 = 100;
        nvm_load((const uint32_t *)g_nvm_rec_ptr);
        nvm_write();
        ram_043f = (uint8_t)(g_batt_pct16 / 10);
    }

    ram_033c = 0;
    ram_033e = 0;
    g_batt_idx = 0;
    g_display_timeout  = DISP_TIMEOUT_INIT;
    g_display_timeout2 = DISP_TIMEOUT2_INIT;
    ram_0280 = 0;
    g_ui_state8 = 4;
    g_sys_flags |= SF_STARTUP;
    bl_on();
    ram_0244 = 0;
    ram_0350 = 0;

    for (;;) {
        HAL_IWDG_Refresh(hiwdg);
        if (!(FW_U8(0x200001D4) & MF_INTRO)) {
            button_task();
            ui_housekeeping();
            session_task();
            pod_power_task();
        }
        switch (g_ui_state8) {
        case 0: ui_home(); break;
        case 1: ui_state1(); break;
        case 2: ui_state2(); break;
        case 4: ui_state4_boot(); break;
        case 7: ui_state7(); break;
        case 8: ui_battery_screen(); break;
        default: break;
        }
        if (FW_U8(0x20000198) & TF_TICK) {
            g_tick_flags &= ~TF_TICK;
            fn_08001bb4();
            g_batt_cycles++;
            g_batt_samples[g_batt_idx] = battery_read();
            if (g_batt_samples[g_batt_idx] > BATT_SAMPLE_MIN_MV)
                g_batt_idx++;
            if (g_batt_idx >= BATT_SAMPLES) {
                g_batt_avg_mv = 0;
                for (g_batt_idx = 0; g_batt_idx < BATT_SAMPLES; g_batt_idx++)
                    g_batt_avg_mv += g_batt_samples[g_batt_idx];
                g_batt_avg_mv >>= 3;
                g_batt_idx = 0;
                if (FW_U8(0x200001CC) & FL_POD_PRESENT)
                    g_pod_idle16++;
                if ((FW_U8(0x200001CC) & FL_POD_PRESENT) && g_pod_idle16 > POD_IDLE_LIMIT) {
                    /* pod silent for > 60 battery cycles: treat it as removed */
                    ram_00cc = 0;
                    FW_U8(0x200001A0) = 0;
                    g_pod_pct16 = 0;
                    g_flags &= ~FL_POD_PRESENT;
                    g_pod_idle16 = 0;
                    ram_029c = 0;
                    __aeabi_memclr((void *)g_rx_frame, 0x14);
                    __aeabi_memclr((void *)g_rx_buf, 0x14);
                    ram_0354 = 0;
                    ram_0356 = 0;
                    g_link_stats[0x1A] = 0;
                    if (ram_0368 != 2)
                        ram_0368 = 0;
                    g_batt_mv16 = 0;
                    if (g_charger_flag == 0) {
                        g_link_stats[0x20] = 0;
                        ram_01e7 = 6;
                    } else {
                        g_link_stats[0x20] = 3;
                        ram_0368 = 0;
                        g_batt_pct16 = 0;
                        ram_01e7 = 8;
                    }
                    g_ui_state8 = 2;
                    ram_0280 = 0;
                    bl_on();
                }
            }
        }
        if (FW_U8(0x200001AC) & WF_KICK) {
            g_wdg_flags &= ~WF_KICK;
            HAL_IWDG_Refresh(hiwdg);
        }
        fn_080028c4();
    }
}

/* ==========================================================================================
 *  Board bring-up
 * ========================================================================================== */

/* 08007B5C: clocks_init -- the whole board bring-up (badly named: it is MX init + clocks).
 * Also re-run after every wake from STOP. reset_cause_capture() -> SystemClock_Config() ->
 * IWDG -> GPIO -> ~1 ms delay -> TIM16, TIM17, ADC+DMA, USART2, SPI1, SPI2, fn_08006584
 * (display state), lcd_init, the rectangle queue header at 0x20000C04 (fn_08006c00), LPTIM. */
void clocks_init(void)
{
    reset_cause_capture();
    SystemClock_Config();
    iwdg_init();
    gpio_init();
    delay_loop(200);
    tim16_init();
    tim17_init();
    adc_init();
    uart2_init();
    spi1_init();
    spi2_init();
    fn_08006584();
    lcd_init();
    g_rect_queue_ptr = 0x20000C04;
    fn_08006c00((void *)g_rect_queue_ptr);
    lptim_init();
}

/* 08007A00: run clocks. SYSCFG and PWR clocks on; HSI at 24 MHz (factory trim) -> PLL x2 ->
 * SYSCLK 48 MHz, AHB/APB /1, one flash wait state; LSI on and selected as the LPTIM clock.
 * (Byte-identical to the BD0053 / XF0013MB firmware.) */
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

/* 08007AE0: STOP-mode clocks. Switch SYSCLK to the HSI (24 MHz) first, then reconfigure the
 * oscillators with the PLL off (LSI stays on for LPTIM/IWDG). */
void clock_to_hsi(void)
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

/* 08005B78: lptim_init -- LPTIM1 clock on, LSI / 128 = 256 Hz, immediate update, NVIC
 * priority 1, IRQ on. ARR and the single-shot start are done per STOP round in enter_stop(). */
void lptim_init(void)
{
    rcc_enable(&RCC->APBENR1, RCC_APBENR1_LPTIMEN);
    HLPTIM->Instance   = LPTIM1;
    HLPTIM->Prescaler  = LPTIM_PRESCALER_DIV128;
    HLPTIM->UpdateMode = LPTIM_UPDATE_IMMEDIATE;
    if (HAL_LPTIM_Init(hlptim) != HAL_OK)
        Error_Handler();
    HAL_NVIC_SetPriority(LPTIM1_IRQn, LPTIM_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(LPTIM1_IRQn);
}

/* 08007FC0: tim16_init -- TIM16 time base 48 MHz / 48 / 4000 = 250 Hz update IRQ (priority 1),
 * started with HAL_TIM_Base_Start_IT. */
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
    if (HAL_TIM_Base_Init(htim16) != HAL_OK)
        Error_Handler();
    HAL_NVIC_SetPriority(TIM16_IRQn, TIM_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(TIM16_IRQn);
    if (HAL_TIM_Base_Start_IT(htim16) != HAL_OK)
        Error_Handler();
}

/* 0800804C: tim17_init -- TIM17 time base 48 MHz / 24 / 200 = 10 kHz update IRQ (priority 1),
 * started with HAL_TIM_Base_Start_IT. Drives pod_link_task. */
void tim17_init(void)
{
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_TIM17EN);
    HTIM17->Instance          = TIM17;
    HTIM17->Period            = TIM17_PERIOD;
    HTIM17->Prescaler         = TIM17_PRESCALER;
    HTIM17->ClockDivision     = 0;
    HTIM17->CounterMode       = 0;      /* up */
    HTIM17->RepetitionCounter = 0;
    HTIM17->AutoReloadPreload = 0;
    if (HAL_TIM_Base_Init(htim17) != HAL_OK)
        Error_Handler();
    HAL_NVIC_SetPriority(TIM17_IRQn, TIM_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(TIM17_IRQn);
    if (HAL_TIM_Base_Start_IT(htim17) != HAL_OK)
        Error_Handler();
}

/* 08005414: TIM16 / TIM17 update callback (via HAL_TIM_IRQHandler; the handle is told apart
 * by .Instance).
 *   TIM17 (10 kHz): pod_link_task().
 *   TIM16 (250 Hz):
 *     while SF_STARTUP: g_startup_ctr++, and past 50 ticks (200 ms): reset it, SF_STARTUP off,
 *       SF_STARTUP_DONE on;
 *     TF_TICK_C; g_tick_ctr16++; g_tick_seen = 1; g_wake_ticks++; g_hold_ticks++; g_up_ticks++;
 *     g_boot_ticks counts up to 200 (800 ms); afterwards, while MF_INTRO g_intro_ticks++
 *       else g_intro_ticks = g_intro_ticks2 = 0;
 *     g_hold_ticks = 0 unless g_hold_src != 0;
 *     g_nobatt_ticks++ while g_batt_mv16 == 0;
 *     g_ticks_a++, g_ticks_b++, g_screen_ticks++;
 *     TF_TICK (battery sample due, consumed by app_main), g_tick_flags2 bit0, SF_TICK,
 *       g_wdg_div++, g_idle_ctr++ (the sleep timer: 1900 -> 7.6 s), g_tick_flags3 bit0,
 *       TF_TICK_B, TF_TICK_D, g_tick_flags2 bit1, g_misc_ctr16++;
 *     g_wdg_div >= 1 (always): WF_KICK (app_main refreshes the IWDG), g_wdg_div = 0;
 *     PA0 (button, pull-up): low -> g_btn_high_ticks = 0, g_btn_low_ticks++ (saturating at
 *       65000); high -> g_btn_low_ticks = 0, g_btn_high_ticks++;
 *     while TF_BIT4: g_flag4_ticks++. */
void HAL_TIM_PeriodElapsedCallback(void *htim)
{
    volatile TIM_HandleHead *h = (volatile TIM_HandleHead *)htim;

    if (h->Instance == TIM17)
        pod_link_task();
    if (h->Instance != TIM16)
        return;

    if (FW_U8(0x200001B0) & SF_STARTUP) {
        g_startup_ctr++;
        if (g_startup_ctr > STARTUP_TICKS) {
            g_startup_ctr = 0;
            g_sys_flags &= ~SF_STARTUP;
            g_sys_flags |= SF_STARTUP_DONE;
        }
    }
    g_tick_flags |= TF_TICK_C;
    g_tick_ctr16++;
    g_tick_seen = 1;
    g_wake_ticks++;
    g_hold_ticks++;
    g_up_ticks++;
    if (g_boot_ticks < BOOT_SETTLE_TICKS) {
        g_boot_ticks++;
    } else if (FW_U8(0x200001D4) & MF_INTRO) {
        g_intro_ticks++;
    } else {
        g_intro_ticks = 0;
        g_intro_ticks2 = 0;
    }
    if (g_hold_src == 0)
        g_hold_ticks = 0;
    if (g_batt_mv16 == 0)
        g_nobatt_ticks++;
    g_ticks_a++;
    g_ticks_b++;
    g_screen_ticks++;
    g_tick_flags |= TF_TICK;
    g_tick_flags2 |= 1u;
    g_sys_flags |= SF_TICK;
    g_wdg_div++;
    g_idle_ctr++;
    g_tick_flags3 |= 1u;
    g_tick_flags |= TF_TICK_B;
    g_tick_flags |= TF_TICK_D;
    g_tick_flags2 |= 2u;
    g_misc_ctr16++;
    if (g_wdg_div >= 1) {
        g_wdg_flags |= WF_KICK;
        g_wdg_div = 0;
    }
    if (HAL_GPIO_ReadPin(GPIOA, PIN(0)) == 0) {
        g_btn_high_ticks = 0;
        if (g_btn_low_ticks < BTN_LOW_MAX)
            g_btn_low_ticks++;
    } else {
        g_btn_low_ticks = 0;
        g_btn_high_ticks++;
    }
    if (FW_U8(0x20000198) & TF_BIT4)
        g_flag4_ticks++;
}

/* 08006694: gpio_init -- run-mode pin setup (GPIOA/B/F and ADC clocks on). The init struct is
 * not zeroed by the stock code; .Alternate is only set (0) before the AF entries.
 *   PA4  input, no pull            (backlight / LCD power; bl_on() later drives it high)
 *   PA13 AF0, PA14 AF0             (SWDIO / SWCLK kept)
 *   PA0  input pull-up             (button, active low)
 *   PA11 input pull-up             (charger status, active low)
 *   PA5  analog                    (battery sense, ADC ch5)
 *   PA6  output                    (pod power switch; pod_power_off() drives it low)
 *   PB4, PB5, PA15 output, very high speed   (LCD control lines)
 *   PB3  AF0 (SPI1_SCK), PA12 AF0 (SPI1_MOSI)
 *   PF1  output, driven low;  PB0 output, driven low */
void gpio_init(void)
{
    GPIO_InitTypeDef init = { 0, 0, 0, 0, 0 };

    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOAEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOBEN);
    rcc_enable(&RCC->IOPENR, RCC_IOPENR_GPIOFEN);
    rcc_enable(&RCC->APBENR2, RCC_APBENR2_ADCEN);

    init.Mode = GPIO_MODE_INPUT; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(4));

    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    init.Alternate = GPIO_AF0;
    gpio_cfg(GPIOA, &init, PIN(13));
    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    init.Alternate = GPIO_AF0;
    gpio_cfg(GPIOA, &init, PIN(14));

    init.Mode = GPIO_MODE_INPUT; init.Pull = GPIO_PULLUP; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(0));
    init.Mode = GPIO_MODE_INPUT; init.Pull = GPIO_PULLUP; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(11));

    init.Mode = GPIO_MODE_ANALOG; init.Pull = GPIO_NOPULL;
    gpio_cfg(GPIOA, &init, PIN(5));

    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(6));
    pod_power_off();

    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_VERY_HIGH;
    gpio_cfg(GPIOB, &init, PIN(4));
    gpio_cfg(GPIOB, &init, PIN(5));
    gpio_cfg(GPIOA, &init, PIN(15));

    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    init.Alternate = GPIO_AF0;
    gpio_cfg(GPIOB, &init, PIN(3));
    gpio_cfg(GPIOA, &init, PIN(12));

    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_out(GPIOF, &init, PIN(1), GPIO_PIN_RESET);
    gpio_out(GPIOB, &init, PIN(0), GPIO_PIN_RESET);
}

/* 08005BD4: gpio_lowpower_exti -- pin park state and wake sources before STOP.
 *   PA8 output, driven high; bl_on() (PA4 high); pod_power_off() (PA6 low);
 *   PA2 input no pull (pod UART line);
 *   PF3, PA1, PA5, PA7, PA8 (again, now input!), PA9, PA10, PB2 input pull-down;
 *   PB0 output high; PA15, PB4, PB5, PB3, PA12 output low; PF1 output high (very high speed);
 *   PB8, PB6, PB7, PF0 input pull-down;
 *   clear EXTI pending 11, 3, 0;
 *   PA11 EXTI falling, pull-up      (charger status)
 *   PA0  EXTI falling, pull-up      (button press)
 *   PA3  EXTI rising (pod present, g_flags bit1) or both edges (no pod), no pull  (pod line)
 *   EXTI2_3 IRQ on (priority 1) only while g_hold_ctr < 11; EXTI0_1 and EXTI4_15 IRQs on,
 *   priority 1. */
void gpio_lowpower_exti(void)
{
    GPIO_InitTypeDef init;
    CLEAR(init);

    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_out(GPIOA, &init, PIN(8), GPIO_PIN_SET);
    bl_on();
    pod_power_off();

    init.Mode = GPIO_MODE_INPUT; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(2));

    init.Mode = GPIO_MODE_INPUT; init.Pull = GPIO_PULLDOWN; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOF, &init, PIN(3));
    gpio_cfg(GPIOA, &init, PIN(1));
    gpio_cfg(GPIOA, &init, PIN(5));
    gpio_cfg(GPIOA, &init, PIN(7));
    gpio_cfg(GPIOA, &init, PIN(8));
    gpio_cfg(GPIOA, &init, PIN(9));
    gpio_cfg(GPIOA, &init, PIN(10));
    gpio_cfg(GPIOB, &init, PIN(2));

    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_VERY_HIGH;
    gpio_out(GPIOB, &init, PIN(0), GPIO_PIN_SET);
    init.Mode = GPIO_MODE_OUTPUT_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_VERY_HIGH;
    gpio_out(GPIOA, &init, PIN(15), GPIO_PIN_RESET);
    gpio_out(GPIOB, &init, PIN(4), GPIO_PIN_RESET);
    gpio_out(GPIOB, &init, PIN(5), GPIO_PIN_RESET);
    gpio_out(GPIOB, &init, PIN(3), GPIO_PIN_RESET);
    gpio_out(GPIOA, &init, PIN(12), GPIO_PIN_RESET);
    gpio_out(GPIOF, &init, PIN(1), GPIO_PIN_SET);

    init.Mode = GPIO_MODE_INPUT; init.Pull = GPIO_PULLDOWN;
    gpio_cfg(GPIOB, &init, PIN(8));
    gpio_cfg(GPIOB, &init, PIN(6));
    gpio_cfg(GPIOB, &init, PIN(7));
    gpio_cfg(GPIOF, &init, PIN(0));

    EXTI->PR = PIN(11);
    EXTI->PR = PIN(3);
    EXTI->PR = PIN(0);

    init.Mode = GPIO_MODE_IT_FALLING; init.Pull = GPIO_PULLUP; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(11));
    init.Mode = GPIO_MODE_IT_FALLING; init.Pull = GPIO_PULLUP; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(0));
    init.Mode = (FW_U8(0x200001CC) & FL_POD_PRESENT) ? GPIO_MODE_IT_RISING : GPIO_MODE_IT_RISING_FALLING;
    init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(3));

    if (g_hold_ctr < 11) {
        HAL_NVIC_EnableIRQ(EXTI2_3_IRQn);
        HAL_NVIC_SetPriority(EXTI2_3_IRQn, EXTI_IRQ_PRIO, 0);
    }
    HAL_NVIC_EnableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_SetPriority(EXTI0_1_IRQn, EXTI_IRQ_PRIO, 0);
    HAL_NVIC_EnableIRQ(EXTI4_15_IRQn);
    HAL_NVIC_SetPriority(EXTI4_15_IRQn, EXTI_IRQ_PRIO, 0);
}

/* 08006D20: swd_pins_off -- PA14 then PA13 (SWCLK/SWDIO) to floating inputs before STOP.
 * SWD is therefore unusable while the board sleeps; fn_08006cd0() restores it. */
void fn_08006d20(void)
{
    GPIO_InitTypeDef init;
    CLEAR(init);
    init.Mode  = GPIO_MODE_INPUT;
    init.Pull  = GPIO_NOPULL;
    init.Speed = GPIO_SPEED_HIGH;
    gpio_cfg(GPIOA, &init, PIN(14));
    gpio_cfg(GPIOA, &init, PIN(13));
}

/* 08006CD0: swd_pins_on -- wake path: PA13 then PA14 back to AF0 (SWDIO/SWCLK). */
void fn_08006cd0(void)
{
    GPIO_InitTypeDef init;
    CLEAR(init);
    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    init.Alternate = GPIO_AF0;
    gpio_cfg(GPIOA, &init, PIN(13));
    init.Mode = GPIO_MODE_AF_PP; init.Pull = GPIO_NOPULL; init.Speed = GPIO_SPEED_HIGH;
    init.Alternate = GPIO_AF0;
    gpio_cfg(GPIOA, &init, PIN(14));
}

/* ==========================================================================================
 *  Sleep (STOP mode)
 * ========================================================================================== */

/* 08007BB8: enter_stop -- called by ui_home after the idle timeout (g_idle_ctr >= 1900 or
 * g_hold_ctr >= 11, unless g_flags bit6); returns after a wake and a full re-init.
 *
 *  1. ~0.3 ms delay; DMA de-init (ADC, SPI x2), DMA reset pulse, DMA clock off; ADC de-init +
 *     clock off; SPI2 and SPI1 de-init + clocks off; USART2 IRQ off, de-init, reset pulse,
 *     clock off; TIM16 and TIM17 IRQs off, de-init, clocks off.
 *  2. clock_to_hsi(); gpio_lowpower_exti(); SF_IN_STOP; ~0.3 ms; SWD pins floating;
 *     HAL_ResumeTick.
 *  3. While SF_IN_STOP: PWR clock on, PWR_CR1.VOS = 1 (low core voltage in STOP); LPTIM
 *     restart (disable, enable, ~0.1 ms, SNGSTRT, ARRM IRQ, ARR = 0x66 -> ~0.4 s at 256 Hz);
 *     if PA11 (charger status) reads high: STOP, low-power regulator, WFI; else clear
 *     SF_IN_STOP (charger present: do not sleep). Then two IWDG refreshes (~3.9 s timeout).
 *     An EXTI wake (PA0 / PA3 / PA11) clears SF_IN_STOP in its handler; an LPTIM wake leaves
 *     it set, so the loop refreshes the IWDG and stops again.
 *  4. HAL_SuspendTick; VOS back; EXTI IRQs off; clocks_init() (everything, incl. clocks and
 *     IWDG); DMA1_CH1 IRQ on; backlight on; SF_BIT2 off; g_wake_ticks, g_idle_ctr, ram_0320,
 *     ram_03c4, ram_0180 = 0; if g_pod[8] == 0x80 clear 8 bytes at 0x2000010A; LF_BIT3 off;
 *     SWD pins back.
 *  5. If SF_WOKE (an EXTI woke us): g_screen_ticks = 500 if PA11 low (charger) else 30000.
 *     Otherwise g_screen_ticks = 0 and ram_07d4 = 3 if g_charger_flag else 0.
 *     UI state 0 (home), ram_0280 = 0; if SF_WOKE: SF_STARTUP | SF_STARTUP_DONE, g_startup_ctr = 0.
 */
void enter_stop(void)
{
    delay_loop(50);
    HAL_DMA_DeInit(hdma_adc_msp_);
    HAL_DMA_DeInit(hdma_spi_b_);
    HAL_DMA_DeInit(hdma_spi_a_);
    RCC->AHBRSTR |= RCC_AHBRSTR_DMARST;
    RCC->AHBRSTR &= ~RCC_AHBRSTR_DMARST;
    RCC->AHBENR &= ~RCC_AHBENR_DMAEN;
    delay_loop(10);
    HAL_ADC_DeInit(hadc);
    RCC->APBENR2 &= ~RCC_APBENR2_ADCEN;
    HAL_SPI_DeInit(hspi2);
    HAL_SPI_DeInit(hspi1);
    RCC->APBENR2 &= ~RCC_APBENR2_SPI1EN;
    RCC->APBENR1 &= ~RCC_APBENR1_SPI2EN;
    HAL_NVIC_DisableIRQ(USART2_IRQn);
    HAL_UART_DeInit(huart2);
    RCC->APBRSTR1 |= RCC_APBRSTR1_USART2RST;
    RCC->APBRSTR1 &= ~RCC_APBRSTR1_USART2RST;
    delay_loop(5);
    RCC->APBENR1 &= ~RCC_APBENR1_USART2EN;
    HAL_NVIC_DisableIRQ(TIM16_IRQn);
    HAL_TIM_Base_DeInit(htim16);
    RCC->APBENR2 &= ~RCC_APBENR2_TIM16EN;
    HAL_NVIC_DisableIRQ(TIM17_IRQn);
    HAL_TIM_Base_DeInit(htim17);
    RCC->APBENR2 &= ~RCC_APBENR2_TIM17EN;

    clock_to_hsi();
    gpio_lowpower_exti();
    g_sys_flags |= SF_IN_STOP;
    delay_loop(50);
    fn_08006d20();                              /* SWD pins floating */
    HAL_ResumeTick();

    while (FW_U8(0x200001B0) & SF_IN_STOP) {
        rcc_enable(&RCC->APBENR1, RCC_APBENR1_PWREN);
        PWR->CR1 |= PWR_CR1_VOS;
        LPTIM1->CR &= ~LPTIM_CR_ENABLE;
        LPTIM1->CR |= LPTIM_CR_ENABLE;
        delay_loop(20);                         /* enable must sync to the LPTIM clock */
        LPTIM1->CR |= LPTIM_CR_SNGSTRT;
        LPTIM1->IER |= LPTIM_IER_ARRMIE;
        LPTIM1->ARR = LPTIM_WAKE_ARR;
        if (HAL_GPIO_ReadPin(GPIOA, PIN(11)) == 1)
            HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI);
        else
            g_sys_flags &= ~SF_IN_STOP;         /* charger present: stay awake */
        HAL_IWDG_Refresh(hiwdg);
        if (HAL_IWDG_Refresh(hiwdg) != HAL_OK)
            Error_Handler();
    }

    HAL_SuspendTick();
    PWR->CR1 &= ~PWR_CR1_VOS;
    HAL_NVIC_DisableIRQ(EXTI0_1_IRQn);
    HAL_NVIC_DisableIRQ(EXTI2_3_IRQn);
    HAL_NVIC_DisableIRQ(EXTI4_15_IRQn);
    clocks_init();
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);
    bl_on();
    g_sys_flags &= ~SF_BIT2;
    ram_0320 = 0;
    ram_03c4 = 0;
    g_wake_ticks = 0;
    ram_0180 = 0;
    g_idle_ctr = 0;
    if (g_pod[8] == 0x80)
        __aeabi_memclr((void *)0x2000010A, 8);
    g_link_flags &= ~LF_BIT3;
    fn_08006cd0();                              /* SWD pins back */

    if (FW_U8(0x200001B0) & SF_WOKE) {
        if (HAL_GPIO_ReadPin(GPIOA, PIN(11)) == 0)
            g_screen_ticks = WAKE_TIMEOUT_CHG;
        else
            g_screen_ticks = WAKE_TIMEOUT_NOCHG;
    } else {
        g_screen_ticks = 0;
        if (g_charger_flag != 0)
            ram_07d4 = 3;
        else
            ram_07d4 = 0;
    }
    g_ui_state8 = 0;
    ram_0280 = 0;
    if (FW_U8(0x200001B0) & SF_WOKE) {
        g_sys_flags |= SF_STARTUP;
        g_sys_flags |= SF_STARTUP_DONE;
        g_startup_ctr = 0;
    }
}

/* ==========================================================================================
 *  Delays
 * ========================================================================================== */

/* 08008BAA: delay_inner -- 44 iterations of nop / add / uxtb / cmp / blt (~6 cycles each) =
 * ~265 cycles, ~5.5 us at 48 MHz. The stock symbol takes r0 and ignores it. */
void delay_inner(void)
{
    for (uint8_t i = 0; i < 44; i++)
        __asm__ volatile ("nop");
}

/* 0800233A: delay_loop(n) -- n x delay_inner(): about n x 5.7 us at 48 MHz (n x 11.4 us on
 * the 24 MHz HSI inside enter_stop). Used with 5, 10, 20, 50, 200. */
void delay_loop(uint32_t n)
{
    while (n != 0) {
        n--;
        delay_inner();
    }
}

/* ==========================================================================================
 *  Interrupt handlers
 * ========================================================================================== */

/* 08007BB0: SysTick: only the HAL ms tick (the application ticks are TIM16 / TIM17). */
void SysTick_Handler(void)
{
    HAL_IncTick();
}

/* 08007FB0: TIM16 update IRQ, 250 Hz. */
void TIM16_IRQHandler(void)
{
    HAL_TIM_IRQHandler(htim16);
}

/* 0800803C: TIM17 update IRQ, 10 kHz. */
void TIM17_IRQHandler(void)
{
    HAL_TIM_IRQHandler(htim17);
}

/* 080080C4: TIM1 break/update/trigger/commutation IRQ (TIM1 is clocked but never started). */
void TIM1_BRK_UP_TRG_COM_IRQHandler(void)
{
    HAL_TIM_IRQHandler(htim1);
}

/* 080022E8: DMA1 channel 1 (ADC): HAL_DMA_IRQHandler(hadc.DMA_Handle). */
void DMA1_Channel1_IRQHandler(void)
{
    HAL_DMA_IRQHandler((void *)hadc_dma_handle);
}

/* 080022F8: DMA1 channels 2/3 (SPI2 RX then TX DMA handles; SPI1's display DMA goes through
 * the same channels on this part only if hspi2's handles point at them). */
void DMA1_Channel2_3_IRQHandler(void)
{
    HAL_DMA_IRQHandler((void *)hspi2_hdmarx);
    HAL_DMA_IRQHandler((void *)hspi2_hdmatx);
}

/* 08000444: ADC / COMP IRQ: HAL_ADC_IRQHandler(hadc) (AWD callback is an empty stub). */
void ADC_COMP_IRQHandler(void)
{
    HAL_ADC_IRQHandler(hadc);
}

/* 08005B68: LPTIM1 IRQ: HAL_LPTIM_IRQHandler(hlptim) (ARRM wakes the core from STOP; the
 * auto-reload callback is an empty stub). */
void LPTIM1_IRQHandler(void)
{
    HAL_LPTIM_IRQHandler(hlptim);
}

/* 0800239C: EXTI lines 0-1. Line 0 = PA0 (button, falling edge). Ends the STOP loop
 * (SF_IN_STOP off), flags a button wake (TF_BTN_WAKE, SF_WOKE), then the HAL clears the
 * pending bit. */
void EXTI0_1_IRQHandler(void)
{
    g_sys_flags &= ~SF_IN_STOP;
    g_tick_flags |= TF_BTN_WAKE;
    g_sys_flags |= SF_WOKE;
    HAL_GPIO_EXTI_IRQHandler(PIN(0));
}

/* 080023D8: EXTI lines 2-3. Line 3 = PA3 (pod line activity; line 2 is cleared too but never
 * configured). Ends the STOP loop, clears the button-wake flag, re-arms the pod UART
 * (uart_rearm_rx: PA2 back to input, USART2 RX restarted), then SF_WOKE and SF_STARTUP. */
void EXTI2_3_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(PIN(3));
    HAL_GPIO_EXTI_IRQHandler(PIN(2));
    g_sys_flags &= ~SF_IN_STOP;
    g_tick_flags &= ~TF_BTN_WAKE;
    uart_rearm_rx();
    g_sys_flags |= SF_WOKE;
    g_sys_flags |= SF_STARTUP;
}

/* 08002428: EXTI lines 4-15. Line 11 = PA11 (charger status, falling edge). Clears the
 * charger flag and the button hold counter, the button-wake flag (twice), ends the STOP loop,
 * sets SF_WOKE. */
void EXTI4_15_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(PIN(11));
    g_charger_flag = 0;
    g_tick_flags &= ~TF_BTN_WAKE;
    g_hold_ctr = 0;
    g_sys_flags &= ~SF_IN_STOP;
    g_tick_flags &= ~TF_BTN_WAKE;
    g_sys_flags |= SF_WOKE;
}
