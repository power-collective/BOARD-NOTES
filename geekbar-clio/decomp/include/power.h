/*
 * power.h -- ADC / battery gauge / NVM record store / IWDG / reset cause: types, constants and
 * precise prototypes for src/power.c (Geekbar Clio Platinum battery pod, PY32F030x8-class).
 *
 * Hardware summary (details in tools/notes_power.md):
 *   ADC1: channels 5 (PA5) and 9 (PB1), backward scan (ch9 first), continuous, 12-bit, PCLK/8,
 *         DMA1 ch1 circular into g_adc_buf[12] (6 rounds of {ch9, ch5}); AWD on ch9, HT 0x6DB,
 *         IRQ 12 enabled, but the AWD callback is a stub.
 *   battery_read: mean of g_adc_buf[0,2,4,6] * 6000 / 4096 -> millivolts (6000 mV full scale).
 *   IWDG: LSI/32, reload 4000 -> ~3.9 s.
 *   NVM: 0x0800D000 header {0x12344321, 0x0800D080}, 93 usable 128 B slots (index 1..93), one
 *        32 B record per slot; exactly one valid record at a time (old slot erased before the new
 *        one is programmed).
 */
#pragma once
#include "fw.h"

/* ---- HAL handle / config layouts (Puya HAL as laid out by ARMCC) --------------------------- */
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
    IWDG_TypeDef *Instance;             /* 0x00 */
    uint32_t Prescaler;                 /* 0x04  Init.Prescaler */
    uint32_t Reload;                    /* 0x08  Init.Reload */
} iwdg_handle_t;

typedef struct {                        /* Puya FLASH_EraseInitTypeDef */
    uint32_t TypeErase;                 /* 0x00  2 = page erase (128 B), 0x800 = sector erase (4 KB) */
    uint32_t PageAddress;               /* 0x04 */
    uint32_t NbPages;                   /* 0x08 */
    uint32_t SectorAddress;             /* 0x0C */
    uint32_t NbSectors;                 /* 0x10 */
} flash_erase_t;

_Static_assert(offsetof(adc_handle_t, Overrun) == 0x28, "hadc layout");
_Static_assert(offsetof(adc_handle_t, DMA_Handle) == 0x30, "hadc layout");
_Static_assert(offsetof(adc_awd_conf_t, HighThreshold) == 0x0C, "awd layout");
_Static_assert(offsetof(flash_erase_t, NbSectors) == 0x10, "erase layout");

#define hadc_       (*(volatile adc_handle_t *)0x20000B20)          /* = hadc */
#define adc_chconf  (*(volatile adc_channel_conf_t *)0x20000B60)    /* fw_ram.h calls this hdma_adc: it is
                                                                       the ADC channel config struct;
                                                                       the real DMA handle is 0x200012C0 */
#define hiwdg_      (*(volatile iwdg_handle_t *)0x20000AC4)         /* = hiwdg */

/* ---- ADC configuration values -------------------------------------------------------------- */
#define ADC_CLOCK_SYNC_PCLK_DIV8    0x30000000u     /* CFGR2.CKMODE = 3 -> 48 MHz / 8 = 6 MHz */
#define ADC_SCAN_BACKWARD           2u              /* CFGR1.SCANDIR: ch9 converted before ch5 */
#define ADC_EOC_SEQ_CONV            0x08u
#define ADC_SOFTWARE_START          0x1C1u
#define ADC_SAMPLETIME_71CYCLES5    6u
#define ADC_SAMPLETIME_239CYCLES5   7u
#define ADC_RANK_CHANNEL_NUMBER     0x1000u
#define ADC_AWD_SINGLE_REG          0x00C00000u     /* CFGR1.AWDSGL | AWDEN */
#define ADC_AWD_HIGH_THRESHOLD      0x6DBu          /* 1755 counts = 2571 mV on the 6000 mV scale */
#define ADC_CH_PA5                  5u
#define ADC_CH_PB1                  9u
#define ADC_COMP_IRQn               12
#define ADC_DMA_SAMPLES             12u             /* half-words in g_adc_buf: 6 x {ch9, ch5} */
#define ADC_FULLSCALE               0x0FFFu
#define ADC_MV_FULLSCALE            6000u           /* mV = raw * 6000 >> 12 */

