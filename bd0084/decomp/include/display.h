/*
 * display.h -- the BD0084 board's LED outputs (src/display.c):
 *
 *   1. a 5-pin CHARLIEPLEXED panel (PA15 PB3 PB4 PB5 PB6, 19 LEDs: two 7-segment digits, a
 *      "1" for 100, an icon and a 2-LED mode-2 marker), scanned one pin per 1 ms TIM16 tick;
 *   2. two RGB LEDs on PA4/PA3/PA1 (active high) and PA10/PA9/PA8 (active low), dimmed by a
 *      100-step software PWM in the TIM1 10 kHz interrupt (100 Hz PWM);
 *   3. the PLS916H bit-bang driver inherited from BD0053/BD0085 (PB6 = CLK, PB7 = DIN). It is only
 *      run once at boot (pls_init + pls_fill(0) = one 16-byte chunk, never a full frame) and PB6 is
 *      a charlieplex line on this board: vestigial code, no PLS916H is driven.
 *
 * See tools/notes_display.md.
 */
#pragma once
#include <stdint.h>

/* ==== PLS916H driver (vestigial) ========================================================== */
#define PLS_SYNC0           0x5Au      /* every marker starts 5A FF                           */
#define PLS_SYNC1           0xFFu
#define PLS_MARK_SUM_ADD    0x59u      /* marker checksum = 5A + FF + id = id + 0x59          */
#define PLS_CHUNK           16u        /* data bytes per pls_send_chunk() call                */
#define PLS_PIN_CLK         (1u << 6)  /* PB6 */
#define PLS_PIN_DIN         (1u << 7)  /* PB7 */

enum pls_cmd {
    PLS_CMD_CONFIG = 1,
    PLS_CMD_DATA   = 2,
    PLS_CMD_END    = 4,
};

/* Unpacked driver configuration, 21 bytes at 0x20000A74 (BD0085: 0x20000A50; same layout). */
typedef struct {
    uint8_t chip_id;       /* +0x00 = 0                                                       */
    uint8_t last_cmd;      /* +0x01 = 1                                                       */
    uint8_t size_code;     /* +0x02 = 8   frame = (size_code+1)*16 = 144 bytes                 */
    uint8_t c1_b0;         /* +0x03 = 1                                                       */
    uint8_t c1_b1;         /* +0x04 = 0                                                       */
    uint8_t c1_b7;         /* +0x05 = 0                                                       */
    uint8_t c2_b4;         /* +0x06 = 3                                                       */
    uint8_t c2_b3;         /* +0x07 = 1                                                       */
    uint8_t c2_b2;         /* +0x08 = 1                                                       */
    uint8_t c2_b0;         /* +0x09 = 1                                                       */
    uint8_t c2_b6;         /* +0x0A = 0                                                       */
    uint8_t c2_b7;         /* +0x0B = 0                                                       */
    uint8_t c0;            /* +0x0C = 0x24                                                    */
    uint8_t c3_b[8];       /* +0x0D..0x14 = 0,0,0,0,0,0,0,1                                   */
} pls_cfg_t;

#define PLS_CFG             (*(volatile pls_cfg_t *)0x20000A74)
#define g_pls_frame         ((volatile uint8_t *)0x20000A89)    /* [144] 0x20000A89..0x20000B18 */
#define g_pls_tx_pos        FW_U8(0x2000021E)
#define g_pls_tx_sum        FW_U8(0x2000021F)
#define g_pls_cfg_packed    ((volatile uint8_t *)0x2000074C)    /* [4] = 24 21 3D 01            */

void    fn_08000cd0(uint32_t level);           /* pls_clk_write: PB6 = level != 0 (HAL)       */
void    fn_08000cf4(uint32_t level);           /* pls_din_write: PB7 = level != 0 (HAL)       */
void    pls_latch_delay(void);
void    pls_cfg_defaults(void);
void    pls_fill(uint8_t value);
void    pls_init(void);
void    fn_08005a24(uint8_t b);                /* pls_send_byte: 8 bits MSB first             */
void    pls_send_marker(uint8_t cmd);
void    pls_send_chunk(const volatile uint8_t *frame);
void    pls_send_config(void);
void    pls_cfg_pack0(void);
void    pls_cfg_pack1(void);
void    pls_cfg_pack2(void);
void    pls_cfg_pack3(void);

/* ==== charlieplexed panel ================================================================== */
/* Pin k (1..5) of the matrix: ROM table L_080080d0 = {GPIO port, pin mask, pad} x 5:
 *   1 = PA15, 2 = PB3, 3 = PB4, 4 = PB5, 5 = PB6. */
typedef struct {
    GPIO_TypeDef *port;
    uint16_t      pin;
    uint16_t      pad;
} cp_pin_t;
extern const cp_pin_t L_080080d0[];
#define CP_PINS             L_080080d0
#define CP_NPINS            5

/* Panel state, 0x20000BEC (one byte per element, 1 bit per LED). */
typedef struct {
    uint8_t  screen;       /* +0 screen id for fn_08006244 (0 off, 1 "01"/"04" code, 2 battery %,
                                 3 battery % + blinking icon, 4 shutdown sweep); see fn_08006610 */
    uint8_t  hund_a;       /* +1 bit0: "1" of 100, first segment  (pin5 high, PA15 low)       */
    uint8_t  hund_b;       /* +2 bit0: "1" of 100, second segment (pin5 high, PB3 low)        */
    uint8_t  ones;         /* +3 7-segment ones digit, bit0..6 = a..g (font L_08008048+1)     */
    uint8_t  tens;         /* +4 7-segment tens digit                                         */
    uint8_t  icon;         /* +5 bit0: icon (pin5 high, PB4 low)                              */
    uint8_t  mode2;        /* +6 != 0: two LEDs (pin4->PB6 and pin5->PB5), lit in g_mode 2    */
    uint8_t  pad7;
    uint16_t ms;           /* +8 screen timer (ms), fn_08006244                                */
} cp_panel_t;
#define CP                  (*(volatile cp_panel_t *)0x20000BEC)
#define g_cp_phase          FW_U8(0x20000778)   /* scan phase 1..5 = the pin driven high        */
#define g_cp_mask_a         FW_U16(0x20000774)  /* GPIOA pins of the matrix (PA15)              */
#define g_cp_mask_b         FW_U16(0x20000776)  /* GPIOB pins of the matrix (PB3..PB6)          */

