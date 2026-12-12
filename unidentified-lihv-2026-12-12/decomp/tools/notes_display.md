# Display module: PLS916H driver and UI (unidentified LiHV board)

Sources: `src/display.c`, `src/ui.c`, `include/display.h`, `include/ui.h`. The channel-map arrays
are in `include/ui.h`; define `PLS_CHANNEL_MAP` before including it. Tests: `tools/args_display.py`,
`tools/args_ui.py` and `tools/ui_cov.py`. All 16 driver and 32 UI functions are emulator-equivalent
to stock.

## Wiring

| pin | role | how it is driven |
|---|---|---|
| PB6 | PLS916H **CLK** | `pls_clk_write` (0x08000A90, HAL) for init/latch, BSRR/BRR bit 6 in `pls_send_byte` |
| PB7 | PLS916H **DIN** | `pls_din_write` (0x08000AB4, HAL, init only), BSRR/BRR bit 7 in `pls_send_byte` |

- There is **only one DIN**. BD0053 also wrote every bit to a second pin (PA12); this board does not.
- There is no separate latch pin. The latch is the extra CLK pulse after the END marker:
  CLK low, 4 nops, CLK high, CLK low, with DIN still high from the last bit of 0x5D.
- The live GPIO frames are consistent with this: B.ODR takes the values 03/43/83/C3, so only
  PB6 and PB7 toggle on top of PB0/PB1 (the TIM3 PWM).

## Frame format

The protocol is byte-identical to BD0053:

```
5A FF 01 5A | 24 21 3D 01 83 | 5A FF 02 5B | data[144] | sum8 | 5A FF 04 5D | latch pulse
CONFIG        cfg0..3  sum8    DATA                             END
```

- Marker = `5A FF id (id+0x59)`, with id = chip_id<<4 + cmd (chip_id = 0).
- Config is `pls_cfg_t` at 0x20000A50. Its defaults are the same as BD0053's: c0 = 0x24,
  size_code 8, cfg2 0x3D, cfg3 0x01. Packed, the four bytes are `24 21 3D 01`, sum 0x83, stored at
  0x2000073C.
- The frame holds (size_code+1)*16 = **144 data bytes**, so a frame is 162 bytes and 1297 CLK
  rising edges in total.
- Bits go out MSB first. Per bit: CLK low, then DIN, then CLK high. CLK is left low after the byte.
- **Frame buffer:** `g_pls_frame[144]` at **0x20000A65..0x20000AF4**.
- Driver state: `g_pls_tx_pos` at 0x2000021A and `g_pls_tx_sum` at 0x2000021B.

The address **0x20000218 is not the frame**. The word there only overlaps `tx_pos` and `tx_sum`.

## Refresh cadence

- The TIM16 1 ms callback (fn_08004c50) sets g_flags bit5 on every tick.
- app_main (fn_08006e20) calls `display_refresh` (fn_08001a10) once for each bit5 event.
  `display_refresh` calls `pls_tick` (fn_08005698), which calls `pls_send_chunk(frame)`.
- Each call sends 16 data bytes. The CONFIG block and DATA marker go before the first chunk; the
  sum, END marker and latch go after the ninth.
- **A full frame therefore goes out every 9 ms (about 111 Hz).**
- `pls_fill(v)` (blank or fill the frame) also sends one chunk immediately.

## Panel: 144 outputs = 27 RGB LEDs + 63 single segments

The outputs come in 9 groups of 16 (0x00-0x0F, 0x10-0x1F, ... 0x80-0x8F). In every group:

- offsets 0-2, 3-5 and 8-A are RGB LEDs (3 x 9 = 27 LEDs, 81 outputs);
- offsets 6, 7 and B-F are single-colour segments (7 x 9 = 63 outputs).

### RGB LEDs

The table at 0x08007161 / 0x0800717C / 0x08007197 is `ring_fill` order, with red, green and blue
outputs:

- LEDs 0-7 at x8/xA/x9 for x = 1..8;
- LEDs 8-16 at x0/x2/x1 for x = 0..8;
- LEDs 17-25 at x3/x4/x5;
- LED 26 at 08/0A/09.

The wiring alternates: on the x0 and x8 LEDs green and blue are swapped in output order, on the x3
LEDs they are not. The colour words are 0x00RRGGBB, and the R/G/B naming fits the themes (0xFF1500
is orange, 0x00FF00 is green).

**Stock bug in `ring_set` (fn_080017c0):**

- Its triplet table at 0x08007110 has only 26 entries and starts at the second LED. `ring_set` k
  is `ring_fill` LED k+1.
- LED 0 (outputs 0x18-0x1A) is never touched by the per-LED animations.
- `ring_set(26, …)` reads the 00 00 padding plus the next table's first byte, so it writes R, G
  and B all to output 0x00 (the red output of `ring_fill` LED 8).
- In ascending loops (`ring_show_colors`, `ring_fade_tick`) output 0x00 therefore ends up as the
  last LED's **blue** value. In the orange fade, that LED loses its red.

### Single segments

