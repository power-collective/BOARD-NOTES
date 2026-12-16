/* main.c -- DXW-MN30 board init and the application main loop.
 *
 * REPLACES: main_init main_loop */
/* main_init is entered once from the hidden region at boot and never returns: it initialises the
 * board and falls into the loop at main_loop. In stock the loop is main_loop's own body ending in
 * "bl main_loop" (a far branch back to the top), so both share one slot and one literal pool.
 * Here the loop body is main_step(); main_loop just repeats it.
 *
 * Time base: g_tick is incremented by the TIM1 update interrupt. The main loop runs freely, refreshes
 * the watchdog every pass, does "fast" work every 100 ticks and "slow" work every 1000 ticks, and runs
 * the draw / sleep state machine on every pass. Units below: T = TIM1 tick, F = 100 T, S = 1000 T. */
#include "main.h"

/* Toggle one segment between 0 and 31 (lighting marks the LEDs dirty). */
static void blink_one(uint32_t seg)
{
    if (g_seg(seg) == 0) {
        g_seg(seg) = 0x1F;
        g_led_dirty = 1;
    } else {
        g_seg(seg) = 0;
    }
}

/* Fault blink for one coil: segments a (127 / 0x1F) and b (flag) and c (0x1F). */
static void blink_fault(uint32_t a, uint32_t flag, uint32_t c, uint32_t va)
{
    if (g_seg(flag) == 0) {
        g_seg(a) = va;
        g_seg(flag) = 1;
        g_seg(c) = 0x1F;
        g_led_dirty = 1;
    } else {
        g_seg(a) = 0;
        g_seg(flag) = 0;
        g_seg(c) = 0;
    }
}

/* Blink engine, every 5 F: runs the active blink pattern for g_blink_left steps of g_blink_half. */
static void blink_step(void)
{
    if (!(g_blink_1 == 1 || g_blink_adj == 1 || g_blink_fault == 1 || g_blink_low == 1 || g_blink_2 == 1))
        return;
    if (++g_blink_cnt < g_blink_half)
        return;
    g_blink_cnt = 0;
    if (g_blink_1 == 1 && g_blink_left != 0) {             /* plain blink of segments 0x178/0x179 */
        g_blink_left--;
        if (g_seg(0x178) == 0) {
            g_seg(0x178) = 0x1F; g_seg(0x179) = 1; g_led_dirty = 1;
        } else {
            g_seg(0x178) = 0; g_seg(0x179) = 0;
        }
        if (g_blink_left == 0)
            disp_off();
    }
    if (g_blink_2 == 1 && g_blink_left != 0) {             /* same plus 0x177 */
        g_blink_left--;
        if (g_seg(0x178) == 0) {
            g_seg(0x178) = 0x1F; g_seg(0x179) = 1; g_seg(0x177) = 0x1F; g_led_dirty = 1;
        } else {
            g_seg(0x178) = 0; g_seg(0x179) = 0; g_seg(0x177) = 0;
        }
        if (g_blink_left == 0)
            disp_off();
    }
    if (g_blink_adj == 1 && g_blink_left != 0) {           /* level just adjusted: blink its bar */
        g_blink_left--;
        if (g_adj_ind == 2) {
            if (g_seg(0x181) == 0) { g_seg(0x181) = 1; g_led_dirty = 1; } else g_seg(0x181) = 0;
            leds_show_levels(g_levelB, g_levelC);
        } else if (g_adj_ind == 3) {
            if (g_seg(0x186) == 0) { g_seg(0x186) = 1; g_led_dirty = 1; } else g_seg(0x186) = 0;
            leds_show_levels(g_levelB, g_levelC);
        }
        if (g_blink_left == 0) {
            disp_show_levels();
            g_disp_timeout = 50;
        }
    }
    if (g_blink_fault == 1 && g_blink_left != 0) {         /* blink the faulty coil(s) */
        g_blink_left--;
        if (g_faults & 1) blink_fault(0x17A, 0x17C, 0x17B, 0x7F);
        if (g_faults & 2) blink_fault(0x17D, 0x17F, 0x17E, 0x1F);
        if (g_faults & 4) blink_fault(0x182, 0x184, 0x183, 0x1F);
        if (g_blink_left == 0) {
            disp_off();
            g_faults = 0;
        }
    }
    if (g_blink_low == 1 && g_blink_left != 0) {          /* battery / coil warning */
        g_blink_left--;
        if (g_batt_level <= 10) blink_one(0x178);
        if (g_7f6 == 0) blink_one(0x17B);
        if (g_7f7 == 0) blink_one(0x17E);
        if (g_7f8 == 0) blink_one(0x183);
        if (g_blink_left == 0)
            disp_off();
    }
}

