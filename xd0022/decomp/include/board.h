/*
 * board.h -- XD0022 board: reset entry, interrupt glue, ADC-DMA processing, battery monitor
 * (voltage, 0..5 level, low-voltage cut-offs, PVD), slide-switch decode, wake EXTIs, coil
 * resistance measurement, draw-sensor pulse counting, display SPI1 MSP/DMA, IWDG, LPTIM.
 * Implementation: src/board.c. Notes: tools/notes_core_a.md.
 */
#pragma once
#include <stdint.h>
#include "fw.h"

/* ---- typed views of stock SRAM (fw_ram.h names in brackets) ------------------------------ */
/* 0x200001F8: battery / measurement block */
#define g_batt_level      FW_U8(0x200001F8)     /* [ram_01f8] 0..5 battery bars (hysteresis ladder) */
#define g_fire_0200       FW_U16(0x20000200)    /* [ram_0200] UI timer, zeroed on a switch change   */
#define g_adc_lsb_10uv    FW_U32(0x20000204)    /* [ram_0204] 120000 / VREFINT count = 10 uV per ADC count */
#define g_vbat_10uv       FW_U32(0x20000208)    /* [ram_0208] battery, 10 uV units (PB1 x 2 x lsb)  */
#define g_vbat_v          (*(volatile float *)0x20000214)  /* [ram_0214] battery volts (float)    */
#define g_switch_pos      FW_U8(0x20000218)     /* [ram_0218] slide switch: 0 low, 1 high, 2 mid    */
#define g_vbat_rest_10uv  FW_U32(0x2000011C)    /* [ram_011c] resting battery (avg of 4, fn_08009038) */
/* battery sampler */
#define g_batt_samples    ((volatile double *)0x20000258)   /* double[8] volts, 1 per tick in state 2 */
#define g_vbat_last_d     (*(volatile double *)0x200002B8)  /* last sample (double)               */
#define g_vbat_avg_d      (*(volatile double *)0x200002C0)  /* trimmed mean of the 8 samples      */
#define g_batt_task_state FW_U8(0x200000F9)     /* [ram_00f9] 0 idle, 3 settle, 2 sample, 1 rest     */
#define g_batt_task_cnt   FW_U32(0x200000FC)    /* [ram_00fc] tick counter of that state machine    */
#define g_batt_level_prev FW_U8(0x200000F8)     /* [ram_00f8] last level pushed to the UI           */
#define g_batt_hold       FW_U8(0x20000100)     /* [ram_0100] 1 = heater was on, sampler held off   */
#define g_batt_hold_cnt   FW_U16(0x20000102)    /* [ram_0102] hold-off ticks (released after 1250)  */
#define g_batt_hist_idx   FW_U8(0x20000114)     /* [ram_0114] index into g_batt_hist               */
#define g_batt_hist       ((volatile uint16_t *)0x200002DC) /* [8] raw PB1 counts while idle       */
/* ADC copy (taken in the DMA ISR from g_adc_buf) */
#define g_adc             ((volatile uint16_t *)0x200002D0) /* [5] PA0 switch, PA3, PA4, PB1, VREFINT */
#define ADC_SWITCH 0
#define ADC_COIL_A 1
#define ADC_COIL_B 2
#define ADC_BATT   3
#define ADC_VREF   4
/* flag bytes (bit-fields in the stock code) */
#define g_wake_0d4        FW_U8(0x200000D4)     /* [ram_00d4] cleared by every EXTI callback        */
#define g_wake_src        FW_U8(0x200000D5)     /* [ram_00d5] wake source: 1 PA2 (armed), 2 PA1, 3 PA0 */
#define g_ui_event        FW_U8(0x200000D6)     /* [ram_00d6] UI state/event code                   */
#define g_flags_d8        FW_U8(0x200000D8)     /* [ram_00d8] b1 draw-count hit, b3 batt empty, b4 drawing, b5 heater on, b6 redraw */
#define g_flags_d9        FW_U8(0x200000D9)     /* [ram_00d9] b1 coil-sense watchdog armed          */
#define g_flags_da        FW_U8(0x200000DA)     /* [ram_00da] b6 battery dead (<= 2.4 V)            */
#define g_flags_db        FW_U8(0x200000DB)     /* [ram_00db] b0 PA2 armed for wake, b5 switch locked, b7 keep 0x200 */
#define g_flags_dc        FW_U8(0x200000DC)     /* [ram_00dc] b6 switch low latched, b7 high latched */
#define g_flags_dd        FW_U8(0x200000DD)     /* [ram_00dd] b3 charging (PA6 high, PA1 low)       */
#define FD8_DRAWHIT   0x02u
#define FD8_BATT_EMPTY 0x08u
#define FD8_DRAWING   0x10u
#define FD8_HEATER_ON 0x20u
#define FDD_CHARGING  0x08u
#define g_sw_cnt_low      FW_U16(0x20000124)    /* [ram_0124] switch debounce counters (capped 60000) */
#define g_sw_cnt_high     FW_U16(0x20000126)    /* [ram_0126] */
#define g_sw_cnt_mid      FW_U16(0x20000128)    /* [ram_0128] */
#define g_sw_mode_0228    FW_U8(0x20000228)     /* [ram_0228] 1 when switch low, 0 when high        */
#define g_coil_fault_cnt  FW_U16(0x2000013E)    /* [ram_013e] coil-sense-high tick counter (> 30 -> reset) */
#define g_draw_cnt        ((volatile uint16_t *)0x20000244) /* [6]: [2] 700-tick window, [3] 120-tick window, [4] PA2 pulses, [5] count */
#define g_fade_tick       FW_U16(0x200001C2)    /* [ram_01c2] */
#define g_fade_level      FW_U16(0x200001C4)    /* [ram_01c4] 0..200 */
#define g_fade_out        FW_U16(0x200001C6)    /* [ram_01c6] level * 20 */

