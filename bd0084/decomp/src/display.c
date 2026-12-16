/* REPLACES: fn_08000cd0 fn_08000cf4 pls_latch_delay pls_cfg_defaults pls_fill pls_init fn_08005a24 pls_send_marker pls_send_chunk pls_send_config pls_cfg_pack3 pls_cfg_pack0 pls_cfg_pack2 pls_cfg_pack1 fn_0800651c fn_08005e5c fn_08006634 fn_08006610 fn_08006174 TIM1_BRK_UP_TRG_COM_IRQHandler fn_08006988 fn_080054f4 fn_08006120 fn_080011fe fn_08004ccc */

/*
 * display.c -- LED outputs of the BD0084 board.
 *
 * This board has NO working PLS916H. Its display is
 *
 *   - a charlieplexed 5-pin matrix (PA15, PB3, PB4, PB5, PB6; 19 of the 20 possible LEDs):
 *     two 7-segment digits, two segments for the "1" of 100, an icon and a 2-LED mode-2 marker.
 *     The TIM16 1 ms callback (fn_08004ccc) calls cp_scan (fn_08006634), which releases every
 *     matrix pin, pulls the cathodes of the current phase low and drives the phase pin high:
 *     5 phases -> 200 Hz refresh, 1/5 duty;
 *   - two RGB LEDs, A on PA4/PA3/PA1 (active high) and B on PA10/PA9/PA8 (active low), dimmed by a
 *     100-step software PWM in the TIM1 update interrupt (10 kHz -> 100 Hz PWM). Duty in percent
 *     (0..100) in g_rgb_a[3] / g_rgb_b[3]. rgb_b_set() always writes 0, so LED B never lights.
 *
 * The PLS916H bit-bang driver of BD0053/BD0085 (PB6 = CLK, PB7 = DIN) is still in the image, at
 * new addresses, but app_main only calls pls_init() + pls_fill(0) once at boot: one CONFIG block,
 * DATA marker and 16 data bytes go out on PB6/PB7, the frame is never completed, and PB6 then
 * becomes a charlieplex line. The driver code is the BD0085 C with this image's addresses.
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "display.h"

#define LATCH_DELAY_LOOPS   4u

/* ======================================================================================== */
/* PLS916H driver (vestigial)                                                                */
/* ======================================================================================== */

/* fn_08000cd0 -- pls_clk_write(level): PB6 = level != 0, through HAL_GPIO_WritePin. */
void fn_08000cd0(uint32_t level)
{
    if (level == 0)
        HAL_GPIO_WritePin(GPIOB, PLS_PIN_CLK, GPIO_PIN_RESET);
    else
        HAL_GPIO_WritePin(GPIOB, PLS_PIN_CLK, GPIO_PIN_SET);
}

/* fn_08000cf4 -- pls_din_write(level): PB7 = level != 0. Only used by pls_init(). */
void fn_08000cf4(uint32_t level)
{
    if (level == 0)
        HAL_GPIO_WritePin(GPIOB, PLS_PIN_DIN, GPIO_PIN_RESET);
    else
        HAL_GPIO_WritePin(GPIOB, PLS_PIN_DIN, GPIO_PIN_SET);
}

/* pls_latch_delay -- 4 nops: the CLK-low time of the latch pulse. */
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
    c->size_code = 8;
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

static inline int pls_frame_len(void)
{
    return (PLS_CFG.size_code + 1) * PLS_CHUNK;
}

/* pls_fill -- pls_fill(value): every frame byte = value, then send ONE 16-byte chunk (plus an
 * END marker if c1_b0 == 0). Called once by app_main with 0. */
void pls_fill(uint8_t value)
{
    int n = pls_frame_len();
    for (uint16_t i = 0; i < n; i++)
        g_pls_frame[i] = value;
    pls_send_chunk(g_pls_frame);
    if (PLS_CFG.c1_b0 == 0)
        pls_send_marker(PLS_CMD_END);
}

/* pls_init -- restart the frame, DIN and CLK high, load and pack the default config. */
void pls_init(void)
{
    g_pls_tx_pos = 0;
    fn_08000cf4(1);
    fn_08000cd0(1);
    pls_cfg_defaults();
    pls_cfg_pack0();
    pls_cfg_pack1();
    pls_cfg_pack2();
    pls_cfg_pack3();
}

