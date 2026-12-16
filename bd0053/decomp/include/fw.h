/*
 * fw.h -- C view of the BD0053_v05 firmware: register map, SRAM variables, and prototypes for
 * every function that still lives in src/fw.S (vendor HAL, runtime, not-yet-ported app code).
 *
 * Handles are passed as void * (FW_htim1 etc. from fw_ram.h); their layout is the Puya HAL
 * one (an STM32Cube HAL clone).  HAL names are inferred from structure (90 functions are
 * byte-identical to the XF0013MB pod firmware, same vendor), not from symbols.
 */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "py32f0xx.h"
#include "fw_ram.h"

/* ---- HAL types used by the app ----------------------------------------------------------- */
typedef struct {
    uint32_t Pin;
    uint32_t Mode;
    uint32_t Pull;
    uint32_t Speed;
    uint32_t Alternate;
} GPIO_InitTypeDef;                                   /* 0x14 bytes */

#define GPIO_MODE_INPUT        0x00000000u
#define GPIO_MODE_OUTPUT_PP    0x00000001u
#define GPIO_MODE_OUTPUT_OD    0x00000011u
#define GPIO_MODE_AF_PP        0x00000002u
#define GPIO_MODE_AF_OD        0x00000012u
#define GPIO_MODE_ANALOG       0x00000003u
#define GPIO_MODE_IT_RISING    0x10110000u
#define GPIO_MODE_IT_FALLING   0x10210000u
#define GPIO_NOPULL            0u
#define GPIO_PULLUP            1u
#define GPIO_PULLDOWN          2u

typedef enum { HAL_OK = 0, HAL_ERROR = 1, HAL_BUSY = 2, HAL_TIMEOUT = 3 } HAL_StatusTypeDef;

/* ---- ARMCC runtime (asm) ----------------------------------------------------------------- */
void  __aeabi_memclr(void *dst, size_t n);
void  __aeabi_memcpy(void *dst, const void *src, size_t n);
void  __aeabi_memset(void *dst, size_t n, int c);
void  Error_Handler(void);                            /* nop; b . (0x0800076C) */

/* ---- HAL: core --------------------------------------------------------------------------- */
HAL_StatusTypeDef HAL_Init(void);
HAL_StatusTypeDef HAL_InitTick(uint32_t prio);
void     HAL_IncTick(void);
uint32_t HAL_GetTick(void);
void     HAL_NVIC_SetPriority(int irqn, uint32_t prio, uint32_t sub);
void     HAL_NVIC_EnableIRQ(int irqn);
void     HAL_NVIC_DisableIRQ(int irqn);
void     HAL_NVIC_SystemReset(void);
uint32_t HAL_SYSTICK_Config(uint32_t ticks);
void     HAL_SuspendTick(void);
void     HAL_ResumeTick(void);
void     HAL_PWR_EnterSTOPMode(uint32_t regulator, uint8_t entry);
HAL_StatusTypeDef HAL_IWDG_Init(void *hiwdg);
HAL_StatusTypeDef HAL_IWDG_Refresh(void *hiwdg);

/* ---- HAL: RCC ---------------------------------------------------------------------------- */
HAL_StatusTypeDef HAL_RCCEx_PeriphCLKConfig(void *periph_clk_init);
HAL_StatusTypeDef HAL_RCC_OscConfig(void *osc_init);
HAL_StatusTypeDef HAL_RCC_ClockConfig(void *clk_init, uint32_t flash_latency);
uint32_t HAL_RCC_GetSysClockFreq(void);
uint32_t HAL_RCC_GetHCLKFreq(void);
uint32_t HAL_RCC_GetPCLK1Freq(void);

/* ---- HAL: GPIO --------------------------------------------------------------------------- */
void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init);
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint32_t pin, uint32_t state);
void HAL_GPIO_TogglePin(GPIO_TypeDef *port, uint32_t pin);
void HAL_GPIO_EXTI_IRQHandler(uint32_t pin);
uint32_t HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint32_t pin);   /* 1 if (IDR & pin) */

/* ---- HAL: FLASH -------------------------------------------------------------------------- */
HAL_StatusTypeDef HAL_FLASH_Unlock(void);
HAL_StatusTypeDef HAL_FLASH_Lock(void);
HAL_StatusTypeDef HAL_FLASH_Program(uint32_t type, uint32_t addr, uint32_t *data);
HAL_StatusTypeDef HAL_FLASHEx_Erase(void *erase_init, uint32_t *page_error);

/* ---- HAL: ADC / DMA ---------------------------------------------------------------------- */
HAL_StatusTypeDef HAL_ADC_Init(void *hadc);
HAL_StatusTypeDef HAL_ADC_DeInit(void *hadc);
HAL_StatusTypeDef HAL_ADC_ConfigChannel(void *hadc, void *conf);
HAL_StatusTypeDef HAL_ADC_AnalogWDGConfig(void *hadc, void *conf);
HAL_StatusTypeDef HAL_ADCEx_Calibration_Start(void *hadc);
HAL_StatusTypeDef HAL_ADC_Start_DMA(void *hadc, uint32_t *buf, uint32_t len);
void HAL_ADC_IRQHandler(void *hadc);
HAL_StatusTypeDef HAL_DMA_Init(void *hdma);
HAL_StatusTypeDef HAL_DMA_DeInit(void *hdma);
void HAL_DMA_IRQHandler(void *hdma);

