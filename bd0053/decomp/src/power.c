/* REPLACES: adc_init HAL_ADC_MspInit HAL_ADC_ConvCpltCallback HAL_ADC_ErrorCallback DMA1_Channel1_IRQHandler vdd_mv batt_pct_from_mv cfg_load cfg_save cfg_blank_check cfg_erase_page cfg_program cfg_verify */
/*
 * power.c -- ADC / DMA bring-up, battery voltage, battery %, and the config page.
 *
 * Battery voltage
 *   The MCU runs straight off the cell; VDD is measured by converting the internal 1.2 V
 *   reference (ADC ch12) against VDD:  VDD[mV] = 1200 * 4095 / raw = 4914000 / raw.
 *   vdd_mv() returns that from the mean of the 4 VREFINT samples; app_main keeps a ring of
 *   8 of them and stores the mean in g_adc_avg (0x20000130) = battery mV.
 *
 * ADC (adc_init): continuous backward scan of ch12 VREFINT, ch9 PB1, ch8 PB0, ch2 PA2,
 *   sampling 239.5 cycles, DMA1 ch1 circular, 16 half-words = 4 rounds into g_adc_dma.
 *   Analog watchdog on ch12, high threshold 0x6DB (1755) -> VDD < 2800 mV -> ADC IRQ ->
 *   HAL_ADC_LevelOutOfWindowCallback (HAL_ADC_LevelOutOfWindowCallback, fire.c): heater off + short flag.
 *   The DMA IRQ (half / full transfer) is only enabled while firing (idle mode enables IRQ 9 on
 *   fire start, fire end disables it); the half-transfer callback is the in-fire short detector.
 *
 * Config page (0x0800F000, one 128-byte flash page)
 *   word 0  0x55AA55AA
 *   word 1  g_usage: lifetime heating time in ms (dual-coil puffs credited x1.64)
 *   word 2  0x12345678
 *   word 3..5  copy of words 0..2 as read at boot (cfg_load stores them in the RAM image)
 *   word 6..31 whatever the RAM image at 0x200004A8.. holds (zero)
 *   Written by cfg_save() at the normal end of every puff (not on fault/timeout cut-offs); read
 *   by cfg_load() (cfg_load) at boot, value accepted only if > 100000 ms.
 *   Dumped unit: 0x00436E0D = 4 419 085 ms = 73.7 min of heating.
 */
#include "fw.h"
#include "fire.h"

extern const uint16_t L_08006f3c[];     /* battery % table, 20 steps of 5 %: 3507..4075 mV */
#define batt_mv_table L_08006f3c

/* ---- HAL handle layouts (Puya HAL as laid out by ARMCC) ------------------------------------- */
typedef struct {
    ADC_TypeDef *Instance;              /* 0x00 */
    uint32_t ClockPrescaler;            /* 0x04 */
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
} adc_handle_t;

