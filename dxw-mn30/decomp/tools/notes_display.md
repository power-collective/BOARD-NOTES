# Display module: the charlieplexed LED display (DXW-MN30)

Everything here comes from the readable code (`src/fw.S`, ported in `src/display.c`). The
SDK-protected region was not read or reconstructed.

## Summary

- **9 pins, not 4.** The display is charlieplexed on **PB8, PB6, PB5, PB4, PB3, PA15, PA11, PA9, PA8**.
  The README found only the four GPIOA pins. The GPIOB literals at `0x080026A4`+, which the README
  attributes to "PB0/PB1 outputs", belong to the PB3–PB8 display helpers. PB0/PB1 are not touched here.
- **68 discrete LEDs/segments.** There are 9 cathode rows with up to 8 anodes each, and 4 of the 72
  pin pairs are unused.
- **No 7-segment digits.** The scan has no font lookup. Every LED comes from a per-group bit mask or
  from a 0–100 level byte that picks one LED of a 5-LED bar.
- **The "font" is unused.** No readable instruction reads `0x20000163..0x2000016C`: no literal points
  there, and no base+offset access reaches it (checked for every base in `0x20000140..0x20000190`).
  - The bytes `3f 06 5b 4f 66 6d 7d 07 7f 6f` do sit inside the compressed `.data` initialiser at
    `0x08005A7C..0x08005A9B`. The region table at `0x08005A5C` gives: source `0x08005A7C`,
    destination `0x20000000`, length `0x19C`, routine `0x080001B4`.
  - That routine is hidden, so the RAM address they land at cannot be checked from readable code.
    Either way, nothing uses them: this is dead data.
- **`0x2000016D` and `0x20000177` are not table bases.** They are plain byte variables, always
  accessed as `ldrb/strb [rX]` at offset 0:
  - `0x2000016D` is the display state.
  - `0x20000177` is one 5-LED group.

## Pin primitives (fn_08002688..fn_08002906)

Each display pin has three helpers:
- `mode_out`: MODER bits = 01, done as two separate read-modify-writes, clear then set.
- `hi` = mode_out, then BSRR. The pin is an **anode**.
- `lo` = mode_out, then BRR. The pin is a **cathode**.

The idle state is **analog / high-Z with the output latch at 1**. `fn_08003aec` sets this: GPIOB
MODER |= `0x33FC0`, GPIOA MODER |= `0xC0CF0000`, then GPIOA BSRR = `0x8B00` and GPIOB BSRR = `0x178`.

| pin  | mode_out | hi (anode) | lo (cathode) |
|------|----------|------------|--------------|
| PB8  | 08002688 | 080026a8 | 080026bc |
| PB6  | 080026d0 | 080026f4 | 08002708 |
| PB5  | 0800271c | 08002740 | 08002754 |
| PB4  | 08002768 | 0800278c | 080027a0 |
| PB3  | 080027b4 | 080027d4 | 080027e8 |
| PA15 | 080027fc | 0800281c | 0800282e |
| PA11 | 08002840 | 08002864 | 08002876 |
| PA9  | 08002888 | 080028ac | 080028be |
| PA8  | 080028d0 | 080028f4 | 08002906 |

The stock code gets two of these constants in a roundabout way:
- PB8 mode bit: `0x50000400 << 6` = `1 << 16`.
- PA15 mode bit: `0x50000000 << 2` = `1 << 30`.

## The LED map: (high pin, low pin) → RAM bit

**Rule found in the code.** For a cathode c, the anodes are the other 8 pins in the fixed order
**PB8 PB6 PB5 PB4 PB3 PA15 PA11 PA9 PA8**, numbered slot 0..7. The scan always drives the anodes
in increasing slot order. `src/display.c` drives a row mask through this rule (`anodes()`).

**Table conventions:**
- Each cell names what lights the LED on (anode = column, cathode = row).
- `name.bN` means bit N of that RAM byte, when the bars are in raw-mask mode (`0x2000018A == 1`).
- `name` alone is a flag byte (any non-zero value).
- `L=` gives the level range that selects this LED in **level mode** (`0x2000018A != 1`).
- `—` means the pin pair is not used.

