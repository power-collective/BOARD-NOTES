/*
 * comms.c -- the pogo-pin pod link and the pod power switch.
 *
 * Wire: PA2 (USART2_TX, AF4) and PA3 (USART2_RX, AF4) are one net.  Half duplex is done with pin
 * modes, not HDSEL: uart_tx_mode() puts PA2 on the USART and parks PA3 as an input,
 * uart_rx_mode() does the reverse.  g_rx_enable16 gates the RX ISR so the transmitter never
 * parses its own echo.
 *
 *   pod -> battery, 13 bytes, parsed byte by byte in USART2_IRQHandler:
 *     [0]=5C [1]=pod% [2]=status [3..4]=u16 [5..8]=pod id (BE) [9..10]=u16 [11]=? [12]=33
 *   battery -> pod, 7 bytes, built in pod_link_task and sent with HAL_UART_Transmit_IT:
 *     [0]=80 [1]=C5 [2]=level+offset [3]=mode [4]=pod[8]|charger [5]=sum8([1..4]) [6]=00
 *
 * pod_link_task runs from the 10 kHz TIM17 tick (HAL_TIM_PeriodElapsedCallback):
 *
 *   IDLE --evt bit4 (250 Hz tick, 50 ticks after bit5)--> build reply, tx_mode, Transmit_IT --> TX
 *   IDLE --PA2 high for ticks 21..50 (bus idle after a pod frame)--> same, with [0]=00    --> TX
 *   TX   --TxCplt (evt bit0) and >= 12 ticks--> rx_mode, rx_enable=1, RXNEIE on            --> RX
 *   TX   --300 ticks without TxCplt--> rx_mode                                             --> IDLE
 *   RX   --frame done (evt bit1, from the ISR or RxCplt)--> rx_mode                        --> IDLE
 *   RX   --300 ticks without a frame--> rx_fail_ctr++, rx_mode                             --> IDLE
 *
 * pod_power_task runs from the main loop on the 250 Hz tick flag (g_tick_flags bit1) while
 * g_pod[8] == 0x80 (power-up pending): assert PA6, wait 50 ticks, then require ch9 > 2400 mV
 * for 50 consecutive ticks -> pending cleared; re-assert every 3000 ticks (12 s) meanwhile.
 *
 * REPLACES: USART2_IRQHandler fn_080022d0 pod_link_task fn_080079e0 uart_tx_mode uart_rx_mode uart_rearm_rx uart2_init HAL_UART_ErrorCallback HAL_UART_RxCpltCallback HAL_UART_TxCpltCallback pod_power_on pod_power_off pod_power_task ch9_read */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "comms.h"

/* ARMCC's __rt_uidivmod on a zero divisor returns quotient 0xFFFFFFFF (its restoring loop
 * subtracts nothing and sets every quotient bit); libgcc would return something else, so the
 * one unguarded division in the ISR goes through this. */
static uint32_t udiv_armcc(uint32_t a, uint32_t b)
{
    return b ? a / b : 0xFFFFFFFFu;
}

/* ---- small helpers (stock library-less routines) -------------------------------------------- */

/* 080022D0: copy n bytes.  The counter is kept in a byte after the first step, so n > 256
 * copies 1 + ((n - 1) & 0xFF) bytes; every caller passes 13. */
void fn_080022d0(uint8_t *dst, const uint8_t *src, uint32_t n)
{
    uint32_t cnt = n;

    while (cnt != 0) {
        *dst++ = *src++;
        cnt = (uint8_t)(cnt - 1);
    }
}

/* 080079E0: 8-bit checksum of len bytes (byte index, signed compare: len > 255 never ends). */
uint32_t fn_080079e0(const uint8_t *p, int len)
{
    uint32_t sum = 0;
    int i = 0;

    while (i < len) {
        sum += *p++;
        i = (uint8_t)(i + 1);
    }
    return sum & 0xFFu;
}

/* ---- pin-mode turnaround -------------------------------------------------------------------- */

