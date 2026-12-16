/*
 * system.h -- main loop event flags and system-level helpers (src/system.c).
 */
#pragma once
#include "fw.h"

/* ---- bits of g_events (0x200001C4) -------------------------------------------------------
 * Bits 0..6 are set by SysTick_Handler() and consumed (cleared) by app_main(); see the table
 * at the top of src/system.c. Bit 7 is the "stay in STOP" flag used by enter_sleep(). */
#define EV_1KHZ     0x01u   /* every tick              -> comms_tick()          */
#define EV_200HZ    0x02u   /* tick % 5    == 0        -> fire_state_machine()  */
#define EV_100HZ    0x04u   /* tick % 10   == 2        -> IWDG refresh          */
#define EV_25HZ     0x08u   /* tick % 40   == 3        -> led_tick()            */
#define EV_10HZ     0x10u   /* tick % 100  == 5        -> charge_poll()         */
#define EV_1HZ      0x20u   /* tick % 1000 == 999      -> gauge_tick(), sleep timer */
#define EV_10S      0x40u   /* divider wrap (~10 s)    -> (unused by stock)     */
#define EV_SLEEP    0x80u   /* set: enter_sleep() keeps re-entering STOP; EXTI wake clears it */

/* ---- functions of src/system.c that are not in fw.h -------------------------------------- */
int  main(void);
