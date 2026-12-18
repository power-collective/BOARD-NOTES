/* REPLACES: fnm1_0800417c fnm1_08004628 fnm1_08004684 fnm1_0800470c fnm1_0800472c fnm1_08004a30 SVC_Handler swd_pins_init fnm1_08004bac fnm1_08004bb8 fnm1_08004bc0 fnm1_08004e84 fnm1_0800506c SysTick_Handler fnm1_08005228 fnm1_08005374 fnm1_080053b0 wdt_check_loop_stall fnm1_08005930 fnm1_08005954 meas_sample4 fnm1_08005ab0 fnm1_08005b84 fnm1_08005bb0 fnm1_080061a8 fnm1_0800620c fnm1_08006354 wait_ms delay_loop wait_ms_tick fnm1_08006904 ui_ms_counter_tick fnm1_08006c48 fnm1_08006ca0 fnm1_08006e14 wdt_check_tick_stall fnm1_08006eb4 fnm1_0800715c fnm1_0800756c fnm1_08007594 fnm1_080075bc fnm1_080075c8 flag7f_bit7_set fnm1_080075f0 fnm1_08007618 fnm1_080078e4 fnm1_08007ae8 */
/*
 * mainloop.c -- XD0011 (N32G031) module sys_b: main loop, STOP-mode sleep and wake re-init, the
 * two software watchdogs, delays and tick helpers, button debounce (PA7), charger / battery
 * polls (PB1 CHRG, battery volts -> level / percent), usage record load / write-back
 * (SPI NOR 0x3FF000), the bit-banged LCD ID read (PB3/PB5/PA15/PB7) and the chunked SPI-NOR
 * DMA read.  See tools/notes_sys_b.md; names = tools/proposed_sys_b.txt (aliases in sys_b.h).
 *
 * Time units (TIM6 at 24 MHz, ARR 0x2F44): "ISR" = one TIM6 update = 504 us; "tick" = every 2nd
 * ISR = 1.008 ms; "slow tick" = every 10th tick = 10.08 ms; "btn tick" = every 4th ISR = 2.017 ms.
 */
#include "n32g031.h"
#include "sys_b.h"
#include "stale.h"

/* ARMCC reloads every RAM / register address from the literal pool at each access and so needs
 * few callee-saved registers; its frames decide where the stale stack words read by callees
 * (GPIO init structs, DMA buffers) lie. Make every fixed address opaque to gcc so it does the same
 * and the frames come out at the stock sizes (checked against fw_m1.S, see notes). */
#define sb_addr(a) ({ uintptr_t x_; __asm__ volatile ("ldr %0, =%c1" : "=l"(x_) : "i"(a)); x_; })
#undef FW_U8
#undef FW_U16
#undef FW_U32
#undef FW_F32
#define FW_U8(a)   (*(volatile uint8_t  *)sb_addr(a))
#define FW_U16(a)  (*(volatile uint16_t *)sb_addr(a))
#define FW_U32(a)  (*(volatile uint32_t *)sb_addr(a))
#define FW_F32(a)  (*(volatile float    *)sb_addr(a))
/* keep the stock frame size where it is larger than gcc needs */
#define SB_FRAME_R4_R6()  __asm__ volatile ("" ::: "r4", "r5", "r6")
/* opaque constants: stop gcc from parking them in callee-saved registers (frame size) */
#define K(x)   ({ uint32_t k_; __asm__ volatile ("movs %0, %1" : "=l"(k_) : "I"(x) : "cc"); k_; })
#define KL(x)  ({ uint32_t k_; __asm__ volatile ("ldr %0, =%c1" : "=l"(k_) : "i"(x)); k_; })

#define GPIOA_PID  FW_U32(0x40010810)
#define GPIOB_PID  FW_U32(0x40010C10)

/* Double compares through the stock MicroLIB flag-setting helpers, exactly as the original
 * (gcc's own __aeabi_dcmp* would pull libgcc's _arm_cmpdf2.o, which redefines them).
 * SB_DCMP(name, helper, cc): name(a, b) = "condition cc holds after helper(a, b)". */
#define SB_DCMP(name, helper, cc)                                                              \
    static inline __attribute__((always_inline)) int name(double a, double b)                  \
    {                                                                                          \
        register double ra __asm__("r0") = a;                                                  \
        register double rb __asm__("r2") = b;                                                  \
        int res;                                                                               \
        __asm__ volatile("bl " helper "\n\tb" cc " 1f\n\tmovs %0, #0\n\tb 2f\n1:\n\tmovs %0, #1\n2:" \
                         : "=&l"(res), "+r"(ra), "+r"(rb) : : "r12", "lr", "cc");             \
        return res;                                                                            \
    }
SB_DCMP(d_le_hi,  "__aeabi_cdcmple",  "hi")   /* a > b  (or unordered)             */
SB_DCMP(d_rle_hi, "__aeabi_cdrcmple", "hi")   /* b > a  (or unordered)             */
SB_DCMP(d_rle_hs, "__aeabi_cdrcmple", "hs")   /* b >= a (or unordered)             */

/* MicroLIB double helpers called by name (no libgcc pull-in) */
extern double fnm1_0800043a(double a, double b);        /* __aeabi_dsub: a - b             */
extern double __aeabi_ddiv(double a, double b);
extern unsigned __aeabi_d2uiz(double a);
extern uint64_t __aeabi_uidivmod(uint32_t n, uint32_t d);  /* r0 = n / d, r1 = n % d       */
extern void fnm1_08003c4c(void);                        /* NVIC_SystemReset (inlined copy) */

#define NOP()  __asm volatile ("nop")