| cathode ↓ / anode → | PB8 | PB6 | PB5 | PB4 | PB3 | PA15 | PA11 | PA9 | PA8 |
|---|---|---|---|---|---|---|---|---|---|
| **PB8** (steps 0–2) | × | 17a.b0 | 17a.b1 | 17a.b2 | 17a.b3 | 17a.b4 | 17a.b5 | 17a.b6 | — |
| **PB6** (step 3) | 17b.b0 L=0 | × | 17b.b1 L=1–25 | 17b.b2 L=26–50 | 17b.b3 L=51–75 | 17b.b4 L>75 | 17c | 17c | 17c |
| **PB5** (steps 4, 5) | 182.b0 | 182.b1 | × | 182.b2 | 182.b3 | 182.b4 | 184 | 184 | — |
| **PB4** (steps 7, 8) | 17d.b0 | 17d.b1 | 17d.b2 | × | 17d.b3 | 17d.b4 | 17f | 17f | — |
| **PB3** (step 6) | 183.b0 L=0 | 183.b1 L=1–25 | 183.b2 L=26–50 | 183.b3 L=51–75 | × | 183.b4 L>75 | 17e.b0 L2=0 | 17e.b1 L2=1–25 | — |
| **PA15** (step 9) | 17e.b2 L2=26–50 | 17e.b3 L2=51–75 | 17e.b4 L2>75 | 178.b0 B≤10 | 178.b1 B=11–25 | × | 178.b2 B=26–50 | 178.b3 B=51–75 | 178.b4 B>75 |
| **PA11** (steps 10, 11) | 177.b0 | 177.b1 | 177.b2 | 177.b3 | 177.b4 | 179 | × | 179 | 179 |
| **PA9** (step 12) | 185 | 185 | 185 | 185 | 186 & F5=0 | 186 & F5=1 | 186 & F5=2 | × | 186 & F5=3 |
| **PA8** (step 13) | 180 | 180 | 180 | 180 | 181 & F4=0 | 181 & F4=1 | 181 & F4=2 | 181 & F4=3 | × |

Abbreviations: `17a` = `0x2000017A`, and so on. The levels behind `L`, `L2`, `B`, `F4` and `F5`:

| abbreviation | RAM byte | shown by |
|---|---|---|
| L  | `0x200007F6` | bar `17b` |
| L2 | `0x200007F7` | bar `17e` |
| (bar 3 level) | `0x200007F8` | bar `183` (same L thresholds) |
| B  | `0x200000DA` | bar `178` |
| F4 | `0x200007F4` | selector `181` |
| F5 | `0x200007F5` | selector `186` |

Unused pairs (anode → cathode): PA8→PB8, PA8→PB5, PA8→PB4, PA8→PB3.

**Level mode lights exactly one LED of a bar.** The thresholds are:
- ≤0 (or ≤10 for B), ≤25, ≤50, ≤75, else.
- A bar's byte only gates the bar: any value in its bit range enables it.
- The split bar `17e` is gated per row: bits 0–1 for the PB3 row (levels ≤25), bits 2–4 for the PA15
  row (levels >25).
- The selectors `181`/`186` light none of the four LEDs when F4/F5 > 3.

### The LED groups, by function

The meaning of each group comes from how the main loop pairs them: blink requests, the per-channel
fault bits in `0x200007FA`, and the levels.

