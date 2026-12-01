/* External SPI NOR (GT25Q80A / GD25Q80, 1MB) reader shellcode — N32G031.
 *
 * Ported from ../../../tools/spiflash_shellcode.c (PY32 version). Differences:
 *   SPI2 base   0x40014400 (N32, APB2)   vs 0x40003800 (PY32)
 *   CS pin      PA8, GPIOA 0x40010800    vs PB8, GPIOB 0x50000400
 *   GPIO regs   PBSC @0x18 set, PBC @0x28 clear   (N32 naming)
 *   SPI regs    CTRL1@0x00 CTRL2@0x04 STS@0x08 DAT@0x0C
 *   STS bits    TXE = bit1, RXNE = bit0   (per firmware driver FUN_080069a4)
 *
 * Runs on-target at full SPI speed: a 1MB dump would be impossibly slow at one
 * SWD round-trip per byte. Reads a chunk into RAM, host slurps it over SWD.
 *
 * Config block at CFG_ADDR, written by host before launch:
 *   +0x00 u32 magic  = 0x5F1A5F1A
 *   +0x04 u32 addr   24-bit flash byte address
 *   +0x08 u32 len    bytes to read
 *   +0x0C u32 dest   RAM destination
 *   +0x10 u32 status 0=idle 1=busy 2=done
 *   +0x14 u32 op     0 = READ (0x03 + 24-bit addr), 1 = JEDEC id (0x9F, 3 bytes)
 */
#include <stdint.h>

#define SPI2        0x40014400u
#define SPI2_CTRL1  (*(volatile uint32_t*)(SPI2+0x00))
#define SPI2_CTRL2  (*(volatile uint32_t*)(SPI2+0x04))
#define SPI2_STS    (*(volatile uint32_t*)(SPI2+0x08))
#define SPI2_DAT    (*(volatile uint32_t*)(SPI2+0x0C))

#define GPIOA       0x40010800u
#define GPIOA_PBSC  (*(volatile uint32_t*)(GPIOA+0x18))   /* set   -> CS high */
#define GPIOA_PBC   (*(volatile uint32_t*)(GPIOA+0x28))   /* clear -> CS low  */
#define CS_PIN      0x100u                                 /* PA8 */

#define IWDG        0x40003000u
#define IWDG_KEY    (*(volatile uint32_t*)(IWDG+0x00))

#define STS_RXNE    0x1u
#define STS_TXE     0x2u

#define CFG_ADDR    0x20001100u

struct cfg { volatile uint32_t magic, addr, len, dest, status, op; };

static uint8_t xfer(uint8_t b) {
    volatile uint32_t to;
    to = 20000; while (!(SPI2_STS & STS_TXE)  && to) to--;
    SPI2_DAT = b;
    to = 20000; while (!(SPI2_STS & STS_RXNE) && to) to--;
    return (uint8_t)SPI2_DAT;
}

void _start(void) __attribute__((used, section(".text.start")));
void _start(void) {
    __asm__ volatile("cpsid i");
    struct cfg *cf = (struct cfg*)CFG_ADDR;
    cf->status = 1;

    SPI2_CTRL1 |= (1u << 6);          /* SPE = 1 (enable; firmware leaves it configured) */
    GPIOA_PBSC  = CS_PIN;             /* CS high first: ends any transaction left mid-read */

    uint8_t *d = (uint8_t*)cf->dest;
    uint32_t n = cf->len, a = cf->addr;

    GPIOA_PBC = CS_PIN;               /* CS low */
    if (cf->op == 1) {
        xfer(0x9F);
        d[0] = xfer(0); d[1] = xfer(0); d[2] = xfer(0);
    } else {
        xfer(0x03);
        xfer((uint8_t)(a >> 16));
        xfer((uint8_t)(a >> 8));
        xfer((uint8_t)a);
        for (uint32_t i = 0; i < n; i++) {
            d[i] = xfer(0);
            if ((i & 0x3FF) == 0) IWDG_KEY = 0xAAAA;   /* kick watchdog on long reads */
        }
    }
    GPIOA_PBSC = CS_PIN;              /* CS high */

    cf->status = 2;
    for (;;) __asm__ volatile("bkpt #0");
}