/* ======================================================================================= */
/* exception handlers                                                                      */
/* ======================================================================================= */
void SVC_Handler(void) { }
void SysTick_Handler(void) { }

/* ======================================================================================= */
/* tiny flag / counter helpers (called from the TIM6 ISR)                                  */
/* ======================================================================================= */

/* tick_req_set: 0x20000008 = v (ISR: 1 every tick; tick_req_poll consumes it) */
void fnm1_08004bac(uint32_t v) { g_tick_req = (uint16_t)v; }

/* batt_req_set / pct_req_set: request flags set by the ISR (every 4th ISR / every tick) */
void fnm1_080075bc(uint32_t v) { g_batt_req = (uint8_t)v; }
void fnm1_080075c8(uint32_t v) { g_pct_req = (uint8_t)v; }

/* flag7f_bit7_set: flags19 bit7 = on (tick: 1 -> ui_dispatch runs the screen handler) */
void flag7f_bit7_set(uint32_t on) { g_flags19 = (g_flags19 & ~0x80) | ((on << 7) & 0x80); }
/* flag1c_bit3_set / flag1c_bit4_set: flags1c bit3 / bit4 = on (every 4th ISR, with 1) */
void fnm1_080078e4(uint32_t on) { g_flags1c = (g_flags1c & ~0x08) | ((on << 3) & 0x08); }
void fnm1_0800620c(uint32_t on) { g_flags1c = (g_flags1c & ~0x10) | ((on << 4) & 0x10); }

/* anim_tick_count: 0x2000000E++ every tick (free running) */
void fnm1_08007ae8(void) { g_anim_ticks = g_anim_ticks + 1; }

/* ui_ms_counter_tick: 0x2000006A saturating tick counter (stops at 0xFFFA) */
void ui_ms_counter_tick(void)
{
    if (g_lcd_power_ms < 0xFFFA)
        g_lcd_power_ms = g_lcd_power_ms + 1;
}

/* wait_ms_tick: wait_ms countdown, every tick */
void wait_ms_tick(void)
{
    if (g_delay_ms != 0)
        g_delay_ms = g_delay_ms - 1;
}

/* wait_ms: busy-wait n ticks (1.008 ms each; hangs if the tick ISR is off) */
void wait_ms(uint32_t ms)
{
    g_delay_ms = ms;
    NOP();
    while (g_delay_ms != 0)
        ;
}

/* delay_loop: CPU busy loop, (n+1) x (19 nops + loop overhead), n taken mod 2^16 after the
 * first pass -- ~0.5 us per count at 48 MHz */
void delay_loop(uint32_t n)
{
    uint32_t m;
    NOP();
    do {
        __asm volatile ("nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n"
                        "nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop");
        m = n;
        n = (n - 1) & 0xFFFF;
    } while (m != 0);
}

/* mode142_update: 0x20000142 = (0x20000120 > 370000) */
void fnm1_080075f0(void)
{
    if (g_ram120 > 0x5A550)
        g_mode142 = 1;
    else
        g_mode142 = 0;
}

/* ======================================================================================= */
/* software watchdogs (NVIC_SystemReset via fnm1_08003c4c), armed by flags1a bit1          */
/* ======================================================================================= */

/* wdt_check_loop_stall: slow tick. 0x20000050 counts slow ticks, the main loop clears it every
 * pass (fnm1_08001418): > 500 slow ticks (5.04 s) without a main-loop pass -> reset. */
void wdt_check_loop_stall(void)
{
    if (g_flags1a & 2) {
        if (g_wdt_loop_stall > 500) {
            g_wdt_loop_stall = 0;
            fnm1_08003c4c();
        }
    }
}

/* wdt_check_tick_stall: main loop. 0x20000054 counts main-loop passes, the slow tick clears it
 * (fnm1_0800140c): > 30000 passes without a slow tick (TIM6 dead) -> reset. */
void wdt_check_tick_stall(void)
{
    if (g_flags1a & 2) {
        uint32_t n = g_wdt_tick_stall + 1;
        g_wdt_tick_stall = n;
        if (n > 30000) {
            g_wdt_tick_stall = 0;
            fnm1_08003c4c();
        }
    }
}

/* ======================================================================================= */
/* SWD pins                                                                                */
/* ======================================================================================= */

/* swd_pins_init: PA13 (SWDIO) AF0 AF_PP pull-up, PA14 (SWCLK) AF0 AF_PP pull-down.
 * (Stock: later callers at the same stack depth read stale words of this struct; the C pins those
 * values at the reading sites instead, see include/stale.h.) */
void swd_pins_init(void)
{
    GPIO_InitType g;
    GPIO_InitStruct(&g);
    g.Pin = GPIO_PIN_13;
    g.GPIO_Speed = 0;
    g.GPIO_Pull = 1;
    g.GPIO_Mode = 2;
    g.GPIO_Alternate = 0;
    GPIO_InitPeripheral(GPIOA, &g);
    g.Pin = GPIO_PIN_14;
    g.GPIO_Pull = 2;
    GPIO_InitPeripheral(GPIOA, &g);
}

/* ======================================================================================= */
/* bit-banged 3-wire LCD read (PA15 CS, PB3 SCK, PB5 SDA, PB7 D/C)                          */
/* ======================================================================================= */

/* lcd_sda_input / lcd_sda_output: PB5 low, then PB5 input / output push-pull (speed 0).
 * Stock quirk: GPIO_Pull, GPIO_Current and GPIO_Alternate of the init struct are never written
 * (stale stack words, ORed into GPIOB PUPD / DS). The C writes the values a real boot gives
 * (only caller: the boot-time LCD variant detection): Pull 0x080032EF, Current 1 (include/stale.h,
 * measured with tools/boottrace.py). Alternate is not read (no AF mode). */