| group | LEDs | what it shows |
|---|---|---|
| **Channel 1** (output PA6, sense PA5): `17a`(7) + `17c`(3) + bar `17b`(5) | 15 | icon + level `0x200007F6`; blinks on fault bit `0x7FA.0` |
| **Channel 2** (output PA3, sense PA4): `17d`(5) + `17f`(2) + bar `17e`(5) | 12 | icon + level `0x200007F7`; fault bit `0x7FA.1` |
| **Channel 3** (output PA1, sense PA2): `182`(5) + `184`(2) + bar `183`(5) | 12 | icon + level `0x200007F8`; fault bit `0x7FA.2` |
| **Battery**: `177`(5) + bar `178`(5) + `179`(3) | 13 | level `0x200000DA` (thresholds 10/25/50/75) |
| **Selector A**: `180`(4 fixed) + `181`(1 of 4 by `0x200007F4`) | 8 | channel-2 setting 0..3 |
| **Selector B**: `185`(4 fixed) + `186`(1 of 4 by `0x200007F5`) | 8 | channel-3 setting 0..3 |

How the main loop pairs channels with outputs:
- `0x200007F9` bit0/1/2 enables `fn_08002bb0` / `fn_08002928` / `fn_08002a6c`. Those drive PA6 / PA3 / PA1,
  as the README's drive sites `0x08002BBC` / `0x08002934` / `0x08002A78` show.
- The TIM14 half of `fn_08002360` sets `0x200007FA` bit0/1/2 when sense pin PA5 / PA4 / PA2 reads low
  during firing.

How the selectors change:
- One click (`0x2000012A == 1`) steps `0x200007F5` (wrapping 4 → 0, and 0 clears channel-3 enable).
- Two clicks step `0x200007F4` in the same way for channel 2.
- Both selectors are also shown as the two WS2812 bars (`fn_08002f18`).

The physical artwork (which LED is which part of an icon) cannot be learned from the code. It needs
the board in front of a camera.

### Level bytes

`0x200007F6/7/8` live in the no-init RAM block at `0x200007F0+`:
- That block survives a warm reset and is guarded by magic `0x5555AAAA` at `0x200007F0`.
- The main loop sets these three bytes to 100 on a cold boot. **No readable code writes them
  otherwise.** The writer must be in the hidden region, or nothing writes them.
- When a level reads 0, the display blinks that bar (see `0x2000018B`), so 0 means "empty".

`0x200000DA` (the battery bar):
- It is 0xBC at boot, which reads as "not measured yet". `fn_08004184` reacts to that value.
- `fn_08002cf4` writes 0 to it just before switching everything off.

## The scan (fn_080032cc)

Each call does the following:
1. Blank all 9 pins (`fn_08003aec`).
2. If `0x20000135 > 1`, return. The display is suppressed (lock).
3. Light row `step = 0x20000161`, using the LED map above.
4. Increment the step.

Step behaviour:
- Step 13 resets to 0.
- Steps ≥14 do nothing and do not advance. Only display-off (`fn_0800452c`) resets them.
- If `0x20000162 == 0` (display disabled), step 0 returns without advancing. The scan parks there,
  dark.
- An empty row still uses its step, so every row gets the same time slot.

Scan order (14 steps per frame):

| step | cathode | anodes from |
|---|---|---|
| 0 | PB8 | `17a` bits 0–1 |
| 1 | PB8 | `17a` bits 2–3 |
| 2 | PB8 | `17a` bits 4–6 |
| 3 | PB6 | bar `17b`, then `17c` |
| 4 | PB5 | `182` bits 0–3 |
| 5 | PB5 | `182` bit 4, then `184` |
| 6 | PB3 | bar `183`, then `17e` bits 0–1 |
| 7 | PB4 | `17d` bits 0–2 |
| 8 | PB4 | `17d` bits 3–4, then `17f` |
| 9 | PA15 | `17e` bits 2–4, then bar `178` |
| 10 | PA11 | `177` |
| 11 | PA11 | `179` |
| 12 | PA9 | selector `186`, **then** `185` |
| 13 | PA8 | selector `181`, **then** `180` |

Steps 12 and 13 drive the selector LED before the fixed four, against the slot order; the C mirrors
this. At most 4 anodes share a cathode in one step: the rows are split to limit the current through
the cathode pin.

### Refresh rate