/* fn_08005a24 -- pls_send_byte(b): 8 bits MSB first on PB7, clocked on PB6 rising edges, CLK
 * left low. Direct BSRR/BRR writes. */
void fn_08005a24(uint8_t b)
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

/* pls_send_marker -- 5A FF id sum, id = chip_id<<4 + cmd, sum = id + 0x59. */
void pls_send_marker(uint8_t cmd)
{
    fn_08005a24(PLS_SYNC0);
    fn_08005a24(PLS_SYNC1);
    PLS_CFG.last_cmd = cmd;
    uint8_t id = (uint8_t)((PLS_CFG.chip_id << 4) + PLS_CFG.last_cmd);
    fn_08005a24(id);
    fn_08005a24((uint8_t)(id + PLS_MARK_SUM_ADD));
}

/* pls_send_chunk -- next 16 data bytes; CONFIG + DATA marker before the first chunk, sum8 + END
 * marker + latch pulse after the last. */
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
        fn_08005a24(frame[i]);
        g_pls_tx_sum = frame[i] + g_pls_tx_sum;
        g_pls_tx_pos = g_pls_tx_pos + 1;
    }

    if (g_pls_tx_pos >= pls_frame_len()) {
        fn_08005a24(g_pls_tx_sum);
        pls_send_marker(PLS_CMD_END);
        fn_08000cd0(0);
        pls_latch_delay();
        fn_08000cd0(1);
        fn_08000cd0(0);
        g_pls_tx_pos = 0;
    }
}

/* pls_send_config -- the 4 packed config bytes and their sum8. */
void pls_send_config(void)
{
    fn_08005a24(g_pls_cfg_packed[0]);
    fn_08005a24(g_pls_cfg_packed[1]);
    fn_08005a24(g_pls_cfg_packed[2]);
    fn_08005a24(g_pls_cfg_packed[3]);
    fn_08005a24((uint8_t)(g_pls_cfg_packed[0] + g_pls_cfg_packed[1] +
                          g_pls_cfg_packed[2] + g_pls_cfg_packed[3]));
}

/* pls_cfg_pack0 -- cfg0 = c0. */
void pls_cfg_pack0(void)
{
    g_pls_cfg_packed[0] = PLS_CFG.c0;
}

/* pls_cfg_pack1 -- cfg1 = c1_b7<<7 + size_code<<2 + c1_b1<<1 + c1_b0 (fields added, no masks). */
void pls_cfg_pack1(void)
{
    volatile pls_cfg_t *c = &PLS_CFG;
    g_pls_cfg_packed[1] = (uint8_t)((c->c1_b7 << 7) + (c->size_code << 2) +
                                    (c->c1_b1 << 1) + c->c1_b0);
}

/* pls_cfg_pack2 -- cfg2 = c2_b7<<7 + c2_b6<<6 + c2_b4<<4 + c2_b3<<3 + c2_b2<<2 + c2_b0. */
void pls_cfg_pack2(void)
{
    volatile pls_cfg_t *c = &PLS_CFG;
    g_pls_cfg_packed[2] = (uint8_t)((c->c2_b7 << 7) + (c->c2_b6 << 6) + (c->c2_b4 << 4) +
                                    (c->c2_b3 << 3) + (c->c2_b2 << 2) + c->c2_b0);
}

/* pls_cfg_pack3 -- cfg3 = sum of c3_b[i] << (7-i). */
void pls_cfg_pack3(void)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < 8; i++)
        v += (uint32_t)PLS_CFG.c3_b[i] << (7 - i);
    g_pls_cfg_packed[3] = (uint8_t)v;
}

/* ======================================================================================== */
/* Charlieplexed panel                                                                       */
/* ======================================================================================== */

/* fn_0800651c -- cp_all_inputs: every matrix pin to input (no pull) and its ODR bit low, so no
 * LED conducts. Start of every scan step. */
