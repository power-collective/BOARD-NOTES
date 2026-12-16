# BD0073_MB_V0.3 — PY32F030x8 vape controller, BD0053 successor with PLS916H array and RGB LED

Successor of [BD0053](../bd0053/README.md): same 3-way switch, digital puff sensor, dual coil outputs, two LP4068-style chargers and PLS916H LED-array protocol (moved to PB6/PB7), plus a TIM3 RGB LED, but a different firmware lineage. Flash was dumped twice over a Black Magic Probe (identical), a live register/SRAM snapshot was taken, and the image was analysed statically in [`STATIC_ANALYSIS_NOTES.md`](STATIC_ANALYSIS_NOTES.md) and [`STATIC_DEEP_DIVE_20261126.md`](STATIC_DEEP_DIVE_20261126.md). A no-sleep patch was applied for bench work; the remaining questions need a meter.

## At a glance

| | |
|---|---|
| PCB marking | BD0073_MB_V0.3, date code 20251121 |
| Sold as | unknown (photo of the intact device needed); a Geekbar Pulse-X-class board by its BD0053 heritage |
| MCU | PY32F030x8 (DEV_ID `0x1000`), Cortex-M0+ r0p1, SYSCLK 48 MHz (HSI 24 MHz × PLL), 64 KB flash, 8 KB SRAM dumped (`sram_*.bin`) |
| Protection | RDP level 0 (`FLASH_OPTR=0x0000FEAA`), IWDG software, BOREN=0; no SDK protection noted |
| Firmware dump | [`bd0073.bin`](bd0073.bin) = [`bd0073_dump1.bin`](bd0073_dump1.bin) = [`bd0073_dump2.bin`](bd0073_dump2.bin) = [`backups/bd0073_original_20260917.bin`](backups/bd0073_original_20260917.bin), md5 `0a1077c61acd49af46f559b4d5e203b9`, two independent dumps identical. Patched [`bd0073.nosleep.bin`](bd0073.nosleep.bin), md5 `c291d25073a005dbfcd8d83a5ee2d62a` |
| Firmware status | static notes (radare2, 211 functions, ROM/RAM map closed); single image, no bootloader; no-sleep patch flashed on the unit per the 2026-09-17 notes, no restore recorded (`tools/patch_sector7.py restore`) |
| Key pins | PA3 puff, PA2 3-way switch (ADC ch2), PB3 / PA11 coil A / B (TIM1 CH2 / CH4, 3.43 kHz, high = on at the pin), PB0 / PB1 output sense, PB6 / PB7 PLS916H CLK / DIN, PA15 array enable, PA4 / PA5 / PA6 RGB (TIM3), PF0 / PB5 charger ~CHG, PB4 / PF1 charger ISET. Pin init sites: [STATIC_ANALYSIS_NOTES.md:128](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0073/STATIC_ANALYSIS_NOTES.md#L128); heater PSC/ARR and polarity: [STATIC_ANALYSIS_NOTES.md:212](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0073/STATIC_ANALYSIS_NOTES.md#L212) |
| Bring-up | BMP on `/dev/cu.usbmodem1101`; attach halts in place, `DBGMCU_APBFZ1.DBG_IWDG_STOP` latches, so a halted core survives; SWD disappears in STOP (PA13/PA14 parked) unless the no-sleep patch is in |
| Open questions | why PB5 reads low off USB (blocks firing); output-stage topology (N-FET + P-FET) unconfirmed; PA15 / NC pins; TIM3 channel ↔ pin; PF2 = NRST?; PB4/PF1 read ANALOG; channel ↔ pixel map |

## Documents

- [`README.md`](README.md) — this file: identity, bring-up, live snapshot, battery chemistry, output stage, no-sleep patch, puff capture, open items
- [`STATIC_ANALYSIS_NOTES.md`](STATIC_ANALYSIS_NOTES.md) — static pass (2026-09-17): boot chain, IRQs, pin map, tick/mode dispatcher, heater, RGB, PLS916H, ADC, charger, IWDG, sleep, config page
- [`STATIC_DEEP_DIVE_20261126.md`](STATIC_DEEP_DIVE_20261126.md) — image layout, RAM map, unreferenced tables, config-page write path, resolution of the static open items, PLS916H channel partition
- [`tools/`](tools/) — `snapshot_bmp.py` (live register snapshot), `dump_flash_bmp.py`, `sample_live.py`, `capture_puff.py`, `patch_sector7.py` (no-sleep / restore), `decode_rom_tables.py`, `r2_periph_scan.py`, `r2_show_fn.sh`; outputs `rom_tables.txt`, `periph_census.txt`, `r2_afl.txt`, `r2_fn_summary.txt`
- [`snapshot_live_1.json`](snapshot_live_1.json), [`samples_1.json`](samples_1.json), [`puff_capture.json`](puff_capture.json) — live register snapshot, free-run samples, puff-capture samples
- [`sram_1.bin`](sram_1.bin), [`sram_2.bin`](sram_2.bin) — 8 KB SRAM dumps
- [`bd0073.bin`](bd0073.bin), [`bd0073_dump1.bin`](bd0073_dump1.bin), [`bd0073_dump2.bin`](bd0073_dump2.bin), [`backups/`](backups/) — flash dumps (identical); [`bd0073.nosleep.bin`](bd0073.nosleep.bin) — STOP call NOPed at `0x08007284`

## Notes

Successor to `../bd0053/README.md` (Geekbar Pulse-X-class board). Same MCU class,
same 3-way switch + digital puff sensor + dual high-current outputs + two
LP4068-style chargers, but a **different firmware lineage** (only 2 of 533
64-byte code blocks are shared with the BD0053 image; ~14 with XF0013MB, i.e.
just HAL crumbs). Static analysis: `STATIC_ANALYSIS_NOTES.md` (function map, pin-init sites,
heater/LED/ADC/charger/sleep logic, IWDG patch target).

## Identity (live, 2026-09-17, Black Magic Probe on /dev/cu.usbmodem1101)

| | |
|---|---|
| CPUID | `0x410CC601` → Cortex-M0+ r0p1 |
| DBGMCU IDCODE | `0x60001000` → Puya DEV_ID `0x1000` → PY32F030x8 / F003x8 |
| UID | `0x4150354C 0x3630340B 0x00ABC561` |
| Trim | `0x1FFF0F00=0x000010F5` `0x1FFF0F04=0x000030F5` `0x1FFF0F10=0x000092F8` |
| Flash used | 61568 B (last non-FF byte `0x0800F080`), 64 KB readable |
| `FLASH_OPTR` | `0x0000FEAA` → RDP `0xAA` **level 0**, IWDG_SW=1 (software), WWDG_SW=1, NRST_MODE=1, nBOOT1=1, **BOREN=0** |
| Vectors | SP `0x20000AA8`, reset `0x080000D5`. **Single image, no bootloader split**, no 0xA5 marker page |
| Image | `bd0073.bin` md5 `0a1077c61acd49af46f559b4d5e203b9` — two independent dumps identical |

Backup of the untouched image: `backups/bd0073_original_20260917.bin`.

## Bring-up (what worked first try)

Board on its own LiPo (≈4.06 V per the firmware's own Vrefint reading), BMP on
SWD. `pyrsp` attach halts the core **in place** (no reset), so the very first
read is the live app. Unlike XF0013MB/BD0099, **`DBGMCU_APBFZ1.DBG_IWDG_STOP`
latches on this unit** (`APBFZ1` reads `0x1000` after the write) — a halted core
survives indefinitely; the 64 KB dump takes 4.7 s with the core halted and the
PC is unchanged afterwards.

```sh
venv/bin/python BOARD_NOTES/bd0073/tools/snapshot_bmp.py /dev/cu.usbmodem1101 out.json
venv/bin/python BOARD_NOTES/bd0073/tools/dump_flash_bmp.py out.bin
venv/bin/python BOARD_NOTES/bd0073/tools/sample_live.py    # SRAM + 6 free-run samples
```

Raw words: `snapshot_live_1.json`, SRAM image `sram_1.bin`, samples `samples_1.json`.

## Live snapshot of the running app (RE_METHODOLOGY §3a order)

**State proven live:** PC `0x08006C14` (main loop), `RCC_IOPENR=0x23`, VTOR
relocated to `0x20000000` (RAM vector table byte-identical to flash's).

**Clocks:** `ICSCR` HSI_FS=4 → HSI 24 MHz; `CFGR=0x12` SW=SWS=PLL → **SYSCLK =
HCLK = PCLK = 48 MHz**; SysTick RVR 47999 → 1 ms tick. LSI on (IWDG).

**Enables:** IOPENR A/B/F. AHB: DMA. APB1: TIM3, DBG, PWR, LPTIM. APB2: SYSCFG,
TIM1, TIM16, ADC. **No USART / SPI / I2C / LED-controller clocks** → every
external serial interface, if any, is bit-banged.

**NVIC enabled:** IRQ12 ADC_COMP, IRQ13 TIM1_BRK_UP, IRQ16 TIM3, IRQ17 LPTIM1,
IRQ21 TIM16 (TIM1/TIM3 DIER=0, so those two never fire; the flash vectors for
them are the default handler anyway). EXTI IRQs are **not** enabled at NVIC
while awake although `EXTI_IMR=0x2008002D` (lines 0,2,3,5,19,29) — likely
armed for STOP-mode wake only.

### GPIO

| Pin | Live config | Role (BD0053 heritage / live evidence) |
|---|---|---|
| PA0 | OUT PP, low | NC — only ever configured by the pre-sleep park routine |
| PA1 | OUT PP, low | NC — park routine |
| PA2 | ANALOG (ADC ch2), EXTI2 both edges | 3-way switch divider (live 364/4095 ≈ 0.36 V) |
| PA3 | IN pull-down, EXTI3 rising | digital puff sensor (same as BD0053) |
| PA4 | AF13 PP = TIM3 ch | RGB LED (new vs BD0053) |
| PA5 | AF13 PP = TIM3 ch | RGB LED |
| PA6 | AF1 PP = TIM3 ch | RGB LED |
| PA7–PA10 | ANALOG | unused — **BD0053's PA9/PA10 CLK/DIN display link is gone** |
| PA11 | AF2 PP = TIM1_CH4 | coil B gate, CCR4 = 5·pct, HIGH = on |
| PA12 | OUT PP, low | NC — park routine |
| PA13/14 | AF0 | SWDIO / SWCLK |
| PA15 | OUT PP, low | LED-array enable: low awake, high in STOP (static; meter to confirm) |
| PB0 | ANALOG (ADC ch8) | output-1 voltage monitor (reads 0 at idle) |
| PB1 | ANALOG (ADC ch9) | output-2 voltage monitor (reads 0 at idle) |
| PB2 | OUT PP, low | NC — park routine |
| PB3 | AF1 PP = TIM1_CH2 | coil A gate, CCR2 = 500−5·pct with CH2P, HIGH = on |
| PB4 | IN, no pull (ODR=1) | charger ISET: driven high on battery, tri-stated while charging |
| PB5 | IN pull-up, EXTI5 falling, reads 0 | ~CHG; firmware: charger present = PF0 low OR PB5 low → board was on charger during snapshot |
| PB6 | OUT PP, low | **PLS916H CLK** (bit-bang, `fcn.0800639c`) |
| PB7 | OUT PP, **high** | **PLS916H DIN** (bit-bang) |
| PB8 | OUT PP, low | NC — park routine |
| PB9–15 | IN (reset default) | n/a |
| PF0 | IN pull-up, EXTI0 falling, reads 0 | ~CHG (other charger) |
| PF1 | IN no pull (ODR=1), reads 0 | charger ISET (same scheme as PB4) |
| PF2 | IN pull-up, reads 1 | NRST_MODE=1 → probably NRST |
| PF3 | OUT PP, low | NC — park routine |
| PF4 | IN pull-down, reads 0 | BOOT0, never touched by firmware |

`EXTICR1=0x02` → EXTI0 source port index 2 (= GPIOF on this part), EXTI2/3 =
GPIOA; `EXTICR2=0x100` → EXTI5 = GPIOB.

### Heaters — TIM1

`PSC=27, ARR=499` → 48 MHz/28/500 = **3.43 kHz** (BD0053: 48 MHz/48/500 = 2 kHz, [bd0053/decomp/src/fire.c:70](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/fire.c#L70)).
`CCMR1=0x6800`/`CCMR2=0x6800` → CH2 and CH4 PWM1 with preload. `CCER=0x10B0` →
CH2E + **CH2P=1 (active-low)** + CH2NP, CH4E, CH4P=0. `CCR2=500=ARR+1`,
`CCR4=0`, BDTR MOE=1. Net effect: **both PA11 and PB3 idle LOW**, and the ADC
output monitors (ch8/ch9) read **0** → LOW = heater OFF on this board (the two
channels are encoded differently — CH2 "always active" inverted vs CH4 "never
active" — but land on the same idle level, exactly the PWM1/PWM2-mirror trap in
RE_METHODOLOGY §3, in the parent py32-board-tools workspace). This is the opposite of BD0053,
whose pins really are active-low at the MCU (see "Output stage topology" below).

### RGB LED — TIM3

`PSC=11, ARR=254` → 15.7 kHz, CH1/CH2/CH3 PWM1 active-high (`CCER=0x111`).
Six free-run samples 250 ms apart: CCR1=0 throughout, CCR2 9→5→3→2→1→0,
CCR3 107→64→38→23→14→8 (CCR3 ≈ 12×CCR2, a fixed colour fading out). So the LED
was mid "fade-out" after the attach; idle steady state is presumably all-off.

### ADC + DMA

`CHSELR=0x1304` → ch2 (PA2), ch8 (PB0), ch9 (PB1), ch12 (Vrefint); `CCR`
VREFEN only (no temp sensor); `SMPR=7` (239.5 cyc). `CFGR1=0x30C07007` → DMA
circular, **SCANDIR=1 (backward: 12,9,8,2)**, CONT, OVRMOD, **analog watchdog
on ch12 single-channel, AWDIE** with `TR` HT=1755, LT=0. DMA CH1 (`CCR=0x35AF`,
16-bit, circular, MINC, TC/HT/TE IRQ) fills **16 halfwords at `0x20000388`** =
4 rounds × 4 channels. Observed `[1210, 0, 0, 364] ×4`:

| slot | channel | raw | meaning |
|---|---|---|---|
| 0 | ch12 Vrefint | 1210 | VDD = 4914000/1210 = **4061 mV** (battery; no divider) |
| 1 | ch9 PB1 | 0 | output 2 off |
| 2 | ch8 PB0 | 0 | output 1 off |
| 3 | ch2 PA2 | 364 | switch ≈ 0.36 V (BD0053 position 2 = 0.30 V, both coils) |

Analog watchdog on Vrefint raw > 1755 ⇔ **VDD < 2.80 V → low-battery interrupt**
(the `4914000/raw` Vrefint-ratiometric scheme from the siblings).

### Timers / watchdog / sleep

- TIM16: PSC=47, ARR=1000, update IRQ → ~1 kHz firmware tick (as BD0053).
- LPTIM: enabled, ARR=0x66, CR=0 — STOP-mode wake timer (BD0053 pattern).
- IWDG: `PR=3` (/32), `RLR=4000` → **~3.9 s** at LSI 32.768 kHz. Same as BD0053.
  Freezable via DBGMCU on this unit, so no flash patch needed for debugging.
- USART1 SR=0xC0, BRR=0: never initialised. SPI1/2 CR2=0x700 reset defaults.

## Live confirmations of the static pass (2026-09-17)

- **Display push routine runs:** hardware breakpoint at `0x08006414` hit within
  a second of `continue`, with `r0 = 0x20000545` (the 144-byte PLS916H frame)
  and `r1 = 0x20000152`. The array protocol is BD0053's exactly, moved from
  PA9/PA10 to **PB6/PB7**, 16 bytes per 1 ms tick.
- **Flash-backed puff counter:** `0x0800F000` reads
  `55AA55AA 00461D68 12345678 55AA55AA 00000A91 12345678`; the first record
  (4 595 048 ms of cumulative heating) equals SRAM `0x20000114` exactly. The
  firmware's "liquid remaining %" = 100 − (cum − 80000)/27000 → 0 % on this unit
  (it is a used device). Second record 0xA91 = 2705 (role: see static §13; explained as a RAM-buffer leftover in [`STATIC_DEEP_DIVE_20261126.md`](STATIC_DEEP_DIVE_20261126.md) §6).
- Switch position variable `0x200000F6 = 2` matches the 364-raw ch2 reading
  (static thresholds: 300–600 = pos 2 dual-coil, >1000 = pos 1 alternating).
  **User-confirmed: the switch was at its highest setting (furthest from
  centre)** → firmware "position 2" (both coils, ≈0.36 V on PA2) = HIGH power;
  "position 1" (PA2 ≈ VDD) = LOW power, coils alternating. BD0053 uses the
  same labelling (position 2 = dual coil, [bd0053/decomp/src/fire.c:408](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/fire.c#L408)).
- Battery % `0x20000120 = 80` matches the 20-entry table at 4061 mV.

## Battery chemistry — 4.35 V high-voltage cell, not 4.2 V

**User observation:** the cell is marked 3.85 V nominal. The firmware agrees.

The battery-% lookup table at `0x08008408` (20 entries, `fcn.080007d8` counts
entries below mV+60, ×5) ends at **4284 mV = 100 %**, 4233 = 95 %, 4184 = 90 %:

| % | 5 | 25 | 50 | 75 | 90 | 95 | 100 |
|---|---|---|---|---|---|---|---|
| mV | 3703 | 3800 | 3880 | 4038 | 4184 | 4233 | 4284 |

A 4.2 V-terminated cell cannot reach 4284 mV, so the pack is a **high-voltage
LiCoO2 type: 3.85 V nominal / ≈4.35 V charge termination** (the standard pairing
against 3.7 V / 4.2 V). The curve shape agrees: entries bunch at 3.80–3.90 V
(the plateau) and spread above 4.0 V, where a 4.35 V cell keeps climbing.

Corroborating: the live middle-position snapshot read **4368 mV** — above the
table's own 100 % point, consistent with a cell fresh off a ≈4.35 V charge and
not yet relaxed (displayed % was clamped to 100). The charging path's "top-up"
hint at >4200 mV → display ≥90 (`0x0800089a`) also lands naturally at ~90 % on
this table, but would be a strange threshold on a 4.2 V cell.

⚠ **This is what the firmware believes, not what the charger does.** Charge
termination is set by the LP4068-class charger ICs, not the MCU — nothing in the
image programs it; PF0/PB5 are read-only status inputs. Confirm the real
termination voltage from the charger part number or a meter on the cell at end
of charge before relying on 4.35 V.

Consequence for the heater math: Vtarget 2650–3200 mV against a cell that can
start at 4.35 V means a wider duty range than a 4.2 V pack would give
(duty = (Vtarget/Vbat)², §6 of the static notes).

## Output stage topology — N-FET gate driver + P-FET load switch

**Parts (user-read markings, 2026-09-17):** a **DFN-6 marked `p1518a`** per output
(the main high-side P-FET load switch) with a **sub-SOT-23-3 marked `Nl`/`N1`**
immediately beside it (the N-FET level shifter driving its gate).

Inferred chain, per output:

```
PB3 / PA11 (TIM1 CH2 / CH4, active HIGH)
      -> N-FET gate           [small SOT-23]
      -> pulls P-FET gate LOW [DFN-6 p1518a]     (pull-up to VBATT holds it OFF)
      -> coil conducts from VBATT to TV+1 / TV+2
```

Why a level shifter is needed: the coil is switched **high-side**, so the P-FET
gate must be pulled to ground to conduct and held at the **raw cell** (up to
4.35 V, §battery) to stay off. An MCU pin cannot guarantee the latter as the
cell sags, so the N-FET inverts and provides the full-rail swing.

**The two boards have opposite pin polarity.** BD0073 is **active-high at the MCU pin**
(live: `CCER=0x10B0` = CH2P=1, CH4P=0; both pins idle LOW, ch8/ch9 read 0 V; duty
`CCR2 = 500−5·pct` / `CCR4 = 5·pct` both increase pin-HIGH time). BD0053 is **active-low at
the MCU pin**: CH2 normal polarity with `CCR2 = 500−5·pct` and CH4 low polarity
([bd0053/decomp/src/fire.c:189](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/fire.c#L189)) with `CCR4 = 5·pct` both increase pin-LOW time, and before STOP both pins
are parked **high** = off ([bd0053/decomp/src/system.c:446](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/system.c#L446), [bd0053/decomp/src/system.c:448](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/system.c#L448)). An earlier version of
this section said the two notes described different nodes of the same circuit; the BD0053
code rules that out. The likely explanation is a different output stage: BD0053's pin drives
the P-FET gate directly (low = on), while BD0073 adds the N-FET inverter above (high = on).
Neither board's gate drive has been traced.

⚠ **Inference, not firmware fact.** The firmware cannot see past the pin; a gate
driver IC or a divider would look identical to it. Confirm with:
1. diode-mode on the small transistor — one terminal at GND, one at the P-FET
   gate, its own gate on PB3 / PA11;
2. a **10k–100k pull-up from each P-FET gate to VBATT** (mandatory in this
   topology, strong fingerprint);
3. P-FET gate ≈ VBATT (~4.3 V) at idle, falling toward GND while firing.

**Brownout hazard carried over from BD0053.** That board's notes record P-FETs
spontaneously destroying themselves when handled at low battery with a load
attached (there, a floating pin leaves the P-FET gate to leakage directly). On this board the
mechanism is one step removed: with the MCU pin floating, the N-FET is off and
the P-FET gate is a **high-impedance node held only by its pull-up** — any leakage
(skin conductance) drifts it into the ohmic region and the P-FET dissipates watts
in a small package. Same risk applies here: do not handle this board with a load
on TV+1/TV+2 while the cell is below the brownout threshold.

**PWM:** 48 MHz / (PSC 27 + 1) / (ARR 499 + 1) = **3.43 kHz** [LIVE ✔], about
1.7× BD0053's 2 kHz (48 MHz, PSC 47, same 500-count period, [bd0053/decomp/src/fire.c:70](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/fire.c#L70)).
The 500-count period is what makes 1 count = 1 % duty in both setters.

## No-sleep patch applied (2026-09-17)

`tools/patch_sector7.py nosleep` reflashed sector 7 with the `bl fcn.080074c4`
at **`0x08007284`** (idle handler `fcn.08006c0c`) replaced by two NOPs — the
firmware's only STOP entry point. Image `bd0073.nosleep.bin`; the verified
original is `bd0073.bin` / `backups/`, restored with `patch_sector7.py restore`.

**Verified live:** word at `0x08007284` reads `0xbf00bf00`; the board free-ran
**24.9 s** (uwTick 72827 → 97745) past the old 20 s timeout with SWD alive and
PC still in app code. Previously the SWD pins were parked in STOP and the port
vanished (`swdp_scan` failed) — that failure mode is now gone, so measurements
no longer have to race the sleep timer.

Cost: the device never sleeps, so it drains on the bench. Restore before
returning it to normal use.

**Snapshot taken with the patch live, switch OFF, off charger:**

| | |
|---|---|
| Battery | 4360 mV (Vref raw 1127), displayed 100 % |
| PA2 switch | raw **1** → position 0 (OFF) |
| ch8 / ch9 | 0 / 0 (outputs idle) |
| PF0 / PB5 | **1 / 1** → chargers idle, **board is off USB** |
| PB4 / PF1 | **ANALOG** |

⚠ **PB4/PF1 read ANALOG here, not OUT-high.** Static §10 says they are driven
**outputs high** when the charger is removed (`fcn.08000da0`) and inputs while
charging. Neither matches: analog mode is the pre-sleep park state
(`fcn.080031f8`), which the patch now prevents re-running — so these pins were
most likely parked during the last STOP before the patch and never reconfigured,
since board init only re-runs on a wake that no longer happens. Worth a re-check
after a power cycle; it may also mean the charger-removal path never ran.

## Puff capture attempt — refused by the charging interlock (2026-09-17/18)

`tools/capture_puff.py 45` with the switch in the middle (pos 1) and a dummy
load across the outputs, off charger. **610 samples, no fire.**

| Observed | |
|---|---|
| PA3 (puff sensor) | **high in 62 samples** — the draw WAS detected |
| `0x200000cc` flags | **`0x14` throughout** = b2 charging + b4 charger-was-present |
| Duty CCR2/CCR4 | 0 % the whole time; ch8/ch9 never moved |
| `0x200000ec` errors | `0x00` — no coil-check failure, the check never ran |
| cum puff ms | unchanged (4595055) |
| battery | 4387 → 4379 mV |

**Cause — CORRECTED after a reset test (2026-09-18): the flag is NOT stale.**
The puff-start test at `0x08006d50` requires `0x200000cc` b2 clear, and b2 is set
because **PB5 genuinely reads 0** — that charger IC is really asserting its
open-drain ~CHG line. PF0 (the other charger) reads 1 throughout.

An AIRCR reset (`m.reset_via_aircr()`, patch survives in flash, cum counter
preserved) cleared the flag only momentarily: at boot flags=0x00, then the
detect routine (`fcn.08000808`, every 20 ms) sampled PB5 and **re-set b2 within
~1 s**. Six samples 1.2 s apart afterwards: flags 0x14/0x15/0x34 (b2+b4 always
set), PB5=0, PF0=1, stable.

⚠ My earlier "stale flag / missed removal path" explanation was **wrong** — the
firmware is reading real hardware correctly. So is the PB4/PF1 ANALOG state
(still ANALOG after reset): with a charger seen as present, the removal path
that drives them out-high is *not supposed* to run.

Transients at boot, now resolved: `pos` read 2 for ~1 s (the switch decode's
hysteresis takes a different branch from the OFF start state before the
50-iteration debounce converges — settles to **pos 1**, matching the physical
middle position) and `err` briefly read `0x08` (bit 3, not in the documented
set; gone by the next sample — no explanation needed).

**Open question: why is PB5 low with USB unplugged?** Either something is still
feeding the charge input, or the net is held down (charger IC fault / end-of-
charge state / the dummy-load or probe wiring touching the PB5 net). A meter on
PB5 to GND settles it. **Not forced in software** — writing b2 clear over SWD
would fire the coils while the board believes it is charging, masking a real
hardware condition.

⚠ **Timing distortion in this capture method.** 45 s wall clock advanced uwTick
only **867 ms** — each sample halts the core to read ~15 registers, so the
firmware runs at ~2 % speed. Fine for flag/state questions, useless for any
timing measurement (puff duration, 9 s cutoff, sag rate). For real timing, set a
breakpoint and read state at one stop, or inject a RAM logger.

## Open items

> Static-side items were closed on 2026-11-26 in [`STATIC_DEEP_DIVE_20261126.md`](STATIC_DEEP_DIVE_20261126.md):
> the live NVIC never had IRQ13 enabled (`0x00231000` is bits 12/16/17/21, §7 item 1); the LPTIM
> "CFGR reads 1" was `CR.ENABLE` read through a wrong offset in `tools/snapshot_bmp.py` (§7 item 2);
> the PWR_CR1 bit is VOS (§7 item 9); the ROM/RAM data map is complete; the config-page reader
> rejecting counters ≤ 100 000 ms is a documented quirk, and the second record is a RAM-buffer
> leftover (§6). PF2 being configured but never read stays under item 5. The items below still need
> a meter.

1. ~~Charger lines read LOW~~ — **confirmed: USB was attached** during the
   first snapshot. Battery-only snapshot now taken (PF0=PB5=1), but **PB4/PF1
   read ANALOG, not the expected OUT-high** — see the no-sleep section above;
   re-check after a power cycle.
2. Output-stage confirmation: the three probe checks listed under "Output stage
   topology" above (level-shifter continuity, P-FET gate pull-up, idle gate voltage).
3. **PA15 as array enable and the NC-pin claim** for PA0/PA1/PA12/PB2/PB8/PF3
   are static inferences (only the sleep-park routine touches them) — a meter /
   continuity check on the board settles both.
4. TIM3 channel ↔ pin: PA4/PA5 AF13, PA6 AF1. XF0013MB notes list PA4=CH1,
   PA5=CH2, PA6=CH3; datasheet AF table should be checked (PA6 AF1 is usually
   TIM3_CH1). Resolve by per-channel CCR poke while watching the LED colour.
5. PF2 IN/PU reads 1 while `NRST_MODE=1` — confirm whether PF2 is the reset pin.
6. ~~Switch thresholds~~ **both on-positions now measured live:**

   | Switch | PA2 raw | PA2 | firmware pos `0x200000F6` | heating | RGB steady |
   |---|---|---|---|---|---|
   | furthest from centre | 364 | 0.36 V | 2 | both coils, higher Vtarget | (0,21,255) blue |
   | middle | 4092 | = VDD | 1 | coils alternate, lower Vtarget | (0,153,0) green — TIM3 CCR read exactly [0,153,0] |
   | centre / OFF | n/a | — | 0 | none | off; STOP after 3 s |

   In the middle-position snapshot: battery 4368 mV (Vref raw 1125), battery %
   = 100, PF0 = PB5 = **1** (chargers idle: either USB removed or charge
   complete — LP4068 releases ~CHG at end of charge), and PB4/PF1 both still
   plain INPUTs (static §10 expected them driven high once off charger — not
   observed yet; possibly only restored after a sleep/wake cycle). OFF cannot be sampled: with the switch OFF the
   firmware enters STOP after 3 s and **parks PA13/PA14 as inputs, so the SWD
   port disappears** (`swdp_scan` fails). Wake it with a switch change, a puff
   edge on PA3, or plugging USB (PF0/PB5 falling edge), then re-attach.
7. RGB channel ↔ colour and the 144-channel ↔ pixel map need a toggle test
   with the array attached (channel lists at `0x080081DE`–`0x080083FC`).

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md (Heaters — TIM1; Output stage PWM) | BD0053 heater PWM 1.00 kHz (24 MHz, PSC 47), with "superseded" notes | BD0053 heater PWM 2 kHz (48 MHz, PSC 47, ARR 499) | [bd0053/decomp/src/fire.c:70](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/fire.c#L70) |
| 2026-12-16 | README.md (Heaters — TIM1; Output stage topology) | "both polarity notes are right about different nodes" (BD0053's active-low taken to mean the P-FET gate) | the boards differ at the MCU pin: BD0053 active-low (CH4 low polarity, pins parked high before STOP), BD0073 active-high (live CCER CH2P=1, CH4P=0, idle low); likely different gate drive (direct P-FET vs N-FET inverter), untraced | [bd0053/decomp/src/fire.c:189](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/fire.c#L189), [bd0053/decomp/src/system.c:446](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/system.c#L446), live `CCER=0x10B0` (this README, Heaters — TIM1) |
| 2026-12-16 | README.md (switch) | BD0053 labelled 0.30 V "position 2 / LOW" and 3.3 V HIGH, the reverse of BD0073 | BD0053 uses the same labelling: position 2 (0.30 V) = both coils | [bd0053/decomp/src/fire.c:408](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/fire.c#L408) |
| 2026-12-16 | README.md (Open items) | item 7: IRQ13 enabled with no site, LPTIM CFGR reads 1 | moved out of open items: resolved statically (IRQ13 never set; CFGR was a snapshot-tool offset bug) | [STATIC_DEEP_DIVE_20261126.md:165](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0073/STATIC_DEEP_DIVE_20261126.md#L165) |
| 2026-12-16 | README.md (At a glance) | Product row | merged into "Sold as" | — |
