# power module notes (ADC, battery gauge, NVM record store, IWDG, reset cause)

Everything below is read from the disassembly (`src/fw.S`) and checked by emulation
(`tools/equiv.py src/power.c`, `tools/power_cov.py`). Nothing here was measured on hardware in this
session; items that would need a probe are listed under "Open questions".

## ADC configuration (`adc_init` 0x08000240, from `clocks_init`)

Sequence, repeated while `CCSR.CALFAIL` (bit 30) or `CCSR.CALON` (bit 31) is still set afterwards:

1. `RCC_APBRSTR2 |= ADCRST; &= ~ADCRST; RCC_APBENR2 |= ADCEN` (+ a dummy read-back).
2. `hadc.Instance = ADC1`; `CCSR &= ~CALSMP_0; CCSR |= CALSMP_1` (calibration sample time code 2).
3. `adc_calibrate(hadc)` (below); a non-zero result -> `Error_Handler` (hang -> IWDG reset).

Then `HAL_ADC_Init` with:

| field | value | meaning |
|---|---|---|
| ClockPrescaler | 0x30000000 | CFGR2.CKMODE = 3 = PCLK/8 -> 48 MHz / 8 = **6 MHz ADC clock** (Puya `ADC_CLOCK_SYNC_PCLK_DIV8`) |
| Resolution / DataAlign | 0 / 0 | 12 bit, right aligned |
| ScanConvMode | 2 | **backward** scan (CFGR1.SCANDIR = 1): higher channel number first |
| EOCSelection | 8 | end of sequence |
| LowPowerAutoWait / Continuous / Discontinuous | 1 / 1 / 0 | |
| ExternalTrigConv | 0x1C1 | software start |
| DMAContinuousRequests | 1 | circular DMA |
| Overrun | 0 | data preserved |
| SamplingTimeCommon | 7 | 239.5 cycles (but see channel config) |

`HAL_NVIC_SetPriority(12, 0, 0)`, `HAL_NVIC_EnableIRQ(12)` (ADC_COMP).

Analog watchdog: `{WatchdogMode = AWDSGL|AWDEN (0xC00000), Channel = 9, ITMode = 1, HT = 0x6DB
(1755), LT = 0}`. 1755 counts = 2571 mV on the 6000 mV scale; the HAL arms the interrupt but
`HAL_ADC_LevelOutOfWindowCallback` is a `bx lr` stub, so the AWD does nothing. The same
`{0xC00000, 0x6DB}` pair is in the BD0053 firmware (there on VREFINT = "VDD < 2.8 V"): a template
left-over, re-pointed at channel 9.

Channel config through the RAM struct at 0x20000B60 (`fw_ram.h` calls it `hdma_adc`; it is the
`ADC_ChannelConfTypeDef {Channel, Rank = 0x1000, SamplingTime = 6}` -- the real DMA handle is at
0x200012C0, set up by `HAL_ADC_MspInit`): channel 5 then channel 9, SamplingTime 6 = 71.5 cycles.
The Puya `HAL_ADC_ConfigChannel` writes the channel's sampling time into the single SMPR, so the
effective sample time is most likely 71.5 cycles, not the 239.5 of the common field (not verified
on silicon). At 6 MHz: (71.5 + 12.5) / 6 MHz = 14 us per conversion.

`HAL_ADC_Start_DMA(hadc, g_adc_buf, 12)`: **12 half-words** (README says CNDTR = 11: that was the
live count of remaining transfers, the length is 12). With 12 (even) entries and a 2-channel
sequence the phase never rotates, so:

```
g_adc_buf[0..11] at 0x20000AD0 :  even index = FIRST channel of the sequence, odd = second
backward scan over CHSELR = {5, 9}  ->  even = ch9 (PB1), odd = ch5 (PA5)
```

**This inverts the README's assignment** (it assumed forward order: even = ch5). `battery_read`
averages the even entries; the live even values (0x0B7A -> 4305 mV) were the cell, the odd values
(0x0D9E -> 5104 mV) the ~5 V node seen while on USB. So, from the code alone, the battery divider
is on **PB1 (ch9)** and PA5 (ch5) is the 5 V / charger node; the AWD on channel 9 then also sits on
the battery channel, which is what a template "low battery" watchdog would do. The two pins are
both analog in every live frame, so the live data cannot decide this; a probe on PB1/PA5 can. The C
port does not depend on it (it mirrors the indices).

