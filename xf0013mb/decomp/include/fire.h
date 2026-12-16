/*
 * fire.h -- names for the draw / firing / heater-regulation state (src/fire.c).
 *
 * The macros below are better-named aliases for SRAM variables that fw_ram.h still lists under
 * their ram_XXX / historical names (those stay, other modules use them). Same addresses, same
 * widths. Bit masks document the flag bytes that the fire code reads and writes.
 */
#pragma once
#include "fw.h"

/* ---- aliases (address -> meaning) ---------------------------------------------------------- */
#define g_flags             g_mode                /* 0x200001C5: fault/run flags + dual-coil bit */
#define g_short_thresh      ram_1d2               /* 0x200001D2: pre-fire short threshold, ADC counts (app_main sets 3780) */
#define g_puff_count        ram_1d4               /* 0x200001D4: draws >= 600 ms; picks the coil in single mode */
#define g_fire_inhibit      ram_261               /* 0x20000261: non-zero blocks draw detection (only ever cleared) */
#define g_input_edges       ram_262               /* 0x20000262: rising edges of the input bits this tick */
#define g_input_prev        ram_263               /* 0x20000263: input bits of the previous tick */
#define g_draw_ms           ram_264               /* 0x20000264: time into the current draw, ms (5 ms steps) */
#define g_idle_ms           ram_268               /* 0x20000268: time since the draw ended, ms (saturates ~4020) */
#define g_charge_flags      ram_26c               /* 0x2000026C: bit1 = charging */
#define g_rest_mv           ram_274               /* 0x20000274: battery mV latched at draw start (pre-load) */
#define g_gauge_draw_acc    ram_278               /* 0x20000278: draw time for the gauge, 0.1 s units */

/* ADC averages: 4 records of [Vref, PA7, PA0] (u16 each, 6 bytes/record) at 0x200001F4 */
#define ADC_AVG_SENSE_PA7(i) FW_U16(0x200001F4 + 6 * (i) + 2)
#define ADC_AVG_SENSE_PA0(i) FW_U16(0x200001F4 + 6 * (i) + 4)

/* ---- g_flags (0x200001C5) bits ------------------------------------------------------------- */
#define FLAG_LOW_BATT       0x02u   /* draw refused for low battery, or ADC-watchdog low-battery trip */
#define FLAG_SHORT          0x04u   /* short: pre-fire check or ADC-watchdog trip at high rest voltage */
#define FLAG_OPEN           0x08u   /* open / no coil at pre-fire check */
#define FLAG_FIRING         0x10u   /* a fired draw is in progress (cleared 2 s after release / at 10 s cutoff) */
#define FLAG_DUAL_COIL      0x20u   /* dock byte 2: 1 = both coils, 0 = single alternating coil */

/* ---- g_comms (0x20000340) bits ------------------------------------------------------------- */
#define COMMS_INHIBIT       0x04u   /* dock asked to block firing */
#define COMMS_LINK_UP       0x08u   /* valid poll within the last 500 ms */

/* ---- g_status (dock reply byte 2) / g_fault_latch (reply byte 5) ----------------------------- */
#define STATUS_DRAW         0x01u
#define STATUS_HEATING      0x02u
#define STATUS_LOW_BATT     0x04u
#define STATUS_SHORT        0x08u
#define STATUS_TIMEOUT      0x10u
#define STATUS_OPEN         0x20u

#define FAULT_AWD_SHORT     0x01u   /* ADC watchdog during firing, rest voltage > 3600 mV */
#define FAULT_LOW_BATT      0x02u   /* draw refused: battery too low */
#define FAULT_AWD_LOW_BATT  0x04u   /* ADC watchdog during firing, rest voltage <= 3600 mV */
#define FAULT_SHORT         0x08u   /* pre-fire check: short */
#define FAULT_TIMEOUT       0x10u   /* 10 s cutoff */
#define FAULT_OPEN          0x20u   /* pre-fire check: open coil */

/* g_charge_flags bits */
#define CHARGE_ACTIVE       0x02u

/* g_tx_state value that makes comms_tick send an unsolicited telemetry frame */
#define TX_SEND_UNSOLICITED 2u

void HAL_ADC_LevelOutOfWindowCallback(void *hadc);
