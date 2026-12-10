/* REPLACES: spi_enable spi_busy spi_txe spi_send fn_08005b24 lcd_write_cmd lcd_write_data lcd_cmd lcd_data rgb888_to_565 fill_rect lcd_fill_dma fn_08006c00 fn_08006c10 fn_08006c2a fn_08006c44 fn_080028c4 fn_0800278c fn_08006584 fn_080065ac fn_080065e4 lcd_init lcd_clear draw_icon draw_digit draw_number fn_08002840 bl_on spi1_init spi2_init */

/*
 * display.c -- the TFT drawing path of the Geekbar Clio Platinum battery pod.
 *
 * Panel: NV3023-class 80x160 RGB565 TFT on SPI1 (PB3 SCK), CS = PA15, D/C = PB5, reset = PB4,
 * backlight/supply = PA4. Pixel data does NOT come from this MCU's flash: every "colour" that
 * the UI passes to fill_rect() is a 24-bit byte address in an external SPI-NOR asset flash on
 * SPI2 (PB6/PB7/PF0, CS = PB8), and the pixels are moved NOR -> panel by DMA without touching
 * SRAM.
 *
 * Pipeline
 *   fill_rect(x, y, w, h, addr)               UI code, 82 call sites
 *     -> rgb888_to_565(x, y, w, h, w*h*2, addr)   builds a rect_t in RECT_SCRATCH (misnamed: no
 *                                                 colour conversion happens anywhere)
 *     -> lcd_fill_dma(RECT_QUEUE_PTR, ...)        pushes it on a 60-entry ring buffer (misnamed:
 *                                                 no DMA here)
 *   fn_080028c4()                             app_main, once per main-loop pass
 *     if hspi2 is READY: pop one rect_t -> fn_0800278c():
 *        CASET (x+24 .. x+24+w-1), RASET (y .. y+h-1), RAMWR  (blocking byte path, SPI1)
 *        LCD CS low, D/C high
 *        fn_080065ac(&SPI1->DR, addr, nbytes):
 *           fn_080065e4(0x03, addr, 3, keep_cs=1)   NOR READ + 3 address bytes over SPI2 by DMA
 *                                                   (HAL_SPI_TransmitReceive_DMA), CS PB8 stays low
 *           HAL_SPI_Receive_DMA(hspi2, &SPI1->DR, nbytes)
 *              DMA1 channel 2 (SPI2_RX, MINC=0) writes every byte read from the NOR straight
 *              into SPI1->DR; channel 3 (SPI2_TX, MINC=0) clocks dummy bytes out of the same
 *              address. SPI1 is already enabled, so each byte lands on the panel.
 *     The DMA completion only sets hspi2->State back to READY (HAL_SPI_TxRxCpltCallback is an
 *     empty stub); fn_080028c4 raises PB8 at the start of the next job. So: at most one
 *     rectangle per main-loop pass, drawn in the background by DMA.
 *
 * Blocking byte path (lcd_write_cmd / lcd_write_data, spi_*): used for window set-up and by
 * lcd_clear. HAL byte path (lcd_cmd / lcd_data over HAL_SPI_Transmit): used by lcd_init only.
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "display.h"

/* -Os inlines these one-liners everywhere; keep a real symbol so equiv.py can test them. */
#define NOINLINE __attribute__((noinline))

/* ---- SPI1 register-level helpers ----------------------------------------------------------- */

/* spi_enable -- CR1 |= SPE. */
NOINLINE
void spi_enable(SPI_TypeDef *spi)
{
    spi->CR1 |= SPI_CR1_SPE;
}

/* spi_busy -- 1 while SR.BSY is set. */
NOINLINE
uint32_t spi_busy(SPI_TypeDef *spi)
{
    return (spi->SR & SPI_SR_BSY) >> 7;
}

/* spi_txe -- 1 when SR.TXE (transmit buffer empty) is set. */
NOINLINE
uint32_t spi_txe(SPI_TypeDef *spi)
{
    return (spi->SR & SPI_SR_TXE) >> 1;
}

/* spi_send -- one byte into DR (byte-wide store, so the 8-bit data register is not packed). */
NOINLINE
void spi_send(SPI_TypeDef *spi, uint32_t b)
{
    *(volatile uint8_t *)&spi->DR = (uint8_t)b;
}

/* fn_08005b24 -- __HAL_RCC_SPI1_CLK_ENABLE pattern: RCC->APBENR2 |= mask, then a dummy read of the
 * same register (spi1_init calls it with 1<<12 = SPI1EN). */
