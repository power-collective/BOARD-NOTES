# ui module -- notes for a person

Geekbar Clio Platinum battery pod, 80 x 160 TFT (NV3023-class) on SPI1. The seven functions in
`src/ui.c` are the UI state handlers that `app_main` dispatches on `g_ui_state` (0x20000324),
plus `fn_08001bb4`, which `app_main` calls on the slow tick (bit 0 of 0x20000198) after the
switch -- it is a rail monitor, not a state handler (`pod_rail_monitor` proposed).

Everything below was read from `src/fw.S` and verified by emulation (`tools/equiv.py`,
`tools/ui_cov.py`). Nothing was measured on hardware in this step.

## Timing model

* All handlers start with: `if (!(0x200001B0 bit0)) return; clear bit0; 0x20000280++`.
  Bit 0 is the 250 Hz tick (TIM16 period callback). `0x20000280` = `g_scr_ticks`, ticks spent in
  the current screen; every state transition zeroes it. One tick = 4 ms.
* Phases are tested with `g_scr_ticks % N == N-1` (or `== 1`), so "every N ticks".
* Every screen arms `g_tick_flags` bits 4 and 5 and zeroes the u16 `0x200001C6` once (not while
  bit 5 is set), each at a different phase: home % 51, puff % 126, message % 100, after-puff
  % 101, battery % 51. The consumer is the TIM16 callback (not in this module).
* `g_hold_timer` (0x2000029C) is set to 500 or 200 on the way out of a screen; its consumer is
  elsewhere (session_task / pod_link_task).

## Argument layouts (from the call sites and the callee prologues)

| function | registers | notes |
|---|---|---|
| `fill_rect(x, y, w, h, rgb)` | r0..r3, rgb at `[sp,#0]` (read as `[sp,#48]` after its push + sub) | the 82-call-site primitive |
| `draw_number(x, y, value, mode)` | r0..r3 | value is a byte (`ldrb`); mode 1 draw, 0 erase; at y == 17 with `g_flags` bit 1 clear it draws "--" (pod absent) |
| `draw_digit(x, y, value, mode)` | r0..r3 | large 10 x 14 segment digits; value 10 / 11 at boot are two letters |
| `draw_icon(x, y, value, mode)` | r0, r1, r3; value in r2 (`[sp,#20]` inside) | 5 bars 10 x 13 at x + 14 i; value / 20 bars lit; y 53 (pod) / 134 (battery) |
| `fn_08002840(arg)` | r0 saved in r4, never used | fills (0,28,80,132) in the mode colour and flushes the queue with `lcd_fill_dma` |
| `ch9_read()` | returns u32 | (sum of `g_adc_buf[1,3,5,7]`) / 4 -- the four ch9 (PB1) samples |
| `bl_on()`, `batt_gauge_update()`, `enter_stop()` | none | asm, other modules |

`lcd_fill_dma(queue, ...)` dereferences `*(0x2000042C)` as a pointer to a rectangle queue
(`{head, tail, full, capacity, entries[16 B]...}` at 0x20000C04, set up by `clocks_init`), which
is why random RAM faults inside `fn_08006c2a`; `tools/ui_cov.py` plants the pointer.

## Colours

The constants are passed to `fill_rect` as 24-bit words and converted by `rgb888_to_565`
(0x08002940). Treat the nibbles as R:G:B 8:8:8 with care: the panel animation adds `0x6400`
per step and `0x1180` on top, which is not channel-clean (G overflows into R after a few steps),
so the designers were tuning numbers, not colours.

| constant | where |
|---|---|
| `0x000000` | black (blanking, header band) |
| `0x0070B0` | whole screen when "charging" (home, after-puff) |
| `0x1E5950` | header box (1,3,46x15) behind the battery number |
| `0x1E5698` | header box (1,17,29x12) behind the pod number |
| `0x006EF0` | 16x14 caps at (56,28) and (56,108) beside the big digits |
| `0x08A6B8` / `0x00D6B8` / `0x1076B8` | puff-panel base, mode 1 / 2 / 3 (mode 0: base 0) |
| `0x19D6B8` / `0x1846B8` / `0x1B66B8` | battery-screen base, mode 1 / 2 / 3 |
| `0x1B1438` / `0x198438` / `0x1CA438` | `fn_08002840` static panel, mode 1 / 2 / 3 |
| `0x1CF6B8` | message codes 1 and 8 |
| `0x1DBEB8` | message codes 2, 4 and 7 |
| `0x1D5AB8` | message code 3 |
| `0x1E3D98` | message code 6, band (0,60,80,40) |
| `0x1E22B8` | message code 5, band (0,60,80,43) |
| `0x1E64CE`, `0x1E602A` (- 0x84 per digit value), `0x1E5EB4` | inside `draw_number` |
| `0x6518`, `0x6400` (+ 0x119 per digit value) | inside `draw_digit` |
| `0xD5B4` (y 53), `0xD4B0` (y 134) | inside `draw_icon` |