void fn_0800651c(void)
{
    GPIO_InitTypeDef s;
    __aeabi_memclr(&s, sizeof s);
    s.Mode = GPIO_MODE_INPUT;
    s.Pin = g_cp_mask_a;
    HAL_GPIO_Init(GPIOA, &s);
    s.Pin = g_cp_mask_b;
    HAL_GPIO_Init(GPIOB, &s);
    HAL_GPIO_WritePin(GPIOA, g_cp_mask_a, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOB, g_cp_mask_b, GPIO_PIN_RESET);
}

/* fn_08005e5c -- cp_drive(pin, level): matrix pin 1..5 -> BSRR (level bit0 = 1) or BRR, then
 * MODER field = 01 (output). pin*pin turns the 1-hot pin mask into its MODER bit 2n. */
void fn_08005e5c(uint32_t pin, uint32_t level)
{
    uint8_t i = (uint8_t)(pin - 1);
    const cp_pin_t *e = &CP_PINS[i];
    if (level & 1)
        e->port->BSRR = e->pin;
    else
        e->port->BRR = e->pin;
    uint32_t sq = (uint32_t)e->pin * e->pin;
    uint32_t m = e->port->MODER;
    m &= ~(sq * 3);
    m |= sq;
    e->port->MODER = m;
}

/* fn_08006634 -- cp_scan (1 ms): release the matrix, advance the phase 1..5, pull the cathodes
 * of the lit LEDs of this phase low, then drive the phase pin high.
 *
 *   phase (high)  cathodes (low)
 *   1 PA15        tens bit0 -> PB3, bit1 -> PB4, bit2 -> PB5, bit3 -> PB6
 *   2 PB3         tens bit4 -> PA15, bit5 -> PB4, bit6 -> PB5
 *   3 PB4         ones bit0 -> PA15, bit1 -> PB3, bit2 -> PB5, bit3 -> PB6
 *   4 PB5         ones bit4 -> PA15, bit5 -> PB3, bit6 -> PB4, mode2 -> PB6
 *   5 PB6         hund_a -> PA15, hund_b -> PB3, icon -> PB4, mode2 -> PB5
 */
void fn_08006634(void)
{
    fn_0800651c();
    if (g_cp_phase >= CP_NPINS)
        g_cp_phase = 1;
    else
        g_cp_phase = g_cp_phase + 1;

    switch (g_cp_phase) {
    case 1:
        if (CP.tens & 0x01) fn_08005e5c(2, 0);
        if (CP.tens & 0x02) fn_08005e5c(3, 0);
        if (CP.tens & 0x04) fn_08005e5c(4, 0);
        if (CP.tens & 0x08) fn_08005e5c(5, 0);
        break;
    case 2:
        if (CP.tens & 0x10) fn_08005e5c(1, 0);
        if (CP.tens & 0x20) fn_08005e5c(3, 0);
        if (CP.tens & 0x40) fn_08005e5c(4, 0);
        break;
    case 3:
        if (CP.ones & 0x01) fn_08005e5c(1, 0);
        if (CP.ones & 0x02) fn_08005e5c(2, 0);
        if (CP.ones & 0x04) fn_08005e5c(4, 0);
        if (CP.ones & 0x08) fn_08005e5c(5, 0);
        break;
    case 4:
        if (CP.ones & 0x10) fn_08005e5c(1, 0);
        if (CP.ones & 0x20) fn_08005e5c(2, 0);
        if (CP.ones & 0x40) fn_08005e5c(3, 0);
        if (CP.mode2 != 0)  fn_08005e5c(5, 0);
        break;
    case 5:
        if (CP.hund_a & 1)  fn_08005e5c(1, 0);
        if (CP.hund_b & 1)  fn_08005e5c(2, 0);
        if (CP.icon & 1)    fn_08005e5c(3, 0);
        if (CP.mode2 != 0)  fn_08005e5c(4, 0);
        break;
    default:
        break;
    }
    fn_08005e5c(g_cp_phase, 0xFF);
}

/* fn_08006574: ported in system.c (owner); called from here as an external. */

/* fn_080067fc: ported in system.c (owner); called from here as an external. */

/* fn_08006610 -- cp_set_screen(screen, reset_ms): select the panel screen unless the current
 * one is >= 5 (stays); reset_ms != 0 also restarts the screen timer. */
void fn_08006610(uint32_t screen, uint32_t reset_ms)
{
    if (reset_ms != 0)
        CP.ms = 0;
    if (CP.screen < CP_SCR_LOCK)
        CP.screen = (uint8_t)screen;
    else
        CP.screen = CP.screen;
}