| element | outputs | functions |
|---|---|---|
| readout A digits (battery %) | tens a-g = 0F 0E 0D 0C 0B 07 06, ones a-g = 1F 1E 1D 1C 1B 17 16 (map 0x080072F6) | `digit_a`, `show_batt_pct`, `show_code_a` |
| readout A "1" of 100 | 0x5B + 0x57 (`show_code_a` uses 0x57 + 0x56 and clears 0x5C) | |
| battery icon | 0x46 | |
| readout B digits (liquid %) | tens a-g = 2F 2E 2D 2C 2B 27 26, ones a-g = 3F 3E 3D 3C 3B 37 36 (map 0x080072E8) | `digit_b`, `show_liquid_pct`, `show_code_b` |
| readout B "1" of 100 | 0x8F + 0x8E | |
| liquid icon | 0x47 | |
| battery bar (bottom to top) | 5F 5E 5D 5C 56 | `batt_bar`, `batt_bar_breathing` |
| liquid bar (bottom to top) | 4F 4E 4D 4C 4B | `liquid_bar` |
| mode icon, common part | 8C 8B 87 86 | |
| mode icon, mode-1 part | 67 6B 66 (0x6B is listed twice) | |
| mode icon, mode-2 part | 7F 6F 6E 7E 7D 7C 7B 77 6C 6D 76 8D | |
| mode icon, intro order | 8C 8B 87 86, 67 6B 66, 7C 7B, 77 6C 7D, 6E 7E 6D 76, 7F 6F 8D (group sizes 4,3,2,3,4,3) | |
| 0x76 | cleared by `show_code_b` | |

- The 7-segment font is at 0x080072DE: `3F 06 5B 4F 66 6D 7D 07 7F 6F`. Bit 0 is the first map
  entry, segment a.
- The shutdown sweep list (0x0800724A, 64 outputs) covers every single segment except 0x6B's
  duplicate. With the RGB outputs, all 144 outputs are accounted for.

## ROM tables 0x08007090..0x0800737B

| address | content |
|---|---|
| 0x08007090, 0x080070F0, 0x08007348, 0x0800735C | not display data (HAL/clock and battery tables; not referenced by this module) |
| 0x08007110 | `ring_set` triplets (26 x 3 + pad 00 00) |
| 0x08007161 / 0x0800717C / 0x08007197 | `ring_fill` R / G / B outputs (27 each) |
| 0x080071B2 | **gamma[101]**, 0..100 % to PWM: 2 2 2 3 3 3 4 4 5 5 6 6 7 7 8 8 9 9 10 10 11 11 12 12 13 13 14 14 15 15 16 17 17 18 19 20 20 21 22 23 24 25 26 27 28 29 30 31 33 34 35 37 38 40 41 43 45 47 49 51 53 55 57 59 62 64 67 69 72 75 78 81 84 88 91 95 99 103 107 111 116 120 125 130 136 141 147 153 159 165 172 179 186 193 201 209 218 227 236 245 255. Same shape as BD0053 (minimum 2, not off). `gamma_pct(p)` returns 255 for p > 100. |
| 0x08007217 [19] / 0x0800722A [6] / 0x08007230 [6] | mode icon in intro order, group offsets, group sizes |
| 0x08007236 / 0x0800723A / 0x0800723E | icon common part / mode-1 part / mode-2 part |
| 0x0800724A [64] + 0x0800728A [29][2] | shutdown sweep list + (offset, count) groups: 1,2,3,2,5,2,5,2,2,2,1,1,2,1,2,1,2,1,2,2,1,2,5,2,5,2,3,2,1 |
| 0x080072C4 [7][2] | ring wipe pairs, inward fronts: (19,6) (18,7) … (13,12) |
| 0x080072D2 [6][2] | ring wipe pairs, outward fronts: (20,5) (21,4) … (25,0). Together: two light fronts start at LEDs 6 and 19 (opposite each other on 26) and spread both ways. |
| 0x080072DE [10] | 7-segment font |
| 0x080072E8 [14] / 0x080072F6 [14] | readout B / readout A segment maps |
| 0x08007304 [13][2] | ring fill-from-ends pairs (0,25) (1,24) … (12,13) |
| 0x0800731E [21] | battery ladder (mV); not display |

Inline (stack-copied) tables:

- battery bar `5F 5E 5D 5C 56` in fn_08000B68 and fn_08005AB8;
- liquid bar `4F 4E 4D 4C 4B` in fn_0800507C.

## The "rainbow" in the live RAM dump

Two arrays of 0x00RRGGBB words make up the rainbow; the top byte is always 0. They are not raw
frame bytes.

- **0x20000294 `g_color_wheel[270]`** (0x294 + 270*4 = 0x6CC, where `g_bcd` starts) is a
  full-saturation hue circle. It runs red FF0000 to yellow, green 00FF00, cyan, blue 0000FF and
  magenta, about 5-6 per component step. It is initialised from .data.
