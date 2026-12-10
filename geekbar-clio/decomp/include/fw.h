/*
 * fw.h -- C view of the Geekbar Clio Platinum battery-pod firmware: register map, SRAM variables,
 * and prototypes for every function in src/fw.S (vendor HAL, runtime, application).
 *
 * Handles are passed as void * (hadc, huart2, ... from fw_ram.h); their layout is the Puya HAL one
 * (an STM32Cube HAL clone). HAL names come from byte matching against the BD0053 / XF0013MB
 * projects (tools/xfer_names.py) and from structure, not from symbols.
 *
 * Application prototypes below are GUESSES from the board notes (signatures marked ?). Fix them
 * as you port; a module may override with a precise prototype in its own header.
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
#define GPIO_MODE_IT_RISING_FALLING 0x10310000u
#define GPIO_NOPULL            0u
#define GPIO_PULLUP            1u
#define GPIO_PULLDOWN          2u
#define GPIO_PIN_RESET         0u
#define GPIO_PIN_SET           1u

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
uint32_t HAL_SYSTICK_Config(uint32_t ticks);
void     HAL_SuspendTick(void);
void     HAL_ResumeTick(void);
void     HAL_PWR_EnterSTOPMode(uint32_t regulator, uint8_t entry);
HAL_StatusTypeDef HAL_IWDG_Init(void *h);
HAL_StatusTypeDef HAL_IWDG_Refresh(void *h);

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
void HAL_GPIO_EXTI_IRQHandler(uint32_t pin);
void HAL_GPIO_EXTI_Callback(uint32_t pin);
uint32_t HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint32_t pin);   /* 1 if (IDR & pin) */

/* ---- HAL: FLASH -------------------------------------------------------------------------- */
HAL_StatusTypeDef HAL_FLASH_Unlock(void);
HAL_StatusTypeDef HAL_FLASH_Lock(void);
HAL_StatusTypeDef HAL_FLASH_Program(uint32_t type, uint32_t addr, uint32_t *data);
HAL_StatusTypeDef HAL_FLASHEx_Erase(void *erase_init, uint32_t *page_error);

/* ---- HAL: ADC / DMA ---------------------------------------------------------------------- */
HAL_StatusTypeDef HAL_ADC_Init(void *h);
HAL_StatusTypeDef HAL_ADC_DeInit(void *h);
HAL_StatusTypeDef HAL_ADC_ConfigChannel(void *h, void *conf);
HAL_StatusTypeDef HAL_ADC_AnalogWDGConfig(void *h, void *conf);
HAL_StatusTypeDef HAL_ADCEx_Calibration_Start(void *h);
HAL_StatusTypeDef HAL_ADC_Start_DMA(void *h, uint32_t *buf, uint32_t len);
void HAL_ADC_IRQHandler(void *h);
void HAL_ADC_MspInit(void *h);
void HAL_ADC_ConvCpltCallback(void *h);
void HAL_ADC_ConvHalfCpltCallback(void *h);
void HAL_ADC_ErrorCallback(void *h);
void HAL_ADC_LevelOutOfWindowCallback(void *h);
HAL_StatusTypeDef HAL_DMA_Init(void *h);
HAL_StatusTypeDef HAL_DMA_DeInit(void *h);
HAL_StatusTypeDef HAL_DMA_Start_IT(void *h, uint32_t src, uint32_t dst, uint32_t len);
HAL_StatusTypeDef HAL_DMA_Abort_IT(void *h);
void HAL_DMA_IRQHandler(void *h);

/* ---- HAL: TIM / LPTIM -------------------------------------------------------------------- */
HAL_StatusTypeDef HAL_TIM_Base_Init(void *h);
HAL_StatusTypeDef HAL_TIM_Base_DeInit(void *h);
HAL_StatusTypeDef HAL_TIM_Base_Start_IT(void *h);
void HAL_TIM_IRQHandler(void *h);
void HAL_TIM_PeriodElapsedCallback(void *h);
void HAL_TIM_Base_MspInit(void *h);
HAL_StatusTypeDef HAL_LPTIM_Init(void *h);
void HAL_LPTIM_IRQHandler(void *h);

/* ---- HAL: UART (F1-style register map on this die) --------------------------------------- */
HAL_StatusTypeDef HAL_UART_Init(void *h);
HAL_StatusTypeDef HAL_UART_DeInit(void *h);
void HAL_UART_MspInit(void *h);
void HAL_UART_MspDeInit(void *h);
void HAL_UART_IRQHandler(void *h);
HAL_StatusTypeDef HAL_UART_Transmit_IT(void *h, uint8_t *data, uint16_t size);
void HAL_UART_RxCpltCallback(void *h);
void HAL_UART_TxCpltCallback(void *h);
void HAL_UART_ErrorCallback(void *h);

/* ---- HAL: SPI ---------------------------------------------------------------------------- */
HAL_StatusTypeDef HAL_SPI_Init(void *h);
HAL_StatusTypeDef HAL_SPI_DeInit(void *h);
void HAL_SPI_MspInit(void *h);
HAL_StatusTypeDef HAL_SPI_Transmit(void *h, uint8_t *data, uint16_t size, uint32_t timeout);

#ifndef FW_NO_APP_PROTOS
#include "fw_app.h"      /* guessed application prototypes; see that file */
#endif