/* 08008404: listen: PA2 plain input, PA3 = USART2_RX (AF4). */
void uart_rx_mode(void)
{
    GPIO_InitTypeDef g = { 0 };

    g.Pin = PA2_PIN;  g.Mode = GPIO_MODE_INPUT;  g.Pull = GPIO_NOPULL;  g.Speed = GPIO_SPEED_HIGH;
    g.Alternate = 0;
    HAL_GPIO_Init(GPIOA, &g);
    g.Pin = PA3_PIN;  g.Mode = GPIO_MODE_AF_PP;  g.Pull = GPIO_NOPULL;  g.Speed = GPIO_SPEED_HIGH;
    g.Alternate = GPIO_AF4_USART2;
    HAL_GPIO_Init(GPIOA, &g);
}

/* 0800844A: transmit: PA2 = USART2_TX (AF4), PA3 plain input. */
void uart_tx_mode(void)
{
    GPIO_InitTypeDef g = { 0 };

    g.Pin = PA2_PIN;  g.Mode = GPIO_MODE_AF_PP;  g.Pull = GPIO_NOPULL;  g.Speed = GPIO_SPEED_HIGH;
    g.Alternate = GPIO_AF4_USART2;
    HAL_GPIO_Init(GPIOA, &g);
    g.Pin = PA3_PIN;  g.Mode = GPIO_MODE_INPUT;  g.Pull = GPIO_NOPULL;  g.Speed = GPIO_SPEED_HIGH;
    g.Alternate = GPIO_AF4_USART2;
    HAL_GPIO_Init(GPIOA, &g);
}

/* 08008B7C: EXTI2_3 wake path: both PA2 and PA3 back to plain inputs (the EXTI edge mode they
 * had for STOP is dropped; the USART is re-initialised later by the wake sequence).  Stock
 * leaves .Alternate uninitialised; HAL_GPIO_Init does not read it for input mode. */
void uart_rearm_rx(void)
{
    GPIO_InitTypeDef g;

    g.Pin = PA2_PIN;  g.Mode = GPIO_MODE_INPUT;  g.Pull = GPIO_NOPULL;  g.Speed = GPIO_SPEED_HIGH;
    g.Alternate = 0;
    HAL_GPIO_Init(GPIOA, &g);
    g.Pin = PA3_PIN;
    HAL_GPIO_Init(GPIOA, &g);
}

/* ---- USART2 bring-up and HAL callbacks ------------------------------------------------------ */

/* 08008520: MX_USART2_UART_Init: 57600 baud, 9-bit word (8 data + parity), 1 stop, even
 * parity, TX|RX, no flow control.  HAL_UART_Init -> HAL_UART_MspInit (GPIOA + USART2 clocks,
 * PA2/PA3 as pulled-down inputs, NVIC 28 prio 0).  Also the recovery path of the error callback.
 * Returns the HAL_UART_Init status (callers ignore it). */
HAL_StatusTypeDef uart2_init(void)
{
    volatile UART_HandleTypeDef *h = HUART2;
    uint32_t tmp;

    RCC->APBENR1 |= RCC_APBENR1_USART2EN;             /* __HAL_RCC_USART2_CLK_ENABLE */
    tmp = RCC->APBENR1 & RCC_APBENR1_USART2EN;        /* ... with its read-back */
    (void)tmp;

    h->Instance   = USART2;
    h->BaudRate   = 57600;
    h->WordLength = USART_CR1_M;                      /* 0x1000: 9 bits = 8 data + parity */
    h->StopBits   = 0;
    h->Parity     = USART_CR1_PCE;                    /* 0x400: even parity */
    h->HwFlowCtl  = 0;
    h->Mode       = USART_CR1_TE | USART_CR1_RE;      /* 0xC */
    return HAL_UART_Init(huart2);
}

/* 080056C0: UART error (parity / framing / noise / overrun): DeInit, hold USART2 in reset
 * (APBRSTR1 bit 17 is set and never cleared here -- the next uart2_init re-enables only the
 * clock, so the peripheral stays reset until something else clears the bit), re-init. */
void HAL_UART_ErrorCallback(void *huart)
{
    (void)huart;
    HAL_UART_DeInit(huart2);
    RCC->APBRSTR1 |= RCC_APBRSTR1_USART2RST;
    uart2_init();
}

/* 080059AC: HAL receive-complete (only reachable through HAL_UART_IRQHandler's own RX path,
 * i.e. when the ISR passes the interrupt to the HAL): while listening, flag "frame done" and
 * zero the RX failure counter. */
void HAL_UART_RxCpltCallback(void *huart)
{
    (void)huart;
    if (g_link_state == LINK_RX) {
        g_link_evt = (g_link_evt & ~2u) + 2u;
        g_rx_fail_ctr = 0;
    }
}