/* undocumented calibration registers used by adc_calibrate, relative to ADC1 (0x40012400) */
#define ADC_REG(off)                FW_U32(0x40012400u + (off))
#define ADC_CCSR_OFF                0x44u
#define ADC_CALR_RESULT_OFF         0x48u           /* read after each HAL calibration */
#define ADC_CALR_4C_OFF             0x4Cu           /* copied to +0x54 */
#define ADC_CALR_50_OFF             0x50u           /* written with the median of 5 results */
#define ADC_CALR_54_OFF             0x54u
#define ADC_CCSR_BIT15              (1u << 15)      /* set after loading the median */
#define ADC_CAL_RUNS                5

/* ---- battery gauge ------------------------------------------------------------------------- */
extern const uint16_t L_080091a0[];                 /* 21 x mV, 3570..4320 in 5 % steps; entries 0..19 used */
#define batt_mv_ladder              L_080091a0
#define BATT_LADDER_STEPS           20
#define BATT_LADDER_OFFSET_MV       50u             /* added when g_charge_state == 0 */

/* 0x2000036C is NOT millivolts (fw_ram.h g_batt_mv): a u16 charge state written 0/1/2 */
#define g_charge_state              FW_U16(0x2000036C)   /* 0 discharging/idle, 1 charging, 2 full */
#define g_batt_pct16                FW_U16(0x2000034C)   /* gauge % 0..100 as the stock u16 */
#define g_batt_pct_meas             FW_U16(0x2000034E)   /* ladder % of the latest mV (= g_batt_pct_hi) */
#define g_batt_pct_tens             FW_U8(0x2000043F)    /* g_batt_pct16 / 10 */
#define g_batt_mv_avg               FW_U32(0x200002D0)   /* averaged battery mV (app_main); battery_read fallback */
#define g_batt_raw_avg              FW_U32(0x200003B4)   /* battery_read: mean of 4 raw samples */
#define g_gauge_dec_acc             FW_U32(0x20000370)   /* discharge accumulator (NVM f4) */
#define g_gauge_dec_period          FW_U32(0x2000037C)   /* accumulator units per -1 % */
#define g_gauge_inc_acc             FW_U32(0x20000380)   /* charge accumulator (NVM f3) */
#define g_gauge_inc_period          FW_U32(0x20000384)   /* accumulator units per +1 % */

/* vestigial second gauge (fn_08002104): inputs never written, outputs never read */
#define g_gauge2_mv                 FW_U16(0x200002CC)
#define g_gauge2_pct                FW_U16(0x20000344)
#define g_gauge2_pct_meas           FW_U16(0x20000346)
#define g_gauge2_dec_acc            FW_U32(0x200000D0)
#define g_gauge2_dec_period         FW_U32(0x200000D4)
#define g_gauge2_inc_acc            FW_U32(0x200000D8)
#define g_gauge2_inc_period         FW_U32(0x200000DC)

/* boot-time battery sampler block 0x200007A0 (0x14 B, memclr'd by app_main) */
typedef struct {
    uint16_t pad0;                      /* +0x00 */
    uint16_t tick;                      /* +0x02  TIM16 250 Hz counter while sampling */
    uint16_t count;                     /* +0x04  samples taken (TIM16 zeroes it with tick) */
    uint16_t settle;                    /* +0x06  TIM16 counts it up to 200 (800 ms) */
    uint32_t sum;                       /* +0x08 */
    uint16_t max;                       /* +0x0C  mV */
    uint16_t min;                       /* +0x0E  mV */
    uint16_t last;                      /* +0x10  mV */
} batt_sampler_t;
_Static_assert(sizeof(batt_sampler_t) == 0x14, "sampler layout");
#define g_batt_sampler              (*(volatile batt_sampler_t *)0x200007A0)
#define BATT_SAMPLE_SETTLE_TICKS    200             /* 250 Hz ticks = 800 ms */
#define BATT_SAMPLE_WINDOW_TICKS    110             /* 440 ms */
#define BATT_SAMPLE_COUNT           18              /* min and max dropped, mean of the other 16 */

/* ---- ADC conversion-complete callback -------------------------------------------------------- */
#define g_adc_copy32                FW_PTR(volatile uint32_t, 0x20000840)  /* fw_ram.h g_adc_copy: word array */
#define g_adc_copy_idx              FW_U8(0x200001D8)    /* 0..7 */
#define g_adc_cplt_count            FW_U8(0x200001D9)    /* wraps */