### Calibration (`adc_calibrate` 0x08002B3C, `fn_0800067c` 0x0800067C)

```
for i in 0..4:
    if HAL_ADCEx_Calibration_Start(hadc) != OK: return 1      (HAL sets CR.ADCAL and polls it, 2 ms)
    raw[i] = ADC+0x48                                          (undocumented: calibration result)
    scaled[i] = raw[i] << 9
sort scaled ascending (fn_0800067c: selection sort, signed)
ADC+0x50 = scaled[2] >> 9  (arithmetic)                       median of 5
ADC+0x54 = ADC+0x4C
CCSR |= bit 15
return 0
```
Registers 0x48/0x4C/0x50/0x54 are beyond the CMSIS `ADC_TypeDef` of the PY32F030 (ends at CCSR
0x44); they are vendor calibration-factor registers. `fn_0800067c(int32_t *a, int n)` is a plain
selection sort used only here.

### Conversion-complete callback (`HAL_ADC_ConvCpltCallback` 0x08002D2C)

`g_adc_copy32[idx] = g_adc_buf[idx]` (word array at 0x20000840), `g_adc_cplt_count++` (u8 at
0x200001D9), `idx = (idx + 1) > 7 ? 0 : idx + 1` (u8 at 0x200001D8). Nothing reads the copy or the
counter. Called from the DMA transfer-complete path (`ADC_DMAConvCplt`) and the ADC IRQ handler.

## battery_read (0x08008BBC)

```
sum = buf[0] + buf[2] + buf[4] + buf[6];  mean = sum >> 2
if mean > 4095: return g_batt_mv_avg (0x200002D0, the previous averaged value)
g_batt_raw_avg (0x200003B4) = mean
return (mean * 6000) >> 12                 mV, 6000 mV full scale (divider ~1.82:1 vs 3.3 V)
```
The ">4095" guard can only trigger if the DMA buffer holds garbage (e.g. 0xFFFF before the first
round). `app_main` averages `battery_read()` results (discarding < 2400 mV) into `g_batt_mv_avg`.

## The five mV ladders at 0x080091A0 (`L_080091a0`, 64 half-words)

| offset | entries | mV | description |
|---|---|---|---|
| 0x080091A0 | 21 | 3570, 3600, 3640, 3670, 3700, 3730, 3770, 3800, 3840, 3880, 3920, 3970, 4010, 4050, 4090, 4130, 4170, 4200, 4240, 4270, 4320 | 0..100 % in 5 % steps, **the only ladder the code references** |
| 0x080091CA | 21 | 3400, 3450, 3500, 3550, 3600, 3650, 3680, 3710, 3740, 3770, 3800, 3830, 3860, 3890, 3920, 3950, 3980, 4010, 4040, 4070, 4100 | unreferenced |
| 0x080091F4 | 11 | 3507, 3613, 3661, 3697, 3721, 3756, 3822, 3862, 4002, 4075, 4165 | unreferenced (BD0053-style 0..10 bars) |
| 0x0800920A | 5 | 3600, 3760, 3870, 4020, 4100 | unreferenced |
| 0x08009214 | 6 | 3500, 3600, 3700, 3800, 3900, 4000 | unreferenced |

Only `batt_pct_from_mv` loads `L_080091a0`; no `ldr` in the image targets the other four (they
are reachable only as `L_080091a0 + k`, and no such arithmetic exists). The README's "state-8
screen uses the tables" is therefore indirect: `ui_battery_screen` displays `g_batt_pct`, which
comes from ladder 0 via `batt_pct_from_mv`.

### batt_pct_from_mv(mv) (0x08000CF8)

```
v = mv (signed 32-bit)             if g_charge_state (u16 0x2000036C) != 0
v = (uint16)(mv + 50)              if g_charge_state == 0      (+50 mV load compensation)
i = number of the first 20 ladder-0 entries that are < v  (0..20)
return 5 * i                        0 % at v <= 3570, 100 % at v > 4270; entry 20 (4320) unused
```
Callers always pass a `uint16` value; with a full 32-bit argument the comparison is signed (the C
mirrors that for the equivalence test).