/* fn_08006174 -- cp_clear: every panel LED off (screen id and timer kept). */
void fn_08006174(void)
{
    CP.hund_a = 0;
    CP.hund_b = 0;
    CP.tens = 0;
    CP.ones = 0;
    CP.icon = 0;
    CP.mode2 = 0;
}

/* fn_08006220: ported in modes.c (owner); called from here as an external. */

/* fn_080065e4: ported in modes.c (owner); called from here as an external. */

/* fn_08006190: ported in modes.c (owner); called from here as an external. */

/* Stock ARMCC signed divide (pure): remainder in r1. */
uint64_t __rt_idivmod(int32_t n, int32_t d);
static inline int32_t smod(int32_t n, int32_t d)
{
    return (int32_t)(__rt_idivmod(n, d) >> 32);
}

/* fn_08006244: ported in modes.c (owner); called from here as an external. */

/* ======================================================================================== */
/* RGB LEDs: TIM1 10 kHz software PWM                                                       */
/* ======================================================================================== */

/* TIM1_BRK_UP_TRG_COM_IRQHandler -- 10 kHz: HAL bookkeeping (clears UIF; the period-elapsed
 * callback ignores TIM1), then one step of two 100-step PWM counters:
 *   LED A: PA4/PA3/PA1 high while cnt < duty (active high), low otherwise;
 *   LED B: PA10/PA9/PA8 low while cnt < duty (active low), high otherwise.
 * The enable masks are forced to 7 on every interrupt, so every channel is enabled. */
void TIM1_BRK_UP_TRG_COM_IRQHandler(void)
{
    HAL_TIM_IRQHandler(htim1);

    g_pwm_en_a = 7;
    g_pwm_cnt_a = g_pwm_cnt_a + 1;
    if (g_pwm_cnt_a >= PWM_STEPS)
        g_pwm_cnt_a = 0;
    if (g_pwm_cnt_a < g_rgb_a[0]) {
        if (g_pwm_en_a & 1)
            HAL_GPIO_WritePin(GPIOA, RGB_A_PIN0, GPIO_PIN_SET);
    } else {
        HAL_GPIO_WritePin(GPIOA, RGB_A_PIN0, GPIO_PIN_RESET);
    }
    if (g_pwm_cnt_a < g_rgb_a[1]) {
        if (g_pwm_en_a & 2)
            HAL_GPIO_WritePin(GPIOA, RGB_A_PIN1, GPIO_PIN_SET);
    } else {
        HAL_GPIO_WritePin(GPIOA, RGB_A_PIN1, GPIO_PIN_RESET);
    }
    if (g_pwm_cnt_a < g_rgb_a[2]) {
        if (g_pwm_en_a & 4)
            HAL_GPIO_WritePin(GPIOA, RGB_A_PIN2, GPIO_PIN_SET);
    } else {
        HAL_GPIO_WritePin(GPIOA, RGB_A_PIN2, GPIO_PIN_RESET);
    }

    g_pwm_en_b = 7;
    g_pwm_cnt_b = g_pwm_cnt_b + 1;
    if (g_pwm_cnt_b >= PWM_STEPS)
        g_pwm_cnt_b = 0;
    if (g_pwm_cnt_b < g_rgb_b[0]) {
        if (g_pwm_en_b & 1)
            HAL_GPIO_WritePin(GPIOA, RGB_B_PIN0, GPIO_PIN_RESET);
    } else {
        HAL_GPIO_WritePin(GPIOA, RGB_B_PIN0, GPIO_PIN_SET);
    }
    if (g_pwm_cnt_b < g_rgb_b[1]) {
        if (g_pwm_en_b & 2)
            HAL_GPIO_WritePin(GPIOA, RGB_B_PIN1, GPIO_PIN_RESET);
    } else {
        HAL_GPIO_WritePin(GPIOA, RGB_B_PIN1, GPIO_PIN_SET);
    }
    if (g_pwm_cnt_b < g_rgb_b[2]) {
        if (g_pwm_en_b & 4)
            HAL_GPIO_WritePin(GPIOA, RGB_B_PIN2, GPIO_PIN_RESET);
    } else {
        HAL_GPIO_WritePin(GPIOA, RGB_B_PIN2, GPIO_PIN_SET);
    }
}

