/* REPLACES: led_tim3_init led_set_channel led_tick led_show led_solid led_pins_park led_set_mode fire_state_set */

/*
 * led.c -- RGB status LED: TIM3 PWM setup, channel/colour output, and the 25 Hz pattern engine.
 *
 * Overview (modes and colours are documented in include/led.h):
 *
 *   led_set_mode(mode, reset, ms)  called by app code on events (boot, charger, draw, faults)
 *        |  stores g_led_mode / g_led_duration
 *        v
 *   led_tick()                     25 Hz, from app_main; renders the pattern for g_led_mode and
 *        |                         times out modes >= 4
 *        +-- led_solid(colour)   solid colour at full duty (name kept from the stock symbol map;
 *        |                         it does NOT breathe)
 *        +-- led_show(colour, 5)   one step of the breathing ramp
 *                 |
 *                 v
 *        led_set_channel(ch, duty) TIM3 compare register for one LED channel
 *
 * PWM polarity: channels run in PWM mode 2 with active-high polarity, so the pin is low while
 * CNT < CCR. The LED is common-anode (low = lit), hence duty = CCR: 0 is dark, ARR is fully lit.
 */
#include "fw.h"
#include "led.h"

/* ---- HAL bits not in fw.h --------------------------------------------------------------- */
#define PIN_PA4             (1u << 4)            /* LED ch3, TIM3_CH1, AF13 */
#define PIN_PA5             (1u << 5)            /* LED ch2, TIM3_CH2, AF13 */
#define PIN_PA6             (1u << 6)            /* LED ch1, TIM3_CH3, AF1  */
#define GPIO_SPEED_HIGH     2u
#define GPIO_AF1_TIM3       1u
#define GPIO_AF13_TIM3      13u
#define GPIO_PIN_SET        1u

#define HAL_TIM_CHANNEL_1   0u
#define HAL_TIM_CHANNEL_2   4u
#define HAL_TIM_CHANNEL_3   8u
#define HAL_TIM_OCMODE_PWM2 0x70u

#define COMMS_INHIBIT       (1u << 2)            /* g_comms bit 2: dock says "inhibit" */

#define LED_PWM_HZ          1000u
#define LED_BREATH_STEP     5                    /* level increment per 25 Hz tick */

/* Head of the HAL TIM handle (htim3 at 0x20000300): Instance + TIM_Base_InitTypeDef. */
typedef struct {
    TIM_TypeDef *Instance;           /* +0x00 */
    uint32_t Prescaler;              /* +0x04 */
    uint32_t CounterMode;            /* +0x08 */
    uint32_t Period;                 /* +0x0C */
    uint32_t ClockDivision;          /* +0x10 */
    uint32_t RepetitionCounter;      /* +0x14 */
    uint32_t AutoReloadPreload;      /* +0x18 */
} TimHandleHead;

/* HAL TIM_OC_InitTypeDef (0x1C bytes). */
typedef struct {
    uint32_t OCMode;
    uint32_t Pulse;
    uint32_t OCPolarity;
    uint32_t OCNPolarity;
    uint32_t OCFastMode;
    uint32_t OCIdleState;
    uint32_t OCNIdleState;
} TimOcInit;

#define htim3 (*(volatile TimHandleHead *)FW_htim3)

/* ========================================================================================== */

/* 08004ED8: misfiled in the LED range by address, but it is the draw-abort helper that
 * led_set_mode() uses: g_fire_state = value. The first argument is ignored (the one caller
 * passes 0, 0). noinline: led_set_mode is its only caller, and if gcc inlined it there
 * --gc-sections would drop the symbol (asm and the equivalence tester refer to it). */
__attribute__((noinline))
void fire_state_set(uint32_t unused, uint32_t value)
{
    g_fire_state = (uint8_t)value;
}

