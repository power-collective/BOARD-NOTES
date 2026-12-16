# BD0053_V05 — Operating Modes, State Machines & Peripheral Configuration

> **Errata 2026-12-05 (C port, `decomp/`):** SYSCLK is 48 MHz (PLL), so the heater PWM is 2 kHz.
> MODE 2 is a timed "notify" screen, not charging. The UI sub-state table (§3) is off by one.
> PA3 is high while drawing. 0x20000110 is lifetime heating ms (liquid %). See `README.md`
> "Corrections from the C port" and `decomp/src/*.c`.


Integrated from a full-firmware sweep (state machine, ISRs/vector table, EXTI/NVIC/low-power/IWDG,
and TIM1 heater analysis). Companion to `bd0053_v05_channel_map.md` (display), `_led_control.md`
(protocol), `_callgraph.md` (display call graph).

Confidence convention: **verified** = read directly from disassembly; *inferred* = interpretation.
Addresses are absolute (load base 0x08000000). GPIOA=0x50000000, GPIOB=0x50000400, GPIOF=0x50001400.

---

## 1. Two-level state architecture

The firmware has **two** distinct selector bytes (earlier drafts conflated them):

| Var | Name | Values | Dispatched by |
|---|---|---|---|
| `0x200000f0` | **top-level MODE** | 0=idle/standby (charging handled here), 1=firing/heating, 2=notify: timed fault/status screen ([decomp/src/modes.c:30](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/modes.c#L30)) | main loop `fcn.080068a8` |
| `0x2000014d` | **UI/display sub-state** | 0–13 | `fcn.08001c98` (jump table) |
| `0x200000f2` | **3-way switch position** | 0/1/2 (from PA2 ADC) | gates behavior everywhere |

`fcn.080001f0` (reset vector target) is **not** main — it's a tiny RAM/vector init that tail-calls
the real main at **`fcn.080068a8`**.

### Main super-loop `fcn.080068a8` (verified, no WFI in the hot loop)

```c
main() {
  clock/periph init (fcn.080037fc, 0800613c, 08000c72);
  seed ADC baseline; 10-sample warm-up average -> smoothed level @0x20000130;
  @0x200000f0 = 2; @0x200000f2 = 2 (defaults);
  fcn.08005290();  fcn.08005244(0);          // heaters off, display init
  for (;;) {
    switch (@0x200000f0) {                     // TOP-LEVEL MODE
      case 0: fcn.08005a60(); break;           // IDLE/STANDBY
      case 1: fcn.08004d00(); break;           // FIRING/HEATING
      case 2: fcn.08001ddc(); break;           // CHARGING
    }
    if (flags@cc bit5) { sample+avg ADC ring @0x20000328 >>3 -> @0x20000130; }
    if (flags@cc bit1) { fcn.080037d4(); }     // IWDG kick + TIM reconfig
    if (@0x2000014d != 4 && @0x200000f0 == 0) fcn.0800084c(1);  // charger poll (idle only)
    // IWDG also kicked at 0x080062c0 / 0x08006a46
  }
}
```

Sleep (`SCB.SLEEPDEEP + PWR_CR bit14 + WFI`) exists at `fcn.08003930` and is called from
`0x080060a6` — reachable from init/idle paths, but the steady busy-loop above does not itself WFI.
So the device is mostly a polled superloop with a Stop-mode path available for deep idle.

---

## 2. Top-level MODE transitions (`0x200000f0`) — verified

| From | To | Trigger | Addr |
|---|---|---|---|
| 0 idle | 1 fire | PA3 pressed + puff-count@0x108>4 + battery OK (`fcn.0800581c`); ADC-DMA armed | 0x8005bc4 |
| 0 idle | 2 chg/lock | PA3 pressed but batt/atomizer check fails; or f2==1 & hold-confirm@0x10f==1 | 0x8005bd0 / 0x8005b12 |
| 1 fire | 2 | ext-stop ec.bit0 / duration>9000 ticks / low-batt (`fcn.08005a14`==0) / release & batt%>5 | 0x8005002/506a/51a8 |
| 1 fire | 0 | puff released (PA3 high) & batt% ≤ 5 | 0x80051c2 |
| 2 chg | 0 | charge threshold reached OR charger removed (all detach paths) | 0x8001e94 … 0x22ae |

**Modes in plain language:**
- **IDLE/STANDBY (0):** display idle screens, poll puff sensor + charger, run the idle-animation
  timing ladder and the safety auto-cutoff timer. Promotes to fire on a valid puff.
- **FIRING (1):** heater PWM active, live battery/puff gauge on the display, four independent
  stop conditions (external stop, >9000-tick max duration, low-battery, puff release).
- **CHARGING (2):** battery-fill animation 0→100%, entered via the charger-detect flag path,
  exits to idle on full or unplug.

---

## 3. UI sub-state machine (`0x2000014d`, dispatcher `fcn.08001c98`)

Thumb jump table (helper `fcn.0800686c` reads a byte table after the `bl`). Each case renders a
display frame via the panel pipeline then returns.

| State | Handler | Meaning |
|---|---|---|
| 0 | 0x1cba | blank panel, then set state=6 |
| 1 | 0x1cb0 | active-puff gauge digits (firing display) |
| 2 | 0x1cc2 | `fcn.08001760` rolling/animated counter |
| 3 | 0x1cc8 | `fcn.08000e1c` switch-pos-1 idle screen |
| 4 | 0x1cce | boot/rolling — **main skips charger poll here** (boot-anim guard) |
| 5 | 0x1cd4 | `fcn.080011e8` boot animation |
| 6 | 0x1cda | steady idle screen, re-sets state=6 |
| 7 | 0x1d48 | nop / transient hold |
| 8 | 0x1cec | high-power screen (switch pos 2) |
| 9 | 0x1d04 | `fcn.08001034` puff/charge animate-in |
| 10 | 0x1d0a | `fcn.08001974` charging animation frame A |
| 11 | 0x1d10 | charging animation frame B, set state=6 |
| 12 | 0x1d2c | full render, set state=6 |
| 13 | 0x1d4a | nop |

(Full writer table — who sets 0x2000014d and when — is in the state-machine agent notes; key ones:
charger attach/detach in `fcn.0800084c` sets 0/9/2/3 by switch position; firing entry in
`fcn.08004d00` sets 1 or 9; idle ladder in `fcn.08005a60` cycles 7/0/8/6.)

---

## 4. Heater = TIM1 hardware PWM (the important correction)

The heaters are **not** GPIO-toggled — they are TIM1 PWM outputs:

| Signal | Pin | Alt-Func | TIM1 channel | Note |
|---|---|---|---|---|
| Heater ch1 | **PA11** | AF2 | **TIM1_CH4** | active-low drive |
| Heater ch2 | **PB3** | AF1 | **TIM1_CH2** | active-low drive |

**Power control — `fcn.080059e0` (set duty), verified:**
```c
void heater_set_power(int pct) {          // pct = 0..100
    if (pct > 100) pct = 100;
    uint16_t duty = pct * 5;              // lsls#2+add => ×5, range 0..500
    tim1->CCRx = 500 - duty;              // 0x1F4 - duty  (ACTIVE-LOW: 100% pct => CCR 0)
}
```
- **ARR = 500** (proven: off-state writes CCR = 0x1F4 = 500; full-on writes 0).
- CCR write is at `fcn.08002414` → `str r0,[TIM1+0x38]` (**CCR2 region**, CH2/PB3 path);
  a sibling `fcn.08002420` writes `[TIM1+0x00]` (CR1, master enable/CCxE gate).
- **Heater OFF `fcn.080056bc`:** sets CCR to 500 (0% duty, active-low) and disables the channel.
- **TIM1 timebase resolved (verified):** `fcn.08006400` builds the base-init struct and
  `HAL_TIM_Base_SetConfig` writes `PSC = struct[+0]` → `[TIM1+0x28]` and `ARR = struct[+8]` →
  `[TIM1+0x2C]` at `0x08006528/2c`. The immediates are **PSC = 0x2F = 47** (`0x0800642e`) and
  **ARR = 0x1F3 = 499** (`0x08006426`, `0xFF+0xF4`). (The duty math's 0x1F4=500 is the CCR
  full-scale = ARR+1.) So the counter runs at `TIM1_clk/48` and rolls over every 500 counts.
- **Clock tree: SYSCLK = 48 MHz** (HSI 24 MHz, PLL ×2; the C port shows `SystemClock_Config` turning
  the PLL on with HSI as its source, [decomp/src/system.c:237](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/system.c#L237)). This section first read 24 MHz,
  from the HSI setting alone, and called it "confirmed on hardware", but no measurement is recorded.
  What that reading found: `HAL_RCC_GetSysClockFreq`
  returns one of two inline literals — **24000000** (`0x08003dd4`) or 48000000 (`0x08003dd8`) —
  selected by `RCC_CFGR[15:13]` (`>>0xd`, read at `0x08003d26`), the PY32 HSI_FS field. Boot OscConfig
  (`fcn.080060c0`, `0x08006100`) loads the factory HSI calibration halfword and OR's in bit15,
  programming the **24 MHz** HSI point, which is the PLL input. APB/timer prescaler = 1, so
  timer_clk = SYSCLK = 48 MHz. TIM16 (PSC=47/ARR=1000): 48e6/48/1001 ≈ **1 kHz** (1.001 ms).
- **Heater PWM frequency = 2 kHz**: 48 MHz / (PSC+1=48) / (ARR+1=500) ([decomp/src/fire.c:70](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/fire.c#L70)),
  active-low at the gates; coil A (CH2) `CCR2 = 500 − pct×5`, coil B (CH4, low polarity) `CCR4 = pct×5`.
- The "IRQ9" armed at fire-start (`fcn.08003904(9)`) is **DMA_CH1 = ADC-via-DMA** (IRQ9 on this
  part is DMA_CH1, confirmed by the vector table), i.e. it starts continuous coil/battery ADC
  sampling during the puff — **not** the heater drive, which is autonomous TIM1 hardware PWM.
  This reconciles the earlier "IRQ9 heater" note.

Duty source: battery-sag-compensated power level derived from the 3-way switch position and the
smoothed ADC level (`@0x20000130` → interpolated `@0x2000013c`). So the switch sets target power,
firmware trims PWM duty against measured battery voltage — standard regulated-wattage behavior.

---

## 5. Interrupt / timing architecture (verified)

**Vector table** (thumb bit cleared; `0x080000ea` = `b .` trap stub → unused):

| Vector | Handler | Role |
|---|---|---|
| SysTick | 0x0800616a | **1 ms system tick** → `uwTick @0x20000218 += @0x20000220` |
| RTC (IRQ2) | 0x08005784 | HAL_RTC_IRQHandler (alarm/wakeup) |
| EXTI0_1 (IRQ5) | 0x08001d8c | line 0 (a GPIOF pin) |
| EXTI2_3 (IRQ6) | 0x08001da8 | **lines 2 & 3 — PA2 (switch), PA3 (puff)** |
| EXTI4_15 (IRQ7) | 0x08001dc8 | falls into big dispatcher `fcn.08001ddc` |
| DMA_CH1 (IRQ9) | 0x08000c38 | ADC-via-DMA (coil/battery sampling) |
| ADC_COMP (IRQ12) | 0x0800049c | HAL_ADC_IRQHandler, EOC/overrun, 5 ms guard |
| LPTIM1 (IRQ17) | 0x08004ab4 | low-power wake timer (EXTI line 29) |
| TIM16 (IRQ21) | 0x08006374 | **1 kHz periodic** (ARR=1000, PSC=47 → 48 MHz/48/1000) |

**Enabled IRQs (NVIC ISER via `fcn.08003904`):** EXTI0_1, EXTI2_3, EXTI4_15 (all prio 1),
ADC_COMP, LPTIM1, TIM16, SysTick (prio 3). RTC/DMA_CH1 handlers present, enable sites not
positively located (*likely enabled*).

**EXTI edges (verified from HAL_GPIO_Init config structs at 0x08004b80):**
- **PA3 (puff sensor) = EXTI3, RISING edge only** — active-high puff, interrupt on press.
- PA2 (switch) = EXTI2, both edges.
- EXTI0 = a port-F pin, falling edge (charger/VIN-related, *inferred*).

**Tick timebases:** SysTick = 1 ms (`SysTick_Config` @0x08004454, LOAD = SystemCoreClock/1000 − 1 =
**23999** as first read; that value is the 24 MHz HSI figure, so it is likely the HAL_Init setting from before the PLL switch, not re-checked; CTRL=7).
The ms thresholds in §5b are counted in TIM16 ticks (1.001 ms at 48 MHz), not SysTick.
TIM16 = 1 kHz second cadence. LPTIM1 = Stop-mode wake. `HAL_GetTick` = `0x08003770` reads
`@0x20000218`. ISR→main handoff: EXTI writes state byte + edge counter `@0x20000104` + flags
`@0x200000cc`; main polls those.

**Low-power:** `fcn.08003930` sets SLEEPDEEP + PWR_CR bit14 (Stop, not Standby — no PDDS) then WFI
(or SEV/WFE/WFE). Wakes on LPTIM1 + EXTI (incl. PA3 puff).

**Watchdog:** IWDG **started and actively kicked**. PR=3 (/32), RLR=4000 → ~3.2–3.9 s timeout
(LSI-dependent). Init `fcn.08004a88`; refresh `KR=0xAAAA` at `fcn.080037d4`, called from main loop.

---

## 5b. Real-world timing (SYSCLK = 48 MHz, 1 ms TIM16 tick)

The state-machine thresholds are counted in loop "ticks" gated by the tick-pending flag
(`0x200000cc` bit0), set once per ms by the TIM16 callback ([decomp/src/system.c:131](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/system.c#L131)). They resolve to clean round seconds, which both
confirms 1 tick = 1 ms and reveals the real timeouts:

| Threshold (ticks) | Seconds | Meaning |
|---|---|---|
| 9000 (fire >9000) | **9.0 s** | **max-puff safety cutoff** (standard regulatory auto-shutoff) |
| 3000 (idle, f2==0) | 3.0 s | short auto-cutoff in low/off switch position |
| 20000 (idle) | 20.0 s | idle on-time auto-cutoff |
| 2000 / 6000 / 8000 | 2 / 6 / 8 s | idle UI-animation ladder (states 7 / 0 / 8) |
| 10000 / 15000 | 10 / 15 s | idle→sleep re-poll interval (switch-dependent) |
| 3000 / 5000 | 3 / 5 s | charging animation frame cadence |
| 60000→20000 wrap | 60 s | free-running idle counter `ctr104` |

Heater PWM: **2 kHz**, 0.5 ms period, active-low, 500-count resolution (duty = `pct×5`, so 1%
power = 5 counts = clean 1%-of-full duty granularity).

---

## 6. Puff & accounting (verified addresses, *inferred* semantics)

- **PA3 puff** read via `fcn.08003750(GPIOA, 0x8)` at 0x8005b6c (start), 0x80050d2 (still-held).
- Debounce counter `@0x2000010e` (`fcn.080058e8`); min-puff gate `@0x20000108 > 4`.
- Max-puff cutoff: >9000 firing ticks (0x8005012) and on-time timer `@0x200000f4` >20000 (idle guard).
- Energy accumulators `@0x20000110` / `@0x20000120` (puff on-time), charge counter `@0x20000128`.
- Each completed puff writes a magic-tagged record (0x55AA55AA / 0x12345678) to `@0x20000490`
  via `fcn.080056dc` — RAM staging, flash flush not confirmed in analyzed code.

---

## 7. Consolidated GPIO / pin table

| Pin | Function | Mode | Driver |
|---|---|---|---|
| PA2 | 3-way switch | analog (ADC_IN2) + EXTI2 both-edge | firmware classifies 0/1/2 → `@0x200000f2` |
| PA3 | puff sensor | input, EXTI3 rising | active-high; IRQ on press |
| PA9 | LED CLK | output (bitbang) | display packet |
| PA10 | LED DIN | output (bitbang) | display packet |
| PA12 | LED DIN (mirror of PA10) | output (bitbang) | written together with PA10 on every bit |
| PA11 | heater ch1 | AF2 = TIM1_CH4 | PWM, active-low |
| PA15 | LED array power | output, active-low | Q17 pFET enable |
| PB0 | output-1 monitor | analog (ADC_IN8) | — |
| PB1 | output-2 monitor | analog (ADC_IN9) | — |
| PB3 | heater ch2 | AF1 = TIM1_CH2 | PWM, active-low |
| PB4 | charger U1 current | input/analog | — |
| PB5 | charger U1 ~CHG | input | — |
| PF0 | charger U4 ~CHG | input, (EXTI0?) | polled by `fcn.0800084c` |
| PF1 | charger current pgm | — | — |

> **Correction 2026-11-26:** `fcn.0800242c` is **not** a display/segment port init. It is the
> pre-STOP *park* routine (same list as BD0073's `fcn.080031f8`): PB8, PB7, PB6, PB4, PB3, PB2, PA15,
> PA12, PA5, PA4, PA6, PA1, PA0, PF3, PF2 → output **low**, each written right after config. PB6/PB7/PB8
> are not 7-seg segments on this board (the only display is the PLS916H on PA9/PA10/PA12); the "PB3
> conflict" below is just park-vs-run. Boot GPIO init is `fcn.08005504`: PA11 AF2, PB3 AF1, **PA9/PA10/PA12
> output high**, PA3 in-PD, PF0 in-PU, PB5 in-PU, PB1/PB0/PA2 analog, PA15 output low.

### Register-level GPIO config (verified via HAL_GPIO_Init `fcn.0800359c`, struct = {Pin@+0, Mode@+4, Pull@+8, Speed@+0xC})

There are three init aggregators, run in sequence (later can override):
- **`fcn.0800242c`** — GPIOB + GPIOF, all **output push-pull** (Mode=1, Pull=0, Speed=2). Each pin is
  written via `fcn.08003762` (BSRR) right after config. This is the **display / segment driver port**.
- **`fcn.08004b20`** — the three EXTI inputs (PA2/PA3 + a port-F line), decoded earlier.
- **`fcn.08005504`** — RCC clock-enable + a second GPIOB pass (re-asserts the same output config).

**GPIOB (0x50000400) — verified pin masks + modes from `fcn.0800242c`:**

| Bit | Pin | Mode | Role (cross-ref) |
|---|---|---|---|
| 8 | PB8 | output-PP | 7-seg segment A (matches BD0027 sibling) |
| 7 | PB7 | output-PP | segment B |
| 6 | PB6 | output-PP | segment C |
| 4 | PB4 | output-PP | *also listed as charger U1 current in tracing — verify* |
| 3 | PB3 | output-PP **or** AF1/TIM1_CH2 | **conflict, see note** |
| 2 | PB2 | output-PP | segment / status LED |
| 15,12,5,1 | PB15,12,5,1 | output-PP | segment/status lines |

**GPIOF (0x50001400):** bit0 (PF0) and bit3 (PF3) configured (via `0x080025b4`); PF0 is the charger
~CHG line polled by `fcn.0800084c`.

**GPIOA:** configured through the EXTI path (`fcn.08004b20`) for PA2/PA3, plus the display/heater pins
(PA9/PA10 output bitbang, PA11=AF2 TIM1_CH4, PA15 output). The full PA MODER sweep wasn't
re-extracted, but every PA pin's function is pinned from AF/EXTI/bitbang evidence above.

**⚠ PB3 conflict to resolve on hardware:** `fcn.0800242c` configures PB3 as plain output-PP, but the
AF-mapping evidence says PB3 = AF1 = TIM1_CH2 (heater ch2). Most likely the firmware reconfigures PB3
to AF only while firing and parks it as GPIO output otherwise — consistent with the heater-off path
disabling the channel. If your board's ch2 heater is on PB3, confirm which config is live during a puff
(scope for PWM vs static level). This is the one place the two config passes genuinely differ in intent.

(The pull/speed for every GPIOB pin is Pull=0/Speed=2; analog pins PA2/PB0/PB1 and their ADC channel
assignments match board tracing in `README.md`.)