void fn_08005b24(uint32_t mask)
{
    RCC->APBENR2 |= mask;
    (void)(RCC->APBENR2 & mask);
}

/* ---- blocking byte path on SPI1 ----------------------------------------------------------- */

/* wait until the last byte has left the shift register: TXE set, then BSY clear */
static void spi1_wait_idle(void)
{
    while (spi_txe(SPI1) == 0) ;
    while (spi_busy(SPI1) == 1) ;
}

/* lcd_write_cmd -- lcd_write_cmd(cmd, params, n): one command byte (D/C low) followed by n parameter
 * bytes (D/C high), CS (PA15) low for the whole frame. SPI1 is (re-)enabled first. */
void lcd_write_cmd(uint32_t cmd, const volatile uint8_t *params, uint32_t n)
{
    spi_enable(SPI1);
    HAL_GPIO_WritePin(LCD_DC_PORT, LCD_DC_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LCD_CS_PORT, LCD_CS_PIN, GPIO_PIN_RESET);
    spi_send(SPI1, cmd);
    __asm__ volatile ("nop; nop; nop; nop");
    spi1_wait_idle();
    HAL_GPIO_WritePin(LCD_DC_PORT, LCD_DC_PIN, GPIO_PIN_SET);
    for (uint32_t i = 0; i < n; i++) {
        spi_send(SPI1, params[i]);
        __asm__ volatile ("nop; nop; nop; nop");
        spi1_wait_idle();
    }
    HAL_GPIO_WritePin(LCD_CS_PORT, LCD_CS_PIN, GPIO_PIN_SET);
}

/* lcd_write_data -- despite the stock name this sends a bare COMMAND byte (D/C low, no parameters):
 * its only use is RAMWR (0x2C) before a pixel stream. */
void lcd_write_data(uint32_t cmd)
{
    HAL_GPIO_WritePin(LCD_DC_PORT, LCD_DC_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LCD_CS_PORT, LCD_CS_PIN, GPIO_PIN_RESET);
    spi_enable(SPI1);
    spi_send(SPI1, cmd);
    __asm__ volatile ("nop; nop; nop; nop");
    spi1_wait_idle();
    HAL_GPIO_WritePin(LCD_CS_PORT, LCD_CS_PIN, GPIO_PIN_SET);
}

/* ---- HAL byte path on SPI1 (lcd_init only) ------------------------------------------------ */

/* lcd_cmd -- command byte through HAL_SPI_Transmit: D/C low, CS low, send, wait for the handle to
 * go READY, CS high. */
NOINLINE
void lcd_cmd(uint32_t cmd)
{
    /* The byte lives in a stack word, as in stock (HAL may load a halfword from it). b[2] makes
     * gcc put it at sp+0 like ARMCC does, so hspi1->pTxBuffPtr (which HAL_SPI_Transmit leaves
     * pointing past it) ends up identical. */
    uint32_t b[2];
    b[0] = cmd;
    HAL_GPIO_WritePin(LCD_DC_PORT, LCD_DC_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LCD_CS_PORT, LCD_CS_PIN, GPIO_PIN_RESET);
    HAL_SPI_Transmit(hspi1, (uint8_t *)b, 1, 0x00FFFFFF);
    while (HSPI1->State != HAL_SPI_STATE_READY) ;
    HAL_GPIO_WritePin(LCD_CS_PORT, LCD_CS_PIN, GPIO_PIN_SET);
}

/* lcd_data -- parameter byte through HAL_SPI_Transmit: same as lcd_cmd with D/C high. */
NOINLINE
void lcd_data(uint32_t data)
{
    uint32_t b[2];                      /* see lcd_cmd */
    b[0] = data;
    HAL_GPIO_WritePin(LCD_DC_PORT, LCD_DC_PIN, GPIO_PIN_SET);
    HAL_GPIO_WritePin(LCD_CS_PORT, LCD_CS_PIN, GPIO_PIN_RESET);
    HAL_SPI_Transmit(hspi1, (uint8_t *)b, 1, 0x00FFFFFF);
    while (HSPI1->State != HAL_SPI_STATE_READY) ;
    HAL_GPIO_WritePin(LCD_CS_PORT, LCD_CS_PIN, GPIO_PIN_SET);
}

/* ---- rectangle queue ---------------------------------------------------------------------- */

/* ARMCC's __rt_uidivmod returns remainder == n for a zero divisor; libgcc does not. Keep the
 * stock behaviour so a garbage capacity behaves identically. */
static inline uint32_t umod(uint32_t n, uint32_t d)
{
    return d ? n % d : n;
}

