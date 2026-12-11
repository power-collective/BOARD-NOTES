# fire module -- BD0099 pod: hardware and behaviour notes

Source: `src/fire.c` (C port, equivalence-tested), stock asm in `src/fw.S`. All numbers are from
the code; "ms" assume the 1 kHz SysTick (SysTick_Handler sets event bit 1 every 5 ticks, so
`fire_state_machine` runs every **5 ms**).

## Pins touched by this module

| Pin | Use |
|---|---|
| PA1 | TIM1_CH4 (AF13), P-FET gate, idle high = coil off. Sleep: plain OUT_PP driven high, TIM1 clock gated (`fn_08004ba8`) |
| PB5 | draw sensor, high = drawing (`GPIOB->IDR & 0x20`), ignored while `g_draw_inhibit` (0x20000239) != 0. Sleep: EXTI rising, IRQ 7 prio 1 (`fn_080046fc`) |
| PA2 | read once at re-arm (`GPIOA->IDR & 4`). Elsewhere (input_debounce, not this module) PA2 low = docked on the base: debounced into `g_sys_flags` bit1. Sleep: EXTI falling + pull-up, IRQ 6 (`fn_080047c0`) = docking wakes the pod |
| PA3 | open-drain output. `pa3_enable_write(on)`: on != 0 drives it LOW, on == 0 releases it. Both callers (board_init, sleep prep `fn_080047c0`) pass 1, nothing ever passes 0, so **PA3 is held low for the whole life of the app**. What it gates is not decidable from firmware; candidates are an enable/PROG pin of the 5-pin charger U6 or a sense-divider bottom. Needs a continuity check on the board. |
| PA0 | ADC ch0, coil sense (see coil check) |

## Fire state machine (`fire_state_machine`, 0x08004464)

Input byte: bit1 = PB5 high and not inhibited. `g_input_edges = (prev ^ cur) & cur`, `g_input_prev = cur`.

States are implicit in `g_fire_armed` (0x20000238), `g_draw_ms` (0x2000023C), `g_idle_ms` (0x20000240):

**Rising edge** (draw starts): `g_sleep_idle = 0`, `g_idle_ms = 0`; if not armed: nothing.
`g_rest_mv = g_batt_mv`; if < **3600 mV**: disarm, `FLAG_LOW_BATT` (0x200001AD bit1),
`FAULT_LOW_BATT` (0x200001AE bit1), signal 3, done. Otherwise `coil_check()`; if it fails, done
(it already disarmed and signalled). Else `fn_08005614()` picks the setpoint ceiling, setpoint =
ceiling, `heater_compute_duty()` (first PWM), signal 2.

**Held** (prev bit1 still set): if armed: `g_sleep_idle = 0`, `g_draw_ms += 5` (saturates at
20010); at exactly **6000 ms**: heater off, disarm, credit usage, `g_draw_ms = 0`,
`FAULT_TIMEOUT` (bit4), signal 4, return. Every **20 ms** (`g_draw_ms % 20 == 0`): at 60 ms the
ceiling is re-picked (setpoint reset to it), then `heater_compute_duty()`. If not armed while held:
`g_draw_ms = 0`, heater off. Then `g_idle_ms = 0`.

**Released**: if `g_draw_ms >= 600`: `g_long_puffs++` (0x200001BC). If `>= 100 ms`: credit
`(g_draw_ms + 50) / 100` tenths of a second to both `g_usage_counter` (0x200001C0) and
`g_usage_counter2` (0x20000250, never read), `g_usage_pct = usage_pct(g_usage_counter)`. If the
draw was non-zero: signal 1. `g_draw_ms = 0`; `g_idle_ms += 5` (cap 4020). At exactly
**500 ms after release**: re-arm (`g_fire_armed = 1`), clear `FLAG_SHORT|FLAG_OPEN`
(FLAG_LOW_BATT stays), battery < 4300 mV sets `g_sig_flags` bit0; if `g_sig_flags` bits 1 and 0
and PA2 high (not docked): clear bit1, signal 7. Heater off on every released tick.

Cut-offs summary: 3600 mV at the draw edge; 6000 ms per draw; coil short/open; runtime
< 2850 mV in battery_mv (only if `g_sys_flags` bit0, see below); a cut-off / fault locks firing
until 500 ms after PB5 is released (low battery: until the flag is cleared elsewhere).

Signals: `fn_08004e38(code)` (other module) starts a PB7 open-drain pulse train to the base:
1 draw end, 2 fire start, 3 low battery refused, 4 6 s timeout, 5 short, 6 open, 7 re-arm while
undocked with bits 0+1 of `g_sig_flags`.

