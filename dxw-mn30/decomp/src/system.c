/* system.c -- application-level system code of the DXW-MN30 firmware: MSP init callbacks, the timer
 * tick callback, the IRQ handlers that pass a HAL handle, the STOP-mode sleep loop and the ADC set-up.
 * The Puya HAL / CMSIS / ARM library code around it (RCC, TIM, NVIC, PWR, LPTIM, SystemInit, scatter-load)
 * stays in asm; see tools/notes_system.md and tools/proposed_system.txt.
 *
 * REPLACES: HAL_MspInit HAL_TIM_Base_MspInit HAL_TIM_PeriodElapsedCallback LPTIM1_IRQHandler TIM14_IRQHandler TIM1_BRK_UP_TRG_COM_IRQHandler sys_sleep_until_wake adc_init */
#include "system.h"

/* HAL_MspInit (called by HAL_Init): enable the SYSCFG and PWR clocks, each followed by the HAL's
 * read-back of the enable bit. */
void HAL_MspInit(void)
{
    RCC_APBENR2 |= RCC_APBENR2_SYSCFGEN;
    (void)(RCC_APBENR2 & RCC_APBENR2_SYSCFGEN);
    RCC_APBENR1 |= RCC_APBENR1_PWREN;
    (void)(RCC_APBENR1 & RCC_APBENR1_PWREN);
}

/* HAL_TIM_Base_MspInit (called by HAL_TIM_Base_Init for both timers; the handle is ignored): enable the
 * TIM1 and TIM14 clocks and both timer IRQs at priority 0. */
void HAL_TIM_Base_MspInit(void *htim)
{
    RCC_APBENR2 |= RCC_APBENR2_TIM1EN;
    (void)(RCC_APBENR2 & RCC_APBENR2_TIM1EN);
    RCC_APBENR2 |= RCC_APBENR2_TIM14EN;
    (void)(RCC_APBENR2 & RCC_APBENR2_TIM14EN);
    NVIC_EnableIRQ(TIM1_BRK_UP_TRG_COM_IRQn);
    NVIC_SetPriority(TIM1_BRK_UP_TRG_COM_IRQn, 0);
    NVIC_EnableIRQ(TIM14_IRQn);
    NVIC_SetPriority(TIM14_IRQn, 0);
}

/* HAL_TIM_PeriodElapsedCallback.
 * TIM1 update: count ticks; while the output stage is on, run the per-channel step of every channel
 *   selected in ram_out_mask; every 2nd update run the display refresh and the input/UI pass.
 * TIM14 update: while the output stage is on, check each driven channel's sense input (PA5/PA4/PA2);
 *   a channel whose sense pin reads low trips: all outputs off, fault bit set, fault display started. */
void HAL_TIM_PeriodElapsedCallback(hal_handle_t *htim)
{
    if (htim->Instance == TIM1_BASE) {
        ram_tick_cnt = ram_tick_cnt + 1;
        if (ram_power_on) {
            if (ram_out_mask & 1) coilA_pwm_tick();
            if (ram_out_mask & 2) coilB_pwm_tick();
            if (ram_out_mask & 4) coilC_pwm_tick();
        }
        ram_disp_div = ram_disp_div + 1;
        if (ram_disp_div >= 2) {
            ram_disp_div = 0;
            disp_scan_step();
            draw_sensor_tick();
        }
    }
    if (htim->Instance == TIM14_BASE && ram_power_on) {
        if (ram_ch1_on == 1 && !(GPIOA_IDR & (1u << 5))) {
            coils_all_off();
            ram_fault_mask |= 1;
            ram_fault_show = 10;
            ram_ch1_fault = 5;
        }
        if (ram_ch2_on == 1 && !(GPIOA_IDR & (1u << 4))) {
            coils_all_off();
            ram_fault_mask |= 2;
            ram_fault_show = 10;
            ram_ch2_fault = 5;
        }
        if (ram_ch3_on == 1 && !(GPIOA_IDR & (1u << 2))) {
            coils_all_off();
            ram_fault_mask |= 4;
            ram_fault_show = 10;
            ram_ch3_fault = 5;
        }
    }
}