static void sb_sda_dir(uint32_t mode)
{
    GPIO_InitType g;
    GPIO_ResetBits(GPIOB, 0x20);
    g.Pin = 0x20;
    g.GPIO_Speed = 0;
    g.GPIO_Mode = mode;
    g.GPIO_Pull = STALE_SDA_PULL;          /* pinned real-boot value (stale in stock) */
    g.GPIO_Current = STALE_SDA_CURRENT;    /* pinned real-boot value (stale in stock) */
    g.GPIO_Alternate = 0;                  /* not read */
    GPIO_InitPeripheral(GPIOB, &g);
}
void fnm1_0800756c(void)
{
    sb_sda_dir(0);
}
void fnm1_08007594(void)
{
    sb_sda_dir(1);
}

/* lcd_sw_read_byte: 8 clocks on PB3 (low, sample PB5 while low, high), MSB first */
uint32_t fnm1_08004a30(void)
{
    uint8_t v = 0, i;
    for (i = 0; i < 8; i++) {
        v = (uint8_t)(v << 1);
        GPIO_ResetBits(GPIOB, 8);
        __asm volatile ("nop\n nop\n nop\n nop\n nop\n nop");
        if (fnm1_08002e90(GPIOB, 0x20) == 1)
            v = (uint8_t)(v + 1);
        GPIO_SetBits(GPIOB, 8);
        __asm volatile ("nop\n nop");
    }
    return v;
}

/* lcd_sw_write_cmd: CS (PA15) high, PB5/PB3/PB7 high, CS low, D/C (PB7) low = command,
 * then 8 bits MSB first on PB5, clocked by a PB3 low->high pulse */
void fnm1_08005ab0(uint32_t b)
{
    int i;
    GPIO_SetBits(GPIOA, 0x8000);
    GPIO_SetBits(GPIOB, 0x20);
    GPIO_SetBits(GPIOB, 8);
    GPIO_SetBits(GPIOB, 0x80);
    GPIO_ResetBits(GPIOA, 0x8000);
    GPIO_ResetBits(GPIOB, 0x80);
    for (i = 0; i < 8; i++) {
        if (b & 0x80)
            GPIO_SetBits(GPIOB, 0x20);
        else
            GPIO_ResetBits(GPIOB, 0x20);
        __asm volatile ("nop\n nop");
        b <<= 1;
        GPIO_ResetBits(GPIOB, 8);
        GPIO_SetBits(GPIOB, 8);
    }
}

/* lcd_sw_read_id(cmd): send cmd, PB5 -> input, one dummy clock, read 3 bytes into
 * 0x200000F7..F9, CS high, PB5 -> output */
void fnm1_0800715c(uint32_t cmd)
{
    lcd_sw_write_cmd(cmd);
    lcd_sda_input();
    GPIO_ResetBits(GPIOB, 8);
    __asm volatile ("nop\n nop\n nop\n nop");
    GPIO_SetBits(GPIOB, 8);
    __asm volatile ("nop\n nop\n nop\n nop");
    g_lcd_id0 = (uint8_t)lcd_sw_read_byte();
    g_lcd_id1 = (uint8_t)lcd_sw_read_byte();
    g_lcd_id2 = (uint8_t)lcd_sw_read_byte();
    GPIO_SetBits(GPIOA, 0x8000);
    lcd_sda_output();
}

static inline __attribute__((always_inline)) int sb_id_match(void)
{
    return g_lcd_id0 == 0x33 && g_lcd_id1 == 0x30 && g_lcd_id2 == 0x25;
}

/* lcd_detect_variant: read ID (04h). Only if it is 33 30 25: read ID4 (D3h) too;
 * 0x200000F6 = 0 if that is 33 30 25 as well, else 1 (otherwise F6 keeps its .data value). */
void fnm1_08006e14(void)
{
    lcd_sw_read_id(4);
    NOP();
    if (sb_id_match()) {
        NOP();
        g_lcd_id0 = 0xFF;
        g_lcd_id1 = 0xFF;
        g_lcd_id2 = 0xFF;
        lcd_sw_read_id(0xD3);
        if (sb_id_match())
            g_lcd_variant = 0;
        else
            g_lcd_variant = 1;
    }
    NOP();
}

/* ======================================================================================= */
/* SPI NOR (SPI2, CS PA8) DMA read                                                         */
/* ======================================================================================= */

/* xflash_wait_idle: short delay, then up to 20 polls (10-count delays) of SPI2 busy; 0xFF */
uint32_t fnm1_08005b84(void)
{
    uint32_t i = 0;
    fnm1_08001df0(2);
    while (fnm1_08002edc() != 0) {
        i = i + 1;
        if (i >= 20)
            break;
        fnm1_08001df0(10);
    }
    NOP();
    return 0xFF;
}

/* xflash_dma_read(addr, buf, len): CS low, DMA set up for len bytes into buf, cmd 03h + 24-bit
 * address, SPI2 RX DMA on, DMA channel 3 on, SPI2 re-initialised RX-only (0x20000D68 struct,
 * DataDirection = 0x400) -- the transfer is finished by flash_dma_read_end */
void fnm1_0800506c(uint32_t addr, uint32_t buf, uint32_t len)
{
    GPIO_ResetBits(GPIOA, 0x100);
    xflash_dma_setup(buf, len, 0);
    spi2_xfer(3);
    spi2_xfer((addr & 0xFF0000) >> 16);
    spi2_xfer((addr & 0xFF00) >> 8);
    spi2_xfer(addr & 0xFF);
    SPI_I2S_EnableDma(SPI2, 1, ENABLE);
    DMA_EnableChannel((DMA_ChannelType *)0x40020030, ENABLE);
    FW_U16(g_xflash_spi_init) = 0x400;
    SPI_Init(SPI2, (SPI_InitType *)g_xflash_spi_init);
}

