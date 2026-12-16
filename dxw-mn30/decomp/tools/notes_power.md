# Power module: coils, coil check, PWM, button, draw sensor

Source: `src/power.c`, `include/power.h`. Tests: `tools/equiv.py src/power.c` (random state) and
`tools/power_cov.py` (scripted pin sequences and ADC values for paths random state cannot reach).
All facts below come from the readable code. Hidden-region functions are described only from
their call sites.

## Pins

| Coil | Gate (out) | Sense (in / ADC) | Select bit in `0x7F9` | Fault bit in `0x7FA` |
|---|---|---|---|---|
| coil 0 | **PA6** | PA5 / ADC_IN5 | bit 0 | bit 0 (0x01) |
| coil 1 | **PA3** | PA4 / ADC_IN4 | bit 1 | bit 1 (0x02) |
| coil 2 | **PA1** | PA2 / ADC_IN2 | bit 2 | bit 2 (0x04) |

- **The gates are active LOW** (confirms the README). `BRR` (pin low) turns a coil on: the PWM
  ON phase and the check pulses both use it. `BSRR` (pin high) turns it off: "all off"
  (`fn_08004138`) and the PWM OFF phase use it.
- **Each sense pin is the coil's output node and also its ADC channel.** The pin number equals
  the channel: PA2 = IN2, PA4 = IN4, PA5 = IN5.
  - With the gate on and a healthy output, it reads HIGH.
  - LOW with the gate on means the output is pulled to ground, so the output is shorted.
  - The firmware switches it at run time between input, input with pull-up, and analog.
  - Its 12 tiny helpers are `fn_080045dc`..`fn_080046d2`.
  - Likely circuit, an inference: a high-side P-MOSFET per coil, with the sense pin on the drain or
    coil side.
- **PF2, the button**, is active low. **PF3, the draw sensor**, is active high.
- **PB1** is driven HIGH by the draw-sensor routine when `0xE2` is set (see below). It is pulled
  LOW (`BRR`) in the main loop at `0x080051D6` just before the hidden call `0x08000B40`, when
  the `0xE1` counter reaches 40 and no puff is requested.
  - It may be a wake or power-hold line for an external part. **Unconfirmed.**
- **PB0** is set HIGH by `fn_0800301c` and LOW by `fn_08003028` (when `0x135 <= 1`). Neither
  function is in this module; they are display or LED side.
- **PF1** is read in the main loop (`0x0800496C`).
  - When it is high, the firmware measures VREFINT, sets a flag once VDD >= 3200 mV, and
    calls `fn_080045a0`.
  - The sleep loop (`fn_080031fc`) also reads it as a wake condition.
  - Most likely a charger or USB-present input. Not proven.

## Coil check: `fn_08002928` (coil 1), `fn_08002a6c` (coil 2), `fn_08002bb0` (coil 0)

The three functions are the same code with different pins and RAM. The C version uses one routine,
`coil_check()`, driven by a table. The steps:

1. `delay_ms(n)` with n = 10 / 10 / 5. Set the sense pin to input.
2. Gate ON (low), `delay_us(35)`, then read the sense pin.
   - **LOW → output short.** Gate off, all coils off (`fn_08004138`), error indication
     (`fn_08003b24`), result **5**, fault bit set.
3. Gate OFF, sense pull-up ON, `delay_us(40)`, then read the sense pin.
   - **Still HIGH → nothing pulls the node down → no coil (open).** Result **30**, fault bit
     set, pull-up removed.
4. Coil present: pull-up off, gate ON, `delay_us(40)`, sense pin to analog, clear the coil's
   "on" flag (`0xF2/0xF3/0xF4`).
   - `raw12 = adc(12)` (VREFINT), stored at `0x104`.
   - `VDD_mV = 4914000 / raw12`, stored at `0xDE`. 4914000 = 1200 mV × 4095.
   - `raw = adc(sense ch)`, stored at `0xCA`.
   - `sense_mV = raw × 1200 / raw12`, stored per coil: coil 0 `0xC6`, coil 1 `0xC8`, coil 2 `0x114`.
   - Gate OFF.
   - `ratio = sense_mV × 1000 / VDD_mV` (per mille), stored at `0x138`.
   - **ratio ≤ 935 (≤ 93.5 % of the supply on the coil node) → result 5 (fault)**. Otherwise
     **10 (OK)**.
   - So 5 also covers "load too heavy / resistance too low": more than 6.5 % of the supply is
     lost across the switch and the cell.

