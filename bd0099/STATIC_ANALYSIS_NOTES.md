# BD0099 — static analysis findings

Target: PuyaSemi PY32F030x8/F003x8 class, Cortex-M0+ (ARMv6-M, Thumb).
Image: `pod_bd0099.bin`, 64 KB, md5 `2db1463ba262829ae57f96d06c39dcb6`.
Method: `../RE_METHODOLOGY.md`. Date: 2026-07-30.
Sibling board: `../xf0013mb/` — **same vendor HAL and same bootloader design**, so
that board's notes are the best cross-reference.

> Live-verified items are marked ✔. Everything else is static inference and should
> be confirmed against a running-app snapshot (§3) before being relied on.

> **Updated from the C port, 2026-12-10 (`decomp/`, see `decomp/README.md` and
> `decomp/tools/notes_*.md`).** Re-derived from the code and checked by emulator equivalence;
> hardware confirmation still pending. The sections below have been corrected to match:
>
> - **There is an app-level link to the base** (full protocol: [`PROTOCOL.md`](PROTOCOL.md)): one-wire
>   pulse width, PB6 sense + PB7 open-drain drive (inferred same wire), timed in TIM3 10 kHz ticks.
>   DFU = 5 consecutive base frames with a 40–500 ms data low, then marker erase + reset. The pod
>   sends status codes (1 heartbeat, 3 low batt, 5 short/sag, 6 open, 7 hello, 8 full) as
>   code × 10 ms lows on PB7.
> - **PA2 = dock sense** (low on the base), a wake source. PA3 is only ever driven low.
> - **ADC slot order is `[VREFINT, PA0] x4`** (backward scan).
> - **Config page 0x0800F000 is read at boot but never written** (erased in this dump).
> - Draw refused below 3600 mV, hard cut-off at 6 s; separate draw guard (30 edges / 14 s continuous).

## Live identity ✔

Powered from the Glasgow rail into the LiPo pads at **4.2 V** (Vsense not
connected), SWCLK=A0 / SWDIO=A1, `probe-rs gdb` over the USB probe string.

| | |
|---|---|
| CPUID | `0x410CC601` → **Cortex-M0+ r0p1** |
| DBGMCU IDCODE | `0x60001000` → Puya DEV_ID `0x1000` → **PY32F030x8/F003x8** |
| UID | `0x4150354A 0x3836310A 0x00C2475C` |
| Flash | 64 KB, readable in full |
| Trim bytes | `0x1FFF0F00`=`0x000010C9`, `0x1FFF0F04`=`0x000030C9`, `0x1FFF0F10`=`0x00009106` |

**Dump verified ✔** — two independent dumps (fresh applet + cold power-cycle
between) both md5 `2db1463ba262829ae57f96d06c39dcb6`, satisfying the
§7 "diff two independent dumps" rule. Backup in `backups/`.

Flash usage: code ends at **`0x5b34`** (35.6 % of 64 KB); the rest is erased
`0xff` apart from the bootloader marker page.

## Two-image layout (same as the sibling) ✔

| Region | Contents |
|--------|----------|
| `0x08000000`–`~0x08000bd0` | bootloader / AN3155 flash programmer |
| `0x08001000`–`0x08005b34` | application |
| `0x08000f80`–`0x08000fff` | **`0xA5` app-valid marker** (all `0xA5` ✔ → boots to app) |

- Bootloader vectors: SP `0x20000648`, reset `0x080000D9`. All its IRQ slots point
  at consecutive `b .` stubs → tells you nothing about the app.
- **Application vectors at `0x08001000`**: SP `0x20000728`, reset `0x080010D9`,
  default handler `0x080010EB`.

### Application interrupt handlers (14 real)

| Vector | Handler | | Vector | Handler |
|---|---|---|---|---|
| NMI | `0x080048F9` | | RTC | `0x08004D9D` |
| HardFault | `0x080043B7` | | EXTI0_1 | `0x08001EE9` |
| SVC | `0x08004E35` | | EXTI2_3 | `0x08001EED` |
| PendSV | `0x08004BF9` | | EXTI4_15 | `0x08001F09` |
| SysTick | `0x08005055` | | DMA_CH1 | `0x08001DB5` |
| ADC_COMP | `0x080011ED` | | LPTIM1 | `0x08004759` |
| TIM1_BRK_UP | `0x080052B1` | | TIM3 | `0x080052D1` |