/* 08005140: set the duty of one logical LED channel (1..3). Duty is clamped to the cached
 * ARR (signed compare, as stock). Channel 0 or any other value writes nothing.
 * Note the reversed mapping: ch1 -> TIM3_CH3 (PA6) ... ch3 -> TIM3_CH1 (PA4). */
void led_set_channel(uint32_t ch, int32_t duty)
{
    if (duty > (int32_t)g_led_arr)
        duty = g_led_arr;

    switch (ch) {
    case 1: TIM3->CCR3 = duty; break;    /* PA6, probably red   */
    case 2: TIM3->CCR2 = duty; break;    /* PA5, probably green */
    case 3: TIM3->CCR1 = duty; break;    /* PA4, probably blue  */
    default: break;
    }
}

/* Channel membership of the colour index (see enum led_colour). */
static int colour_has_ch1(uint32_t c) { return c == LED_COLOUR_RED   || c == LED_COLOUR_YELLOW  || c == LED_COLOUR_MAGENTA || c == LED_COLOUR_WHITE; }
static int colour_has_ch2(uint32_t c) { return c == LED_COLOUR_GREEN || c == LED_COLOUR_YELLOW  || c == LED_COLOUR_CYAN    || c == LED_COLOUR_WHITE; }
static int colour_has_ch3(uint32_t c) { return c == LED_COLOUR_BLUE  || c == LED_COLOUR_CYAN    || c == LED_COLOUR_MAGENTA || c == LED_COLOUR_WHITE; }

/* Show `colour` at `duty` (channels not in the colour get 0). Always writes ch1, ch2, ch3 in
 * that order. Used by both led_show() and led_solid(). */
static void led_write_colour(uint32_t colour, int32_t duty)
{
    led_set_channel(1, colour_has_ch1(colour) ? duty : 0);
    led_set_channel(2, colour_has_ch2(colour) ? duty : 0);
    led_set_channel(3, colour_has_ch3(colour) ? duty : 0);
}

/* 08004EE4: one step of the breathing ramp, then show `colour` at the new brightness.
 *
 * g_led_breath_level walks 0 -> g_led_breath_max (220) -> 0 in steps of `step`, reversing at
 * each end (g_led_breath_rising is the direction). The duty is level^2 (truncated to 16 bit)
 * as a cheap gamma correction: 220^2 = 48400, just over ARR = 48000 at 48 MHz, so the top
 * clamps to fully on. With step 5 at 25 Hz: 44 ticks up + 44 down = 3.52 s per breath. */
void led_show(uint32_t colour, int32_t step)
{
    if (g_led_breath_rising) {
        /* unsigned add: wraps like the stock code instead of signed-overflow UB */
        g_led_breath_level = (int32_t)((uint32_t)g_led_breath_level + (uint32_t)step);
        if (g_led_breath_level >= (int32_t)g_led_breath_max) {
            g_led_breath_level = g_led_breath_max;
            g_led_breath_rising = 0;
        }
    } else {
        g_led_breath_level = (int32_t)((uint32_t)g_led_breath_level - (uint32_t)step);
        if (g_led_breath_level <= 0) {
            g_led_breath_level = 0;
            g_led_breath_rising = 1;
        }
    }

    uint16_t level = (uint16_t)g_led_breath_level;
    uint16_t duty = (uint16_t)((uint32_t)level * level);
    led_write_colour(colour, duty);
}

/* 0800529C: show `colour` solid at full brightness (duty = ARR). Colour 0 = all off.
 * (Stock symbol name kept because asm refers to it; "led_solid" would describe it better.) */
void led_solid(uint32_t colour)
{
    led_write_colour(colour, g_led_arr);
}

/* Battery colour used by modes 1..3: red < 30 %, blue < 60 %, green otherwise. */
static uint32_t battery_colour(void)
{
    if (g_batt_pct < 30)
        return LED_COLOUR_RED;
    if (g_batt_pct < 60)
        return LED_COLOUR_BLUE;
    return LED_COLOUR_GREEN;
}