**0x2000036C is not millivolts** (`fw_ram.h g_batt_mv`): every access is a half-word and the
writers store 0, 1 or 2 (`ui_housekeeping`: 2 when the gauge is at 100 %, 1 otherwise, 0 elsewhere;
`session_task`, `fn_08001bb4`, `USART2_IRQHandler`, `app_main` store 0). It is the **charge state**:
0 = discharging/idle, 1 = charging, 2 = full. `batt_gauge_update` reads the real mV from
`g_batt_mv_avg` (0x200002D0, as a half-word).

## Gauge: batt_gauge_update (0x08001F18, from ui_home and ui_state7)

Variables (all stock RAM, names proposed in `proposed_power.txt`):

| addr | name | role |
|---|---|---|
| 0x2000034C u16 | g_batt_pct | the gauge, 0..100, displayed and persisted (NVM word 1) |
| 0x2000034E u16 | g_batt_pct_meas | ladder % of the latest averaged mV |
| 0x20000370 u32 | g_gauge_dec_acc | discharge accumulator: `session_task` adds 4 per tick while the pod is drawing (two conditions), `ui_state1` adds 6 per tick; NVM word 4 |
| 0x2000037C u32 | g_gauge_dec_period | accumulator units per -1 % (README's "display timeout 7000/40000") |
| 0x20000380 u32 | g_gauge_inc_acc | charge accumulator: `session_task` adds 5 per tick while a link byte == 0x10 (charging); NVM word 3 |
| 0x20000384 u32 | g_gauge_inc_period | accumulator units per +1 % (README's "36000/35000") |
| 0x2000043F u8 | g_batt_pct_tens | g_batt_pct / 10 |

Rules, in order:

1. `bias = 3000`, or `5000` if `g_batt_pct < 30`.
2. If `dec_acc >= dec_period`: `dec_acc -= dec_period`; `if pct > 0: pct--`; `nvm_load(g_nvm_slot)`;
   `if g_nvm_pct != pct: nvm_write()`.
3. If `inc_acc >= inc_period`: `inc_acc -= inc_period`; `if pct < 100: pct++`; same NVM re-write.
4. `meas = batt_pct_from_mv((u16)g_batt_mv_avg)`; then the periods from the gap `d = pct - meas`:

| condition | dec_period | inc_period |
|---|---|---|
| pct >= meas + 25 | 33000, then overwritten | 320000, then overwritten (dead case: the next row always applies too) |
| pct >= meas + 20 | 33000 - bias | 60000 |
| pct >= meas + 10 | 38000 - bias | 45000 |
| pct >= meas + 5 | 43000 - bias | 35000 |
| meas >= pct + 20 | 43000 - bias | 10000 |
| meas >= pct + 10 | 38000 - bias | 15000 |
| meas >= pct + 5 | 33000 - bias | 20000 |
| otherwise | 33000 - bias | 27000 |

So the gauge falls faster (shorter dec_period) and rises slower when it reads high against the
voltage, and the other way round when it reads low; below 30 % all discharge periods are 2000
shorter. The live unit (gauge 100 %, dec_period 40000, inc_period 35000) was in the "pct >= meas+5"
row: 4.30 V -> ladder 100 % needs > 4270 (+50) ... i.e. meas 95 at the time of the dump. If the
accumulators count ticks of 4 ms x 4 units, 40000 units ~ 40 s of drawing per -1 %.

5. `g_batt_pct_tens = pct / 10`.

### Boot measurement: batt_sample_task (0x0800099C, from app_main)

Blocking, with the IWDG kicked three times. Block at 0x200007A0 (0x14 B, cleared by app_main):
`+2 tick` and `+6 settle` are counted by `HAL_TIM_PeriodElapsedCallback` (TIM16, 250 Hz; settle
saturates at 200, then tick runs and count is reset with it), `+4 count`, `+8 sum (u32)`, `+C max`,
`+E min`, `+10 last` (mV).

```
settle = 0; kick; wait until settle >= 200 (800 ms); settle = 200; kick
while tick < 110 (440 ms):
    if tick is odd: continue
    count++; last = battery_read(); track min/max (first sample seeds both); sum += last
    if count >= 18: break
kick; sum = (sum - min - max) >> 4; g_batt_pct_meas = g_batt_pct = batt_pct_from_mv((u16)sum)
```
(18 samples, drop the extremes, mean of 16.) In the emulator the ISR does not run, so
`tools/power_cov.py` advances `settle` with a read hook.

### fn_08002104 (0x08002104, from session_task): vestigial second gauge

Same step rule on its own variables (`0x200000D8/DC` charge acc/period, `0x200000D0/D4` discharge
acc/period, `0x20000344` pct, `0x20000346` ladder %), with `batt_pct_from_mv((u16)0x200002CC)`.
**0x200002CC is never written anywhere** (always 0 -> ladder 0 %), and 0x20000344/0x20000346 and
the four accumulators are read by nothing else (`ramscan`). Its period table only updates the
*charge* period, and only when `g_charge_state == 1`: 31000 (pct >= meas+20), 26000 (+10), 21000
(+5, plus an unconditional `dec_period = 15000`), 21000 (meas >= pct+20), 26000 (+10), 31000 (+5),
32000 otherwise. Every `else if (state == 1)` branch for the discharge period repeats the same
condition as its `if` and is unreachable (looks like a copy-paste bug in the vendor source; the
literal 3100 = 0xC1C in the first row is one of those dead values). Harmless: the whole function
has no observable effect.

## NVM record store (0x0800D000..0x0800FFFF, 3 flash sectors = 94 x 128 B)

```
slot 0  0x0800D000 : header {0x12344321, 0x0800D080}  (page programmed from g_nvm_hdr_image 0x200004EC)
slot i  0x0800D000 + 128*i, i = 1..93 : record page
record (8 words, rest of the 128 B page = whatever follows in RAM):
   [0] 0x55AA55AA
   [1] pct        <- g_batt_pct (u16 0x2000034C)        -> g_nvm_pct  0x20000450 (clamped <= 100)
   [2] mode       <- g_mode (u8 0x200001FD)              -> g_nvm_mode 0x20000454 (>= 4 -> 1)
   [3] inc_acc    <- g_gauge_inc_acc 0x20000380          -> 0x20000458 (fw_ram.h g_nvm_f3)
   [4] dec_acc    <- g_gauge_dec_acc 0x20000370          -> 0x2000045C (g_nvm_f4)
   [5] slot index <- g_nvm_slot_idx 0x20000460 (1..93)   -> 0x20000460 (g_nvm_f5)
   [6] reason     0x666 if g_hold_ctr >= 11 or g_idle_ctr >= 1900 (going to sleep), else 0x444 -> 0x20000464 (g_nvm_f6)
   [7] 0x12345678
```
Live record `{100, 1, 1115, 4156, 68, 0x444}`: slot 68 (0x0800F200), normal save.

* **`nvm_write`** (0x080069A0): `Unlock; erase page g_nvm_slot; Lock;` then `idx = idx < 93 ?
  idx+1 : 1`, `g_nvm_slot = 0x0800D000 + idx*128`, build the record in `g_nvm_wr_image`
  (0x200010B0..0x200010CF), `Unlock; erase page g_nvm_slot; program page (src 0x200010B0, dst
  g_nvm_slot); Lock; verify`. The old record is erased **before** the new one is programmed, so at
  most one valid record exists; a power loss in between leaves none (then `nvm_find_latest` loads
  whatever `g_nvm_slot`'s .data initial value 0x0800D080 points at and the magic check fails).
  Wear: 93 slots round-robin, each save = 2 page erases.
* `nvm_program_page(src, dst)` (0x080006E2): **argument order is (RAM source, flash destination)**
  (fw_app.h had it reversed). `HAL_FLASH_Program(PAGE, dst, src)` retried until it returns OK; the
  loop bound is `dst + 4` with a 128 B stride, so one page. The HAL page program masks interrupts,
  writes 32 words and sets PGSTRT on the last.
* `fn_080006ba(addr)` (0x080006BA): page erase `{TypeErase 2, PageAddress, NbPages 1}`,
  `Error_Handler` on failure. `fn_0800070c()`: sector erase `{TypeErase 0x800 (CR.SER),
  SectorAddress 0x0800D000, NbSectors 3}` = the whole store.
* `fn_0800073c(base)`: blank check of 0x3000 bytes, `Error_Handler` on any word != 0xFFFFFFFF.
* `fn_0800075e(a, b)`: the "verify" compares **only the first word** (loop `for (i = 0; i < 4;
  i += 4)`): a programming failure in words 1..31 is not detected.
* **`nvm_format`** (0x08006A88): `Unlock; erase all; blank check; program header from
  g_nvm_hdr_image; Lock; verify word 0`. `g_nvm_hdr_image[0] = 0x12344321` is .data (initialised
  by the scatter load); `[1] = 0x0800D080` is stored by `nvm_find_latest` right before formatting.
* **`nvm_find_latest`** (0x08006B6C, boot): copies the header magic to 0x200012B0; if it is not
  0x12344321 -> set `g_nvm_hdr_image[1]`, `nvm_format()`, return (nothing loaded). Else scan slots
  1..93 (magic copied to 0x200012B4), stop at the **first** 0x55AA55AA, `g_nvm_slot = its
  address` (unchanged if none found), `nvm_load(g_nvm_slot)`.
* **`nvm_load(rec)`** (0x08006AB8): copies the 8 words to `g_nvm_rd_image` 0x200010D0..0x200010EF,
  returns 0 unless `[0] == 0x55AA55AA && [7] == 0x12345678`; else fills the six RAM fields (pct
  clamped to 100, mode 0..3 else 1) and returns 1. Callers (`batt_gauge_update`, `app_main`,
  `session_task`, `button_task`, `ui_housekeeping`) ignore the return value.

### Warm-restore record at 0x200010B0

0x200010B0..0x200010CF is the **write image** (what `nvm_write` last programmed); 0x200010D0..
0x200010EF is the **read image** (what `nvm_load` last parsed). `app_main` tests
`[0x200010D0] == 0x55AA55AA && [0x200010EC] == 0x12345678` together with `RCC_CSR.IWDGRSTF` to
restore the gauge/mode/counters from SRAM after a watchdog reset without touching flash. The read
image is the whole record, so the restore sees the same fields as a cold load would.

## IWDG (`iwdg_init` 0x08005A58)

`hiwdg = {IWDG, Prescaler = 3 (/32), Reload = 4000}`: LSI 32.768 kHz / 32 = 1024 Hz -> **3.9 s**
(the HAL writes KR 0xCCCC, 0x5555, PR, RLR, waits SR == 0 (48 ms), KR 0xAAAA). Kicked by
`HAL_IWDG_Refresh(hiwdg)` in the main loop, three times inside `batt_sample_task`, and in the long
draws / sleep path.

## Reset cause (`reset_cause_capture` 0x0800291C, from clocks_init)

`g_reset_flags (0x200001F8) = RCC_CSR & 0xFF000000; RCC_CSR |= RMVF (bit 23)`. Bit 29 = IWDGRSTF
(the live 0x20000000 = last reset was the watchdog), 30 = WWDGRSTF, 31 = LPWRRSTF, 28 = SFTRSTF,
27 = PWRRSTF, 26 = PINRSTF, 25 = OBLRSTF.

## Testing notes

* `tools/equiv.py src/power.c -n 2000`: 18 OK, 2 KNOWN (`adc_calibrate`, `batt_gauge_update`),
  both single-trial artefacts of random pointers into code (reasons in `tools/args_power.py`).
* `tools/power_cov.py 1000`: all 20 OK with planted NVM images and sane HAL state; `adc_init`,
  `iwdg_init`, `nvm_format`, `nvm_write` run to completion there (read hooks make the HAL's
  CR.ADCAL poll finish and emulate the flash erase; see the file header).
* Planted bugs: slot-wrap `<` -> `<=` in `nvm_write` (random run: not caught -- 93 never appears
  in biased RAM; directed harness: caught), `RMVF` bit 23 -> 24 in `reset_cause_capture` (caught
  by both), ladder bound 20 -> 21 in `batt_pct_from_mv` (caught by the random run).

## Open questions

* Which pin carries the battery divider: the backward scan says the even DMA entries used by
  `battery_read` are **ch9 = PB1**, the README says ch5 = PA5. Needs a probe (or a look at the
  pod's divider), not more disassembly.
* What the undocumented ADC registers 0x48..0x54 are (calibration factors by behaviour).
* The units of the gauge accumulators (ticks of 4/5/6 per 4 ms tick) and whether the periods are
  meant as seconds-ish of drawing; only `session_task`/`ui_state1` can tell.
* Why `fn_08002104` exists; whether an earlier firmware fed 0x200002CC (e.g. with the pod's
  reported voltage).
* `HANDLE_FIXUPS` in `tools/equiv.py` points `hadc.DMA_Handle` at 0x20000B60 (the channel config);
  the real handle is 0x200012C0 (`HAL_ADC_MspInit`). Harmless for the random test, fixed locally in
  `power_cov.py`.
