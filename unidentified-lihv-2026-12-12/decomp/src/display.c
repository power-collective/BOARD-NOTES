/* REPLACES: fn_08000a90 fn_08000ab4 pls_latch_delay pls_cfg_defaults pls_fill fn_08005698 pls_init fn_080056d8 pls_send_marker pls_send_chunk pls_send_config pls_cfg_pack3 pls_cfg_pack0 pls_cfg_pack2 pls_cfg_pack1 fn_08001a10 */

/*
 * display.c -- PLS916H 144-channel LED driver of the unidentified LiHV board, bit-banged on GPIOB.
 * The code is BD0053's driver (../../bd0053/decomp/src/display.c) with the pins moved:
 *
 *   PB6   CLK   idles low between bytes; data is taken on the rising edge
 *   PB7   DIN   (no second, mirrored DIN line as on BD0053)
 *
 * pls_init() drives DIN then CLK high (through HAL_GPIO_WritePin); pls_send_byte uses BSRR/BRR
 * directly. Bytes go out MSB first: per bit  CLK low (BRR) -> DIN (BSRR or BRR) -> CLK high
 * (BSRR), and CLK low once more after bit 0.
 *
 * A complete frame ((8+1)*16 = 144 data bytes, 162 bytes in total, 1297 CLK edges):
 *
 *     5A FF 01 5A | 24 21 3D 01 83 | 5A FF 02 5B | data[144] | sum8 | 5A FF 04 5D | latch
 *     CONFIG mark   cfg0..3  sum8    DATA mark                        END mark
 *
 * The frame is streamed incrementally: each pls_tick() (fn_08005698, called from the main loop
 * through fn_08001a10) sends the next 16 data bytes, so a frame takes 9 main-loop passes.
 *
 * State: g_pls_tx_pos (0x2000021A), g_pls_tx_sum (0x2000021B), PLS_CFG (0x20000A50), the packed
 * config g_pls_cfg_packed[4] (0x2000073C) and the frame buffer g_pls_frame[144] (0x20000A65).
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "display.h"

#define LATCH_DELAY_LOOPS   4u

/* fn_08000a90 -- pls_clk_write(level): PB6 (CLK) = level != 0, through HAL_GPIO_WritePin. */
void fn_08000a90(uint32_t level)
{
    if (level == 0)
        HAL_GPIO_WritePin(GPIOB, PLS_PIN_CLK, GPIO_PIN_RESET);
    else
        HAL_GPIO_WritePin(GPIOB, PLS_PIN_CLK, GPIO_PIN_SET);
}

/* fn_08000ab4 -- pls_din_write(level): PB7 (DIN) = level != 0. Only used by pls_init(). */
void fn_08000ab4(uint32_t level)
{
    if (level == 0)
        HAL_GPIO_WritePin(GPIOB, PLS_PIN_DIN, GPIO_PIN_RESET);
    else
        HAL_GPIO_WritePin(GPIOB, PLS_PIN_DIN, GPIO_PIN_SET);
}

/* pls_latch_delay -- 4 nops: the CLK-low time of the latch pulse. Only caller: pls_send_chunk. */
void pls_latch_delay(void)
{
    for (uint8_t i = 0; i < LATCH_DELAY_LOOPS; i++)
        __asm__ volatile ("nop");
}

/* pls_cfg_defaults -- load the stock configuration into PLS_CFG (packs to 24 21 3D 01). */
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

/* pls_fill -- pls_fill(value): set every frame byte ((size_code+1)*16) to value, then send ONE
 * 16-byte chunk (not a whole frame). If c1_b0 is 0 an END marker follows (not with the defaults).
 * Used with 0 to blank the panel (boot, wake, screen changes). */
void pls_fill(uint8_t value)
{
    int n = pls_frame_len();
    for (uint16_t i = 0; i < n; i++)
        g_pls_frame[i] = value;
    pls_send_chunk(g_pls_frame);
    if (PLS_CFG.c1_b0 == 0)
        pls_send_marker(PLS_CMD_END);
}

/* fn_08005698 -- pls_tick: stream the next chunk of g_pls_frame. */
void fn_08005698(void)
{
    pls_send_chunk(g_pls_frame);
}

/* pls_init -- (boot and after STOP wake) restart the frame, DIN and CLK high, load the default
 * config and pack it into the 4 bytes that follow the CONFIG marker. */
void pls_init(void)
{
    g_pls_tx_pos = 0;
    fn_08000ab4(1);                          /* DIN high */
    fn_08000a90(1);                          /* CLK high */
    pls_cfg_defaults();
    pls_cfg_pack0();
    pls_cfg_pack1();
    pls_cfg_pack2();
    pls_cfg_pack3();
}