Result codes are stored per coil: coil 0 `0xFC`, coil 1 `0x107`, coil 2 `0x110`. 5 = short or too
low a resistance, 30 = open (no coil), 10 = OK.

The main loop runs the check for every coil selected in `0x7F9`. It then refuses to fire, calling
`fn_08003b24`, if a selected coil's target voltage (below) is 0 or its result is ≥ 30.

The check measures no absolute resistance in ohms. The decision is the ratio threshold alone.

## ADC and maths

- **VREFINT (ch 12)** gives the supply: `VDD_mV = 4914000 / raw12`.
  - There is no battery divider. The MCU runs straight from the cell.
  - The main loop keeps another copy at `0xD8` using the same formula.
- **Sense voltage during firing** (main loop, hidden ADC entry `0x08000CF8`):
  `mV = (raw − 55) × 1200 / raw12`. This is the same as the check, with a 55-count offset.
- **Duty from target**, in `fn_08003e04` / `fn_08003e48` / `fn_08003e8c`:
  `duty% = target_mV × 100 / measured_mV`, truncated to a byte, then clamped to **50..100**.
  - Targets (u16): coil 0 `0xFE`, coil 1 `0x108`, coil 2 `0x112`.
  - Measured values: coil 0 `0xC6`, coil 1 `0xC8`, coil 2 `0x114`.
  - Duty: coil 0 `0xF9`, coil 1 `0x10B`, coil 2 `0x117`.
  - This approximates a constant average output voltage: duty × V_coil ≈ target.
- **Battery percent** is not computed in these functions. The VDD thresholds the main loop uses are
  listed below.

## Firing / PWM

- The PWM is a **software PWM on the gate pins**, not a timer output.
- The TIM1 (0x40012C00) update callback (`fn_08002360`, system module) runs on every update.
  While `g_firing` (`0xF6`) is set, it runs the PWM tick for each coil selected in `0x7F9`:
  - bit 0 → `fn_08004000` (PA6);
  - bit 1 → `fn_08003ed0` (PA3);
  - bit 2 → `fn_08003f68` (PA1).
- **Each tick:**
  - `cnt++`.
  - If `cnt ≤ latched_duty`: gate ON. During the first 5 ON ticks of a period a sub-counter
    runs; after 5 the "measure" flag (`0xFA/0x10C/0x118`) goes to 1. The main loop then samples
    the coil voltage and recomputes the duty.
  - Otherwise: gate OFF, the "on" flag and the measure flag are cleared.
  - When `cnt` reaches 100: `cnt = 0`, latch the new duty.
- **So: a 100-tick period, a 1 % duty step, and the duty updated once per period.** The TIM1
  rate (and so the PWM frequency) is set in the system module's TIM init struct and was not
  resolved here.
- **Start of a puff** (`fn_08004098`): all three channels are reset to **95 %** duty and the
  firing flag is set.
- **TIM14** (0x40002000) update, in the same callback: the short watchdog. While firing, for
  each coil whose "on" flag (`0xF2/0xF3/0xF4`) is 1, a LOW sense pin triggers all of these:
  - all coils off;
  - its fault bit set in `0x7FA`;
  - `0xF5 = 10`;
  - result = 5.
- Every 2nd TIM1 update the callback also runs `fn_080032cc` and the draw-sensor routine
  `fn_08002d0c`.
- TIM3 (0x40000400) appears only in the generic HAL TIM base-config code, not in this module.

## Cut-offs (main loop, `fn_0800493a`; not ported here, noted for context)

| Condition | Action |
|---|---|
| idle, `VDD (0xD8) < 3180 mV` (0xC6C) | `fn_08002cf4` (low-battery indication), no fire |
| firing, `VDD ≤ 2550 mV` (0x9F6), checked at each measure | all off, `0xF5 = 0`, `fn_08002cf4` |
| firing, `0xED == 80` (0x50) | **puff time limit**: all off, `0xD2 = 1`, indication `hid 0x08000A58(0x10)`, `0x7FA = 1` |
| short (check or TIM14 watch) | all off, result 5, fault bit, error indication `fn_08003b24` |
| no coil | result 30, fault bit; firing refused |