/* 08005A34: HAL transmit-complete: while sending, flag "TX done" for pod_link_task. */
void HAL_UART_TxCpltCallback(void *huart)
{
    (void)huart;
    if (g_link_state == LINK_TX)
        g_link_evt = ((g_link_evt >> 1) << 1) + 1u;
}

/* ---- the RX interrupt: frame parser --------------------------------------------------------- */

/* Build the 7-byte reply at g_tx_buf.  head is 0x80 when the reply is triggered by the 250 Hz
 * event flag and 0x00 when it is triggered by the bus going idle after a pod frame. */
static void build_reply(uint8_t head)
{
    g_tx_buf[0] = head;
    g_tx_buf[1] = REPLY_SYNC;
    g_tx_buf[2] = (uint8_t)(g_pod_lvl_off + ram_0368);
    g_tx_buf[3] = g_mode;
    g_tx_buf[4] = (uint8_t)(g_pod[8] | g_charger_flag);
    g_tx_buf[5] = (uint8_t)fn_080079e0((const uint8_t *)g_tx_buf + 1, 4);
    g_tx_buf[6] = 0;
}

/* The bookkeeping done once a complete, well-terminated frame sits in g_rx_buf (rx_count has
 * already wrapped to 0).  Everything in "pod identity" is computed from the PREVIOUS frame copy
 * at g_rx_frame: the new frame is copied over it only at the end (stock quirk, kept). */
static void frame_complete(void)
{
    /* idle-timer reset rules */
    if (g_pod[8] == 0 && g_pod_lvl_off != 0) {
        g_idle_ctr = 0;
    } else {
        if (!(g_batt_mv16 == 0 && g_pod_pct16 >= 100) &&
            g_charger_flag != 1 && g_pod[8] != POD_PWR_PENDING)
            g_idle_ctr = 0;
    }
    g_rx_timeout16 = 0;

    /* two app flags veto the whole frame (no identity update, no copy, no pct update) */
    if (ram_0258 != 0 || ram_0254 != 0)
        return;

    if (g_rx_buf[0] == POD_FRAME_HEAD) {
        const volatile uint8_t *f = g_rx_frame;             /* the previous frame */
        uint32_t w910 = ((uint32_t)f[9] << 8) + f[10];
        uint32_t id   = ((uint32_t)f[5] << 24) + ((uint32_t)f[6] << 16) +
                        ((uint32_t)f[7] << 8) + f[8];

        g_rx_timeout16 = 0;
        ram_030a = 0;
        if (id != g_pod_id) {
            /* 5-step gauge: id / ((w910 - 150) * 500), clamped to 4 */
            g_pod_level8 = (uint8_t)udiv_armcc(id, (w910 - 150u) * 500u);
            if (g_pod_level8 > 4)
                g_pod_level8 = 4;
        }
        /* (stock recomputes w910 and id here from the same bytes) */
        if (id != g_pod_id)
            g_pod_id = id;
        g_pod_w2 = ((uint32_t)f[3] << 8) + f[4];

        if (!((g_flags8 >> 1) & 1u)) {                      /* first frame: pod connected */
            __aeabi_memclr((void *)g_pod, 10);
            g_rx_first = 1;
            ram_0280 = 0;
            ram_01d4_32 &= ~4u;
            g_flags = (g_flags & ~2u) + 2u;
            g_batt_mv16 = 0;
            g_pod_lvl_off = 0;
            g_link_mode = g_charger_flag == 0 ? 0 : 3;
            if (ram_01e7 == 0 && g_charger_flag == 1) {
                ram_0278 = 0;
                ram_027c = 0;
                ram_0368 = 0;
                g_batt_pct16 = 0;
                ram_01e7 = 8;
                g_ui_state8 = 2;
            } else {
                g_link_mode = 0;
                ram_01e7 = 5;
                g_ui_state8 = 2;
                ram_029c = 0;
            }
        }
    }

    /* publish the new frame */
    fn_080022d0((uint8_t *)g_rx_frame, (const uint8_t *)g_rx_buf, POD_FRAME_LEN);
    ram_01a0 = g_rx_frame[2];
    g_pod_pct16 = g_rx_frame[1];
    g_pod_bars = (uint8_t)(g_pod_pct16 / 10);
}