enum cp_screen {
    CP_SCR_OFF      = 0,
    CP_SCR_CODE     = 1,   /* "01", off, "04", off, over 2 s, then off                        */
    CP_SCR_BATT     = 2,   /* battery % + icon + mode-2 marker                                 */
    CP_SCR_CHARGE   = 3,   /* battery %, icon blinking 1 s on / 1 s off                        */
    CP_SCR_SHUTDOWN = 4,   /* 1.6 s segment-by-segment switch-off                              */
    CP_SCR_LOCK     = 5,   /* screens >= 5 are never replaced by fn_08006610                   */
};

void    fn_0800651c(void);                     /* cp_all_inputs: matrix pins -> input, ODR low */
void    fn_08005e5c(uint32_t pin, uint32_t level); /* cp_drive: pin 1..5 -> output, level bit0 */
void    fn_08006634(void);                     /* cp_scan: next phase of the matrix (1 ms)    */
void    fn_08006574(void);                     /* cp_init: build the port masks from the table */
void    fn_080067fc(void);                     /* cp_pins_sleep: matrix pins -> input pull-down */
void    fn_08006610(uint32_t screen, uint32_t reset_ms); /* cp_set_screen                      */
void    fn_08006174(void);                     /* cp_clear: all panel LEDs off                 */
void    fn_08006220(uint32_t on);              /* cp_all: every panel byte 0xFF or 0           */
void    fn_080065e4(int on);                   /* cp_mode2_marker                              */
void    fn_08006190(int value, int level);     /* cp_show_pct: value 0..100 on the digits      */
void    fn_08006244(void);                     /* cp_screen_tick (main loop, 1 ms)             */

/* ==== RGB LEDs, TIM1 software PWM ========================================================== */
#define g_pwm_cnt_a         FW_U8(0x2000077A)   /* PWM counter 0..99, LED A                    */
#define g_pwm_en_a          FW_U16(0x2000077C)  /* channel enable bits, rewritten as 7 each IRQ */
#define g_pwm_cnt_b         FW_U8(0x2000077E)   /* PWM counter 0..99, LED B                    */
#define g_pwm_en_b          FW_U16(0x20000780)
#define g_rgb_a             ((volatile uint8_t *)0x20000782)   /* [3] duty % for PA4, PA3, PA1  */
#define g_rgb_b             ((volatile uint8_t *)0x20000785)   /* [3] duty % for PA10, PA9, PA8 */
#define PWM_STEPS           100
#define RGB_A_PIN0          (1u << 4)   /* PA4, active high */
#define RGB_A_PIN1          (1u << 3)   /* PA3 */
#define RGB_A_PIN2          (1u << 1)   /* PA1 */
#define RGB_B_PIN0          (1u << 10)  /* PA10, active low */
#define RGB_B_PIN1          (1u << 9)   /* PA9 */
#define RGB_B_PIN2          (1u << 8)   /* PA8 */

void    TIM1_BRK_UP_TRG_COM_IRQHandler(void);
void    fn_08006988(void);                     /* tim1_init: 48 MHz / 48 / 100 = 10 kHz IRQ    */
void    fn_080054f4(uint8_t c0, uint8_t c1, uint8_t c2);    /* rgb_a_set (duty %)             */
void    fn_08006120(uint8_t c0, uint8_t c1, uint8_t c2);    /* rgb_b_set: IGNORES its args, 0 */
void    fn_080011fe(void);                     /* rgb_a_off                                    */

/* ==== TIM16 1 ms period-elapsed callback ================================================== */
#define g_flags             FW_U32(0x200000CC)  /* bit0 1 ms, bit5 1 ms (display), bit6 20 ms  */
#define g_div20             FW_U8(0x20000146)   /* 20 ms divider                                */
#define g_idle_ms           FW_U32(0x200000F8)  /* ms since last activity                       */
#define g_pa5_ms            FW_U32(0x2000010C)  /* ms PA5 has been high (saturates at 65000)    */
#define g_state_e8          FW_U8(0x200000E8)   /* bit2: count g_ms_110                         */
#define g_ms_110            FW_U16(0x20000110)
#define TIM16_BASE_ADDR     0x40014400u

void    fn_08004ccc(void *htim);               /* HAL_TIM_PeriodElapsedCallback                */

/* ==== external (asm, other modules) ======================================================= */
HAL_StatusTypeDef fn_080047f0(void *htim);     /* HAL_TIM_Base_Init                            */
void    bcd_split(uint32_t n);                 /* src/ui.c                                     */
#define g_bcd               ((volatile uint8_t *)0x2000018A)   /* [5] 10^4 .. 10^0             */
#define g_batt_pct          FW_U16(0x2000011E)  /* battery %, 0..100                            */
#define g_mode              FW_U8(0x200000F6)   /* 0 off/locked, 1, 2: power mode / theme       */
extern const uint8_t L_08008048[];             /* +1: [10] 7-segment font                      */
#define SEG_FONT            (L_08008048 + 1)
