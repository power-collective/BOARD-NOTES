# sky-v1.4 — disposable vape board (3-position switch, pulse-count LED driver), PY32F002B, SDK-protected

A vape PCB built on the same PY32F002B / PY32C641 silicon as [`../alpha-led-m/`](../alpha-led-m/).
Its whole flash is covered by SDK protection (`FLASH_SDKR = 0x0F00`): neither SWD nor code running
on the CPU can read it, so there is no firmware image. Everything known comes from live register
snapshots, reset-stepping and bench actuation, summarised in "Summary — what we learned" below;
the only non-destructive path to the code is single-step inference (see "Ways out").

## At a glance

| | |
|---|---|
| PCB marking | `sky-v1.4`, date code 2025/08/26 |
| Sold as | unknown (photo of the intact device needed) |
| MCU | Puya PY32F002B (PY32C641), Cortex-M0+ r0p1, 24 KB flash; DBGMCU IDCODE `0x20220064`. **Clock: 24 MHz assumed, not measured**: `ICSCR` HSI_FS = 4 and `CFGR = 0` (HSI, no prescaler; [snapshot_live_1.json:38](https://github.com/power-collective/BOARD-NOTES/blob/main/sky-v1.4/snapshot_live_1.json#L38)), the same setting alpha-led-m measured at 23.81 MHz, and SysTick `RVR = 2399` ([snapshot_live_1.json:16](https://github.com/power-collective/BOARD-NOTES/blob/main/sky-v1.4/snapshot_live_1.json#L16)) gives a 100 µs tick only at 24 MHz. **SRAM: not measured**; the part family has 3 KB (as on alpha-led-m), and the initial SP `0x20000600` means the image uses at most the bottom 1.5 KB |
| Protection | RDP level 0 (`OPTR` byte `0xAA`) but **SDK protection over the entire flash** (`FLASH_SDKR = 0x0F00`); only the vector table `0x08000000`–`0x080000AF` reads back; CPU data reads of the region HardFault |
| Firmware dump | none (not dumpable without a mass erase) |
| Firmware status | not dumpable; live notes only (snapshot, reset-stepped init order, bench tests) |
| Key pins | PA0 + PB7 = 3-position switch (2-bit code); PB3 = CLK, PB4 = LATCH of a data-less pulse-count LED-driver protocol; PA3 / PA7 = coil-gate candidates (not bench-tested); PA2 / PB6 = SWD; ADC ch9 only |
| Bring-up | BMP (`/dev/cu.usbmodem1101`); charge the cell first (`BOREN=1` level 5, a flat cell brownout-loops the part); hardware IWDG ~100 ms (`IWDG_SW=0`) but `DBGMCU_APBFZ1` IWDG freeze latches; use single-stepping, not halted polling, for fast signals |
| Open questions | coil gates (PA3 / PA7?); puff-sensor pin; PB1 role; LED-driver IC identity; ADC ch9 is VREFINT on this part (alpha-led-m static notes), so it reads VDD: whether VDD is the cell directly is unverified; clock and SRAM size not measured |

## Documents

- [`README.md`](README.md) — this file: identity, SDK-protection proof and ways out, bring-up, reset-stepped init, live pin map, bench findings, summary, open items
- [`snapshot_live_1.json`](snapshot_live_1.json) — raw live register snapshot (2026-09-19)
- [`tools/snapshot_f002b.py`](tools/snapshot_f002b.py) — live register snapshot for PY32F002B over a BMP
- [`tools/sdk_copy.s`](tools/sdk_copy.s) / [`tools/sdk_copy.bin`](tools/sdk_copy.bin) — RAM copy shellcode used to prove the CPU cannot read the protected region (patchable src/dst/count literals at `0x14`/`0x18`/`0x1C`)
- Related: [`../dxw-mn30/BOOT_TRACE.md`](../dxw-mn30/BOOT_TRACE.md) and `RE_METHODOLOGY.md` §3c (in the parent py32-board-tools workspace, not in this repo) — the single-step inference method for SDK-protected parts

## Notes

**Original heading:** sky-v1.4 (date code 2025/08/26) — PY32F002B / PY32C641 — **SDK-PROTECTED, NOT DUMPABLE**

A vape PCB. Same silicon family as `../alpha-led-m/` (PY32F002B, aka PY32C641),
**not** the PY32F030 of the BD00xx boards.

## Identity (live, 2026-09-18, BMP on /dev/cu.usbmodem1101)

| | |
|---|---|
| CPUID | `0x410CC601` → Cortex-M0+ r0p1 |
| DBGMCU IDCODE | `0x20220064` → same as alpha-LED-M (PY32F002B) |
| UID (@`0x1FFF0000`) | `0x41503543 0x30313706 0x00EFC457` |
| Vectors | SP `0x20000600`, reset `0x0800019D`, NMI `0x0800383D`, **HardFault `0x080029DD`** |
| VTOR | `0x08000000` (not relocated) |
| `FLASH_OPTR` | `0x0000CBAA` → RDP `0xAA` **level 0**, **BOREN=1**, BORF_LEV=5, **IWDG_SW=0 (hardware watchdog)** |
| `FLASH_SDKR` | **`0x00000F00`** → SDK_STRT=0, SDK_END=15 |
| `FLASH_WRPR` | `0x0000003F` |
| IWDG | PR=3, RLR=`0x64` (100) → **~100 ms** (vs 1 s on alpha-LED-M) |
| SysTick RVR | `0x95F` = 2399 (2400-cycle period) → **100 µs** if SYSCLK is 24 MHz (assumed from `ICSCR` HSI_FS = 4, not measured) |

## ⛔ The firmware cannot be dumped — SDK protection

`FLASH_SDKR = 0x0F00` (start 0, end 15) covers the **whole** flash. Effect:

- **SWD reads return `0x00000000`** for everything except the vector table
  (`0x08000000`–`0x080000AF`, which stays readable).
- **The CPU itself cannot read it either.** An injected RAM shellcode doing
  `ldr r3,[r0]` from `0x08000400` **HardFaults on that exact instruction** —
  single-stepped, it executed 3 register loads fine then vectored straight to
  `0x080029DC` = the HardFault vector `0x080029DD & ~1`.
- **Both controls passed**, so the shellcode is correct: RAM→RAM copied
  (`00 36 6e 01 …`) and vector-table→RAM copied
  (`00 06 00 20 9d 01 00 08 …`). Only the protected region faults.

⇒ SDK on this part blocks **instruction-fetch-external data reads** of the
region, not merely debug access. Code *inside* the region can run (the firmware
works), but nothing outside it may read it. There is no read path.

⚠ **RDP level 0 is misleading here.** The usual `OPTR & 0xFF == 0xAA` check says
"unprotected"; SDK is a *separate* mechanism on the F002B and is what matters.
Check `FLASH_SDKR` on every F002B before assuming an image is recoverable.

### Ways out (none taken — all destructive or unproven)

1. **Clear SDKR in the option bytes** → triggers a **mass erase** on these parts.
   Destroys the firmware, and we have no backup *because* we cannot read it.
   **Do not do this unless the firmware is expendable.**
2. **Glitch / fault injection** against the SDK check — out of scope here.
3. **Work live without an image** — live register snapshots + pin experiments,
   which is how most of `../alpha-led-m/`'s pin map was actually proven anyway.
4. **Single-step inference — non-destructive, proven on DXW-MN30.** The core
   *executes* the protected region even though it cannot *read* it, so the code
   can be reconstructed from register deltas while single-stepping. See
   `../../RE_METHODOLOGY.md` §3c and `../dxw-mn30/BOOT_TRACE.md`.
   What it needs here:
   - Catch boot with the probe's reset vector catch
     (`monitor vector_catch enable reset hard`) — this also recovers the reset
     vector, which is otherwise unreadable.
   - **Kick the watchdog from the host** (`0xAAAA` → `IWDG_KR`) every few steps,
     or the IWDG resets the core mid-trace and the result masquerades as a tight
     init loop. This also sidesteps the brownout/short-window problem noted
     below, since stepping never lets the core free-run.
   - Expect a **functional reconstruction, not a flashable image**: stores,
     `cmp`/`tst` and `nop` write no register and are invisible (33% of PCs on
     DXW-MN30). Coverage is limited to code that runs on the traced boot
     (30.2% there), and this part's SDKR covers *all* 16 pages, so everything
     interesting is inside.
   Given the whole flash is protected here, this is the only non-destructive
   path to any of the firmware's logic.

`tools/sdk_copy.s` / `.bin` = the copy shellcode (src/dst/count are patchable
literals at offsets `0x14`/`0x18`/`0x1C`), kept for reuse on other targets.

## Bring-up notes

**The board arrived with a flat cell and was brownout-resetting.** `RCC_CSR`
showed `PWRRST`+`IWDGRST`; the link died after 50–60 ms, and the PC jumped
between unrelated addresses. `BOREN=1` at level 5 in the option bytes means the
part resets itself on a supply dip. **After ~10 min on charge: 88 consecutive
halts, 0 link drops.** Confirm supply stability *before* concluding anything
about memory.

⚠ I initially mistook the protected-region zeros for a brownout artifact. They
were not: every non-zero byte ever read, in both the bootlooping and stable
states, was inside the vector table. Two separate problems.

`DBGMCU_APBFZ1` bit 12 (IWDG freeze) **does latch** on this part, so the 100 ms
hardware watchdog is not an obstacle to debugging. Note `IWDG_SW=0` = the
watchdog is hardware-started, so the sibling boards' "NOP the IWDG init" flash
patch is **not applicable** here even if the flash were writable.

## Live snapshot + reset-stepped init (2026-09-19)

No firmware image (SDK-protected), so the pin map is being built purely from
live registers and reset-stepping. Raw words: `snapshot_live_1.json`.

### Method that worked

`DBGMCU_APBFZ1` bit 12 latches, so halting is safe despite the 100 ms hardware
watchdog. Reset with `reset_via_aircr()`, then either single-step
(`tools/…`, ~12 000 steps only reaches the first config writes — the init is
long) or **free-run in increments and diff the registers**, which is far more
practical:

```
reset -> 5 ms -> 20 ms -> 100 ms -> 500 ms -> 2000 ms, dumping GPIO/TIM/ADC each time
```

### Init proceeds in three distinct phases

| Phase | When | What happens |
|---|---|---|
| 1 | ~step 540 (`PC 0x08002F94`) | `RCC_IOPENR = 7` (GPIOA/B/C clocked); `GPIOA_ODR = 0x88` (**PA3 + PA7 preset HIGH before being made outputs**) |
| 2 | steps 606–678 (`PC 0x08003700`/`0x0800370A`) | PA3 then PA7 switched ANALOG→**OUTPUT**. Everything else still analog. Stable through ~20 ms. |
| 3 | between 20 ms and 100 ms (`PC 0x08004A4A`) | the **bulk** of the pin map appears at once, plus `APBENR2 = 0x100001` (ADC + SYSCFG) and the ADC starts converting |

Two pins move **after** the main init: **PB4** goes IN→OUT high between 100 ms
and 500 ms, and **PB3**'s output flips 0→1 between 500 ms and 2 s. So they are
driven by runtime logic, not board init.

**PA3 and PA7 are configured first and preset high** — the classic signature of
gate drives that must be held OFF from the earliest possible instant (compare
the alpha-LED-M, where the active-low coil gates idle high). **Prime coil-gate
candidates.**

### Live pin map (settled state, ~2 s after reset)

| Pin | Mode | Level | Note |
|---|---|---|---|
| PA0 | IN | 1 | |
| PA1 | IN PU | 1 | |
| **PA2** | **AF0** | 1 | SWD (SWDIO) |
| **PA3** | **OUT** | **1** | set first, preset high — **coil gate candidate** |
| PA4 | IN PU | 1 | |
| PA5 | IN PU | 1 | |
| PA6 | IN PU | 1 | |
| **PA7** | **OUT** | **1** | set first, preset high — **coil gate candidate** |
| PB0 | IN PU | 1 | |
| **PB1** | **OUT** | **0** | idles low |
| PB2 | IN | 1 | |
| **PB3** | **OUT PU** | 0→**1** | flips high after ~0.5–2 s (runtime) |
| **PB4** | IN→**OUT PU** | 1 | becomes an output after ~100–500 ms (runtime) |
| PB5 | IN PU | 1 | |
| **PB6** | **AF0** | 0 | SWD (SWCLK) |
| PB7 | IN | 0 | |
| PC0 | IN PU | 1 | |
| PC1 | IN PD | 0 | |
| PC2–PC7 | IN | 0 | reset default, likely not bonded |

### Peripherals — very different from the alpha-LED-M

- **No timer runs at all.** TIM1 `CR1=0`, `CCER=0`, `ARR=0xFFFF` (reset state);
  TIM14 likewise. `APBENR2 = 0x100001` = **ADC + SYSCFG only — TIM1 is not even
  clocked.** So there is **no PWM anywhere**: no LED dimming channel, and any
  coil drive must be plain GPIO switching.
- **ADC: `CHSELR = 0x200` = channel 9 only**, same as the alpha-LED-M, `CCR`
  VREFEN, no temp sensor, watchdog thresholds wide open. Live `DR` ≈ 1169–1172.
  If the sibling's Vrefint-ratiometric scheme holds, that is ≈**4.19 V** —
  a freshly-charged cell, consistent with the charging we just did.
- `APBENR1 = 0x98000000` (LPTIM + PWR + DBG) but **LPTIM `CR=0`, `ARR=1`** —
  clocked, not running.
- **`NVIC_ISER = 0` and `EXTI_IMR = 0x20000000`** (line 29 only, internal) —
  again fully polled, no external interrupts, exactly like the alpha-LED-M.
- COMP1 `CSR = 0x01C00000` with **EN=0** — same undriven read as the sibling,
  the comparator is off.
- SysTick `RVR = 0x95F` = 2399 → **100 µs** at an assumed 24 MHz (the sibling used 9600/400 µs).
  The 24 MHz is read from `ICSCR` HSI_FS = 4 / `CFGR = 0`, not timed on this board.

### Implication for the board's design

With **no PWM channel**, there is no timer-driven brightness or coil drive. The
pin usage is sparse: two early-preset outputs (PA3 / PA7), two runtime outputs
(PB3 / PB4, which single-stepping later showed to be a 2-wire pulse-count
LED-driver bit-bang, see "Serial output to the LED array" below), one ADC channel,
and a lot of pulled-up inputs. Everything here is inference from register state
and stepping, and the static-analysis route is closed, so **every claim needs a
bench check** (the alpha-LED-M's static pass was wrong about five pins).

## Bench findings — switch and the serial output path (2026-09-19)

### 3-position switch = **PA0 + PB7**, a 2-bit code [CONFIRMED]

User moved the switch far → middle → near, repeatedly, while sampling. Both pins
are inputs; only these two ever changed:

| Code (PA0, PB7) | Occurrences | |
|---|---|---|
| `1,1` | 37 | one end position |
| `0,1` | 595 | the resting/most-used position |
| `1,0` | 34 | the other end position |
| `0,0` | **0** | never seen — confirms a 3-position switch on 2 lines |

The 4th combination never appearing is the proof it is one 3-way switch rather
than two independent inputs. (The alpha-LED-M and BD0053 both used a *resistor
divider into the ADC* for this — **this board uses two digital lines instead**.)

### Serial output to the LED array = **PB3 (CLK) + PB4 (LATCH)** — and there is NO data line

PB3/PB4 were seen toggling through all four combinations. Single-stepping (the
only reliable way — halted polling aliases badly) gives the true waveform:

| | |
|---|---|
| **PB3** | toggles **26×** in a tight 6–8 instruction loop at `0x08001CCA`–`0x08001CE0` = the **shift loop** |
| **PB4** | toggles **3×**, separately, in `0x080009E0`–`0x080009FE` = the **frame/latch** routine |

**Critically: stepping while watching all three ports' ODR shows that *only*
PB3 and PB4 ever change.** No GPIOA, GPIOC or other GPIOB bit moves during a
burst. So this is **not** a CLK+DATA pair like the alpha-LED-M's PA6/PA7.

⇒ **A 2-wire, data-less protocol**: the information is carried by *counting
clock pulses* between latch pulses, not by a data line. That is the signature of
the **single-wire/2-wire LED-driver control ICs** common in this product class
(address-by-pulse-count: N rising edges select channel/brightness N, a latch
pulse commits). The firmware's inner loop emitting a variable number of PB3
pulses then framing with PB4 fits exactly.

Sequence observed: a run of PB3 pulses (loop at `0x08001CCA`), then control
passes to `0x080009E0` where PB4 goes high, PB3 pulses once more, PB4 returns
low, then back to the PB3 loop.

⚠ `SPI1` and `I2C` are **not clocked** (`APBENR2 = 0x100001` = ADC + SYSCFG
only), so this is necessarily bit-banged — consistent with what we see.

### Method note

Halted polling **cannot** see this correctly: sampling at ~1 ms while the core
is halted between reads aliased the waveform into "both pins toggle at similar
rates, mostly idle high", which is wrong. **Free-run until the PC lands in the
bit-bang region, then single-step** — that gives the real instruction-by-
instruction pin sequence.

## Summary — what we learned, and the hard limit we hit

**The blocker: `FLASH_SDKR = 0x0F00` protects the entire flash.** Not only does
SWD read it back as zeros — **the CPU cannot read it either**. An injected RAM
shellcode HardFaulted on the exact `ldr` that touched the region, single-stepped
and proven with two passing controls (RAM→RAM and vector-table→RAM both copied
fine). There is no read path short of clearing SDKR, which **mass-erases the
part** and would destroy the only copy of the firmware. So: **no image, no
static analysis, no function addresses, no lookup tables.** Everything below was
obtained from live registers, reset-stepping and bench actuation alone.

Compare the other two boards, where a dump drove everything: BD0073 and
alpha-LED-M both gave up their power tables, thresholds and state machines from
the image. Here none of that is reachable.

**What we did establish, all live-confirmed:**

| Finding | Confidence |
|---|---|
| PY32F002B/C641, UID `0x41503543 0x30313706 0x00EFC457`, 24 KB flash | certain |
| Hardware IWDG ~100 ms (`IWDG_SW=0`), but `DBGMCU` freeze latches → debugging is workable | certain |
| `BOREN=1` level 5 — a flat cell brownout-loops the part; charge before doing anything | certain |
| SysTick `RVR = 2399` | certain; = 100 µs only at the assumed 24 MHz (HSI_FS = 4, not measured) |
| **Init order:** clocks → `GPIOA_ODR=0x88` (PA3+PA7 preset HIGH) → PA3/PA7 made outputs → everything else at 20–100 ms | certain |
| **PA3 + PA7 = coil-gate candidates** (configured first, preset high = held OFF from the earliest instant) | strong inference, **not** bench-tested |
| **PA0 + PB7 = 3-position switch**, 2-bit digital code, 4th combination never observed | certain (user actuated) |
| **PB3 = CLK, PB4 = LATCH**, bit-banged, **no data line on any port** ⇒ pulse-count LED-driver protocol | certain (single-stepped) |
| ADC ch9 only; ≈1170 raw ≈ 4.19 V by the sibling's Vrefint formula = the charged cell | strong, formula unverified here |
| **No timer runs; TIM1 not even clocked** ⇒ no PWM anywhere, so no brightness channel and any coil drive is plain GPIO | certain |
| No SPI/I2C/USART clocked; `NVIC_ISER=0` — fully polled, like the sibling | certain |

**What we could not determine, and why:**

- **Any firmware logic** — power levels, wattage table, puff timeout, coil-check
  thresholds, battery curve, usage counters. All of this lived in flash on the
  other boards. Unreachable here.
- **Which pin is the puff sensor.** Narrowed to PA1/PA4/PA5/PA6/PB0/PB2/PB5/
  PC0/PC1, but the draw sensor was never actuated during a capture.
- **What PB1 does** (the only other output, idles low). Possibly array power.
- **Confirmation that PA3/PA7 are the coil gates.** The alpha-LED-M's equivalent
  took one bench test (drive low, watch the output) — not yet done here, and
  worth knowing whether a coil/load is fitted before trying.
- **The LED driver's identity and channel map.** Identifying the IC from its
  markings would confirm the pulse-count protocol.

**Transferable lessons:**

1. **Check `FLASH_SDKR` on every PY32F002B before planning a dump.** `OPTR`'s
   RDP byte read `0xAA` = "level 0, unprotected", which is *actively misleading*
   — SDK is a separate mechanism and is the one that matters.
2. **Halted polling aliases fast signals into nonsense.** It reported PB3/PB4 as
   "toggling at similar rates, mostly idle high"; single-stepping showed a 26:3
   ratio and the real loop structure. For anything faster than a few hundred Hz:
   free-run until the PC enters the region, then single-step.
3. **Reset-stepping recovers the init order without an image**, and the *order*
   is itself evidence — pins configured first and preset to a safe level are
   almost always power-stage gates.
4. **Confirm supply stability first.** Brownout resets and protected-memory
   zeros look similar at a glance; they were two separate problems here and I
   initially conflated them.

## Open items

1. Everything about the firmware's behaviour — no image, so no static analysis.
2. **Which pins are the coil gates.** PA3 and PA7 are the candidates (configured
   first, preset high). Needs the bench test: drive each low and watch the
   output. ⚠ Check whether a coil/load is fitted before driving anything.
3. ~~What PB3/PB4 drive~~ **RESOLVED: PB3 = CLK, PB4 = LATCH** of a data-less
   2-wire LED-driver protocol (see above). **PB1** (idles low) is still
   unexplained — possibly the array's power/enable.
4. Which input is the **puff sensor**. PA0 and PB7 are now accounted for (the
   switch); remaining inputs are PA1/PA4/PA5/PA6/PB0/PB2/PB5/PC0/PC1.
   Actuating the draw sensor while sampling resolves it.
5. **Which LED-driver IC** — identifying it from the package/markings would
   confirm the pulse-count protocol and give the channel map.
6. Whether ADC ch9 is the battery (≈4.19 V by the sibling's formula — plausible
   for the freshly charged cell, unconfirmed).

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md | 24 MHz and 100 µs SysTick stated as certain | 24 MHz assumed from `ICSCR` HSI_FS = 4 / `CFGR = 0`; SysTick 100 µs follows only at that clock | [snapshot_live_1.json:38](https://github.com/power-collective/BOARD-NOTES/blob/main/sky-v1.4/snapshot_live_1.json#L38), [snapshot_live_1.json:16](https://github.com/power-collective/BOARD-NOTES/blob/main/sky-v1.4/snapshot_live_1.json#L16) |
| 2026-12-16 | README.md | SysTick `RVR = 0x95F = 2400` | `0x95F` = 2399 (2400-cycle period) | [snapshot_live_1.json:16](https://github.com/power-collective/BOARD-NOTES/blob/main/sky-v1.4/snapshot_live_1.json#L16) |
| 2026-12-16 | README.md | SRAM size "not stated" | not measured; family has 3 KB; SP `0x20000600` bounds the image's use to 1.5 KB | vector table (Identity section) |
| 2026-12-16 | README.md | "no LED-driver bit-bang visible" with a "superseded" marker | PB3 / PB4 pulse-count LED-driver bit-bang, stated in place | single-step capture ("Serial output to the LED array") |