/* The queue header is accessed through volatile pointers in exactly the stock order (tail before
 * head, cap before tail, ...): the pointer comes from RAM and the tests compare peripheral read
 * sequences, so a wild pointer into MMIO must behave identically too. */

/* fn_08006c00 -- queue_init(q): empty ring of 60 entries. Called once from clocks_init on
 * 0x20000C04 after storing that address in RECT_QUEUE_PTR. */
void fn_08006c00(rect_queue_t *q)
{
    volatile rect_queue_t *v = q;
    v->cap  = RECT_QUEUE_CAP;
    v->head = 0;
    v->tail = 0;
    v->full = 0;
}

/* fn_08006c10 -- queue_is_empty(q): head == tail and not full. */
NOINLINE
uint32_t fn_08006c10(const rect_queue_t *q)
{
    const volatile rect_queue_t *v = q;
    uint32_t tail = v->tail;
    uint32_t head = v->head;
    if (head != tail)
        return 0;
    return v->full == 0 ? 1u : 0u;
}

/* fn_08006c2a -- queue_is_full(q): head == tail and the full flag set. */
NOINLINE
uint32_t fn_08006c2a(const rect_queue_t *q)
{
    const volatile rect_queue_t *v = q;
    uint32_t tail = v->tail;
    uint32_t head = v->head;
    if (head != tail)
        return 0;
    return v->full == 1 ? 1u : 0u;
}

/* lcd_fill_dma -- really queue_push(q, item): append the 16-byte descriptor (passed as 4 words:
 * x|y<<16, w|h<<16, nbytes, addr). Returns 0 if the queue was full (job dropped), otherwise the
 * full flag after the push. No DMA, no peripheral access. */
uint32_t lcd_fill_dma(rect_queue_t *q, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3)
{
    volatile rect_queue_t *v = q;
    if (fn_08006c2a(q))
        return 0;
    uint32_t cap = v->cap;
    uint32_t idx = umod(v->tail, cap);
    volatile uint32_t *slot = (volatile uint32_t *)((uint8_t *)q + 0x10 + idx * 16u);
    slot[0] = w0;
    slot[1] = w1;
    slot[2] = w2;
    slot[3] = w3;
    uint32_t next = v->tail + 1;
    v->tail = umod(next, v->cap);
    uint32_t head = v->head;
    uint32_t tail = v->tail;
    if (tail == head)
        v->full = 1;
    return v->full;
}

/* fn_08006c44 -- queue_pop(q, out): copy the oldest descriptor to out (16 bytes) and advance. Returns
 * 0 when empty, 1 otherwise. Note the read index is used unwrapped (head < cap always holds). */
uint32_t fn_08006c44(rect_queue_t *q, uint32_t *out)
{
    volatile rect_queue_t *v = q;
    if (fn_08006c10(q))
        return 0;
    volatile uint32_t *slot = (volatile uint32_t *)((uint8_t *)q + 0x10 + v->head * 16u);
    uint32_t i0 = slot[0], i1 = slot[1], i2 = slot[2], i3 = slot[3];
    volatile uint32_t *o = out;
    o[0] = i0;
    o[1] = i1;
    o[2] = i2;
    o[3] = i3;
    uint32_t next = v->head + 1;
    v->head = umod(next, v->cap);
    uint32_t head = v->head;
    uint32_t tail = v->tail;
    if (tail == head)
        v->full = 0;
    return 1;
}

/* ---- queue producer: fill_rect -------------------------------------------------------------- */

/* rgb888_to_565 -- misnamed by the board notes: rect_set(x, y, w, h, nbytes, addr) stores the six
 * values into the scratch descriptor at 0x20000BE4 (x, y, w, h as halfwords). */
NOINLINE
void rgb888_to_565(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t nbytes, uint32_t addr)
{
    RECT_SCRATCH.x = (uint16_t)x;
    RECT_SCRATCH.y = (uint16_t)y;
    RECT_SCRATCH.w = (uint16_t)w;
    RECT_SCRATCH.h = (uint16_t)h;
    RECT_SCRATCH.nbytes = nbytes;
    RECT_SCRATCH.addr = addr;
}

/* fill_rect -- fill_rect(x, y, w, h, addr): queue "draw the w*h*2 bytes of RGB565 found at NOR
 * address addr into the window (x, y, w, h)". addr is also remembered in g_last_asset_addr. */
