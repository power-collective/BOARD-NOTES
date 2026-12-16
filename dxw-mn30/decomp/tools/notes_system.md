# System module: clocks, timers, sleep, ADC, RAM layout

Module files: `src/system.c`, `include/system.h`, `tools/args_system.py`, `tools/system_cov.py`, `tools/proposed_system.txt`.

The readable code in this module is mostly Puya HAL, CMSIS and armcc runtime code. It was identified by comparing it with `py32f0-template/Libraries/PY32F0xx_HAL_Driver` and stays in asm. Only the application-level pieces were ported to C:

- `HAL_MspInit`;
- `HAL_TIM_Base_MspInit`;
- `HAL_TIM_PeriodElapsedCallback`;
- three IRQ handlers;
- the sleep loop;
- the ADC set-up.

The link order is alphabetical by section name (`HAL_RCC_ClockConfig` < `HAL_RCC_GetSysClockFreq` < `HAL_RCC_OscConfig` < `HAL_ResumeTick` < `HAL_SYSTICK_Config` < `HAL_SuspendTick` < `HAL_TIMEx_*` < `HAL_TIM_*` < `HardFault_Handler` …). That order confirms the names of the weak callbacks and handlers, and it is the only basis for the guessed names of the bare `bx lr` handlers (NMI, PendSV, SVC).

## Clocks

- **SystemInit (0x08003D0C), CMSIS.** It sets `RCC_ICSCR = (ICSCR & 0xFFFF0000) | HSI_FS=1 (8 MHz) | factory trim word at 0x1FFF0F04`, then `VTOR = 0x08000000`.
- **24 MHz HSI.** The switch to 24 MHz HSI happens later, in `HAL_RCC_OscConfig` and `HAL_RCC_ClockConfig`. Both are called from the hidden region, so the `RCC_OscInitTypeDef` and `RCC_ClkInitTypeDef` values are not visible.
- **The HSI frequency table at 0x08005A48** is 4 / 8 / 16 / 22.12 / 24 MHz, indexed by `ICSCR.HSI_FS`. The live `HSI_FS=4` (README) selects 24 MHz. It is consistent with the WS2812 NOP timing.
- **HAL_RCC_GetSysClockFreq** (other sources, unused here):
  - HSE_VALUE = 24 MHz;
  - LSI = LSE = 32768 Hz;
  - HSIDIV = `RCC_CR[13:11]`.
- **HAL_RCC_ClockConfig** sets the flash latency (`FLASH_ACR` bit 0), HPRE, SW and PPRE, with 5000 ms timeouts on hidden `HAL_GetTick`. It then sets `SystemCoreClock` (0x200000C0) from AHBPrescTable (0x080059C8) and calls hidden `HAL_InitTick(uwTickPrio)`, with `uwTickPrio` at 0x20000194.
- **HAL_RCCEx_PeriphCLKConfig (0x08001914)** writes `RCC_CCIPR`: PVDSEL, COMP1SEL, COMP2SEL and LPTIMSEL. It is called from the hidden region, so the LPTIM clock source is not visible. It is most likely LSI, which is needed to run in STOP.

## SysTick

- `HAL_SYSTICK_Config` (0x0800207C) sets LOAD = ticks−1, the SysTick priority to 3, VAL = 0 and CTRL = 7. It is reached through hidden `HAL_InitTick`, which is the standard HAL 1 ms tick.
- `SysTick_Handler` (0x08003D02) calls hidden 0x08001748 (`HAL_IncTick`). Its slot is 10 bytes, so it cannot be replaced.
- The sleep loop brackets STOP with `HAL_SuspendTick` / `HAL_ResumeTick`, which clear and set `CTRL.TICKINT`.

## Timers

| Timer | Handle | IRQ (prio) | Started by | Role (from `HAL_TIM_PeriodElapsedCallback`, 0x08002360) |
|---|---|---|---|---|
| TIM1 | `htim1` 0x200001B8 | 13 TIM1_BRK_UP_TRG_COM (0) | `HAL_TIM_Base_Start_IT` in main | **System tick of the application.** It increments `0x200000CC` on every update. While `0x200000F6` (output active) is set, it calls the per-channel step `fn_08004000` / `fn_08003ed0` / `fn_08003f68` for each bit 0/1/2 of `0x200007F9`. On every **2nd** update it runs `fn_080032cc` (display/LED refresh) and then `fn_08002d0c` (input/UI pass), using `0x200000CF` as the ÷2 divider. |
| TIM14 | `htim14` 0x200001F8 | 19 TIM14 (0) | `HAL_TIM_Base_Start_IT` in main | **Coil sense check.** While the output is active, for each channel flagged on (`0x200000F2`/`F3`/`F4` == 1) whose sense pin reads **low** (PA5 / PA4 / PA2 for outputs PA6 / PA3 / PA1): `fn_08004138` (all outputs off), `0x200007FA \|= bit`, `0x200000F5 = 10`, the channel fault byte (`0x200000FC` / `0x20000107` / `0x20000110`) = 5. |
| LPTIM1 | `hlptim` 0x200001A8 | 17 LPTIM1 (0, set in main) | hidden code | Low-power timer. `LPTIM1_IRQHandler` (0x08002918) passes `&hlptim` to hidden 0x080017DE (`HAL_LPTIM_IRQHandler`). The sleep loop disables it at the start of every pass. It is the most likely periodic wake source (see Sleep). |

