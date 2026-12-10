/* REPLACES: adc_init adc_calibrate fn_0800067c battery_read batt_sample_task batt_pct_from_mv batt_gauge_update fn_08002104 HAL_ADC_ConvCpltCallback nvm_find_latest nvm_load nvm_write nvm_format nvm_program_page fn_080006ba fn_0800070c fn_0800073c fn_0800075e iwdg_init reset_cause_capture */
/*
 * power.c -- ADC bring-up and self-calibration, battery voltage and gauge, the NVM record store,
 * the independent watchdog and the reset-cause capture.
 *
 * Battery voltage
 *   The cell goes through a divider to an ADC input; mV = raw * 6000 / 4096 (6000 mV full scale).
 *   battery_read() averages the EVEN half-words of the 12-entry DMA ring. The scan is BACKWARD
 *   (CFGR1.SCANDIR), so the first conversion of every pair is ch9 (PB1): even = ch9, odd = ch5
 *   (PA5). The analog watchdog is also armed on ch9 (copied from the vendor template, callback is
 *   a stub).
 *
 * Gauge (batt_gauge_update, from ui_home / ui_state7)
 *   g_batt_pct16 (0..100) is the displayed/persisted percentage. Two accumulators driven by
 *   session_task/ui_state1 (discharge: +4..+6 per tick while the pod draws; charge: +5 per tick
 *   while charging) are compared with two periods; each time one exceeds its period, the period is
 *   subtracted and the percentage steps by one, the NVM record is re-read and re-written if the
 *   stored pct differs. The periods are then re-chosen from the gap between the gauge and the
 *   ladder percentage of the measured voltage (hysteresis table in tools/notes_power.md).
 *
 * NVM (0x0800D000..0x0800FFFF, 3 flash sectors)
 *   slot 0 = header {0x12344321, 0x0800D080}; slots 1..93 (128 B each) hold at most ONE valid
 *   32 B record {0x55AA55AA, pct, mode, inc_acc, dec_acc, slot, reason, 0x12345678}. nvm_write
 *   erases the current slot, bumps the slot index (93 -> 1), programs the next slot and verifies
 *   the first word. nvm_find_latest (boot) formats the store when the header is wrong, otherwise
 *   loads the first record found. nvm_load also keeps a copy of the record at 0x200010D0, which
 *   app_main checks after an IWDG reset (warm restart from SRAM).
 */
#define FW_NO_APP_PROTOS
#include "fw.h"
#include "power.h"

/* ============================================================================================
 * ADC
 * ========================================================================================== */

/* 08000240: adc_init (from clocks_init). Resets and clocks ADC1, sets the calibration sample
 * time, runs adc_calibrate() and repeats everything while CCSR still says CALFAIL or CALON.
 * Then: PCLK/8, 12-bit, backward scan, EOC on sequence end, auto-wait, continuous, software
 * start, circular DMA, 239.5-cycle common sampling; ADC IRQ 12; AWD single channel 9, HT 0x6DB,
 * interrupt on; channels 5 and 9 with 71.5-cycle sampling; DMA of 12 half-words into g_adc_buf. */