/* ---- HAL: TIM ---------------------------------------------------------------------------- */
HAL_StatusTypeDef HAL_TIM_Base_Init(void *htim);
HAL_StatusTypeDef HAL_TIM_Base_DeInit(void *htim);
HAL_StatusTypeDef HAL_TIM_Base_Start_IT(void *htim);
void HAL_TIM_IRQHandler(void *htim);
void HAL_TIM_PeriodElapsedCallback(void *htim);
HAL_StatusTypeDef HAL_TIM_PWM_Init(void *htim);
HAL_StatusTypeDef HAL_TIM_PWM_DeInit(void *htim);
HAL_StatusTypeDef HAL_TIM_PWM_ConfigChannel(void *htim, void *oc, uint32_t channel);
HAL_StatusTypeDef HAL_TIM_PWM_Start(void *htim, uint32_t channel);
HAL_StatusTypeDef HAL_TIM_PWM_Stop(void *htim, uint32_t channel);

/* ---- HAL: LPTIM -------------------------------------------------------------------------- */
HAL_StatusTypeDef HAL_LPTIM_Init(void *hlptim);
void HAL_LPTIM_IRQHandler(void *hlptim);
void HAL_RTC_IRQHandler_(void *hrtc);                  /* vector slot 18 (RTC), handle at 0x20000348 */
void HAL_SYSCFG_4498_(uint32_t bits);                  /* SYSCFG->CFGR? (0x4001001C) |= bits */

/* ---- application functions (C or asm, same names either way) ----------------------------
 * fn_XXXXXXXX = not yet named. Signatures marked ? are guesses; fix them as you port. */