## Coil check (`coil_check`, 0x08001E04)

1. clear FLAG_SHORT / FLAG_OPEN;
2. `heater_set_duty(period)` -> CCR4 = 0 -> **coil fully on**;
3. `delay_loop(80)` = 80 x 44-iteration nop loop, roughly 0.3-0.4 ms at 48 MHz;
4. sum the 4 **PA0** samples of the snapshot at 0x200001D4 (odd half-words), `g_load_mv = g_batt_mv`;
5. heater off; avg = sum / 4 (sum is u16, cannot overflow for 12-bit samples);
6. avg < `g_short_thresh` (0x200001BA, set to **3780** by app_main) -> short: disarm, FLAG_SHORT,
   FAULT_SHORT (0x08), signal 5; else avg > **4029** -> open: FLAG_OPEN, FAULT_OPEN (0x20), signal 6;
7. returns 1 only if neither flag is set.

PA0 is ratiometric to VDD (= battery), so the window is 92.3 %..98.4 % of the cell voltage with
the FET on: open coil = no drop (node at the rail, ~4095), short = node pulled far down.

Caveat (stock behaviour): the samples come from the copy battery_mv made at the last DMA
complete. One DMA round is 8 conversions with SMP=7 at PCLK/4; whether a fresh copy lands inside
the 0.3-0.4 ms window is a timing question -- if not, the check judges a pre-drive sample.
Worth measuring on hardware with a dummy coil.

## Constant-RMS regulation

- `heater_duty_from_ratio(target, vbat)`: if vbat <= target -> 100. Else
  q = 1000 * target / vbat, walk i = 100 down while LUT[100 - i] > q, LUT[k] = 1000 sqrt(1 - k/100)
  (stock table at 0x08005964). Result i ~ 100 (target/vbat)^2, so delivered power = target^2 / R:
  **the setpoint is an RMS voltage in mV**. (q < 100 walks off the table; impossible for real
  values, and the C port reads the very same stock table so even that path matches.)
- `heater_compute_duty` (every 20 ms): uses **`g_load_mv`** (0x2000024C, battery under load), not
  the resting value. If load < 3100 mV and setpoint > 2000: setpoint -= 200 (floor effectively
  1800). Else if load > 3200 and setpoint < ceiling: += 100. duty counts = (period / 100) x i.
  Not armed -> duty 0.
- Setpoint ceiling `g_setpoint_max` (0x200000DE) from `fn_08005614` (not this module): **3000 mV**
  normally, 3350 / 3100 mV (the latter after 20000 tenths = 33 min of use) in the PB6-gesture mode.
- `g_load_mv` sources: coil_check (resting copy at draw start) and battery_mv (when the TIM1 update
  ISR flagged a new period and TIM1 CNT > 15000, i.e. in the last ~6 % of the period, where the FET
  is on for any duty > 6 %).

## PWM (`heater_tim1_init`, `heater_set_duty`, `heater_off`)

Target 3000 Hz. mhz = SystemCoreClock / 1e6; prescaler = 1 (2 if mhz > 48); period =
SystemCoreClock / 3000 / prescaler -> at 48 MHz **PSC = 0, ARR = 15999, period 16000 counts**
(stored at 0x200000DA; fw_ram.h calls it g_duty, it is the period). PWM1, CH4 only, initial
CCR4 = period (off), polarity high, BDTR MOE via HAL_TIM_PWM_Start; TIM1 update interrupt (IRQ 13,
prio 0) enabled: its handler sets `g_sys_flags` bit2 every period.
`heater_set_duty(v)`: CCR4 = period - min(v, period). `heater_off`: CCR4 = period, TIM1 CNT =
period - 1 (forces the update at once), clears 0x200000DC.

## ADC (`adc_init`) and the DMA slot order

- ADC reset pulse + clock (RCC APBRSTR2/APBENR2 bit 20). Calibration with CCSR CALSMP = 0b10,
  **repeated until CCSR bits 30 (CALFAIL) and 31 both read 0**.
- Init: PCLK/4, 12-bit, right aligned, **ScanConvMode = 2 = ADC_SCAN_DIRECTION_BACKWARD**,
  EOSEQ, LowPowerAutoWait, continuous, software trigger, DMA continuous (circular), overrun
  overwrite, SMPR 7.
- Analog watchdog: single channel **12 (VREFINT)**, IT mode, low 0, high `g_awd_vref_high`
  (0x2000024E = 0x69E = 1694 from app_main -> trips below 4914000/1694 = **~2900 mV** VDD).
  Matches the live `CFGR1 = 0x30C07007`.