void adc_init(void)
{
    adc_awd_conf_t awd;
    volatile uint32_t tmp;

    __aeabi_memclr(&awd, sizeof awd);       /* as stock */
    do {
        RCC->APBRSTR2 |= RCC_APBRSTR2_ADCRST;
        RCC->APBRSTR2 &= ~RCC_APBRSTR2_ADCRST;
        RCC->APBENR2 |= RCC_APBENR2_ADCEN;
        tmp = RCC->APBENR2 & RCC_APBENR2_ADCEN;
        (void)tmp;

        hadc_.Instance = ADC1;
        ADC1->CCSR &= ~ADC_CCSR_CALSMP_0;                   /* calibration sample time = 2 */
        ADC1->CCSR |= ADC_CCSR_CALSMP_1;
        if (adc_calibrate(hadc) != 0)
            Error_Handler();
    } while ((ADC1->CCSR & ADC_CCSR_CALFAIL) == ADC_CCSR_CALFAIL ||
             (ADC1->CCSR & ADC_CCSR_CALON) == ADC_CCSR_CALON);

    hadc_.Instance              = ADC1;
    hadc_.ClockPrescaler        = ADC_CLOCK_SYNC_PCLK_DIV8;
    hadc_.Resolution            = 0;                        /* 12 bit */
    hadc_.DataAlign             = 0;                        /* right */
    hadc_.ScanConvMode          = ADC_SCAN_BACKWARD;
    hadc_.EOCSelection          = ADC_EOC_SEQ_CONV;
    hadc_.LowPowerAutoWait      = 1;
    hadc_.ContinuousConvMode    = 1;
    hadc_.DiscontinuousConvMode = 0;
    hadc_.ExternalTrigConv      = ADC_SOFTWARE_START;
    hadc_.ExternalTrigConvEdge  = 0;
    hadc_.DMAContinuousRequests = 1;
    hadc_.Overrun               = 0;                        /* data preserved */
    hadc_.SamplingTimeCommon    = ADC_SAMPLETIME_239CYCLES5;
    if (HAL_ADC_Init(hadc) != HAL_OK)
        Error_Handler();

    HAL_NVIC_SetPriority(ADC_COMP_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(ADC_COMP_IRQn);

    awd.WatchdogMode  = ADC_AWD_SINGLE_REG;
    awd.HighThreshold = ADC_AWD_HIGH_THRESHOLD;
    awd.LowThreshold  = 0;
    awd.ITMode        = 1;
    awd.Channel       = ADC_CH_PB1;
    if (HAL_ADC_AnalogWDGConfig(hadc, &awd) != HAL_OK)
        Error_Handler();

    adc_chconf.SamplingTime = ADC_SAMPLETIME_71CYCLES5;
    adc_chconf.Rank         = ADC_RANK_CHANNEL_NUMBER;
    adc_chconf.Channel      = ADC_CH_PA5;
    if (HAL_ADC_ConfigChannel(hadc, (void *)&adc_chconf) != HAL_OK)
        Error_Handler();

    adc_chconf.SamplingTime = ADC_SAMPLETIME_71CYCLES5;
    adc_chconf.Rank         = ADC_RANK_CHANNEL_NUMBER;
    adc_chconf.Channel      = ADC_CH_PB1;
    if (HAL_ADC_ConfigChannel(hadc, (void *)&adc_chconf) != HAL_OK)
        Error_Handler();

    if (HAL_ADC_Start_DMA(hadc, (uint32_t *)g_adc_buf, ADC_DMA_SAMPLES) != HAL_OK)
        Error_Handler();
}

/* 08002B3C: adc_calibrate(hadc). Runs the HAL calibration 5 times, collecting the result
 * register (+0x48) each time; returns 1 as soon as one run fails. The five results, shifted
 * left by 9, are sorted and the median (shifted back arithmetically) is written to +0x50;
 * +0x54 is loaded from +0x4C and CCSR bit 15 is set. Returns 0. */
uint32_t adc_calibrate(void *h)
{
    int32_t  scaled[ADC_CAL_RUNS];
    uint32_t raw[ADC_CAL_RUNS];

    for (int i = 0; i < ADC_CAL_RUNS; i++) {
        if (HAL_ADCEx_Calibration_Start(h) != HAL_OK)
            return 1;
        raw[i]    = ADC_REG(ADC_CALR_RESULT_OFF);
        scaled[i] = (int32_t)(raw[i] << 9);
    }
    fn_0800067c(scaled, ADC_CAL_RUNS);
    ADC_REG(ADC_CALR_50_OFF)  = (uint32_t)(scaled[2] >> 9);
    ADC_REG(ADC_CALR_54_OFF)  = ADC_REG(ADC_CALR_4C_OFF);
    ADC_REG(ADC_CCSR_OFF)    |= ADC_CCSR_BIT15;
    return 0;
}

/* 0800067C: in-place selection sort of n signed words, ascending (used on the 5 calibration
 * results to pick the median). */
void fn_0800067c(int32_t *a, int n)
{
    for (int i = 0; i < n; i++) {
        int32_t min = a[i];
        int mi = i;
        for (int j = i + 1; j < n; j++) {
            if (a[j] < min) {
                min = a[j];
                mi = j;
            }
        }
        a[mi] = a[i];
        a[i]  = min;
    }
}

/* 08002D2C: HAL_ADC_ConvCpltCallback (from the DMA transfer-complete path and the ADC IRQ).
 * Copies one half-word of the DMA ring into a word array, bumps a completion counter and the
 * copy index (0..7). Nothing reads the copy. */
void HAL_ADC_ConvCpltCallback(void *h)
{
    g_adc_copy32[g_adc_copy_idx] = g_adc_buf[g_adc_copy_idx];
    g_adc_cplt_count = (uint8_t)(g_adc_cplt_count + 1);
    g_adc_copy_idx   = (uint8_t)(g_adc_copy_idx + 1);
    if (g_adc_copy_idx > 7)
        g_adc_copy_idx = 0;
}

/* ============================================================================================
 * Battery
 * ========================================================================================== */

/* 08008BBC: battery_read -- mean of the four even DMA entries (ch9, see the file header); a mean
 * above 4095 returns the previous averaged value g_batt_mv_avg instead; otherwise the raw mean is
 * kept in g_batt_raw_avg and converted: mV = raw * 6000 >> 12. */
uint32_t battery_read(void)
{
    uint32_t sum = 0;

    for (uint8_t i = 0; i < 4; i++)
        sum += g_adc_buf[2 * i];
    sum >>= 2;
    if (sum > ADC_FULLSCALE)
        return g_batt_mv_avg;
    g_batt_raw_avg = sum;
    return (g_batt_raw_avg * ADC_MV_FULLSCALE) >> 12;
}

/* 08000CF8: batt_pct_from_mv -- percentage in 5 % steps from the charging ladder at 0x080091A0:
 * 5 * (number of the first 20 entries below v), where v = mv + 50 (as u16) when g_charge_state
 * is 0 and the plain (signed 32-bit) argument otherwise. 0 at <= 3570 mV, 100 at > 4270 mV. */
uint32_t batt_pct_from_mv(uint32_t mv)
{
    int32_t  v = (int32_t)mv;
    uint32_t i = 0;

    if (g_charge_state == 0)
        v = (uint16_t)(mv + BATT_LADDER_OFFSET_MV);
    while ((int32_t)batt_mv_ladder[i] < v) {
        i = (uint8_t)(i + 1);
        if (i >= BATT_LADDER_STEPS)
            break;
    }
    return (uint8_t)(i * 5);
}

/* 0800099C: batt_sample_task (app_main, boot). Blocking initial gauge measurement with the
 * watchdog kicked around it: waits for TIM16 to count 200 ticks (800 ms) of settling, then on
 * every even tick takes battery_read() until 18 samples or 110 ticks (440 ms); drops the
 * minimum and maximum, divides the rest by 16 and sets both g_batt_pct_meas and the gauge
 * g_batt_pct16 from the ladder. */
void batt_sample_task(void)
{
    g_batt_sampler.settle = 0;
    HAL_IWDG_Refresh(hiwdg);
    while (g_batt_sampler.settle < BATT_SAMPLE_SETTLE_TICKS)
        ;
    g_batt_sampler.settle = BATT_SAMPLE_SETTLE_TICKS;
    HAL_IWDG_Refresh(hiwdg);

    while (g_batt_sampler.tick < BATT_SAMPLE_WINDOW_TICKS) {
        if ((g_batt_sampler.tick % 2) != 0)
            continue;
        g_batt_sampler.count = (uint16_t)(g_batt_sampler.count + 1);
        g_batt_sampler.last  = (uint16_t)battery_read();
        if (g_batt_sampler.count == 1) {
            g_batt_sampler.max = g_batt_sampler.last;
            g_batt_sampler.min = g_batt_sampler.last;
        } else {
            if (g_batt_sampler.min > g_batt_sampler.last)
                g_batt_sampler.min = g_batt_sampler.last;
            if (g_batt_sampler.max < g_batt_sampler.last)
                g_batt_sampler.max = g_batt_sampler.last;
        }
        g_batt_sampler.sum = g_batt_sampler.sum + g_batt_sampler.last;
        if (g_batt_sampler.count >= BATT_SAMPLE_COUNT)
            break;
    }

    HAL_IWDG_Refresh(hiwdg);
    g_batt_sampler.sum = g_batt_sampler.sum - g_batt_sampler.min - g_batt_sampler.max;
    g_batt_sampler.sum = g_batt_sampler.sum >> 4;
    g_batt_pct_meas = (uint16_t)batt_pct_from_mv((uint16_t)g_batt_sampler.sum);
    g_batt_pct16    = g_batt_pct_meas;
}

/* 08001F18: batt_gauge_update (ui_home, ui_state7). See the file header. The discharge period
 * table is lowered by 3000 (5000 below 30 %) so the gauge falls faster when the ladder says it
 * should. The first (>= +25) case is dead: the >= +20 case right after it overwrites both. */
void batt_gauge_update(void)
{
    uint32_t bias = 3000;
    uint32_t meas;
    int pct;

    if (g_batt_pct16 < 30)
        bias = 5000;

    if (g_gauge_dec_acc >= g_gauge_dec_period) {
        g_gauge_dec_acc = g_gauge_dec_acc - g_gauge_dec_period;
        if (g_batt_pct16 > 0)
            g_batt_pct16 = (uint16_t)(g_batt_pct16 - 1);
        nvm_load((const uint32_t *)g_nvm_slot);
        if (g_nvm_pct != g_batt_pct16)
            nvm_write();
    }
    if (g_gauge_inc_acc >= g_gauge_inc_period) {
        g_gauge_inc_acc = g_gauge_inc_acc - g_gauge_inc_period;
        if (g_batt_pct16 < 100)
            g_batt_pct16 = (uint16_t)(g_batt_pct16 + 1);
        nvm_load((const uint32_t *)g_nvm_slot);
        if (g_nvm_pct != g_batt_pct16)
            nvm_write();
    }

    g_batt_pct_meas = (uint16_t)batt_pct_from_mv((uint16_t)g_batt_mv_avg);
    pct  = g_batt_pct16;
    meas = g_batt_pct_meas;

    if (pct >= (int)meas + 25) {                    /* dead: overwritten by the next case */
        g_gauge_dec_period = 33000;
        g_gauge_inc_period = 320000;
    }
    if (pct >= (int)meas + 20) {
        g_gauge_dec_period = 33000 - bias;
        g_gauge_inc_period = 60000;
    } else if (pct >= (int)meas + 10) {
        g_gauge_dec_period = 38000 - bias;
        g_gauge_inc_period = 45000;
    } else if (pct >= (int)meas + 5) {
        g_gauge_dec_period = 43000 - bias;
        g_gauge_inc_period = 35000;
    } else if ((int)meas >= pct + 20) {
        g_gauge_dec_period = 43000 - bias;
        g_gauge_inc_period = 10000;
    } else if ((int)meas >= pct + 10) {
        g_gauge_dec_period = 38000 - bias;
        g_gauge_inc_period = 15000;
    } else if ((int)meas >= pct + 5) {
        g_gauge_dec_period = 33000 - bias;
        g_gauge_inc_period = 20000;
    } else {
        g_gauge_dec_period = 33000 - bias;
        g_gauge_inc_period = 27000;
    }

    g_batt_pct_tens = (uint8_t)(g_batt_pct16 / 10);
}

/* 08002104: fn_08002104 (session_task) -- a second copy of the gauge logic on its own variables
 * (g_gauge2_*). Its mV input 0x200002CC is never written and its outputs are never read, so it
 * is vestigial. Step rule as batt_gauge_update (no NVM), then the periods are re-chosen only
 * while g_charge_state == 1 (charging); every "else if (state == 1)" branch is unreachable
 * (same condition as the if), so only the charge period is ever updated, plus one unconditional
 * discharge period of 15000 in the >= +5 case. */
void fn_08002104(void)
{
    uint32_t meas;
    int pct;

    if (g_gauge2_inc_acc >= g_gauge2_inc_period) {
        g_gauge2_inc_acc = g_gauge2_inc_acc - g_gauge2_inc_period;
        if (g_gauge2_pct < 100)
            g_gauge2_pct = (uint16_t)(g_gauge2_pct + 1);
    }
    if (g_gauge2_dec_acc >= g_gauge2_dec_period) {
        g_gauge2_dec_acc = g_gauge2_dec_acc - g_gauge2_dec_period;
        if (g_gauge2_pct > 0)
            g_gauge2_pct = (uint16_t)(g_gauge2_pct - 1);
    }

    g_gauge2_pct_meas = (uint16_t)batt_pct_from_mv(g_gauge2_mv);
    pct  = g_gauge2_pct;
    meas = g_gauge2_pct_meas;

    if (pct >= (int)meas + 20) {
        if (g_charge_state == 1)
            g_gauge2_inc_period = 31000;
        else if (g_charge_state == 1)                /* unreachable, as stock */
            g_gauge2_dec_period = 3100;
    } else if (pct >= (int)meas + 10) {
        if (g_charge_state == 1)
            g_gauge2_inc_period = 26000;
        else if (g_charge_state == 1)
            g_gauge2_dec_period = 26000;
    } else if (pct >= (int)meas + 5) {
        g_gauge2_dec_period = 15000;
        if (g_charge_state == 1)
            g_gauge2_inc_period = 21000;
    } else if ((int)meas >= pct + 20) {
        if (g_charge_state == 1)
            g_gauge2_inc_period = 21000;
        else if (g_charge_state == 1)
            g_gauge2_dec_period = 21000;
    } else if ((int)meas >= pct + 10) {
        if (g_charge_state == 1)
            g_gauge2_inc_period = 26000;
        else if (g_charge_state == 1)
            g_gauge2_dec_period = 26000;
    } else if ((int)meas >= pct + 5) {
        if (g_charge_state == 1)
            g_gauge2_inc_period = 31000;
        else if (g_charge_state == 1)
            g_gauge2_dec_period = 31000;
    } else {
        if (g_charge_state == 1)
            g_gauge2_inc_period = 32000;
        else if (g_charge_state == 1)
            g_gauge2_dec_period = 32000;
    }
}

/* ============================================================================================
 * NVM record store
 * ========================================================================================== */

/* 080006BA: erase one 128 B flash page (Error_Handler on HAL failure). */
void fn_080006ba(uint32_t page_addr)
{
    flash_erase_t erase;
    uint32_t page_error = 0;

    erase.TypeErase   = FLASH_TYPEERASE_PAGE;
    erase.PageAddress = page_addr;
    erase.NbPages     = 1;
    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK)
        Error_Handler();
}