/* 08008814: USART2 interrupt.  With RXNE set and g_rx_enable16 == 1 the byte is handled here;
 * anything else (TXE/TC for HAL_UART_Transmit_IT, errors, RX while not listening) goes to the
 * HAL.  Frame assembly: byte 0 must be 0x5C; bytes 1..12 are stored; at byte 12 the trailer
 * must be 0x33 for the frame to count.  After byte 12 (good or bad) the receiver is closed:
 * rx_enable = 0, RXNEIE off, and "frame done" is flagged to pod_link_task when it is listening. */
void USART2_IRQHandler(void)
{
    USART_TypeDef *u = HUART2->Instance;
    uint32_t sr = u->SR;

    g_usart_sr = sr;
    if ((g_usart_sr & USART_SR_RXNE) != USART_SR_RXNE || g_rx_enable16 != 1) {
        HAL_UART_IRQHandler(huart2);
        return;
    }

    g_rx_byte = (uint8_t)u->DR;
    if (g_rx_count == 0) {
        if (g_rx_byte == POD_FRAME_HEAD) {
            ram_01b4 &= ~0x10u;
            g_rx_count = g_rx_count + 1;
            g_rx_buf[0] = g_rx_byte;
        }
        return;                                   /* note: g_rx_timeout16 is not touched here */
    }

    g_rx_buf[g_rx_count] = g_rx_byte;
    g_rx_timeout16 = 0;
    if (g_rx_count < POD_FRAME_LAST) {
        g_rx_count = g_rx_count + 1;
        return;
    }

    g_rx_count = 0;
    if (g_rx_buf[POD_FRAME_LAST] == POD_FRAME_TAIL)
        frame_complete();

    /* close the receiver until pod_link_task re-arms it */
    g_rx_enable16 = 0;
    u->CR1 &= ~USART_CR1_RXNEIE;
    if (g_link_state == LINK_RX)
        g_link_evt = (g_link_evt & ~2u) + 2u;
}

/* ---- the link task: 10 kHz from TIM17 ------------------------------------------------------- */

/* Start a reply: clear "TX done", put PA2 on the USART and hand the 7 bytes to the HAL. */
static void start_tx(uint8_t head, int settle)
{
    g_link_state = LINK_TX;
    build_reply(head);
    g_link_evt = (g_link_evt >> 1) << 1;
    uart_tx_mode();
    if (settle)
        delay_loop(1);
    HAL_UART_Transmit_IT(huart2, (uint8_t *)g_tx_buf, REPLY_LEN);
}

/* Back to listening pin modes after a settle delay; the receiver itself is only re-enabled
 * (rx_enable, RXNEIE) on the TX -> RX transition. */
static void back_to_rx(void)
{
    uart_rx_mode();
    delay_loop(1);
}

/* 08008164: see the file header for the state machine. */
void pod_link_task(void)
{
    switch (g_link_state) {
    case LINK_IDLE:
        if ((g_evt_flags8 >> 4) & 1u) {           /* 250 Hz tick asked for a reply */
            g_evt_flags &= ~0x10u;
            start_tx(REPLY_HEAD, 0);
        }
        /* bus-idle detector: PA2 read back as a GPIO */
        if (HAL_GPIO_ReadPin(GPIOA, PA2_PIN) == 0) {
            g_turn_ctr = g_turn_ctr + 1;          /* (counts low ticks too; reset when high) */
        } else if (g_turn_ctr <= LINK_TURN_MIN) {
            g_turn_ctr = 0;
        } else {
            g_turn_ctr = g_turn_ctr + 1;
            if (g_turn_ctr == LINK_TURN_SEND) {
                g_rx_fail_ctr = 0;
                ram_0234 = 0;
                g_flags &= ~0x10u;
                g_turn_ctr = 0;
                start_tx(0x00, 1);
            } else if (g_turn_ctr > LINK_TURN_SEND) {
                g_turn_ctr = 0;
            }
        }
        break;

    case LINK_TX:
        g_tx_tick = g_tx_tick + 1;
        if (g_link_evt8 & 1u) {                   /* HAL_UART_TxCpltCallback fired */
            if ((int)g_tx_tick < LINK_TX_MIN_TICKS)
                break;
            g_tx_tick = 0;
            g_link_evt = (g_link_evt >> 1) << 1;
            g_link_state = LINK_RX;
            g_link_evt &= ~2u;
            g_rx_wait = 0;
            back_to_rx();
            g_rx_enable16 = 1;
            HUART2->Instance->CR1 |= USART_CR1_RXNEIE;
        } else if ((int)g_tx_tick >= LINK_TX_TIMEOUT) {
            g_tx_tick = 0;
            back_to_rx();
            g_link_state = LINK_IDLE;
        }
        break;

    case LINK_RX:
        if ((g_link_evt8 >> 1) & 1u) {            /* frame done (ISR) or HAL RxCplt */
            back_to_rx();
            g_link_state = LINK_IDLE;
        } else {
            g_rx_wait = g_rx_wait + 1;
            if (g_rx_wait > LINK_RX_TIMEOUT) {
                if (!((g_flags8 >> 1) & 1u))
                    ram_029c = 0;
                g_rx_fail_ctr = g_rx_fail_ctr + 1;
                g_link_state = LINK_IDLE;
                back_to_rx();
            }
        }
        g_turn_ctr = 0;
        break;

    default:
        break;
    }
}