- Channels 12 then 0 (ADC_RANK_CHANNEL_NUMBER), live `CHSELR = 0x1001`.
- `HAL_ADC_Start_DMA(buf 0x200001C4, 8)`. NVIC: DMA1_Ch1 (9) prio 0/1, ADC_COMP (12) prio 0.

**Slot order, settled:** a backward scan converts the highest channel first, so every sequence
is ch12 then ch0: the buffer is **[VREFINT, PA0, VREFINT, PA0, VREFINT, PA0, VREFINT, PA0]**.
This agrees with the live capture `[1162, 168, 1162, 168]` and with the code: battery_mv medians
column 0 (`adc_sort_average(0)`), coil_check reads the odd half-words. The single capture where
the "PA0" slot read 1162 is most likely a torn read (snapshot taken by the debugger while DMA was
mid-buffer / the sequence restarted) -- the firmware never depends on it being otherwise.

## Battery (`battery_mv`, every DMA transfer-complete, ISR context)

`HAL_ADC_ConvCpltCallback` (= `fn_08001ff0`) -> battery_mv: copy the 8 samples to 0x200001D4,
VREFINT median = mean of the middle two of 4 sorted samples, **mV = 4914000 / vref**
(4914000 = 1200 mV x 4095; vref 0 gives 0xFFFF like the stock divider). Stored at
`g_batt_mv` (**0x20000248**, not 0x20000244+... as the board notes' "[+4]" implies --
0x20000244 + 4 is the same address). Then the load sample (above). Then the runtime cut-off: if
FLAG_LOW_BATT not yet set, `g_sys_flags` bit0 set and mV < **2850**: counter 0x200000D9++ and at
>= 1 (i.e. immediately): disarm, heater off, FLAG_LOW_BATT. **No code sets `g_sys_flags` bit0**
(app_main only clears event bits, input_debounce uses bit1, TIM1 ISR bit2), so this cut-off
appears dead; the ADC watchdog (~2900 mV) and the 3600 mV draw-edge check are what actually
protect the cell (the watchdog interrupt lands in `fn_0800274c` = HAL_ADC_LevelOutOfWindowCallback, another module). A scan of every literal-based byte store to 0x20000244 finds only bit1 (input_debounce) and bit2 (TIM1 ISR) set. Unverified: a writer could hide in code not yet ported.

The ADC callbacks: `fn_0800130c` = ADC_DMAError -> `fn_08001ffa` HAL_ADC_ErrorCallback (empty);
`fn_08001ffe` = HAL_ADC_MspDeInit (empty, from HAL_ADC_DeInit); `fn_08001ffc` =
ConvHalfCpltCallback (empty, not ported).

## Usage and the config page

`usage_pct(t)`: 100 % below 800 tenths (80 s of heating), then -1 % per 212 (21.2 s), 0 % at
22000 (36.7 min). `cfg_load` (from app_main at boot) reads 3 words at **0x0800F000** into
0x20000260..0x20000268 and returns word 1 iff word 0 = 0x55AA55AA, word 2 = 0x12345678 and word 1
> 1000 -- the sibling's saved usage counter. **Nothing writes it on BD0099**: the only flash
erase/program path is `dfu_erase_boot_marker` (page 0x08000F80). The page is erased in the dump,
so cfg_load returns 0 and usage restarts at 100 % on every reset; `g_usage_counter2` (0x20000250)
looks like the remnant of the save path (accumulated, never read).

## Sleep-path helpers ported here (they belong to enter_sleep, not to firing)

- `fn_080047c0`: PA3 input then immediately OD-low again (pa3_enable_write(1)), gpio_park_b_,
  PA2 EXTI falling + pull-up (dock wake), IRQ 6 prio 1.
- `fn_08004ba8`: PWM stop/de-init, TIM1 clock off, PA1 OUT_PP high.
- `fn_080046fc`: PB5 EXTI rising (draw wake) or plain input when inhibited; IRQ 7 prio 1. Stock
  quirk: inhibited branch leaves Pull uninitialised; on the real path the stack slot holds 0 left
  by fn_08001f48 (same frame shape, called just before), so NOPULL. The port writes 0 explicitly.
- `fn_08004768(n)`: LPTIM1 single-shot: IER |= ARRMIE, CR disable, delay_loop(20), enable,
  ARR = n << 8, CR |= SNGSTRT -> wake after n x 256 LPTIM clocks.

## Open questions

1. What PA3 (held low) is wired to.
2. Whether `g_sys_flags` bit0 has a setter (2850 mV cut-off alive or dead).
3. Coil-check timing: does a DMA round complete inside the ~0.35 ms drive window? Measure CCR4
   and the snapshot with a dummy coil.
4. 0x200000DC is cleared by heater_off and never read here.