/* TIM1 handle Init fields (Puya HAL TIM_HandleTypeDef: Instance, then TIM_Base_InitTypeDef). */
typedef struct {
    TIM_TypeDef *Instance;
    uint32_t Prescaler;
    uint32_t CounterMode;
    uint32_t Period;
    uint32_t ClockDivision;
    uint32_t RepetitionCounter;
    uint32_t AutoReloadPreload;
} tim_handle_head_t;

/* fn_08006988 -- tim1_init: TIM1 clock on, PSC 47 / ARR 99 (48 MHz -> 1 MHz -> 10 kHz update),
 * up-counting, start with the update interrupt, IRQ 13 at priority 1. */
void fn_08006988(void)
{
    volatile tim_handle_head_t *h = (volatile tim_handle_head_t *)htim1;
    RCC->APBENR2 |= RCC_APBENR2_TIM1EN;
    volatile uint32_t tmp = RCC->APBENR2 & RCC_APBENR2_TIM1EN;     /* __HAL_RCC_TIM1_CLK_ENABLE */
    (void)tmp;
    h->Instance = TIM1;
    h->Period = 99;
    h->Prescaler = 47;
    h->ClockDivision = 0;
    h->CounterMode = 0;
    h->RepetitionCounter = 0;
    h->AutoReloadPreload = 0;
    if (fn_080047f0(htim1) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_Base_Start_IT(htim1) != HAL_OK)
        Error_Handler();
    HAL_NVIC_SetPriority(TIM1_BRK_UP_TRG_COM_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(TIM1_BRK_UP_TRG_COM_IRQn);
}

/* fn_080054f4 -- rgb_a_set(c0, c1, c2): LED A duties in % (PA4, PA3, PA1). */
void fn_080054f4(uint8_t c0, uint8_t c1, uint8_t c2)
{
    g_rgb_a[0] = c0;
    g_rgb_a[1] = c1;
    g_rgb_a[2] = c2;
}

/* fn_08006120 -- rgb_b_set(c0, c1, c2): LED B duties -- stock stores 0 into all three and
 * ignores the arguments, so LED B (PA10/PA9/PA8) is never lit. */
void fn_08006120(uint8_t c0, uint8_t c1, uint8_t c2)
{
    g_rgb_b[0] = 0;
    g_rgb_b[1] = 0;
    g_rgb_b[2] = 0;
}

/* fn_080011fe -- rgb_a_off. */
void fn_080011fe(void)
{
    fn_080054f4(0, 0, 0);
}

/* ======================================================================================== */
/* TIM16 1 ms tick                                                                           */
/* ======================================================================================== */

/* fn_08004ccc -- HAL_TIM_PeriodElapsedCallback(htim): for TIM16 only (every 1 ms):
 *   g_flags bit5 and bit0 set (1 ms events), bit6 every 20 ms;
 *   g_idle_ms++; PA5 high counts g_pa5_ms (to 65000) and keeps g_idle_ms at 0, PA5 low clears it;
 *   g_ms_110++ while g_state_e8 bit2;
 *   one charlieplex scan step. */
void fn_08004ccc(void *htim)
{
    if (*(TIM_TypeDef *volatile *)htim != (TIM_TypeDef *)TIM16_BASE_ADDR)
        return;
    g_flags = (g_flags & ~0x20u) + 0x20u;
    g_flags = ((g_flags >> 1) << 1) + 1u;
    g_div20 = g_div20 + 1;
    g_idle_ms = g_idle_ms + 1;
    if (g_div20 >= 20) {
        g_flags = (g_flags & ~0x40u) + 0x40u;
        g_div20 = 0;
    }
    if (HAL_GPIO_ReadPin(GPIOA, 1u << 5) == 0) {
        g_pa5_ms = 0;
    } else if (g_pa5_ms < 65000u) {
        g_pa5_ms = g_pa5_ms + 1;
        g_idle_ms = 0;
    }
    if (g_state_e8 & 0x04)
        g_ms_110 = g_ms_110 + 1;
    fn_08006634();
}