## Screens

### State 4 -- boot (`ui_state4_boot`, initial state)

* tick 1: `0x2000043D = batt% / 10`, `0x2000043E = pod% / 10`; `draw_digit(0,80,10,1)`,
  `draw_digit(30,80,11,1)` (two large glyphs, a logo).
* tick 300: `fn_08002840(0)` mode panel, battery number at (46,4) with box (1,3,46x15), pod
  number at (46,17) with box (1,17,29x12).
* tick 800 (3.2 s): if `HAL_GPIO_ReadPin(GPIOA, pin 0)` == 1 then `g_idle_ctr = 2249`
  (overwritten at once); `g_ui_state = 0`, `g_scr_ticks = 0`, **`0x200001D4 bit 2 cleared`**
  (this is what lets `app_main` start running `button_task` / `ui_housekeeping` / `session_task`
  / `pod_power_task`), `g_idle_ctr = 1500` (so an untouched unit sleeps 400 ticks = 1.6 s
  after the boot screen).
* **README correction:** this handler drives no GPIO. The "PB0/PF1 low" of the board notes is
  not here (no `HAL_GPIO_WritePin` call; the only pin access is the PA0 read).

### State 0 -- home (`ui_home`)

Header: battery % at (46,4), pod % at (46,17), boxes as above. Panel: `fn_08002840` mode
colour. "Charging view" = `0x2000036C (u16) != 0 && g_flags bit 6`.

* tick 1: `memclr(0x20000441, 8)`, animation block 0x20001024..0x20001033 zeroed,
  `g_shown_batt = batt%`, `g_shown_pod = pod%`. No pod fault (`g_pod[8] == 0`) and charging
  view -> whole screen `0x0070B0`; else panel + header.
* tick 10001 (40 s): screen black unless `g_link_stats[26] == 16`.
* `% 500 == 1` (every 2 s): `batt_gauge_update()` -- called **twice** (two identical checks,
  before and after the pod-fault block; both run).
* while `g_pod[8] == 0`:
  * ticks >= 2000 (8 s): if `g_link_stats[26] == 16 && bit 6` the blank flag (0x20000198 bit 2)
    is cleared, otherwise (once) screen black + flag set.
  * ticks < 2000 or charging view, every 71 ticks (284 ms): `g_shown_*` steps by 20 towards
    the real % (jumps to the real value when it passes 100; forced 100 when the real value is
    >= 100), then
    * pod connected + charging view: caps at (56,28) and (56,108), `draw_icon(6,134,shown_batt)`,
      `draw_icon(6,53,shown_pod)`, big `draw_digit(25,108,batt%)`, `draw_digit(25,28,pod%)`;
      `0x354/0x356` = the values drawn;
    * pod connected, not charging: if batt% or pod% changed since last drawn, repaint the battery
      box and both header numbers;
    * no pod + charging view: `draw_digit(25,108,batt%)`, `draw_icon(6,134,shown_batt,1)`,
      `draw_icon(6,53,shown_pod,0)` (erase), cap at (56,108);
    * no pod, not charging: battery number only.
* `% 51 == 50`: arm tick flags, unless 0x200001D4 bit 2 (suspended).
* `g_ui_events` (0x200001A0): bit 0 clear -> `0x200001A4 |= 1` ("button released" latch).
  bit 0 set -> `g_idle_ctr = 0`, unblank flag cleared, then with the latch set:
  bit 1 -> state 1; bit 2 -> message 1; bit 3 -> message 2; bit 4 -> message 3; bit 5 ->
  message 4; none of them -> message 4 (`g_scr_ticks = 0` each time). Return.
