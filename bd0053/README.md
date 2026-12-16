# BD0053_v05 — Geekbar Pulse-X-class vape controller with PLS916H LED array

Main board of "Geekbar Galaxy" / "Geekbar Pulse X"-type disposables: PY32F030, 3-way switch, digital puff sensor, two PWM coil outputs and a 144-channel PLS916H LED array. The firmware was dumped, fully mapped (PLS916H protocol, channel map, modes) and rebuilt as C in [`decomp/`](decomp/README.md), checked against the stock image in emulation. The hardware tracing is below; the most current firmware facts are in "Corrections from the C port" at the end of this file and in [`decomp/README.md`](decomp/README.md).

## At a glance

| | |
|---|---|
| PCB marking | bd0053_v05, date code e532617 |
| Sold as | Geekbar "Galaxy" / "Pulse X"-type disposables (several models with big LED arrays; exact product of the dumped unit not recorded) |
| MCU | PY32F030 (Cortex-M0+); SYSCLK 48 MHz (HSI 24 MHz × PLL, [decomp/src/system.c:237](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/system.c#L237)); 64 KB flash; SRAM size not noted (stock firmware uses `0x20000000`–`0x20000A77`) |
| Protection | not recorded (a full 64 KB image was read) |
| Firmware dump | [`bd0053_v05.bin`](bd0053_v05.bin), 65 536 B, md5 `f3bdf019230d9e06d1ddfcb3cf951cef`; how it was verified is not recorded, but `decomp/` `make verify` rebuilds it byte-identical. App `0x08000000`–`0x08006FCF`, no bootloader, config page `0x0800F000` |
| Firmware status | rebuildable source in [`decomp/`](decomp/README.md): all 100 application functions in C (106 HAL/runtime functions stay asm), emulator-verified; nothing run on hardware yet |
| Key pins | PA3 puff (high = drawing), PA2 3-way switch (ADC ch2), PB3 / PA11 coil A / B (TIM1 CH2 / CH4, 2 kHz, [decomp/src/fire.c:70](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/fire.c#L70)), PB0 / PB1 coil sense (ADC ch8 / ch9), PA9 / PA10 / PA12 PLS916H CLK / DIN / DIN mirror, PA15 LED array power (low = on), PF0 charger ~CHG; run-mode pin setup at [decomp/src/system.c:359](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/system.c#L359) |
| Bring-up | SWD works reliably while awake; before STOP the firmware turns PA13/PA14 into plain inputs, so connect under reset or while awake. IWDG about 3.9 s ([decomp/src/system.c:120](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/system.c#L120)) |
| Open questions | where PA12 goes; channel → physical pixel geometry; whether cfg[0] is global current; is PF1 / PB4 the charger PROG pin (PB4 is grounded after the first sleep); which coil is which; C build untested on hardware |

## Documents

- [`README.md`](README.md) — this file: hardware tracing, PLS916H summary, charging, inputs, component values, quirks, mods, corrections from the C port
- [`bd0053_v05_led_control.md`](bd0053_v05_led_control.md) — PLS916H bit-bang protocol from the disassembly (Dec 2025; errata at its top: one driver, not four)
- [`bd0053_v05_callgraph.md`](bd0053_v05_callgraph.md) — call graph from boot to LED output (Dec 2025; where it disagrees with the errata or the C port, those are right)
- [`bd0053_v05_channel_map.md`](bd0053_v05_channel_map.md) — which of the 144 frame bytes drives which LED group, from ROM tables
- [`bd0053_v05_modes_and_peripherals.md`](bd0053_v05_modes_and_peripherals.md) — modes, state machines, ISRs, EXTI/sleep/IWDG, TIM1 heater (errata at its top)
- [`pls916h_channels.h`](pls916h_channels.h) — C header of the recovered channel map
- [`pls916h.cpp`](pls916h.cpp) — Arduino/ESP32 PLS916H driver sketch
- [`decode_capture.py`](decode_capture.py) — decodes `output.nb` into validated frames and per-channel statistics
- [`gen_test_frames.py`](gen_test_frames.py) — test frames for the Glasgow `display-pls916h` applet (channel toggle tests)
- [`output.nb`](output.nb) — logic-analyser byte capture of the PLS916H link (986 valid frames)
- [`output2.vcd`](output2.vcd) — single-channel capture of unknown provenance, not a PLS916H frame (see led_control errata)
- [`bd0053_v05.bin`](bd0053_v05.bin) — 64 KB flash dump
- [`decomp/README.md`](decomp/README.md) — rebuildable source: layout, tests, known differences, building, adding features
- Board tracing image (`BD0053_v05.png` / `.svg`): not in this repo; it lives in the separate git repo `power-collective/BD0053_tracing`

## Notes

Found in: a wide array of "Geekbar Galaxy" / "Geekbar Pulse X" / -type things, with big ole LED arrays driven by a 19x6 LED driver chip.

Commonly used LED driver chips include:

- most common is the [PLS916H with no official documentation but a reverse-engineered driver for Arduino](https://gist.github.com/The5thZone/fcb294b999651d99634e3481fc5ee4ed)
- and rarely the [AiP33629 16x9 i2c LED driver with documentation available only in Chinese](http://www.i-core.cn/upload/file1738999785557/instructions/AiP33629%EF%BC%88%E4%B8%AD%E6%96%87%EF%BC%89.pdf)
- and at least on one single model a [ZW3568F // 4EAT449]() with no documentation or previous reports

| Field | Value |
|---|---|
| **Board label** | bd0053_v05 |
| **Date Code** | e532617 |
| **MCU** | PY32Fxxx M0+ (Cortex-M0+) |
| **MCU Supply (VDD)** | straight off LIPO, 3-4.2V |
| **SWD Connection** | Works reliably |
| **Button** | None |

## OUTPUTs

- PB3 - active low, ch2 on strong
- PA11 - active low, ch1 on strong
- PA9 = PLS916H CLK (bit-banged)
- PA10 = PLS916H DIN (bit-banged)
- **PA12 = second DIN** — the byte-transmit routine writes PA10 and PA12 together on every bit
  (`str BSRR/BRR 0x400` then `0x1000`), boot init sets both high, sleep parks both low. Either a
  test pad, a second ribbon position, or a second array footprint — trace it on the board.
- PA15 - active low, power control for LED array (Q17 P-FET, R55 10k pull-up, R56 100Ω series)

## LED ARRAY — PLS916H (firmware + capture, re-verified 2026-11-26)

One PLS916H, 144 PWM channels, fed by a 3-wire bit-bang (CLK PA9, DIN PA10 + mirror PA12),
powered through Q17 (PA15 low = on). Full detail in this folder — the
Dec-2025 `bd0053_v05_led_control.md` is kept for the listings but its "four LED drivers" and
"extra delay" readings are wrong (errata at its top).

**Frame (162 bytes, every one in the 986-frame capture validates):**

```
5A FF 01 5A | 24 21 3D 01 83 | 5A FF 02 5B | data[144] | sum8(data) | 5A FF 04 5D | 1 clock pulse
 marker       cfg[4]+sum8      marker                                   marker        (latch)
```

- Marker = `5A FF (state<<4|cmd) sum8`; cmd 1 = config follows, 2 = data follows, 4 = end.
- cfg = `24 21 3D 01`: cfg[1] bits 2+ = frame-size code 8 → (8+1)·16 = 144 data bytes; cfg[0] 0x24
  probably global current; other bits inferred only.
- Bit order MSB first, DIN latched on the rising CLK edge, CLK idles low between bytes; DIN and
  CLK are both driven **high** at init and before STOP.
- **Latch:** after the end marker the firmware pulses CLK low → (4-loop delay) → high → low with
  DIN still high from the marker's last bit. The analyser sees this as one extra data bit per
  frame, which is exactly what the capture shows: frame starts are 1297 bits apart (162·8 + 1).
- Refresh: 16 data bytes per main-loop tick (`fcn.08005280` → `fcn.08005350`), so a frame
  completes every 9 ticks; the boot animation sends whole frames via `fcn.08005244`.
- Driver init `fcn.08005290` (boot and after every STOP wake): index 0, DIN=1, CLK=1, defaults
  struct `0x20000510`, pack the 4 cfg bytes to `0x200001fd`. Frame buffer `0x20000525[144]`.

**What the display actually shows (from the 986-frame capture, a used unit on the bench):**

| Element | Channels | Capture |
|---|---|---|
| Display 1 = **battery %** (`0x2000011a`) | tens 0–6, ones 8–14, "1" at 7+15, fixed glyph 28,29,74,76 | "100" for the whole capture |
| Display 2 = **liquid remaining %**, computed from lifetime heating ms `0x20000110` ([decomp/src/ui.c:203](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/ui.c#L203), drawn at [decomp/src/ui.c:264](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/ui.c#L264)) | tens 40–46, ones 48–54, "1" at 47+55, fixed glyph **60,61,112,113** | "0" (tens blank): this unit was used up (its stored 4 419 085 ms is past the 2780 s empty point) |
| Gauge A, 14 steps | 30–39, 56–59 | full only during the 6-frame boot flash |
| Gauge B, 12 steps | 18,16,17,27,26…19 | lit all the time (steady brightness) |
| Icon, 30 ch | 72,71,68,70,69,82… | sweep animation (per-channel duty 44–86 %) |
| Main graphic, 48 ch | 62,63,64… | boot flash only; ch 102 never lit |
| Never lit in capture | 6, 14 (seg G of both display-1 digits, "0" has no G), 40–47, 54, 55, 102 | consistent with the readings above |

Brightness bytes used are exactly the 101-entry gamma table (`0x8006ca4`) plus 100 and 0 —
nothing outside it, so the lists + gamma reproduce the real traffic byte for byte.

**Sleep:** `fcn.0800242c` (misread earlier as a "7-seg segment port") is the **pre-STOP park
routine**: PB8, PB7, PB6, PB4, PB3, PB2, PA15, PA12, PA5, PA4, PA6, PA1, PA0, PF3, PF2 → output
low. The wake-config routine then drives PA15 **high** (array power off) and PA11/PB3 high
(heaters off). Same scheme, same pin list as BD0073.

**Open on hardware:** channel → physical pixel geometry (toggle test, `gen_test_frames.py`);
where PA12 goes; whether cfg[0] really is global current.

## CHARGING

- PF0 - U4 ~CHG - "Open-Drain Charge Status Output. When the battery is charging, the CHRG pin is pulled low by an internal NMOS." - ext pull-up 1k
- PF1 - U4 Current - "Charge Current Program. The charge current is programmed by connecting a 1% resistor(RISET) to ground. " (pull high to disable charger?) - ext pull-down 2.4k
- PB5 - U1 ~CHG - see above, ext pull-up
- PB4 - U1 Current - see above, ext pull-down

## INPUTS

- **Digital Puff Sensor**: PA3 (active-high, pull-down enabled)
- **3-Way Switch**: PA2 - detectable via ADC (ADC_IN2) or <s>via GPIO (pull-up / pull-down) on input</s> NB: GPIO pull trick only works on BD0027
  - Position 0: off / locked (0.00 V; ADC average below 300)
  - Position 1 (HIGH): full VDD (3.30 V; ADC above 1000) = **one coil at a time**, coils alternating
  - Position 2 (MID): 0.30 V (ADC 300–1000) = **both coils together (boost)**
  - Bands: [decomp/src/modes.c:221](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/modes.c#L221) (`switch_poll`); position 2 selects dual-coil firing at [decomp/src/fire.c:408](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/fire.c#L408). BD0073 showed the same labelling live.
- **ADC Channels**: CH2, CH8, CH9, CH12 (4 channels active)
  - PA2: Analog mode (likely ADC_IN2) - monitors switch position
  - PB0: Analog mode (likely ADC_IN8) - monitors output 1 voltage
  - PB1: Analog mode (likely ADC_IN9) - monitors output 2 voltage
  - (CH12 is the internal vref)

## Component Values

- R34 - 1k - divider for switch
- R10 - 100k - divider for switch
- R9 - 10k - divider for switch
- R16 - 60k - divider for switch
- R22 - pull-up on data - not populated
- R56 - series resistor on display power pFET (low-current) - 100o
- R55 - pull-up on display power pFET (Q17) - 10k
- R1 - CC pull-down - 5.1k
- R2 - CC pull-down - 5.1k
- R21 - - 2.4k
- R3 - - 2.4k
- R4 - U1 CHG pull-down - 1k
- R5 - - 1k

## REALLY ANNOYING QUIRK:

### VIN detect

No way(?) as-of-yet discovered to detect when the battery is fully charged and the PCB is attached to VBUS/VIN.

Have tried mucking around with combinations of LP4068 pins, in (input pull-up, input pull-down, input floating, output high, output low) and nothing seems to work reliably.

Is worth flagging that CHG seems to go low briefly (1-5 seconds) on attaching power, but this is not a reliable signal as it can be pretty easily missed.

### Toasting power switches when board's in BOD

Haven't exactly figured out this one, but have noticed a few times when handling the PCB with a low battery and a load attached to the V+1 / V+2 outputs, that the pFET will spontaneously catch fire.

Not an issue if the board is handled either with VBATT > VBOD (3v3-ish) or with no battery attached.
Pretty sure it's the GPIO all going high-Z in brownout, and then the slight conductance of human skin driving the pFET into the ohmic region, where it will quickly dissipate multiple watts of power in a SOT23-3 package.

## Favorite modifications:

### VIN detect

A simple modification is to give up one of the high-power outputs and jump ie) V+1 to either "V" (VIN testpoint) or FS1/FS2, which gives a simple PB0=high when VIN is connected. It's a little sus to connect 5V to a microcontroller powered via 4.2V, but there's a 1KO series resistor which limits current quite nicely.

### Status LED

The PCB has *no* visible outputs without the external LED array attached, which is a) hard to clean goo off of, bulky / awkward, and hard to drive directly.

The ZIF connector (0.5mm pitch?) used to attach the ribbon cable to the external LED array can be pretty trivially desoldered. Push a tip with a blob of solder from the inside to the outside of the board. Make sure the switch is in "OFF" or there is no battery connected to avoid shorting out Q17, the low-current pFET used to control power to the LED array. With this connector desoldered, there's a very easy to scratch trace between the V+ pins on the connector footprint, and an 0603 LED and 0603 series resistor can trivially be bodged between ie) the corner GND pins of the connector, and the center of that trace. If this is hard to follow, see the board tracing image in the separate git repo `power-collective/BD0053_tracing` (no picture is in this folder). A 100-1k 0603 resistor works fine, and then settting PA15 low will turn on the newly added LED.

### N-FET bodge

When a desired device needs a low-side switch (in my case, a USB desk lamp I was rebuilding), a nFET can be bodged onto the PCB, with the GATE driven by the drain of the pre-existing pFET (V1+/V2+), source to ground (scrape solder mask off a nearby ground pour), and drain to the load. A pull-down resistor of 1k-10k is required to drain the charge stored on the nFET gate (pFET drain can't conduct to ground). A 2kO resistor (what I used) with a 200pF gate capacitance like found in the NTR4501N (what I had on hand) will turn off completely in 2microseconds.

## Corrections from the C port (2026-12-05)

Source: `decomp/`, the whole firmware rebuilt as C and checked against the stock image
in emulation. Function names below are the ones used there. Nothing here has been checked on
hardware.

### Pin map, complete (from `tools/iomap.py` plus reading the code)

| Pin | Run mode | Before STOP | Notes |
|---|---|---|---|
| PA2 | analog, ADC ch2 (3-way switch) | EXTI both edges, no pull | switch movement wakes the device |
| PA3 | input pull-down; **high = drawing** | EXTI rising, pull-down | sampled every ms in the TIM16 callback |
| PA9 / PA10 / PA12 | out-pp, high at init | PA12 low (PA9/PA10 not parked) | PLS916H CLK / DIN / DIN mirror; `pls_init` after wake sets PA10 and PA9 high but not PA12 |
| PA11 | AF2 TIM1_CH4, coil B | output **high** | CCR4 = 5·pct, PWM1, low polarity |
| PB3 | AF1 TIM1_CH2, coil A | output **high** | CCR2 = 500 − 5·pct, PWM1, normal polarity |
| PA15 | output low = LED array power on | output **high** (array off) | |
| PB0 / PB1 | analog, ADC ch8 / ch9 | (unchanged) | coil output nodes vs VDD: 3700–4080 counts = coil OK, below = short, above = open. Which coil is which can't be told from the firmware |
| PF0 | input pull-up; low = U4 charging | EXTI falling, pull-up | read by `charger_poll` every 20 ms (idle mode only) |
| **PF1** | **reset state at boot; output-pp high after a charge ends; input no-pull while charging** | input no-pull | `chg_prog_clamp`/`chg_prog_release`. If PF1 is U4 PROG, holding it at VDD cuts the charge current, so U4 can't restart a cycle while the cable stays in |
| PB5 | input pull-up | (unchanged) | **never read**: U1 ~CHG is ignored by the firmware |
| PB4 | untouched in run mode | **output low, and never restored after wake** | if PB4 really is U1 PROG, it is grounded through the MCU from the first sleep on: check |
| PA13 / PA14 | SWD (AF0) | **plain inputs** (`swd_pins_off`) | SWD is unusable while asleep; restored on wake |
| PA0 PA1 PA4 PA5 PA6 PB2 PB6 PB7 PB8 PF2 PF3 | reset state | output low | only ever parked: probably unconnected |
| PA7, PA8 | never touched | | |

ADC: the scan runs backward, so each DMA round is [ch12 VREFINT, ch9 PB1, ch8 PB0, ch2 PA2],
4 rounds into 0x20000368. Battery mV = 4914000 / VREFINT. The analog watchdog on ch12 (high
0x6DB) trips below about 2.8 V: heater off and the "short" fault flag set.

### Clocks and timing

- **SYSCLK is 48 MHz, not 24.** HSI runs at 24 MHz and the PLL doubles it.
  `SystemClock_Config` is byte-identical to the XF0013MB pod firmware.
  - TIM16 (PSC 47, ARR 1000) ticks every 1.001 ms; all thresholds count these ms ticks.
  - **Heater PWM is 2 kHz** (TIM1 PSC 47, ARR 499).
  - In sleep the PLL is off and the clock is HSI 24 MHz.
- IWDG: LSI/32, reload 4000, about 3.9 s. It is refreshed every 20 ms, and from the STOP loop.
- Sleep: the LPTIM fires single-shot about every 0.4 s (LSI/128, ARR 102) only to refresh the
  IWDG; it then stops again. Only the EXTI edges (puff, switch, charger) end sleep. STOP is
  skipped entirely while PA3 is high or PF0 is low.
- The RTC IRQ handler is dead code: the RTC is never initialised.

### Modes (`g_mode` 0x200000F0)

- **Mode 2 is "notify", not charging.** It is a timed screen chosen by fault bits in 0x200000EC:
  - 9 s puff timeout: 3 s
  - open coil: 3 s
  - short: 8 s
  - low battery: 5 s
  - liquid empty: 5 s
  - switch combo screen: 5 s
  - boot splash: 1.5 s

  Its display blinks at 1 Hz. Boot starts here.
- **Charging is handled inside idle mode.** PF0 low keeps the device awake and blocks firing.
- **Puff start:** PA3 high for more than 4 ms, the switch not in position 0, not charging, and
  the pre-fire check passes.
  - The pre-fire check needs at least 3350 mV (3450 mV when the shown battery is 0 %).
  - Both FETs are then pulsed fully on and PB0/PB1 sampled to classify short / OK / open.
- **Firing** regulates constant RMS voltage, recomputed every 50 ms. Targets by switch position:

  | Position | Coils | Target |
  |---|---|---|
  | 2 | both | coil B 3630 mV, coil A 3130 mV |
  | 0 / 1 | one at a time | 3630 mV |

  - Position 2 at low battery: 3330 mV on both below 3650 mV, 3180 mV on both below 3350 mV.
  - Once the lifetime counter is high, the targets drop by 200 mV.
  - In positions 0/1 the coils alternate: A runs until it is 5 puffs ahead of B, then B runs
    until it catches up.
  - Cutoffs: 9.0 s maximum puff; battery below 2950 mV for 9 ms; a short seen in the DMA
    samples; the ADC watchdog.
- **The second readout is liquid remaining %, computed from lifetime heating time.**
  - It reads 100 % up to 80 s of heating, then drops 1 % per 27 s, reaching 0 at 2780 s.
  - Dual-coil time counts ×1.64.
  - The total is saved to the config page at 0x0800F000 at the end of every normal puff.
  - The dumped unit's value 0x00436E0D = 4 419 085 ms is past 2780 s, so that unit reads
    "empty".
- **Battery % on screen is a slow display value.** It moves 1 % at a time toward the measured
  value, from the table at 0x08006F3C in 5 % steps.
- **Switch:** PA2 ADC below 300 = position 0 (off/locked), 300–1000 = MID (2), above 1000 =
  HIGH (1). A change needs more than 50 consecutive out-of-band reads.
- **Hidden combo:** 3 or more puffs of at least 5 ms within a 300–1500 ms window with the switch
  at 0, then the switch to HIGH within 3 s, shows the combo screen.
  - That screen blinks "08"/"19" for 5 s, then forces the switch state to 0.

### Display

- The PLS916H frame format above is confirmed.
- The marker id is `(addr<<4) | cmd`, with addr = config byte 0x20000510 = 0.
- The config struct is 21 bytes at 0x20000510, packed into 4 bytes at 0x200001FD; the frame
  buffer follows at 0x20000525.
- The latch delay is a 4-iteration loop, well under 1 µs.
- `pls_fill` (fcn.08005244) fills the buffer with one value and sends a single chunk. It is not
  a whole-frame send.
- UI sub-state table (0x2000014D): the table in `bd0053_v05_modes_and_peripherals.md` is off by
  one and mixes up handlers. The correct one is in `decomp/src/ui.c` (`ui_tick`).
  - State 4 is a power-off wipe, not the boot animation.
  - The icon is the boost (switch position 2) indicator.
- Stock quirks:
  - The firing bar clears gauge-B channel 18 on every tick.
  - Icon table 0x08006EB7 lists channel 133 twice and never lights 134.

## Corrections log

| Date | File | Was | Now | Evidence |
|---|---|---|---|---|
| 2026-12-16 | README.md | 3-way switch: position 1 = heater HIGH, position 2 = heater LOW/standby, plus a "superseded" note | position 1 (VDD) = one coil at a time; position 2 (0.30 V) = both coils (boost) | [decomp/src/modes.c:221](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/modes.c#L221), [decomp/src/fire.c:408](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/fire.c#L408) |
| 2026-12-16 | README.md, bd0053_v05_channel_map.md | display 2 = cumulative puff word through the BCD splitter | display 2 = liquid remaining % from lifetime heating ms | [decomp/src/ui.c:203](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/ui.c#L203), [decomp/src/ui.c:264](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/ui.c#L264) |
| 2026-12-16 | README.md | links to `../BD0053_tracing/` | plain text: separate git repo `power-collective/BD0053_tracing` (not in this repo) | folder is not part of BOARD-NOTES |
| 2026-12-16 | bd0053_v05_led_control.md | errata 4: `output2.vcd` bit time fits 48 MHz, "not this board's 24 MHz" | this board is also 48 MHz, so the clock does not exclude it; the 12-byte bursts still do not match its PLS916H traffic | [decomp/src/system.c:237](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/system.c#L237) |
| 2026-12-16 | bd0053_v05_modes_and_peripherals.md | SYSCLK 24 MHz "confirmed on hardware" (no measurement recorded), TIM16 500 Hz, heater PWM 1 kHz, ms ticks from SysTick | SYSCLK 48 MHz (HSI × PLL), TIM16 1.001 ms, heater PWM 2 kHz, ms ticks from the TIM16 callback | [decomp/src/system.c:237](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/system.c#L237), [decomp/src/fire.c:70](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/fire.c#L70), [decomp/src/system.c:131](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/system.c#L131) |
| 2026-12-16 | bd0053_v05_modes_and_peripherals.md | MODE 2 = charging | MODE 2 = timed notify screen; charging is handled in idle | [decomp/src/modes.c:30](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/modes.c#L30) |