/* xflash_read_chunked(buf, addr, len): DMA read in chunks of 0xFFFF bytes */
void fnm1_0800472c(uint32_t buf, uint32_t addr, uint32_t len)
{
    uint8_t i;
    xflash_wait_idle();
    g_xr_9c = 0;
    g_xr_addr = addr;
    g_xr_nchunks = (uint32_t)__aeabi_uidivmod(len, 0xFFFF);
    if (g_xr_nchunks != 0) {
        g_xr_chunk = 0xFFFF;
        g_xr_rest = (uint32_t)(__aeabi_uidivmod(len, g_xr_chunk) >> 32);
        for (i = 0; i < g_xr_nchunks; i++) {
            xflash_wait_idle();
            uint32_t len16 = (uint16_t)g_xr_chunk;
            uint32_t b = g_xr_chunk * i + buf;
            xflash_dma_read(g_xr_chunk * i + addr, b, len16);
            flash_dma_read_end();
        }
        if (g_xr_rest != 0) {
            xflash_wait_idle();
            uint32_t len16 = (uint16_t)g_xr_rest;
            uint32_t b = g_xr_chunk * g_xr_nchunks + buf;
            xflash_dma_read(g_xr_chunk * g_xr_nchunks + addr, b, len16);
            flash_dma_read_end();
        }
    } else {
        xflash_wait_idle();
        xflash_dma_read(addr, buf, (uint16_t)len);
        flash_dma_read_end();
    }
}

/* lcd_linebuf_fill(color): 0x20000158[0..2047] = color as big-endian RGB565 words */
void fnm1_08004bc0(uint32_t color)
{
    uint8_t *p = g_linebuf;
    uint32_t i;
    for (i = 0; (int)i < 0x800; i = (uint16_t)(i + 2)) {
        p[i + 1] = (uint8_t)color;
        p[i] = (uint8_t)((int32_t)color >> 8);
    }
}

/* ======================================================================================= */
/* usage record (SPI NOR 0x3FF000: 4 bytes LE + 0xBB tag)                                  */
/* ======================================================================================= */

/* usage_load: read 5 bytes at 0x3FF000; tag 0xBB -> 0x20000134 = LE u32, else 0 */
void fnm1_08004628(void)
{
    uint8_t b[8];
    flash_read(b, 0x3FF000, 5);
    if (b[4] == 0xBB) {
        g_usage = b[3];
        g_usage = (g_usage << 8) | b[2];
        g_usage = (g_usage << 8) | b[1];
        g_usage = (g_usage << 8) | b[0];
    } else {
        g_usage = 0;
    }
}

/* usage_save_poll (UI poll): when flags1a bit2 is set (consumed): juice level from the usage
 * counter; level dropped -> write the record back, remember level, redraw the juice icon; else
 * write the record back if it changed. Level <= 1: every 51st call toggle flags1b bit7 and blink
 * the juice icon (fnm1_08001ff0(1/0)). */
void fnm1_0800417c(void)
{
    int lvl = 0;
    if (!(g_flags1a & 4))
        return;
    g_flags1a &= ~4;
    lvl = fnm1_08001664();
    if (g_juice_level != lvl && g_juice_level > lvl) {
        fnm1_0800515c();
        g_juice_level = (uint8_t)lvl;
        g_usage_saved = g_usage;
        fnm1_08001ff0(lvl);
    } else if (g_usage_saved != g_usage) {
        g_usage_saved = g_usage;
        fnm1_0800515c();
    }
    if (lvl <= 1) {
        g_juice_blink = g_juice_blink + 1;
        if (g_juice_blink > 50) {
            g_juice_blink = 0;
            if (!(g_flags1b >> 7)) {
                g_flags1b = (g_flags1b & ~0x80) + 0x80;
                fnm1_08001ff0(1);
            } else {
                g_flags1b &= ~0x80;
                fnm1_08001ff0(0);
            }
        }
    }
}

/* ui_draw_home: background (80x160), battery icon, juice level icon (72x72 at 4,82), mode icon
 * (16x15 at 96,73: 0x20000140 == 1 or not), then fnm1_08003e74 */
void fnm1_08004684(void)
{
    int lvl;
    fnm1_080013cc();
    lcd_draw_xflash(0, 0, 0x50, 0xA0, Lm1_08007e88[1]);
    fnm1_080020ac(g_batt_level);
    lvl = fnm1_08001664();
    lcd_draw_xflash(4, 0x52, 0x48, 0x48, Lm1_08007e50[lvl * 2 + 1]);
    if (g_mode140 == 1)
        fnm1_080065c4(0x60, 0x49, 0x10, 0x0F, Lm1_080090b4);
    else
        fnm1_080065c4(0x60, 0x49, 0x10, 0x0F, Lm1_08008ed4);
    fnm1_08003e74();
}

/* ======================================================================================= */
/* battery / charger                                                                       */
/* ======================================================================================= */

/* batt_level_from_volts: 0x20000110 = 6 (>= 3.96 V), 5 (>= 3.86), 4 (>= 3.78), 3 (>= 3.72),
 * 2 (>= 3.62), 1 (> 3.52), 0 (<= 3.52); unchanged if the voltage is NaN */
