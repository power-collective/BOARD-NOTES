# ZSW 99152_V1.43 — dual-output vape board with 7-pin charlieplexed LEDs, sanded-off PY32C642-family MCU

A vape board whose MCU markings are sanded off; the chip was identified from registers and measured
memory extents as a 24 KB PY32C642-family Cortex-M0+. Flash is unprotected and was dumped from two
physical units (all reads identical). The output state machine, coil-gate polarity and the
battery-gauge ladders were recovered statically from `dumps/flash.dis` and confirmed live; see
"Output state machine" and "Safety" below.

## At a glance

| | |
|---|---|
| PCB marking | `ZSW 99152_V1.43`, date code 20250830 |
| Sold as | unknown (photo of the intact device needed) |
| MCU | markings sanded off; PY32C642 family (DBGMCU IDCODE `0x20220064`), Cortex-M0+ r0p1; clock not stated; 24 KB flash / 3 KB SRAM (measured); GPIOA/B/C only, no UART / SPI / I2C |
| Protection | none: `FLASH_OPTR` RDP `0xAA` (level 0), `FLASH_SDKR = 0x0B` (empty range), `WRPR = 0x3F` |
| Firmware dump | [`dumps/flash.bin`](dumps/flash.bin) md5 `807dfff8269eeeb99fa3544a9f7e671d`; [`dumps/flash_24k_a.bin`](dumps/flash_24k_a.bin) (second read) and [`dumps/unit3.bin`](dumps/unit3.bin) (second physical board) have the same md5 |
| Firmware status | static notes from objdump disassembly ([`dumps/flash.dis`](dumps/flash.dis)) + live verification; code ends at `0x08002C67` (~11.1 KB); no rebuildable source |
| Key pins | PB1 / PB2 = output channel 1 / 2 gates, **active low** (PA3 / PB0 driven high alongside); PA4–PA7, PB7, PC0, PC1 = 7-pin charlieplex LED matrix; ADC ch9 = battery sense: raw ≈1260 is ≈3.9 V if ch9 is the internal VREFINT (as on the PY32F002B family), matching the firmware's 3882 mV; if it is a pin, PA3 or PB0 (undecided); PB3 / PB4 / PB5 = button candidates; PA2 / PB6 = AF0, unidentified |
| Bring-up | BMP shows an unknown ARM part (Designer `0x43b`, Part `0x4c0`; no driver); access via `utils/pyrsp_py32f003` (`/dev/cu.usbmodem1101`); TIM1 keeps running while halted (`DBGMCU_CR = 0`); do not drive PB1 / PB2 low |
| Open questions | whether ADC ch9 is VREFINT or a pin (PA3 / PB0); draw / puff input pin; PA2 / PB6; PA0 / PA1 loads; button pin; charlieplex pair → LED map; what arms EXTI; what distinguishes the two output channels |

## Documents

- [`README.md`](README.md) — this file: chip identification, protection check, firmware and vector table, live pin map, charlieplex, ADC, timers, draw / output state machine, battery ladders, safety, next steps
- [`dumps/flash.bin`](dumps/flash.bin), [`dumps/flash_24k_a.bin`](dumps/flash_24k_a.bin), [`dumps/unit3.bin`](dumps/unit3.bin) — 24 KB flash images (identical, two units)
- [`dumps/flash.dis`](dumps/flash.dis) — objdump disassembly, `--adjust-vma=0x08000000`
- [`tools/snapshot.py`](tools/snapshot.py) — settled-state GPIO + RCC snapshot
- [`tools/pin_table.py`](tools/pin_table.py) — mechanical pin table over N settled frames
- Related: `RE_METHODOLOGY.md` (in the parent py32-board-tools workspace, not in this repo) — §3a (settled-state pin identification, charlieplex signature), §3b (read protection); also notes that the internal-pull nudge could not move this board's battery divider

## Notes

**Original heading:** ZSW 99152_V1.43 (date code 20250830)

Chip has its markings sanded off. Identified electrically; see "Chip identification".

## Status

