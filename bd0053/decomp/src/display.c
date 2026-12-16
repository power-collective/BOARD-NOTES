/* REPLACES: pls_clk_write pls_din_write pls_latch_delay pls_cfg_defaults pls_fill pls_tick pls_init pls_send_byte pls_send_marker pls_send_chunk pls_send_config pls_cfg_pack3 pls_cfg_pack0 pls_cfg_pack2 pls_cfg_pack1 display_refresh */

/*
 * display.c -- PLS916H 144-channel LED-matrix driver, bit-banged on GPIOA.
 *
 * Wiring (all GPIOA, push-pull outputs configured elsewhere at boot):
 *   PA9   CLK   idles low between bytes; data is taken on the rising edge
 *   PA10  DIN
 *   PA12  DIN mirror -- every data bit is written to PA10 and PA12 alike (BSRR/BRR 0x400 then
 *                       0x1000). pls_init() only raises PA10 (and PA9), not PA12.
 *
 * Bytes go out MSB first: per bit  CLK low (BRR) -> DIN, DIN2 (BSRR or BRR) -> CLK high (BSRR),
 * and CLK low once more after bit 0. No delays: one bit is a handful of cycles at 24 MHz.
 *
 * A complete frame (with the stock defaults, (8+1)*16 = 144 data bytes, 162 bytes in total):
 *
 *     5A FF 01 5A | 24 21 3D 01 83 | 5A FF 02 5B | data[144] | sum8 | 5A FF 04 5D | latch
 *     CONFIG mark   cfg0..3  sum8    DATA mark                        END mark
 *
 *   marker  = 5A FF id (id+0x59): id = chip_id<<4 | cmd, the 4th byte is the sum8 of the first 3.
 *   cfg sum = sum8 of the 4 packed config bytes; data sum = sum8 of the data bytes.
 *   latch   = CLK low, ~4-iteration nop delay, CLK high, CLK low (DIN still high from the last
 *             bit of 0x5D) -- shows up as a 1297th clock per frame on a logic analyser.
 *
 * The frame is streamed incrementally: each pls_tick() (main loop, via display_refresh) sends the
 * next PLS_CHUNK = 16 data bytes. The first call of a frame (g_pls_tx_pos == 0) prefixes the
 * CONFIG block and DATA marker; the call that reaches (size_code+1)*16 appends sum8, END marker
 * and latch and rewinds g_pls_tx_pos. With 144 bytes a frame therefore takes 9 calls.
 *
 * State: g_pls_tx_pos (u8, 0x200001F6), g_pls_tx_sum (u8, 0x200001F7), the unpacked config
 * PLS_CFG (pls_cfg_t, 0x20000510, see include/display.h), the packed config bytes
 * g_pls_cfg_packed[4] (0x200001FD) and the frame buffer g_pls_frame[144] (0x20000525).
 */
#include "fw.h"
#include "display.h"

#define PIN_CLK             (1u << 9)    /* PA9  */
#define PIN_DIN             (1u << 10)   /* PA10 */
#define PIN_DIN2            (1u << 12)   /* PA12 */
#define GPIO_PIN_RESET      0u
#define GPIO_PIN_SET        1u
#define LATCH_DELAY_LOOPS   4u

