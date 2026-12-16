/* REPLACES: adc_init adc_conv_done adc_median4 HAL_ADC_ConvCpltCallback HAL_ADC_MspInit gauge_tick charge_poll draw_in_progress cfg_blank_check cfg_erase_page cfg_program cfg_verify cfg_save cfg_load */

/*
 * power.c -- battery measurement, battery-% gauge, charger detect and the config page.
 *
 * Battery voltage
 *   The pod has no battery divider: the MCU runs straight off the cell, and VDD is measured by
 *   converting the internal 1.2 V reference (ADC channel 12) against VDD:
 *       raw = 1.2 V * 4095 / VDD   ->   VDD[mV] = 1200 * 4095 / raw = 4914000 / raw
 *   The ADC scans channels 12, 7 (PA7) and 0 (PA0) backwards in continuous mode; DMA1 ch1
 *   copies 4 rounds of [Vref, PA7, PA0] into g_adc_dma (circular). Every full buffer the HAL
 *   calls HAL_ADC_ConvCpltCallback -> adc_conv_done(), which snapshots the buffer, takes a
 *   4-sample median of the Vref channel and stores g_batt_mv.
 *
 *   An ADC analog watchdog on the Vref channel (high threshold g_awd_high_raw) catches VDD
 *   sagging under load. The threshold is 4914000 / (mV - 1050), i.e. it trips when VDD falls
 *   more than 1.05 V below the voltage seen when it was last computed (gauge seed, sleep entry).
 *
 * Battery %  (gauge_tick, 1 Hz)
 *   g_batt_pct_now = batt_pct_from_mv(g_batt_mv) is the instant table value (5 % steps).
 *   g_batt_pct, the value shown to the dock and LED, is seeded from it once and afterwards only
 *   moves by 1 % at a time, driven by two time accumulators:
 *     g_gauge_dis_acc  draw time (0.1 s units, added by fire_state_machine at the end of a draw)
 *     g_gauge_chg_acc  charge time (+100 per 10 Hz charge_poll while charging)
 *   Each accumulator is compared with a step size; when exceeded the step is subtracted and the
 *   shown % goes down/up by one. The step sizes depend on how far the shown value is from the
 *   instant one, so the shown % chases the voltage reading without jumping (table below).
 *
 * Charger detect  (charge_poll, 10 Hz)
 *   PF1 low = external power. 3 low samples assert "charging", 5 high samples release it.
 *
 * Config page  (0x0800F000, one 128-byte flash page)
 *   word 0  0x55AA55AA
 *   word 1  usage counter (g_usage_counter, total draw time in 0.1 s)
 *   word 2  0x12345678
 *   word 3..31  whatever the RAM image at 0x2000028C.. held (not used on load)
 *   Written by cfg_save() on every sleep entry, read by cfg_load() at boot.
 */
#include "fw.h"

/* HAL_ADC_Init (0x080028D4) and HAL_ADC_ConfigChannel (0x08002550): names in fw.h. */
#define adc_hal_init            HAL_ADC_Init
#define adc_hal_config_channel  HAL_ADC_ConfigChannel

/* 0x08004498: SYSCFG->CFGR3 |= map. CFGR3 holds the DMA request mapping; 0 = ADC on channel 1. */
void hal_syscfg_4498(uint32_t map);
#define SYSCFG_DMA1_CH1_ADC     0u

/* ---- HAL handle layouts (Puya HAL, as laid out by ARMCC; offsets checked below) ------------- */
typedef struct {
    ADC_TypeDef *Instance;              /* 0x00 */
    uint32_t ClockPrescaler;            /* 0x04  -> CFGR2.CKMODE */
    uint32_t Resolution;                /* 0x08 */
    uint32_t DataAlign;                 /* 0x0C */
    uint32_t ScanConvMode;              /* 0x10  1 forward, 2 backward */
    uint32_t EOCSelection;              /* 0x14 */
    uint8_t  LowPowerAutoWait;          /* 0x18 */
    uint8_t  ContinuousConvMode;        /* 0x19 */
    uint8_t  DiscontinuousConvMode;     /* 0x1A */
    uint32_t ExternalTrigConv;          /* 0x1C */
    uint32_t ExternalTrigConvEdge;      /* 0x20 */
    uint8_t  DMAContinuousRequests;     /* 0x24 */
    uint32_t Overrun;                   /* 0x28 */
    uint32_t SamplingTimeCommon;        /* 0x2C */
    void    *DMA_Handle;                /* 0x30 */
    uint8_t  Lock;                      /* 0x34 */
    uint32_t State;                     /* 0x38 */
    uint32_t ErrorCode;                 /* 0x3C */
} adc_handle_t;