⚠ **No USART1 handler** — unlike the sibling (which ran an interrupt-driven dock
link on USART1/PA2), this board has only 3 USART1 literal refs and no ISR. The
dock/serial link is either absent, polled, or vestigial here.

## Peripheral census (word-aligned literal pool)

| Periph | refs | | Periph | refs |
|---|---|---|---|---|
| RCC | 23 | | PWR | 4 |
| FLASH | 17 | | USART1 | 3 |
| **GPIOB** | **12** | | ADC | 3 |
| TIM1 | 9 | | TIM3 | 2 |
| EXTI | 8 | | GPIOF | 1 |
| TIM16 | 7 | | TIM14 / LPTIM / SYSCFG / DBGMCU | 1 each |
| TIM17 | 7 | | | |
| IWDG | 4 | | | |
| DMA | 4 | | | |

⚠ **The "GPIOA absent" reading above is an ARTEFACT — do not trust it.** A
word-aligned literal scan cannot see GPIOA here because the app materializes the
base **inline** as `movs r0,5; lsls r0,r0,0x1c` (= `0x50000000`) rather than
pooling the constant — **20 such sites** in the app. In reality **GPIOA is the
dominant port**: 13 of the 22 `HAL_GPIO_Init` call sites target it, GPIOB gets a
handful, GPIOF only parked pins.

**Lesson (added to methodology §4):** the literal-pool census undercounts any
peripheral whose base is cheap to build with `movs`+`lsls`. On ARMv6-M that is
exactly the `0x50000000`/`0x40000000` family. Always cross-check a "missing"
peripheral by grepping the disassembly for the inline pattern before concluding
it is unused.

## Bootloader — identical design to the sibling ✔

Same structure (26 functions, same sizes), so `../xf0013mb/STATIC_ANALYSIS_NOTES.md`
§6a applies almost verbatim:

- **Boot gate** `fcn.08000148`: reads 128 bytes at **`0x08000f80`**; all-`0xA5`
  → `fcn.0800067c` jumps to the app at `0x08001000`; otherwise fall into the
  AN3155 command loop (`fcn.080001cc` init, `fcn.0800025c` dispatcher, looped
  forever from `fcn.08000b8c`).
- **AN3155 protocol**: spins for **`0x7F`**, replies **`0x79`** (ACK).
- **Command set** (Get table at `0x08000bc4`) — byte-for-byte identical to the
  sibling: version `0x00`, then `01 02 11 21 31 44 63 73 82 92 03`.

⇒ **Erasing `0x08000f80` forces DFU** on this board too — the cleanest route to
running custom firmware, no strap needed.

## Board ID block

`0x08002000` is an 8-byte data island (no code xrefs; a real function starts at
`0x08002008`):

```
42 44 63 00 02 0c 00 00     ->  "BDc" + 00 02 0c
```

Matches the **BD0099** label, and mirrors the sibling's `"XF"` record at the same
address (which held a 2-byte firmware version). The `00 02 0c` is presumably the
version triple, unconfirmed.