void     app_main(void);                              /* never returns */
void     SystemClock_Config(void);
void     SystemClock_Config_sleep(void);
void     reset_cause_capture(void);
void     delay_loop(uint32_t n);
void     delay_unit(void);
uint8_t  heater_duty_from_ratio(int target_mv, int vbat_mv);  /* duty %, 0..100 (same code as XF0013MB) */
void     cfg_save(uint32_t usage_ms);                 /* write g_usage to the config page 0x0800F000 */
void     cfg_blank_check(void);
void     cfg_erase_page(void);
void     cfg_program(void);
void     cfg_verify(void);
void     swd_pins_on(void);
void     adc_init(void);  /* adc_init */
uint16_t adc_trimmed_mean(int slot);  /* adc_trimmed_mean: (sum-max-min)/2 of one DMA slot */
uint32_t coil_sense(void);  /* coil_sense: 0 short, 800 ok, 9999 open */
void     board_init_stub(void);  /* empty stub (board init) */
uint8_t  batt_pct_from_mv(uint32_t mv);  /* batt_pct_from_mv (5 % steps, +60 mV) */
void     charger_poll(uint32_t unused);  /* charger_poll (modes.c), arg unused (app_main passes 1) */
void     pls_clk_write(uint32_t level);  /* pls_clk_write: PA9 */
void     pls_din_write(uint32_t level);  /* pls_din_write: PA10 */
void     pls_latch_delay(void);  /* pls_latch_delay */
void     bcd_split(uint32_t n);  /* bcd_split (ui.c) */
void     switch_poll(void);  /* ? */
void     chg_prog_clamp(void);  /* ? */
void     show_batt_pct(int value, int level);  /* show_batt_pct (ui.c) */
void     show_code_1(int value, int level);  /* show_code_1 (ui.c) */
void     charging_screen_tick(void);  /* charging_screen_tick (ui.c) */
void     boost_intro_tick(void);  /* boost_intro_tick (ui.c) */
void     icon_retract_tick(void);  /* icon_retract_tick (ui.c) */
void     ui_fill_copy(uint8_t level, const uint8_t *list, int n);  /* ui_fill_2 (ui.c) */
void     ui_fill(uint8_t level, const uint8_t *list, int n);  /* ui_fill (ui.c) */
void     show_switch_gauge(int pos, int level);  /* show_switch_gauge (ui.c) */
void     show_pos1_gauges(void);  /* show_pos1_gauges (ui.c) */
void     ui_digit(int pos, uint8_t digit, uint8_t level);  /* ui_digit (ui.c) */
void     power_off_tick(void);  /* power_off_tick (ui.c) */
void     graphic_fade_in_tick(void);  /* graphic_fade_in_tick (ui.c) */
uint8_t  liquid_remaining_pct(uint32_t usage);  /* liquid_remaining_pct (ui.c) */
void     show_liquid_pct(int value, int level);  /* show_liquid_pct (ui.c) */
void     show_code_2(int value, int level);  /* show_code_2 (ui.c) */
void     graphic_off_gauge_a_on(void);  /* graphic_off_gauge_a_on (ui.c) */
void     fire_bar_tick(void);  /* fire_bar_tick (ui.c) */
void     boost_fire_tick(void);  /* boost_fire_tick (ui.c) */
void     wave_a_tick(void);  /* wave_a_tick (ui.c) */
void     wave_b_tick(void);  /* wave_b_tick (ui.c) */
void     ui_tick(unsigned state);  /* ui_tick (ui.c) */
void     display_refresh(void);  /* display_refresh */
void     chg_prog_release(void);  /* ? */
void     mode_notify(void);  /* ? */
void     tim1_set_ccr2(uint32_t ccr);  /* tim1_set_ccr2 (coil A, PB3) */
void     tim1_set_ccr4(uint32_t ccr);  /* tim1_set_ccr4 (coil B, PA11) */
void     sleep_park_pins(void);  /* sleep_park_pins */
void     HAL_ADC_ConvCpltCallback(void *hadc);  /* HAL_ADC_ConvCpltCallback (empty) */
void     HAL_ADC_ConvHalfCpltCallback(void *hadc);  /* HAL_ADC_ConvHalfCpltCallback: in-fire short detect */
void     HAL_ADC_ErrorCallback(void *hadc);  /* HAL_ADC_ErrorCallback (empty) */
void     HAL_ADC_LevelOutOfWindowCallback(void *hadc);  /* HAL_ADC_LevelOutOfWindowCallback: VDD < 2.8 V */
void     fn_08002d0c(void);  /* ? */
void     HAL_ADC_MspInit(void *hadc);  /* HAL_ADC_MspInit */
void     HAL_GPIO_EXTI_Callback(uint32_t pin);  /* HAL_GPIO_EXTI_Callback (weak, empty) */
void     HAL_LPTIM_AutoReloadMatchCallback(void *hlptim);  /* HAL_LPTIM_AutoReloadMatchCallback (weak, empty) */
void     HAL_LPTIM_MspInit(void *hlptim);  /* HAL_LPTIM_MspInit (weak, empty) */
void     HAL_MspInit(void);  /* HAL_MspInit (weak, empty) */
void     HAL_RTCEx_RTCEventCallback(void *hrtc);  /* HAL_RTCEx_RTCEventCallback (weak, empty) */
void     HAL_RTCEx_RTCEventErrorCallback(void *hrtc);  /* HAL_RTCEx_RTCEventErrorCallback (weak, empty) */
void     HAL_RTC_AlarmAEventCallback(void *hrtc);  /* HAL_RTC_AlarmAEventCallback (weak, empty) */
void     iwdg_init(void);  /* iwdg_init (~3.9 s) */
void     lptim_init(void);  /* lptim_init (LSI/128) */
void     sleep_wake_pins(void);  /* sleep_wake_pins */
void     show_status(void);  /* show_status (ui.c) */
void     fire_mode(void);  /* fire_mode (g_mode 1) */
void     pls_cfg_defaults(void);  /* pls_cfg_defaults */
void     pls_fill(uint8_t value);  /* pls_fill */
void     pls_tick(void);  /* pls_tick */
void     pls_init(void);  /* pls_init */
void     pls_send_byte(uint8_t b);  /* pls_send_byte */
void     pls_send_marker(uint8_t cmd);  /* pls_send_marker */
void     pls_send_chunk(const volatile uint8_t *frame);  /* pls_send_chunk */
void     pls_send_config(void);  /* pls_send_config */
void     pls_cfg_pack3(void);  /* pls_cfg_pack3 */
void     pls_cfg_pack0(void);  /* pls_cfg_pack0 */
void     pls_cfg_pack2(void);  /* pls_cfg_pack2 */
void     pls_cfg_pack1(void);  /* pls_cfg_pack1 */
void     gpio_init(void);  /* gpio_init */
void     heater_off(void);  /* heater_off */
uint32_t cfg_load(void);  /* cfg_load: stored g_usage or 0 */
void     swd_pins_off(void);  /* swd_pins_off */
int      prefire_check(void);  /* prefire_check: 1 = ok */
uint32_t switch_adc_avg(void);  /* switch_adc_avg (modes.c): mean of the 4 PA2 samples */
void     puff_combo_poll(void);  /* ? */
void     heater_a_set_pct(int pct);  /* heater_a_set_pct (PB3) */
void     heater_b_set_pct(int pct);  /* heater_b_set_pct (PA11) */
int      fire_batt_ok(void);  /* fire_batt_ok */
void     mode_idle(void);  /* ? */
void     board_init(void);  /* board_init */
void     enter_sleep(void);  /* enter_sleep */
void     tim16_init(void);  /* tim16_init (1 kHz tick) */
void     heater_tim1_init(void);  /* heater_tim1_init */
uint32_t vdd_mv(void);  /* vdd_mv: battery mV from VREFINT */