/* HAL handle offsets used here */
#define HIWDG_INSTANCE   FW_U32(0x20000CA4)
#define HIWDG_PRESCALER  FW_U32(0x20000CA8)
#define HIWDG_RELOAD     FW_U32(0x20000CAC)
#define HLPTIM_INSTANCE  FW_U32(0x200001E8)
#define HLPTIM_PRESCALER FW_U32(0x200001EC)
#define HLPTIM_UPDATE    FW_U32(0x200001F0)
#define hdma_spi1_tx     FW_HANDLE(0x200009B4)  /* DMA1 channel 3 handle (SPI1 TX, TFT) */
#define HSPI1_HDMATX     FW_U32(0x200009A4)     /* hspi1 + 0x40 */
#define HADC_DMA_HANDLE  FW_U32(0x2000031C)     /* hadc + 0x30 */

typedef struct {                /* Puya PWR_PVDTypeDef */
    uint32_t PVDSource;
    uint32_t PVDFilter;
    uint32_t PVDLevel;
    uint32_t Mode;
} PWR_PVDTypeDef;

/* ---- this module (src/board.c) ------------------------------------------------------------ */
int      main(void);
void     fn_08000e58(void);
void     fn_08000f0c(void);
void     fn_08000f74(void);
void     fn_08000fd4(void);
void     fn_08001008(void);
void     fn_08001218(void);
void     fn_08001330(int32_t div, void (*cb)(uint32_t));
void     fn_08001378(int32_t div, void (*cb)(uint32_t));
uint32_t fn_080013c0(const uint8_t *a, const uint8_t *b, uint32_t n);
void     fn_08001480(void);
void     fn_08001498(void);
void     fn_080014a4(void);
void     fn_0800154c(void);
void     fn_08001580(void);
void     fn_08001620(void);
void     fn_080016ac(void);
void     fn_080016f8(uint32_t th_high, uint32_t th_mid, uint32_t th_low);
__attribute__((noinline)) void fn_080017bc(void);   /* noinline: keep the symbol (only C callers) */
void     DMA1_Channel1_IRQHandler(void);
void     delay_loop(uint32_t n);
void     fn_08001be0(void);
void     EXTI0_1_IRQHandler(void);
void     EXTI2_3_IRQHandler(void);
void     exti_sleep_config(void);
void     fn_08002760(void);
void     fn_080027bc(void);
void     fn_080027f8(void);
void     fn_08003218(void);
void     fn_08003258(void);
uint32_t fn_0800343c(void);
uint16_t fn_08003450(void);
__attribute__((noinline)) uint32_t fn_08003468(void);
void     fn_0800347c(void);
void     HAL_GPIO_EXTI_Callback(uint32_t pin);
void     fn_0800461c(void);
void     fn_080047d8(void);
void     iwdg_init(void);
void     fn_0800633c(void);
void     fn_0800635c(void);
float    fn_08006400(void);
void     fn_08006448(uint32_t unused0, uint32_t unused1, uint32_t mode);
void     fn_080066bc(void);
void     spi1_enable_(void);
void     fn_08006888(void);
void     LPTIM1_IRQHandler(void);
void     lptim_init(void);
void     fn_08006ae4(void);
void     fn_08006b5c(void);
float    fn_08006b90(void);
float    fn_08006dac(void);