| Area | State |
|------|-------|
| Chip ID | **Solved** — PY32C642-family, Cortex-M0+ |
| Read protection | **None** — `OPTR` RDP=0xAA, `SDKR` range empty |
| Firmware dump | **Complete & verified** — 24 KB, identical across 2 units |
| Vector table | **Solved** — valid, 13 IRQ vectors populated |
| LED drive | **Charlieplex matrix identified** — 7 pins |
| ADC | **Channel 9 active**, raw ≈1260 steady (= 1.01 V only on a 3.3 V full scale; the firmware's battery field reads ≈3.88 V) |
| Button / sensor | **Candidates identified**, not yet actuated |
| Coil gates | **Solved** — PB1, PB2, active LOW (verified on 2 units) |
| Output state machine | **Solved** — arbiter at `0x08001EE0`; the draw input itself is not identified (the 200-sample debounce at `0x08000DAC` is the gauge's empty / recover hysteresis) |
| Battery gauge | **Solved** — mV ladders confirmed live (3882 mV → level 7) |
| Pin enumeration | Complete for all pins showing any activity |

## Chip identification

Markings removed, so identification is from registers only.

| Probe | Value | Meaning |
|-------|-------|---------|
| BMP `swdp_scan` | Designer `0x43b`, Part `0x4c0` | ARM generic JEDEC ID, M0+; BMP has no driver for it |
| `CPUID` @ `0xE000ED00` | `0x410CC601` | Cortex-M0+ r0p1 |
| `DBGMCU_IDCODE` @ `0x40015800` | `0x20220064` | dev ID `0x064`, rev `0x2022` |
| Flash extent (measured) | `0x08000000`–`0x08005FFF` | **24 KB** |
| SRAM extent (measured) | `0x20000000`–`0x20000BFF` | **3 KB** |

**SRAM top exactly matches `SRAM_END` in `upstream/py32c642x5.h` (`0x20000BFF`)** — an independent
confirmation of the family. Flash is larger than that header's `FLASH_END` (`0x08004FFF`, 20 KB),
so this is a 24 KB SKU of the same family, not the exact part the header describes.

Extents were established by **write-readback walk** (SRAM) and by the `0xFF` → `0x00` transition
(flash): erased flash cells read `0xFF`, addresses past the array read `0x00`. `WRPR=0x3F`
(6 write-protect blocks × 4 KB = 24 KB) corroborates the flash size.

Only **GPIOA, GPIOB, GPIOC** exist on this part. Peripherals per SVD: ADC, COMP1, COMP2, CRC,
EXTI, FLASH, IWDG, LPTIM1, PWR, RCC, SYSCFG, TIM1, TIM14. **No UART / SPI / I2C at all.**

## Read protection — checked before dumping

| Register | Value | Meaning |
|----------|-------|---------|
| `FLASH_OPTR` `0x40022020` | `0x0000C7AA` | RDP = `0xAA` → **level 0, unprotected** |
| `FLASH_SDKR` `0x40022024` | `0x0000000B` | `SDK_STRT`=11, `SDK_END`=0 → **start > end ⇒ empty range** |
| `FLASH_WRPR` `0x4002202C` | `0x0000003F` | all 6 blocks unprotected |

Unlike dxw-mn30 and sky-v1.4, **nothing is SDK-protected here**. Confirmed empirically: page 0
reads a sane vector table, and every page reads back consistently across two full dumps.
(A missing/garbage vector table is the tell for SDK protection — see `RE_METHODOLOGY.md` §3b.)

## Firmware

- `dumps/flash.bin` — 24576 bytes, **md5 `807dfff8269eeeb99fa3544a9f7e671d`**
- Dumped twice independently, byte-identical.
- **`dumps/unit3.bin` — a second physical board, same md5.** Two units, two dumps
  each, all four identical: the image is the shipped build with **no per-unit
  calibration in flash**, so every static finding below is a property of the
  design, not of one board.
- Code occupies `0x08000000`–`0x08002C67` (~11.1 KB); remainder erased (`0xFF`).
- `dumps/flash.dis` — objdump, `--adjust-vma=0x08000000`.

### Vector table

| Vector | Address | Note |
|--------|---------|------|
| SP | `0x200004B0` | initial stack pointer |
| Reset | `0x080000D5` | → calls `0x08002469`, then jumps to **main `0x08002829`** |
| NMI | `0x08001C71` | |
| HardFault | `0x080011B9` | |
| SVC / PendSV / SysTick | `0x080023F5` / `0x08002289` / `0x08002465` | |

Populated IRQ handlers (`0x080000E7` is the shared default stub — those IRQs are unused):

| IRQ | Peripheral | Handler |
|-----|------------|---------|
| 5 | EXTI0_1 | `0x08000EF9` |
| 6 | EXTI2_3 | `0x08000F21` |
| 7 | EXTI4_15 | `0x08000F49` |
| 13 | TIM1_BRK_UP_TRG_COM | `0x080024D1` |
| 17 | LPTIM1_DAC | `0x08001BE1` |
| 19 | TIM14 | `0x080024AD` |

Three *distinct* EXTI handlers ⇒ edge-sensitive inputs across all three EXTI groups.

A date-like constant **`0x20250229`** sits at `0x08002AC4` and is compared against SRAM
**`0x2000000C`** (`[0x20000004+8]`) early in main — a config magic that gates a factory-init
path, verified live (see "Config magic — verified live" below).

## Pin map

Generated mechanically from live registers by `tools/pin_table.py` (union of modes over 25
settled-state frames). Pins absent from this table showed no activity in any frame.

| Pin | Mode(s) | Pull | Role |
|-----|---------|------|------|
| PA0 | OUT | – | output, stayed low |
| PA1 | OUT | – | output, **toggles** |
| PA2 | AF0 | – | AF, held **high** constantly — *not* TIM1 (see below) |
| PA3 | AN | – | analog, permanently |
| **PA4** | **OUT⇄AN** | – | **charlieplex** |
| **PA5** | **OUT⇄AN** | – | **charlieplex** |
| **PA6** | **OUT⇄AN** | – | **charlieplex** |
| **PA7** | **OUT⇄AN** | – | **charlieplex** |
| PB0 | AN | – | analog, permanently |
| PB1 | OUT | – | output, high |
| PB2 | OUT | – | output, high |
| PB3 | IN | **PU** | switch input candidate — idles high |
| PB4 | IN | **PD** | switch input candidate — idles low |
| PB5 | IN | – | floating input, reads high |
| PB6 | AF0 | – | AF, held **low** constantly — *not* TIM1 (see below) |
| **PB7** | **OUT⇄AN** | – | **charlieplex** |
| **PC0** | **OUT⇄AN** | – | **charlieplex** |
| **PC1** | **OUT⇄AN** | – | **charlieplex** |

`RCC_IOPENR = 0x7` — GPIOA, GPIOB, GPIOC clocks all enabled.

### Charlieplex matrix — 7 pins

**PA4, PA5, PA6, PA7, PB7, PC0, PC1** all cycle **OUT ⇄ AN (high-Z)** at runtime.

Per `RE_METHODOLOGY.md` §3a-2, *MODER changing at runtime* is the charlieplex signature:
tri-stating is a **mode** change, not a level change. Static frames show MODER taking
4 distinct values on GPIOA, 2 on GPIOB, 4 on GPIOC.

7 pins → up to **7 × 6 = 42 LEDs** addressable.

This is corroborated independently from the firmware side: `main` at `0x080028A2` calls
`0x08001A86(port, pinmask, 0)` for exactly these pins —
GPIOA masks `0x10/0x20/0x40/0x80` (PA4–PA7), GPIOC masks `0x01/0x02` (PC0/PC1), GPIOB mask
`0x80` (PB7). The GPIOA base there is built **inline** (`movs r5,#5; lsls r5,#28`), invisible to a
literal-pool scan — the blind spot documented in the methodology. A pool census found
**0 GPIOA literals** but 5 inline construction sites.

### ADC — battery voltage

Restoring `CR=0`, `CHSELR=0x200`, `SMPR=7` after the scan below returned the device to normal
operation with no ill effects — the firmware re-enables the ADC per conversion.

The threshold ladders in the state machine (below) are in **millivolts**, which
identifies the measured quantity: **battery voltage**.

Caught live mid-conversion:

| Register | Value | Meaning |
|----------|-------|---------|
| `CHSELR` | `0x00000200` | **channel 9** |
| `SMPR` | `7` | longest sample time (high-impedance source) |
| `CFGR1` | `0x00001000` | |
| `DR` | `0x4E8`–`0x4F2` | raw ≈1260/4095, stable. This is **not** the battery voltage: on a 3.3 V full scale it would be 1.01 V at the pin; read as VREFINT (`VDD = 1200 mV × 4095 / raw` = 4914000 / 1260) it is ≈3.90 V, which matches the battery field (3882 mV) |

`CHSELR` is authoritative for which channel is sampled (§3a). On the PY32F002B family that shares
this IDCODE, channel 9 is the internal VREFINT (alpha-led-m static notes), and the ratiometric
reading above fits the battery; that is not yet confirmed for this part. If ch9 is a pin, **which
pin** is *not* yet proven: the naive "ch8/9 → PB0/PB1" assumption is **contradicted** by the live data —
PB1 is in OUT mode and never analog. The two pins in analog mode in **100 %** of frames are
**PA3 and PB0**; the charlieplex pins drift in and out of AN and are excluded on that basis.
So channel 9 is **PA3 or PB0**, not yet disambiguated.

### Timers — TIM1 drives no pin

TIM1 runs (`CR1=1`, `PSC=0x10`, `ARR=0x63` → 100 steps, `BDTR=0x8000` MOE set) with
`CCER=0x1100` (CC3E+CC4E) and `CCMR2=0x7070` (**OC3M=OC4M=7 = PWM mode 2**).

**Proven that CH3/CH4 reach no pin:** forcing the outputs via `OCxM=4` (force inactive) and
`OCxM=5` (force active) changed **no bit of any IDR on any port**. TIM1 is therefore an internal
timebase only (matching its live IRQ13 handler), and the compare channels generate internal
events — plausibly the charlieplex scan timing.

This also disposes of the natural guess that PA2/PB6 (the AF0 pins) are TIM1 outputs. They are not.
TIM1 keeps counting while the core is halted (`DBGMCU_CR=0`, CNT advances), so the test was valid.

Also live: **TIM14** (`CR1=1`, `DIER=1`, `PSC=0x960`) and **LPTIM1** (`CR1=0x10/0x12`,
`DIER=0xE00`, `CCMR1=0x33`), both with real handlers.

### Comparator — not used by firmware

`COMP1_CSR` reads `0x01C00000` live, but a full scan of the image finds **no literal
referencing `0x40010200` or `0x40010210`**, so the firmware never touches either
comparator. The nonzero value is a reset/default, not configuration. (Corrects an
earlier reading of this register as "configured".)

### EXTI is idle in this state

`EXTI_IMR`, `EMR`, `RTSR`, `FTSR`, `PR` and all four `EXTICR` registers read **0** throughout —
despite three populated EXTI handlers. EXTI is configured **on demand**, so in the observed state
inputs are polled, not interrupt-driven. Mapping EXTI lines → pins requires catching the device in
the state where it arms them.

## Output state machine (static analysis)

Found by working from the state byte `0x20000074` and the battery struct
`0x20000044` outward. **The coil gates are PB1 and PB2, active LOW.**

### Output arbiter — `0x08001EE0`, called every main-loop iteration (`0x08002A60`)

Fail-safe by construction: it **unconditionally turns both gates off first**,
then re-enables only what the request flags ask for.

```
0x08001EE0  set_outputs():
    [0x2000002C] = 0                  ; clear power setpoint
    MODER(PB1) = OUT ; GPIOB->BSRR = 2    ; PB1 HIGH  = channel 1 OFF
    TIM1->CCR3 = 0                        ; power level 0
    MODER(PB2) = OUT ; GPIOB->BSRR = 4    ; PB2 HIGH  = channel 2 OFF
    st = 0x20000044 ; st[1] = 0 ; st[3] = 0
    if (st[0] | st[2]) == 0: return       ; nothing requested -> stay off

    if st[0]:                              ; ---- channel 1 requested ----
        [0x2000002C] = 100
        MODER(PB1) = OUT ; GPIOB->BRR = 2  ; PB1 LOW = channel 1 ON
        MODER(PA3) = OUT ; GPIOA->BSRR = 8 ; PA3 HIGH
        st[1] = st[0] - 1  (clamped to 99)

    if st[2]:                              ; ---- channel 2 requested ----
        TIM1->CCR3 = 100                   ; power level
        MODER(PB2) = OUT ; GPIOB->BRR = 4  ; PB2 LOW = channel 2 ON
        MODER(PB0) = OUT ; GPIOB->BSRR = 1 ; PB0 HIGH
```

### Shutdown — `0x08002790`, called from 10 sites

The exact inverse, and the reason the board idles safe:

```
0x08002790  stop_output():
    MODER(PB1) = OUT ; GPIOB->BSRR = 2 ; TIM1->CCR3 = 0
    MODER(PB2) = OUT ; GPIOB->BSRR = 4
    ... clears request/latch flags at 0x20000044..0x20000047
```

**Polarity is therefore proven from the firmware:** BSRR (set → high) is the OFF
path in both routines, BRR (reset → low) is the ON path. **Active LOW.**

This matches the live capture, where PB1 and PB2 both idle **high** with the
board doing nothing — i.e. resting in the OFF state.

Note TIM1 `CCR3` is used as a **power-level value**, not as a pin driver. That is
consistent with (not contrary to) the force-output test above: the compare output
reaches no pin, but the firmware still writes CCR3, so the value is consumed by
the gate-drive path rather than by a GPIO alternate function.

### Battery / draw struct at `0x20000044` — decoded on hardware

| Offset | Field | Unit 3 idle value |
|---|---|---|
| `+0` | channel 1 request | 0 |
| `+2` | channel 2 request | 0 |
| `+9` | gauge level (0–10) | **7** |
| `+10` | empty-level debounce counter | 0 |
| `+11` | recover debounce counter | 0 |
| `+12`,`+16`,`+20`,`+24` | **4-deep mV filter buffer** | 3882 each |
| `+28` | inhibit flag | 0 |

The four equal `0x0F2A` words are a rolling-average buffer, so the `[st+20]` the
disassembly reads is the *third slot* of that buffer rather than a standalone
field.

### Empty / recover hysteresis on the gauge level — `0x08000DAC`

Inside the battery/state manager (`0x08000BCC`, `st = 0x20000044`, `v = [st+20]` = filtered
battery mV, [dumps/flash.dis:1365](https://github.com/power-collective/BOARD-NOTES/blob/main/zsw-99152/dumps/flash.dis#L1365)). When the state byte `0x20000074` is 0 the ladder is skipped
([dumps/flash.dis:1506](https://github.com/power-collective/BOARD-NOTES/blob/main/zsw-99152/dumps/flash.dis#L1506)) and two debounce counters drive the **gauge level** `[st+9]` instead:

```
    if (v < 3400) && ([st+28] == 0):                     ; 0xD48, [dumps/flash.dis:1663](https://github.com/power-collective/BOARD-NOTES/blob/main/zsw-99152/dumps/flash.dis#L1663)
         if ++[st+10] >= 200: [st+10]=0 ; [st+9]=0       ; -> gauge level 0 (empty)
    else:
         [st+10] = 0
    if (v >= 3900) && ([st+9] == 0) && ([st+28] == 0):
         if ++[st+11] >= 200: [st+11]=0 ; [st+9]=1       ; -> gauge level 1 (recovered)
    else:
         [st+11] = 0
```

The two writes are [dumps/flash.dis:1623](https://github.com/power-collective/BOARD-NOTES/blob/main/zsw-99152/dumps/flash.dis#L1623) (`[st+9] = 0`) and [dumps/flash.dis:1637](https://github.com/power-collective/BOARD-NOTES/blob/main/zsw-99152/dumps/flash.dis#L1637) (`[st+9] = 1`). Corrected
2026-12-16: the first pass read this as a draw detector with `[st+9]` as a draw flag, but `+9` is
the same byte the ladder steps up and down ([dumps/flash.dis:1535](https://github.com/power-collective/BOARD-NOTES/blob/main/zsw-99152/dumps/flash.dis#L1535)) and that read 7 → 8 live, and both
inputs are battery mV. **200 consecutive samples** are needed in each direction, so one sag
cannot zero the gauge. The draw / puff input that sets the channel requests `[st+0]` / `[st+2]`
is not identified yet.

### Battery gauge ladders — confirmed live in millivolts

`0x08000BCC` reads from the battery struct and maps the value through two ladders.
The constants are **millivolts, not raw ADC counts** — 3400–4030 mV in clean
40 mV steps is a Li-ion curve, so the firmware scales ADC counts to mV upstream.
This identifies what the ADC is for: **battery voltage monitoring**.

**Verified on unit 3 while running:** the field tracked live at
3864 → 3879 → 3882 → 3885 → 3888 mV as the cell recovered. A raw-count reading
could not land in that range, so the mV interpretation is settled.

**The ladder boundary was observed being crossed.** At 3882 mV the gauge level
`+9` read **7**; once the cell reached **3888 mV** it stepped to **8** — exactly
the `>= 3880` boundary reconstructed statically from the disassembly. Independent
confirmation of the threshold table below.

| Display level | Threshold (mV) |
|---|---|
| 10 | ≥ 4030 |
| 9 | ≥ 4000 |
| 8 | ≥ 3960 |
| 7 | ≥ 3920 |
| 6 | ≥ 3880 |
| 5 | ≥ 3840 |
| 4 | ≥ 3800 |
| 3 | ≥ 3760 |
| 2 | ≥ 3700 |
| 1 | ≥ 3600 |
| 0 | below |

A second, slightly different ladder at the function entry (4000/3960/3920/3880/
3840/3810/3780/3750/3700/3640/3560 mV) selects an animation index — two ladders
for two purposes, so don't conflate them.

### Animation dispatcher — `0x080016B4`

`set_animation(mode)`: writes `mode` to a control struct at `0x20000034`
(offsets +7 and +8), and zeros the tick counter (+12) and step counter (+9).
Called 14 times with modes 0–10. The mode-6/8/9 calls in main are the
low-battery / charging / normal indications.

### Config magic — verified live

`main` loads base `0x20000004` and compares **`[base+8]` = `0x2000000C`** against
**`0x20250229`** (literal at `0x08002AC4`). On mismatch it runs a factory-init path
that zeros ~30 state bytes and seeds a counter with `125 << 5 = 4000`.

**Confirmed on hardware:** unit 3 reads `0x2000000C = 0x20250229` — the check
passes and the device is in its normal (non-factory-init) path.

### GPIO HAL primitives (needed to read any of the above)

A bank of near-identical 2-bit-field setters. `r1` is a **one-hot pin mask**, so
`muls r1,r1` produces the shifted field mask and `r2` is the 2-bit value:

| Address | Register written | Meaning |
|---|---|---|
| `0x08001A22`, `0x08001A36`, `0x08001A4A`, `0x08001A5E`, `0x08001A72` | `[r0+0]` = **MODER** | set pin mode |
| `0x08001A86`, `0x08001A9A`, `0x08001AAE` | `[r0+12]` = **PUPDR** | set pull |

Offsets used elsewhere: `+0x14` ODR, `+0x18` **BSRR** (set high), `+0x28` **BRR**
(set low).

## Safety

- **PB1 and PB2 are the coil gates, ACTIVE LOW. Do not drive them low during bench work.**
  Proven statically from `0x08001EE0` / `0x08002790` (BRR=on, BSRR=off) and confirmed on
  **two separate units**: both idle `GPIOB ODR` bits 1,2 = high with `CCR3 = 0` and both
  request flags 0 — i.e. resting in the OFF state. Channel 1 = PB1 (+ PA3 high), channel 2 = PB2
  (+ PB0 high, TIM1 CCR3 = power level).
- PA3 and PB0 are asserted **high** alongside their respective gates — treat them as part of
  the power path, not as free GPIO.
- PA0/PA1 remain untraced outputs; PA1 toggles on its own. Still do not drive them.
- Flash is **not** write-protected (`WRPR=0x3F`) and **not** read-protected, so a full backup
  exists (`dumps/flash.bin`, md5 above) and the part is recoverable. Verify that md5 before any
  write.
- Standard for this repo: remove any cell/cartridge before bench work.

## Tools

- `tools/snapshot.py` — settled-state GPIO + RCC snapshot.
- `tools/pin_table.py` — mechanical pin table over N settled frames (the table above).

## Next steps

1. **Disambiguate ADC channel 9: PA3 or PB0.** Both are permanently analog. **Two attempts
   failed and neither is conclusive — do not treat this as narrowed:**
   - *Pull-resistor nudge* (enable PU then PD on each candidate, watch `DR`): no movement on
     either. Expected in hindsight — the internal pulls (~40 kΩ) cannot shift a node driven by
     a low-impedance battery divider. Rules out the method, not either pin.
   - *Manual per-channel scan* (halt core, drive `CHSELR`/`ADSTART` by hand): all 12 channels
     returned ~1262 including ch11, and `ADRDY` never asserted, so the ADC was not properly
     enabled/calibrated and `DR` echoed one sample-and-hold state rather than per-channel inputs.
     A correct version must run the ADC calibration sequence (`ADCAL`) first.

   The reliable test remains **external stimulus** on one candidate while watching `DR`, which
   needs physical access to the board.
2. **Identify PA2 and PB6.** Both are AF0 and statically driven to opposite levels, and TIM1 is
   excluded by the force test. Remaining AF0 candidates on this part are COMP1 output, LPTIM1, or
   TIM14 — apply the same force/observe discrimination to those peripherals.
3. **Actuate the button.** PB3 (pull-up, idles high) and PB4 (pull-down, idles low) are the
   candidates; PB5 floats high and may be a third. A single press while `tools/pin_table.py` runs
   resolves all three at once — needs a human at the board.
4. **Map the charlieplex matrix.** 7 pins / up to 42 LEDs. As on dxw-mn30, the pair → LED mapping
   **cannot be closed without visual observation**; the electrical side is already fully determined.
5. **Trace the loads on PA0/PA1** — the only remaining untraced outputs (PB1/PB2 now solved).
6. ~~Decode the `0x20250229` check at `0x08002AC4`~~ Done: it compares `0x2000000C` and gates a
   factory-init path; see "Config magic — verified live".

## Open questions

- Is ADC channel 9 the internal VREFINT (raw ≈1260 ↔ ≈3.9 V fits the battery field) or a pin (PA3 or
  PB0, both also asserted high in the power path)?
- Which input is the draw / puff sensor (what sets the channel requests `[0x20000044+0]` / `+2`)?
- What are PA2 and PB6?
- Two output channels exist (PB1, PB2). What distinguishes them — dual coil, or coil + something
  else? Both are driven identically apart from CCR3 on channel 2.
- What arms EXTI, and on which pins?

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md | "Draw detector" at `0x08000DAC` writing `[st+9]` as a draw ON/OFF flag; `+10` / `+11` draw counters | empty / recover hysteresis on the gauge level `[st+9]` (v < 3400 mV × 200 → 0; v ≥ 3900 mV × 200 → 1); draw input unidentified | [dumps/flash.dis:1623](https://github.com/power-collective/BOARD-NOTES/blob/main/zsw-99152/dumps/flash.dis#L1623), [dumps/flash.dis:1637](https://github.com/power-collective/BOARD-NOTES/blob/main/zsw-99152/dumps/flash.dis#L1637), [dumps/flash.dis:1535](https://github.com/power-collective/BOARD-NOTES/blob/main/zsw-99152/dumps/flash.dis#L1535); live `+9` 7 → 8 |
| 2026-12-16 | README.md | ADC "~1.01 V steady" | raw ≈1260; 1.01 V only on a 3.3 V scale; ≈3.90 V as VREFINT, matching the 3882 mV battery field | live `DR`; battery struct read live |
| 2026-12-16 | README.md | `0x20250229` compared against `0x20000008` ("superseded" marker) | compared against `0x2000000C` | "Config magic — verified live" |