void fill_rect(int x, int y, int w, int h, uint32_t addr)
{
    g_last_asset_addr = addr;
    uint32_t a = g_last_asset_addr;
    uint32_t nbytes = ((uint32_t)w * (uint32_t)h) << 1;
    rgb888_to_565((uint32_t)x, (uint32_t)y, (uint32_t)w, (uint32_t)h, nbytes, a);
    lcd_fill_dma(RECT_QUEUE_PTR, RECT_SCRATCH_W[0], RECT_SCRATCH_W[1], RECT_SCRATCH_W[2],
                 RECT_SCRATCH_W[3]);
}

/* ---- queue consumer: one rectangle per main-loop pass -------------------------------------- */

/* fn_080028c4 -- lcd_queue_task: if the SPI2/DMA engine is idle, pop one job into RECT_CURRENT,
 * deassert the NOR chip select (PB8, left low by the previous job) and start it. */
void fn_080028c4(void)
{
    if (HSPI2->State != HAL_SPI_STATE_READY)
        return;
    if (!fn_08006c44(RECT_QUEUE_PTR, (uint32_t *)&RECT_CURRENT))
        return;
    HAL_GPIO_WritePin(FLASH_CS_PORT, FLASH_CS_PIN, GPIO_PIN_SET);
    uint32_t addr = RECT_CURRENT.addr;
    uint32_t nbytes = RECT_CURRENT.nbytes;
    fn_0800278c(RECT_CURRENT.x, RECT_CURRENT.y, RECT_CURRENT.w, RECT_CURRENT.h, nbytes, addr,
                NOR_RD_BUF);
}

/* ARMCC's int / 256 and int % 256 of a possibly negative value, as bytes */
static inline void put_be16_signed(volatile uint8_t *p, int v)
{
    p[0] = (uint8_t)(v / 256);
    p[1] = (uint8_t)(v % 256);
}

/* fn_0800278c -- lcd_blit_from_nor(x, y, w, h, nbytes, addr, buf): set the panel window (CASET with the
 * +24 column offset, RASET, RAMWR) over the blocking path, leave CS low with D/C high, then let
 * fn_080065ac stream nbytes from NOR address addr into SPI1->DR. buf (0x20001668) is a leftover
 * read-buffer argument that this path never uses. */
void fn_0800278c(int x, int y, int w, int h, uint32_t nbytes, uint32_t addr, void *buf)
{
    volatile uint8_t *p = g_lcd_param;
    (void)buf;

    p[0] = 0;
    p[1] = (uint8_t)(x + LCD_COL_OFFSET);
    p[2] = 0;
    p[3] = (uint8_t)(x + LCD_COL_OFFSET + w - 1);
    lcd_write_cmd(LCD_CASET, p, 4);

    int y0 = (uint16_t)y;
    put_be16_signed(p, y0);
    int y1 = (uint16_t)(y0 + h - 1);
    put_be16_signed(p + 2, y1);
    lcd_write_cmd(LCD_RASET, p, 4);

    lcd_write_data(LCD_RAMWR);
    HAL_GPIO_WritePin(LCD_CS_PORT, LCD_CS_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LCD_DC_PORT, LCD_DC_PIN, GPIO_PIN_SET);
    fn_080065ac((void *)&SPI1->DR, addr, nbytes);
}

/* ---- external SPI-NOR asset flash on SPI2 --------------------------------------------------- */

/* fn_08006584 -- nor_cfg_init (clocks_init, after spi2_init): 3 address bytes, 22-bit address mask
 * (4 MB device), everything else zero. */
void fn_08006584(void)
{
    NOR_CFG.unk_14 = 0;
    NOR_CFG.unk0 = 0;
    NOR_CFG.addr_mask = NOR_ADDR_MASK;
    NOR_CFG.addr_bytes = 3;
    NOR_CFG.unk_c = 0;
}

/* fn_080065e4 -- nor_command(cmd, value, nbytes, keep_cs): CS (PB8) low, send cmd followed by the
 * low nbytes (0..3) bytes of value big-endian, as one DMA transmit/receive on hspi2; wait for the
 * handle to go READY; CS back high unless keep_cs. A HAL error hangs forever (stock `b .`). */