typedef struct {
    uint32_t Channel;                   /* 0x00 ADC_CHANNEL_n = n */
    uint32_t Rank;                      /* 0x04 */
    uint32_t SamplingTime;              /* 0x08 */
} adc_channel_conf_t;

typedef struct {
    uint32_t WatchdogMode;              /* 0x00 */
    uint32_t Channel;                   /* 0x04 */
    uint8_t  ITMode;                    /* 0x08 */
    uint32_t HighThreshold;             /* 0x0C */
    uint32_t LowThreshold;              /* 0x10 */
} adc_awd_conf_t;

typedef struct {
    DMA_Channel_TypeDef *Instance;      /* 0x00 */
    uint32_t Direction;                 /* 0x04 */
    uint32_t PeriphInc;                 /* 0x08 */
    uint32_t MemInc;                    /* 0x0C */
    uint32_t PeriphDataAlignment;       /* 0x10 */
    uint32_t MemDataAlignment;          /* 0x14 */
    uint32_t Mode;                      /* 0x18 */
    uint32_t Priority;                  /* 0x1C */
    uint8_t  Lock;                      /* 0x20 */
    uint8_t  State;                     /* 0x21 */
    void    *Parent;                    /* 0x24 */
} dma_handle_t;

typedef struct {
    uint32_t TypeErase;                 /* 0x00 */
    uint32_t PageAddress;               /* 0x04 */
    uint32_t NbPages;                   /* 0x08 */
} flash_erase_t;

_Static_assert(offsetof(adc_handle_t, ExternalTrigConv) == 0x1C, "hadc layout");
_Static_assert(offsetof(adc_handle_t, Overrun) == 0x28, "hadc layout");
_Static_assert(offsetof(adc_handle_t, DMA_Handle) == 0x30, "hadc layout");
_Static_assert(sizeof(adc_handle_t) == 0x40, "hadc layout");
_Static_assert(offsetof(adc_awd_conf_t, HighThreshold) == 0x0C, "awd layout");
_Static_assert(offsetof(dma_handle_t, Parent) == 0x24, "hdma layout");

#define hadc        (*(adc_handle_t *)FW_hadc)          /* 0x20000178 */
#define adc_chconf  (*(adc_channel_conf_t *)FW_adc_chconf)  /* 0x200001B8 */
#define hdma_adc    (*(dma_handle_t *)FW_hdma_adc)      /* 0x2000020C */

/* ---- ADC configuration values ----------------------------------------------------------- */
#define ADC_CKMODE_PCLK_DIV4        ADC_CFGR2_CKMODE_1      /* 0x20000000 */
#define ADC_RESOLUTION_12B          0u
#define ADC_DATAALIGN_RIGHT         0u
#define ADC_SCAN_BACKWARD           2u
#define ADC_EOC_SEQ_CONV            0x08u                   /* ISR.EOS */
#define ADC_SOFTWARE_START          0x1C1u
#define ADC_EXTTRIGEDGE_NONE        0u
#define ADC_OVR_DATA_PRESERVED      0u
#define ADC_SAMPLETIME_239CYCLES5   7u
#define ADC_RANK_CHANNEL_NUMBER     0x1000u
#define ADC_AWD_SINGLE_REG          0x00C00000u             /* CFGR1.AWDSGL | AWDEN */

#define ADC_CH_VREFINT              12u
#define ADC_CH_PA7                  7u
#define ADC_CH_PA0                  0u
#define ADC_DMA_ROUNDS              4u
#define ADC_DMA_SLOTS               3u                      /* [Vref, PA7, PA0] per round */
#define ADC_SLOT_VREF               0u

#define DMA1_Channel1_IRQn          9
#define ADC_COMP_IRQn               12