/* One level step on click: level++ (wrapping 3 -> 0 disables the coil), show it and blink it. */
static void level_step(uint8_t *lvl, uint32_t bit, uint32_t ind)
{
    *lvl = *lvl + 1;
    g_coils |= bit;
    g_blink_left = 20;
    g_adj_ind = ind;
    g_adj_timer = 0;
    if (*lvl > 3) {
        *lvl = 0;
        g_coils &= ~bit & 7;
    }
    hid_0a20(20);
    g_led_dirty = 1;
    leds_show_levels(g_levelB, g_levelC);
}

/* Slow work, every S: hold detection, puff/fire timers, click decoding, countdowns. */
static void slow_step(void)
{
    disp_slow_tick();
    button_hold_tick();
    if (g_puff_request == 2 && g_puff_len < 150)
        g_puff_len++;
    if (g_puff_request == 2 && g_firing == 1) {
        g_firetime++;
        if (g_coils & 1) { g_coiltimeA++; hid_tick_coilA(); }
        if (g_coils & 2) { g_coiltimeB++; hid_tick_coilB(); }
        if (g_coils & 4) { g_coiltimeC++; hid_tick_coilC(); }
    }
    if (g_err_hold != 0)
        g_err_hold--;
    g_uptime++;
    if (++g_click_win >= 35) {                              /* click window closed: forget clicks */
        g_click_win = 0;
        g_clicks = 0;
        g_released = 0;
        g_release_wait = 0;
    }
    if (g_released == 1 && ++g_release_wait >= 3) {        /* 3 S after the last release: decode */
        g_released = 0;
        g_release_wait = 0;
        g_chg_e4 = 100;
        g_chg_e3 = 0;
        if (g_lock == 0) {
            if (g_clicks == 3) {                            /* 3 clicks: toggle g_stealth */
                if (g_stealth == 0) {
                    leds_fx_stop();
                    hid_09e8(4);
                    disp_lamp_test();
                    g_seg(0x177) = 0;
                    g_seg(0x179) = 0;
                    g_seg(0x178) = 0;
                    g_stealth = 1;
                } else {
                    g_stealth = 0;
                    disp_show_levels();
                    g_disp_timeout = 100;
                }
            } else if (g_disp_mode == 1 || g_blink_adj == 1 || g_disp_mode == 3) {
                if (g_clicks == 1)                          /* levels shown: 1 click = coil C */
                    level_step(&g_levelC, 4, 3);
                else if (g_clicks == 2)                     /* 2 clicks = coil B */
                    level_step(&g_levelB, 2, 2);
            } else {                                        /* otherwise: just show the levels */
                disp_show_levels();
                g_disp_timeout = 100;
            }
            g_click_win = 0;
            g_clicks = 0;
        }
    }
    if (g_adj_ind != 0 && ++g_adj_timer >= 50) {
        g_adj_ind = 0;
        g_adj_timer = 0;
    }
    if (g_awake != 0)
        g_awake--;
}

/* Battery mV from VREFINT, and one coil's sense voltage in mV (ADC offset 55 counts). */
static uint32_t sense_mv(uint32_t ch)
{
    uint16_t raw = hid_adc_read2(ch);
    g_sense_raw = raw;
    return HID_UDIV((uint32_t)(raw - 55) * 1200u, g_vref_raw);
}

/* After a sense sample, recompute that coil's duty, or cut off on low battery. */
static void duty_update(uint32_t others, void (*duty)(void))
{
    if ((g_coils & others) == 0)
        hid_batt_update();
    if (g_vbat_mv <= 2550) {
        coils_all_off();
        g_fault_show = 0;
        low_battery_indicate();
    } else {
        duty();
    }
}

