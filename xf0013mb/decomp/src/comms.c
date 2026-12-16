/*
 * comms.c -- the dock link: USART1 single-wire half-duplex on PA2, 57600 8E1.
 *
 * The pod is a pure responder.  The dock sends a 6-byte poll  C5 b1 b2 b3 b4 sum  and the pod
 * answers with a 10-byte telemetry frame  5C inh status batt% usage% faults 1C 0D sum 00.
 * Receiving is done byte by byte in the USART1 interrupt (usart1_isr); everything else runs from
 * the 1 kHz main loop tick (comms_tick) as a small state machine in COMMS.tx_state:
 *
 *   IDLE --ISR: valid poll--> FRAME --tick: apply--> REPLY --tick: UART free, send--> BUSY
 *     ^                                                                                |
 *     +---------------------------- HAL_UART_TxCpltCallback ---------------------------+
 *
 * The same RX ISR also watches for six consecutive 0x7F bytes (the AN3155 autobaud byte):
 * that erases the boot marker page and resets into the stock bootloader (DFU).
 *
 * REPLACES: comms_tick usart1_isr USART1_IRQHandler uart_init HAL_UART_TxCpltCallback HAL_UART_MspInit uart_gpio_init usart_wake_exti pb5_drive dfu_erase_boot_marker */
#include "fw.h"
#include "comms.h"

#define PA2               4u            /* GPIO_PIN_2: the dock line                      */
#define PB5               0x20u         /* GPIO_PIN_5                                     */
#define GPIO_SPEED_HIGH   2u
#define GPIO_AF1_USART1   1u            /* PA2 AF1 = USART1_TX (used for both directions)  */


/* Firmware ID bytes, reply bytes 6 and 7, from the "fw_id" table in flash (0x08002000:
 * 'X' 'F' 0D 00 01 1C -> byte 6 = fw_id[5] = 0x1C, byte 7 = fw_id[2] = 0x0D). */
#define FW_ID_REPLY6      (fw_id[5])
#define FW_ID_REPLY7      (fw_id[2])

#define REPLY_HEADER      0x5C
#define POLL_SYNC         0xC5
#define DFU_SYNC          0x7F          /* AN3155 autobaud byte */

#define LINK_TIMEOUT_TICKS 500          /* comms_tick runs at 1 kHz: ~0.5 s without a poll */
#define IRQ_STORM_LIMIT    100          /* USART interrupts per 10 ms window (see usart1_isr) */

static inline uart_handle_t *huart1(void)
{
    return (uart_handle_t *)&COMMS.huart;
}

/* ----------------------------------------------------------------------------------------- */

/* 08001730: erase the 128-byte boot marker page at 0x08000F80 (all 0xA5 when valid).  With
 * it gone the stock bootloader stays resident after reset and speaks AN3155 on PA2. */
void dfu_erase_boot_marker(void)
{
    struct {                              /* FLASH_EraseInitTypeDef (Puya) */
        uint32_t TypeErase;
        uint32_t PageAddress;
        uint32_t NbPages;
    } erase = { 2 /* page erase */, 0x08000F80, 1 };
    uint32_t page_error;

    if (HAL_FLASH_Unlock() != HAL_OK)
        Error_Handler();
    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK)
        Error_Handler();
    if (HAL_FLASH_Lock() != HAL_OK)
        Error_Handler();
    if (page_error != 0xFFFFFFFFu)        /* HAL: 0xFFFFFFFF = no failing page */
        Error_Handler();
}

/* 08001C48: on != 0 -> PB5 push-pull output driven low (no pull); on == 0 -> PB5 floating
 * input.  Called with 1 at boot, before sleep and on each dock link-up; nothing in the stock
 * firmware ever calls it with 0. */
void pb5_drive(uint32_t on)
{
    GPIO_InitTypeDef gpio;                /* .Alternate unused for these modes */

    gpio.Pin   = PB5;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = 0;
    if (on) {
        gpio.Mode = GPIO_MODE_OUTPUT_PP;
        HAL_GPIO_Init(GPIOB, &gpio);
        HAL_GPIO_WritePin(GPIOB, PB5, 0);
    } else {
        gpio.Mode = GPIO_MODE_INPUT;
        HAL_GPIO_Init(GPIOB, &gpio);
    }
}