- **0x20000228 `g_ring_colors[27]`** holds the colours currently assigned to the RGB LEDs.
  - Every 20 ms, `ring_sample_wheel(1, 135)` copies wheel[(134*i/26 + 1) % 270] for i = 0..26.
    That spreads about half the hue circle over the ring.
  - The wheel is then rotated by one entry (`rotate_right_u32`), and `ring_show_colors` writes
    the 27 LEDs at level 255. That is why the frame shows `FE` (255*255>>8 = 254).
  - One full hue cycle takes 270 * 20 ms = 5.4 s.
- The rainbow appears in two screens:
  - the boot rainbow (`boot_rainbow_tick`, 4 s, then `g_idle_timeout` = 30000);
  - the charging screen (`charging_screen_tick`).
- **The dumps were taken during the charging screen.** Both dumps show:
  - g_mode = 1, battery 100 %;
  - readout A "100" at level 100 (segments 0F..07, 1F..17, plus 5B/57);
  - liquid 0 % (usage 4034521): readout B shows "0" at 255 with the tens digit blanked, and no
    liquid-bar segments;
  - full battery bar 5F..56 and icons 46/47 at 255;
  - mode-1 icon 67/6B/66 + 8C/8B/87/86 at 255.
- `g_full_ms` (0x2000015C) went 306220 → 310457 in the ~4 s between dumps. After 600 s at 100 %
  the firmware sets g_sys_flags bit5 (0x200000F0) and blanks the panel.

## Screens and animations (all ticks are 1 ms)

| function | what it shows |
|---|---|
| `home_screen` fn_08004EA8 | `pls_fill(0)`, readout A = battery % (255), readout B = liquid % + bar (255), theme ring + icon at 100 %, battery bar. In mode 0: everything off. |
| `charging_screen_tick` fn_0800131C | see above. Mode 0 shows only the breathing battery bar. |
| `batt_bar_breathing` fn_08000B68 | Full segments are 255. The next segment ramps gamma 0→100 % over 1 s and back over 1 s (2001-tick period). Icon 0x46 on. |
| `boot_rainbow_tick` fn_08001818 | 4 s of battery bar + rainbow. |
| `power_on_intro_tick` fn_08004F00 (screen 1) | The 6 icon groups fade in one per 100 ms while the ring wipes in (`ring_wipe_in`, 0-700 ms). The ring wipes out from 700 to 1500 ms. Then the icon clears, the home screen is drawn and the ring goes off. |
| `shutdown_sweep_tick` fn_080015AC (screen 4) | At 1 ms all 64 singles go on and the ring off. Every 100 ms one of 29 groups goes dark. At 3001 ms the frame is blanked and `g_ui_state` = 6. |
| `puff_wipe_tick` fn_08001890 | The ring fills from both ends in the theme colour over 1.3 s, holds until 2.1 s, then repeats. `g_puff_anim_done` = 1 after each pass. |
| `ring_fade_tick` fn_0800190C | The ring in the theme colour fades 255→2 over 1 s, stays off for 100 ms, then repeats. |
| `ring_theme` fn_08001998 | The ring in the theme colour. |
| `ui_screen_tick` fn_080019C4 (g_ui_state) | 0 = ring + mode-1 icon off, then 6. 1 = intro. 4 = shutdown. 2, 3, 5, 6 and ≥7 = nothing. |
| `show_code_a(9,100)` + `show_code_b(15,100)` | used by fn_08001D6C: a "09"/"15" code screen (meaning unknown). |

- Theme: g_mode 2 = orange 0xFF1500 + mode-2 icon; 1 = green 0x00FF00 + mode-1 icon.
- Liquid remaining % = 100 - (usage - 80000) / 23000, floored at 0. BD0053 used 27000.
- Bars: for battery, >80 → 5, >60 → 4, >40 → 3, >20 → 2, >0 → 1. The charging bar instead
  shows 5 only at ≥100 and 1 at >20.

**Stale-register quirk:** `puff_wipe_tick`, `ring_fade_tick` and `ring_theme` read the colour from
r4, and `power_on_intro_tick` from r5. Stock only loads that register when g_mode is 1 or 2, so for
any other g_mode the colour is whatever the caller left in it. The C keeps this exact with a 4-line
naked shim that passes r4/r5 to the C body. A C-only image should use a defined default instead (0
= off is the obvious one).

## Open questions

- The physical arrangement of the RGB LEDs is not confirmed. The tables point to a **ring of 26**
  in `ring_set` numbering:
  - the wipe starts at the opposite LEDs 6 and 19 and spreads both ways;
  - the fill-from-ends starts at the 25|0 junction and meets at 12|13.
  `ring_fill` LED 0 (outputs 0x18-0x1A) is outside this ring; it may be a separate LED, or the
  firmware simply misses it.
- `show_code_a` uses 0x57/0x56 for the "1" and clears 0x5C, but `show_batt_pct` uses 0x5B/0x57,
  and 0x56/0x5C are battery-bar segments. This could be a vendor mistake or a different glyph; it
  needs the panel to check.
- What the "09"/"15" code screen in fn_08001D6C means.
- `power_curve` fn_08000B3C is a UI-style helper used by the heater code (fn_080050F0); it
  belongs with the power module semantically.
