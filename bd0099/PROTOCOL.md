# BD0099 pod ↔ base link protocol

The BD0099 pod (a Geekbar pod that also works on a "fogger" base) talks to its base over **one
wire** with a pulse-width protocol. This document is derived from the firmware: the stock
image `pod_bd0099.bin`, ported to C in [`decomp/`](decomp/README.md) and checked against stock
by emulation. **Nothing here has been confirmed on hardware yet.** Items marked *inferred* follow
from the code but need a scope or continuity check.

All times are in **0.1 ms ticks** of TIM3 (10 kHz) unless stated, since that is how the
firmware measures them.

## Physical layer

| Pod pin | Role | Configured in |
|---|---|---|
| **PB6** | line sense, plain input, no pull | [`tim3_gpio_init`](decomp/src/system.c#L318) |
| **PB7** | line drive, open-drain; "released" = written high | [`tim3_gpio_init`](decomp/src/system.c#L318) |
| PA2 | base/charge sense, pull-up, low = on the base (not part of the link) | [`input_debounce`](decomp/src/system.c#L440) |

- **Idle is high, both ends signal by pulling low.** The pod enables PB7's internal pull-up only
  while it transmits ([`link_send`](decomp/src/system.c#L543)) and removes it while waiting
  for the base's ack ([TX state 5](decomp/src/system.c#L693)). So the idle-high level comes
  from the **base** (*inferred*).
- **PB6 and PB7 share the wire** (*inferred*): the transmitter times its own pulses by sampling
  PB6 ([TX states 2–4](decomp/src/system.c#L666)), which only works if PB7 pulls the PB6 net
  low. Presumably through R32/R35 near the "TX2" pad. Needs a continuity check.
- **PB6 is also the stock bootloader's AN3155 UART** (115200 8E1, half duplex). The link
  contact is the firmware update port (see [DFU](#dfu-trigger)).
- The line is sampled once per tick in [`pb6_gesture_task`](decomp/src/system.c#L564), called
  from the TIM3 period callback [`gesture_dispatch_`](decomp/src/system.c#L722). The high and
  low durations are counted separately and saturate at 5005 ticks (500.5 ms).

## Line states

| Condition | Meaning | Code |
|---|---|---|
| high for 500 ms | idle; receiver re-synchronised (state 1) | [L572](decomp/src/system.c#L572) |
| low for 500 ms | **no base / line dead**: `LF_LINE_DEAD` set, long-frame count and `LF_LINK_UP` cleared | [L583](decomp/src/system.c#L583) |
| high for 500 ms after being dead | pod sends **code 7** (if `0x20000240`, the ms since the last draw, is non-zero) | [L575](decomp/src/system.c#L575) |

The link is half duplex with no arbitration: while the pod transmits (`LF_TX`) its receiver is
paused ([L593](decomp/src/system.c#L593)).

## Base → pod frames

```
 idle ‾‾‾‾\____/‾‾‾‾‾\__________________/‾‾‾‾‾‾\____/‾‾‾‾ idle
           sync   gap        data               ack (pod)
          2-4 ms 2.5-3.5 ms  length = meaning   1.2 ms after, 2 ms long
```

| Receiver state | Waits for | Accepted | Code |
|---|---|---|---|
| 0 | idle high > 10 ms | | [L596](decomp/src/system.c#L596) |
| 1 | line low (start of sync); resets the pod's idle-seconds counter | | [L601](decomp/src/system.c#L601) |
| 2 | line high, sync length | 21–39 ticks (2.1–3.9 ms) | [L609](decomp/src/system.c#L609) |
| 3 | line low, gap length | 26–34 ticks (2.6–3.4 ms) | [L615](decomp/src/system.c#L615) |
| 4 | line high, **data length** | see below | [L621](decomp/src/system.c#L621) |
| 5 | 1.2 ms of high, then the pod pulls PB7 low (**ack**) | ≥ 12 ticks | [L642](decomp/src/system.c#L642) |
| 6 | ack held > 2 ms, then released | > 20 ticks | [L649](decomp/src/system.c#L649) |

Data length decoding ([L625](decomp/src/system.c#L625)):

| Data low | Meaning |
|---|---|
| ≤ 15 ms (≤ 150 ticks) | **class 1** |
| 15–40 ms (151–400 ticks) | **class 2** |
| > 40 ms (> 400 ticks), < 500 ms | **long**: counts towards [DFU](#dfu-trigger) |

Any class 1 or class 2 frame resets the long-frame count. A sync or gap outside its window
leaves the receiver waiting in that state; it recovers at the next 500 ms of idle high. So a
malformed frame costs the base up to half a second.

### Power class

The class selects the heater's RMS voltage ceiling in
[`fn_08005614`](decomp/src/system.c#L522) (proposed name `power_level_select`):

| Last class | Link up (`LF_LINK_UP`) | Usage counter | Ceiling |
|---|---|---|---|
| 2 | yes | ≤ 20000 | **3350 mV** |
| 2 | yes | > 20000 (worn coil) | **3100 mV** |
| anything else | | | **3000 mV** |

Delivered power is about ceiling² / R_coil, so class 2 is roughly 25 % more power: a base
"boost" setting (*inferred*). The ceiling is re-read at the start of every draw
([fire.c L321](decomp/src/fire.c#L321)), 60 ms into it ([fire.c L344](decomp/src/fire.c#L344)),
and immediately when the class changes during a draw ([L636](decomp/src/system.c#L636)).
"Link up" means the base has acked at least one pod transmission (below).

The usage counter is RAM-only in this firmware: the config page it is loaded from is never
written ([`cfg_load`](decomp/src/fire.c#L396)), so it restarts on every reset.

### DFU trigger

**Five consecutive frames with a data low over 40 ms** (each still under 500 ms)
([L626](decomp/src/system.c#L626)) make the pod call
[`dfu_erase_boot_marker`](decomp/src/system.c#L730) and reset. That erases the 128-byte page at
`0x08000F80` holding the bootloader's `0xA5` "app valid" marker. On reset the stock bootloader
finds the marker gone and stays in AN3155 on PB6 indefinitely, so the same contact then takes a
firmware image.

Anything that can drive the contact can do this; there is no authentication.

## Pod → base messages

Started by [`link_send(code)`](decomp/src/system.c#L537) (stock `fn_08004e38`); the pod then
runs its transmitter instead of its receiver.

```
 idle ‾‾‾‾\______/‾‾‾‾‾‾\_______________/‾‾‾‾‾‾\____/‾‾‾‾ idle
           sync    gap     code x 10 ms        ack (base)
           3 ms    3 ms    (code 7: 70 ms)     0.8-3 ms after, 0.8-3 ms long
```

| TX state | Action | Code |
|---|---|---|
| 1 | PB7 low | [L661](decomp/src/system.c#L661) |
| 2 | after ≥ 3 ms: release | [L666](decomp/src/system.c#L666) |
| 3 | after ≥ 3 ms high: PB7 low for code × 10 ms | [L673](decomp/src/system.c#L673) |
| 4 | after the data length: release | [L684](decomp/src/system.c#L684) |
| 5 | wait for the base's ack: line low after 0.8–3.0 ms of high; **no ack within 100 ms → `LF_LINK_UP` cleared**, back to receive | [L692](decomp/src/system.c#L692) |
| 6 | ack low of 0.8–3.0 ms then high → **`LF_LINK_UP` set**, back to receive | [L705](decomp/src/system.c#L705) |

A new `link_send` while a message is going out restarts the transmitter with the new code; there
is no queue.

### Codes

| Code | Data low | Sent when | Code site |
|---|---|---|---|
| 1 | 10 ms | **heartbeat** while PA2 is low (on the base), each time the hold-off expires (about 1 s) | [system.c L459](decomp/src/system.c#L459) |
| 1 | 10 ms | **draw ended** (any non-zero draw) | [fire.c L365](decomp/src/fire.c#L365) |
| 2 | 20 ms | **draw started**: heater on | [fire.c L324](decomp/src/fire.c#L324) |
| 3 | 30 ms | **low battery**: draw refused below 3600 mV at the start | [fire.c L316](decomp/src/fire.c#L316) |
| 3 | 30 ms | VDD sag during a draw with a resting battery ≤ 3900 mV (ADC watchdog) | [fire.c L648](decomp/src/fire.c#L648) |
| 4 | 40 ms | **6 s cut-off** reached | [fire.c L339](decomp/src/fire.c#L339) |
| 5 | 50 ms | **short coil** (pre-fire check) | [fire.c L274](decomp/src/fire.c#L274) |
| 5 | 50 ms | VDD sag during a draw with a resting battery > 3900 mV: overload/short (ADC watchdog) | [fire.c L641](decomp/src/fire.c#L641) |
| 6 | 60 ms | **open coil** (pre-fire check) | [fire.c L279](decomp/src/fire.c#L279) |
| 7 | 70 ms | **hello**: line back to idle high after being dead | [system.c L576](decomp/src/system.c#L576) |
| 7 | 70 ms | re-armed 0.5 s after a draw, link up, PA2 high, battery < 4300 mV | [fire.c L377](decomp/src/fire.c#L377) |
| 8 | 80 ms | **battery full** (> 4270 mV) when PA2 goes high after being low | [system.c L468](decomp/src/system.c#L468) |

Each code also sets the heartbeat hold-off ([L544](decomp/src/system.c#L544)), in 100 ms units:
1 → 1 s, 2 → 7 s, 3 → 5 s, 4 → 3 s, 5 → 5 s, 6 → 5 s, 7 → 1 s, 8 → 1 s. So the heartbeat pauses
after an event message.

Fault codes are not repeated every tick. A failed coil check (5, 6) disarms the pod until it
re-arms 0.5 s after the draw ends. The flags that gate the ADC-watchdog codes are cleared when
PA2 goes low (low battery, [L453](decomp/src/system.c#L453)) or at sleep entry (overload). A draw
refused for low battery sends code 3 on every attempt.

## Sleep and wake

The pod enters STOP after 6 idle seconds ([notes](decomp/tools/notes_system.md)). Before that
[`fn_08001f48`](decomp/src/system.c#L411) stops TIM3, **releases PB7 to a plain input** and arms
**PB6 as a both-edge wake interrupt**. A base frame therefore wakes the pod
([`HAL_GPIO_EXTI_Callback`](decomp/src/system.c#L814)), but TIM3 only restarts after the clocks and
peripherals are re-initialised, so **the frame that woke it is lost**. A base should send a wake
edge (or repeat the frame) and expect the pod's ack only on a later frame (*inferred*).

Incoming sync lows reset the idle-seconds counter ([L606](decomp/src/system.c#L606)), so regular
base frames keep the pod awake; so does the heartbeat while PA2 is low.

## Building a base emulator

Everything the pod needs from a base, from the tables above:

1. Hold the line high through a pull-up (a few kΩ to the pod's VDD; the pod's PB7 is open-drain).
2. Send frames: low 3 ms, high 3 ms, low 10 ms (class 1) or 30 ms (class 2), release. Expect the
   pod's 2 ms ack 1.2 ms later.
3. Ack the pod's messages: after the pod releases its data low, wait about 1.5 ms, pull low for
   about 1.5 ms. Decode the code from the data low (÷ 10 ms; 70 ms = 7).
4. DFU: five frames with a 50 ms data low, then switch the same wire to AN3155 at 115200 8E1
   half duplex.

## Open questions

- Continuity: PB6 ↔ PB7 ↔ which spring contact, and the R32/R35 values.
- Where the idle-high pull-up physically is (base or pod).
- What the base does with each code, and when it sends class 1 versus class 2.
- Whether PA2 low means "sitting on the base" or "charging input present".
- Real timings on a scope, especially the wake-from-STOP latency.