void fn_080065e4(uint32_t cmd, uint32_t value, uint32_t nbytes, uint32_t keep_cs)
{
    HAL_GPIO_WritePin(FLASH_CS_PORT, FLASH_CS_PIN, GPIO_PIN_RESET);
    NOR_TX_BUF[0] = (uint8_t)cmd;
    if (nbytes == 0)
        NOR_CFG.tx_len = 1;
    if (nbytes == 1) {
        NOR_TX_BUF[1] = (uint8_t)value;
        NOR_CFG.tx_len = 2;
    } else if (nbytes == 2) {
        NOR_TX_BUF[1] = (uint8_t)(value >> 8);
        NOR_TX_BUF[2] = (uint8_t)value;
        NOR_CFG.tx_len = 3;
    } else if (nbytes == 3) {
        NOR_TX_BUF[1] = (uint8_t)(value >> 16);
        NOR_TX_BUF[2] = (uint8_t)(value >> 8);
        NOR_TX_BUF[3] = (uint8_t)value;
        NOR_CFG.tx_len = 4;
    }
    uint16_t len = *(volatile uint16_t *)&NOR_CFG.tx_len;
    if (fn_08004ea8(HSPI2, NOR_TX_BUF, NOR_RX_BUF, len) != HAL_OK)
        for (;;) ;
    while (HSPI2->State != HAL_SPI_STATE_READY) ;
    if (keep_cs == 0)
        HAL_GPIO_WritePin(FLASH_CS_PORT, FLASH_CS_PIN, GPIO_PIN_SET);
}

/* fn_080065ac -- nor_read_dma(dst, addr, nbytes): READ (0x03) + 3-byte address with CS kept low, a
 * short pause, then HAL_SPI_Receive_DMA(hspi2, dst, nbytes). With dst = &SPI1->DR and the SPI2 RX
 * DMA channel configured without memory increment, the NOR contents go straight to the panel.
 * The CS stays low until the next job raises it. A HAL error hangs forever (stock `b .`).
 * (Stock passes delay_inner the stale r0 left by the READY poll; delay_inner ignores its argument.) */
void fn_080065ac(void *dst, uint32_t addr, uint32_t nbytes)
{
    fn_080065e4(NOR_CMD_READ, addr, NOR_CFG.addr_bytes, 1);
    delay_inner(1);
    if (fn_08004b38(HSPI2, dst, (uint16_t)nbytes) != HAL_OK)
        for (;;) ;
}

/* ---- panel bring-up -------------------------------------------------------------------------- */

/* lcd_init -- reset pulse on PB4 (high 10, low 500, high 100 delay_loop units), the NV3023-family
 * register sequence (vendor "FF A5" unlock ... "FF 00" lock) over the HAL byte path, clear the GRAM
 * (25600 zero bytes), DISPON. Written out straight like stock: with no loop register the frame is
 * 8 bytes as ARMCC's `push {r4, lr}`, so the stack byte that lcd_cmd hands to HAL_SPI_Transmit
 * (whose address the HAL leaves in hspi1->pTxBuffPtr) sits at the same address. */