/* 0800665C: PA2 as USART1 single-wire pin: AF1 open-drain, high speed, pull-up (or pull-down
 * when pullup == 0, which the stock code never asks for). */
void uart_gpio_init(uint32_t pullup)
{
    GPIO_InitTypeDef gpio = { 0 };

    gpio.Mode      = GPIO_MODE_AF_OD;
    gpio.Pull      = pullup ? GPIO_PULLUP : GPIO_PULLDOWN;
    gpio.Speed     = GPIO_SPEED_HIGH;
    gpio.Alternate = GPIO_AF1_USART1;
    gpio.Pin       = PA2;
    HAL_GPIO_Init(GPIOA, &gpio);
}

/* 0800498C: HAL hook, called from HAL_HalfDuplex_Init while the handle is in RESET state. */
void HAL_UART_MspInit(void *huart)
{
    if (((uart_handle_t *)huart)->Instance == USART1)
        uart_gpio_init(1);
}

/* Shared by the storm guard and usart_wake_exti: silence USART1 completely.
 * Clear a pending PA2 EXTI, mask the USART1 IRQ, de-init the handle, pulse the USART1 reset
 * and gate its clock off.  Inlined into both callers (no stack frame of its own, see
 * uart_init). */
static inline __attribute__((always_inline)) void uart_shutdown(void)
{
    EXTI->PR = PA2;                                   /* write-1-to-clear line 2 */
    HAL_NVIC_DisableIRQ(USART1_IRQn);
    HAL_UART_DeInit(huart1());
    RCC->APBRSTR2 |= RCC_APBRSTR2_USART1RST;
    RCC->APBRSTR2 &= ~RCC_APBRSTR2_USART1RST;
    RCC->APBENR2  &= ~RCC_APBENR2_USART1EN;
}

/* 08002204: before STOP: hand PA2 from the USART to EXTI line 2 (rising edge, no pull) so
 * dock activity wakes the pod.  After wake, board init calls uart_init() again. */