#define DMA_PERIPH_TO_MEMORY        0u
#define DMA_PINC_DISABLE            0u
#define DMA_MINC_ENABLE             0x80u
#define DMA_PDATAALIGN_HALFWORD     0x100u
#define DMA_MDATAALIGN_HALFWORD     0x400u
#define DMA_CIRCULAR                0x20u
#define DMA_PRIORITY_VERY_HIGH      0x3000u

#define PIN_PA0                     (1u << 0)               /* coil sense, ADC ch0 */
#define PIN_PA7                     (1u << 7)               /* coil sense, ADC ch7 */
#define PIN_PF1_CHARGE              GPIO_IDR_ID1            /* low = external power */

/* ---- battery constants ------------------------------------------------------------------ */
#define VREF_MV_X_FULLSCALE         4914000                 /* 1200 mV * 4095 counts */
#define AWD_SAG_MV                  1050                    /* watchdog trips this far below */
#define LOWBATT_TRIP_MV             2850                    /* adc_conv_done: cut-off when idle */
#define LOWBATT_SEED_MV             3600                    /* gauge seed: <= -> low-batt flag */
#define CHARGE_STEP_PER_POLL        100                     /* g_gauge_chg_acc per 10 Hz poll */

/* g_gauge_flags (0x2000026C) */
#define GAUGE_SEEDED                0x01u   /* g_batt_pct seeded, watchdog threshold computed */
#define GAUGE_CHARGING              0x02u   /* charger asserted and battery not yet full */
#define GAUGE_CHG_RESYNCED          0x04u   /* shown % re-seeded once on PF1 low */

/* g_mode (0x200001C5) bits used here */
#define MODE_LOW_BATT               0x02u
#define MODE_FIRING                 0x10u

#define STATUS_CHARGING             0x40u   /* g_status (dock reply byte 2) */

/* led_set_mode() modes used here (see led.c) */
#define LED_MODE_CHARGING           1u
#define LED_MODE_UNPLUGGED          3u
#define LED_MODE_LOW_BATT           6u

/* ---- config page ------------------------------------------------------------------------ */
#define CFG_PAGE_ADDR               0x0800F000u
#define CFG_PAGE_SIZE               0x80u                   /* PY32F030 flash page */
#define CFG_PAGE                    ((const volatile uint32_t *)CFG_PAGE_ADDR)
#define CFG_MAGIC0                  0x55AA55AAu
#define CFG_MAGIC1                  0x12345678u
#define CFG_MIN_VALID_USAGE         1000u                   /* <= this loads as 0 */
#define FLASH_TYPEERASE_PAGE        2u
#define FLASH_TYPEPROGRAM_PAGE      1u

/* Stock signed division is ARMCC's __rt_idivmod, which returns -1 for x / 0 (x > 0); libgcc
 * would not. Only ever hit with a zero ADC reading or mV == 1050, but keep it identical. */
static int32_t vref_div(int32_t divisor)
{
    return divisor != 0 ? VREF_MV_X_FULLSCALE / divisor : -1;
}

/* ============================================================================================
 * ADC
 * ========================================================================================== */

/* 08001424: ADC1 bring-up, called once from board_init.
 * Resets ADC1 and re-runs the self-calibration until it neither fails nor is still running,
 * then configures continuous backward scan of Vref/PA7/PA0 with circular DMA into g_adc_dma,
 * and arms the analog watchdog on Vref (threshold from g_awd_high_raw, see header comment). */
