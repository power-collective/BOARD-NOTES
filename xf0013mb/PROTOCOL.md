# XF0013MB — dock link protocol

Everything here comes from static disassembly of `pod.bin` (app at `0x08001000`) unless marked
otherwise. Pin details are in `PINOUT.md`.

## 1. Physical layer

- One wire, **PA2**. USART1 runs in single-wire half-duplex (`HDSEL`), open-drain with the
  internal pull-up, and idles high. The line is shared by two protocols:

  | Who is listening | Rate | Framing |
  |---|---|---|
  | Application (normal operation) | **57600** | **8E1** |
  | Bootloader (after a DFU request, §4) | 115200 | 8E1, AN3155 |

- **57600 8E1** comes from the app's `UART_InitTypeDef` in `fcn.08001b28`: `BaudRate 0xE100`,
  `WordLength 0x1000` (9 bits = 8 data + parity), `Parity 0x400` (even), `StopBits 0`, `Mode TX|RX`
  ([decomp/src/comms.c:191](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/comms.c#L191); stock [fw.S:1737](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/fw.S#L1737)).
- On this die the USART uses the **F1-style register map** (`SR +0`, `DR +4`, `BRR +8`,
  `CR1 +0xC`, `CR3 +0x14`). The RX ISR reads RXNE from `+0` and data from `+4`, the init sets
  RXNEIE in `+0xC` ([fw.S:1771](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/fw.S#L1771)) and `UART_SetConfig` writes BRR at `+8`
  ([fw.S:12562](https://github.com/power-collective/BOARD-NOTES/blob/main/xf0013mb/decomp/src/fw.S#L12562)). The live value `0x3424` that the static notes once read as
  BRR ("~3596 baud") is **CR1**: UE | M | PCE | RXNEIE | RE, the half-duplex receive state.
  A live read of `USART1 + 0x08` should return `0x0341` (57600 at 48 MHz).
- The device is a responder. The line turnaround is handled by the HAL half-duplex
  enable-TX/enable-RX calls, and RX is re-armed in the TX-complete callback (`fcn.08004a04`).
- A storm guard re-initialises the USART if it takes more than 100 interrupts within one 10 ms
  window (`fcn.080019f0`). A normal 57600 stream cannot trigger this.

## 2. Dock → device: poll / command frame (6 bytes)

| Byte | Value | Meaning |
|---|---|---|
| 0 | `0xC5` | Sync. Bytes are ignored until a `0xC5` arrives at index 0 |
| 1 | bit 0 | **Inhibit**. 1 = block firing and turn the LED off; 0 = normal |
| 2 | bit 0 | **Coil mode**. 1 = dual coil (the boot default); 0 = single coil, alternating |
| 3 | — | Ignored |
| 4 | — | Ignored |
| 5 | sum | `(b0 + b1 + b2 + b3 + b4) & 0xFF`, which includes the `0xC5` |

- The parser is in `fcn.080019f0`. The payload is consumed in TX state 1 of `fcn.08001880`:
  `0x08001914` (byte 1) and `0x0800192C` (byte 2). The other bits of bytes 1 and 2 are not used.
- Bytes are not accumulated while a reply is pending (TX state ≠ 0).
- There is no inter-byte timeout. A partial frame stays buffered until 6 bytes have arrived.
- A bad checksum is dropped silently. There is no NACK.

Example poll (normal, dual coil): `C5 00 01 00 00 C6`
Example inhibit: `C5 01 01 00 00 C7`

## 3. Device → dock: telemetry reply (10 bytes)

Sent within about 1–2 ms of a valid poll. The main loop services the link at 1 kHz.

| Byte | Source | Meaning |
|---|---|---|
| 0 | const | `0x5C` header |
| 1 | `comms+0` bit 2 | Current inhibit state (0/1), echoing the last poll |
| 2 | `comms+0x13` | **Status flags** (below) |
| 3 | `0x2000026F` | **Battery %**: gauge from a 20-step voltage table (3580–4240 mV), slewed by draw and charge time |
| 4 | `0x20000271` | **Usage %** (below) |
| 5 | `0x200001C6` | **Fault latch** (below) |
| 6 | `0x08002005` | `0x1C`, firmware ID / version |
| 7 | `0x08002002` | `0x0D`, firmware ID / version (the image holds `"XF"` at `0x08002000`) |
| 8 | sum | `(b0 + … + b7) & 0xFF` |
| 9 | — | `0x00`, unused trailing byte |

Example (idle, charging, 87 % battery, usage 0 %, no faults):
`5C 00 40 57 00 00 1C 0D 1C 00`

### Status flags (byte 2)

| Bit | Set when | Cleared |
|---|---|---|
| `0x01` | Draw started | 2 s after the draw ends |
| `0x02` | Heater running (refreshed every 20 ms) | 2 s after the draw ends |
| `0x04` | Low battery during firing (ADC watchdog trip, resting voltage ≤ 3600 mV) | When the fault blink ends |
| `0x08` | Short: pre-fire check, or ADC watchdog trip with resting voltage > 3600 mV | When the fault blink ends |
| `0x10` | Draw cut off at 10 s | When the fault blink ends |
| `0x20` | Open coil / no coil (pre-fire check) | When the fault blink ends |
| `0x40` | Charging (PF1 low) | On charge release, or when battery % reaches 100 |
| `0x80` | — (unused) | |

When a timed fault blink ends, the whole status byte is zeroed. Bit `0x40` comes back on the next
10 Hz charge poll if charging continues.

### Fault latch (byte 5)

These bits are set and never cleared anywhere in the code. They persist until reset (RAM survives
STOP).

| Bit | Fault |
|---|---|
| `0x01` | Short during firing (ADC watchdog) |
| `0x02` | Draw refused: battery too low (< 3500 mV, or < 3600 mV with battery % at 0) |
| `0x04` | Low battery during firing (ADC watchdog) |
| `0x08` | Short at pre-fire check |
| `0x10` | 10 s timeout |
| `0x20` | Open coil at pre-fire check |

### Usage % (byte 4)

- The firmware keeps a cumulative draw-time counter in **0.1 s units**, adding each draw of
  ≥ 100 ms (`0x200001D8`). It is persisted to the config page at `0x0800F000` on every sleep entry.
- `usage% = 100 − (counter − 800) / 212`, clamped to 0–100. 100 % means unused; it reaches 0 % at
  22 000 (about 37 min of total draw). This is probably an e-liquid-remaining estimate.
- The counter also lowers the heater targets past 14 000 (dual mode) and 20 000 (single mode).
- This unit stores 25 762, so it reports 0 %. No code blocks firing at 0 %.
- Draws cut off by the 10 s timeout are **not** counted: the timer is zeroed before it is added.

## 4. Link state and what the dock changes

- **Link up** = a valid poll has arrived in the last 500 ms (`comms+0` bit 3). The first valid
  frame after a link loss also re-asserts PB5 low. To hold the link, poll every ≤ 400 ms; 100 ms
  is a comfortable rate.
- **While the link is up** the device only answers polls.
- **While the link is down** the device sends the telemetry frame **unsolicited**: at draw start,
  5 ms into the draw, and every 20 ms while firing. A passive listener can therefore log draws
  without sending anything.
- On link loss, the inhibit and mode bits keep their last values. They are only rewritten by a
  valid frame or a reset. The comms init run on every wake does not clear them. **A dock that
  disconnects with inhibit = 1 leaves the device unable to fire** until the next frame or a
  reset. This is a static finding and worth confirming on the bench.

Heater voltage targets (mV RMS) are chosen at draw start and re-evaluated every 20 ms
(`fcn.08005598`):

| Mode | Link | Condition | Coil A (PA1) | Coil B (PB6) |
|---|---|---|---|---|
| Dual | down | — | 2898 | 3312 |
| Dual | up | usage counter > 14 000 | 3097 | 3412 |
| Dual | up | resting battery < 3600 mV | 3415 | 3415 |
| Dual | up | otherwise | 3097 | 3622 |
| Single | any | usage counter > 20 000 | 3366 (one coil) | — |
| Single | any | otherwise | 3570 (one coil) | — |

- In single mode the active coil alternates between A and B every 5 counted puffs. A puff counts
  if the draw lasts ≥ 600 ms.
- While firing, if battery voltage drops below 3250 mV the targets are cut by 500 mV per 20 ms
  step, down to a floor of 1000 mV. Above 3350 mV they ramp back up by 100 mV per step.

## 5. Firmware-update path (DFU)

1. The dock sends **six consecutive `0x7F` bytes** at 57600 8E1. The counter is checked in the
   RX ISR before the frame parser runs, and any other byte resets it.
2. The app erases the flash page at `0x08000F80` (the 128-byte all-`0xA5` boot marker,
   `fcn.08001730`) and calls `NVIC_SystemReset` (`fcn.08003918`).
3. The bootloader finds the marker missing and stays resident. It runs USART1 half-duplex on PA2
   at **115200 8E1** (`BRR 0xD0` at 24 MHz) and waits for `0x7F`, answering with ACK `0x79`.
4. From there it speaks stock **AN3155**: each command is followed by its complement, ACK is `0x79`
   and NACK is `0x1F`. Supported commands: `00 01 02 03 11 21 31 44 63 73 82 92`
   (Get, GetVersion, GetID, DBGMCU-ID, Read, Go, Write, ExtErase, WP, and option-byte ops).

The path is **unauthenticated**. Anything on the wire can read flash or reflash the device.
Restoring the marker (writing 128 × `0xA5` at `0x08000F80`, then Go or reset) should return the
device to the app. Whether the bootloader accepts a write to its own sector is untested.

## 6. Quick reference for a host

```python
import serial
s = serial.Serial(port, 57600, parity=serial.PARITY_EVEN, stopbits=1, timeout=0.05)
# The adapter must be half-duplex / open-drain onto PA2, plus GND. It will echo its own TX.

def poll(inhibit=0, dual=1):
    f = bytes([0xC5, inhibit & 1, dual & 1, 0, 0])
    s.write(f + bytes([sum(f) & 0xFF]))
    r = s.read(6 + 10)[6:]           # drop the local echo of our 6 bytes
    if len(r) == 10 and r[0] == 0x5C and (sum(r[:8]) & 0xFF) == r[8]:
        return dict(inhibit=r[1], status=r[2], battery=r[3], usage=r[4],
                    faults=r[5], fw=(r[6], r[7]))
```

The host code is untested. It is a sketch derived from the frame layout above.

## 7. Corrections from the C port (`decomp/`, 2026-12-04)

The C port was checked function by function against the stock code in an emulator. It adds
or corrects these points:

- **Valid polls keep the pod awake.** A valid poll zeroes the sleep counter, so polling at
  < 2 s intervals prevents sleep.
- **Link timeout.**
  - The timer counts only while the TX state is idle.
  - Loss is declared on about the 502nd 1 kHz tick (~0.5 s).
  - On loss with inhibit set, the LED mode is forced to 0.
- **The DFU 0x7F run counter** is at 0x20000341. The byte at 0x200000FD is the USART storm-guard
  IRQ counter, cleared every 10 ms; more than 100 IRQs in one window re-inits the UART. 0x7F
  bytes are also fed to the frame parser.
- **Every `uart_init`** (boot, wake, storm reset) does three things:
  - clears the status byte;
  - keeps inhibit, mode, the RX index and the link timer;
  - toggles PA2 four times as open-drain GPIO (two short pulses on the line) before handing it
    to USART1.
- **Reply byte 9** is never written and stays 0 from `.bss`.
- **Status bit 0x40** follows the raw PF1 level. `gauge_tick` clears it only for an instant at
  100 %.
- **Status bits 0x01/0x02** are cleared 2 s after release only if the draw actually began heating
  (reached 5 ms).
- **Low-battery refusal** at draw start sets fault latch 0x02 and flag bit 1 but no status bit.
  The draw-started bit 0x01 has already been set by then.
- **Unsolicited frames.** When the link is down, an unsolicited frame is also sent after every
  draw-start pre-fire check, pass or fail. Heating starts at 5 ms and regulation runs at 10, 30,
  50 ms and so on.
- **Heater regulation.**
  - The setpoint drops 500 mV per step while the battery is below 3250 mV and the setpoint is
    above 1000 mV, so it can land at 501–1000 mV; the "1000 mV floor" is not exact.
  - Between 3250 and 3350 mV the setpoint holds. Above 3350 mV it rises 100 mV per step back to
    the target.
- **Heater duty table** `0x08006A2C` is `u16[100]`, not 101. A target below 10 % of battery
  voltage reads past its end and ends at 100 % duty. Normal setpoints cannot reach this.
- **Usage counter persistence.** The usage counter is restored at boot only if the stored value
  is > 1000 (100 s of draw). Saving it runs unlock → erase → blank check → program (retries
  forever) → lock → verify; any failure hangs in `Error_Handler` until the watchdog resets the
  chip.
- **Gauge.**
  - The battery % is seeded from the voltage table once, and once more at the first charging
    tick. After that it moves ±1 %, with a step time that depends on the gap to the instant
    reading (table in `decomp/src/power.c`). It is frozen during a draw.
  - A single high PF1 sample while charging stops the % rising until the charger is reconnected.