* **Sleep decision** (bit 0 clear): only when `g_flags bit 6` is clear (rail down / not on
  charger), and `g_hold_ctr (0x200001E3) >= 11` **or** `g_idle_ctr (0x200002C0) >= 1900`
  (7.6 s). Then `g_nvm_f6 (0x464) = 0`, `g_idle_ctr = 0`, `0x29C = 0x278 = 0x27C = 0`,
  `enter_stop()`. After wake: `0x200001E2 = 2` if a pod is connected else 0, `g_scr_ticks = 0`,
  and if `g_charger_flag == 0` the 40-byte link block 0x200007B4 is cleared.

### State 1 -- puff (`ui_state1`)

Entered from home / after-puff on `g_ui_events` bit 1. `g_idle_ctr` held at 0.
`0x20000370 += 6` per tick while `g_link_stats[32] != 0` and `0x36C == 0` (puff-time
accumulator; NVM field f4).

* tick 1: `g_msg_code = 0`, animation block zeroed, base colour by `g_mode`, panel
  `fill_rect(0,28,80,132, base + 0x1180)`, header black, numbers, boxes, `dir = 1`.
* every 25 ticks (100 ms): breathing -- step 0..19 up then down (dir 1/2, `cycles++` at the
  bottom), `rgb = base + step * 0x6400`, panel in `rgb + 0x1180`, boxes and numbers redrawn.
  One full cycle = 38 steps = 3.8 s.
* exits: events bit 2..5 -> message 1..4; **bit 0 clear -> state 7** with `0x29C = 500`,
  `g_ui_events = 0`.
* `% 126 == 125`: arm tick flags. Pod disconnected (`g_flags` bit 1 clear) -> state 0,
  `g_ui_events = 0`, `0x20000350 (u16) = 0`.

### State 7 -- after the puff (`ui_state7`)

Same animation (continues the block, no reset). `g_idle_ctr` held at 0.
`% 250 == 1`: `batt_gauge_update()`.

* events bit 1 -> state 1 again.
* `0x36C == 1 && bit 6`: at ticks >= 1000 (4 s): `0x29C = 200`, `g_link_stats[32] = 0`,
  `bl_on()`, state 0.
* else tick == 1000, `g_msg_code == 0`, `g_charger_flag == 1`: unblank, `0x29C = 200`,
  `bl_on()`, `g_idle_ctr = 0`, `0x278 = 0x27C = 0`, `0x368 = 0`, **battery % (u16 at 0x34C)
  = 0**, message 8, `g_link_stats[32] = 3`, state 2.
* else ticks >= 2000 (8 s): charging view and no pod fault -> whole screen `0x0070B0` and
  `g_scr_ticks = 0`; otherwise `g_scr_ticks = 1900` and blank flag set. Then `0x29C = 200`,
  `bl_on()`, blank flag cleared, `g_idle_ctr = 0`, state 0.
* `% 101 == 100`: arm tick flags.

### State 2 -- message (`ui_state2`)

`g_idle_ctr`, `0x2A0`, `0x228` held at 0; `0x27C++` per tick.

* tick 1: black, then by `g_msg_code`: 1, 8 -> `0x1CF6B8` full; 2 -> `0x1DBEB8`; 3 ->
  `0x1D5AB8`; 4, 7 -> `0x1DBEB8`; 6 -> band (0,60,80,40) `0x1E3D98`; 5 -> band (0,60,80,43)
  `0x1E22B8`; 0 or others: stays black.
* `% 100 == 99`: arm tick flags.
* after 750 ticks (3 s; 500 = 2 s for codes 5/6): code 8 -> `g_hold_ctr++` (so repeated
  "message 8" screens eventually trigger sleep at 11); `0x29C = 200`, `g_scr_ticks = 0`,
  code 0, blank flag cleared, `g_idle_ctr = 5000 if 0x36C == 0 else 0` (5000 > 1900: the home
  screen sleeps on its next idle tick when nothing is active), `0x29C = 500`, `bl_on()`, state 0.

Message code sources: 1..4 button events (bits 2..5 of 0x200001A0, button_task / UART ISR),
5/6 not set in this module, 7 `pod_rail_monitor` (rail collapse), 8 charger seen in states 7/8.

### State 8 -- battery screen (`ui_battery_screen`)

`0x228` and `g_idle_ctr` held at 0.