void adc_init(void)
{
    adc_awd_conf_t awd = {0};

    do {
        RCC->APBRSTR2 |= RCC_APBRSTR2_ADCRST;               /* __HAL_RCC_ADC_FORCE_RESET */
        RCC->APBRSTR2 &= ~RCC_APBRSTR2_ADCRST;              /* __HAL_RCC_ADC_RELEASE_RESET */
        RCC->APBENR2 |= RCC_APBENR2_ADCEN;                  /* __HAL_RCC_ADC_CLK_ENABLE */
        (void)RCC->APBENR2;                                 /*   (read-back delay) */

        hadc.Instance = ADC1;
        ADC1->CCSR &= ~ADC_CCSR_CALSMP_0;                   /* calibration sample time = 2 */
        ADC1->CCSR |= ADC_CCSR_CALSMP_1;
        if (HAL_ADCEx_Calibration_Start(FW_hadc) != HAL_OK)
            Error_Handler();
    } while ((ADC1->CCSR & ADC_CCSR_CALFAIL) == ADC_CCSR_CALFAIL ||
             (ADC1->CCSR & ADC_CCSR_CALON) == ADC_CCSR_CALON);

    hadc.Instance              = ADC1;
    hadc.ClockPrescaler        = ADC_CKMODE_PCLK_DIV4;
    hadc.Resolution            = ADC_RESOLUTION_12B;
    hadc.DataAlign             = ADC_DATAALIGN_RIGHT;
    hadc.ScanConvMode          = ADC_SCAN_BACKWARD;
    hadc.EOCSelection          = ADC_EOC_SEQ_CONV;
    hadc.LowPowerAutoWait      = 1;
    hadc.ContinuousConvMode    = 1;
    hadc.DiscontinuousConvMode = 0;
    hadc.ExternalTrigConv      = ADC_SOFTWARE_START;
    hadc.ExternalTrigConvEdge  = ADC_EXTTRIGEDGE_NONE;
    hadc.DMAContinuousRequests = 1;
    hadc.Overrun               = ADC_OVR_DATA_PRESERVED;
    hadc.SamplingTimeCommon    = ADC_SAMPLETIME_239CYCLES5;
    if (adc_hal_init(FW_hadc) != HAL_OK)
        Error_Handler();

    HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 0, 1);
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);
    HAL_NVIC_SetPriority(ADC_COMP_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(ADC_COMP_IRQn);

    /* Watchdog: interrupt when the Vref reading rises above the threshold (= VDD sags). */
    awd.WatchdogMode  = ADC_AWD_SINGLE_REG;
    awd.HighThreshold = g_awd_high_raw;
    awd.LowThreshold  = 0;
    awd.ITMode        = 1;
    awd.Channel       = ADC_CH_VREFINT;
    if (HAL_ADC_AnalogWDGConfig(FW_hadc, &awd) != HAL_OK)
        Error_Handler();

    /* Sequence: channel numbers select the channels; the PY32 scans them high to low. */
    static const uint8_t channels[] = { ADC_CH_VREFINT, ADC_CH_PA7, ADC_CH_PA0 };
    adc_chconf.Rank         = ADC_RANK_CHANNEL_NUMBER;
    adc_chconf.Channel      = channels[0];
    adc_chconf.SamplingTime = ADC_SAMPLETIME_239CYCLES5;
    for (unsigned i = 0; i < sizeof channels; i++) {
        adc_chconf.Channel = channels[i];
        if (adc_hal_config_channel(FW_hadc, FW_adc_chconf) != HAL_OK)
            Error_Handler();
    }

    if (HAL_ADC_Start_DMA(FW_hadc, (uint32_t *)&g_adc_dma[0], ADC_DMA_ROUNDS * ADC_DMA_SLOTS) != HAL_OK)
        Error_Handler();
}

/* 08002B24: HAL MSP hook, called from HAL_ADC_Init.
 * Clocks (SYSCFG, DMA, GPIOA), DMA request map, PA7/PA0 analog, and DMA1 channel 1 as a
 * circular half-word peripheral-to-memory stream linked to the ADC handle. The DMA channel IRQ
 * is left disabled here (adc_init enables it). */