void fnm1_08005bb0(void)
{
    if (!d_rle_hi(g_batt_volts, 3.96)) { g_batt_level = 6; return; }
    if (!d_rle_hi(g_batt_volts, 3.86)) { g_batt_level = 5; return; }
    if (!d_rle_hi(g_batt_volts, 3.78)) { g_batt_level = 4; return; }
    if (!d_rle_hi(g_batt_volts, 3.72)) { g_batt_level = 3; return; }
    if (!d_rle_hi(g_batt_volts, 3.62)) { g_batt_level = 2; return; }
    if (!d_rle_hs(g_batt_volts, 3.52)) { g_batt_level = 1; return; }
    if (!d_le_hi(g_batt_volts, 3.52))
        g_batt_level = 0;
}

/* batt_percent_update (main loop, when the tick set 0x200000DB): percent = 100 above 3.96 V,
 * (V - 3.46) / 0.005 between, unchanged at or below 3.46 V. Applied to 0x2000010D only when
 * not locked (0xCD == 0): charging (PB1 low) -> may only rise (a drop is taken once when
 * flags1d bit1 is set, which it clears); not charging -> may only fall (a rise is taken once,
 * then flags1a bit7 blocks further rises). */
void fnm1_08005954(void)
{
    uint8_t pct;
    if (g_pct_req != 1)
        return;
    g_pct_req = 0;
    if (!d_rle_hs(g_batt_volts, 3.96)) {
        g_batt_pct = 100;
        return;
    }
    if (d_rle_hs(g_batt_volts, 3.46))
        return;
    pct = (uint8_t)__aeabi_d2uiz(__aeabi_ddiv(fnm1_0800043a(g_batt_volts, 3.46), 0.005));
    if (g_lock_cd != 0)
        return;
    if (!(GPIOB_PID & 2)) {                    /* charging */
        if (g_batt_pct > pct) {
            if (g_flags1d & 2) {
                g_batt_pct = pct;
                g_flags1d &= ~2;
            }
        } else if (g_batt_pct < pct) {
            g_batt_pct = pct;
        }
    } else {
        if (g_batt_pct > pct) {
            g_batt_pct = pct;
        } else if (!(g_flags1a >> 7)) {
            g_batt_pct = pct;
            g_flags1a = (g_flags1a & ~0x80) + 0x80;
        }
    }
}

/* batt_poll (main loop): when the ISR set 0x200000DA: battery ADC poll + check; then
 * batt_percent_update */
void fnm1_08005930(void)
{
    if (g_batt_req == 1) {
        g_batt_req = 0;
        fnm1_08000eb8();
        fnm1_080036b0();
    }
    batt_percent_update();
}

/* chg_level_step: charging animation level 0x20000012: counts up to 6; at 6 with battery
 * level 6 it waits for 4.12 V (then flags1b bit5 = charge full) else steps back to 5 */
void fnm1_08006354(void)
{
    if (g_chg_level < 6) {
        g_chg_level = g_chg_level + 1;
    } else if (g_batt_level == 6) {
        if (d_rle_hi(g_batt_volts, 4.12)) {
            g_chg_level = g_batt_level - 1;
        } else {
            g_chg_level = g_batt_level;
            g_flags1b = (g_flags1b & ~0x20) + 0x20;
        }
    } else {
        g_chg_level = g_batt_level;
    }
}

/* batt_charge_display_poll (UI poll): (1) every 450th call, when not locked: charging (PB1
 * low) -> first time show the battery level, then step the charging animation; not charging ->
 * 0x11 = 0. (2) Not locked, not charging, battery level <= 1: every 501st call toggle
 * flags1c bit1 and blink the battery icon; level > 1: show the level. (3) Not locked: charging
 * -> 0x0C = 0 and, unless flags1b bit5, fnm1_08003e74; not charging -> 0x0C counts (sat. 200),
 * > 100: 0x11 = 0, flags1b bit5 cleared, chg_enable().
 * Each call records the stock return address for sleep_pins_park's stale GPIO_Current
 * (STALE_PARK_MARK, include/stale.h). */
void fnm1_08006eb4(void)
{
    uint16_t n = (uint16_t)(g_chg_anim_div + 1);
    g_chg_anim_div = n;
    if (n >= 450 && g_lock_cd == 0) {
        g_chg_anim_div = 0;
        if (!(GPIOB_PID & 2)) {
            if (g_chg_shown == 0) {
                g_chg_shown = 1;
                g_chg_level = g_batt_level;
                STALE_PARK_MARK(STALE_PARK_CHG_SHOW);
                fnm1_080020ac(g_chg_level);
            } else {
                STALE_PARK_MARK(STALE_PARK_CHG_STEP);
                chg_level_step();
                STALE_PARK_MARK(STALE_PARK_CHG_NEXT);
                fnm1_080020ac(g_chg_level);
            }
        } else {
            g_chg_shown = 0;
        }
    }
    if (g_lock_cd == 0 && (GPIOB_PID & 2)) {
        if ((int)g_batt_level <= 1) {
            uint16_t m = (uint16_t)(g_chg_full_div + 1);
            g_chg_full_div = m;
            if (m > 500) {
                g_chg_full_div = 0;
                if (!(g_flags1c & 2)) {
                    g_flags1c = (g_flags1c & ~2) + 2;
                    STALE_PARK_MARK(STALE_PARK_FULL_ON);
                    fnm1_080020ac(1);
                } else {
                    g_flags1c &= ~2;
                    STALE_PARK_MARK(STALE_PARK_FULL_OFF);
                    fnm1_080020ac(0);
                }
            }
        } else {
            STALE_PARK_MARK(STALE_PARK_BATT);
            fnm1_080020ac(g_batt_level);
        }
    }
    if (g_lock_cd == 0) {
        if (!(GPIOB_PID & 2)) {
            g_chg_disp_div = 0;
            if (!(g_flags1b & 0x20)) {
                STALE_PARK_MARK(STALE_PARK_CHG_DISP);
                fnm1_08003e74();
            }
        } else {
            if (g_chg_disp_div < 200)
                g_chg_disp_div = g_chg_disp_div + 1;
            if (g_chg_disp_div > 100) {
                g_chg_shown = 0;
                g_flags1b &= ~0x20;
                STALE_PARK_MARK(STALE_PARK_CHG_ENABLE);
                chg_enable();
            }
        }
    }
}