/* ---- NVM record store ---------------------------------------------------------------------- */
#define NVM_BASE                    0x0800D000u
#define NVM_SIZE                    0x3000u         /* 3 sectors of 4 KB */
#define NVM_SLOT_SIZE               0x80u
#define NVM_SLOTS                   94u             /* slot 0 = header, 1..93 = records */
#define NVM_LAST_SLOT               93u
#define NVM_HDR_MAGIC               0x12344321u
#define NVM_REC_MAGIC               0x55AA55AAu
#define NVM_REC_TRAILER             0x12345678u
#define NVM_REASON_SLEEP            0x666u          /* saved while going to sleep (hold >= 11 or idle >= 1900) */
#define NVM_REASON_NORMAL           0x444u
#define NVM_IDLE_SLEEP_TICKS        1900u           /* = enter_stop threshold */
#define NVM_HOLD_SLEEP              11
#define FLASH_TYPEERASE_PAGE        2u
#define FLASH_TYPEERASE_SECTOR      0x800u          /* FLASH_CR_SER */
#define FLASH_TYPEPROGRAM_PAGE      1u
#define NVM_PCT_MAX                 100u
#define NVM_MODE_MAX                3u
#define NVM_MODE_DEFAULT            1u

typedef struct {
    uint32_t magic;                     /* 0x55AA55AA */
    uint32_t pct;                       /* gauge % (g_batt_pct16) */
    uint32_t mode;                      /* user mode 0..3 (g_mode) */
    uint32_t inc_acc;                   /* g_gauge_inc_acc  (fw_ram.h f3) */
    uint32_t dec_acc;                   /* g_gauge_dec_acc  (fw_ram.h f4) */
    uint32_t slot;                      /* slot index 1..93 (fw_ram.h f5) */
    uint32_t reason;                    /* 0x444 normal / 0x666 sleep (fw_ram.h f6) */
    uint32_t trailer;                   /* 0x12345678 */
} nvm_record_t;
_Static_assert(sizeof(nvm_record_t) == 32, "record layout");

#define g_nvm_slot_idx              g_nvm_f5                               /* 0x20000460: slot index 1..93 */
#define g_nvm_wr_image              FW_PTR(volatile uint32_t, 0x200010B0)  /* record built by nvm_write */
#define g_nvm_rd_image              FW_PTR(volatile uint32_t, 0x200010D0)  /* copy of the record last given to
                                                                              nvm_load; app_main's warm restart
                                                                              checks its magic/trailer */
#define g_nvm_hdr_image             FW_PTR(volatile uint32_t, 0x200004EC)  /* {0x12344321 (.data), 0x0800D080} */
#define g_nvm_hdr_magic_rd          FW_U32(0x200012B0)                     /* nvm_find_latest scratch copies */
#define g_nvm_slot_magic_rd         FW_U32(0x200012B4)

/* ---- IWDG ------------------------------------------------------------------------------------ */
#define IWDG_PRESCALER_32           3u
#define IWDG_RELOAD                 4000u           /* 32 kHz / 32 = 1024 Hz -> 3.9 s */

/* ---- prototypes: this module ------------------------------------------------------------------ */
void     adc_init(void);
uint32_t adc_calibrate(void *h);                              /* 0 ok, 1 HAL calibration failed */
void     fn_0800067c(int32_t *a, int n);                      /* selection sort, ascending, signed */
uint32_t battery_read(void);                                  /* mV */
void     batt_sample_task(void);
uint32_t batt_pct_from_mv(uint32_t mv);                       /* 0..100 in 5 % steps */
void     batt_gauge_update(void);
void     fn_08002104(void);
void     HAL_ADC_ConvCpltCallback(void *h);
void     nvm_find_latest(void);
uint32_t nvm_load(const uint32_t *rec);                       /* 1 valid, 0 bad magic/trailer */
void     nvm_write(void);
void     nvm_format(void);
void     nvm_program_page(const uint32_t *src, uint32_t dst); /* NOTE: (src RAM, dst flash) */
void     fn_080006ba(uint32_t page_addr);                     /* erase one 128 B page */
void     fn_0800070c(void);                                   /* erase the 3 NVM sectors */
void     fn_0800073c(const uint32_t *base);                   /* blank-check 12 KB */
void     fn_0800075e(const uint32_t *a, const uint32_t *b);   /* compare first word only */
void     iwdg_init(void);
void     reset_cause_capture(void);