/* The draw / sleep state machine, every pass once the intro is done. */
static void state_step(void)
{
    if (g_idle_cnt == 40) {
        g_idle_cnt = 0;
        if (g_puff_request == 0) {
            GPIOB_BRR = 2;                                  /* PB1 low */
            hid_pb1_off();
        }
    }
    if (g_puff_request == 0) {
        /* ---- no draw ---- */
        coils_all_off();
        g_fault_show = 0;
        if (g_session != 0) {                               /* a draw just ended */
            g_session = 0;
            g_idle_cnt = 0;
            g_awake = 15;
            pa5_input();
            pa4_input();
            pa2_input();
            if (g_disp_mode == 2)
                g_after_fire = 1;
            return;
        }
        if (g_chg_recheck == 1 || g_chg_poll == 40) {
            g_chg_recheck = 0;
            g_chg_poll = 0;
            if (g_pf1_charger == 1) {
                hid_batt_update();
                hid_batt_update2();
            }
        }
        if (g_pf1_charger != 0 && (g_chg_e3 != 1 || g_chg_e4 != 0))
            return;
        if (g_led_anim || g_awake || g_clicks || g_btn_down || g_adj_ind || g_fault_show || g_disp_mode
            || g_blink_left || g_err_hold)
            return;
        /* ---- nothing to do: sleep ---- */
        g_err_show = 0;
        g_click_win = 0;
        hid_sleep_prepare();
        pa5_analog();
        pa4_analog();
        pa2_analog();
        disp_off();
        leds_fx_stop();
        sys_sleep_until_wake();                                      /* returns on draw, button or charger */
        hid_sleep_resume();
        g_awake = 20;
        g_chg_recheck = 1;
        hid_delay_ms(2);
        return;
    }
    if (g_puff_request != 2)
        return;
    if (g_session != 2) {
        /* ---- draw started: check the coils, then start the PWM ---- */
        g_session = 2;
        g_puff_len = 0;
        g_18c = 0;
        g_coilA_on = 0;
        g_coilB_on = 0;
        g_coilC_on = 0;
        g_awake = 25;
        if (g_lock_a != 0 || g_lock != 0)
            return;
        hid_batt_update();
        hid_batt_update2();
        if (g_vbat_mv < 3180 || g_batt_level == 0) {
            low_battery_indicate();
            return;
        }
        uint32_t c = g_coils;
        if (c == 0 || c > 7) {
            g_coils = 1;
            g_levelB = 0;
            g_levelC = 0;
        }
        if (g_levelB > 3) g_levelB = 0;
        if (g_levelC > 3) g_levelC = 0;
        if (g_coils & 1) { coilA_check(); hid_coilA_setup(); }
        if (g_coils & 2) { coilB_check(); hid_coilB_setup(); }
        if (g_coils & 4) { coilC_check(); hid_coilC_setup(); }
        c = g_coils;
        if (((c & 1) && g_coilA_target_mv == 0) || ((c & 2) && g_coilB_target_mv == 0) || ((c & 4) && g_coilC_target_mv == 0)
            || ((c & 1) && g_coilA_state >= 30) || ((c & 2) && g_coilB_state >= 30) || ((c & 4) && g_coilC_state >= 30)) {
            coil_error_indicate();
            return;
        }
        if (g_lock_a == 1 || g_lock == 1 || g_puff_lock != 0 || g_err_show != 0)
            return;
        pwm_start_puff();
        leds_fx_stop();
        disp_off();
        leds_sweep_start();
        disp_lamp_test();
        g_disp_mode = 2;
        g_led_dirty = 1;
        g_faults = 0;
        g_adj_ind = 0;
        g_adj_timer = 0;
        if (g_7f6 == 0 || g_7f7 == 0 || g_7f8 == 0 || g_batt_level <= 10) {
            g_blink_low = 1;
            g_blink_left = 40;
        }
        return;
    }
    /* ---- firing: sample each coil's sense pin once, right after its first PWM steps ---- */
    if (g_coilA_measure == 1 || g_coilB_measure == 1 || g_coilC_measure == 1) {
        uint16_t vr = hid_adc_read2(12);
        g_vref_raw = vr;
        g_vbat_load_mv = HID_UDIV(4914000u, vr);
        if (g_coilA_measure == 1) {
            g_coilA_on = 0;
            pa5_analog();
            g_coilA_measure++;
            g_coilA_mv = sense_mv(5);
            g_measA = 1;
            pa5_input();
            hid_delay_us(15);
            g_coilA_on = 1;
        }
        if (g_coilB_measure == 1) {
            g_coilB_on = 0;
            pa4_analog();
            g_coilB_measure++;
            g_coilB_mv = sense_mv(4);
            g_measB = 1;
            pa4_input();
            hid_delay_us(15);
            g_coilB_on = 1;
        }
        if (g_coilC_measure == 1) {
            g_coilC_on = 0;
            pa2_analog();
            g_coilC_measure++;
            g_coilC_mv = sense_mv(2);
            g_measC = 1;
            pa2_input();
            hid_delay_us(15);
            g_coilC_on = 1;
        }
    }
    if ((g_coilA_measure == 0 || g_coilA_measure == 2) && g_measA == 1) {
        g_measA = 0;
        duty_update(6, coilA_duty_update);
    }
    if ((g_coilB_measure == 0 || g_coilB_measure == 2) && g_measB == 1) {
        g_measB = 0;
        duty_update(5, coilB_duty_update);
    }
    if ((g_coilC_measure == 0 || g_coilC_measure == 2) && g_measC == 1) {
        g_measC = 0;
        duty_update(3, coilC_duty_update);
    }
    if (g_puff_len == 80 && g_firing == 1) {               /* puff cut-off */
        coils_all_off();
        g_puff_lock = 1;
        g_fault_show = 0;
        leds_fx_stop();
        hid_0a58(16);
        g_faults = 1;
    }
}