The scan is called from two places:
- **`fn_08002360`, the HAL timer-period callback, TIM1 instance.** It increments `0x200000CF` every
  TIM1 update and calls the scan when that counter reaches 2. That is **one scan step per 2 TIM1
  updates**, which gives:
  - frame = 14 steps = **28 TIM1 updates**;
  - each LED's duty ≤ 1/14.
- **`fn_0800305c`, the WS2812 transmit, once after LED 4.** This keeps the multiplex moving during
  the transmit, which runs with interrupts off. It adds one extra step per transmit.

The same callback counts `0x200000CC`. The main loop runs one "main tick" when that counter reaches
100, so **1 main tick = 100 TIM1 updates = 50 scan steps ≈ 3.6 frames**.

**The absolute TIM1 rate is not in the readable code.** `fn_08003d58` (TIM_Base_SetConfig) copies the
prescaler and period from the HAL handle at `0x200001B8`. That handle's Init fields are filled
outside the readable code. Reading TIM1 PSC/ARR (`0x40012C28` / `0x40012C2C`) on the live board
would settle it.

Example: *if* TIM1 updated every 100 µs, then:
- a frame would take 2.8 ms (357 Hz);
- a main tick would be 10 ms.

This rate is an assumption, not a finding.

## Display states (`0x2000016D`) and their timing

Each state sets a timeout `0x2000016F` and counts ticks in `0x2000016E`. These functions run them:

| function | runs | handles |
|---|---|---|
| `fn_08004184` | every 10 main ticks (counter `0x200000CD`) | states 1 and 5 |
| `fn_080044e4` | every 5 main ticks (counter `0x200000CE`) | state 3 |
| `fn_080045a0` | every main tick while `0x2000013C == 0` (power-on) | power-on sequence |

| state | entered by | shows | ends |
|---|---|---|---|
| 0 | `fn_0800452c` (display off) | nothing; scan parked (enable = 0) | – |
| 1 "levels" | `fn_08003b50` | All icons and selectors on. The 4 bars in level mode (one LED each). WS2812 bars = selectors. | After `0x16F` slow ticks: 100 (main loop sets 100 or 50, so 1000 / 500 main ticks). |
| 2 "firing" | main loop (`0x08005484`) | All icons on, bars in level mode. WS2812 colour sweep runs (`fn_08003000`). Starts the "low" blink if a level is 0 or battery ≤ 10. | By the main loop / LED sweep. When the main loop flags the end (`0x2000018D = 1`), the end of the sweep (`fn_08004394`) calls `fn_08003bf0(200)` and enters state 3. |
| 3 "status" | `fn_08003bf0(t)` | Same as state 1 without the WS2812 bars. "Low" blink if a level is 0 or battery ≤ 10. | After `t` ticks of 5 main ticks (t = 200 → 1000 main ticks). |
| 5 "power-on animation" | `fn_08003b94` | Everything on except the 4 bars. A one-LED runner sweeps the bars in raw-mask mode (details below). | `0x16F` = 100 slow ticks (1000 main ticks). Cut short by `fn_080045a0` at main tick 720. |

### Power-on animation (state 5)

Each slow tick, with the bars in raw-mask mode:
- The battery bar `178` runner shifts left: 1, 2, 4, 8, 16, then holds. Bars `17e` and `183` copy it.
- Bar `17b` runs its own runner.
- When `17b` passes the end (value 32), one sweep is counted (`0x20000171`) and all four bars restart
  from 0. After 3 sweeps, all four bars are set to `0x10` (top LED).

At tick `timeout − 70` (tick 30):
- Raw mode switches off (`0x2000018A = 0`), so the bars show their real levels.
- If the battery byte still reads 0xBC, the hidden pair `0x08000750` / `0x08000778` is called.

### Power-on sequence (fn_080045a0)

It counts main ticks in u16 `0x2000013E`:
- At tick 6, it starts state 5.
- At tick 720, it sets `0x2000013C = 1` and switches the display and LEDs off.

### Battery-row blink start (end of fn_08004184)