/* LPTIM1_IRQHandler: hands &hlptim to the hidden LPTIM IRQ routine. */
void LPTIM1_IRQHandler(void)
{
    hid_lptim_irq(g_hlptim);
}

/* TIM14_IRQHandler: HAL_TIM_IRQHandler(&htim14). */
void TIM14_IRQHandler(void)
{
    HAL_TIM_IRQHandler(g_htim14);
}

/* TIM1_BRK_UP_TRG_COM_IRQHandler: HAL_TIM_IRQHandler(&htim1). */
void TIM1_BRK_UP_TRG_COM_IRQHandler(void)
{
    HAL_TIM_IRQHandler(g_htim1);
}

/* Sleep: repeat { ADC off, LPTIM off, hidden pre-sleep calls, SysTick off, STOP (low-power regulator,
 * WFI), SysTick on, IWDG refresh } until a wake condition holds: PF3 (draw sensor) high, PF1 different
 * from ram_pf1_level, or PF2 (button) different from ram_btn_level. */
void sys_sleep_until_wake(void)
{
    for (;;) {
        adc_regs_t *adc = (adc_regs_t *)g_hadc->Instance;
        adc->CR &= ~1u;                                   /* __HAL_ADC_DISABLE */
        ((adc_regs_t *)g_hadc->Instance)->ISR = ADC_FLAG_EOSMP;
        lptim_regs_t *lp = (lptim_regs_t *)g_hlptim->Instance;
        uint32_t cr = lp->CR & ~1u;                       /* __HAL_LPTIM_DISABLE */
        lp->CR = cr;
        hid_pre_stop(cr, (uint32_t)lp);
        hid_pre_stop2();
        HAL_SuspendTick();                                    /* HAL_SuspendTick */
        HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI);
        HAL_ResumeTick();                                    /* HAL_ResumeTick */
        hid_iwdg_refresh(g_hiwdg);
        if (GPIOF_IDR & (1u << 3))
            break;
        if ((!(GPIOF_IDR & (1u << 1)) && ram_pf1_level == 1) ||
            ((GPIOF_IDR & (1u << 1)) && ram_pf1_level == 0))
            break;
        if ((ram_btn_level == 0 && (GPIOF_IDR & (1u << 2))) ||
            (ram_btn_level == 1 && !(GPIOF_IDR & (1u << 2))))
            break;
    }
}

/* ADC set-up (MX_ADC_Init style): ADC clock on, hidden pre-init step on &hadc (error -> error handler),
 * then fill hadc.Init and hand it to the hidden ADC init: PCLK/4, 12 bit, right aligned, forward scan,
 * EOC per conversion, single + discontinuous, software trigger, overrun overwrites, 71.5-cycle sampling. */
void adc_init(void)
{
    adc_handle_t *h = g_hadc;
    RCC_APBENR2 |= RCC_APBENR2_ADCEN;
    (void)(RCC_APBENR2 & RCC_APBENR2_ADCEN);
    h->Instance = ADC1_BASE;
    if (hid_adc_pre_init(h, (uint32_t)h))
        hid_error_handler();
    h->Instance = ADC1_BASE;
    h->ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4;
    h->Resolution = 0;
    h->DataAlign = 0;
    h->ScanConvMode = ADC_SCAN_DIRECTION_FORWARD;
    h->EOCSelection = ADC_EOC_SINGLE_CONV;
    h->LowPowerAutoWait = 0;
    h->ContinuousConvMode = 0;
    h->DiscontinuousConvMode = 1;
    h->ExternalTrigConv = ADC_SOFTWARE_START;
    h->ExternalTrigConvEdge = 0;
    h->Overrun = 0;
    h->SamplingTimeCommon = ADC_SAMPLETIME_71CYCLES_5;
    hid_adc_init(h, ADC_SAMPLETIME_71CYCLES_5);
}