/* pls_clk_write -- pls_clk_write(level): PA9 (CLK) = level != 0, through HAL_GPIO_WritePin. */
void pls_clk_write(uint32_t level)
{
    HAL_GPIO_WritePin(GPIOA, PIN_CLK, level ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* pls_din_write -- pls_din_write(level): PA10 (DIN) = level != 0. Only used by pls_init(). */
void pls_din_write(uint32_t level)
{
    HAL_GPIO_WritePin(GPIOA, PIN_DIN, level ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* pls_latch_delay -- pls_latch_delay: 4 nops (well under 1 us at 24 MHz); the CLK-low time of the
 * latch pulse. Only caller is pls_send_chunk. */
void pls_latch_delay(void)
{
    for (uint8_t i = 0; i < LATCH_DELAY_LOOPS; i++)
        __asm__ volatile ("nop");
}

/* pls_cfg_defaults -- pls_cfg_defaults: load the stock configuration into PLS_CFG. Packed this gives
 * cfg bytes 24 21 3D 01 (sum 83), matching the bus capture. */
void pls_cfg_defaults(void)
{
    volatile pls_cfg_t *c = &PLS_CFG;
    c->chip_id   = 0;
    c->last_cmd  = PLS_CMD_CONFIG;
    c->size_code = 8;                      /* (8+1)*16 = 144 channels */
    c->c1_b0     = 1;
    c->c1_b1     = 0;
    c->c1_b7     = 0;
    c->c2_b4     = 3;
    c->c2_b3     = 1;
    c->c2_b2     = 1;
    c->c2_b0     = 1;
    c->c2_b6     = 0;
    c->c2_b7     = 0;
    c->c0        = 0x24;
    for (unsigned i = 0; i < 7; i++)
        c->c3_b[i] = 0;
    c->c3_b[7]   = 1;
}

/* Frame length in bytes from the config: (size_code+1)*16. */
static inline int pls_frame_len(void)
{
    return (PLS_CFG.size_code + 1) * PLS_CHUNK;
}

/* pls_fill -- pls_fill(value): set every byte of the frame buffer ((size_code+1)*16 bytes) to
 * value, then send ONE 16-byte chunk (pls_tick) -- it does not push a whole frame. If c1_b0 is
 * 0 an END marker is sent straight after (not with the stock defaults, c1_b0 = 1). Called with 0
 * after pls_init() and from the UI code (0xFF / 0) to blank or light the whole array. */
void pls_fill(uint8_t value)
{
    int n = pls_frame_len();
    for (uint16_t i = 0; i < n; i++)
        g_pls_frame[i] = value;
    pls_send_chunk(g_pls_frame);
    if (PLS_CFG.c1_b0 == 0)
        pls_send_marker(PLS_CMD_END);
}

/* pls_tick -- pls_tick: stream the next chunk of g_pls_frame. */
void pls_tick(void)
{
    pls_send_chunk(g_pls_frame);
}

/* pls_init -- pls_init (boot and after STOP wake): restart the frame, DIN and CLK high, load
 * the default config and pack it into the 4 bytes that follow the CONFIG marker. */
void pls_init(void)
{
    g_pls_tx_pos = 0;
    pls_din_write(1);                        /* DIN high */
    pls_clk_write(1);                        /* CLK high */
    pls_cfg_defaults();
    pls_cfg_pack0();
    pls_cfg_pack1();
    pls_cfg_pack2();
    pls_cfg_pack3();
}

/* pls_send_byte -- pls_send_byte(b): 8 bits MSB first on DIN+DIN2, clocked on CLK rising edges,
 * CLK left low. Direct BSRR/BRR writes (no HAL). */
void pls_send_byte(uint8_t b)
{
    for (uint8_t bit = 0; bit < 8; bit++) {
        GPIOA->BRR = PIN_CLK;
        if (b & 0x80) {
            GPIOA->BSRR = PIN_DIN;
            GPIOA->BSRR = PIN_DIN2;
        } else {
            GPIOA->BRR = PIN_DIN;
            GPIOA->BRR = PIN_DIN2;
        }
        GPIOA->BSRR = PIN_CLK;
        b = (uint8_t)(b << 1);
    }
    GPIOA->BRR = PIN_CLK;
}

/* pls_send_marker -- pls_send_marker(cmd): 5A FF id sum with id = chip_id<<4 | cmd (added, not
 * or-ed) and sum = id + 5A + FF. Records cmd in PLS_CFG.last_cmd and re-reads it from there. */
void pls_send_marker(uint8_t cmd)
{
    pls_send_byte(PLS_SYNC0);
    pls_send_byte(PLS_SYNC1);
    PLS_CFG.last_cmd = cmd;
    uint8_t id = (uint8_t)((PLS_CFG.chip_id << 4) + PLS_CFG.last_cmd);
    pls_send_byte(id);
    pls_send_byte((uint8_t)(id + PLS_MARK_SUM_ADD));
}

/* pls_send_chunk -- pls_send_chunk(frame): send the next 16 data bytes of the frame, with the
 * CONFIG block + DATA marker before the first chunk and sum8 + END marker + latch pulse after
 * the last. The chunk is always 16 bytes and the end test (pos >= frame length) runs after it.
 * pos is a u8, so a frame of 256+ bytes (size_code >= 15) would never end; the stock config
 * never does that. */
void pls_send_chunk(const volatile uint8_t *frame)
{
    if (g_pls_tx_pos == 0) {
        pls_send_marker(PLS_CMD_CONFIG);
        pls_send_config();
        pls_send_marker(PLS_CMD_DATA);
        g_pls_tx_sum = 0;
    }

    int end = g_pls_tx_pos + PLS_CHUNK;
    for (uint16_t i = g_pls_tx_pos; i < end; i++) {
        pls_send_byte(frame[i]);
        g_pls_tx_sum = frame[i] + g_pls_tx_sum;
        g_pls_tx_pos = g_pls_tx_pos + 1;
    }

    if (g_pls_tx_pos >= pls_frame_len()) {
        pls_send_byte(g_pls_tx_sum);
        pls_send_marker(PLS_CMD_END);
        /* latch: CLK low, short delay, one rising edge, back low */
        pls_clk_write(0);
        pls_latch_delay();
        pls_clk_write(1);
        pls_clk_write(0);
        g_pls_tx_pos = 0;
    }
}

/* pls_send_config -- pls_send_config: the 4 packed config bytes and their sum8. */
void pls_send_config(void)
{
    pls_send_byte(g_pls_cfg_packed[0]);
    pls_send_byte(g_pls_cfg_packed[1]);
    pls_send_byte(g_pls_cfg_packed[2]);
    pls_send_byte(g_pls_cfg_packed[3]);
    pls_send_byte((uint8_t)(g_pls_cfg_packed[0] + g_pls_cfg_packed[1] +
                          g_pls_cfg_packed[2] + g_pls_cfg_packed[3]));
}

/* The packers below add shifted fields (no masking), exactly like stock. */

/* pls_cfg_pack0 -- pls_cfg_pack0: cfg0 = c0 (0x24). */
void pls_cfg_pack0(void)
{
    g_pls_cfg_packed[0] = PLS_CFG.c0;
}

/* pls_cfg_pack1 -- pls_cfg_pack1: cfg1 = c1_b7<<7 + size_code<<2 + c1_b1<<1 + c1_b0 (0x21). */
void pls_cfg_pack1(void)
{
    volatile pls_cfg_t *c = &PLS_CFG;
    g_pls_cfg_packed[1] = (uint8_t)((c->c1_b7 << 7) + (c->size_code << 2) +
                                    (c->c1_b1 << 1) + c->c1_b0);
}

/* pls_cfg_pack2 -- pls_cfg_pack2: cfg2 = c2_b7<<7 + c2_b6<<6 + c2_b4<<4 + c2_b3<<3 + c2_b2<<2
 * + c2_b0 (0x3D). */
void pls_cfg_pack2(void)
{
    volatile pls_cfg_t *c = &PLS_CFG;
    g_pls_cfg_packed[2] = (uint8_t)((c->c2_b7 << 7) + (c->c2_b6 << 6) + (c->c2_b4 << 4) +
                                    (c->c2_b3 << 3) + (c->c2_b2 << 2) + c->c2_b0);
}

/* pls_cfg_pack3 -- pls_cfg_pack3: cfg3 = sum of c3_b[i] << (7-i) (0x01). */
void pls_cfg_pack3(void)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < 8; i++)
        v += (uint32_t)PLS_CFG.c3_b[i] << (7 - i);
    g_pls_cfg_packed[3] = (uint8_t)v;
}

/* display_refresh -- display_refresh: main-loop hook, one pls_tick() per call. */
void display_refresh(void)
{
    pls_tick();
}