void HAL_ADC_MspInit(void *handle)
{
    adc_handle_t *h = handle;
    GPIO_InitTypeDef gpio = {0};

    RCC->APBENR2 |= RCC_APBENR2_SYSCFGEN;
    (void)RCC->APBENR2;
    RCC->AHBENR |= RCC_AHBENR_DMAEN;
    (void)RCC->AHBENR;
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
    (void)RCC->IOPENR;

    hal_syscfg_4498(SYSCFG_DMA1_CH1_ADC);

    gpio.Pin  = PIN_PA7;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &gpio);
    gpio.Pin  = PIN_PA0;
    HAL_GPIO_Init(GPIOA, &gpio);

    hdma_adc.Instance            = DMA1_Channel1;
    hdma_adc.Direction           = DMA_PERIPH_TO_MEMORY;
    hdma_adc.PeriphInc           = DMA_PINC_DISABLE;
    hdma_adc.MemInc              = DMA_MINC_ENABLE;
    hdma_adc.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_adc.MemDataAlignment    = DMA_MDATAALIGN_HALFWORD;
    hdma_adc.Mode                = DMA_CIRCULAR;
    hdma_adc.Priority            = DMA_PRIORITY_VERY_HIGH;
    HAL_DMA_DeInit(FW_hdma_adc);
    HAL_DMA_Init(FW_hdma_adc);              /* status ignored by the stock code */

    h->DMA_Handle   = FW_hdma_adc;          /* __HAL_LINKDMA(hadc, DMA_Handle, hdma_adc) */
    hdma_adc.Parent = h;

    HAL_NVIC_DisableIRQ(DMA1_Channel1_IRQn);
}

/* 080026D4: DMA buffer full (all 4 rounds converted). */
void HAL_ADC_ConvCpltCallback(void *handle)
{
    adc_conv_done();
}

/* 08006750: median-of-4 for one slot (0 = Vref, 1 = PA7, 2 = PA0) of the g_adc_snap rounds:
 * sort the 4 samples and return the mean of the middle two. */
__attribute__((noinline)) uint16_t adc_median4(uint32_t slot)
{
    uint16_t s[ADC_DMA_ROUNDS];

    for (unsigned i = 0; i < ADC_DMA_ROUNDS; i++)
        s[i] = g_adc_snap[i * ADC_DMA_SLOTS + slot];

    for (unsigned pass = 0; pass < ADC_DMA_ROUNDS; pass++)          /* bubble sort */
        for (unsigned j = 0; j + 1 < ADC_DMA_ROUNDS - pass; j++)
            if (s[j] > s[j + 1]) {
                uint16_t t = s[j];
                s[j] = s[j + 1];
                s[j + 1] = t;
            }

    return (uint16_t)((s[1] + s[2]) >> 1);
}

/* 08001644: every completed DMA buffer (ADC ISR context).
 * Snapshots the DMA buffer (it keeps being overwritten), converts the Vref median to g_batt_mv,
 * and, once the gauge is seeded, cuts everything off on the first reading below 2850 mV:
 * heater off, firing flag cleared, battery 0 %, low-battery flag, red low-battery blink. */
void adc_conv_done(void)
{
    for (unsigned i = 0; i < ADC_DMA_ROUNDS * ADC_DMA_SLOTS; i++)
        g_adc_snap[i] = g_adc_dma[i];

    g_batt_mv = (uint16_t)vref_div(adc_median4(ADC_SLOT_VREF));

    if (!(g_mode & MODE_LOW_BATT) && (g_gauge_flags & GAUGE_SEEDED) &&
        g_batt_mv < LOWBATT_TRIP_MV) {
        /* Counter threshold is 1, so this trips at once (the byte is only 0 after wrapping). */
        if (++g_lowbatt_count >= 1) {
            g_mode &= ~MODE_FIRING;
            g_fire_state = 0;
            heater_off();
            g_batt_pct = 0;
            g_mode |= MODE_LOW_BATT;
            led_set_mode(LED_MODE_LOW_BATT, 1, 5000);
        }
    } else {
        g_lowbatt_count = 0;
    }
}

/* ============================================================================================
 * Gauge and charger
 * ========================================================================================== */

/* 080023A4: true while a draw is in progress (g_draw_ms >= 5 ms). The argument is unused
 * (callers pass 0). The gauge holds the shown % still during a draw, since VDD sags. */
__attribute__((noinline)) int draw_in_progress(uint32_t unused)
{
    return FW_U16(0x20000264) >= 5;         /* ram_264: time into the current draw, ms */
}

/* Gauge step sizes, by how far the shown % (g_batt_pct) is from the instant one.
 * dis = draw time (0.1 s) per -1 % (the stored value is 2/3 of it), chg = charge-accumulator
 * units per +1 % (100 units per 0.1 s of charging, so 25000 = 25 s). */
typedef struct { uint8_t dis_x2_3; uint32_t chg; } gauge_rate_t;

