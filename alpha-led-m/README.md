# alpha-LED-M-V0.2 — disposable vape main board (LED-array display, dual coil), PY32F002B

Main board of a disposable vape with a bit-banged LED-array display, a button that cycles three
power levels (12 / 16 / 20 W markings) and two coil outputs. The 24 KB flash was dumped (two
identical reads), statically analysed with radare2, and the pin map was then checked on the bench,
which corrected several code-only pin attributions. The authoritative pin map is the
"Hardware-confirmed pin map" section below; the full static pass is in
[`STATIC_ANALYSIS_NOTES.md`](STATIC_ANALYSIS_NOTES.md).

## At a glance

| | |
|---|---|
| PCB marking | `alpha-LED-M-V0.2`, date code 250820 |
| Sold as | unknown (photo of the intact device needed) |
| Product | disposable vape, power levels marked 12 / 16 / 20 W |
| MCU | Puya PY32F002B (marketed PY32C641), Cortex-M0+ r0p1, 24 MHz HSI (23.81 MHz measured), 24 KB flash / 3 KB SRAM; DBGMCU IDCODE `0x20220064` |
| Protection | not determined: `FLASH_OPTR` / `FLASHSIZE` do not read back through the AP on this part; flash read out without error |
| Firmware dump | [`alpha_led_m.bin`](alpha_led_m.bin) md5 `04b782ece051e42d8f1ad81e15e52af7`; [`dump1.bin`](dump1.bin) and [`dump2.bin`](dump2.bin) are two independent reads, identical; backup [`backups/alpha_led_m_original_20260918.bin`](backups/alpha_led_m_original_20260918.bin) (same md5) |
| Firmware status | static notes (radare2, 175 functions) + live snapshot + bench pin tests; single image, no bootloader split; no rebuildable source |
| Key pins | PB0 / PA1 = coil 1 / coil 2 gates (active-low P-FETs, bench; driven by `fcn.08002ec0`, [tools/full_disasm.txt:6843](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L6843)); PA5 = coil sense excitation (≈6.8 Ω leg, bench; LOW in `fcn.08001958`, [tools/full_disasm.txt:3670](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L3670)); PB5 = TIM1_CH3 LED-array brightness; PA6 / PA7 = LED-array CLK / DIN (bit-bang); PB1 = button; PB3 = mic (active-high); PB2 = open question |
| Bring-up | Black Magic Probe (`/dev/cu.usbmodem1101`), `pyrsp` attach halts in place; `DBGMCU_APBFZ1.DBG_IWDG_STOP` latches, so halts are safe despite the ~1 s IWDG; use `tools/snapshot_f002b.py` (F002B peripheral set, UID at `0x1FFF0000`) |
| Open questions | what starts firing: no path gated on the puff flag `0x2000000a` was found; the firing path in `fcn.08000fec` needs an input event **and PB2 LOW** ([tools/full_disasm.txt:2401](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L2401)), which never happened on the bench; what PB2 is (likely `det` / `ok` from the charge board); PC1 role; RDP state; usage-page fields `+0x18`..`+0x24`; a real puff has not been captured (coils removed) |

## Documents

- [`README.md`](README.md) — this file: identity, bring-up, clock, live snapshot, bench experiments, hardware-confirmed pin map, PB2 question, open items
- [`STATIC_ANALYSIS_NOTES.md`](STATIC_ANALYSIS_NOTES.md) — radare2 static pass: boot chain, function inventory, clocks, peripheral census, ADC / battery formula, coil-sense and the software coil-gate path (§4.5), LPTIM, IWDG, sleep, LED-driver bit-bang, flash data. Its pin labels were corrected to the README's hardware-confirmed pin map on 2026-12-16
- [`snapshot_live_1.json`](snapshot_live_1.json) — raw live register snapshot of the running board (2026-09-18)
- [`alpha_led_m.bin`](alpha_led_m.bin), [`dump1.bin`](dump1.bin), [`dump2.bin`](dump2.bin), [`backups/`](backups/) — the 24 KB flash image and its source reads
- [`tools/snapshot_f002b.py`](tools/snapshot_f002b.py) — live register snapshot for PY32F002B over a BMP
- [`tools/dump_flash_bmp.py`](tools/dump_flash_bmp.py) — flash dump over the BMP with IWDG frozen
- [`tools/r2_periph_scan.py`](tools/r2_periph_scan.py) → [`tools/periph_census.txt`](tools/periph_census.txt) — peripheral literal-pool census with the inline-GPIO fix
- [`tools/decode_gpio_table.py`](tools/decode_gpio_table.py) → [`tools/gpio_table.txt`](tools/gpio_table.txt) — decode of the MX_GPIO_Init pin table at `0x08003A34`
- [`tools/r2_afl.txt`](tools/r2_afl.txt), [`tools/full_disasm.txt`](tools/full_disasm.txt), [`tools/r2_show_fn.sh`](tools/r2_show_fn.sh) — radare2 function list, full linear disassembly, per-function listing helper