void usart_wake_exti(void)
{
    GPIO_InitTypeDef gpio = { 0 };

    uart_shutdown();
    gpio.Pull = GPIO_NOPULL;
    gpio.Mode = GPIO_MODE_IT_RISING;
    gpio.Pin  = PA2;
    HAL_GPIO_Init(GPIOA, &gpio);
    HAL_NVIC_SetPriority(EXTI2_3_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(EXTI2_3_IRQn);
}

/* 08001B28: bring up the dock link.
 *
 * Before handing PA2 to the USART, the stock code makes it a GPIO open-drain output with
 * pull-up and toggles it four times: two short low pulses (if ODR bit 2 was 1; inverted
 * otherwise) on the dock line, back to the starting level.
 *
 * Stock bug kept on purpose: both HAL_GPIO_Init calls leave GPIO_InitTypeDef.Speed
 * uninitialised, so HAL_GPIO_Init ORs whatever stale word is on the stack (unmasked, shifted
 * left by 4) into GPIOA->OSPEEDR.  (.Alternate is also unset for the first call, but OUTPUT_OD
 * does not use it.)  To read the very same stale word, the struct must live exactly where
 * ARMCC put it: entry SP - 0x1C (frame push {r4,lr}; sub sp,#0x18; struct at sp+4, so .Speed
 * is at entry SP - 0x10).  gcc's own frame layout cannot be pinned down, so this naked
 * wrapper builds the stock frame and passes the struct's address to the C body.  Callers must
 * also reach uart_init at the stock stack depth (see usart1_isr / USART1_IRQHandler).
 */
static void uart_init_body(GPIO_InitTypeDef *gpio) __attribute__((used, noinline));

void uart_init(void) __attribute__((naked));

void uart_init(void)
{
    __asm volatile(
        "push {r4, lr}          \n"
        "sub  sp, #0x18         \n"
        "add  r0, sp, #4        \n"     /* &gpio, where ARMCC kept it */
        "bl   uart_init_body    \n"
        "add  sp, #0x18         \n"
        "pop  {r4, pc}          \n");
}

static void uart_init_body(GPIO_InitTypeDef *gpio)
{
    volatile comms_t *c = &COMMS;
    uart_handle_t *h = huart1();

    /* __HAL_RCC_USART1_CLK_ENABLE(): set, then read back to let the clock settle */
    RCC->APBENR2 |= RCC_APBENR2_USART1EN;
    (void)(RCC->APBENR2 & RCC_APBENR2_USART1EN);

    gpio->Mode = GPIO_MODE_OUTPUT_OD;         /* .Speed: stale, see above */
    gpio->Pull = GPIO_PULLUP;
    gpio->Pin  = PA2;
    HAL_GPIO_Init(GPIOA, gpio);
    for (uint8_t i = 0; i < 4; i++)
        HAL_GPIO_TogglePin(GPIOA, PA2);

    gpio->Mode      = GPIO_MODE_AF_OD;
    gpio->Pull      = GPIO_PULLUP;
    gpio->Pin       = PA2;
    gpio->Alternate = GPIO_AF1_USART1;
    HAL_GPIO_Init(GPIOA, gpio);

    /* 57600 baud (0xE100), 9-bit word (0x1000 = M: 8 data + parity), 1 stop, even parity
     * (0x400 = PCE), no flow control, TX|RX (0xC). */
    c->huart.Instance          = USART1;
    c->huart.Init.BaudRate     = 57600;
    c->huart.Init.WordLength   = USART_CR1_M;
    c->huart.Init.StopBits     = 0;
    c->huart.Init.Parity       = USART_CR1_PCE;
    c->huart.Init.HwFlowCtl    = 0;
    c->huart.Init.Mode         = USART_CR1_TE | USART_CR1_RE;
    HAL_HalfDuplex_Init(h);               /* calls HAL_UART_MspInit -> uart_gpio_init(1) */

    HAL_NVIC_SetPriority(USART1_IRQn, 1, 1);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
    HAL_HalfDuplex_EnableReceiver(h);
    c->huart.Instance->CR1 |= USART_CR1_RXNEIE;   /* the RX ISR does its own byte handling */

    __aeabi_memclr((void *)c->rx_buf, sizeof c->rx_buf);
    __aeabi_memclr((void *)c->tx_buf, 6);         /* stock clears only bytes 0..5 */
    c->tx_state  = COMMS_TX_IDLE;
    c->tx_buf[0] = REPLY_HEADER;
    c->tx_buf[1] = 0;
    c->status    = 0;
    /* Not reset here: flags (inhibit / link-up), rx_idx, dfu_7f_run, link_timer. */
}

/* 08004A04: reply sent -> turn the line around and listen for the next poll. */
void HAL_UART_TxCpltCallback(void *huart)
{
    volatile comms_t *c = &COMMS;

    c->huart.Instance->CR1 &= ~USART_CR1_TXEIE;
    HAL_HalfDuplex_EnableReceiver(huart1());
    c->huart.Instance->CR1 |= USART_CR1_RXNEIE;
    c->rx_idx   = 0;
    c->tx_state = COMMS_TX_IDLE;
}

/* 080019F0: USART1 interrupt body.
 *
 * 1. Storm guard: more than 100 interrupts within one 10 ms window (app_main clears the counter
 *    at 100 Hz) -> tear the USART down and re-run uart_init().
 * 2. If RXNE: take the byte.  Six 0x7F in a row -> erase boot marker and reset (DFU).
 *    While no reply is pending, assemble the 6-byte poll; a frame with a good checksum moves
 *    tx_state to FRAME for comms_tick.
 * 3. Always chain to HAL_UART_IRQHandler (it handles TXE/TC for the reply).
 *
 * The SR/DR accesses go through the handle's Instance pointer, as in the stock code.
 */
void usart1_isr(void)
{
    volatile comms_t *c = &COMMS;

    if (g_usart_irq_count++ > IRQ_STORM_LIMIT) {
        g_usart_irq_count = 0;
        g_usart_storm_resets++;
        uart_shutdown();
        uart_init();
    }

    uint32_t sr = c->huart.Instance->SR;
    if (sr & USART_SR_RXNE) {
        uint8_t byte = (uint8_t)c->huart.Instance->DR;

        if (byte == DFU_SYNC) {
            c->dfu_7f_run++;
            if (c->dfu_7f_run > 5) {
                c->dfu_7f_run = 0;
                dfu_erase_boot_marker();
                HAL_NVIC_SystemReset();
            }
        } else {
            c->dfu_7f_run = 0;
        }

        if (c->tx_state == COMMS_TX_IDLE) {
            /* The byte is always stored first; at index 0 only 0xC5 advances the index. */
            c->rx_buf[c->rx_idx] = byte;
            if (c->rx_idx == 0) {
                if (byte == POLL_SYNC) {
                    c->rx_idx++;
                    c->rx_buf[0] = byte;
                }
            } else {
                c->rx_idx++;
                if (c->rx_idx >= sizeof c->rx_buf) {
                    c->rx_idx = 0;
                    /* bad checksum: dropped silently, no NACK */
                    if (checksum8(c->rx_buf, 5) == c->rx_buf[5])
                        c->tx_state = COMMS_TX_FRAME;
                }
            }
        }
    }
    HAL_UART_IRQHandler(huart1());
}

/* 080066FE: vector entry.  Kept as a real call (not a tail call) so usart1_isr, and from it
 * uart_init, run at the stock stack depth (see uart_init). */
__attribute__((optimize("no-optimize-sibling-calls")))
void USART1_IRQHandler(void)
{
    usart1_isr();
}

/* 08001880: dock link state machine, called from the 1 kHz main loop branch. */
void comms_tick(void)
{
    volatile comms_t *c = &COMMS;

    switch (c->tx_state) {
    case COMMS_TX_IDLE:
    default: {                            /* stock: any unknown state behaves like IDLE */
        uint16_t t = c->link_timer;
        c->link_timer = t + 1;
        if (t > LINK_TIMEOUT_TICKS) {
            c->link_timer = 0;
            if (c->flags & COMMS_LINK_UP) {
                /* link lost: inhibit is kept, but an inhibited pod also stops the LED */
                c->flags &= ~COMMS_LINK_UP;
                if (c->flags & COMMS_INHIBIT)
                    g_led_mode = 0;
            }
        }
        break;
    }

    case COMMS_TX_FRAME:                  /* valid poll from the ISR: apply it */
        c->link_timer = 0;
        if (!(c->flags & COMMS_LINK_UP)) {
            c->flags |= COMMS_LINK_UP;
            pb5_drive(1);
        }
        g_sleep_counter = 0;              /* dock traffic keeps the pod awake */
        c->flags = (c->flags & ~COMMS_INHIBIT) | ((c->rx_buf[1] & 1) ? COMMS_INHIBIT : 0);
        g_mode   = (g_mode & ~0x20) | ((c->rx_buf[2] & 1) ? 0x20 : 0);   /* 1 = dual coil */
        __aeabi_memclr((void *)c->rx_buf, sizeof c->rx_buf);
        c->tx_state = COMMS_TX_REPLY;
        break;

    case COMMS_TX_REPLY:
        if (c->huart.gState != HAL_UART_STATE_READY)
            return;                       /* previous transfer still running */
        /* tx_buf[0] = 0x5C was set by uart_init; tx_buf[9] is never written (0 from .bss) */
        c->tx_buf[1] = (c->flags & COMMS_INHIBIT) ? 1 : 0;
        c->tx_buf[2] = c->status;
        c->tx_buf[3] = g_batt_pct;
        c->tx_buf[4] = g_usage_pct;
        c->tx_buf[5] = g_fault_latch;
        c->tx_buf[6] = FW_ID_REPLY6;
        c->tx_buf[7] = FW_ID_REPLY7;
        c->tx_buf[8] = checksum8(c->tx_buf, 8);
        if (HAL_HalfDuplex_EnableTransmitter(huart1()) != HAL_OK)
            Error_Handler();
        if (HAL_UART_Transmit_IT(huart1(), (uint8_t *)c->tx_buf, sizeof c->tx_buf) != HAL_OK)
            Error_Handler();
        c->tx_state = COMMS_TX_BUSY;
        break;

    case COMMS_TX_BUSY:                   /* HAL_UART_TxCpltCallback ends this state */
        break;
    }
}