void lcd_init(void)
{
    HAL_GPIO_WritePin(LCD_RST_PORT, LCD_RST_PIN, GPIO_PIN_SET);
    delay_loop(10);
    HAL_GPIO_WritePin(LCD_RST_PORT, LCD_RST_PIN, GPIO_PIN_RESET);
    delay_loop(500);
    HAL_GPIO_WritePin(LCD_RST_PORT, LCD_RST_PIN, GPIO_PIN_SET);
    delay_loop(100);

    lcd_cmd(0x28);                                  /* DISPOFF */
    lcd_cmd(0xFF); lcd_data(0xA5);                  /* vendor unlock */
    lcd_cmd(0x3A); lcd_data(0x65);                  /* COLMOD: 16 bpp */
    lcd_cmd(0x51); lcd_data(0x14);
    lcd_cmd(0x52); lcd_data(0x10);
    lcd_cmd(0x53); lcd_data(0x10);
    lcd_cmd(0x62); lcd_data(0x10);
    lcd_cmd(0x86); lcd_data(0x00);
    lcd_cmd(0x87); lcd_data(0x1A);
    lcd_cmd(0x88); lcd_data(0x0E);
    lcd_cmd(0x89); lcd_data(0x18);
    lcd_cmd(0x61); lcd_data(0x10);
    lcd_cmd(0x93); lcd_data(0x12);
    lcd_cmd(0x94); lcd_data(0x10);
    lcd_cmd(0x95); lcd_data(0x10);
    lcd_cmd(0x96); lcd_data(0x0E);
    lcd_cmd(0xB2); lcd_data(0x0F);
    lcd_cmd(0xB4); lcd_data(0x60);
    lcd_cmd(0x91); lcd_data(0x10);
    lcd_cmd(0xC1); lcd_data(0xF1);
    lcd_cmd(0xC5); lcd_data(0xF8);
    lcd_cmd(0xB5); lcd_data(0x00);
    lcd_cmd(0xC3); lcd_data(0x11);
    lcd_cmd(0x83); lcd_data(0x13);
    /* 32 RGB565 pixels written off-glass at column 132, rows 0..31 (purpose unknown) */
    lcd_cmd(0x2A); lcd_data(0x00); lcd_data(0x84); lcd_data(0x00); lcd_data(0x84);   /* CASET 132..132 */
    lcd_cmd(0x2B); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x1F);   /* RASET 0..31 */
    lcd_cmd(0x2C);                                                                   /* RAMWR */
    lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00);
    lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x11);
    lcd_data(0x00); lcd_data(0x0B); lcd_data(0x00); lcd_data(0x18); lcd_data(0x00); lcd_data(0x05);
    lcd_data(0x00); lcd_data(0x0D); lcd_data(0x00); lcd_data(0x0E); lcd_data(0x00); lcd_data(0x0A);
    lcd_data(0x00); lcd_data(0x1E); lcd_data(0x00); lcd_data(0x18); lcd_data(0x00); lcd_data(0x1A);
    lcd_data(0x00); lcd_data(0x1E); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00);
    lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00);
    lcd_data(0x00); lcd_data(0x0E); lcd_data(0x00); lcd_data(0x06); lcd_data(0x00); lcd_data(0x13);
    lcd_data(0x00); lcd_data(0x01); lcd_data(0x00); lcd_data(0x06); lcd_data(0x00); lcd_data(0x09);
    lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x15); lcd_data(0x00); lcd_data(0x10);
    lcd_data(0x00); lcd_data(0x0E); lcd_data(0x00); lcd_data(0x1A);
    lcd_cmd(0xFF); lcd_data(0x00);                  /* lock */
    lcd_cmd(0x11);                                  /* SLPOUT */
    delay_loop(100);
    lcd_cmd(0x21);                                  /* INVON */
    lcd_cmd(0x36); lcd_data(0x00);                  /* MADCTL */

    lcd_clear(0, 0, 80, 160);
    lcd_cmd(0x29);                      /* DISPON */
    delay_loop(10);
}

/* lcd_clear -- lcd_clear(x, y, w, h): set the window like fn_0800278c, then stream a fixed
 * 160 x 160 = 25600 zero bytes (the whole 80x160x2 GRAM, whatever w/h say) over the blocking path.
 * Only lcd_init calls it, with (0, 0, 80, 160). */
void lcd_clear(int x, int y, int w, int h)
{
    volatile uint8_t *p = g_lcd_param;

    p[0] = 0;
    p[1] = (uint8_t)(x + LCD_COL_OFFSET);
    p[2] = 0;
    p[3] = (uint8_t)(x + LCD_COL_OFFSET + w - 1);
    lcd_write_cmd(LCD_CASET, p, 4);

    put_be16_signed(p, y);
    put_be16_signed(p + 2, y + h - 1);
    lcd_write_cmd(LCD_RASET, p, 4);

    lcd_write_data(LCD_RAMWR);
    HAL_GPIO_WritePin(LCD_CS_PORT, LCD_CS_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LCD_DC_PORT, LCD_DC_PIN, GPIO_PIN_SET);
    __asm__ volatile ("nop; nop");

    for (int row = LCD_CLEAR_ROWS; row > 0; row--) {
        for (int col = LCD_CLEAR_COLS; col > 0; col--) {
            spi_send(SPI1, 0);
            __asm__ volatile ("nop; nop");
            while (spi_txe(SPI1) == 0) ;
        }
    }
    HAL_GPIO_WritePin(LCD_CS_PORT, LCD_CS_PIN, GPIO_PIN_SET);
}

/* ---- glyph drawing (all through fill_rect, sprites live in the NOR) ------------------------- */

/* draw_icon -- draw_icon(x, y, pct, flag): five 10x13 bars at a 14 px pitch. flag 1: the first
 * pct/20 bars are lit with the sprite that belongs to this row (y 53 or y 134; any other row
 * draws nothing for lit bars), the rest black (address 0). flag 0: all five black. */
void draw_icon(int x, int y, int pct, int flag)
{
    uint8_t lit = (uint8_t)(pct / 20);
    if (flag == 1) {
        for (uint8_t i = 0; i < 5; i++) {
            if ((int)lit > (int)i) {
                if (y == 0x35)
                    fill_rect((uint16_t)(x + 14 * i), y, 10, 13, ASSET_BAR_Y53);
                else if (y == 0x86)
                    fill_rect((uint16_t)(x + 14 * i), y, 10, 13, ASSET_BAR_Y134);
            } else {
                fill_rect((uint16_t)(x + 14 * i), y, 10, 13, 0);
            }
        }
    } else if (flag == 0) {
        for (uint8_t i = 0; i < 5; i++)
            fill_rect((uint16_t)(x + 14 * i), y, 10, 13, 0);
    }
}