The blink starts only when all of these hold:
- the state is 0;
- `0x200000D2 == 0`;
- the WS2812 sweep is not running (`0x20000140 != 6`);
- none of the blink requests `0x187/0x188/0x189` is set;
- `0x200000E2 == 1`.

Then:
- If `0x200000E3 != 0` and `0x200000E4 == 0`, it switches everything off.
- Otherwise it decrements `0x200000E4` (if non-zero) and sets up the blink:
  - `177 = 0x1F`;
  - blink request `0x176 = 1`, 20 toggles, half-period 10;
  - enable the display.

The flags `0xE2/E3/E4` belong to `fn_08002d0c` and the main loop. `0xE2` is plausibly "external
power present", which would make this the charging animation. That reading is unverified.

## Blinking (main loop, every 5 main ticks)

Mechanism:
- If any blink request is set, `0x20000173` counts up to `0x20000174`.
- Each time it gets there, one toggle happens and `0x20000172` (toggles left) counts down.
- **Half-period = 5 × `0x174` main ticks.** That is 25 main ticks after `fn_08003120` (`0x174 = 5`),
  or 50 for the battery-row blink.

| request byte | toggles | at the end |
|---|---|---|
| `0x176` | `178` (0x1F) + `179` | display off when count = 0 |
| `0x187` | `177` + `178` + `179` | display off |
| `0x188` | the icon groups of each channel whose `0x7FA` fault bit is set | display off, `0x7FA = 0` |
| `0x189` | `181` (if `0x2000011C == 2`) or `186` (if `== 3`), and refreshes the WS2812 bars | `fn_08003b50` (state 1, 50 slow ticks) |
| `0x18B` | each bar whose level is 0, and the battery bar if ≤ 10 | display off |

No readable code sets `0x187`, `0x188` or `0x189` to 1. They are only tested and cleared. The main
loop's button handler sets the blink count `0x172 = 20` together with `0x2000011C = 2/3`.

## Other routines

- `fn_08003120`: clears `0x20000172..0x2000018B` (all groups, blink requests, raw flag), then sets
  `0x174 = 5`.
- `fn_08003c60`: lamp test. Sets every group to its full mask (`17a = 0x7F`, the 5-LED groups
  `0x1F`, flags 1) and `0x175 = 0`.
- `fn_0800452c`: display off.
  - Clears the groups (`fn_08003120`), the state machine (`161 162 16D–171 18D`) and `0xD2`, `0x14B`.
  - Blanks the pins.
  - If `0x20000135 == 1`, sets it to 2. That locks the scan to blank-only. The main loop toggles
    `0x135` on a triple click (`0x12A == 3`), so this is the button "display/child lock".

Write-only bytes: `0x20000170` and `0x20000175` (never read by readable code); `0x2000018C` (main only).

## Register-preservation note

Stock `fn_08003bf0` keeps its argument in **r2** across the calls to `fn_0800452c` and `fn_08003c60`.
It relies on those two (and `fn_08003120`, `fn_08003aec`) not touching r2. Keep these functions
together: all C, or all asm. No other stock caller of a display function relies on r1–r3 surviving
the call (checked at every call site).

## Consistency with the live capture (README)

- **GPIOB:** `MODER = 0x0003FFF5` has PB3–PB8 = 11 (analog), which is the blanked state.
- **README state v2** (PA8, PA9, PA11 high, PA15 low): this is step 9 with `178` bits 2–4. GPIOB was
  not sampled.
- **README state v3** (PA9 high, PA15 low): step 9 with one battery-bar LED, as level mode shows for
  a battery level of 51–75.
- **README state v1** (PA11 low only): step 10 or 11, whose anodes are on GPIOB or PA15/PA8.

## Open questions

- The absolute TIM1 update rate (needs PSC/ARR read live).
- The physical layout and meaning of each LED (needs a camera).
- Who writes `0x200007F6/7/8`, `0x200000DA`, `0x187`, `0x188` and `0x189` (not readable code).
- The meaning of `0x200000E2/E3/E4` (the battery-row blink conditions).
