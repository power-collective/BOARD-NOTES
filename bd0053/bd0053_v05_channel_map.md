# BD0053_V05 — PLS916H Channel Map (Frame-Buffer Byte → Function)

Companion to `bd0053_v05_led_control.md` (protocol) and `bd0053_v05_callgraph.md` (control flow).
This document answers: **which of the 144 data bytes in a PLS916H packet drives which LED group**, recovered entirely from firmware ROM tables.

## How the mapping was recovered

The pattern expander at `0x0800111c` is:

```c
void expand(uint8_t brightness, const uint8_t *chan_list, int count) {
    for (int i = 0; i < count; i++)
        led_buf[chan_list[i]] = brightness;   // led_buf @ 0x20000525, sent verbatim as the 144 data bytes
}
```

All 116 call sites were swept (capstone script, `extract_glyphs.py`), and every
`(brightness, list_ptr, count)` triple resolved. The ROM lists at `0x8006d09–0x8006efx`
are **channel-index lists** — each one a glyph/zone. The recovered groups partition all
144 channels exactly (no overlap, none missing), which strongly validates the extraction.

Channel index = byte offset within the 144-byte data section of the packet.
The channel→physical-pixel wiring is arbitrary PCB/ribbon routing (no row/col formula
reproduced recognizable shapes), but list *order* = the firmware's spatial draw order,
which is what matters for gauges.

## Channel groups

| Group | Count | ROM list | Channels (in firmware draw/fill order) |
|---|---|---|---|
| **Gauge A** (14-step fill) | 14 | `0x8006dda` | 30,31,32,33,34,35,36,37,38,39,56,57,58,59 |
| **Gauge B** (12-LED bar) | 12 | `0x8006de8` | 18,16,17,27,26,25,24,23,22,21,20,19 |
| **Main graphic** | 48 | `0x8006e4e` | 62,63,64,66,67,65,73,80,81,75,85,86,77,78,93,79,87,92,94,101,117,95,116,115,104,102,105,108,111,114,109,110,118,119,120,121,122,123,124,128,137,139,136,140,141,138,142,143 |
| **Icon** (logo overlay) | 30 | `0x8006d09` (also `0x8006e91`, `0x8006eb7` = same set, different sweep orders) | 72,71,68,70,69,82,83,84,88,89,90,97,96,91,98,103,100,99,106,107,125,126,127,133,134,135,129,130,131,132 |
| **Numeric display 1** (2× 7-seg + extras) | 16+ | written directly, not via expander | 0–15 (see below) |
| **Numeric display 2** (2× 7-seg + extras) | 16+ | written directly, not via expander | 40–55 (see below) |
| **Extra glyph elements** = the two displays' fixed glyphs | 8 | — | 28,29,74,76 (display 1), 60,61,112,113 (display 2) |

Sanity: 14 + 12 + 48 + 30 + 8 + 32 = 144. ✔

## The two 7-segment number displays (CORRECTION to first draft)

Channels 0–15 and 40–55 are **not** unpopulated — they are two 2-digit 7-segment
numeric displays, written directly by a digit renderer at `0x080011ac` (which is why the
expander sweep missed them):

```c
// seg7_table @ 0x8006f31: 3F 06 5B 4F 66 6D 7D 07 7F 6F  (classic, bit0=A .. bit6=G)
void draw_digit(uint16_t base, uint8_t digit, uint8_t brightness) {
    if (base >= 137) return;
    uint8_t pat = seg7_table[digit];
    for (int s = 0; s < 7; s++, pat >>= 1)          // base+0=A, +1=B, ... +6=G
        buf[base + s] = (pat & 1) ? brightness : 0;
}
```

| Element | Display 1 | Display 2 |
|---|---|---|
| Tens digit, segs A–G | ch 0–6 (`draw_digit(0, tens@0x200001fb)`) | ch 40–46 (`draw_digit(0x28, ...)`) |
| Ones digit, segs A–G | ch 8–14 (`draw_digit(8, ones@0x200001fc)`) | ch 48–54 (`draw_digit(0x30, ...)`) |
| Leading "1" (for 100) | ch 7 + 15 | ch 47 + 55 |
| Fixed elements lit whenever display active (likely "%" glyph) | ch 28, 29, 74, 76 | ch **60, 61, 112, 113** (`fcn.08001424` writes `0x20000545+0x1c/0x1d/0x50/0x51`, i.e. frame+60/61/112/113 — the earlier "48,49,60,61" was an offset slip; corrected 2026-11-26) |

Renderer call sites: `fcn.08000c88`, `fcn.08000d24` (display 1, ≥100 handling),
`fcn.08001424`, `fcn.080014c0` (display 2). Digit values are plain 0–9 in RAM at
`0x200001fb` (tens) / `0x200001fc` (ones).

**For the flashlight firmware this is the money feature**: two independent 2-digit
percent readouts — brightness % on one, battery % on the other, with the leading-"1"
elements for 100.

## PLS916H preamble decoded

The 13-byte header is three self-checksummed blocks, not opaque magic:

```
5A FF 01 5A | 24 21 3D 01 | 83 | 5A FF 02 5B      ...data[144]... sum8   5A FF 04 5D
└── marker ─┘ └─ config ──┘ sum  └── marker ─┘                           └── marker ─┘
```