* tick 1: `g_msg_code = 0`, animation reset with the mode colour (`0x19D6B8` / `0x1846B8` /
  `0x1B66B8`), header band black + numbers + boxes.
* `% 51 == 50` (every 204 ms): step up to 3, panel `base + step * 0x6400 + 0x1180` (a 4-shade
  wipe), arm tick flags.
* ticks > 250 (1 s): `g_scr_ticks = 0`; no message pending and `g_charger_flag == 1` ->
  `0x278 = 0x27C = 0`, `0x368 = 0`, battery % (u16) = 0, message 8, state 2; else state 0.
  Nothing in this module enters state 8 (the mV ladders at 0x080091A0 are not referenced here;
  the README's "state 8 uses the mV tables" must come from whoever sets state 8).

## `fn_08001bb4` -- pod_rail_monitor (slow tick)

`mv = ch9_read()` (PB1, same scale as `pod_power_task`'s 2400 mV test). Does nothing when
`g_pod[8] == 0x80` (fault latched) or a message is on screen.

* `g_flags bit 6` set: drop detector on `{u8 cnt @0x6F8, u32 last @0x6FC, u32 now @0x700}`:
  `now = mv`; `now > last + 50` -> `cnt = 0, last = now`; `now + 50 < last && 1800 < now < 2700`
  -> `cnt++ (max 9), last = now`. Bit 6 clear: block zeroed.
* bit 6 clear: `mv > 2800` on 21 consecutive calls (`0x166`) -> **bit 6 set**; else `0x166 = 0`.
* bit 6 set, `mv < 1800` on 30 consecutive calls (`0x168`): `g_pod[8] = 0x80`, message 7,
  bit 6 cleared, `g_idle_ctr = 0`, `0x36C = 0`, screen black, `g_link_stats[26] = 0`.
* bit 6 set, `mv > 1800`, `cnt > 3`: `0x166 = 0x168 = 0`, `g_link_stats[26] = 0`, unblank,
  header band black + numbers + boxes, state 0, `g_idle_ctr = g_scr_ticks = 0`,
  `g_link_stats[32] = 3 if g_charger_flag else 0`, `0x214 = 0`, `0x1B4 bit 1 cleared`,
  `0x36C = 0`, block zeroed; bit 6 cleared.

So `g_flags` bit 6 is literally "ch9 rail above 2.8 V for ~21 slow ticks" and is cleared on a
collapse (< 1.8 V) or after 4 counted sags into 1.8..2.7 V. The README calls it "sleep inhibit
(charger)": consistent if ch9 senses the USB/charger-side rail, which also feeds the pod via PA6
(`pod_power_task` watches the same channel after switching PA6 on). Which of the two it is
physically is **open**; the live note "on USB -> bit 6 set" fits both.

## RAM used (all stock addresses; widths as accessed here)

See `tools/proposed_ui.txt` for names. Summary of the ones asked about:
`0x200001B0` tick flags (bit0 tick, bits 4/5 armed); `0x20000280` screen tick counter;
`0x200001E7` message code (u8); `0x2000029C` hold timer (500/200); `0x200001C6` u16 zeroed when
arming; `0x200001A0` UI events (u8 flags, also RMW as u32); `0x20001024` animation block
`{base, step, rgb, dir u8, -, cycles u8, -}`.

Width traps found: `g_ui_state` is written as a **byte** by every handler (`strb`) although
`fw_ram.h` types it u32; `g_batt_pct` (0x34C) is read as a byte for drawing, as u16 for
compares, and **zeroed as u16** by states 7/8; `g_flags`/`g_tick_flags`/`g_sys_flags`/
`0x1A0`/`0x1A4`/`0x1D4` are tested as bytes but modified as 32-bit words.

## Open questions

* What `0x2000036C` really is. `fw_ram.h` calls it `g_batt_mv` (battery_read average), but the
  UI treats it as a small code (== 0 idle, == 1 special, nonzero + bit 6 = "charging view") and
  zeroes it on message 8 / rail events. Possibly the battery_read average is written elsewhere
  and this is a shared u16 -- check `battery_read` / `session_task`.
* Which event sets `g_ui_events` bit 1 (the puff start): `button_task` or the pod frame?
* Who enters state 8 and what sets message codes 5/6 (not this module).
* The meaning of `g_link_stats[26] == 16` ("charging" is a guess from its effect: it keeps the
  home screen lit past 8 s / 40 s).