/* address of big (10x14) digit d, d as the stock keeps it (a byte) */
static inline uint32_t bigdigit(uint32_t d)
{
    return d * ASSET_BIGDIGIT_STEP + ASSET_BIGDIGIT_0;
}

/* draw_digit -- draw_digit(x, y, value, flag): a right-aligned three-cell number in 10x14 glyphs
 * at x, x+10, x+20 (black cell = address 0). flag 1: >= 100 shows "100", < 10 one digit, else
 * two. flag != 1: the three cells and a 16x14 cell at x+34 are blacked. */
void draw_digit(int x, int y, int value, int flag)
{
    if (flag == 1) {
        if (value >= 100) {
            fill_rect((uint16_t)x, y, 10, 14, bigdigit(1));
            fill_rect((uint16_t)(x + 10), y, 10, 14, bigdigit(0));
            fill_rect((uint16_t)(x + 20), y, 10, 14, bigdigit(0));
        } else if (value < 10) {
            fill_rect((uint16_t)x, y, 10, 14, 0);
            fill_rect((uint16_t)(x + 10), y, 10, 14, 0);
            fill_rect((uint16_t)(x + 20), y, 10, 14, bigdigit((uint32_t)value));
        } else {
            uint8_t tens = (uint8_t)(value / 10);
            uint8_t ones = (uint8_t)(value % 10);
            fill_rect((uint16_t)x, y, 10, 14, 0);
            fill_rect((uint16_t)(x + 10), y, 10, 14, bigdigit(tens));
            fill_rect((uint16_t)(x + 20), y, 10, 14, bigdigit(ones));
        }
    } else {
        fill_rect((uint16_t)x, y, 10, 14, 0);
        fill_rect((uint16_t)(x + 10), y, 10, 14, 0);
        fill_rect((uint16_t)(x + 20), y, 10, 14, 0);
        fill_rect((uint16_t)(x + 34), y, 16, 14, 0);
    }
}

/* address of small (6x11) digit d */
static inline uint32_t digit(uint32_t d)
{
    return d * ASSET_DIGIT_STEP + ASSET_DIGIT_0;
}

/* "--" placeholder: on the y = 17 line while no pod is connected (g_flags bit 1 clear) */
static inline int no_pod_dashes(int y)
{
    return y == 0x11 && ((FW_U8(0x200001CC) >> 1) & 1) == 0;
}

static void draw_dashes(int x, int y)
{
    fill_rect((uint16_t)(x + 3), y, 6, 11, 0);
    fill_rect((uint16_t)(x + 9), y, 6, 11, ASSET_DIGIT_DASH);
    fill_rect((uint16_t)(x + 15), y, 6, 11, ASSET_DIGIT_DASH);
}

/* draw_number -- draw_number(x, y, value, flag): three 6x11 digit cells at x+3, x+9, x+15 and an
 * 11x11 suffix glyph (percent sign) at x+22. flag 1: "100" / one / two digits right-aligned;
 * on the y = 17 line with no pod connected the digits are replaced by two dash glyphs. flag 0:
 * all four cells black. Anything else: nothing. */
void draw_number(int x, int y, int value, int flag)
{
    if (flag == 1) {
        if (value >= 100) {
            if (no_pod_dashes(y)) {
                draw_dashes(x, y);
            } else {
                fill_rect((uint16_t)(x + 3), y, 6, 11, digit(1));
                fill_rect((uint16_t)(x + 9), y, 6, 11, digit(0));
                fill_rect((uint16_t)(x + 15), y, 6, 11, digit(0));
            }
        } else if (value < 10) {
            if (no_pod_dashes(y)) {
                draw_dashes(x, y);
            } else {
                fill_rect((uint16_t)(x + 3), y, 6, 11, 0);
                fill_rect((uint16_t)(x + 9), y, 6, 11, 0);
                fill_rect((uint16_t)(x + 15), y, 6, 11, digit((uint32_t)value));
            }
        } else {
            uint8_t tens = (uint8_t)(value / 10);
            uint8_t ones = (uint8_t)(value % 10);
            if (no_pod_dashes(y)) {
                draw_dashes(x, y);
            } else {
                fill_rect((uint16_t)(x + 3), y, 6, 11, 0);
                fill_rect((uint16_t)(x + 9), y, 6, 11, digit(tens));
                fill_rect((uint16_t)(x + 15), y, 6, 11, digit(ones));
            }
        }
        fill_rect((uint16_t)(x + 22), y, 11, 11, ASSET_PERCENT);
    } else if (flag == 0) {
        fill_rect((uint16_t)(x + 3), y, 6, 11, 0);
        fill_rect((uint16_t)(x + 9), y, 6, 11, 0);
        fill_rect((uint16_t)(x + 15), y, 6, 11, 0);
        fill_rect((uint16_t)(x + 22), y, 11, 11, 0);
    }
}

