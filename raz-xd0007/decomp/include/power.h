/* power.h -- ADC, battery voltage / level, charger control (src/power.c). */
#pragma once
#include <stdint.h>
#include "fw_ram.h"

#define FW_F64(a)  (*(volatile double *)(a))

/* ---- ADC injected results (written by ADC_IRQHandler) ------------------------------------- */

/* ---- battery block at 0x20000138 ---------------------------------------------------------- */
#undef  g_adc_lsb_10uv                  /* fw_ram.h has it untyped; typed view for power.c */
#define g_adc_lsb_10uv      FW_I32(0x20000144)      /* 121000 / vref_raw: one LSB in 10 uV         */
#define g_batt_10uv         FW_U32(0x20000148)      /* battery voltage, 10 uV units (x2 divider)   */
#undef  g_batt_v                  /* fw_ram.h has it untyped; typed view for power.c */
#define g_batt_v            FW_F32(0x20000150)      /* battery voltage used by the gauge, volts    */

/* ---- 12-sample battery history (doubles) -------------------------------------------------- */
#define g_batt_hist         ((volatile double *)0x20000A30)   /* [12] samples, volts              */
#undef  g_batt_sample                  /* fw_ram.h has it untyped; typed view for power.c */
#define g_batt_sample       FW_F64(0x20000A90)      /* latest single sample, volts                */
#undef  g_batt_filtered                  /* fw_ram.h has it untyped; typed view for power.c */
#define g_batt_filtered     FW_F64(0x20000A98)      /* trimmed mean of the 12 samples, volts       */

/* ---- charger / gauge bookkeeping ---------------------------------------------------------- */
#define g_idle_cnt          g_gauge_idle_cnt                 /* u16 ticks since gauge resumed (sat. 10000)  */
#define g_chg_anim_step     g_chg_anim_frame                 /* u8 charging-animation bar count             */

#define CHG_STAT_PIN        0x0004u                 /* PB2 input: low = charging                   */
#define CHG_EN_PIN          0x4000u                 /* PC14: low = charge enabled, Hi-Z = disabled */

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

/* image descriptor in flash tables (ui_juice_icons, ui_backgrounds): image in the external SPI NOR */
typedef struct {
    uint16_t w, h;
    uint32_t addr;
} img_desc_t;
