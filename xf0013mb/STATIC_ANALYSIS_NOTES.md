# XF0013MB (`pod.bin`) — static analysis findings

Target: PuyaSemi PY32F030/F003-class Cortex-M0+ (ARMv6-M, Thumb).
Image: `pod.bin`, 64 KB, md5 `bf993a31c59d4fe92053c371e3cbdcee`.
Method: `../RE_METHODOLOGY.md` §4 (static). Date: 2026-07-30.

> ⚠ **Mostly static inference.** The items in "Live confirmation" below were
> checked on hardware 2026-07-30; everything else remains a hypothesis to be
> checked with per-pin isolation before relying on it (methodology through-line:
> measure → explain with the decompile → re-measure).

## Live confirmation (2026-07-30, Glasgow + probe-rs SWD @100 kHz)

Setup: target on its own LiPo (≈3.99 V), Glasgow port A supplying 3.3 V I/O,
SWCLK=A0 / SWDIO=A1. Tools: `../utils/identify_py32_rsp.py`,
`../utils/dump_flash_rsp.py`.

**Confirmed:**

- **Part identity.** CPUID `0x410CC601` → Cortex-M0+ r0p1. DBGMCU IDCODE
  `0x60001000` → Puya DEV_ID `0x1000` → PY32F030x8/F003x8 class, matching the
  assumption used throughout. UID `0x41503546 0x32393316 0x003F7D5A`. Flash
  readable to 64 KB.
- **The image is accurate.** Three independent full-flash dumps (fresh applet +
  stub each time) all md5 `bf993a31c59d4fe92053c371e3cbdcee`, **byte-identical to
  `pod.bin`**. So every static conclusion rests on a correct image.
- **The two-program split is real silicon, not a misread.** `flash[0..1]` =
  `0x20000648` / `0x080000D5` (bootloader); `0x08001000/4` = `0x200007A8` /
  `0x080010D9` (application) — exactly §0.
- **The `0xA5` app-valid marker is intact** — all 128 bytes at `0x08000F80` read
  `0xA5`, so this unit boots straight through to the app (§6a).
- **The config page matches the dump** — `0x0800F000` reads
  `55AA55AA / 000064A2 / 12345678`, duplicated (§7).
- **The ~98.6 ms IWDG is real and dominates debugging.** Attaching to the
  free-running app kills the stub within ~1 s, with probe-rs reporting
  `Core is running, but we expected it to be halted` + `A timeout occurred.`
  Under `--reset-halt` (watchdog not yet started) a full 64 KB read completes
  cleanly in ~13 s.

### Running-app snapshot (2026-07-30, after the IWDG patch of §6b)

With the watchdog disarmed, the app was halted in-place (PC in `main`'s dispatch
loop, VTOR = `0x20000000`, `RCC_IOPENR = 0x23` → GPIOA/B/F on) and its *live*
configuration read. This is the real firmware state, not reset defaults.

**PF0 / PB7 — the main §8 open item — RESOLVED (static analysis was wrong).**
Both read **INPUT with pull-down** on the running app, not AF_PP. The
`AF_PP`-with-unset-Alternate seen statically does not take effect; they are plain
inputs. So the "possible AF0 / possible bug" flag resolves to: inputs.