/* charger_poll (UI poll, not locked): CHRG (PB1) low for > 30 calls -> 0x2D = 1 (charging),
 * 0x27 = 60, 0x26 = 0; while charging: show the charge level icon for the percent (0..9 in
 * steps of 10 %) and the percent, unless flags1b bit5 (full) -> btn_cancel_flag1b5.
 * PB1 high -> 0x2E = 0; leaving charging: fnm1_080023a8 (TIM3 CH1 = backlight off), fnm1_0800369c. */
void fnm1_08005228(void)
{
    if (g_lock_cd != 0)
        return;
    if (!(GPIOB_PID & 2)) {
        if (g_chg_on == 0) {
            uint16_t n = (uint16_t)(g_chg_debounce + 1);
            g_chg_debounce = n;
            if (n > 30) {
                g_chg_on = 1;
                g_chg_debounce = 0;
                g_chg_anim_pace = 0x3C;
                g_chg_anim_ctr = 0;
            }
            return;
        }
        g_chg_debounce = 0;
        if (g_flags1b & 0x20) {
            btn_cancel_flag1b5();
            return;
        }
        if (g_batt_pct <= 10)       fnm1_08001338(0);
        else if (g_batt_pct <= 20)  fnm1_08001338(1);
        else if (g_batt_pct <= 30)  fnm1_08001338(2);
        else if (g_batt_pct <= 40)  fnm1_08001338(3);
        else if (g_batt_pct <= 50)  fnm1_08001338(4);
        else if (g_batt_pct <= 60)  fnm1_08001338(5);
        else if (g_batt_pct <= 70)  fnm1_08001338(6);
        else if (g_batt_pct <= 80)  fnm1_08001338(7);
        else if (g_batt_pct <= 90)  fnm1_08001338(8);
        else if (g_batt_pct <= 100) fnm1_08001338(9);
        fnm1_08001e04(g_batt_pct);
        fnm1_08003e74();
    } else {
        g_chg_debounce = 0;
        if (g_chg_on == 1) {
            g_chg_on = 0;
            fnm1_080023a8();
            fnm1_0800369c();
        }
    }
}

/* btn_cancel_flag1b5: button state 1 (just pressed) clears flags1b bit5 */
void fnm1_080053b0(void)
{
    if (g_btn_state == 1 && (g_flags1b & 0x20))
        g_flags1b &= ~0x20;
}

/* ======================================================================================= */
/* button (PA7, active low), every 4th ISR = 2.017 ms                                      */
/* ======================================================================================= */

/* button_debounce_tick: states 0 idle, 1 pressed (2 samples), 2 click (3 samples), 3 long press
 * (> 500 samples, 1.01 s), 4 very long (> 5000 samples, 10.1 s). Press counter 0xE0 and release
 * counter 0xE2 saturate at 60000. Entering 1 and 3 resets the idle counter; entering 2 counts a
 * click (0xF0++, 0xF2 = 1, 0xF4 = 0). Released for > 2 samples: counters cleared, flags1c bits
 * 2/7 and flags1d bits 2/0 cleared, state 1..4 -> 0. While locked (0xCD != 0) a press is not
 * counted. */
void fnm1_08007618(void)
{
    if (!(GPIOA_PID & 0x80)) {                         /* pressed */
        if (g_lock_cd != 0)
            return;
        if (g_btn_press < 60000)
            g_btn_press = g_btn_press + 1;
        if (g_btn_press > 1 && g_btn_state == 0) {
            g_btn_state = 1;
            g_idle = 0;
            return;
        }
        if (g_btn_press > 2 && g_btn_state == 1) {
            g_btn_clicks = g_btn_clicks + 1;
            g_btn_state = 2;
            g_btn_click_new = 1;
            g_btn_click_gap = 0;
            g_btn_release = 0;
            return;
        }
        if (g_btn_press > 5000) {
            g_btn_state = 4;
            return;
        }
        if (g_btn_press > 500) {
            g_btn_state = 3;
            g_idle = 0;
        }
        return;
    }
    if (!(GPIOA_PID & 0x80))
        return;
    if (g_btn_release < 60000)
        g_btn_release = g_btn_release + 1;
    if (g_btn_release > 2) {
        g_btn_release = 0;
        g_btn_press = 0;
        g_flags1c &= ~4;
        g_flags1d &= ~4;
        g_flags1c &= ~0x80;
        g_flags1d &= ~1;
        if (g_btn_state == 1 || g_btn_state == 2 || g_btn_state == 3 || g_btn_state == 4)
            g_btn_state = 0;
    }
}

/* ======================================================================================= */
/* firing start helpers                                                                    */
/* ======================================================================================= */

/* fire_power_setup: fnm1_08006228 (power / duty set-up) */
void fnm1_08004bb8(void)
{
    fnm1_08006228();
}

