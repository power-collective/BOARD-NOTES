/*
 * util.c -- small helpers and the heater PWM setters.
 *
 * REPLACES: checksum8 usage_pct delay_loop delay_unit batt_pct_from_mv heater_set_a heater_set_b heater_off */
#include "fw.h"

extern const uint16_t batt_mv_table[20];   /* 0x08006AF4, rodata in fw.S: 3580..4270 mV */

/* 08005C8A: dock frame checksum, sum of len bytes, truncated. */
uint8_t checksum8(const volatile uint8_t *buf, int len)
{
    uint32_t sum = 0;
    for (uint8_t i = 0; i < len; i++)
        sum += *buf++;
    return (uint8_t)sum;
}

/* 080067E8: reply byte 4. Counter is total draw time in 0.1 s; 100 % until 800 (80 s),
 * then one percent per 212 (21.2 s), 0 % from 22 000 on. */
uint8_t usage_pct(uint32_t counter)
{
    if (counter < 800)
        return 100;
    uint32_t used = (counter - 800) / 212;
    return used >= 100 ? 0 : (uint8_t)(100 - used);
}

/* 08006706: ~44-iteration busy wait (about 4 us at 48 MHz in the stock build). */
void delay_unit(void)
{
    for (uint8_t i = 0; i < 44; i++)
        __asm volatile ("nop");
}

/* 08002030 */
void delay_loop(uint32_t n)
{
    while (n--)
        delay_unit();
}

/* 08001C20: first table step at or above mv, in 5 % units (0..100). */
uint8_t batt_pct_from_mv(uint32_t mv)
{
    uint8_t i;
    for (i = 0; i < 20; i++)
        if (!((int)batt_mv_table[i] < (int)mv))
            break;
    return (uint8_t)(i * 5);
}

/* 080057D8: coil A, PA1 = TIM1_CH4 (PWM1, CCR written as ARR - duty so a larger duty means
 * a longer low = FET-on time). duty is clamped to the cached ARR. */
void heater_set_a(uint32_t duty)
{
    if ((int)duty > (int)g_heater_arr)
        duty = g_heater_arr;
    TIM1->CCR4 = g_heater_arr - duty;
}

/* 080057F8: coil B, PB6 = TIM1_CH3 (PWM2, CCR = duty). */
void heater_set_b(uint32_t duty)
{
    if ((int)duty > (int)g_heater_arr)
        duty = g_heater_arr;
    TIM1->CCR3 = duty;
}

/* 080057A8: both coils off; park the counter just below ARR. */
void heater_off(void)
{
    heater_set_a(0);
    heater_set_b(0);
    TIM_TypeDef *tim = *(TIM_TypeDef *volatile *)FW_htim1;     /* htim1.Instance */
    tim->CNT = g_heater_arr - 1;
    ram_0dc = 0;
}