- **Handles and periods.** `HAL_TIM_Base_Init` (0x080020CC) is called only from the hidden region, so the TIM1/TIM14 prescaler and period values are written by hidden code and **the timer rates are not visible in the readable code.**
- **MspInit.** `HAL_TIM_Base_MspInit` ignores its handle. It enables both timer clocks (APBENR2 bits 11, 15) and both IRQs at priority 0, so it runs once per `Base_Init`, i.e. twice. `TIM_Base_SetConfig` (0x08003D58) knows TIM1, TIM3 and TIM14, as in the HAL.
- **Open:** read `TIM1_PSC/ARR` (0x40012C28/2C) and `TIM14_PSC/ARR` (0x40002028/2C) live to get the tick rates.

## IWDG

`main` (fn_080047a8, read only here) sets up the IWDG:

- `hiwdg` (0x2000019C) = {Instance 0x40003000, Prescaler 3 (= /32), Reload 0xBB8 = 3000};
- then hidden 0x080016E0 is called, and a non-zero result calls hidden 0x080002A0 (error handler).

With the 32.768 kHz LSI the timeout is 3000·32/32768 ≈ **2.93 s**. This matches the live `PR=3, RLR=0xBB8` in `BOOT_TRACE.md`. The sleep loop refreshes it once per wake through hidden 0x08001738(&hiwdg).

## Sleep / STOP (fn_080031fc, `sys_sleep_until_wake`)

Each pass of the loop does the following:

1. `__HAL_ADC_DISABLE(&hadc)`: `ADC_CR &= ~ADEN`, then `ADC_ISR = EOSMP`.
2. `__HAL_LPTIM_DISABLE(&hlptim)`: `LPTIM_CR &= ~ENABLE`.
3. Hidden 0x080005AC, then hidden 0x080002A4. No arguments are set up for either; the C passes stock's leftover r0/r1 to 0x080005AC so that behaviour is identical. Their job is not visible. They probably park pins and/or re-arm the LPTIM.
4. `HAL_SuspendTick`, `HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI)`, `HAL_ResumeTick`.
5. `HAL_IWDG_Refresh(&hiwdg)` (hidden 0x08001738).
6. Wake test on GPIOF IDR. It returns when any of these holds:
   - **PF3 high** (draw sensor);
   - **PF1 ≠ stored level**: exit if (PF1 low and `0x200000E2` == 1) or (PF1 high and `0x200000E2` == 0);
   - **PF2 (button) ≠ stored level**: exit if (`0x20000128` == 0 and PF2 high) or (`0x20000128` == 1 and PF2 low).

   Otherwise it loops back to step 1. A stored value other than 0 or 1 never matches, so that input cannot wake the loop.

The stored values come from the main loop and the button debounce (`fn_080024b4`). The wake rule is "input changed since the last poll", plus draw.

**Wake sources.** Leaving STOP needs an interrupt or event, and the readable code does not configure EXTI. The IWDG keeps counting in STOP and is refreshed only after a wake, so the chip must wake at least every ~2.9 s, or the watchdog resets it. The only interrupt enabled for this in readable code is LPTIM1 (IRQ 17, priority 0), so the most likely periodic wake is the LPTIM, re-armed by the hidden pre-sleep calls. Each such wake polls PF1/PF2/PF3 and goes back to STOP if nothing changed. EXTI wake on the input pins cannot be excluded.

## ADC (fn_080046f4, `adc_init`)

The order is the Puya example `APP_AdcConfig` order:

1. ADC clock on (`APBENR2` bit 20, with the HAL read-back).
2. `hadc.Instance = ADC1`.
3. Hidden 0x08000E88(&hadc). On non-zero status it calls hidden 0x080002A0 (error). This matches `HAL_ADCEx_Calibration_Start` being called before `HAL_ADC_Init`, as in the Puya examples.
4. `Instance` is set again, then `Init` is filled.
5. Hidden 0x080010DC(&hadc) (`HAL_ADC_Init`). Its status is ignored.

`hadc.Init` fields (offsets inside the handle):