The tick rate of the `0xED` counter is not resolved, so the puff limit is not known in seconds.

## Button (PF2): `fn_080024b4` debounce, `fn_080025b8` hold

The debounce is called every main-loop pass while not firing (`0xF6 == 0`).

- **Level change** against `0x128` (the last level): store the new level, then `delay_ms(2)`.
- **Same level after the wait** (stable):
  - Hold counter `0x12C = 0`.
  - **Press**: `0x129 = 1`. Click counter `0x12A++`. The first click also clears the click-window
    timer `0x12B`. `0x12F = 0`.
  - **Release**: `0x129 = 0`. If the press was not a hold (`0x12D != 1`): `0x12E = 1`
    (release event) and `0x12F = 0`. Then `0x12D = 0`.
- **Level changed again during the wait** (bounce): re-read the pin into `0x128`.

`fn_080025b8` runs on every 10th main-loop pass. While the button is pressed, `0x12C` counts
(saturating at 100). At **28** the press becomes a **hold** (`0x12D = 1`) and toggles `0x11F`:

- 0 → 1: `0x11E = 1`, indicators reset (`fn_08004770`), indication `hid 0x080009E8(0x10)`,
  `fn_08003c60`, display bytes `0x177..0x179` cleared.
- 1 → 0: `0x11E = 0`, `fn_08003b94`.

Both directions reset the coil selection `0x7F9 = 1` and clear `0x7F4/0x7F5`, then clear
`0x11C/0x11D/0x135`. `0x11F` is most likely the power or lock state.

**Click gestures** are handled in the main loop, so they are context only:

- `0x12B` counts loop ticks, and at **35** the click count is dropped.
- After a release (`0x12E`), `0x12F` counts to **3**, then the click count is evaluated.
- Branches exist for 1, 2 and 3 clicks (`0x12A == 1/2/3`). 3 clicks, for example, calls
  `fn_08003b50`.
- Which coil mode each count selects is in the main/display modules.

## Draw sensor (PF3): `fn_08002d0c`

The routine runs every 2nd TIM1 update. It keeps two saturating counters (cap 250):

- `0x160`: ticks with PF3 high (drawing);
- `0x15F`: ticks with PF3 low.

Each one resets the other.

- **50 low ticks → release.** `fn_08005850` clears the puff request `0xEB`, `0x160` and `0xEF`.
- **50 high ticks** with no pending indication (`0xF0 == 0`, `0xEF == 0`):
  - If `0xE2 == 0`: puff request `0xEB = 2`, if not already set.
  - If `0xE2 != 0`: PB1 HIGH, `0xE1 = 0`. After **200** high ticks the request is raised and
    `0xE2..0xE4` are cleared. This looks like a longer draw needed to wake from a sleep or
    lock state.

## Hidden entry points used here (from the call sites)

| Addr | Use |
|---|---|
| `0x080013D4` | 1 arg: 2 (between two button reads), 10/10/5 (before a coil check), 10 (init) → **delay in ms** (inferred from use) |
| `0x08000718` | 1 arg: 35, 40 (coil check), 15 (firing) → **short delay, µs** (inferred) |
| `0x08000C40` | 1 arg, a channel number (12 = VREFINT, 2/4/5 = sense pins). r0 is stored as u16 and used as a 12-bit raw value → **ADC read** |
| `0x08000CF8` | the same arguments and use as 0x08000C40, called only during firing (a second ADC read variant: averaged or faster, unknown) |
| `0x08000120` | `__aeabi_uidiv` |
| `0x080009E8` | 1 arg code (0x10 low battery / power-on, 4 in main). Called right after `fn_08004770` (indicator reset) → **start an indication / animation** |
| `0x08000A58` | 1 arg code (0x10 on error and puff timeout), after `fn_08004770` → **start an indication** (another kind) |

## Open questions

- The TIM1 and TIM14 update rates, and so the PWM frequency, the puff limit in seconds and the
  draw debounce in ms.
- What PB1, PB0 and PF1 connect to.
- What `0xE2` means (the long-draw wake path).
- How the main loop maps click counts to coil modes.