**Config page read but never written.** Like the sibling, the app reads `0x0800F000` at boot
(`cfg_load`: words `0x55AA55AA` / usage total / `0x12345678`,
[decomp/src/fire.c:396](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/fire.c#L396)), but nothing in this firmware writes it, and in this
dump everything above `0x5b34` is erased. So the usage counter is RAM-only and restarts on
every reset.

## Physical board (`bd0099.png`) — silkscreen vs firmware

Round PCB, single-sided populated. Correlating the silkscreen with the firmware
findings:

| Silkscreen | Firmware correlate |
|---|---|
| **U7**, PUYA-marked QFN (bottom centre) | the PY32F030x8 identified live (CPUID `0x410CC601`, DBGMCU `0x60001000`) |
| **TX2** pad (top left), beside **ESD6** + **R32/R35** | the bootloader's one-wire AN3155 port on **PB6** — 115200 8E1 half-duplex. Series/ESD parts on it are consistent with an exposed pad meant for a programming fixture |
| **B+ / B−** (bottom) | the pod's own 1S LiPo pads — where the Glasgow rail is injected at 4.2 V |
| **TF+1** | **where the COIL mates** — the heater output |
| **TVBST1 / TVBST2** + **TGND1 / TGND2** | **two pads on ONE net**, carrying **5 V IN from the base's boost converter** to **U6**, the 5-pin charge controller. Power flows *base → pod* here; this is the **charge input**, not an output |
| three spring clips (top) | where the pod mates to the **base** |
| **SMK** (right edge) | almost certainly the draw-sensor ("smoke") net ⇒ **PB5** |

**This board is the POD half.** It carries its own 1S LiPo, the coil driver, and
the draw sensor. It attaches magnetically to an external **base** (charger) for
longer-duration use; while docked, the base's boost converter supplies 5 V through
the spring clips → TVBST → U6 to charge the pod's cell.

⇒ The **open-coil detector** trips on the bench simply because **nothing is
connected to TF+1**. To exercise the heater path, fit a dummy load (a resistor near
the intended coil resistance) **across TF+1 and its ground return** — that also
unblocks the PA0 identification.

⚠ **Corrects an earlier misreading in these notes:** I first read TVBST1/TVBST2 as
*two coil output rails* and flagged a "two rails but only one PWM channel"
discrepancy. There is no discrepancy — they are one net on the **input** side of
the charge controller, and the coil is on TF+1. One PWM channel is correct.

## Architecture

`reset 0x080010D9` → `fcn.080011b5` (relocates 0x30 vectors to `0x20000000`, sets
VTOR) → `fcn.08001190` (init-array walker) → **`main` = `fcn.08005774`** (opens
with `cpsie i`).

Same **event-flag dispatcher** as the sibling: a flag byte at **`0x200001ac`**,
loop body `0x080057a8`–`0x08005894` closing with an unconditional `b 0x80057a8`.
Each iteration tests a bit, clears it, calls its handler:

| Bit | Handler | Role |
|---|---|---|
| 0 | (clear only) | tick |
| 1 | `fcn.08004464` | main state machine (618 B, largest app fn) |
| 2 | `fcn.0800482c` → `fcn.08003128` | **IWDG refresh** |
| 4 | `fcn.08001ca8` | input debounce |
| 5 | counter → sets bit 7 → `fcn.0800512c` | sleep entry |
| 7 | gated on `[0x20000244]` bit 1 | low-power |

**Board init `fcn.0800502c`** (from main at `0x08005784`), in order: `fcn.08004ed0`
(clocks/PLL, factory trim) → `fcn.080043bc(0x64)` (IWDG) → `fcn.08004bfc` (GPIO
clocks + pins) → `fcn.08004a58` (TIM1 PWM) → `fcn.08001b60` (GPIO + TIM3) →
`fcn.08001424` (ADC) → `fcn.08004420` (PB5 EXTI) → `fcn.08001c34(1)` (PA3).

## Pin map (static, from 22 `HAL_GPIO_Init` call sites)

`HAL_GPIO_Init` = **`fcn.08002ef0`** (AFR `+0x20`, MODER `+0x00`, PUPDR `+0x08`,
OTYPER `+0x04`, EXTI `0x40021860`). Its port-ID compare chain proves only GPIOA
and GPIOB are EXTI-mappable on this part.

| Pin | Role |
|---|---|
| **PA0** | ANALOG, ADC ch0 — coil-node sense (see the ADC section below) |
| **PA1** | **TIM1_CH4, AF13 — the coil/heater PWM.** Parked OUT_PP driven **HIGH** ⇒ P-FET gate, pulse low to conduct (same topology as the sibling) |
| **PA2** | Input + pull-up, EXTI **falling** wake. **Dock sense: low = sitting on the base** (10 Hz debounce, heartbeat to the base while low; [decomp/src/system.c:442](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/system.c#L442)). Whether it means "on the base" or "charge input present" is not settled |
| **PA3** | OUT_OD, toggled by `fcn.08001c34(arg)` ⇒ active-low enable / power gate |
| PA4–PA7, PA12 | parked IN + pull-down; no functional use |
| PA13 / PA14 | SWDIO / SWCLK (AF0); dropped to IN+PD on the sleep path |
| **PB5** | **DRAW SENSOR / heat trigger — confirmed live ✔** (`GPIOB->IDR` toggles `0x0020` ↔ `0x0000` when the sensor is actuated by hand). EXTI **rising**, re-armed on wake. The main state machine `fcn.08004464` reads `IDR & 0x20`; that branch loads the setpoint and calls `fcn.08004974` → `fcn.08004a38` (CCR4 write) ⇒ this is what fires the coil, **subject to the coil-presence check below** |
| **PB6** | **Bootloader UART pad ("TX2") doubling as the base-link sense input.** Plain input, no pull ([decomp/src/system.c:318](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/system.c#L318)); EXTI **rising+falling** as a wake source in sleep. Sampled every 0.1 ms by `fcn.080017b0` (`pb6_gesture_task`, [system.c:564](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/system.c#L564)) to decode base frames, including the **DFU trigger** (see [`PROTOCOL.md`](PROTOCOL.md)). Never touches the coil |
| **PB7** | Base-link **drive**: open-drain, released high at init ([system.c:318](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/system.c#L318)); pulled low for the pod's messages and acks; set to plain input in sleep |
| PB0–PB4, PB8 | never configured |
| PF0, PF1, PF4 | parked IN + pull-down only; PF2/PF3 untouched |

## Timers — one PWM output only

**TIM1 (`0x40012c00`) is the heater, and it is the board's *only* PWM.**
Init `fcn.08004a58`, handle `0x20000100`.

- ARR/PSC are **computed at runtime** from `SystemCoreClock` (`0x200000cc`)
  targeting `0xbb8` = **3000 Hz** — not latched constants, so confirm live.
- Only **CH4** is configured (`fcn.080040f4(handle, cfg, 0xC)` at `0x08004b66`),
  PWM1 mode, CCR4 at `0x40012c40`. **BDTR `MOE` set** via `fcn.08004298`.
- **Duty is computed:** `fcn.08004a38(v)` writes **`ARR - v`**, so `v=0` ⇒ CCR=ARR
  ⇒ pin ~100 % high ⇒ **coil off**, consistent with the idle-high P-FET.
  `fcn.08004a10` is the explicit off.
- **Same constant-power regulation as the sibling.** `fcn.08004974` computes
  `duty = (ARR/100) × f(setpoint, batt_mV)` where `f` = `fcn.08001c6c` scans a
  **100-entry u16 LUT at `0x08005964`** holding `1000·√(1−i/100)`
  (verified: `1000, 995, 990, 985, 980, …`). Setpoint at `0x200000e0`, base
  `0xc1c` = 3100.

**TIM3** — PSC=47, ARR=99 ⇒ 10 kHz time-base with a real ISR
(`0x080052d1` → `fcn.08003f2a`). **No CCR/PWM channel, no TIM3 AF on any pin** —
not an LED driver here. Its period callback runs the base link on PB6/PB7
([decomp/src/system.c:564](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/system.c#L564)).

**TIM16 / TIM17** — their 7 literal refs each are **dead capability checks**
(`if (base == TIM1 || TIM16 || TIM17)`) inside generic HAL helpers; no init ever
passes them as a base. **TIM14** likewise unused. **LPTIM1** (`fcn.08001754`,
IRQ 17) is the **sleep wake-timer**, reached only from `fcn.0800512c`.

⇒ Unlike the sibling (3-channel RGB LED on TIM3 + two heater channels on TIM1),
**BD0099 has a single heater channel and no PWM LEDs at all.**

## ADC

Init `fcn.08001424`, base `0x40012400`, handle `0x20000160`, clock via
`RCC_APBENR2` bit 20.

**Live-verified ✔ (running app) — this corrects three static claims:**

- **`CHSELR = 0x00001001` ⇒ TWO channels: 0 (PA0) and 12 (Vrefint).** The static
  pass found only the ch12 enable and concluded PA0 was vestigial — **wrong**. PA0
  is actively converted. (The ch0 enable happens on a path the static trace
  missed; the live register is authoritative.)
- **`CCR = 0x00400000` ⇒ VREFEN only, `TSEN = 0`.** The static reading of
  `movs r0,3; lsls r0,0x16` as setting bits 22+23 was wrong — the temperature
  sensor is **not** enabled.
- **DMA buffer is 2 channels × 2 rounds, not 4 rounds × 1 channel.** Live buffer
  at `0x200001c4`: `[1162, 168, 1162, 168]` — two distinct values alternating.

Other config (static, consistent with live): `SMPR = 7` (longest), `CFGR1 =
0x30C07007` (12-bit, right-aligned, continuous, DMA circular), calibration via
`fcn.08002178`. `fcn.080056b0` sorts the samples and averages the middle two
(median filter); `fcn.08001630` computes **battery mV = `4914000 / raw_vrefint`**,
stored at `[0x20000244+4]`.

### Battery sense confirmed by three-way agreement ✔

| | |
|---|---|
| live Vrefint raw | 1162 |
| `4914000 / 1162` | **4229 mV** |
| app's own battery field | **4228 mV** |
| Glasgow supply | **4.2 V** |

⇒ The Vrefint-ratiometric conversion is confirmed, and **VDD is the raw cell**
(no divider, no LDO) — same topology as the sibling.

### Coil presence/resistance check — why a bare board never heats ✔

**`fcn.08001e04` is an open/short coil detector**, and it gates every heat request:
the main state machine calls it at `0x080044fa` and only proceeds to
`fcn.08004974` (duty computation) if it returns 1.

| step | address | action |
|---|---|---|
| drive the coil briefly | `0x08001e20`–`0x08001e2a` | `fcn.08004a38([0x200000da])` then `fcn.08001dee(0x50)` — a short dwell |
| average 4 ADC samples | `0x08001e32`–`0x08001e52` | sums 4 half-words from `0x200001d4+2`, then `asrs r4,r4,2` (÷4) |
| stop the coil | `0x08001e4e` | `fcn.08004a10` |
| **too low?** | `0x08001e58` | vs `[0x200001ac+0xe]` → sets **error 5** (short) |
| **too high?** | `0x08001e84` | `cmp r4, 0xfbd` = **4029** → sets **error 6** (open) |
| return | `0x08001eb0`–`0x08001ecc` | 1 only if neither error bit set, else **0** |

An **open circuit floats the sense node to near full-scale** (4095), exceeding
4029 → error 6 → heat refused.

**Verified live ✔:** with the board disassembled and no coil fitted, actuating the
sensor never moved `TIM1_CCR4` off `16000` (= `ARR+1`, coil fully off) across
several multi-second capture runs. The firmware is working correctly — it is
refusing to fire into a missing coil. **Any live heater work on this board needs a
dummy load** (a resistor near the intended coil resistance) across **TF+1** and its
ground return — the coil mates at TF+1, and nothing is attached there on the bench.

### What PA0 measures — coil sense (inference; measurement inconclusive)

Live PA0 raw = **168** of 4095 ⇒ ≈ **0.17 V** (4.1 % of full scale) on an idle,
un-actuated board — i.e. essentially at rest, as expected with the coil FET off.

The board has **exactly one output channel** (TIM1_CH4 → PA1 → the coil P-FET) and
**exactly one non-Vrefint analog input** (PA0). Reading the coil's own voltage is
also what the constant-power loop wants: it lets the firmware verify *delivered*
voltage rather than trusting the computed duty. So **PA0 is almost certainly coil
output-voltage feedback.**

⚠ **The live attempt to confirm this was inconclusive.** The DMA buffer at `0x200001c4`
holds `[Vrefint, PA0, Vrefint, PA0, …]` (backward scan; the C port reads PA0 from the odd
slots, [decomp/src/fire.c:265](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/fire.c#L265)), but one live capture showed a "PA0" slot
briefly reading 1162, identical to the Vrefint value. That sample is unexplained (a
capture taken mid-DMA is one possibility), so the "PA0 ≈ 0.17 V" figure stays unconfirmed. The
battery figure (`4914000/1162 = 4229 mV` vs the app's own 4228 and a 4.2 V supply)
is solid because it is self-checking.

To settle PA0 properly: fit a **dummy load** across **TF+1** (the open-coil
check above otherwise blocks all heating), then sample `TIM1_CCR4` and the ADC
buffer together while actuating, and identify the PA0 slot by which value moves
with duty.

## Communication: a one-wire pulse-width link, no UART in the app

The sibling board runs a dock/charger link on USART1 (half-duplex on PA2, `0xC5`-framed
telemetry). **BD0099's app talks to its base over a one-wire pulse-width link on PB6 (sense) /
PB7 (open-drain drive), timed by the TIM3 10 kHz interrupt** ([decomp/src/system.c:564](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/system.c#L564));
the full protocol is in [`PROTOCOL.md`](PROTOCOL.md). The app uses no serial peripheral, which
is why the original static search (below) found "no comms":

| Check | Result |
|---|---|
| USART1 (`0x40013800`) literal refs | **3, all in the BOOTLOADER** (`0x08000254`, `0x08000894`, `0x080008b0`); **zero in the app** |
| USART1 interrupt vector | absent from the app vector table |
| I2C1 / SPI1 / SPI2 / USART2 / LPUART bases | **none anywhere** in the image |
| Inline-built peripheral bases (`movs`+`lsls`) | only `5<<28` = GPIOA and `1<<28` = an EXTI mode constant — **no hidden comms peripheral** |
| Bit-banged serial | no software UART (zero `rors`/`adcs`); the link measures pulse **lengths** by counting TIM3 ticks and drives PB7 with direct register writes, so it does not look like a bit-banged UART |

The bootloader's AN3155 link is a second interface on the same PB6 pad, reachable by erasing the
`0xA5` marker (§ above). PA2 (the sibling's comms pin) is the dock-sense input here.

### The "TX2" pad = PB6, and it is BOOTLOADER-ONLY

`fcn.080001cc` (bootloader USART init) configures, on **GPIOB** (`0x50000400`):

| write | meaning |
|---|---|
| `PUPDR` bits 13:12 ← `01` | **pull-up on PB6** |
| `MODER` bits 13:12 ← `10` | **PB6 = alternate function** |
| `AFRL` bits 27:24 ← `0` | **PB6 AF0** |
| `USART1_CR3 \|= 0x8` | **HDSEL — single-wire half-duplex** |

On PY32F030, **PB6 AF0 = USART1_TX** (PB7 AF0 = USART1_RX, not configured — the
half-duplex mode uses the TX pin alone). So a silkscreened **TX2** pad on PB6 is
the bootloader's programming/one-wire port.

**The application never uses it as a UART** — the live snapshot showed PB6 as a
plain input, and the app re-arms it as an **EXTI on both edges** before sleep
(`0x10310000` at `0x08001f88`). So PB6 is dual-purpose: bootloader UART at DFU
time, the base-link sense line at run time.

### Bootloader serial parameters — **115200 8E1, half-duplex on PB6**

| | |
|---|---|
| `USART1_BRR` | `0xD0` = **208** (`movs r0,0xd0; str r0,[r4,8]` at `0x0800022c`) |
| bootloader clock | **24 MHz** — `0x16e3600` passed to `fcn.08000168`, stored to its `SystemCoreClock` at `0x200000c0` by `fcn.0800069c`. **No PLL** (the *app* runs 48 MHz; the bootloader does not) |
| **baud** | 24 000 000 / 208 = **115 385 ⇒ 115200** (0.16 % error) |
| framing | `CR1 \|= 5<<10` = `0x1400` ⇒ **PCE (parity) + M0 (9-bit word) = 8E1** — as AN3155 mandates |
| | `CR1 \|= 0x2004` ⇒ RE + UE; `CR3 \|= 0x8` ⇒ **HDSEL half-duplex** |

⚠ Get the clock right or the baud is wrong by 2×: the bootloader runs at **24 MHz**,
not the app's 48 MHz. Using the app's figure would give 230400.

### How long is it in the bootloader? — **either 0 ms or forever**

There is **no dwell timer and no timeout**. `fcn.08000b8c` is a straight binary
decision:

```
bl fcn.08000168      ; clock setup (24 MHz)
bl fcn.08000148      ; check the 0xA5 marker
cmp r0, 1
beq → fcn.0800067c   ; marker intact -> jump to app IMMEDIATELY
     fcn.080001cc    ; else: init UART...
loop:fcn.0800025c    ; ...and run the command dispatcher
     b loop          ; forever (0x08000bb6, unconditional)
```

- **Marker intact** (this board's state): jumps to the app at once. The UART is
  **never initialised** on that path — which is exactly why the running app shows
  `USART1_BRR = 0`, `CR3 = 0` and `APBENR2` bit 11 clear ✔ (verified live). Nothing
  was "torn down"; it was never set up.
- **Marker erased**: initialises the UART and sits in the dispatcher **permanently**.

⇒ There is no window to race. Once you erase the marker you have unlimited time on
the wire; until you do, you get zero. Much friendlier than a timed bootloader.

### How the app enters DFU — five long frames from the base on PB6

The sibling enters DFU when its *app* sees six `0x7F` bytes on its USART link. BD0099 has no
USART in the app; it erases its own marker when the **base link** on PB6 delivers **five
consecutive frames whose data low is over 40 ms** (each under 500 ms)
([decomp/src/system.c:625](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/system.c#L625), erase call at
[system.c:629](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/system.c#L629)). Any class-1 or class-2 frame (data low ≤ 40 ms) resets the
count. `fcn.08001708` is the erase (`{TypeErase=2, PageAddress=0x08000f80, NbPages=1}`, unlock →
erase → lock, [system.c:730](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/system.c#L730)), and it has exactly **one caller**: `0x08001950`,
inside the link state machine `fcn.080017b0`. That machine reads **PB6**
(`GPIOB->IDR & 0x40`), not the PB5 draw sensor. There is no button on this board.

The counters are **TIM3 ticks of 0.1 ms**, not SysTick milliseconds (an earlier version of this
section read them as ms): `0x190` = 400 ticks = **40 ms** is the "long frame" threshold at
`0x08001932`, and the `0x96` = 150 ticks = **15 ms** comparison at `0x08001964` splits class 1
from class 2.

⇒ **Five long frames on PB6 put the device into DFU on the next reset.** Since PB6 is the same pad
the bootloader talks on, the whole update flow lives on one pin: send five frames with a ~50 ms
data low (sync low 3 ms, gap high 3 ms, see `PROTOCOL.md`), let the pod reset, then drive AN3155 at
115200 8E1 on that same pad — half-duplex, so tie TX/RX together through a resistor or use a
one-wire adapter. Alternatively erase the `0xA5` marker at `0x08000f80` over SWD.

(Not yet confirmed on hardware.)

This fits the device profile: a single-coil unit with no LEDs and a much simpler base link than
the sibling's USART telemetry, built on the same platform.

## Watchdog — same ~98.6 ms problem as the sibling

Identical design and constants to `../xf0013mb/` §6:

| Context | Function | PR | RLR | Timeout |
|---|---|---|---|---|
| **app runtime** | `fcn.080043bc(0x64)` from board init `fcn.0800502c` @`0x08005034` | 3 (÷32) | 100 | **≈ 98.6 ms** |
| app sleep | `fcn.080043e4(n)` from `fcn.0800512c` @`0x080051b6` | 6 (÷256) | `n×125`, clamped `0xFFF` | up to ≈ 4.89 s |

`fcn.080030d0` is `HAL_IWDG_Init` — writes **`KR=0xCCCC`** (software start),
`0x5555` unlock, then PR/RLR. Handle at `0x20000154`.

Note the same asymmetry as the sibling: the runtime path stores RLR **raw** while
the sleep path multiplies by 125 (`0x7d`) first — possibly a vendor bug, carried
across both boards.

⇒ **Expect the stub to die within ~1 s of any free-running attach.** The §2
watchdog-disarm patch should transfer directly:

| | |
|---|---|
| patch target | file offset `0x5034` / addr **`0x08005034`** |
| original | `ff f7 c2 f9` (`bl fcn.080043bc`) |
| patched | `00 bf 00 bf` (`nop; nop`) |

**Patch viability confirmed live ✔** — `FLASH_OPTR = 0x0000BEAA`, byte-identical
to the sibling:

- **IWDG_SW (bit 12) = 1 → software watchdog**, so NOPing the start call works.
  (Bit **12**, not bit 16 — the CMSIS header comment is wrong; methodology §7.)
- **RDP = `0xAA` → level 0, unprotected** → erase/reflash allowed, no mass-erase
  trap.
- WWDG_SW=1, nBOOT1=1, NRST_MODE=0.

So the patch → flash → verify recipe from `../xf0013mb/` §6b transfers as-is,
using the `0x08005034` target above.

## Running-app pin snapshot ✔ (single frame, 2026-07-30)

Attached **without** `--reset-halt` and caught the app running (`RCC_IOPENR =
0x23` → GPIOA/B/F clocked; PC = `0x080040AC` in app code) before the ~98.6 ms
watchdog closed the window. Pins left at reset-default ANALOG are omitted.

| Pin | Mode | AF | Pull | IDR | ODR | |
|---|---|---|---|---|---|---|
| **PA1** | AF | **13** | – | 1 | 0 | timer output (AF13 = TIM1_CH4 on the sibling) |
| PA2 | IN | – | PU | 1 | 0 | input (sibling used this for the USART dock link) |
| PA4–PA7 | IN | – | PD | 0 | 0 | parked |
| PA12 | IN | – | PD | 0 | 0 | parked |
| PA13 / PA14 | AF0 | 0 | PU / PD | 0 / 1 | | SWDIO / SWCLK |
| PB5 | IN | – | – | 0 | 0 | |
| PB6 | IN | – | – | 0 | 0 | |
| **PB7** | **OUT** | – | – | 0 | **1** | **open-drain, driven HIGH** — enable/control line |
| PF0 / PF1 / PF4 | IN | – | PD | 0 | 0 | parked |

⚠ Caveats: this is **one frozen frame**. The app may reconfigure pins as it runs
(the sibling's LED channels moved between samples), so treat "IN/parked" as
"not active at this instant", not "never used". Also, the static census said
GPIOB dominates the literal pool (12 refs) yet only PB5–PB7 show as configured
here — meaning the interesting port-B activity likely happens in states this
snapshot didn't catch. Re-snapshot after the watchdog patch for a stable picture.

## BD0099 vs XF0013MB — summary of divergences

| | XF0013MB | BD0099 |
|---|---|---|
| Bootloader | AN3155, `0xA5` marker @`0x08000f80` | **identical** |
| `FLASH_OPTR` | `0x0000BEAA` | **identical** (IWDG_SW=1, RDP 0) |
| Runtime IWDG | PR=3 RLR=100 ≈98.6 ms | **identical** |
| Constant-power LUT | `1000·√(1−i/100)` @`0x08006a2c` | **same LUT** @`0x08005964` |
| Heater channels | **two** (TIM1 CH3 PB6 + CH4 PA1) | **one** (TIM1 CH4 PA1 only) |
| RGB LED | TIM3 CH1/2/3 on PA4/5/6 | **none** — TIM3 is the 10 kHz base-link time-base |
| User input | draw sensor on PA12; PF1 is charge detect (no button) | **no button** — draw sensor on **PB5**; PA2 dock sense |
| ADC channels | 0, 7, 12 | **0 + 12** (live `CHSELR=0x1001`) |
| Dock link | USART1 half-duplex on PA2, 57600 8E1, with ISR | **one-wire pulse-width link** on PB6 (sense) / PB7 (drive), TIM3 10 kHz ([system.c:564](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/system.c#L564)) |
| Config page | `0x0800f000` magic-guarded counter, read and written | read at boot, **never written** ([fire.c:396](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0099/decomp/src/fire.c#L396)) |
| Flash used | 61568 B (94 %) | 23348 B (36 %) |

So BD0099 is a **substantially simpler device**: same silicon, same vendor HAL,
same bootloader and power-regulation maths, but one coil, no LEDs, a pulse-width base link
instead of USART telemetry, and no persistent counter.

## Open / next steps

1. ~~PA0 ANALOG but not in `CHSELR`~~ — **resolved live: `CHSELR = 0x1001`, PA0
   *is* converted.** Remaining question is *what* PA0 senses (≈0.17 V at idle);
   watch it while the device is actuated.
2. TIM1 ARR/PSC are runtime-computed; confirm the 3000 Hz target live.
3. The sleep path uses `4914000/(raw − 0x41a)` vs the run path's `4914000/raw` —
   determine which is authoritative.
4. `fcn.08004dfc` configures PA13 twice and never releases PA14 (probable
   copy-paste bug); confirm with a live `GPIOA->MODER` read after sleep entry.
5. Apply the IWDG-disarm patch (target `0x08005034`, viability confirmed above; **not applied
   yet**: `pod_bd0099.bin` is the stock image, same md5 as the backup)
   for stable running-app work, then re-take the §3 snapshot — the single frame
   captured so far shows several pins parked that are probably active in other
   states.