/* meas_sample4: read 0x20000120 four times ~40 us apart -> filter_trimmed_mean_u32 -> 0x20000044 */
void meas_sample4(void)
{
    uint32_t s[4];
    s[0] = g_ram120;
    delay_loop(0x50);
    s[1] = g_ram120;
    delay_loop(0x50);
    s[2] = g_ram120;
    delay_loop(0x50);
    s[3] = g_ram120;
    g_meas4 = filter_trimmed_mean_u32(s, 4);
}

/* coil check shared by fire_try_start and the wake path: both coils must be 0.6 < R < 3.2 ohm
 * (NaN passes). Returns 1 if OK (stores both readings at 0x20000100 / 0x20000104). */
static inline __attribute__((always_inline)) int sb_coils_ok(void)
{
    g_coil1_ohm = fnm1_08003750();
    g_coil2_ohm = fnm1_080038bc();
    if (!d_le_hi(g_coil1_ohm, 0.6) || !d_le_hi(g_coil2_ohm, 0.6))
        return 0;
    if (!d_rle_hi(g_coil1_ohm, 3.2) || !d_rle_hi(g_coil2_ohm, 3.2))
        return 0;
    return 1;
}

/* fire_try_start (from fnm1_08003a6c on a draw): unless already firing/blocked (flags19 bit3
 * or bit4 -> just fnm1_08003e74): flags19 bit4 = 1, 0xD0 = 0, 0x5E = 0, measure the coils;
 * out of range -> fnm1_080015dc + fnm1_08003e74; ok -> power set-up, [mode != 0: flags1d bit1],
 * 0x118 = 0x114 = 0, 0x27 = 0x26 = 0, flags1b bit1 off, flags19 bit5 = firing, flags1b bit3 off */
void fnm1_08004e84(void)
{
    SB_FRAME_R4_R6();                         /* stock frame: push {r4, r5, r6, lr} */
    if (g_flags19 & 0x08) {
        fnm1_08003e74();
        return;
    }
    if (g_flags19 & 0x10)
        return;
    g_flags19 = (g_flags19 & ~0x10) + 0x10;
    FW_U32(0x200000D0) = 0;
    g_heater_req = 0;
    fnm1_08001544();
    meas_sample4();
    if (g_mode140 == 0) {
        if (!sb_coils_ok()) {
            fnm1_080015dc();
            fnm1_08003e74();
            return;
        }
        fire_power_setup();
    } else {
        if (!sb_coils_ok()) {
            fnm1_080015dc();
            fnm1_08003e74();
            return;
        }
        fire_power_setup();
        g_flags1d = (g_flags1d & ~2) + 2;
    }
    g_ram118 = 0;
    g_fire_ms = 0;
    fnm1_080013f4();
    fnm1_08001400();
    g_flags1b &= ~2;
    g_flags19 = (g_flags19 & ~0x20) + 0x20;
    g_flags1b &= ~8;
}

/* ======================================================================================= */
/* main-loop helpers                                                                       */
/* ======================================================================================= */

/* ui_dispatch: when the tick set flags19 bit7 (consumed): run ui_screen_table[screen] (<= 14) */
void fnm1_08005374(void)
{
    if (g_flags19 >> 7) {
        g_flags19 &= ~0x80;
        if (g_ui_screen <= 14)
            ui_screen_table[g_ui_screen]();
    }
}

/* tick_req_poll: once per tick (0x08 == 1, consumed): on screens 0, 8..11, 14 run the
 * draw / fire poll fnm1_08003a6c */
void fnm1_08006c48(void)
{
    if (g_tick_req == 1) {
        g_tick_req = 0;
        if (g_ui_screen == 0 || g_ui_screen == 0x0E || g_ui_screen == 0x0B || g_ui_screen == 8 ||
            g_ui_screen == 9 || g_ui_screen == 0x0A || g_ui_screen == 0x0B)
            fnm1_08003a6c();
    }
}

/* flag1a_bit5_clear */
void fnm1_0800470c(void)
{
    if (g_flags1a & 0x20)
        g_flags1a &= ~0x20;
}

/* fire_accum_toggle_poll: mode 0x140 == 1 -> 0x148 = 0. Otherwise, outside screens 2/3 and not
 * firing, once the fire-time accumulator 0x148 (ms, credited by the 10 s cutoff) exceeds 800:
 * toggle 0x141 and clear 0x148. */
void fnm1_080061a8(void)
{
    if (g_mode140 == 1) {
        g_fire_accum = 0;
        return;
    }
    if (g_ui_screen == 3 || g_ui_screen == 2 || (g_flags19 & 0x20) || g_fire_accum <= 800)
        return;
    if (g_mode141 == 0) {
        g_mode141 = 1;
        g_fire_accum = 0;
    } else {
        g_mode141 = 0;
        g_fire_accum = 0;
    }
}

/* ======================================================================================= */
/* sleep (STOP) and main                                                                   */
/* ======================================================================================= */

/* Fallback for builds without src/ui.c (stock gpio_init_run in asm, whose draw_exti_init reads the
 * stale stack itself); the all-C build links ui.c's board_gpio_init_pull. */
__attribute__((weak)) void board_gpio_init_pull(uint32_t exti_pull)
{
    (void)exti_pull;
    fnm1_08005e80();
}

/* sys_sleep: watchdogs disarmed, backlight off, pins parked (fnm1_08004c20: SWD PA13/PA14 become
 * floating inputs), wake sources (fnm1_08002224), wake reason 0, flags1b bit1 / flags1c bit5
 * off, 0xCD = 0, flags1c bit0 = asleep, STOP (WFI). Wake: clock_config(48 MHz, HSI), EXTI off,
 * full re-init (no LCD controller init), idle = 0. Then on screen 0 with the MIC (PA3) still
 * high ~100 us later, no fault (flags19 bit1) and not already handled (flags1a bit4) and
 * not firing (flags19 bits 3/4): measure the coils and start firing (screen 2) -- draw-to-wake.
 * Not on screen 0: flags1c bit5. Screen 0 -> 1. Watchdogs re-armed. */