/* ---- pod power switch (PA6) ----------------------------------------------------------------- */

/* 08002484: PA6 high, g_pod[7] = 1 (switch on). */
void pod_power_on(void)
{
    HAL_GPIO_WritePin(GPIOA, PA6_PIN, GPIO_PIN_SET);
    g_pod[7] = 1;
}

/* 08002350: PA6 low, g_pod[6] = g_pod[7] = 0 (switch off). */
void pod_power_off(void)
{
    HAL_GPIO_WritePin(GPIOA, PA6_PIN, GPIO_PIN_RESET);
    g_pod[7] = 0;
    g_pod[6] = 0;
}

/* 08001B90: ADC channel 9 (PB1): mean of the four odd slots of the DMA buffer (ch5/ch9
 * interleaved), in the same millivolt scaling as the buffer. */
uint32_t ch9_read(void)
{
    uint32_t sum = 0;
    uint8_t i;

    for (i = 0; i < 4; i++)
        sum += g_adc_buf[2 * i + 1];
    return sum >> 2;
}

/* 08000F1C: pod rail bring-up, one step per 250 Hz tick (g_tick_flags bit1, cleared here),
 * only while g_pod[8] == 0x80 (pending).
 *   ASSERT: PA6 on, counters cleared                                   -> SETTLE
 *   SETTLE: PA6 re-asserted if something switched it off; ctr++;
 *           ctr % 3000 == 0 -> back to ASSERT (re-assert every 12 s);
 *           ctr > 50: ch9 > 2400 mV -> rail_ctr++, > 50 -> pending cleared, g_link_mode by
 *           charger flag, state block 0x2000010A..0x20000111 zeroed; else rail_ctr = 0. */
void pod_power_task(void)
{
    if (!((g_tick_flags8 >> 1) & 1u))
        return;
    g_tick_flags &= ~2u;
    if (g_pod[8] != POD_PWR_PENDING)
        return;

    switch (g_pod_pwr_state) {
    case PPWR_ASSERT:
        pod_power_on();
        g_pod_pwr_ctr = 0;
        g_pod_rail_ctr = 0;
        g_pod_pwr_state = PPWR_SETTLE;
        break;

    case PPWR_SETTLE:
        if (g_pod[7] == 0)
            pod_power_on();
        if (g_pod[7] != 1)
            break;
        g_pod_pwr_ctr = g_pod_pwr_ctr + 1;
        if (g_pod_pwr_ctr % POD_RETRY_TICKS == 0) {
            g_pod_pwr_state = PPWR_ASSERT;
            g_pod_pwr_ctr = 0;
            return;
        }
        if ((int)g_pod_pwr_ctr > POD_RAIL_TICKS) {
            if (ch9_read() > POD_RAIL_MV) {
                g_pod_rail_ctr = g_pod_rail_ctr + 1;
                if ((int)g_pod_rail_ctr > POD_RAIL_TICKS) {
                    g_pod[8] = 0;
                    g_link_mode = g_charger_flag == 0 ? 0 : 3;
                    g_pod_pwr_state = PPWR_ASSERT;
                    __aeabi_memclr((void *)0x2000010A, 8);
                }
            } else {
                g_pod_rail_ctr = 0;
            }
        }
        break;

    default:                                      /* 2, 3 and anything else: nothing */
        break;
    }
}