/* fn_080056d8 -- pls_send_byte(b): 8 bits MSB first on PB7, clocked on PB6 rising edges, CLK
 * left low. Direct BSRR/BRR writes. */
void fn_080056d8(uint8_t b)
{
    for (uint8_t bit = 0; bit < 8; bit++) {
        GPIOB->BRR = PLS_PIN_CLK;
        if (b & 0x80)
            GPIOB->BSRR = PLS_PIN_DIN;
        else
            GPIOB->BRR = PLS_PIN_DIN;
        GPIOB->BSRR = PLS_PIN_CLK;
        b = (uint8_t)(b << 1);
    }
    GPIOB->BRR = PLS_PIN_CLK;
}

/* pls_send_marker -- pls_send_marker(cmd): 5A FF id sum with id = chip_id<<4 + cmd and
 * sum = id + 0x59. Records cmd in PLS_CFG.last_cmd and re-reads it from there. */
void pls_send_marker(uint8_t cmd)
{
    fn_080056d8(PLS_SYNC0);
    fn_080056d8(PLS_SYNC1);
    PLS_CFG.last_cmd = cmd;
    uint8_t id = (uint8_t)((PLS_CFG.chip_id << 4) + PLS_CFG.last_cmd);
    fn_080056d8(id);
    fn_080056d8((uint8_t)(id + PLS_MARK_SUM_ADD));
}

/* pls_send_chunk -- pls_send_chunk(frame): send the next 16 data bytes, with the CONFIG block +
 * DATA marker before the first chunk and sum8 + END marker + latch pulse after the last. */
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
        fn_080056d8(frame[i]);
        g_pls_tx_sum = frame[i] + g_pls_tx_sum;
        g_pls_tx_pos = g_pls_tx_pos + 1;
    }

    if (g_pls_tx_pos >= pls_frame_len()) {
        fn_080056d8(g_pls_tx_sum);
        pls_send_marker(PLS_CMD_END);
        /* latch: CLK low, short delay, one rising edge, back low */
        fn_08000a90(0);
        pls_latch_delay();
        fn_08000a90(1);
        fn_08000a90(0);
        g_pls_tx_pos = 0;
    }
}

/* pls_send_config -- the 4 packed config bytes and their sum8. */
void pls_send_config(void)
{
    fn_080056d8(g_pls_cfg_packed[0]);
    fn_080056d8(g_pls_cfg_packed[1]);
    fn_080056d8(g_pls_cfg_packed[2]);
    fn_080056d8(g_pls_cfg_packed[3]);
    fn_080056d8((uint8_t)(g_pls_cfg_packed[0] + g_pls_cfg_packed[1] +
                          g_pls_cfg_packed[2] + g_pls_cfg_packed[3]));
}

/* The packers add shifted fields (no masking), exactly like stock. */

/* pls_cfg_pack0 -- cfg0 = c0 (0x24). */
void pls_cfg_pack0(void)
{
    g_pls_cfg_packed[0] = PLS_CFG.c0;
}

/* pls_cfg_pack1 -- cfg1 = c1_b7<<7 + size_code<<2 + c1_b1<<1 + c1_b0 (0x21). */
void pls_cfg_pack1(void)
{
    volatile pls_cfg_t *c = &PLS_CFG;
    g_pls_cfg_packed[1] = (uint8_t)((c->c1_b7 << 7) + (c->size_code << 2) +
                                    (c->c1_b1 << 1) + c->c1_b0);
}

/* pls_cfg_pack2 -- cfg2 = c2_b7<<7 + c2_b6<<6 + c2_b4<<4 + c2_b3<<3 + c2_b2<<2 + c2_b0 (0x3D). */
void pls_cfg_pack2(void)
{
    volatile pls_cfg_t *c = &PLS_CFG;
    g_pls_cfg_packed[2] = (uint8_t)((c->c2_b7 << 7) + (c->c2_b6 << 6) + (c->c2_b4 << 4) +
                                    (c->c2_b3 << 3) + (c->c2_b2 << 2) + c->c2_b0);
}

/* pls_cfg_pack3 -- cfg3 = sum of c3_b[i] << (7-i) (0x01). */
void pls_cfg_pack3(void)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < 8; i++)
        v += (uint32_t)PLS_CFG.c3_b[i] << (7 - i);
    g_pls_cfg_packed[3] = (uint8_t)v;
}

/* fn_08001a10 -- display_refresh: main-loop hook (app_main), one pls_tick() per pass. */
void fn_08001a10(void)
{
    fn_08005698();
}
