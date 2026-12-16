# UI / screens (src/ui.c)

> **Timing correction (integration):** TIM6 is clocked at 24 MHz (APB1 prescaler 4 → timer ×2), so the ISR runs every 504 µs, the tick is 1.008 ms and the slow tick 11.09 ms. Times below that assume 252 µs / 0.5 ms are half the real value. **PB2** is the charger-status input (low = charging), not a button. See ../../XD0007_BOARD.md.


## Display geometry and image addressing (for reuse)
- The stock code draws on an **80 x 160 portrait** surface, origin top-left, x = column 0..79, y = row 0..159
  (lcd module adds the panel's +24 column offset). Full-screen = `(0, 0, 80, 160)`.
- Every picture is a **raw RGB565 big-endian** bitmap in the external SPI NOR, no header; the blitter is
  `fn_08005f4c(x, y, w, h, flash_offset)` and streams `w*h*2` bytes (flash READ 0x03 -> DMA -> SPI1).
  Sizes therefore live only in code / rodata tables:
  - `L_08006e14` 11 x `{72, 72, 0x6400 + n*0x2880}` battery icon frames 0..10.
  - `L_08006e6c` 7 x `{72, 72, 0x22180 + n*0x2880}` juice icon frames 0 (empty) .. 6 (full).
  - `L_08006ea4` 4 x `{80, 160, off}`: [0] = 0x000000 home background; [1] = 0x97D00; [2],[3] = 0
    (g1: [2] = 0xD53E2 "Plugin Background 3"). Only [0] is read by code.
  - literal offsets in code: 0x97D00 plug-in background (80x160); 0x9E100 + n*0x17CA logo wipe frames 0..28
    (35x87); 0x33D00 + n*0x6400 vaping animation frames 0..15 (80x160, fn_08006038 / fn_080047c0).
- Layout of the home screen: background full screen, battery icon 72x72 at **(4, 6)**, juice icon 72x72 at
  **(4, 82)**; logo wipe 35x87 at **(23, 14)**.
- MCU-flash bitmap `L_08006ff0`: 60x32 RGB565 version image drawn at (10, 64) by fn_08005fb4 (variant w:
  70x32 at (5, 64)); readme's "0x7066-0x7E75, 60x30" is this image.
- `L_08006ea4+0x20` holds a 10x15 1-bit digit font 0-9 (one u16 per row): **never referenced** -- the
  stock firmware shows no numbers (no battery %), only icons.
- readme contradiction: 0x97D00 ("Plugin Background 1, unused") **is used** (plug-in screen); the "RAZ logo wipe"
  frames at 0x9E100 are drawn on top of it at plug-in, not at boot. The KRAZE charger wipe (0xDB7E2..),
  "Plugin Background 2/3" and "Battery Bars Animation" are not referenced by variant a code.

## Timebase
- TIM6 IRQ: ARR 12100, PSC 0 -> 12101 clocks = **252 us** at 48 MHz PCLK1. The ISR body runs on every 2nd
  interrupt = **UI tick ~0.504 ms**; a slow tick every 11 UI ticks = **~5.55 ms**.
  (All times below assume this; derived from code, not measured.)
- Per UI tick the ISR sets ram_07f bit7 (fn_08006be0(1)) and ram_080 bit2, increments ram_016 (screen timer)
  and ram_02c (logo pacing). Per slow tick: ram_142 (idle), ram_13c (puff length, while firing) and
  ram_029 (vape animation pacing).
- Main loop: `fn_08004a60` runs the handler of screen `ram_008` once per UI tick. Real pass rate on the home
  screen is limited by drawing (a 72x72 icon is 10 KB, ~7 ms at the 12 MHz SPI1), so the "pass" counters
  below are slower than the tick.

## Screens (ram_008, handler table L_08006de8)
| # | handler | entered by | does |
|---|---------|-----------|------|
| 0 | fn_080065d8 home | timeouts of the others; wake | battery part (fn_0800661c) + juice part (fn_080039c4), see below |
| 1 | fn_08002c28 wake | fn_0800611c (wake from STOP) | steps LCD power-up (reset, SLPOUT, init, DISPON, clear; ram_077 0..13); when ready: screen 4 if ram_000==2 else 0 (home drawn by the power-up step) |
| 2 | fn_08006d34 wake-for-puff | fn_0800611c / fn_0800344c (draw sensor) | LCD power-up, then screen 3, ram_081 bit2 |
| 3 | fn_08006bfc fire | fn_0800344c | heater on, vape animation (fn_080047c0) while PA0 / ram_07f bit5; at puff end: heater off, usage += puff*1.1, screen 10 |
| 4 | fn_080015f4 plug-in | home, when PB2 goes low (once per plug-in, latch ram_080 bit7) | first pass (tick>=2): bg 0x97D00 + logo frame 0, backlight on; then a logo frame every 36 ticks (~18 ms + draw), 29 frames, ram_081 bit4 when done; at 3000 ticks (~1.5 s) home redrawn |
| 5 | fn_08005e48 abort | ADC ISR (overcurrent/low-voltage while firing, 3 branches) | heater off; after 10 ticks with LCD ready: home (drawn if ram_081 bit1 clear). **No error picture.** |
| 6 | fn_08005dd0 | never | as 5 without heater-off |
| 7 | fn_08005b04 | never | same code as 5 |
| 8 | fn_08006798 puff timeout | TIM6 ISR when ram_13c > 905 (~5.0 s puff): usage += 1000 | heater off, home redrawn if needed, screen 0 after 10 ticks |
| 9 | fn_08005fcc version | fn_080040c4 when ram_080 bit5 (fn_0800366c: 5 PB2 low pulses within 1000 ticks ~0.5 s -- factory/test gesture) | black screen + version bitmap, after 2000 ticks (~1 s) home + backlight |
| 10 | fn_080060a8 after-puff | fire screen at puff end | vape animation continues for 2500 ticks ~1.26 s (g1: 3500 ~1.76 s), then ram_13c = 0, home |

Screen entry = set ram_008 then fn_08006808 (ram_016 = 0, ram_07f bit6 "first pass"). Handlers do their
one-time drawing at tick >= 1 (9, 10) or >= 2 (4, 5-8).

## Home screen details
- **Battery icon** = frame `ram_138` (0..10, computed by the battery module) of L_08006e14, redrawn every
  pass while on battery (PB2 high). Frame <= 1: instead **blink** frames 1/0, toggling every 501 passes
  (ram_082 bit1). ram_07f bit3 = (frame == 0) (fn_08002ad8).
- **Charging** (PB2 low = charger present): every 350 passes the battery icon advances (ram_01a, fn_08005d2c)
  from the current level up to 10 and restarts from the level; at frame 10 with level 10 and battery
  voltage (float ram_150) > 4.06 V it stops at full and sets ram_081 bit5 (charged; no more backlight
  re-enable). Charger present also keeps the backlight on (fn_0800376c) and the idle timer from sleeping
  (main loop). Charger absent for > 20 passes: re-arm the plug-in screen, clear "charged".
- **Juice icon** (once per UI tick, ram_080 bit2): level = `fn_080018a4()` =
  `usage >= 228000 ? 0 : 6 - usage/38000` (usage = ram_158, slow ticks x1.1, i.e. 38000 units ~ 3.2 min of
  puffing per step, empty after ~19 min). Only a **decrease** redraws the icon (ram_13a); any change of the
  usage counter saves the 5-byte record to flash 0xF8000 (fn_08004994). Level <= 1: **blink** juice
  frames 1/0, toggling every 51 juice updates (ram_081 bit7).
- fn_08002bc4 (full home redraw): backlight off, background 0x0, battery icon, juice icon, backlight on.

## Flag bytes (ui-relevant bits)
- ram_07f: bit7 UI tick pending, bit6 screen first pass, bit5 heater firing, bit3 battery empty.
- ram_080: bit7 plug-in screen shown (latched while plugged), bit5 version-screen request, bit2 juice tick.
- ram_081: bit7 low-juice blink phase, bit6 keep backlight off, bit5 charged, bit4 logo wipe done,
  bit2 fire screen woke LCD, bit1 home drawn, bit0 PB2 low (debounced, fn_0800366c).
- ram_082 bit1 low-battery blink phase.

## Variants
- g1: fn_080060a8 after-puff animation 3500 ticks (a/w: 2500), and it clears the idle timer ram_142 on
  every animation pass; fn_08006038/fn_080047c0 (not ui.c) advance a frame every 9 slow ticks (~50 ms,
  20 fps) instead of 5 (~28 ms). L_08006ea4[2] = 0xD53E2 (unused). Different version bitmap.
- w: identical ui code; version bitmap is 70x32 at x=5 (fn_08005fb4, lcd module).

## Misc helpers in ui.c
- fn_08005934 / fn_08005b80: bubble-sort u16[n] / u32[n] in place, return mean of all but min and max
  (sum / (n-2), stock microlib divide). fn_08002aac = that over the 8-sample ring ram_172 (ADC).