static gauge_rate_t gauge_rate(void)
{
    gauge_rate_t r;
    if      (g_batt_pct >= g_batt_pct_now + 20) { r.dis_x2_3 = 13; r.chg = 70000; }   /* shown high: fall fast, rise slow */
    else if (g_batt_pct >= g_batt_pct_now + 10) { r.dis_x2_3 = 19; r.chg = 50000; }
    else if (g_batt_pct >= g_batt_pct_now + 5)  { r.dis_x2_3 = 25; r.chg = 35000; }
    else if (g_batt_pct_now >= g_batt_pct + 20) { r.dis_x2_3 = 95; r.chg = 10000; }   /* shown low: fall slow, rise fast */
    else if (g_batt_pct_now >= g_batt_pct + 10) { r.dis_x2_3 = 63; r.chg = 15000; }
    else if (g_batt_pct_now >= g_batt_pct + 5)  { r.dis_x2_3 = 54; r.chg = 20000; }
    else                                        { r.dis_x2_3 = 38; r.chg = 25000; }   /* in step */
    return r;
}

/* 08001E40: 1 Hz battery gauge; returns the shown battery % (dock reply byte 3). */
uint8_t gauge_tick(void)
{
    g_batt_pct_now = batt_pct_from_mv(g_batt_mv);

    /* First 1 Hz tick with the charger connected (PF1 low): snap the shown % to the reading. */
    if (!(g_gauge_flags & GAUGE_CHG_RESYNCED) && !(GPIOF->IDR & PIN_PF1_CHARGE) &&
        (g_gauge_flags & GAUGE_SEEDED)) {
        g_gauge_flags |= GAUGE_CHG_RESYNCED;
        g_batt_pct = g_batt_pct_now;
    }

    /* First tick after reset: seed the shown %, the sag watchdog and the low-battery flag. */
    if (!(g_gauge_flags & GAUGE_SEEDED)) {
        g_awd_high_raw = (uint16_t)vref_div((int)g_batt_mv - AWD_SAG_MV);
        g_gauge_flags |= GAUGE_SEEDED;
        g_batt_pct = g_batt_pct_now;
        uint8_t mode = g_mode & ~MODE_LOW_BATT;
        if (g_batt_mv <= LOWBATT_SEED_MV)
            mode |= MODE_LOW_BATT;
        g_mode = mode;
        g_sleep_counter = 0;
    }

    if (!draw_in_progress(0)) {
        gauge_rate_t r = gauge_rate();
        uint32_t dis_step = (r.dis_x2_3 * 3) >> 1;

        if (g_gauge_dis_acc >= dis_step) {
            g_gauge_dis_acc -= dis_step;
            if (g_batt_pct > 0)
                g_batt_pct--;
        }
        if (g_gauge_chg_acc >= r.chg) {
            g_gauge_chg_acc -= r.chg;
            if (g_batt_pct < 100)
                g_batt_pct++;
            else
                g_status &= ~STATUS_CHARGING;       /* full */
        }
    }
    return g_batt_pct;
}

/* 08001D14: 10 Hz charger poll (PF1 low = external power).
 * Debounce is by counting, not by consecutive samples: g_chg_lo_count counts low samples up to
 * 4 and asserts "charging" on reaching 3; g_chg_hi_count counts high samples up to 6 and releases
 * on reaching 5. Each assertion/release resets the other counter. */