/* 08005180: 25 Hz pattern engine, called from app_main on the 25 Hz event (g_events bit 3).
 * Renders the pattern for g_led_mode, then advances the timeout of timed modes (>= 4). */
void led_tick(void)
{
    switch (g_led_mode) {
    case LED_MODE_OFF:
        led_solid(LED_COLOUR_OFF);
        break;

    case LED_MODE_CHARGING:              /* modes 1 and 2 look identical */
    case LED_MODE_DRAWING:
        led_show(battery_colour(), LED_BREATH_STEP);
        break;

    case LED_MODE_BATTERY:
        led_solid(battery_colour());
        break;

    case LED_MODE_FAULT_TIMEOUT:         /* all fault modes share one pattern; only the */
    case LED_MODE_FAULT_OPEN:            /* duration chosen by the caller differs       */
    case LED_MODE_FAULT_LOWBAT:
    case LED_MODE_FAULT_SHORT:
        /* Keep the pod awake while the blink runs (app_main sleeps when this exceeds 1). */
        g_sleep_counter = 0;
        /* 1 Hz blink: dark for ticks 0..12, red for 13..24 of each 25-tick second. */
        led_solid((g_led_timer % 25) >= 13 ? LED_COLOUR_RED : LED_COLOUR_OFF);
        break;

    default:                             /* >= 8: no pattern, TIM3 untouched */
        break;
    }

    if (g_led_mode >= LED_MODE_FIRST_TIMED) {
        g_led_timer++;
        if (g_led_timer >= g_led_duration) {
            /* Timed mode over: clear the dock status flags (fault bits; the 10 Hz charge
             * poll re-asserts 0x40 if needed) and fall back to the background mode. */
            g_led_timer = 0;
            g_status = 0;
            if (!(GPIOF->IDR & GPIO_IDR_ID1))        /* PF1 low = charger attached */
                g_led_mode = LED_MODE_CHARGING;
            else
                g_led_mode = LED_MODE_OFF;
        }
    }
}

/* 080053B0: request an LED pattern.
 *   mode         enum led_mode; >= 4 is a timed mode lasting duration_ms
 *   reset_timer  non-zero restarts g_led_timer (all callers but one pass 1)
 *   duration_ms  only used for timed modes (stored as 40 ms ticks; signed division as stock)
 * Ignored entirely while a timed mode is still running. The dock "inhibit" flag forces OFF.
 * Starting a timed (fault) mode also aborts the draw state machine (g_fire_state = 0). */
void led_set_mode(int32_t mode, uint32_t reset_timer, int32_t duration_ms)
{
    if (g_led_mode >= LED_MODE_FIRST_TIMED)
        return;

    if (g_comms & COMMS_INHIBIT)
        mode = LED_MODE_OFF;

    if (reset_timer)
        g_led_timer = 0;

    if (mode >= LED_MODE_FIRST_TIMED)
        fire_state_set(0, 0);                 /* g_fire_state = 0 */

    g_led_mode = (uint8_t)mode;
    g_led_duration = (uint16_t)(duration_ms / LED_TICK_MS);
}

/* 08004FB0: called from board_init. Clock TIM3, put PA4/PA5/PA6 on their TIM3 alternate
 * functions and start 1 kHz PWM on channels 3, 2, 1 with every duty at 0 (LED dark). */
