/*
 * fw.h -- C view of the stock firmware: register map, SRAM variables, and prototypes for
 * every function that still lives in src/fw.S (vendor HAL, runtime, not-yet-ported app code).
 *
 * Handles are passed as void * (FW_htim1 etc. from fw_ram.h); their layout is the Puya HAL
 * one (an STM32Cube HAL clone).  HAL names are inferred from structure, not symbols.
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
void  Error_Handler(void);                            /* nop; b . */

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
HAL_StatusTypeDef HAL_TIM_PWM_Init(void *htim);
HAL_StatusTypeDef HAL_TIM_PWM_DeInit(void *htim);
HAL_StatusTypeDef HAL_TIM_PWM_ConfigChannel(void *htim, void *oc, uint32_t channel);
HAL_StatusTypeDef HAL_TIM_PWM_Start(void *htim, uint32_t channel);
HAL_StatusTypeDef HAL_TIM_PWM_Stop(void *htim, uint32_t channel);

/* ---- HAL: UART --------------------------------------------------------------------------- */
HAL_StatusTypeDef HAL_HalfDuplex_Init(void *huart);
HAL_StatusTypeDef HAL_HalfDuplex_EnableTransmitter(void *huart);
HAL_StatusTypeDef HAL_HalfDuplex_EnableReceiver(void *huart);
HAL_StatusTypeDef HAL_UART_Transmit_IT(void *huart, uint8_t *buf, uint16_t len);
HAL_StatusTypeDef HAL_UART_DeInit(void *huart);
void HAL_UART_IRQHandler(void *huart);

/* ---- HAL: LPTIM -------------------------------------------------------------------------- */
HAL_StatusTypeDef HAL_LPTIM_Init(void *hlptim);
void HAL_LPTIM_IRQHandler(void *hlptim);
void hal_irq2_irqhandler(void *handle);                /* vector slot 18, handle at 0x20000158 */

/* firmware ID bytes in fw.S: "XF", 0x0D, 0x1C (reply bytes 7 and 6 come from here) */
extern const uint8_t fw_id[6];

/* ---- application functions (C or asm, same names either way) ----------------------------
 * Signatures marked ? are inferred from register use; fix them as you port the function. */
void     app_main(void);                              /* never returns */
void     board_init(void);
void     SystemClock_Config(void);
void     SystemClock_Config_sleep(void);
void     enter_sleep(void);
void     reset_cause_capture(void);

void     comms_tick(void);
void     usart1_isr(void);
void     uart_init(void);
void     uart_gpio_init(uint32_t pullup);          /* PA2 AF1 OD; pullup ? pull-up : pull-down */
void     usart_wake_exti(void);
void     pb5_drive(uint32_t on);
uint8_t  checksum8(const volatile uint8_t *buf, int len);
void     dfu_erase_boot_marker(void);

void     fire_state_machine(void);
void     post_draw_led(void);                       /* post-draw LED: charging or battery level */
int      prefire_check(void);                         /* 1 = coil OK, 0 = short/open */
void     heater_update(void);
void     heater_off(void);
void     heater_set_a(uint32_t duty);
void     heater_set_b(uint32_t duty);
void     heater_tim1_init(void);
void     heater_pins_park(void);
uint8_t  heater_duty_from_ratio(int target_mv, int vbat_mv);  /* duty %, 0..100 */
void     delay_loop(uint32_t n);
void     delay_unit(void);

void     adc_init(void);
void     adc_conv_done(void);
uint16_t adc_median4(uint32_t slot);                 /* median of 4 rounds, slot 0 Vref 1 PA7 2 PA0 */
void     HAL_ADC_MspInit(void *hadc);
void     HAL_ADC_ConvCpltCallback(void *hadc);
uint8_t  gauge_tick(void);                            /* returns g_batt_pct */
void     charge_poll(void);
int      draw_in_progress(uint32_t unused);                /* really "draw in progress" (ram_264 >= 5) */
uint8_t  batt_pct_from_mv(uint32_t mv);               /* ? */
uint8_t  usage_pct(uint32_t counter);
void     cfg_save(uint32_t usage_counter);
uint32_t cfg_load(void);                              /* stored usage counter, 0 if invalid */
void     cfg_blank_check(void);                        /* really: blank check */
void     cfg_erase_page(void);                          /* really: erase page */
void     cfg_program(void);                            /* really: program page */
void     cfg_verify(void);

void     led_tim3_init(void);
void     led_set_channel(uint32_t ch, int32_t duty);  /* ch 1..3, duty clamped to g_led_arr */
void     led_set_mode(int32_t mode, uint32_t reset_timer, int32_t duration_ms);
void     led_tick(void);
void     led_show(uint32_t colour, int32_t step);     /* breathing ramp, see led.c */
void     led_solid(uint32_t colour);                /* actually: solid colour, full duty */
void     led_pins_park(void);
void     fire_state_set(uint32_t unused, uint32_t value);  /* g_fire_state = value */

void     iwdg_init(uint32_t reload);                  /* prescaler /32; boot passes 100 (~98 ms) */
void     iwdg_init_sleep(uint32_t seconds);           /* prescaler /256, reload min(125*s, 4095) */
void     lptim_wake_start_(void);
void     gpio_park_a_(void);
void     gpio_park_b_(void);
void     HAL_GPIO_EXTI_Callback(uint32_t pin);        /* HAL passes a uint16_t pin mask */
void     lptim_wake_init(void);
void     gpio_init_board(void);
void     gpio_init_inputs(void);
void     sleep_gpio_prepare(void);
void     draw_sensor_exti(void);