/* ---- stays in asm in this module's range: ARMCC fplib + Puya HAL (named only) -------------- */
double   fn_08000570(double a, double b);     /* __aeabi_ddiv */
double   fn_08000660(int32_t x);              /* __aeabi_i2d */
void     fn_08000730(void);                   /* __aeabi_cdrcmple: flags only, see fp_* helpers */
uint64_t fn_0800080e(uint64_t x, uint32_t n); /* __aeabi_lasr */
HAL_StatusTypeDef fn_080046a4(PWR_PVDTypeDef *cfg); /* HAL_PWR_ConfigPVD */
void     fn_08004770(void);                   /* HAL_PWR_EnablePVD */
HAL_StatusTypeDef HAL_SPI_DeInit(void *h);

/* ---- external: ARMCC fplib (asm, pure) ---------------------------------------------------- */
double   fn_08000688(uint32_t x);             /* __aeabi_ui2d */
double   fn_08000708(float x);                /* __aeabi_f2d (no denormals) */
float    fn_08000780(double x);               /* __aeabi_d2f */
float    fn_08000232(float a, float b);       /* __aeabi_fsub */
float    fn_080002bc(float a, float b);       /* __aeabi_fdiv */
uint64_t __rt_idivmod(int32_t n, int32_t d);  /* r0 = quotient, r1 = remainder */

/* ---- external: other modules -------------------------------------------------------------- */
void     fn_0800a518(void);                   /* app main (never returns) */
void     fn_08000a24(void);                   /* ADC + DMA bring-up, calibration */
void     fn_0800adac(void);
void     fn_08009c20(uint32_t ms);            /* ms delay counted down by the TIM16 ISR */
void     fn_08009c34(uint32_t n);             /* nop busy-wait, n x ~26 cycles */
void     fn_080091ac(void);
uint16_t fn_080092e8(volatile uint16_t *buf, uint32_t n);  /* sorts buf, mean without 2 low/2 high */
double   fn_08009ee0(volatile double *buf, uint32_t trim, uint32_t n); /* same for doubles */
void     fn_08002074(uint32_t level);         /* battery-level UI update */
void     fn_08007604(void);
void     fn_08009a04(void);
void     fn_080015f8(void);                   /* heaters off (TIM1 CCR1/CCR2 = 0) */
void     fn_0800aaac(void);                   /* request a redraw */
void     fn_0800727c(void);                   /* NVIC_SystemReset (no return) */
void     fn_0800753c(void);
void     fn_0800638c(void);
void     fn_08007b3c(void);
void     fn_08008258(uint32_t duty);          /* heater A (TIM1 CH1) duty */
void     fn_08008274(uint32_t duty);          /* heater B (TIM1 CH2) duty */
void     fn_08009bf4(void);                   /* heater A off */
void     fn_08009c10(void);                   /* heater B off */
void     delay_unit(void);