## Notes

**Original heading:** alpha-LED-M-V0.2 (date code 250820) — PY32F002B / PY32C641

**This is a vape** (different brand/form factor from the BD00xx boards, same
product category). A **different part family** from the other vape boards in
this workspace: PY32F002B (marketed as PY32C641), not PY32F030. 24 KB flash, 3 KB SRAM, 8-pin GPIO ports
A/B/C, **no DMA, no TIM3/16/17, no GPIOF**. Static analysis:
[`STATIC_ANALYSIS_NOTES.md`](STATIC_ANALYSIS_NOTES.md).

## Identity (live, 2026-09-18, Black Magic Probe on /dev/cu.usbmodem1101)

| | |
|---|---|
| CPUID | `0x410CC601` → Cortex-M0+ r0p1 |
| DBGMCU IDCODE | **`0x20220064`** (vs `0x60001000` on the PY32F030 boards) |
| UID | `0x41503543 0x30313219 0x0110F558` (@ **`0x1FFF0000`**, not `0x1FFF0E00`) |
| Flash | 24 KB, `0x08000000`–`0x08005FFF`; content to the very end (`0x08005F80` populated) |
| SRAM | 3 KB @ `0x20000000`; live SP ≈ `0x200004F8` |
| Vectors | SP `0x200004F8`, reset `0x080000E1`; **VTOR stays `0x08000000`** (not relocated) |
| Image | `alpha_led_m.bin` md5 `04b782ece051e42d8f1ad81e15e52af7` — two independent dumps identical |

Backup: `backups/alpha_led_m_original_20260918.bin`.

