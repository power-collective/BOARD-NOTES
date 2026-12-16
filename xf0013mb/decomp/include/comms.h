/*
 * comms.h -- the dock link: state block at 0x20000340 and its UART handle.
 *
 * The stock firmware keeps everything for the single-wire dock link (USART1 half-duplex on
 * PA2, 57600 8E1, see ../PROTOCOL.md) in one 0x18-byte block followed directly by the HAL
 * UART handle.  The asm addresses all of it relative to 0x20000340, so the layout is fixed.
 */
#pragma once
#include "fw.h"

/* Puya/STM32-F1-style UART_HandleTypeDef, only as far as this firmware uses it.  Offsets
 * 0x44..0x48 are taken from HAL_UART_DeInit (0x0800479C):
 * it sets gState = BUSY at +0x45, then ErrorCode(+0x48) = 0, gState = RxState = RESET and
 * unlocks +0x44. */
typedef struct {
    USART_TypeDef *Instance;           /* +0x00 */
    struct {
        uint32_t BaudRate;             /* +0x04 */
        uint32_t WordLength;           /* +0x08 */
        uint32_t StopBits;             /* +0x0C */
        uint32_t Parity;               /* +0x10 */
        uint32_t Mode;                 /* +0x14 */
        uint32_t HwFlowCtl;            /* +0x18 */
        uint32_t OverSampling;         /* +0x1C */
    } Init;
    uint8_t  _hal_private[0x24];       /* +0x20 buffer pointers/counters, DMA handles */
    uint8_t  Lock;                     /* +0x44 */
    uint8_t  gState;                   /* +0x45 TX side / global state */
    uint8_t  RxState;                  /* +0x46 */
    uint8_t  _pad47;
    uint32_t ErrorCode;                /* +0x48 */
} uart_handle_t;

#define HAL_UART_STATE_READY   0x20u

/* The comms block. */
typedef struct {
    uint8_t  flags;          /* +0x00  COMMS_INHIBIT | COMMS_LINK_UP                          */
    uint8_t  dfu_7f_run;     /* +0x01  consecutive 0x7F bytes received (6 -> enter bootloader) */
    uint8_t  rx_idx;         /* +0x02  next write index into rx_buf (0 = hunting for 0xC5)    */
    uint8_t  tx_buf[10];     /* +0x03  telemetry reply, see comms_tick()                      */
    uint8_t  rx_buf[6];      /* +0x0D  poll frame C5 b1 b2 b3 b4 sum                          */
    uint8_t  status;         /* +0x13  reply byte 2: status flags (= g_status)                */
    uint16_t link_timer;     /* +0x14  comms_tick calls (1 kHz) since the last valid poll     */
    uint8_t  tx_state;       /* +0x16  COMMS_TX_*                                             */
    uint8_t  _pad17;
    uart_handle_t huart;     /* +0x18  = FW_huart1 (0x20000358)                               */
} comms_t;

_Static_assert(offsetof(comms_t, tx_buf) == 0x03, "comms layout");
_Static_assert(offsetof(comms_t, rx_buf) == 0x0D, "comms layout");
_Static_assert(offsetof(comms_t, status) == 0x13, "comms layout");
_Static_assert(offsetof(comms_t, link_timer) == 0x14, "comms layout");
_Static_assert(offsetof(comms_t, tx_state) == 0x16, "comms layout");
_Static_assert(offsetof(comms_t, huart) == 0x18, "comms layout");
_Static_assert(offsetof(comms_t, huart.gState) == 0x18 + 0x45, "comms layout");

#define COMMS          (*(volatile comms_t *)0x20000340)

/* comms_t.flags */
#define COMMS_INHIBIT  0x04u     /* last poll had byte 1 bit 0 set: no firing, LED off      */
#define COMMS_LINK_UP  0x08u     /* a valid poll arrived within the last ~500 ms            */

/* comms_t.tx_state */
enum {
    COMMS_TX_IDLE   = 0,         /* receiving; counts the link timeout                       */
    COMMS_TX_FRAME  = 1,         /* ISR got a valid poll; comms_tick applies it               */
    COMMS_TX_REPLY  = 2,         /* send the reply as soon as the UART is free               */
    COMMS_TX_BUSY   = 3,         /* reply in flight; HAL_UART_TxCpltCallback returns to IDLE */
};

/* Functions in comms.c that fw.h does not declare. */
void USART1_IRQHandler(void);
void HAL_UART_TxCpltCallback(void *huart);
void HAL_UART_MspInit(void *huart);