**Full GPIOF map (unreadable under reset-halt):** PF0 = IN/PD; **PF1 = IN/PU,
IDR=1, idle-high (confirmed)**: charge / external-power detect, low = charging
([decomp/src/power.c:437](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/power.c#L437)), not a button; PF2 = ANALOG (IDR floating); PF3/PF4
unused. PA3 = IN (parked). Everything else matches §5.

**Battery sense — RESOLVED.** ADC live: `CHSELR = 0x1081` (ch0/7/12), CCR
`VREFEN` set, `DR = 1208`; app-computed battery = 3995 mV vs the LiPo's measured
~3.99 V (<1 % off). Confirms the `4914000/raw` Vrefint-ratiometric conversion —
**VDD is the raw cell, measured via the Vref ratio, not an external divider.**

**Heater (TIM1) live:** CR1=1, CCER=`0x1100` (CH3E+CH4E), **both `CxP=0` =
active-high**, BDTR `MOE` set. CH3=PWM2/CCR=0, CH4=PWM1/CCR=ARR+1 → both pins idle
~100 % HIGH (live IDR PA1=1, PB6=1) = coil off. The two channels are **symmetric**:
idle high, pulse low to conduct (P-FET / active-low-gate). The PWM1-vs-PWM2 split
is just mirrored duty encoding, not a polarity difference — see §2's corrected
table. Safe idle state observed live.

**RGB LED (TIM3) live and *animating*:** CR1=1, CCER=`0x111`, ARR=48000. Sampling
across free-run intervals shows the duty moving between channels (e.g. CCR3 full→0
while CCR2 0→full) — so the LED is actively sequenced, and a single frozen frame
cannot be read as one static colour. The exact colour-index → CCR wiring is best
nailed with a per-channel toggle test, not a snapshot.

**IWDG confirmed disarmed on the running app:** `KR/PR/SR = 0` while the app
free-runs (`uwTick` advancing).

### Dock link baud: 57600 8E1

The clock tree, decoded with `../countdown/read_clock_speed.py`'s logic (in the parent
py32-board-tools workspace) against live registers:

- `RCC_ICSCR = 0x016F9316` → HSI_FS field → **HSI base = 24 MHz**
- `RCC_CFGR = 0x12` → **SW=2 and SWS=2 = PLL** (an earlier note misread SWS as
  bits 2 → "HSISYS"; SWS is bits **5:3** = 2 = PLL). PLL = HSI×2 → **SYSCLK =
  48 MHz**, HPRE=/1, PPRE=/1 → **PCLK = 48 MHz**.

The app's dock link runs at **57600 baud, 8 data bits + even parity, 1 stop (8E1)**:

- The UART init builds `BaudRate = 0xE1<<8 = 57600`
  ([decomp/src/fw.S:1737](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/fw.S#L1737)), `WordLength = 0x1000` (M, 9 bits = 8 data + parity,
  [fw.S:1743](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/fw.S#L1743)) and `Parity = 0x400` (PCE, even,
  [fw.S:1748](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/fw.S#L1748)). The equivalence-tested C does the same:
  [decomp/src/comms.c:191](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/comms.c#L191) (`BaudRate 57600`),
  [comms.c:192](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/comms.c#L192) (`WordLength USART_CR1_M`),
  [comms.c:194](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/comms.c#L194) (`Parity USART_CR1_PCE`).
- The HAL's `UART_SetConfig` computes BRR from that `BaudRate` with the F1-style
  mantissa/fraction formula and writes it at **USART + 0x08**
  ([fw.S:12562](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/fw.S#L12562)); for 57600 at 48 MHz that gives `0x0341`.
- This die's USART uses the **F1-style register map** (`SR +0`, `DR +4`, `BRR +8`,
  `CR1 +0xC`): the app sets RXNEIE (bit 5) with a read-modify-write of **+0x0C**
  ([fw.S:1771](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/fw.S#L1771)).

An earlier version of this section read the live value `0x3424` (raw bytes `24 34 00 00`,
read 3×) as BRR and concluded "~3596 baud". The offset of that read was not recorded, but
`0x3424` decodes exactly as **CR1** = UE | M | PCE | RXNEIE | RE, the half-duplex receive
state the init leaves, so it was almost certainly read at +0x0C (BRR in the G0-style map,
CR1 on this die). So the "why does the HAL not produce `0x0341`"
puzzle disappears. A live read of `USART1 + 0x08` (expect `0x0341`) would confirm it on the
unit; see also `PROTOCOL.md` §1.

⚠ Methodology note: an early version of the RSP client here did not decode GDB
run-length encoding, which made GPIO/RCC/TIM/ADC reads appear to fail while flash
and CPUID succeeded — indistinguishable at a glance from a peripheral access
restriction. It was a client bug. See RE_METHODOLOGY §2.

Reproduce any listing below with:

```sh
r2 -q -a arm -b 16 -m 0x08000000 -e asm.cpu=cortex -e scr.color=0 \
   -c 'aaa; pdf @ 0xADDR' pod.bin
```

---

## 0. The image contains TWO programs

This is the single most important structural fact, and the easiest thing to get
wrong.

| Region | Contents |
|--------|----------|
| `0x08000000`–`~0x08000bc0` | **bootloader / flash programmer** |
| `0x08001000`–`0x08006c3f` | **application** |
| `0x08006c40`–`0x0800efff` | erased (`0xff`) |
| `0x0800f000`–`0x0800f07f` | **persistent config page** |

Each has its own vector table. The table at `0x08000000` is the *bootloader's*:
every populated IRQ entry points at one shared `b .` stub at `0x080000e7`, which
makes the firmware look like it uses no interrupts at all. **It isn't the
application's table.** The application's table lives at `0x08001000` and holds 15
distinct real handlers.

Boot chain: reset `0x080000d5` → `SystemInit` (`fcn.08000838`, applies the factory
HSI trim from `0x1fff0f04` into `RCC_ICSCR`) → startup `fcn.080000f0` (data copy,
relocates vectors to `0x20000000`, sets `SCB->VTOR`) → bootloader main
`0x08000839`. The application entry is `0x080010d9`, whose `main` is
`fcn.08006818` (`cpsie i` on entry).

Application vector table (`0x08001000`), non-default entries only:

| Vector | Handler |
|--------|---------|
| SP / Reset | `0x200007a8` / `0x080010d9` |
| NMI / HardFault | `0x0800551d` / `0x08004a41` |
| SVC / PendSV | `0x08005c89` / `0x080059fd` |
| **SysTick** | **`0x08005e31`** |
| RTC | `0x08005bf1` |
| **EXTI0_1 / EXTI2_3 / EXTI4_15** | `0x0800217d` / `0x080021a9` / `0x080021c5` |
| DMA1_CH1 | `0x08001fed` |
| **ADC_COMP** | `0x080011ed` |
| LPTIM1 | `0x0800540d` |
| USART1 | `0x080066ff` |

Unused IRQs point at `0x080010eb` (the app's own default handler).

---

## 1. Architecture: SysTick timer wheel + event-flag dispatcher

The application is interrupt-driven but keeps almost no work in ISRs. The SysTick
handler (`0x08005e31`, 1 kHz) increments a tick counter at `0x200001c4+0xa` and
**sets bits** in an event-flag byte at `0x200001c4`. `main` (`fcn.08006818`) is a
flat `while(1)` at `0x08006860`–`0x0800695c` that tests each bit in order, clears
it, and calls its handler.

| Flag bit | Set when | Rate | Handler |
|----------|----------|------|---------|
| 0 | every tick | 1 kHz | `fcn.08001880` |
| 1 | `tick % 5 == 0` | 200 Hz | `fcn.08004ac8` — main state machine (902 B, largest fn) |
| 2 | `tick % 10 == 2` | 100 Hz | `fcn.080037bc` — **IWDG refresh** |
| 3 | `tick % 0x28 == 3` | 25 Hz | `fcn.08005180` — LED update |
| 4 | — | 10 Hz | `fcn.08001d14` — charge-detect (PF1) poll ([power.c:435](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/power.c#L435)) |
| 5 | — | — | `fcn.08001e40`; a 2-tick divider then sets bit 7 → sleep |
| 6 | — | — | gated on `[0x2000026c]` bit 1; self-clearing |
| 7 | bit-5 divider / EXTI | — | drives `fcn.08005f08` (low-power path) |

Timebase: `HAL_IncTick` = `fcn.080037cc` (`uwTick` @ `0x200000c0`, `uwTickFreq` @
`0x200000c8`), `HAL_GetTick` = `fcn.08003654` (46 xrefs). `SystemCoreClock` is
cached at `0x200000cc`. `fcn.080010f4` is an unsigned shift-subtract divide;
`fcn.08001120` is its signed wrapper.

Board init `fcn.08005e04` calls, in order: `fcn.08005ca8` (clocks; reads a second
factory trim from `0x1fff0f10`) → `fcn.08004a44(0x64)` (IWDG) → `fcn.08005a00`
(GPIO clocks + pin config) → `fcn.08005814` (TIM1 PWM) → `fcn.08004fb0` (TIM3 PWM)
→ `fcn.08001b28` (USART1) → `fcn.08001424` (ADC) → `fcn.08004aa8` (PA12) →
`fcn.08001c48(1)` (PB5).

---

## 2. Headline finding: dual constant-power heater regulation

Two independently-regulated PWM outputs on TIM1, each driven to hold **constant
power into the coil as the cell sags**:

| Output | Pin | AF | CCR | PWM mode | Setter |
|--------|-----|----|-----|----------|--------|
| TIM1 CH3 | **PB6** | 1 | `0x40012c00+0x3c` | PWM2 (`CxP=0`) | `fcn.080057f8` |
| TIM1 CH4 | **PA1** | 13 | `0x40012c40` | PWM1 (`CxP=0`), setter writes `ARR - v` | `fcn.080057d8` |

**Both channels drive P-FET gates** (confirmed by eye on the board, 2026-07-30),
and both are electrically active-high (`CxP = 0` on both, confirmed live). So both
pins **idle HIGH = P-FET off** (live IDR: PA1=1, PB6=1) and **pulse LOW to turn the
FET on** — symmetric at the pin. An earlier version of this table called CH4
"active-low"; that was a misread of the idle CCR values. The apparent asymmetry is
only in the *duty encoding*: the firmware runs CH3 in **PWM2** and CH4 in **PWM1**
(and CH4's setter writes `ARR - v`), so "more heat" is expressed with mirrored CCR
math, but the pin behaviour is identical on both. At idle both sit ~100 % high =
coil off (CH3 CCR=0 in PWM2; CH4 CCR=ARR+1 in PWM1).

Both duties are computed in `fcn.08005598` as:

```
duty = (ARR / 100) * f(setpoint_mV, batt_mV)
```

where `f` is `fcn.08001c90`: it computes `setpoint * 1000 / batt`, then scans a
**100-entry u16 LUT at `0x08006a2c`** for the first index whose value is ≤ that
ratio, returning the index as a duty percentage.

The LUT is exactly `1000 * sqrt(1 - i/100)`:

```
[  0] 1000  995  990  985  980  975  970  964  959  954
[ 50]  707  700  693  686  678  671  663  656  648  640
[ 90]  316  300  283  265  245  224  200  173  141  100
```

Index 50 → 707 (`√0.5`), 75 → 500 (`√0.25`), 99 → 100. Inverting the square law
this way converts a target RMS voltage into the duty that achieves it at the
present battery voltage — i.e. true constant-power PWM. Setpoints live at
`0x200000e2` (CH4) and `0x200000e4` (CH3).

Safety note (methodology: *never blind-drive the heater timer*): TIM1 is the
advanced timer, uses `BDTR.MOE`, and its CCRs sit at 0 until a draw event.
Do not drive these channels during bring-up.

---

## 3. RGB status LED — TIM3, active-low

TIM3 (`0x40000400`) CH1/CH2/CH3 on **PA4 / PA5 / PA6**, configured AF_PP with
AF13 / AF13 / **AF1** in `fcn.08004fb0`.

`fcn.0800529c` decodes a colour index 0–7 into three channel duties — a plain
3-bit RGB truth table:

| index | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|-------|---|---|---|---|---|---|---|
| colour | R | G | B | R+G | G+B | R+B | white |

`fcn.08005140(ch, duty)` writes the CCRs, clamping duty to ARR (`0x200000ee`).
**The channel index is reversed relative to the hardware channel:**

| `fcn.08005140` arg | register | pin |
|--------------------|----------|-----|
| 1 | `+0x3c` = CCR3 | PA6 |
| 2 | `+0x38` = CCR2 | PA5 |
| 3 | `+0x34` = CCR1 | PA4 |

Off/park state (`fcn.08005314`): stop all three channels, disable the TIM3 clock,
reconfigure PA4/5/6 as plain push-pull outputs, then drive all three **high** via
BSRR (`fcn.08003648(port, mask, 1)` → `str [port+0x18]`). Driving high to
extinguish ⇒ **active-low / common-anode LED**.

Fade/breathe (`fcn.08004ee4`): a ramp counter at `0x200000f8` walks between 0 and
a max at `0x200000f0` with a direction flag at `0x200000fc`, and is **squared**
(`muls r0,r0,r0`) before being applied — gamma correction for perceptual
linearity.

`fcn.08003648(port, mask, set)` is the GPIO write helper: `set != 0` → BSRR
(`+0x18`), else BRR (`+0x28`).

---

## 4. ADC

Init `fcn.08001424`, handle at `0x20000178`, base `0x40012400`, clock via
`RCC_APBENR2` bit 20.

- 12-bit, right-aligned, `SamplingTimeCommon = 7` (longest, 239.5 cycles)
- `ContinuousConvMode` + `LowPowerAutoWait` enabled, software-triggered
- **`CHSELR = 0x1081` → channels 0, 7, 12**
- `ADC_COMMON->CCR` bit 22 (`VREFEN`) **set**; bit 23 (`TSEN`, temp sensor) **not**
- calibration (`ADCAL`) is run from `HAL_ADC_Init`
- circular DMA into **`0x200001dc`**, 12 half-words = **4 rounds × 3 channels**

Channels 0 and 7 correspond to **PA0** and **PA7**, which `fcn.08005a00` and
`fcn.08002b24` configure as `MODE_ANALOG`. (Consistent, but the pin↔channel
identity is the standard PY32F030 mapping rather than something proven from the
binary — worth a live check.)

Filtering and scaling:

- `fcn.08006750(ch)` gathers a channel's 4 samples, bubble-sorts them, and
  averages the middle two → **median-of-4**.
- Battery mV = `4914000 / raw` (`0x4afb50`), a **Vrefint-ratiometric** conversion.
  Per the methodology's board-#2 delta, using the Vrefint ratio implies VDD *is*
  the raw cell rather than a regulated LDO — the opposite of the previous board.
  **Confirm by sweeping the rail and watching whether Vrefint's raw count scales
  inversely with VB.**
- Result stored at `[0x2000026c+6]`; battery percent via `fcn.080067e8`
  (`100 - (mV-3200)/212`, clamped, floor 3200 mV) into `[0x2000026c+5]`.
- **Low-battery cutoff at 2850 mV** (`0xb22`): trips a run-flag clear, calls
  `fcn.080057a8` (zero both heater duties), and schedules a 5 s
  (`0x1388`) error indication.

---

## 5. Pin map (static; **unverified on hardware**)

| Pin | Configured as | Evidence / role |
|-----|---------------|-----------------|
| PA0 | ANALOG | ADC ch0 |
| PA1 | AF13 → TIM1_CH4 | heater/output B; P-FET gate (confirmed on board), idle HIGH, pulse LOW to heat; symmetric with PB6 |
| PA2 | AF_OD AF1, USART1 half-duplex (`HDSEL` set); also EXTI rising | serial / single-wire |
| PA3 | INPUT, no pull | parked; no observed function |
| PA4 | AF13 → TIM3_CH1 | RGB LED (via CCR1) |
| PA5 | AF13 → TIM3_CH2 | RGB LED (via CCR2) |
| PA6 | AF1 → TIM3_CH3 | RGB LED (via CCR3) |
| PA7 | ANALOG | ADC ch7 |
| PA12 | INPUT, then EXTI rising | wake/sense; also read as `IDR & (1<<12)` in `fcn.08005f08` |
| PA13/PA14 | AF0 (SWDIO/SWCLK); set to INPUT+pulldown by `fcn.08005c50` | debug, released for low power |
| PB5 | OUTPUT_PP driven **low** when enabled | active-low enable / power gate |
| PB6 | AF1 → TIM1_CH3 | heater/output A; P-FET gate (confirmed on board), idle HIGH, pulse LOW to heat; symmetric with PA1 |
| PB7 | AF_PP, **AF number never written** | see caveat below |
| PF0 | AF_PP, **AF number never written** | see caveat below |
| PF1 | EXTI **falling** + pull-up | **charge / external-power detect**, low = charging (3 low samples assert, 5 high release, `fcn.08001d14`, [power.c:437](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/power.c#L437)) |

Never configured: PB0–PB4, PB8, PF2–PF4.

**Package implication:** PA12 is genuinely used (two independent code paths —
`fcn.08004aa8`/`fcn.08004e90` configure it, and `fcn.08005f08` reads `IDR` bit
12). PA12 does not exist on TSSOP20/SOP16, so this part is in a **larger package**
than the small-package PY32 boards previously worked on here.

**Caveat — PF0/PB7:** both are set to `MODE_AF_PP` but the `Alternate` field of
the init struct is never assigned. In `fcn.08005468` the frame is memset first, so
they get AF0; in `fcn.08005a00` there is no memset, so the AF number is
**indeterminate from static analysis** (stack garbage). The two functions
otherwise mirror each other's pin sequence (PA3, PF0, PB7, PF1), so intent is
probably AF0 in both, and this looks like a missing-assignment bug. Resolve by
reading `GPIOF->AFR`/`GPIOB->AFR` live.

---

## 6. Watchdog — short window, matters for debugging

`fcn.08003764` is `HAL_IWDG_Init` (`KR=0xCCCC` start, `0x5555` unlock, set
`PR`/`RLR`, wait `SR==0`, `KR=0xAAAA`). Handle at `0x2000016c`. LSI ≈ 32.768 kHz.

| Context | PR | RLR | Timeout |
|---------|----|-----|---------|
| **app runtime** (`fcn.08004a44(0x64)`) | 3 (÷32) | 100 | **≈ 98.6 ms** |
| app sleep (`fcn.08004a6c(5)`) | 6 (÷256) | 625 | ≈ 4.89 s |
| bootloader (`fcn.080008a4`) | 7 (÷256) | 0xfff | ≈ 32 s |

Refreshed at exactly two sites: `0x080068b2` (main loop, flag bit 2 → 100 Hz, so
~10 ms of margin against a 98.6 ms timeout) and `0x08005ffe` (inside the sleep
loop).

Two consequences:

1. **Debug budget.** Methodology §2 warns that an LSI-clocked IWDG keeps running
   while the core is halted. At ~98.6 ms the runtime window is far tighter than
   the ~1.5–2 s seen on the previous PY32 board. Expect a reset on essentially
   *any* halt. Plan on short fresh-attach segments, or halt only after the
   firmware has entered the sleep path (~4.89 s window).
2. **Possible bug.** `fcn.08004a44` stores its argument to `RLR` verbatim, while
   `fcn.08004a6c` multiplies by 125 first. If the intent was "milliseconds" the
   runtime path is missing a `×125`. It may equally be deliberate (short window
   awake, long window asleep). Unresolved.

---

## 6b. IWDG disarm patch (applied & verified on hardware 2026-07-30)

**The IWDG is software-controlled, so it can be patched out.** Live `FLASH_OPTR`
(`0x40022020`) reads `0x0000BEAA`; **IWDG_SW = bit 12 = 1** (confirmed against both
`py32f0xx.h` and the SVD — note the header's `0x00010000` comment is wrong; the
mask is `1<<12`). So no hardware watchdog auto-starts at reset, and the bootloader
(which tests this same bit at `fcn.080008a4`) skips its own IWDG too. The *only*
thing that starts the watchdog is the app calling `HAL_IWDG_Init` (the `KR=0xCCCC`
write at `0x08003770`). RDP is level 0 (OPTR low byte `0xAA`), so reflash is
unrestricted.

Patch: NOP the single board-init call site, leaving shared HAL and the sleep-path
init untouched.

| | value |
|---|---|
| file offset / address | `0x5e0c` / `0x08005e0c` (in `fcn.08005e04` board init) |
| original | `fe f7 1a fe`  (`bl fcn.08004a44`, the runtime IWDG init) |
| patched | `00 bf 00 bf`  (`nop; nop`) |

Only those 4 bytes change; `0xA5` marker, both vector tables, and the config page
are byte-identical. Images: `backups/pod.bin.orig.latest`
(md5 `bf993a31…`, the restore image) and `pod.patched.bin`
(md5 `4eb751eb199cc1a67aae5473e7d30011`, flashed).

Flashed with `probe-rs download --binary-format bin --base-address 0x08000000
--verify` (first attempt threw a transient SWD protocol error during reset-halt
and wrote nothing — flash re-verified as original; a fresh applet succeeded on
retry). **Verified working:** independent read-back matches `pod.patched.bin`; and
with the app free-running (`uwTick` advancing ~1 kHz across continue/interrupt
cycles) the SWD link now survives indefinitely, where the stock firmware killed it
in ~1 s. The ~98.6 ms watchdog is disarmed; live app debugging is now practical.

To restore stock: `probe-rs download --binary-format bin --base-address
0x08000000 --verify backups/pod.bin.orig.latest`.

---

## 6a. Communication with the dock / "home base"

**There is no bit-banged protocol.** Everything external goes through the USART1
peripheral on a **single wire, PA2**, in *both* programs.

Evidence (a negative result worth recording, since bit-banging was the natural
hypothesis): scanning the whole image for stores to GPIO `BSRR (+0x18)` /
`BRR (+0x28)` yields ~30 hits, but nearly all are timer/ADC/RCC registers that
merely share those offsets. The only genuine GPIO drives are two helpers —
`fcn.08003648` (set/clear) and `fcn.08003638` (read-ODR-and-toggle) — and neither
is ever called inside a timed bit loop. LPTIM1 (`0x40007c00`) is referenced
exactly once, by `fcn.08001824`, as a **sleep wake-timer** (prescaler `7<<9`, IRQ
17, reached only from the sleep path) — not a bit-timing engine. No candidate
1-Wire / Manchester / software-UART receiver exists.

Both programs put USART1 in **single-wire half-duplex** (`CR3` bit 5 `HDSEL`), so
PA2 is a bidirectional open-drain bus:

| | bootloader | application |
|---|---|---|
| init | `fcn.080001c8` | `fcn.08001b28` |
| pin | PA2, `MODER` AF | PA2, `AF_OD` AF1, pull-up |
| baud | **115200 8E1** — `BRR=0xD0`=208 at the bootloader's **24 MHz** (see below) | **57600 8E1** (PCLK 48 MHz, BRR `0x0341` at +0x08; [comms.c:191](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/comms.c#L191), see §"Dock link baud") |
| driving | polled (`fcn.08000864` rx / `fcn.08000888` tx) | interrupt, NVIC IRQ 27 |

The app pulses PA2 **4× as an open-drain output** (via `fcn.08003638`) *before*
handing the pin to the USART — an attention/wake burst on the shared wire.
`fcn.0800665c` later re-inits PA2 as `AF_OD` AF1 with a **runtime-selected pull**
(pull-up if its arg ≠ 0, else pull-down) — bus idle-state / hold control.

### Bootloader protocol: standard ST/Puya AN3155

`fcn.080001c8` ends by spinning on RDR until it receives **`0x7f`**, then replies
**`0x79`** (ACK) — the textbook AN3155 autobaud handshake. `fcn.0800024c` is then
called in an endless loop as the command dispatcher:

1. read command byte, read second byte; require `cmd ^ second == 0xff`
   (command + complement). On mismatch → **`0x1f`** (NACK) and return.
2. ACK **`0x79`**, then dispatch.

Supported commands, read out of the Get-reply table at `0x08000bb4`
(`00 01 02 11 21 31 44 63 73 82 92 03` — first byte is the **protocol version
0x00**, the rest are the command bytes):

| Cmd | AN3155 meaning | Handler |
|-----|----------------|---------|
| `0x00` | Get (version + command list) | inline, emits the 12-byte table |
| `0x01` | Get Version / Read Protection Status | inline (`0x10 00 00`) |
| `0x02` | Get ID | inline (emits `01 04 40`) |
| `0x03` | — (extra; emits DBGMCU ID from `0x40015800`) | inline |
| `0x11` | Read Memory | `fcn.08000738` |
| `0x21` | Go | `fcn.08000630` |
| `0x31` | Write Memory | `fcn.08000964` → `fcn.080008e4` |
| `0x44` | Extended Erase | `fcn.08000460` |
| `0x63` | Write Protect / special | `fcn.08000aec` |
| `0x73` | option-byte / config write | `fcn.080009fc` |
| `0x82`, `0x92` | vendor option-byte ops (use `0x1fff0f40`, `0x40022100`) | `fcn.080009fc` |

Flash unlock uses the Puya key pair `0x45670123` / `0xcdef89ab` written to
`FLASH+0x08`, and the option-byte path copies factory trim values out of
`0x1fff0f40` into `FLASH+0x100`. `fcn.080008e4` programs in **32-word (128-byte)
pages**, kicking the IWDG mid-loop at word 30.

**Bootloader serial parameters — 115200 8E1, half-duplex.** (Not previously
computed here; derived the same way as on the BD0099 sibling, and the constants
are identical on both boards — it is the same vendor bootloader blob.)

| | |
|---|---|
| `USART1_BRR` | `0xD0` = **208** (`movs r0,0xd0; str r0,[r4,8]` at `0x0800021a`) |
| bootloader clock | **24 MHz** — `0x16e3600` passed to `fcn.08000164`, stored to `0x200000c0` by `fcn.0800068c`. The bootloader does **not** engage the PLL (the app's 48 MHz is irrelevant here) |
| **baud** | 24 000 000 / 208 = **115 385 ⇒ 115200** (0.16 % error) |
| framing | `CR1 \|= 5<<10` = `0x1400` ⇒ PCE + M0 = **8E1**, per AN3155; `CR3 \|= 0x8` ⇒ HDSEL |

⚠ Don't use the app's 48 MHz for this — it would give 230400, off by 2×. The
bootloader and application run at different clocks.

### How programming mode is entered — the `0xA5` marker

This is the operationally important part. `fcn.08000b7c` (bootloader main):

1. Read flash size from `0x1fff0f10`; call `fcn.08000164` with `0x16e3600`
   (24,000,000) — clock/timeout setup.
2. Call **`fcn.08000144`**: read 128 bytes at flash **`0x08000f80`** (the last
   128 B of the bootloader's own 4 KB sector). If **every byte is `0xA5`** →
   return 1.
3. If 1 → `fcn.0800066c` loads SP+PC from the app vector table at `0x08001000`
   and **jumps to the application**.
4. Otherwise → `fcn.080001c8` (USART init) and loop `fcn.0800024c` forever.

So the boot mode is decided by a **flash validity marker, not a pin strap**. In
`pod.bin` all 128 bytes are `0xA5`, so this unit boots straight to the app.

**The application erases that marker on command.** In the USART RX path
(`fcn.080019f0`, at `0x08001a70`) the app compares each received byte against
**`0x7f`** and counts consecutive occurrences; once the count exceeds 5,
`fcn.08001730` runs a flash erase of **exactly one page at `0x08000f80`**
(`{TypeErase=2, PageAddress=0x08000f80, NbPages=1}`, unlock → erase → lock).

The result: a dock that wants to reflash the device simply **spams `0x7f`** on the
one wire. The running app invalidates its own marker, and after the next reset the
bootloader stays resident — already autobaud-synced to the very `0x7f` stream the
dock is sending. Elegant, and it means **erasing `0x08000f80` is the cleanest way
to get a device into DFU for custom firmware** (no strap, no BOOT0).

### Application-level protocol (distinct from AN3155)

Handle at `0x20000340`. Frames are **fixed 6 bytes**:

| Offset | Field |
|--------|-------|
| 0 | sync **`0xC5`** (`0x08001abc`) |
| 1–4 | payload |
| 5 | checksum |

The parser (`0x08001aa0`–`0x08001b0a`) requires byte 0 == `0xC5` to start
accumulating; at 6 bytes it calls `fcn.08005c8a(buf, 5)` and compares against
byte 5. On match it sets a frame-ready flag at handle`+0x16` for the main loop.

`fcn.08005c8a` is an **8-bit additive sum** truncated to a byte — *not* a CRC:

```c
uint8_t sum(const uint8_t *p, uint32_t n) {
    uint8_t s = 0;
    for (uint32_t i = 0; i < n; i++) s += p[i];
    return s;
}
```

Transmit side `fcn.08001880` (driven by main-loop flag bit 0, 1 kHz) is a 4-state
machine (idle / start / exchange / done) with a **~500 ms timeout** (500 ticks).
It only transmits when a dock-presence byte at handle`+0x5d` equals **`0x20`**.
The outgoing frame (checksummed over bytes 3..10) carries:

| Byte | Source | Meaning |
|------|--------|---------|
| 4 | flag bit of handle`+0` | status bit |
| 5 | handle`+0x13` | state |
| 6 | `[0x2000026c+3]` | status / error byte |
| 7 | `[0x2000026c+5]` | **battery percent** |
| 8 | `[0x200001c4+2]` | event / counter byte |
| 9 | `[0x08002005]` = `0x1c` (28) | fw version/ID |
| 10 | `[0x08002002]` = `0x0d` (13) | fw version/ID |

Bytes `0x08002000`–`0x08002001` are ASCII **`"XF"`** — matching the board name
**XF0013MB** — with the two version bytes embedded immediately after.

### What a dock can and cannot do (resolved)

**The four received payload bytes are never read.** Traced exhaustively: within the
comms struct the RX payload region is touched at exactly three sites — the indexed
accumulator store (`0x08001ab2`), the `0xC5` sync store at `+0xd` (`0x08001ad0`),
and a read of the **checksum byte at `+0x12` only** (`0x08001afc`). The reads at
`+0xe`/`+0xf` (`0x08001914`, `0x0800192c`) belong to the **TX** builder composing
its own outgoing frame, not to consuming received data. The frame-ready flag
`+0x16` is only ever used to advance the TX state machine.

Consequently a valid inbound frame acts purely as a **poll/keepalive that triggers
a telemetry reply** — its payload carries no opcode the firmware acts on. There is
no command dispatch table.

Corollaries, each verified rather than assumed:

- **Heater setpoints (`0x200000e2`/`0x200000e4`) cannot be set over the wire.** No
  reachable writer from the RX path.
- **The config page cannot be written over the wire.** Flash erase
  (`fcn.080033f8`) has exactly two callers: `fcn.08001730` (the `0xA5` marker) and
  `fcn.08005b48` (the config page). `fcn.08005b48(value)` assembles
  `{0x55AA55AA, value, 0x12345678}` at RAM `0x20000280`, erases `0x0800f000` and
  reprograms it — and its only caller is `fcn.08005f08` at `0x08005f3c`, the
  **sleep path**, using `[0x200001c4+0x14]`. So the page is a counter persisted on
  sleep by internal logic only.
- **The one thing a dock *can* force is a full firmware replacement**, via the
  `0x7f` → marker-erase → AN3155 route above. That is the entire remote-write
  surface, and it is unauthenticated.

Net: the app link is **read-mostly telemetry**; the real power is in the bootloader
path, not the app protocol.

So the device reports battery percent, state and error status, and its firmware
version to the dock; the dock polls it and can force a firmware update by spamming
`0x7f`.

---

## 7. Persistent config page at `0x0800f000`

Isolated from code (which ends at `0x08006c3f`), so this is a pre-programmed
parameter page, not padding. Read by `fcn.08005b80`, which requires **both**
magics to match or returns 0.

```
0f000: aa 55 aa 55  a2 64 00 00  78 56 34 12   <- record A
0f00c: aa 55 aa 55  a2 64 00 00  78 56 34 12   <- record B (identical)
0f018: 00 ... 00                               <- zero to 0x0f07f
```

Layout `{ magic 0x55aa55aa, value, magic 0x12345678 }`, stored as **two identical
redundant copies** — a wear/torn-write-tolerant A/B record. Payload
`0x64a2 = 25762`; `fcn.08005b80` additionally rejects values ≤ `0x3e8` (1000), so
this is a scaled parameter (plausibly a puff/lifetime counter or a calibration
constant, not yet pinned down).

---

## 8. What static analysis did *not* settle

Ranked by how much it would change the model:

1. **PF0 / PB7 alternate function** — indeterminate by construction (§5). Read the
   live `AFR` registers.
2. **Battery sense topology** — the `4914000/raw` Vrefint scaling implies VDD is
   the raw cell. Confirm by sweeping the rail (methodology board-#2 delta).
3. **Which physical load is on PB6 vs PA1** — both are constant-power regulated
   with independent setpoints; static analysis can't tell which is the coil and
   which is (say) a second element or a pump. Identify structurally and by
   per-channel zeroing, **never by blind-driving**.
4. **The `0x0800f000` payload's meaning** — `0x64a2` and the `>1000` guard.
5. **Whether the ~98.6 ms IWDG reload is intentional** (§6).
6. **Draw/puff sensor** — no obvious analog draw channel beyond ADC ch0/ch7; per
   the methodology, draw sensors on these boards are usually a *digital*
   comparator output polled like a button. Resolved by the decomp: PA12 is the draw sensor
   ([fire.c:434](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/fire.c#L434)); PF1 is charge detect.

## Suggested next steps

Live bring-up, in methodology order: dump-and-verify a second independent copy of
flash → `identify.py` (CPUID/DBGMCU/UID, and settle the package question raised by
PA12) → `pinstate.py` snapshot to check the table in §5, especially PF0/PB7 →
rail sweep for the battery-sense question → per-channel CCR zeroing to name the
two TIM1 loads. Given the ~98.6 ms watchdog, script every step as a short
fresh-attach burst from the start.