typedef struct {
    uint32_t Channel;                   /* 0x00 */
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

_Static_assert(offsetof(adc_handle_t, Overrun) == 0x28, "hadc layout");
_Static_assert(offsetof(adc_handle_t, DMA_Handle) == 0x30, "hadc layout");
_Static_assert(offsetof(adc_awd_conf_t, HighThreshold) == 0x0C, "awd layout");
_Static_assert(offsetof(dma_handle_t, Parent) == 0x24, "hdma layout");

#define hadc        (*(volatile adc_handle_t *)FW_hadc)                 /* 0x200003B8 */
#define adc_chconf  (*(volatile adc_channel_conf_t *)FW_adc_chconf)     /* 0x200003F8 */
#define hdma_adc    (*(volatile dma_handle_t *)FW_hdma_adc)             /* 0x200005B8 */

/* ---- ADC configuration values --------------------------------------------------------------- */
#define ADC_CKMODE_PCLK_DIV2        ADC_CFGR2_CKMODE_0      /* 0x10000000 */
#define ADC_SCAN_BACKWARD           2u
#define ADC_EOC_SEQ_CONV            0x08u
#define ADC_SOFTWARE_START          0x1C1u
#define ADC_SAMPLETIME_239CYCLES5   7u
#define ADC_RANK_CHANNEL_NUMBER     0x1000u
#define ADC_AWD_SINGLE_REG          0x00C00000u             /* CFGR1.AWDSGL | AWDEN */
#define ADC_AWD_VDD_2800MV          0x6DBu                  /* 4914000 / 1755 = 2800 mV */

#define ADC_CH_PA2_SWITCH           2u
#define ADC_CH_PB0_HEATER           8u
#define ADC_CH_PB1_HEATER           9u
#define ADC_CH_VREFINT              12u

#define ADC_COMP_IRQn               12
#define DMA1_Channel1_IRQn          9

#define DMA_MINC_ENABLE             0x80u
#define DMA_PDATAALIGN_HALFWORD     0x100u
#define DMA_MDATAALIGN_HALFWORD     0x400u
#define DMA_CIRCULAR                0x20u
#define DMA_PRIORITY_VERY_HIGH      0x3000u

#define VREF_MV_X_FULLSCALE         4914000u                /* 1200 mV * 4095 counts */
#define ADC_FULLSCALE               0x0FFFu
#define BATT_PCT_OFFSET_MV          60u

/* ---- config page ---------------------------------------------------------------------------- */
#define CFG_PAGE_ADDR               0x0800F000u
#define CFG_PAGE_SIZE               0x80u
#define CFG_PAGE                    ((const volatile uint32_t *)CFG_PAGE_ADDR)
#define CFG_MAGIC0                  0x55AA55AAu
#define CFG_MAGIC1                  0x12345678u
#define CFG_MIN_VALID_USAGE         100000u                 /* ms; <= this loads as 0 */
#define FLASH_TYPEERASE_PAGE        2u
#define FLASH_TYPEPROGRAM_PAGE      1u

/* ============================================================================================
 * ADC
 * ========================================================================================== */

/* 08000224: adc_init (from board init). Resets ADC1 and repeats the self-calibration until it
 * neither failed nor is still running, then configures the scan, the VDD watchdog and starts
 * circular DMA. Only the ADC IRQ is enabled here (the DMA IRQ belongs to the firing code). */
void adc_init(void)
{
    adc_awd_conf_t awd;

    __aeabi_memclr(&awd, sizeof awd);       /* as stock (a {0} initialiser would pull in memset) */
    do {
        RCC->APBRSTR2 |= RCC_APBRSTR2_ADCRST;
        RCC->APBRSTR2 &= ~RCC_APBRSTR2_ADCRST;
        RCC->APBENR2 |= RCC_APBENR2_ADCEN;
        volatile uint32_t tmp = RCC->APBENR2 & RCC_APBENR2_ADCEN;
        (void)tmp;

        hadc.Instance = ADC1;
        ADC1->CCSR &= ~ADC_CCSR_CALSMP_0;                   /* calibration sample time = 2 */
        ADC1->CCSR |= ADC_CCSR_CALSMP_1;
        if (HAL_ADCEx_Calibration_Start(FW_hadc) != HAL_OK)
            Error_Handler();
    } while ((ADC1->CCSR & ADC_CCSR_CALFAIL) == ADC_CCSR_CALFAIL ||
             (ADC1->CCSR & ADC_CCSR_CALON) == ADC_CCSR_CALON);

    hadc.Instance              = ADC1;
    hadc.ClockPrescaler        = ADC_CKMODE_PCLK_DIV2;
    hadc.Resolution            = 0;                         /* 12 bit */
    hadc.DataAlign             = 0;                         /* right */
    hadc.ScanConvMode          = ADC_SCAN_BACKWARD;
    hadc.EOCSelection          = ADC_EOC_SEQ_CONV;
    hadc.LowPowerAutoWait      = 1;
    hadc.ContinuousConvMode    = 1;
    hadc.DiscontinuousConvMode = 0;
    hadc.ExternalTrigConv      = ADC_SOFTWARE_START;
    hadc.ExternalTrigConvEdge  = 0;
    hadc.DMAContinuousRequests = 1;
    hadc.Overrun               = 0;                         /* data preserved */
    hadc.SamplingTimeCommon    = ADC_SAMPLETIME_239CYCLES5;
    if (HAL_ADC_Init(FW_hadc) != HAL_OK)
        Error_Handler();

    HAL_NVIC_SetPriority(ADC_COMP_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(ADC_COMP_IRQn);

    awd.WatchdogMode  = ADC_AWD_SINGLE_REG;
    awd.HighThreshold = ADC_AWD_VDD_2800MV;
    awd.LowThreshold  = 0;
    awd.ITMode        = 1;
    awd.Channel       = ADC_CH_VREFINT;
    if (HAL_ADC_AnalogWDGConfig(FW_hadc, &awd) != HAL_OK)
        Error_Handler();

    /* channel selection; the sampling time comes from SamplingTimeCommon (field left as is) */
    static const uint8_t channels[] = { ADC_CH_PB0_HEATER, ADC_CH_PB1_HEATER, ADC_CH_PA2_SWITCH };
    for (unsigned i = 0; i < sizeof channels; i++) {
        adc_chconf.Rank    = ADC_RANK_CHANNEL_NUMBER;
        adc_chconf.Channel = channels[i];
        if (HAL_ADC_ConfigChannel(FW_hadc, FW_adc_chconf) != HAL_OK)
            Error_Handler();
    }
    adc_chconf.Channel = ADC_CH_VREFINT;                    /* Rank still 0x1000 */
    if (HAL_ADC_ConfigChannel(FW_hadc, FW_adc_chconf) != HAL_OK)
        Error_Handler();

    if (HAL_ADC_Start_DMA(FW_hadc, (uint32_t *)&g_adc_dma[0], ADC_ROUNDS * ADC_SLOTS) != HAL_OK)
        Error_Handler();
}

/* 08002D10: HAL_ADC_MspInit. Clocks SYSCFG, DMA, GPIOA; DMA request map 0 (ADC on ch1);
 * DMA1 ch1 circular half-word periph->memory, very high priority, linked to the ADC handle.
 * No GPIO setup: PB0/PB1/PA2 are left in their reset (analog) mode. DMA IRQ left disabled. */
void HAL_ADC_MspInit(void *handle)
{
    volatile adc_handle_t *h = handle;
    volatile uint32_t tmp;

    RCC->APBENR2 |= RCC_APBENR2_SYSCFGEN;
    tmp = RCC->APBENR2 & RCC_APBENR2_SYSCFGEN;
    RCC->AHBENR |= RCC_AHBENR_DMAEN;
    tmp = RCC->AHBENR & RCC_AHBENR_DMAEN;
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
    tmp = RCC->IOPENR & RCC_IOPENR_GPIOAEN;
    (void)tmp;

    HAL_SYSCFG_4498_(0);

    hdma_adc.Instance            = DMA1_Channel1;
    hdma_adc.Direction           = 0;                       /* periph -> memory */
    hdma_adc.PeriphInc           = 0;
    hdma_adc.MemInc              = DMA_MINC_ENABLE;
    hdma_adc.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_adc.MemDataAlignment    = DMA_MDATAALIGN_HALFWORD;
    hdma_adc.Mode                = DMA_CIRCULAR;
    hdma_adc.Priority            = DMA_PRIORITY_VERY_HIGH;
    HAL_DMA_DeInit(FW_hdma_adc);
    HAL_DMA_Init(FW_hdma_adc);                              /* status ignored by stock */

    h->DMA_Handle   = FW_hdma_adc;
    hdma_adc.Parent = (void *)h;

    HAL_NVIC_DisableIRQ(DMA1_Channel1_IRQn);
}

/* 080028D0: HAL_ADC_ConvCpltCallback -- empty. */
void HAL_ADC_ConvCpltCallback(void *hadc_)
{
}

/* 08002A3C: HAL_ADC_ErrorCallback -- empty. (Called from the ADC overrun path and from the
 * DMA-error handler that fw.S names "ADC_DMAError"; fw.S's "ADC_DMAHalfConvCplt" is in fact the
 * half-transfer handler and calls HAL_ADC_ConvHalfCpltCallback.) */
void HAL_ADC_ErrorCallback(void *hadc_)
{
}

/* 08000C38: DMA1 channel 1 IRQ -> HAL DMA handler of hadc.DMA_Handle. */
void DMA1_Channel1_IRQHandler(void)
{
    HAL_DMA_IRQHandler(hadc.DMA_Handle);
}

/* 08006804: vdd_mv -- battery voltage in mV from the mean of the 4 VREFINT samples:
 * 4914000 / raw. A mean above 4095 (impossible for 12-bit data) returns g_adc_avg unchanged;
 * raw 0 gives 0xFFFFFFFF (ARMCC __rt_uidivmod divide-by-zero result). */
uint32_t vdd_mv(void)
{
    uint32_t sum = 0;

    /* stock also copies the 4 samples into an unused zeroed local array */
    for (uint8_t i = 0; i < ADC_ROUNDS; i++)
        sum += g_adc_dma[i * ADC_SLOTS + ADC_SLOT_VREF];
    sum >>= 2;
    if (sum > ADC_FULLSCALE)
        return g_adc_avg;
    return sum ? VREF_MV_X_FULLSCALE / sum : 0xFFFFFFFFu;
}

/* 0800081C: batt_pct_from_mv -- battery % in 5 % steps: index of the first table entry
 * >= mv + 60, times 5 (0..100). Table (mV): 3507 3587 3619 3643 3661 3675 3687 3697 3709 3721
 * 3746 3766 3793 3822 3852 3882 3912 3972 4012 4075. */
uint8_t batt_pct_from_mv(uint32_t mv)
{
    uint16_t v = (uint16_t)(mv + BATT_PCT_OFFSET_MV);
    uint8_t i = 0;

    while ((int)batt_mv_table[i] < (int)v) {
        if (++i >= 20)
            break;
    }
    return (uint8_t)(i * 5);
}

/* ============================================================================================
 * Config page (0x0800F000). Stock helper names describe what they do.
 * ========================================================================================== */

/* 08000770: every word of the page must read 0xFFFFFFFF, else Error_Handler (hangs). */
void cfg_blank_check(void)
{
    for (uint32_t off = 0; off < CFG_PAGE_SIZE; off += 4)
        if (CFG_PAGE[off / 4] != 0xFFFFFFFFu)
            Error_Handler();
}

/* 08000794: erase the config page. */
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

/* 080007C0: program the 128-byte page from the RAM image g_cfg_ram (0x20000490), retrying until
 * the HAL reports success. */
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

/* 080007EC: verify the page against the RAM image, Error_Handler on mismatch. */
void cfg_verify(void)
{
    for (uint32_t off = 0; off < CFG_PAGE_SIZE; off += 4)
        if (g_cfg_ram[off / 4] != CFG_PAGE[off / 4])
            Error_Handler();
}

/* 080056DC: save the lifetime heating time (fire mode, normal end of each puff). */
void cfg_save(uint32_t usage_ms)
{
    g_cfg_ram[0] = CFG_MAGIC0;
    g_cfg_ram[1] = usage_ms;
    g_cfg_ram[2] = CFG_MAGIC1;

    HAL_FLASH_Unlock();
    cfg_erase_page();
    cfg_blank_check();
    cfg_program();
    HAL_FLASH_Lock();
    cfg_verify();
}

/* 08005714: cfg_load (boot). Copies flash words 0..2 to g_cfg_ram[3..5] and returns the stored
 * heating time if both magics match and it is above 100 000 ms, else 0. */
uint32_t cfg_load(void)
{
    g_cfg_ram[3] = CFG_PAGE[0];
    g_cfg_ram[4] = CFG_PAGE[1];
    g_cfg_ram[5] = CFG_PAGE[2];

    if (g_cfg_ram[3] != CFG_MAGIC0 || g_cfg_ram[5] != CFG_MAGIC1)
        return 0;
    if (g_cfg_ram[4] <= CFG_MIN_VALID_USAGE)
        return 0;
    return g_cfg_ram[4];
}