/* 0800070C: erase the whole store: 3 sectors (4 KB each) from 0x0800D000. */
void fn_0800070c(void)
{
    flash_erase_t erase;
    uint32_t page_error = 0;

    erase.TypeErase     = FLASH_TYPEERASE_SECTOR;
    erase.SectorAddress = NVM_BASE;
    erase.NbSectors     = 3;
    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK)
        Error_Handler();
}

/* 0800073C: blank check of 12 KB from base: every word must read 0xFFFFFFFF, else Error_Handler. */
void fn_0800073c(const uint32_t *base)
{
    for (uint32_t off = 0; off < NVM_SIZE; off += 4)
        if (base[off / 4] != 0xFFFFFFFFu)
            Error_Handler();
}

/* 0800075E: "verify": compares only the first word of a and b (the loop bound is 4 bytes with a
 * 4-byte step), Error_Handler on mismatch. */
void fn_0800075e(const uint32_t *a, const uint32_t *b)
{
    for (uint32_t off = 0; off < 4; off += 4)
        if (a[off >> 2] != *(const uint32_t *)((const uint8_t *)b + off))
            Error_Handler();
}

/* 080006E2: nvm_program_page(src, dst) -- program one 128 B page at flash address dst from the
 * RAM image src, retrying until the HAL reports success. (The loop is written for a 4-byte
 * length with a 128-byte stride, so it runs once.) */