void fnm1_08006904(void)
{
    SB_FRAME_R4_R6();                         /* stock frame: push {r4, r5, r6, lr} */
    g_flags1a &= ~2;
    fnm1_080023a8();
    fnm1_08004c20();
    fnm1_08002224();
    g_wake_reason = K(0);
    g_flags1b &= ~2;
    g_flags1c &= ~0x20;
    g_lock_cd = K(0);
    g_flags1c = (g_flags1c & ~K(1)) + K(1);
    fnm1_080013c0();
    PWR_EnterSTOPMode(1);
    clock_config(48000000, 0);
    fnm1_08001570();
    delay_loop(0x14);
    g_flags1c &= ~1;
    board_gpio_init_pull(STALE_EXTI0_PULL_WAKE);   /* = fnm1_08005e80, wake-path stale pull pinned */
    fnm1_080056b4();
    pwm_init();
    GPIO_ResetBits(GPIOB, 0x10);
    GPIO_SetBits(GPIOA, 0x1000);
    adc_start();
    flash_spi_init();
    lcd_spi_init();
    g_idle = K(0);
    lcd_power_state_reset();
    batt_update_empty_flag();
    delay_loop(500);
    if (g_ui_screen == 0) {
        if ((GPIOA_PID & K(8)) == 0)
            goto out;
        delay_loop(200);
        if ((GPIOA_PID & K(8)) == 0)
            goto out;
        if (g_flags19 & K(2))
            goto out;
        if (g_flags1a & K(0x10))
            goto out;
        g_flags1a = (g_flags1a & ~K(0x10)) + K(0x10);
        if (g_flags19 & K(8))
            goto out;
        if (g_flags19 & K(0x10))
            goto out;
        g_flags19 = (g_flags19 & ~K(0x10)) + K(0x10);
        fnm1_08001544();
        meas_sample4();
        g_heater_req = K(0);
        if (g_mode140 == 0) {
            if (!sb_coils_ok()) {
                fnm1_080015dc();
                goto out;
            }
            fire_power_setup();
        } else {
            if (!sb_coils_ok()) {
                fnm1_080015dc();
                goto out;
            }
            fire_power_setup();
            g_flags1d = (g_flags1d & ~K(2)) + K(2);
        }
        g_ram118 = K(0);
        g_fire_ms = K(0);
        fnm1_080013f4();
        fnm1_08001400();
        g_flags1b &= ~2;
        g_flags19 = (g_flags19 & ~K(0x20)) + K(0x20);
        g_ui_screen = K(2);
    } else {
        g_flags1c = (g_flags1c & ~K(0x20)) + K(0x20);
    }
out:
    if (g_ui_screen == 0)
        g_ui_screen = K(1);
    g_flags1a = (g_flags1a & ~K(2)) + K(2);
}

/* main: init (board GPIO, TIM6, PWM, PB4 low / PA12 high, 500 ms, LCD power-up, LCD variant
 * detect, ADC, 500 ms, SPI2 flash, SPI1 LCD, LCD init, battery init, usage record), state
 * (flags1c bit0 = 0, 0x140 = 1, 0xDC = 1), home screen, idle = 0, watchdogs armed. Loop:
 * sleep after 500 slow ticks (5.04 s) idle if not locked, not charging (PB1 high), no heater
 * output, screen 0 or 4; then the polls. */
__attribute__((noreturn))
void fnm1_08006ca0(void)
{
    /* The ARMCC main never returns and has no frame: its callees run at the reset stack top, and
     * the stale stack words they read (draw_exti_init's NVIC priority, GPIO init struct fields)
     * depend on that depth. gcc still pushes {r4, lr} (checked: nothing else, no stack slots), so
     * drop that dead frame again: the saved words are never popped. */
    __asm__ volatile ("add sp, #8" ::: "memory");
    fnm1_08005e80();
    fnm1_080056b4();
    pwm_init();
    GPIO_ResetBits(GPIOB, 0x10);
    GPIO_SetBits(GPIOA, 0x1000);
    wait_ms(500);
    fnm1_0800324c();
    lcd_detect_variant();
    adc_start();
    wait_ms(500);
    flash_spi_init();
    lcd_spi_init();
    fnm1_08002a00();
    fnm1_08000f64();
    usage_load();
    g_flags1c &= ~1;
    g_mode140 = K(1);
    g_ram0dc = K(1);
    fnm1_08002f8c();
    g_idle = K(0);
    fnm1_08003e74();
    g_flags1a = (g_flags1a & ~K(2)) + K(2);
    for (;;) {
        if (g_lock_cd == 0 && g_idle > KL(500) && (GPIOB_PID & K(2)) && !heater_is_busy() &&
            (g_ui_screen == 0 || g_ui_screen == 4)) {
            g_idle = K(0);
            if (GPIOB_PID & K(2))
                sys_sleep();
        }
        batt_poll();
        ui_dispatch();
        tick_req_poll();
        fnm1_08001418();
        wdt_check_tick_stall();
        if (g_lock_cd == 0) {
            if (GPIOB_PID & K(2)) {
                if (g_ui_screen == 0 || g_ui_screen == 4)
                    fnm1_08001424();
            } else if (g_flags1b & K(0x20)) {
                if (g_ui_screen == 0 || g_ui_screen == 4)
                    fnm1_08001424();
            }
        }
        flag1a_bit5_clear();
        fnm1_08007900();
        fire_accum_toggle_poll();
    }
}