void led_tim3_init(void)
{
    /* __HAL_RCC_TIM3_CLK_ENABLE(), including the read-back the macro does. */
    RCC->APBENR1 |= RCC_APBENR1_TIM3EN;
    volatile uint32_t tmp = RCC->APBENR1 & RCC_APBENR1_TIM3EN;
    (void)tmp;

    /* Timer clock divider. The stock code has a generic ladder on the PWM frequency
     * (>= 10 kHz: 1; >= 1 kHz: 2 above 48 MHz, else 1; < 15 Hz: 20 * MHz; otherwise MHz);
     * with the fixed 1 kHz it reduces to this. */
    uint16_t core_mhz = (uint16_t)(SystemCoreClock / 1000000u);
    uint16_t divider = core_mhz > 48 ? 2 : 1;

    /* ARR so that the counter wraps at LED_PWM_HZ: 48000 at 48 MHz, cached for the setters. */
    g_led_arr = (uint16_t)(SystemCoreClock / LED_PWM_HZ / divider);

    GPIO_InitTypeDef gpio;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_HIGH;
    gpio.Alternate = GPIO_AF13_TIM3;
    gpio.Pin = PIN_PA4;
    HAL_GPIO_Init(GPIOA, &gpio);
    gpio.Alternate = GPIO_AF13_TIM3;
    gpio.Pin = PIN_PA5;
    HAL_GPIO_Init(GPIOA, &gpio);
    gpio.Alternate = GPIO_AF1_TIM3;
    gpio.Pin = PIN_PA6;
    HAL_GPIO_Init(GPIOA, &gpio);

    htim3.Instance = TIM3;
    htim3.Period = (uint32_t)g_led_arr - 1;
    htim3.Prescaler = divider - 1;
    htim3.ClockDivision = 0;
    htim3.CounterMode = 0;                   /* up */
    htim3.RepetitionCounter = 0;
    htim3.AutoReloadPreload = 0;
    if (HAL_TIM_PWM_Init(FW_htim3) != HAL_OK)
        Error_Handler();

    TimOcInit oc = {
        .OCMode = HAL_TIM_OCMODE_PWM2,       /* pin low while CNT < CCR: duty 0 = LED dark */
        .Pulse = 0,
    };
    if (HAL_TIM_PWM_ConfigChannel(FW_htim3, &oc, HAL_TIM_CHANNEL_3) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_ConfigChannel(FW_htim3, &oc, HAL_TIM_CHANNEL_2) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_ConfigChannel(FW_htim3, &oc, HAL_TIM_CHANNEL_1) != HAL_OK)
        Error_Handler();

    if (HAL_TIM_PWM_Start(FW_htim3, HAL_TIM_CHANNEL_3) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_Start(FW_htim3, HAL_TIM_CHANNEL_2) != HAL_OK)
        Error_Handler();
    if (HAL_TIM_PWM_Start(FW_htim3, HAL_TIM_CHANNEL_1) != HAL_OK)
        Error_Handler();
}

/* 08005314: called on sleep entry. Stop and de-init TIM3, gate its clock, and drive the three
 * LED pins high as plain outputs (common anode: high = dark, no leakage through the LED). */
void led_pins_park(void)
{
    GPIO_InitTypeDef gpio = {0};

    HAL_TIM_PWM_Stop(FW_htim3, HAL_TIM_CHANNEL_3);
    HAL_TIM_PWM_Stop(FW_htim3, HAL_TIM_CHANNEL_2);
    HAL_TIM_PWM_Stop(FW_htim3, HAL_TIM_CHANNEL_1);
    HAL_TIM_PWM_DeInit(FW_htim3);
    RCC->APBENR1 &= ~RCC_APBENR1_TIM3EN;

    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_HIGH;
    gpio.Pin = PIN_PA4;
    HAL_GPIO_Init(GPIOA, &gpio);
    gpio.Pin = PIN_PA5;
    HAL_GPIO_Init(GPIOA, &gpio);
    gpio.Pin = PIN_PA6;
    HAL_GPIO_Init(GPIOA, &gpio);

    HAL_GPIO_WritePin(GPIOA, PIN_PA4, GPIO_PIN_SET);
    HAL_GPIO_WritePin(GPIOA, PIN_PA5, GPIO_PIN_SET);
    HAL_GPIO_WritePin(GPIOA, PIN_PA6, GPIO_PIN_SET);
}
