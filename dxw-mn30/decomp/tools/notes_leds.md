# LEDs module: the addressable RGB chain on PA7

Port: `src/leds.c` and `include/leds.h`. All 15 functions are in C, and all pass `tools/equiv.py` (2000 trials each).
`tools/leds_cov.py` runs a cycle model and compares the PA7 waveform of the stock build with the C build.

Everything below comes from the readable code. Where a statement depends on hardware nobody has
measured, it is marked *(inferred)*.

## Hardware

- **PA7 is the data line.** It is driven only through the IOPORT: `GPIOA BSRR` at `0x50000018`
  sets it and `GPIOA BRR` at `0x50000028` clears it, both with the value `0x80`.
  No other code touches PA7.
- **The chain has 8 LEDs.** Each LED gets **24 wire bits**: 3 wire bytes, one byte per channel.
- **The clock is 24 MHz**, and flash is assumed to run with 0 wait states.
  - Stores to the IOPORT take 1 cycle on the Cortex-M0+. All cycle counts below assume this.
  - If stores took 2 cycles, every high time and every low time would be 1 cycle longer.
    The 2026-09 README figures of 333 and 708 ns (since corrected) assumed 2-cycle stores.
- **PB0** is written only by this module:
  - `fn_0800301c` sets it high with `GPIOB BSRR` (`0x50000418`) = 1.
  - `fn_08003028` sets it low with `GPIOB BRR` (`0x50000428`) = 1.
  - See the [PB0 section](#pb0).

## Wire protocol

The encoding is WS2812-type: one NOP-timed call sends one bit, and the high time carries the bit value.
The times in the table are the intervals between the two GPIO stores, from the cycle model.

| | cycles | ns @ 24 MHz | WS2812B spec |
|---|---|---|---|
| T0H, `fn_080030cc` (3 NOPs high) | 7 | 292 | 400 ± 150 ✓ |
| T1H, `fn_080030f0` (12 NOPs high) | 16 | 667 | 800 ± 150 ✓ |
| T0L inside a byte (6 NOP tail + `bx` + `bl` + 3 setup) | 15 | 625 | 850 ± 150 (short; WS2812s tolerate it) |
| T1L inside a byte (2 NOP tail …) | 11 | 458 | 450 ± 150 ✓ |
| Bit period, 0 / 1 | 22 / 27 | 917 / 1125 | |
| Low between the wire bytes of one LED, and between LEDs (`ws_tx_byte` return, `delay(5)` = 44 cycles, loop) | stock 91–120, C 93–109 | 3.8–5.0 µs | < 50 µs, so no latch |
| Low after LED 4, the display step `fn_080032cc` | stock 165–449 (60 random states), +hidden calls | 7–19 µs + hidden time | must stay < 50 µs |
| Whole frame | ~6500–7000 | ~270–290 µs | |

- **Bit order.** The first wire bit is the first call, and a WS2812 reads each byte MSB first.
- **Reset and latch.** The frame has no explicit reset gap. PA7 is left low after the last bit, and
  the LEDs latch on that idle low. The next frame comes at least one main-loop slow tick later.
  The longest low inside a frame is the display step after LED 4: 7–19 µs in readable code, plus
  any time spent in hidden calls, which the model cannot see. That is below the 50 µs WS2812
  reset, as far as can be measured here.
- **Interrupts.** Every caller sends the frame with interrupts off: `cpsid i`, then `fn_0800305c`, then `cpsie i`.

### Wire bytes

`fn_080058c4` (`ws_tx_byte`) is called with only three values by `fn_0800305c`.
Each value is a hand-unrolled run of calls.

| arg | calls = wire bits | byte value read MSB first |
|---|---|---|
| `0x00` | 00000000 | `0x00`, off |
| `0xFF` | 00011011 | **`0x1B` = 27/255 ≈ 10.6 %**, the "on" level |
| `0xD0` | 00001011 | **`0x0B` = 11/255 ≈ 4.3 %** |
| `0xC0` (never used) | 00000011 | `0x03` |
| `0x48` (never used) | 00010010 | `0x12` |
| anything else (never used) | bit 0 first, through `fn_080058b0` | bit-reversed |

**README correction: "0xFF → 0xD8".** The README says `0xFF` comes out as `0xD8`, and reads that
as LSB-first output. That reading is wrong. The constants are named for their meaning: `0xFF`
means "on" and `0xD0` means "dim". The pattern that actually goes on the wire, read MSB first the
way a WS2812 reads it, is the dimmed level `0x1B`. Only the generic path, which nothing reaches,
sends bit 0 first.

## Colour codes, `g_led_codes` at `0x2000014C`

The buffer is 8 bytes, one per LED. **The README is right that RAM holds a 3-bit code per LED, but
each code is expanded to 24 wire bits.** `fn_0800305c` loops over LEDs 0..7 and, for each LED,
over k = 0..2. It sends one wire byte per k:

- if bit k of the code is clear, it sends `0x00`;
- if bit k is set, it sends `0xFF`, with two exceptions for code 7: when k = 2 it sends `0xD0`, and when k = 0 it sends `0x00`.

Only bits 0..2 count. For example, code `0x0F` behaves like a 7 that is not special: it sends
`0xFF 0xFF 0xFF`.

The wire bytes, decoded by `tools/leds_cov.py`, are below. WS2812B parts take their bytes in
G, R, B order. If the part is an RGB-order clone, read the last column instead.

| code | wire bytes 0 / 1 / 2 | GRB order (WS2812B) | if RGB order |
|---|---|---|---|
| 0 | 00 00 00 | off | off |
| 1 | 1B 00 00 | green | red |
| 2 | 00 1B 00 | red | green |
| 3 | 1B 1B 00 | yellow (R+G) | yellow |
| 4 | 00 00 1B | blue | blue |
| 5 | 1B 00 1B | cyan (G+B) | magenta |
| 6 | 00 1B 1B | magenta (R+B) | cyan |
| 7 | 00 1B 0B | R 27 + B 11, a pinkish red/violet (not white) | G 27 + B 11, a teal |

All levels are low: about 10 % duty on the "on" channels.

**README correction: LEDs 0 and 4 in the live capture.** The capture `05 00 00 00 05 00 00 00` is
`leds_show_levels(0, 0)` with a bar colour of 5. It has nothing to do with the `led == 4` branch
in the transmit loop. That branch calls the display (charlieplex) refresh step `fn_080032cc`
partway through the frame, presumably so that the multiplexed display does not stall during the
~280 µs frame with interrupts off.

## Functions

| addr | proposed name | what it does |
|---|---|---|
| `08002ef0` | `leds_all_off` | Sets PB0 low, fills the codes with 0, sends a frame, then calls `leds_fx_reset`. |
| `08002f18` | `leds_show_levels(a, b)` | Clears the codes. If a ≤ 3, LEDs 4..4+a get the bar colour; if b ≤ 3, LEDs 0..b get it. The bar colour is `palette[5]` at `0x2000015C`. A level above 3 leaves that half dark. Then it sends a frame and calls `leds_fx_reset`. |
| `08003000` | `leds_sweep_start` | Calls `leds_all_off`, sets `g_led_mode` = 6 and sets the period to 10. |
| `0800301c` | `leds_pb0_set` | Sets PB0 high. The hidden region also calls it (boot trace). |
| `08003028` | `leds_pb0_clear` | Sets PB0 low, unless `0x20000135` > 1. |
| `08003040` | `leds_fill(from, to, val)` | Writes the codes from `from` to `to`, both signed. After the first step the index wraps as a byte, so `to` ≥ 255 never ends, exactly as in stock. |
| `0800305c` | `leds_tx_frame` | Sends the frame described above. |
| `080030cc` / `080030f0` | `ws_tx_bit0` / `ws_tx_bit1` | The NOP-timed bit primitives. |
| `0800451c` | `delay_loop(n)` | Busy-waits n × 7 + 9 cycles. Its only caller passes 5. |
| `08004394` | `leds_sweep_tick` | The effect, described below. |
| `08004770` | `leds_fx_stop` | Calls `leds_fx_reset`, sets the mode to 0, calls `fn_08003d00` (display module), clears `0x200000D2` and `0x2000014B`, sets the period to 10, and sets PB0 high. |
| `0800586c` | `leds_fx_reset` | Calls hidden `0x08000C00`, then zeroes `0x141`, `0x142`, `0x145`, `0x147`, `0x154`, `0x155` and `0x156`. |
| `080058b0` | `ws_tx_bit(b)` | Sends `b ? bit1 : bit0`. |
| `080058c4` | `ws_tx_byte(v)` | Sends one byte; see the wire-byte table. |

## The LED effect: `leds_sweep_tick`

There is one animation, a **colour sweep**. `leds_sweep_tick` runs once per main-loop "slow tick",
inside the main loop's slow block. That block runs once every 100 counts of `0x200000CC`, and
`0x200000CC` is incremented in the TIM1 period callback `fn_08002360`. The TIM1 rate is set outside
this module (system or main-loop agent), so the times below are in slow ticks.

**When it runs.** It does anything only while `g_led_mode` (`0x140`) is 6.

**One step every `g_led_fx_period` ticks (10).**
1. At phase 0, position 0, it clears all codes.
2. If the position is 0..3, it paints LED *pos* and LED *pos*+4 with `palette[phase]`.
   The palette is at `0x20000157` and holds 7 codes in `.data`.
3. In phase 6 it sets `0x154` = 1.
   Nothing else in the readable code reads `0x154`, and every LED routine clears it.
4. It sends the frame.
5. It increments the position. After position 4 the phase increments. Position 4 changes no LED;
   it only re-sends the frame and acts as a hold.

**Result.** Each of the 7 colours wipes over the previous one, in both halves of the chain at once,
in the order (0,4), (1,5), (2,6), (3,7).
- One colour takes 5 steps, which is 50 ticks.
- The whole sweep takes 350 ticks.

**After phase 6.** The tick counter is parked at 11. When it reaches 22, eleven ticks later, the
effect ends, and what happens next depends on state owned by other modules:

| condition | action |
|---|---|
| `0x2000018D` == 1 | `leds_fx_stop`, `leds_show_levels(g_level_a, g_level_b)`, then `fn_08003bf0(200)` |
| `0x2000016D` == 2 | The tick is set to 0, so the **sweep repeats** while `0x16D` stays 2. |
| `0x2000016D` == 5, or `0x2000013C` == 0 | `leds_fx_stop`, then show the levels |
| otherwise | `leds_fx_stop` |

The exact values in the palette come from the RW-data initialiser. That initialiser is
decompressed by hidden startup code, so the values were not decoded here; they can be read live
from RAM. `palette[5]` = 5 matches the README's live capture.

### What triggers it

These come from the callers. They are owned by other modules and should be confirmed there.

- **Sweep start, from a long button press.** `fn_080025b8` counts how long the button is held in
  `0x2000012C`. When the count reaches 28 ticks it toggles `0x2000011F`.
  - On the 1 → 0 transition it calls `fn_08003b94`. That function calls `leds_sweep_start` and
    sets `0x16D` = 5, so the sweep plays once and then shows the level bars.
  - On the 0 → 1 transition it calls `leds_fx_stop`, and the LEDs go off (see the [PB0 section](#pb0)).
- **Sweep start from the main loop, at `0x0800547a`.**
  - It runs after `fn_08004098` and `leds_fx_stop`, and only when `0x11E`, `0x11F`, `0xD2` and `0x14B` have their "idle" values.
  - It sets `0x16D` = 2, so the sweep loops until the main loop changes `0x16D`.
  - This is probably the draw/fire animation *(inferred)*.
- **Level bars.**
  - **Button presses change the levels.** At `0x08004ff0` and `0x08005056` the main loop increments
    `g_level_a` (`0x7F4`) or `g_level_b` (`0x7F5`) and wraps them after 3. It then shows the bars
    and calls hidden `0x08000A20(0x14)`.
  - **Other main-loop paths** at `0x08004b30` and `0x08004b60` (states 2 and 3) also show the bars.
  - **End of an activity.** `fn_08003b50` calls `leds_fx_stop` and then shows the bars.
  - **End of the sweep**, as in the table above.
  - The levels sit in RAM that is not zeroed (`0x200007F0`+), so they survive a warm reset.
- **Stop.** `leds_fx_stop` is called from:
  - `fn_080025b8` (long press);
  - `fn_08002cf4`;
  - `fn_08003b24`, a cut-off path that the main loop calls when a counter reaches 30 or more;
  - `fn_08003b50`;
  - `fn_08004184`, the end of a display state.
- **Charge and low battery.** No LED routine here is specific to charging or a low battery. Those
  states are probably shown on the charlieplex display, or through the callers above with other
  `0x16D` states. That is a question for the display and power agents.

## PB0

- **Writes.**
  - `leds_pb0_clear` sets PB0 low before every LED frame, unless `0x20000135` > 1.
  - `leds_pb0_set` sets PB0 high. It is called by `leds_fx_stop` and by the hidden region during boot.
- **Live state.** The live register dump shows PB0 as an output with pull-up and ODR = 1 at idle.
- **Inference: PB0 is an active-low enable for the LED chain's supply** (for example a P-FET on
  LED VDD) *(inferred)*.
  - No code path ever sends an all-off frame to end a display:
    - `leds_all_off` is called only by `leds_sweep_start`;
    - `leds_fx_stop` sends no frame, it only sets PB0 high;
    - the bars shown by `leds_show_levels` are never cleared by a frame.
  - So the LEDs can only go dark when PB0 is raised.
  - The `0x20000135` > 1 case would then send frames into an unpowered chain, which works as an LED-disable or stealth mode.
  - `fn_0800452c` changes `0x135` from 1 to 2. The long-press handler `fn_080025b8` clears it.
  - The display step `fn_080032cc` and the main loop also access `0x135`.
- **To confirm on hardware:** measure the LED VDD with PB0 high and with PB0 low.

## The hidden call

There is one hidden call: **`0x08000C00`**. It is called with no arguments, and its return value
is ignored. Its only caller is `leds_fx_reset`, which runs after every bar display, after
`leds_all_off`, and at every `leds_fx_stop`. Its purpose is not visible from the readable code.
The proposed name is `hid_leds_reset_hook`.

## How the C keeps the timing

- **`fn_080030cc`, `fn_080030f0` and `fn_0800451c` are C functions with the `naked` attribute.**
  - Their body is inline asm that reproduces the stock instruction sequence, including NOP
    `0xBF00`, emitted with `.inst.n` because gas would otherwise emit `mov r8,r8`.
  - Their cycle counts are therefore exactly stock.
  - The reason: the NOP count is the encoding, and compiling the delay loop with gcc would change its cycles.
- **`fn_080058c4` keeps the stock back-to-back `bl` runs for each constant.**
  - It is marked `optimize("no-crossjumping")`, so that gcc cannot merge the tails of the runs and put a branch between two bits.
  - The highs and lows inside a byte are therefore identical to stock: 7/16 cycles high, 15/11 cycles low.
  - `leds_cov.py` checks this bit by bit and reports `IDENTICAL`.
- **`fn_0800305c`** is a plain C loop.
  - The gap between bytes is 93–109 cycles, against 91–120 for stock, and the frame is ~0.8 % shorter.
  - The gap is far from the 50 µs latch threshold.
- **The generic path of `ws_tx_byte` became an 8-iteration loop.** This saves code but lengthens
  the low between bits there from 28–30 cycles to 32–38. Nothing reaches this path.
- **Code size.** The C is 1046 bytes against 1316 bytes of stock slots. All of it fits in the
  freed slot holes, so none goes in the tail.

## Answered live (2026-12-08, `../../live/LIVE_CHECKS.md`)

- **Byte order: GRB.** Use the WS2812B column of the colour table.
- **Palette `0x20000157`** = `02 04 01 06 03 05 07`, and the bar colour is 5 = cyan.
- **Chain order:** the top row is LEDs 0–3 and the bottom row LEDs 4–7, left to right.
- **PB0 is an active-low power switch.** It powers the WS2812 chain and an 11-LED white block.
- **Flash runs at 0 wait states** (FLASH_ACR = 0), so the cycle model holds.

## Open questions

- The TIM1 period, which sets the slow tick and therefore the sweep timing in milliseconds.
- What `0x20000135` = 2 means.
- What hidden `0x08000C00` does.
- The time spent in hidden calls inside `fn_080032cc`. It adds to the low gap after LED 4.