void nvm_program_page(const uint32_t *src, uint32_t dst)
{
    uint32_t a = dst;
    const uint32_t *s = src;

    while (a < dst + 4) {
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_PAGE, a, (uint32_t *)s) == HAL_OK) {
            a += NVM_SLOT_SIZE;
            s += NVM_SLOT_SIZE / 4;
        }
    }
}

/* 08006AB8: nvm_load(rec) -- copies the 8 record words to g_nvm_rd_image (0x200010D0..), then if
 * magic and trailer match loads the RAM fields: pct clamped to 100, mode (>= 4 -> 1), and the
 * two accumulators, slot index and reason as they are. Returns 1 if valid, 0 otherwise. */
uint32_t nvm_load(const uint32_t *rec)
{
    for (int i = 0; i < 8; i++)
        g_nvm_rd_image[i] = rec[i];

    if (g_nvm_rd_image[0] != NVM_REC_MAGIC)
        return 0;
    if (g_nvm_rd_image[7] != NVM_REC_TRAILER)
        return 0;

    if (g_nvm_rd_image[1] < NVM_PCT_MAX)
        g_nvm_pct = g_nvm_rd_image[1];
    else
        g_nvm_pct = NVM_PCT_MAX;
    if (g_nvm_rd_image[2] < NVM_MODE_MAX + 1)
        g_nvm_mode = g_nvm_rd_image[2];
    else
        g_nvm_mode = NVM_MODE_DEFAULT;
    g_nvm_f3 = g_nvm_rd_image[3];
    g_nvm_f4 = g_nvm_rd_image[4];
    g_nvm_f5 = g_nvm_rd_image[5];
    g_nvm_f6 = g_nvm_rd_image[6];
    return 1;
}