⚠ `FLASH_OPTR` (F002B offset `+0x128`) and `FLASHSIZE` (`0x1FFF01FC`) both read
as `0x00000000` / `0xFFFFFFFF` through the AP — **not readable on this part**, so
RDP level is unconfirmed (the F030 boards' `0xAA` check does not transfer).
Reads past `0x08005FFF` return `0x00000000` rather than faulting, so the flash
boundary shows up as *content*, not as a bus error.

## Bring-up

Same transport as the BD0073: `pyrsp` attach halts in place (no reset), and
`DBGMCU_APBFZ1.DBG_IWDG_STOP` **latches** (`APBFZ1` reads `0x1000` after the
write), so halts are safe despite the ~1 s watchdog. 24 KB dumps in 1.8 s.

```sh
venv/bin/python BOARD_NOTES/alpha-led-m/tools/snapshot_f002b.py /dev/cu.usbmodem1101 out.json
venv/bin/python BOARD_NOTES/alpha-led-m/tools/dump_flash_bmp.py out.bin /dev/cu.usbmodem1101 0x6000
```

`tools/snapshot_f002b.py` is the F002B-specific snapshot (correct peripheral
set, GPIOC instead of GPIOF, UID base moved). Raw words in `snapshot_live_1.json`.

## Clock — 24 MHz (corrected; my first reading of 12 MHz was wrong)

**SYSCLK = 23.81 MHz measured**, i.e. nominal **24 MHz** (−0.8 %). `HSI_FS = 4`
→ 24 MHz HSI, `HSIDIV = /1`, `HPRE = /1`, `SW = HSI`. The registers were right
all along; my arithmetic was not.

**How the error happened, and what settled it.** I timed the counter at
`0x20000064` (1240/s), assumed it incremented once per SysTick IRQ, and with
`SYST_RVR+1 = 9600` derived 11.9 MHz. The static pass instead found
`HAL_InitTick` dividing by **2500** → SysTick at 2500/s → 400 µs per IRQ at
24 MHz. Two readings, 2× apart.

The tiebreaker was **not** either register but the **LED animation**: the static
animation table entry is **3000 ms nominal**, and I had independently measured
**3.07 s** of wall-clock trough-to-trough. A 2 % match is only possible if the
firmware's animation timebase is a true millisecond — which requires 24 MHz.

⇒ **`0x20000064` is not a millisecond counter.** It advances at 1240/s (≈ every
2nd SysTick IRQ); the ms timebase the animation uses is a different variable.
Don't use `0x20000064` as a clock reference.

| | |
|---|---|
| SYSCLK | 23.81 MHz measured / 24 MHz nominal |
| SysTick | RVR+1 = 9600 → **400 µs** (2500 Hz) |
| TIM1 CH3 PWM | 24e6 / 2400 / 100 = **100 Hz**, 100 duty steps |
| LED breathe cycle | 3000 ms table / **3.07 s** measured ✔ |

⚠ `RCC_CR` reads `0x00000500` with **HSION = 0, HSIRDY = 0** on a demonstrably
running core — those bits appear not to read back through the AP on this part.
Ignore them; `ICSCR`/`CFGR` and the measurement agree.

## Live snapshot of the running app

**State proven live:** PC in the main loop at `0x08002DAC`/`0x08002DB0`,
`RCC_IOPENR = 0x7` (GPIOA/B/C all clocked).

**Enables:** AHBENR `0x300`. APBENR1 `0x98000000` = LPTIM + PWR + DBG. APBENR2
`0x00100800` = **ADC + TIM1 only**. No USART, SPI, I2C, or TIM14 clock — so any
serial output on this board must be **bit-banged**.

**`NVIC_ISER = 0x00000000` — not one interrupt is enabled.** Everything is
polled from the main loop; SysTick (exception 15, not in ISER) is the only
possible periodic handler. `EXTI_IMR = 0` too, with `EMR = 0x20000000` (line 29)
→ EXTI is wired for **event/wakeup**, not interrupts.

### The board is breathing an LED — TIM1 CH3

`CR1=1`, `PSC=0x95F` (2399), `ARR=0x63` (99), `CCMR2=0x0070` (CH3 PWM1),
`CCER=0x0100` (CC3E, **CC3P=0 active-high**), `BDTR` MOE set. Only CH3 is
enabled; CCR1/2/4 are 0.

At 24 MHz: 24e6 / 2400 / 100 = **100 Hz**, 100 steps of duty resolution.

**CCR3 sweeps continuously** — eight samples 350 ms apart read
`83 → 100 → 79 → 57 → 35 → 13 → 24 → 47`, i.e. a ramp up to full, down to ~13 %,
and back up. That is a **breathing/fade animation**, not a static brightness, and
it confirms the single PWM channel is the product's LED output.

### ADC — one channel, steady

`CR=1` enabled, `CHSELR = 0x200` → **channel 9 only**, `SMPR=7` (longest sample),
`CCR = 0x00400000` (VREFEN, **no temperature sensor**), `IER=0`, `TR=0x0FFF0000`
(high threshold at max = watchdog effectively disabled). **No DMA on this part**,
so the app must poll `DR`. Live `DR` ≈ **1293–1296**, rock steady across samples.

Channel 9 is the internal **VREFINT** on this part, and the firmware computes
`VDD_mV = Vrefcal × 4095 / raw` with `Vrefcal` read at runtime from the UID calibration
(1200 mV → 4914000; `STATIC_ANALYSIS_NOTES.md` §6.2–6.3): 1295 → **3.79 V** supply.

### GPIO map (8 pins per port)

| Pin | Live | Note |
|---|---|---|
| PA0 | ANALOG | ADC candidate |
| PA1 | OUT **high** | |
| PA2 | **AF0**, IDR=1 | |
| PA3 | ANALOG | ADC candidate |
| PA4 | ANALOG | ADC candidate |
| PA5 | OUT **high** | |
| PA6 | OUT **high** | |
| PA7 | OUT **high** | |
| PB0 | OUT **high** | |
| PB1 | IN **pull-up**, IDR=1 | button candidate (idle high) |
| PB2 | IN, IDR=1 | |
| PB3 | IN, IDR=0 | |
| PB4 | ANALOG | ADC candidate |
| PB5 | **AF2**, ODR=1 | **TIM1_CH3 candidate = the LED** (only AF2 pin) |
| PB6 | **AF0**, IDR=0 | |
| PB7 | ANALOG | ADC candidate |
| PC0 | **AF0** pull-up, IDR=1 | |
| PC1 | OUT low | |
| PC2–PC7 | IN (reset default) | likely not bonded on this package |

**PB5 toggles between samples** (GPIOB IDR alternated `0x07`/`0x27`), consistent
with it being the live PWM output. PA2/PB6/PC0 sit at AF0 — on this part AF0 is
usually SWD/reset/MCO-type functions; SWD is the obvious candidate for two of
them since we are attached over SWD.

### Watchdog, LPTIM, comparator

- **IWDG: PR=3 (/32), RLR=0x3E8 (1000) → ~1 s** at LSI 32.768 kHz. Freezable via
  DBGMCU, so it does not obstruct debugging.
- **LPTIM:** clock enabled, `CFGR=1`, `ARR=0x33` (51), but **`CR.ENABLE = 0`** —
  configured and *not running*. Presumably armed for a sleep path.
- **COMP1 `CSR = 0x01C00000` — the comparator is NOT enabled**, and the static
  pass confirms it is not even clocked (APBENR2 bit21 clear) with **zero COMP
  references in the whole image**; the value was an undriven read. Decoding against
  the header: `EN` (bit 0) = **0**, `VCDIV` (bits 25:22) = **7**, `VCDIV_EN`
  (bit 26) = 0, `VCSEL` = 0, `COMP_OUT` = 0. So a reference-divider field is set
  to 7 but the comparator is switched off and its output bit is meaningless.
  ⚠ I initially misread this as "COMP1 active" — it is not.
- `RCC_CSR = 0x08000003`, `PWR_CR1 = 0x00060000`, `SYSCFG_CFGR1 = 0x2` — decode
  pending in the static pass.

## Vape-specific findings (2026-09-18)

### Usage counter page — flash `0x08005F80` (last 128 B of flash)

The top sector is erased except its **final 128-byte page**, which holds live
per-device state framed by a magic word:

| Offset | Value | Reading |
|---|---|---|
| `+0x00` | `0xADA65822` | magic / format marker |
| `+0x08` | **3 256 824** | cumulative heating **ms** (54.3 min) |
| `+0x0C` | **935** | puff count |
| `+0x18` | 56198 | ? |
| `+0x1C` | 49024 | ? |
| `+0x20` | `0x00190011` | packed pair 0x11 / 0x19 (17 / 25) |
| `+0x24` | `0x01000032` | packed, contains 0x32 = 50 |
| `+0x28` | 112, `+0x2C` | 1 |

**3 256 824 ms / 935 puffs = 3.48 s mean puff** — a realistic figure, which
cross-validates the two fields against each other and identifies this as the
wear/usage log. Same idea as the BD0073's `0x0800F000` page, different framing
(that one used `55AA55AA` + counter + `12345678`).

### Battery curves — a **4.2 V cell** here, unlike the BD0073

Two adjacent ascending 11-entry `u16` mV tables (10 % steps):

| % | 0 | 20 | 40 | 60 | 80 | 100 |
|---|---|---|---|---|---|---|
| **A** `0x08003A08` | 3620 | 3733 | 3775 | 3854 | 3986 | **4120** |
| **B** `0x08003A1E` | 3750 | 3911 | 3966 | 4064 | 4170 | **4220** |

B sits **130–210 mV above** A at every point. The obvious reading is
**A = loaded (sagging under coil current), B = resting/idle** — the firmware
picks a curve by whether the heater is firing, which is how you avoid a gauge
that collapses mid-puff.

**Top entry 4220 mV ⇒ an ordinary 4.2 V-terminated cell**, NOT the 4.35 V
high-voltage type found on the BD0073 (whose table ran to 4284 mV). Different
pack chemistry between the two products. Other mV constants present: **4350**
(`0x08002F65`), **4200** (`0x08002C57`, `0x08003A30`), **3300** (`0x08003B30/32`)
— likely over-voltage, full-charge and cutoff thresholds respectively.

### Live battery reading

ADC ch9 (VREFINT) `DR` ≈ 1274–1281 steady. `4914000/raw` (the constant is built at runtime
from the UID Vrefint calibration, `STATIC_ANALYSIS_NOTES.md` §6.3): **1278 → 3845 mV** supply,
a textbook Li-ion voltage and ≈60 % on curve B, so the MCU runs straight off the cell. Not yet
checked against a meter.

### The LED is an idle animation, and no heater PWM is running

TIM1 CH3 sweeps **0→100→0 with a 3.07 s trough-to-trough period** (20 samples,
measured off the 1253/s tick counter). CCR1/CCR2/CCR4 stayed **0** throughout and
`CCER` never changed from `0x0100` — only one channel is ever enabled.

So **this is the LED array breathing in standby, not coil drive**. The coils are
GPIO-switched: PB0 / PA1 are the gates (see "Hardware-confirmed pin map" below).

## Bench experiments with the LED array attached (2026-09-18)

Core halted for all of these (firmware cannot fight the writes); every pin
restored to its baseline afterwards and the firmware resumed cleanly.

### PB5 / TIM1_CH3 = **global array brightness** [CONFIRMED by observation]

Stepping `CCR3` 0→100→0 produced a **smooth brightness ramp across the whole LED
array** (user-observed). So the array has its own driver IC fed by the PA6/PA7
bit-bang, and **PB5 is a global dimming input to that driver** (an OE/dimming
pin), not a single LED. This also explains why the firmware's only PWM channel
is a slow 100 Hz — it dims a driver, it does not drive an LED directly.

### PA1 / PB0 / PC1 — **no visible effect**, array lit at 100 %

Driven individually (3 s each), both together (4 s), and PC1 held high (5 s),
all with the array at full brightness. **Nothing visible changed** in any case.

⇒ **The "indicator LED" label for PA1/PB0 is not supported by observation.** They
drive something that is either not an LED, or not populated on this unit.

### The level-comparison logic does NOT explain their live state

`fcn.08002ec0` (the only function that sets them from data) reads:

```
PB0 = HIGH iff lvl[1] > lvl[2]      PA1 = HIGH iff lvl[1] > lvl[3]
```

Live values at `0x20000050` are `[0, 0, 50, 0, ...]` → `0 > 50` and `0 > 0` are
**both false**, so this function would drive **both pins LOW**. Both actually
read **HIGH**. ⇒ whatever last set PA1/PB0 was **not** `fcn.08002ec0`; the only
other writers are the two ADC sense routines (which raise them before a
measurement) and the pre-sleep park. **The gauge-indicator story does not hold
up against the live state.**

### Where that leaves the coil hypothesis

Resolved by the "Hardware-confirmed pin map" section below: PB0 / PA1 are the coil gates.
The evidence as it stood before the bench test:

**Supporting** (user + evidence):
- **Two P-FETs are present on the board** (user-observed) — a coil driver stage.
- No visible effect from PA1/PB0 even with the array lit.
- `fcn.08001958`/`fcn.080019d0` raise **PA1 and PB0** immediately before each
  sense conversion — exactly what a coil-presence check does (energise the leg,
  measure, release).
- The sense math `raw × 7400 / (4095 − raw)` solves a **resistance**, and returns
  a `0xFFFF` sentinel when raw ≥ 4094 = **open circuit**. That is a coil-intact
  test, on a board whose coils the user has removed.
- PA5 pulled **LOW** to enable the sense leg = P-FET gate drive, released after.

**Against (since answered):**
- No drive site is gated by the puff flag `0x2000000a`. A 2026-12-16 re-read of the
  listing found the path that does fire them: an input event in `fcn.08000fec` with
  PB2 LOW sets mode 9, which checks both coils and starts a 50-step software on-time
  modulator run from SysTick (`fcn.08002e20`, [tools/full_disasm.txt:6735](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L6735)); see
  `STATIC_ANALYSIS_NOTES.md` §4.5.

**Unresolved: PC1.** The "latch" label is **wrong** — the LED START/STOP framing
(`fcn.080008fc`/`fcn.08000940`) touches **only PA6/PA7**; PC1 appears in the
framing function's *call list* in the census but not in its disassembly. PC1 is
an output idling LOW with no observable effect. Function unknown.

**Next test that would settle it:** a meter on the two P-FET outputs (coil pads)
while PA1 and PB0 are each held low — I can hold either indefinitely with the
core halted. Continuity from PA1/PB0 to the P-FET gates would confirm it outright.

## Hardware-confirmed pin map (2026-09-18) — corrects the static pass

Every row below was proven by driving the pin and observing the board, or by
watching it change under a known stimulus. **The static analysis was wrong on
four pins**; its inferences from code alone did not survive contact.

| Pin | Confirmed role | How | Static pass said |
|---|---|---|---|
| **PA1** | **coil 2 gate**, active-low P-FET (low → output 2 high) | user drove it | "indicator LED #2" ✘ |
| **PB0** | **coil 1 gate**, active-low P-FET (low → output 1 high) | user drove it | "indicator LED #1" ✘ |
| **PA5** | **sense excitation** — weakly drives *both* outputs through a **≈6.8 Ω** leg | user measured | "sense divider leg" ✔ |
| **PB5** | **global LED-array brightness** (TIM1_CH3, AF2) | duty ramp → array dimmed | "PWM dim" ✔ |
| **PA6/PA7** | LED array CLK / DIN (bit-bang) | static, consistent | ✔ |
| **PB1** | **button** — advances the power level | pressed, level byte cycled | "button 2" ✔ |
| **PB3** | **PUFF SENSOR** — idles **LOW**, asserts **HIGH** | went 0→1→0 twice on activation | "button 1 / ext hold" ✘ |
| **PB2** | **OPEN** — IN/no-pull, EXTI line-2 rising wake, polled into the puff flag; reads HIGH always, never observed to change. Probably `det` or `ok` from the charge board | see the PB2 section | "draw sensor" ✘/? |
| **PC1** | **unknown** — output, idles low, no observable effect | toggled with array lit: nothing | "LED latch" ✘ |
| PA0, PB4, PB7 | parked ANALOG, no evidence of use | not in init table | ✔ |
| PA2, PB6, PC0 | SWD/reset group, never configured by firmware | reset defaults | ✔ |

### The coil sense circuit, fully resolved

`fcn.08001958` / `fcn.080019d0`: raise PA1 **and** PB0 (both gates **off**), pull
**PA5 LOW** (excitation on through the ≈6.8 Ω reference), wait 50 ms, convert,
release PA5. Then:

```
R_coil = 7400 mΩ × raw / (4095 − raw)        raw ≥ 4094 → 0xFFFF = OPEN CIRCUIT
```

The firmware constant **7400** (mΩ) against the user's measured **6.8 Ω** agrees
to ~9 % — resistor tolerance plus P-FET R_DS(on). A 0.8–1.8 Ω coil lands at raw
400–800, comfortably mid-scale: the reference is sized for exactly that range.

### Power levels — byte `0x2000004B` (= base `0x2000003A` + 0x11)

23 accesses, 3 of them writes. The button handler at **`0x080011D8`**:
`if (lvl < 2) lvl++; else lvl = 0;` — a **3-state cycle**, watched live
(2→0→1→2→0→1 across presses). Then `fcn.080033f0(7)` runs the level animation.

`fcn.08002f10` indexes a table at **`0x08003B2C`**, `row = level×4 + arg×2`:

| Level | Row (mV) | Reading |
|---|---|---|
| 0 | **3560**, 0 | ONE coil at 3.56 V |
| 1 | **3300**, 3300 | BOTH coils at 3.30 V |
| 2 | **3400**, 3400 | BOTH coils at 3.40 V |

These are **per-coil target voltages in mV** (the BD0073's Vtarget scheme). The
zero in level 0's second slot is the tell: level 0 = single coil, levels 1–2 =
dual. With ≈1 Ω coils that is ≈12.7 W / 21.8 W / 23.1 W — the right region for
the user's **12 / 16 / 20 W** markings (exact match needs the real coil R).

**This is how power is set without PWM:** no timer channel reaches PA1/PB0
(confirmed — TIM1 CH1/2/4 are *frozen*, TIM14 unclocked, no complementary
outputs). Knowing R (sense) and V_batt (ADC), the firmware computes an on-time
to deliver the target RMS voltage and switches the gates **in software**: a
50-step, 20 ms frame counted in the SysTick handler, gate on while the step count is
at or below the on-time (`fcn.08002e20` → `fcn.08002ec0`, [tools/full_disasm.txt:6751](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L6751), [tools/full_disasm.txt:6843](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L6843)).
How the on-times are computed from the targets was not traced.

### Why no puff could be captured

With the coils removed the sense reads **open**, and the board parks in
**state `0x20000068` = 13** (idle, display off, core awake — *not* STOP). Button
presses still advance the level byte, but **neither gate ever asserts** and the
array stays dark. Forcing `[68] = 7` did not restart the display, so the
display-off decision is made elsewhere. **Refitting a coil (or a 0.8–1.8 Ω dummy
load) is the prerequisite for capturing a real puff.**

⚠ **Polling distorts timing.** Each sample halts the core, so the firmware runs
at a small fraction of real speed during a capture — fine for flag/state
questions, useless for puff timing. Use a breakpoint for anything time-sensitive.

## PB2 — the open question (2026-09-18)

**Status: unresolved.** PB2 is properly configured and genuinely used by the
firmware, but what it physically *is* does not match what the firmware does
with it.

**What is certain:**

- First entry in `MX_GPIO_Init` (`0x08003A34`): **INPUT, no pull**.
- Armed as an **EXTI line-2 wake source, rising edge** (with PB1 line 1 falling
  and PB3 line 3 rising). Wake **events** (EMR), not interrupts (IMR = 0).
- `fcn.080009e0`, called every tick, reads `GPIOB->IDR & 4`, debounces it
  (`fcn.08002cb6`, 4-byte state at `0x20000011`), and on a stable 1 sets the
  **puff flag `0x2000000a`**, latching a once-per-puff branch via `0x20000015`
  that samples VDD and recomputes the battery/liquid figures.
- **It has read HIGH in every single capture**, across the whole session, with
  the pod removed. With no internal pull configured, something *external* holds
  it there.
- It **never changed** under any stimulus — not during mic activation, not
  during button presses, not across sleep/wake.

**Hardware context (user):** the charge board carries the **mic** (puff sensor)
and routes three signals to the main board: **mic**, **det**, **ok**. PB3 is the
mic — user-confirmed, it pulsed 0→1→0 twice on activation. **PB2 is most likely
`det` or `ok`**, i.e. a pod/charge-board status line, not a draw signal.

**Why that matters — the interlock that jammed the board.** Because PB2 sat
permanently high, `fcn.080009e0` had the puff flag `0x2000000a` **stuck at 1**
with the debounce fully settled (`[1,1,1,1]`) and the once-per-puff latch set:
*the firmware believed a puff had been in progress for the entire session.*
The board sat in state `0x20000068 = 13` (idle, display off) and would not
animate. **Clearing the flag + latch + debounce over SWD released it** — state
went to **7** and brightness to **100**, and the display lit (user-observed,
briefly) before idling back to 13. The firmware did **not** re-assert the flag
afterwards despite PB2 still reading high, so the debounce needs a *transition*,
not a level.

**PB2 also gates firing:** `fcn.08000fec` starts the coils only if PB2 reads
**LOW** ([tools/full_disasm.txt:2401](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L2401)). PB2 read HIGH all session, which by itself explains why
neither gate ever asserted.

⚠ **Open:** if PB2 is really `det`/`ok`, then `fcn.080009e0` is not a puff detector
at all — it reads a status line into what the static notes call the puff flag (the
static notes now say "physical meaning open"). The code path is certain; the physical meaning is not. **The static pass
has now been wrong about five pins** (PA1, PB0, PC1, PB3, and possibly PB2), so
its code-only pin attributions should not be trusted without a bench check.

**Tests that would settle it:**
1. Detach the charge board (or just the suspect wire) and re-read PB2. Falls to
   0 ⇒ it is driven by the charge board. Stays 1 ⇒ pulled on the main board.
2. Buzz the `det` and `ok` pads to PB2 directly — one call, done.
3. Insert/remove a pod while watching PB2: a `det` line should follow it.

## Open items

1. ~~Clock contradiction~~ **RESOLVED: 24 MHz** (see Clock section). Residual
   oddity: `RCC_CR` HSION/HSIRDY read 0 through the AP on a running core.
2. ~~Confirm TIM1_CH3 = PB5~~ **CONFIRMED** by the static pass (AF2).
3. **ADC ch9 = VREFINT, giving VDD = cell voltage.** 1278 → 3845 mV via
   `Vrefcal × 4095 / raw` with `Vrefcal` from the UID calibration
   (`STATIC_ANALYSIS_NOTES.md` §6.3). Still to confirm against a meter on the cell.
4. ~~Which pin drives the coil~~ **RESOLVED:** PB0 = coil 1 gate, PA1 = coil 2
   gate (user-driven, hardware-confirmed pin map). **Still open:** what starts
   firing; no path gated on the puff flag was found, the code path found needs an
   input event plus PB2 LOW (`STATIC_ANALYSIS_NOTES.md` §4.5).
5. ~~Inputs PB1/PB2/PB3~~ **PB1 = button** (active-low, cycles the power level),
   **PB3 = mic/puff sensor** (active-high). **PB2 is the open question** — see
   its own section above.
6. `FLASH_OPTR`/`FLASHSIZE` unreadable → **RDP state unknown**; do not assume the
   part is unprotected before attempting any write.
7. Five analog-mode pins (PA0/PA3/PA4/PB4/PB7) but only **one** ADC channel
   enabled — the rest are parked in analog mode (lowest power for unused pins),
   which is a standard idiom, but worth confirming none is scanned elsewhere.
8. Unidentified config-page fields `+0x18`/`+0x1C` (56198 / 49024) and the
   packed words at `+0x20`/`+0x24`.

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | STATIC_ANALYSIS_NOTES.md | "no heater drive at all", exhaustive negative (header, §0, §4, §4.5) | PA1 / PB0 coil gates switched in software by a 50-step modulator from SysTick after a coil open/short check; no puff-flag-gated firing path found (open) | README bench pin map; [tools/full_disasm.txt:6735](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L6735), [tools/full_disasm.txt:6843](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L6843), [tools/full_disasm.txt:7132](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L7132) |
| 2026-12-16 | STATIC_ANALYSIS_NOTES.md | firmware "fully polled", SysTick vector `0x00000000` | SysTick vector `0x08002F29` runs `fcn.080030ec` every 400 µs | vector table §2; [tools/full_disasm.txt:7132](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L7132) |
| 2026-12-16 | STATIC_ANALYSIS_NOTES.md | PB2 = puff / draw sensor | PB2 polled into flag `0x2000000a`, firing requires PB2 LOW; physical meaning open; mic is PB3 | README bench test; [tools/full_disasm.txt:2401](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L2401) |
| 2026-12-16 | STATIC_ANALYSIS_NOTES.md | PA1 / PB0 = indicator LEDs; PB3 = button 1; PB1 = button 2; PC1 = LED-driver latch | coil 2 / coil 1 gates; mic; button; unknown | README hardware-confirmed pin map |
| 2026-12-16 | STATIC_ANALYSIS_NOTES.md | ch1/ch2 sense = resistor-coded pod ID, 7.4 kΩ reference, PA5 LOW = excitation off | coil-resistance check, 7400 mΩ reference, PA5 LOW = excitation on; short ≤700 mΩ / open ≥3000 mΩ | README bench (≈6.8 Ω leg); [tools/full_disasm.txt:3670](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L3670), [tools/full_disasm.txt:2948](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L2948) |
| 2026-12-16 | STATIC_ANALYSIS_NOTES.md | measure arm = mode 7 | mode 9 (switch table index 9 → `0x08001420`; `fcn.08000fec` writes 9) | [tools/full_disasm.txt:2422](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L2422) |
| 2026-12-16 | STATIC_ANALYSIS_NOTES.md | table `0x08003B2C` = battery thresholds for indicator bars | per-level per-coil target voltages | README "Power levels" |
| 2026-12-16 | README.md | ch9 = battery sense, constant unlocated (with "superseded" markers) | ch9 = VREFINT, VDD = Vrefcal×4095/raw from UID calibration | STATIC_ANALYSIS_NOTES.md §6.3 |
| 2026-12-16 | README.md | "superseded" markers on the coil hypothesis and open items 3 / 4 | resolved in place; firing trigger kept open | README bench pin map; [tools/full_disasm.txt:2401](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L2401) |