/* fn_08002840 -- draw_mode_banner(unused): clear g_last_asset_addr, then for user mode 1/2/3 queue
 * the 80x132 banner at (0, 28) from NOR 0x1B1438 / 0x198438 / 0x1CA438, and finally push the
 * scratch descriptor once more (the banner twice, or a stale rect for other modes -- stock quirk).
 * The argument is ignored. */
void fn_08002840(uint32_t unused)
{
    (void)unused;
    g_last_asset_addr = 0;
    if (g_mode == 1)
        fill_rect(0, 0x1C, 0x50, 0x84, 0x001B1438);
    if (g_mode == 2)
        fill_rect(0, 0x1C, 0x50, 0x84, 0x00198438);
    if (g_mode == 3)
        fill_rect(0, 0x1C, 0x50, 0x84, 0x001CA438);
    lcd_fill_dma(RECT_QUEUE_PTR, RECT_SCRATCH_W[0], RECT_SCRATCH_W[1], RECT_SCRATCH_W[2],
                 RECT_SCRATCH_W[3]);
}

/* ---- backlight and bus set-up ---------------------------------------------------------------- */

/* bl_on -- PA4 as push-pull output (medium speed) and high: backlight / panel supply on. */
void bl_on(void)
{
    GPIO_InitTypeDef init;
    init.Pin = LCD_BL_PIN;
    init.Mode = GPIO_MODE_OUTPUT_PP;
    init.Pull = GPIO_NOPULL;
    init.Speed = 2;
    init.Alternate = 0;                 /* stock leaves this uninitialised; unused for an output */
    HAL_GPIO_Init(LCD_BL_PORT, &init);
    HAL_GPIO_WritePin(LCD_BL_PORT, LCD_BL_PIN, GPIO_PIN_SET);
}

/* common SPI master set-up: 8 bit, mode 0, software NSS, MSB first */
static void spi_handle_setup(volatile spi_handle_t *h, SPI_TypeDef *inst, uint32_t prescaler)
{
    h->Instance = inst;
    h->BaudRatePrescaler = prescaler;
    h->Direction = 0;
    h->CLKPolarity = 0;
    h->CLKPhase = 0;
    h->DataSize = SPI_DATASIZE_8BIT;
    h->FirstBit = 0;
    h->NSS = SPI_NSS_SOFT;
    h->Mode = SPI_MODE_MASTER;
}

/* spi1_init -- MX_SPI1_Init: SPI1 + GPIOA + SYSCFG + DMA1 clocks (each with the HAL's dummy read-back),
 * hspi1 = master /2, DeInit + Init, then SPE set by hand (the blocking path writes DR directly). */
void spi1_init(void)
{
    fn_08005b24(1u << 12);                              /* RCC_APBENR2_SPI1EN */
    RCC->IOPENR |= 1u;                                  /* GPIOA */
    (void)(RCC->IOPENR & 1u);
    fn_08005b24(1u);                                    /* RCC_APBENR2_SYSCFGEN */
    RCC->AHBENR |= 1u;                                  /* DMA1 */
    (void)(RCC->AHBENR & 1u);
    spi_handle_setup(HSPI1, SPI1, SPI_BAUD_DIV2);
    HAL_SPI_DeInit(hspi1);
    HAL_SPI_Init(hspi1);
    SPI1->CR1 |= SPI_CR1_SPE;
}

/* spi2_init -- MX_SPI2_Init: hspi2 = master /4 on SPI2, DeInit + Init (clocks, pins PB6/PB7/PF0,
 * CS PB8 and the two DMA channels are set up by HAL_SPI_MspInit). */
void spi2_init(void)
{
    spi_handle_setup(HSPI2, SPI2, SPI_BAUD_DIV4);
    HAL_SPI_DeInit((void *)HSPI2);
    HAL_SPI_Init((void *)HSPI2);
}