void charge_poll(void)
{
    if (!(GPIOF->IDR & PIN_PF1_CHARGE)) {
        if (g_chg_lo_count < 4)
            g_chg_lo_count++;

        if (g_chg_lo_count < 3) {
            g_gauge_flags &= ~GAUGE_CHARGING;
        } else if (g_chg_lo_count == 3) {           /* charger just asserted */
            g_chg_hi_count = 0;
            ram_261 = 0;                            /* re-allow draw detection */
            ram_1c7 = 0;                            /* PA12 EXTI edge count */
            g_gauge_flags |= GAUGE_CHARGING;
            led_set_mode(LED_MODE_CHARGING, 1, 0);
        }

        if (g_gauge_flags & GAUGE_CHARGING) {
            g_gauge_chg_acc += CHARGE_STEP_PER_POLL;
            if (g_batt_pct > 10)
                g_mode &= ~MODE_LOW_BATT;
            if (g_batt_pct < 100)
                g_sleep_counter = 0;                /* stay awake while charging */
            else
                g_gauge_flags &= ~GAUGE_CHARGING;   /* full: stop accumulating */
        }
        g_status |= STATUS_CHARGING;                /* raw PF1 state, not debounced */
    } else {
        if (g_chg_hi_count < 6)
            g_chg_hi_count++;

        if (g_chg_hi_count == 5) {                  /* charger released */
            g_status &= ~STATUS_CHARGING;
            if (g_chg_lo_count != 0) {
                g_chg_lo_count = 0;
                led_set_mode(LED_MODE_UNPLUGGED, 1, 2000);
                g_sleep_counter = 0;
                if (g_batt_pct_now == 100)
                    g_batt_pct = 100;
            }
        }
        g_gauge_flags &= ~GAUGE_CHARGING;           /* any high sample stops accumulation */
    }
}

/* ============================================================================================
 * Config page (0x0800F000)
 * Stock names of the four helpers do not match what they do:
 *   cfg_blank_check = blank check, cfg_erase_page = erase, cfg_program = program, cfg_verify = verify
 * ========================================================================================== */

/* 0800177C: blank check -- every word of the page must read 0xFFFFFFFF, else Error_Handler
 * (which hangs; the IWDG then resets). */
void cfg_blank_check(void)
{
    for (uint32_t off = 0; off < CFG_PAGE_SIZE; off += 4)
        if (CFG_PAGE[off / 4] != 0xFFFFFFFFu)
            Error_Handler();
}

/* 080017A0: erase the config page. */
void cfg_erase_page(void)
{
    flash_erase_t erase;
    uint32_t page_error = 0;

    erase.TypeErase   = FLASH_TYPEERASE_PAGE;
    erase.PageAddress = CFG_PAGE_ADDR;
    erase.NbPages     = 1;
    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK)
        Error_Handler();
}

/* 080017CC: program the whole 128-byte page from the RAM image g_cfg_ram, retrying until the
 * HAL reports success (loops forever on a persistent failure). */
void cfg_program(void)
{
    uint32_t addr = CFG_PAGE_ADDR;
    volatile uint32_t *src = g_cfg_ram;

    while (addr < CFG_PAGE_ADDR + CFG_PAGE_SIZE) {
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_PAGE, addr, (uint32_t *)src) == HAL_OK) {
            addr += CFG_PAGE_SIZE;
            src  += CFG_PAGE_SIZE / 4;
        }
    }
}

/* 080017F8: verify the page against the RAM image, Error_Handler on mismatch. */
void cfg_verify(void)
{
    for (uint32_t off = 0; off < CFG_PAGE_SIZE; off += 4)
        if (g_cfg_ram[off / 4] != CFG_PAGE[off / 4])
            Error_Handler();
}

/* 08005B48: save the usage counter (called from enter_sleep with g_usage_counter).
 * Only the first 3 words are meaningful; the rest of the 128-byte RAM image is written as-is. */
void cfg_save(uint32_t usage_counter)
{
    g_cfg_magic0 = CFG_MAGIC0;
    g_cfg_usage  = usage_counter;
    g_cfg_magic1 = CFG_MAGIC1;

    HAL_FLASH_Unlock();
    cfg_erase_page();             /* erase */
    cfg_blank_check();           /* blank check */
    cfg_program();               /* program */
    HAL_FLASH_Lock();
    cfg_verify();
}

/* 08005B80: boot-time load. Copies flash words 0..2 to g_cfg_rd[0..2] (0x2000028C) and returns
 * the stored usage counter if both magics match and it is above 1000, else 0. */
uint32_t cfg_load(void)
{
    g_cfg_rd[0] = CFG_PAGE[0];
    g_cfg_rd[1] = CFG_PAGE[1];
    g_cfg_rd[2] = CFG_PAGE[2];

    if (g_cfg_rd[0] != CFG_MAGIC0 || g_cfg_rd[2] != CFG_MAGIC1)
        return 0;
    if (g_cfg_rd[1] <= CFG_MIN_VALID_USAGE)
        return 0;
    return g_cfg_rd[1];
}