| field | value | meaning |
|---|---|---|
| ClockPrescaler +04 | 0x20000000 | ADC_CLOCK_SYNC_PCLK_DIV4 |
| Resolution +08 | 0 | 12 bit |
| DataAlign +0C | 0 | right |
| ScanConvMode +10 | 1 | forward |
| EOCSelection +14 | 4 | EOC per conversion |
| LowPowerAutoWait +18 | 0 | |
| ContinuousConvMode +19 | 0 | single |
| DiscontinuousConvMode +1A | 1 | |
| ExternalTrigConv +1C | 0x1C1 | ADC_SOFTWARE_START |
| ExternalTrigConvEdge +20 | 0 | none |
| DMAContinuousRequests +24 | not written | (.bss = 0) |
| Overrun +28 | 0 | data overwritten |
| SamplingTimeCommon +2C | 6 | 71.5 cycles |

- **Timing.** With PCLK = 24 MHz the ADC clock is 6 MHz, and one conversion is (71.5 + 12.5)/6 MHz = **14 µs**.
- **Channel.** It is selected elsewhere. The README's live `CHSELR = 0x1000` means channel 12, VREFINT.

## RAM layout

The region table at 0x08005A5C (two entries of {src, dst, size, handler}) gives:

- **.data** = 0x20000000..0x2000019B (0x19C = 412 bytes).
  - It is initialised from **32 bytes** at 0x08005A7C by the hidden handler 0x080001B4. Because the source is smaller than the destination, the init data is **compressed**, armlink style.
  - It holds `SystemCoreClock` (0x200000C0), `uwTickPrio` (0x20000194) and the application's initialised variables.
  - The source block contains the 7-segment font bytes, copied to 0x20000163.
- **.bss** = 0x2000019C..0x200006CF (0x534 bytes), zeroed by `__scatterload_zeroinit` (0x08003DF4).
  - It starts with the HAL handles: `hiwdg` 0x19C (12 bytes), `hlptim` 0x1A8 (16), `htim1` 0x1B8 (64), `htim14` 0x1F8 (64), `hadc` 0x238.
  - It ends with the stack. `fw_ram.h` puts the initial SP at 0x200006D0; the README observed SP at 0x20000688..0x200006B8.
- **0x200007F0..0x200007FF**: stock variables outside both regions. They are not initialised at reset, so they survive a warm reset.
  - Used here: `0x200007F9` (channel step mask) and `0x200007FA` (sense-trip fault mask).
  - `main` validates the region with a magic/complement pair (0x5555AAAA at 0x200007F0, its complement at 0x200007FC).

## Hidden entry points called by this module's functions

Named only from the call sites.

| addr | called from | use |
|---|---|---|
| 0x080000F4 | GetSysClockFreq | r0 = HSI freq, r1 = 1<<HSIDIV; r0 used as the quotient (unsigned divide) |
| 0x08000148 | GetSysClockFreq | memcpy of the 20-byte HSI table to the stack |
| 0x080016D4 | ClockConfig, OscConfig | no args; r0 = tick; `now − start > 5000` → HAL_TIMEOUT (`HAL_GetTick`) |
| 0x0800177C | ClockConfig | r0 = `uwTickPrio` (`HAL_InitTick`) |
| 0x08001748 | SysTick_Handler | no args (`HAL_IncTick`) |
| 0x080017DE | LPTIM1_IRQHandler | r0 = &hlptim (`HAL_LPTIM_IRQHandler`) |
| 0x08001738 | sleep loop | r0 = &hiwdg, once per wake (`HAL_IWDG_Refresh`) |
| 0x080005AC | sleep loop | no argument set up; first pre-STOP step |
| 0x080002A4 | sleep loop | no args; second pre-STOP step |
| 0x08000E88 | adc_init | r0 = &hadc (only Instance set); non-zero → error (`HAL_ADCEx_Calibration_Start`) |
| 0x080010DC | adc_init | r0 = &hadc with Init filled; result ignored (`HAL_ADC_Init`) |
| 0x080002A0 | adc_init, main | no args; called on a HAL error status (`Error_Handler`) |

Entry points from the hidden region into this module are listed in `tools/entries.txt`:

- `HAL_LPTIM_Init`, `HAL_MspInit`, `HAL_RCCEx_PeriphCLKConfig`, `HAL_RCC_ClockConfig`, `HAL_RCC_OscConfig`, `HAL_SYSTICK_Config` and `HAL_TIM_Base_Init`;
- `SystemInit`, the scatter-load helpers, and all the exception and IRQ handlers.

## Test notes

- **fn_080031fc.** equiv.py stops at the WFI inside `HAL_PWR_EnterSTOPMode` (unicorn halts there), so all its trials end in "limit". `tools/system_cov.py` patches that WFI to a NOP in both images and changes the GPIOF inputs at the k-th wake. That covers the wake tests and the loop-back: 2160 cases.
- **fn_080046f4.** The equiv.py stub return of 0x08000E88 hashes r0–r3, and r2/r3 are scratch that differ between the builds, so it is marked KNOWN there. `system_cov.py` forces the return to 0/1/3/−1, and both paths match.