- **Marker** = `5A FF cmd sum8(5A+FF+cmd)`. Firmware builds byte3 as `(state<<4)|cmd`
  (state always 0) and byte4 as byte3+0x59 — i.e. byte4 is the 8-bit sum of the first
  three. cmd 1 = config block follows, cmd 2 = pixel data follows, cmd 4 = end of frame.
- **Config block** = 4 bytes + their 8-bit sum (0x24+0x21+0x3D+0x01 = 0x83). Kept in RAM
  at `0x200001fd`, bit-packed by `fcn.08005438/5484/5498/54d4` from a settings struct at
  `0x20000510` (defaults set at `0x080051fc`):

| Byte | Value | Bit-packing (struct offsets @0x20000510) | Interpretation |
|---|---|---|---|
| cfg[0] | 0x24 | whole byte = s[0x0c] (init 0x24 = 36) | global current / brightness gain? The protocol-cousin AiP33629 has 64-step global current control; 36/64 ≈ 56% |
| cfg[1] | 0x21 | s[5]<<7 \| s[2]<<2 \| s[4]<<1 \| s[3] = 0\|8<<2\|0\|1 | **s[2]=8 is the frame-size code: data bytes = (s[2]+1)×16 = 144.** The TX loop uses the same field for its byte count. s[3]=1 likely "auto-latch/tail enable" |
| cfg[2] | 0x3D | s[0xb]<<7 \| s[0xa]<<6 \| s[6]<<4 \| s[7]<<3 \| s[8]<<2 \| s[9] = 3<<4\|1<<3\|1<<2\|1 | mode/enable bits (scan enable, PWM enable, osc on, …). s[6] is a 2-bit field = 3 |
| cfg[3] | 0x01 | s[0xd..0x13]<<7..1 \| s[0x14] | 8 flag bits, only lsb set (display on?) |

All four bytes reproduce exactly from the firmware defaults — the packing is certain,
the per-bit semantics are inferred. The practical knob: cfg[1] bits 2+ set the frame
length, so shorter frames are probably legal on smaller panels (with matching checksum).

Notes:
- `0x8006eb7` (icon order variant) contains a duplicated 133 and omits 134 — looks like a
  vendor typo; the set is otherwise identical to the other two icon orders.
- The five-list groups at `0x8006d27..0x8006d5a` (8/17/12/14/10 ch) and
  `0x8006df4..0x8006e3e` (23/20/19/12/16 ch) are **animation sweep frames** over
  main48(+icon) — the "3 extra drivers"/multi-zone mystery in the earlier docs is just
  these sparkle animations. There is one driver; all packets address the same 144 channels.

## Gauge fill semantics (from `fcn.08001550`)

The charging-style animation renders Gauge A as:

```c
// level @ 0x20000148 (0..14), frame @ 0x20000144 (0..100)
for (i < level)      led_buf[gaugeA[i]] = 0xFF;        // filled segments
led_buf[gaugeA[level]] = gamma[frame];                 // current segment fades in
for (i > level)      led_buf[gaugeA[i]] = 0x00;        // empty segments
// frame wraps at 100 → level++ (wraps at 14)
```

So **list order = physical bar order**, low→high. Gauge B is driven the same way
elsewhere (plus whole-bar breathing with a uniform brightness in `fcn.08000e1c`).

Which gauge was battery vs. e-liquid on the original device: not pinned down statically —
light one and look. For reuse it's irrelevant; they're just two independent bars
(14-step and 12-step).

## Brightness gamma table — `0x8006ca4`, 101 entries

Firmware maps *percent (0–100)* → PWM byte through this perceptual curve
(index 100 = 255). Lift it verbatim for "brightness %" display and for gauge fade-ins:

```
2,2,2,3,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13,14,14,15,15,
16,17,17,18,19,20,20,21,22,23,24,25,26,27,28,29,30,31,33,34,35,37,38,40,
41,43,45,47,49,51,53,55,57,59,62,64,67,69,72,75,78,81,84,88,91,95,99,103,
107,111,116,120,125,130,136,141,147,153,159,165,172,179,186,193,201,209,
218,227,236,245,255
```

## Using this for the flashlight firmware

- **Brightness %** → Gauge B (12 steps ≈ 8.3%/segment): fill `round(pct * 12 / 100)`
  segments in list order.
- **Battery %** → Gauge A (14 steps ≈ 7.1%/segment): same, 14 steps.
- Optional: main48/icon30 as a "power on" flourish using the three stored sweep orders.
- Protocol/pins unchanged from `bd0053_v05_led_control.md`: bit-bang PA9=CLK, PA10=DIN,
  packet `hdr13 + data144 + sum8(data) + tail4`, PA15 low = LED array power on.

See `pls916h_channels.h` for all of the above as C arrays.


## Capture cross-check (2026-11-26)

`decode_capture.py` decodes all 986 frames in `output.nb` (bit-aligned, every checksum valid).
Every byte in the capture is 0, 100 or a value from the gamma table; 131 of 144 channels light at
least once; the 13 that never do are exactly what the readings imply (display 1 = "100" so both seg-G
channels 6/14 stay off; display 2 = "0" with tens blank so 40–47/54/55 stay off; main48's ch 102
is not part of the boot flash). Display 1 is fed from `0x2000011a` (battery %), display 2 shows liquid
remaining %, computed from the lifetime heating-ms word `0x20000110` ([decomp/src/ui.c:203](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/ui.c#L203)) and then split
into digits by the 5-digit BCD splitter `fcn.08000a0c` (`bcd_split`).
