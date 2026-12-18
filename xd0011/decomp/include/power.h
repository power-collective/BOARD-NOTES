/* power.h -- ADC, battery voltage / gauge, charger control (src/power.c). Only power.c includes it. */
#pragma once
#include <stdint.h>
#include "fw_ram.h"

/* ---- ADC injected results (ADC_IRQHandler), u16 ------------------------------------------- */
#define g_adc_tv1_raw       FW_U16(0x20000034)      /* rank1 ch1  PA1 coil-1 (TV1) sense          */
#define g_adc_tv2_raw       FW_U16(0x20000036)      /* rank2 ch2  PA2 coil-2 (TV2) sense          */
#define g_adc_batt_raw      FW_U16(0x20000038)      /* rank3 ch10 (PB2 per vendor map) battery/2  */
#define g_adc_vref_raw      FW_U16(0x2000003A)      /* rank4 ch13 VREFINT (taken as 1.21 V)        */
#define g_batt_rest_10uv    FW_U32(0x20000044)      /* resting battery (10 uV) sampled before a draw */

/* ---- flags ------------------------------------------------------------------------------- */
#define g_flags19           FW_U8(0x20000019)       /* bit4 draw handled, bit5 heater on          */
#define F19_DRAW            0x10
#define F19_FIRING          0x20
#define g_flags1b           FW_U8(0x2000001B)       /* bit5 battery full (level 6, >= 4.12 V)     */
#define F1B_BATT_FULL       0x20
#define g_ui_screen         FW_U8(0x20000006)       /* UI state (3 = firing, 8 = cut-off screen)  */
#define g_coil_mode         FW_U8(0x20000140)       /* 0 = single coil, else both coils           */

/* ---- device block at 0x20000110 ---------------------------------------------------------- */
#define g_batt_level        FW_U8(0x20000110)       /* gauge level 0..6                            */
#define g_puff_time_shown   FW_U16(0x20000118)      /* cleared by every heater-off                 */
#define g_adc_lsb_10uv      FW_I32(0x2000011C)      /* 121000 / vref_raw: one LSB in 10 uV         */
#define g_batt_10uv         FW_U32(0x20000120)      /* battery, 10 uV units (x2 divider)          */
#define g_batt_v            FW_F32(0x2000012C)      /* battery volts used by the gauge             */

/* ---- charger-paused measurement (fnm1_08001224) ------------------------------------------- */
#define g_chg_meas_state    FW_U8(0x200000CD)       /* 0 = charging/counting, 1 = charger paused   */
#define g_chg_meas_cnt      FW_U32(0x200000D0)      /* ticks                                       */
#define g_chg_samples       ((volatile float *)0x2000157C)   /* [4] battery volts while paused   */
#define g_chg_sample        FW_F32(0x200015AC)      /* latest paused sample                        */
#define g_chg_rested_v      FW_F32(0x200015B0)      /* mean(sample2, sample3)                      */
#define g_chg_iset_low      FW_U8(0x2000006C)       /* 1 = PB0 (ISET) driven low = charging on    */

#define CHG_STAT_PIN        0x0002u                 /* PB1 input: low = charging (CHRG)            */
#define CHG_ISET_PIN        0x0001u                 /* PB0 output: low = charge on, high = off     */

/* ARMCC lays FunctionalState/IRQn_Type enums out as bytes; gcc (no -fshort-enums) does not, so the
 * vendor ADC_InitType / NVIC_InitType structs are re-declared here with the stock layout. */
typedef struct {
    uint8_t  MultiChEn;         /* 0x00 */
    uint8_t  ContinueConvEn;    /* 0x01 */
    uint32_t ExtTrigSelect;     /* 0x04 */
    uint32_t DatAlign;          /* 0x08 */
    uint8_t  ChsNumber;         /* 0x0C */
} adc_init_armcc_t;

typedef struct {
    uint8_t NVIC_IRQChannel;
    uint8_t NVIC_IRQChannelPriority;
    uint8_t NVIC_IRQChannelCmd;
} nvic_init_armcc_t;

/* ---- functions of power.c (stock symbol names; proposed names in tools/proposed_fire.txt) ---- */
void fnm1_08000a64(void);        /* adc_init */
void ADC_IRQHandler(void);
void adc_start(void);
void adc_nvic_init(void);
void fnm1_08001224(void);        /* batt_chg_measure_tick */
void fnm1_080016e8(void);        /* batt_level_step */
void adc_clock_init(void);
float batt_read_volts(void);
void chg_enable(void);
void fnm1_08001544(void);        /* chg_disable */
void fnm1_080062f4(void);        /* chg_iset_high */
void fnm1_08006324(void);        /* chg_iset_low */
void fnm1_08007af8(void);        /* batt_full_check */
void fnm1_08004c20(void);        /* sleep_pins_park */
