/*
 * comms.h -- the pogo-pin pod link (USART2 single-wire on PA2/PA3, 57600 8E1) and the pod power
 * switch (PA6): precise prototypes, RAM views with the widths the stock code really uses, and
 * the frame formats.  See tools/notes_comms.md for the protocol description.
 *
 * This header must not include fw.h (the module .c includes fw.h with FW_NO_APP_PROTOS first);
 * it only needs the CMSIS types and the fixed-address RAM macros.
 */
#pragma once
#include <stdint.h>
#include "py32f0xx.h"
#include "fw_ram.h"

/* ---- Puya UART_HandleTypeDef (ARMCC packs the enums to one byte) ------------------------- */
typedef struct {
    USART_TypeDef *Instance;            /* 0x00 */
    uint32_t BaudRate;                  /* 0x04  Init.* */
    uint32_t WordLength;                /* 0x08 */
    uint32_t StopBits;                  /* 0x0C */
    uint32_t Parity;                    /* 0x10 */
    uint32_t Mode;                      /* 0x14 */
    uint32_t HwFlowCtl;                 /* 0x18 */
    uint32_t OverSampling;              /* 0x1C */
    uint32_t AdvFeatureInit;            /* 0x20  AdvancedInit.* (fn_08008492 = UART_AdvFeatureConfig) */
    uint32_t AutoBaudRateEnable;        /* 0x24 */
    uint32_t AutoBaudRateMode;          /* 0x28 */
    uint8_t *pTxBuffPtr;                /* 0x2C */
    uint16_t TxXferSize;                /* 0x30 */
    uint16_t TxXferCount;               /* 0x32 */
    uint8_t *pRxBuffPtr;                /* 0x34 */
    uint16_t RxXferSize;                /* 0x38 */
    uint16_t RxXferCount;               /* 0x3A */
    void    *hdmatx;                    /* 0x3C */
    void    *hdmarx;                    /* 0x40 */
    uint8_t  Lock;                      /* 0x44 */
    uint8_t  gState;                    /* 0x45  0x20 = READY, 0x21 = BUSY_TX, 0x24 = BUSY */
    uint8_t  RxState;                   /* 0x46 */
    uint8_t  pad_;
    uint32_t ErrorCode;                 /* 0x48 */
} UART_HandleTypeDef;

#define HUART2   ((volatile UART_HandleTypeDef *)0x200009E0)   /* == huart2 */

/* ---- pins and constants -------------------------------------------------------------------- */
#define PA2_PIN           0x0004u       /* USART2_TX (AF4) when transmitting; input when listening */
#define PA3_PIN           0x0008u       /* USART2_RX (AF4) when listening; input when transmitting */
#define PA6_PIN           0x0040u       /* pod power switch, active high */
#define GPIO_SPEED_HIGH   2u
#define GPIO_AF4_USART2   4u

#define POD_FRAME_LEN     13u           /* pod -> battery: 5C .. 33 */
#define POD_FRAME_HEAD    0x5Cu
#define POD_FRAME_TAIL    0x33u
#define POD_FRAME_LAST    (POD_FRAME_LEN - 1)
#define REPLY_LEN         7u            /* battery -> pod: 80 C5 lvl mode flags sum8 00 */
#define REPLY_HEAD        0x80u
#define REPLY_SYNC        0xC5u

#define POD_PWR_PENDING   0x80u         /* g_pod[8]: PA6 asserted, rail not yet proven */
#define POD_RAIL_MV       2400u         /* ch9 average must exceed this ... */
#define POD_RAIL_TICKS    50            /* ... for this many 250 Hz ticks (ctr > 50) */
#define POD_RETRY_TICKS   3000u         /* re-assert PA6 every 3000 ticks (12 s) if still pending */

#define LINK_TURN_MIN     20u           /* PA2 must be high for > 20 TIM17 ticks ... */
#define LINK_TURN_SEND    50u           /* ... and the reply goes out on tick 50 */
#define LINK_TX_MIN_TICKS 12            /* TX complete is honoured only after 12 ticks */
#define LINK_TX_TIMEOUT   300           /* TX not complete after 300 ticks (30 ms): give up */
#define LINK_RX_TIMEOUT   300u          /* no frame within 300 ticks after turnaround: give up */

/* ---- link state ------------------------------------------------------------------------- */
enum link_state { LINK_IDLE = 0, LINK_TX = 1, LINK_RX = 2 };
enum pod_pwr_state { PPWR_ASSERT = 0, PPWR_SETTLE = 1 };