/* 080069A0: nvm_write -- erase the current slot, advance the slot index (1..93, wrapping to 1),
 * build the record from the live variables and program + verify it in the new slot. */
void nvm_write(void)
{
    HAL_FLASH_Unlock();
    fn_080006ba(g_nvm_slot);
    HAL_FLASH_Lock();

    if (g_nvm_slot_idx < NVM_LAST_SLOT)
        g_nvm_slot_idx = g_nvm_slot_idx + 1;
    else
        g_nvm_slot_idx = 1;
    g_nvm_slot = NVM_BASE + (g_nvm_slot_idx << 7);

    g_nvm_wr_image[0] = NVM_REC_MAGIC;
    g_nvm_wr_image[1] = g_batt_pct16;
    g_nvm_wr_image[2] = g_mode;
    g_nvm_wr_image[3] = g_gauge_inc_acc;
    g_nvm_wr_image[4] = g_gauge_dec_acc;
    g_nvm_wr_image[5] = g_nvm_slot_idx;
    if (g_hold_ctr >= NVM_HOLD_SLEEP || g_idle_ctr >= NVM_IDLE_SLEEP_TICKS)
        g_nvm_wr_image[6] = NVM_REASON_SLEEP;
    else
        g_nvm_wr_image[6] = NVM_REASON_NORMAL;
    g_nvm_wr_image[7] = NVM_REC_TRAILER;

    HAL_FLASH_Unlock();
    fn_080006ba(g_nvm_slot);
    nvm_program_page((const uint32_t *)g_nvm_wr_image, g_nvm_slot);
    HAL_FLASH_Lock();
    fn_0800075e((const uint32_t *)g_nvm_wr_image, (const uint32_t *)g_nvm_slot);
}