/* One pass of the main loop (stock: main_loop up to its "bl main_loop"). */
static void __attribute__((noinline)) main_step(void)
{
    hid_iwdg_refresh(IWDG_HANDLE);
    if (++g_spin > 6)
        g_spin = 0;
    if (g_tick >= 100) {
        g_tick = 0;
        if (g_boot_done == 0) {
            /* power-on intro; on the charger it waits until the battery reads >= 3200 mV */
            if (GPIOF_IDR & 2) {
                if (g_vbat_ok == 0) {
                    uint16_t vr = hid_adc_read(12);
                    g_vref_raw = vr;
                    uint16_t mv = HID_UDIV(4914000u, vr);
                    g_vbat_mv = mv;
                    if (mv >= 3200)
                        g_vbat_ok = 1;
                }
                if (g_vbat_ok == 1)
                    disp_poweron_tick();
            } else {
                disp_poweron_tick();
            }
            if (++g_div10 >= 10) {
                g_div10 = 0;
                disp_slow_tick();
            }
        } else {
            if (g_vbat_ok == 1)
                g_vbat_ok = 0;
            if (++g_div5 >= 5) {
                g_div5 = 0;
                disp_status_tick();
                blink_step();
            }
            if (g_firing == 0)
                button_debounce();
            if (++g_div10 >= 10) {
                g_div10 = 0;
                slow_step();
            }
            if (g_fault_show != 0 && --g_fault_show == 1)
                coil_error_indicate();
            if (g_chg_poll < 40)
                g_chg_poll++;
            if (g_idle_cnt < 40)
                g_idle_cnt++;
        }
        leds_sweep_tick();
    }
    if (g_boot_done == 0)
        return;
    state_step();
}

/* The main loop: never returns. */
void main_loop(void)
{
    for (;;)
        main_step();
}

/* Board init, entered once at boot from the hidden region; continues into the main loop. */
void main_init(void)
{
    hid_boot0();
    hid_boot1();
    hid_boot2();
    hid_boot3();
    hid_boot4();
    RCC_APBENR1 |= RCC_APBENR1_PWREN;                     /* PWR clock on (read back) */
    (void)(RCC_APBENR1 & RCC_APBENR1_PWREN);
    U32(EXTI_CFG) = 0x0100001Du;                            /* EXTI line 29 (LPTIM1 wake-up) */
    U32(EXTI_CFG + 4) = 1;                                  /* interrupt mode */
    hid_exti_config(EXTI_HANDLE, EXTI_CFG);
    HAL_NVIC_SetPriority(17, 0, 0);                                  /* LPTIM1 IRQ: priority 0, enabled */
    HAL_NVIC_EnableIRQ(17);
    HAL_TIM_Base_Start_IT(0x200001B8u);                               /* start both timers with interrupts */
    HAL_TIM_Base_Start_IT(0x200001F8u);
    adc_init();
    g_chg_recheck = 1;
    g_batt_level = 0xBC;
    g_awake = 10;
    g_coiltimeA = 0;
    g_coiltimeB = 0;
    g_coiltimeC = 0;
    disp_blank();
    hid_delay_ms(10);
    g_err_hold = 7;
    g_draw_inhibit = 1;
    g_puff_request = 0;
    if ((g_magic == WARM_MAGIC || g_magic_inv == ~WARM_MAGIC) && (GPIOF_IDR & 8)) {
        /* warm reset with the draw sensor active: skip the intro, show the stored fault */
        g_warm_boot = 1;
        g_boot_done = 1;
        if (g_faults == 0 || g_faults > 7)
            g_faults = 1;
        coil_error_indicate();
    } else {
        /* cold start: defaults */
        g_7f6 = 100;
        g_7f7 = 100;
        g_7f8 = 100;
        g_levelB = 0;
        g_levelC = 0;
        g_coils = 1;
        g_faults = 0;
    }
    if (g_magic != WARM_MAGIC || g_magic_inv != ~WARM_MAGIC) {
        g_magic = WARM_MAGIC;
        g_magic_inv = ~WARM_MAGIC;
    }
    U32(IWDG_HANDLE) = IWDG_BASE;                           /* IWDG: /32, reload 3000 */
    U32(IWDG_HANDLE + 4) = 3;
    U32(IWDG_HANDLE + 8) = 3000;
    if (hid_iwdg_init(IWDG_HANDLE) != 0)
        hid_error();
    if (GPIOA_IDR & 0x20) g_boot_pa5_hi = 1; else g_boot_pa5_lo = 1;
    if (GPIOA_IDR & 0x10) g_boot_pa4_hi = 1; else g_boot_pa4_lo = 1;
    if (GPIOF_IDR & 4)
        g_btn_last = 1;
    main_loop();
}