/* ---- RAM views: the widths the stock accesses use (fw_ram.h guessed some of them wrong) ----- */
#define g_rx_enable16     FW_U16(0x2000016E)   /* g_rx_enable, but ldrh/strh in the ISR and link task */
#define g_rx_timeout16    FW_U16(0x200000CA)   /* g_rx_timeout: strh 0 per byte; app_main counts loops */
#define g_rx_first        FW_U8(0x200000CC)    /* ram_00cc: 1 = first frame seen (session_task -> 2) */
#define g_link_state      FW_U8(0x20000164)    /* ram_0164: enum link_state */
#define g_tx_tick         FW_U16(0x20000170)   /* ram_0170: TIM17 ticks in LINK_TX */
#define g_turn_ctr        FW_U32(0x20000178)   /* ram_0178: PA2-high run length while idle */
#define g_rx_wait         FW_U32(0x2000017C)   /* ram_017c: TIM17 ticks in LINK_RX */
#define g_usart_sr        FW_U32(0x20000180)   /* ram_0180: last USART2 SR seen by the ISR */
#define g_rx_count        FW_U32(0x20000188)   /* ram_0188: bytes assembled in g_rx_buf */
#define g_link_evt        FW_U32(0x20000190)   /* ram_0190: bit0 TX complete, bit1 RX complete */
#define g_link_evt8       FW_U8(0x20000190)
#define g_tick_flags      FW_U32(0x2000019C)   /* ram_019c: bit1 = 250 Hz tick for pod_power_task */
#define g_tick_flags8     FW_U8(0x2000019C)
#define g_evt_flags       FW_U32(0x200001B0)   /* ram_01b0: bit4 = send reply now (bit5 -> 50 ticks later) */
#define g_evt_flags8      FW_U8(0x200001B0)
#define g_flags8          FW_U8(0x200001CC)    /* g_flags low byte: bit1 pod connected */
#define ram_01d4_32       FW_U32(0x200001D4)
#define g_rx_fail_ctr     FW_U32(0x20000310)   /* ram_0310: RX timeouts since last good frame */
#define g_ui_state8       FW_U8(0x20000324)    /* g_ui_state is written as a byte here */
#define g_batt_pct16      FW_U16(0x2000034C)
#define g_pod_pct16       FW_U16(0x20000352)
#define g_batt_mv16       FW_U16(0x2000036C)
#define g_pod_level8      FW_U8(0x20000378)
#define g_pod_bars        FW_U8(0x20000440)    /* ram_0440: pod % / 10 */
#define g_pod_pwr_state   FW_U8(0x2000010A)    /* ram_010a: enum pod_pwr_state */
#define g_pod_pwr_ctr     FW_U16(0x20000706)   /* ram_0706 = g_pod+2: ticks since PA6 asserted */
#define g_pod_rail_ctr    FW_U16(0x20000708)   /* ram_0708 = g_pod+4: consecutive ticks with ch9 > 2400 */
#define g_pod_lvl_off     ram_07ce             /* g_link_stats[26]: added to g_pod_level_ for TX byte 2 */
#define g_link_mode       ram_07d4             /* g_link_stats[32]: 0 / 3 by charger flag */
#define g_rx_byte         FW_U8(0x200007F0)    /* ram_07f0: last byte read from DR */

/* ---- this module ---------------------------------------------------------------------------- */
void     USART2_IRQHandler(void);
void     fn_080022d0(uint8_t *dst, const uint8_t *src, uint32_t n);   /* byte copy, 8-bit counter */
void     pod_link_task(void);
uint32_t fn_080079e0(const uint8_t *p, int len);                      /* 8-bit sum of len bytes */
void     uart_tx_mode(void);
void     uart_rx_mode(void);
void     uart_rearm_rx(void);
HAL_StatusTypeDef uart2_init(void);
void     HAL_UART_ErrorCallback(void *huart);
void     HAL_UART_RxCpltCallback(void *huart);
void     HAL_UART_TxCpltCallback(void *huart);
void     pod_power_on(void);
void     pod_power_off(void);
void     pod_power_task(void);
uint32_t ch9_read(void);

/* ---- external (asm) ------------------------------------------------------------------------- */
void     delay_loop(uint32_t n);       /* n x 44 iterations of a byte loop */