/* 08006A88: nvm_format -- erase the 3 sectors, blank-check them, program the header page from
 * g_nvm_hdr_image {0x12344321, 0x0800D080} and verify its first word. */
void nvm_format(void)
{
    HAL_FLASH_Unlock();
    fn_0800070c();
    fn_0800073c((const uint32_t *)NVM_BASE);
    nvm_program_page((const uint32_t *)g_nvm_hdr_image, NVM_BASE);
    HAL_FLASH_Lock();
    fn_0800075e((const uint32_t *)g_nvm_hdr_image, (const uint32_t *)NVM_BASE);
}

/* 08006B6C: nvm_find_latest (boot). Header magic wrong -> set the header image's second word
 * and format. Otherwise scan slots 1..93 for the first record magic, point g_nvm_slot at it
 * (left unchanged if none is found) and nvm_load() it. */
void nvm_find_latest(void)
{
    uint8_t i;

    g_nvm_hdr_magic_rd = *(const volatile uint32_t *)NVM_BASE;
    if (g_nvm_hdr_magic_rd != NVM_HDR_MAGIC) {
        g_nvm_hdr_image[1] = NVM_BASE + NVM_SLOT_SIZE;
        nvm_format();
        return;
    }
    for (i = 1; i < NVM_SLOTS; i++) {
        g_nvm_slot_magic_rd = *(const volatile uint32_t *)(NVM_BASE + ((uint32_t)i << 7));
        if (g_nvm_slot_magic_rd == NVM_REC_MAGIC) {
            g_nvm_slot = NVM_BASE + ((uint32_t)i << 7);
            break;
        }
    }
    nvm_load((const uint32_t *)g_nvm_slot);
}

/* ============================================================================================
 * IWDG, reset cause
 * ========================================================================================== */

/* 08005A58: iwdg_init -- LSI / 32, reload 4000 -> about 3.9 s. */
void iwdg_init(void)
{
    hiwdg_.Instance  = IWDG;
    hiwdg_.Prescaler = IWDG_PRESCALER_32;
    hiwdg_.Reload    = IWDG_RELOAD;
    if (HAL_IWDG_Init(hiwdg) != HAL_OK)
        Error_Handler();
}

/* 0800291C: reset_cause_capture -- keep the RCC_CSR reset flags (bits 31..24) in g_reset_flags
 * and clear them (RMVF). app_main tests bit 29 (IWDGRSTF) for the warm restart. */
void reset_cause_capture(void)
{
    g_reset_flags = RCC->CSR & 0xFF000000u;
    RCC->CSR |= RCC_CSR_RMVF;
}
