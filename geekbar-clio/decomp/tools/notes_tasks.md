# Module `tasks`: button_task, ui_housekeeping, session_task

The three per-loop tasks `app_main` calls before the UI state switch (`iwdg_kick -> button_task ->
ui_housekeeping -> session_task -> pod_power_task -> switch (g_ui_state)`). Each is gated on a flag
bit that the 250 Hz TIM16 callback (`HAL_TIM_PeriodElapsedCallback 0x08005414`) sets, so each body
runs **once per 4 ms tick**; "tick" below always means 4 ms. 50 ticks = 200 ms, 100 = 400 ms,
1500 = 6 s, 3000 = 12 s.

Ported: `src/tasks.c`, `include/tasks.h`. Tests: `tools/equiv.py src/tasks.c` (random state) and
`tools/tasks_cov.py` (planted state + stock instruction coverage: 805/809 for session_task, the 4
unreached instructions are a provably dead test, see below; 186/186 and 224/224 for the others).

## What the TIM16 tick provides (read from 0x08005414, for context)

| variable | meaning |
|---|---|
| `0x20000198` g_tick_flags | bit0, bit1 (button poll), bit6, bit7 (housekeeping) set every tick; bit2 = "home screen drawn" (set by ui_home after it clears the screen); bit3 = press latched (button_task); bit4 = click timer running (counts `0x200002C8`) |
| `0x2000019C` g_tick_flags2 | bit0 session_task due, bit1 pod_power_task due |
| `0x200002AC` g_hold_ticks | ticks PA0 has been **low** (pressed), capped at 65000; zeroed while high |
| `0x200002B0` g_release_ticks | ticks PA0 has been **high**; zeroed while low |
| `0x200001B0` g_evt_flags | bit5 = 50-tick timer armed (`0x200001C6` counts; at > 50 the tick clears bit5 and sets bit4); bit4 = redraw request |
| `0x200002C0` g_idle_ctr | +1 per tick, the sleep timer (>= 1900 -> STOP, see README) |
| `0x20000228`, `0x20000278/27C/280` | per-screen tick counters the tasks zero on events |

The tick also increments `0x20000298` only while `g_chg_state == 0`, i.e. a "time off the charger".

## Variables these tasks share (corrections to fw_ram.h / README)

* **`0x2000036C` is NOT the battery millivolts.** It is a 16-bit **charger state**: 0 = no charger,
  1 = charging, 2 = charge complete / full. `batt_pct_from_mv` picks the charge or discharge mV
  ladder with it, the TIM tick and fn_08002104 test it for `== 1`. The battery millivolts are the
  32-bit **`0x200002D0`** (written by `battery_read`, compared against 3450/3500/3550/4250/4350 here).
  `fw_ram.h` has these two swapped/misnamed (`g_batt_mv` at 0x36C, `ram_02d0` as u16).
* `0x200002D4` ("g_pod_w2", pod frame bytes 3..4) is the **pod-reported voltage in mV**: compared
  with 4030 and 4150 only. `0x20000352` is the pod-reported percentage (u16 here).
* `0x2000034C` g_batt_pct is read/written as **u16** in all three functions; `g_ui_state 0x20000324`
  only as a **byte** (the upper bytes are never written here).
* `0x200001E5` ("g_charger_flag") behaves as a **battery-empty latch**: session_task sets it to 1
  when the battery is found empty with a pod to charge, and refuses to power the pod while it is
  set; `ui_housekeeping` clears it when a charger is plugged in, and so does the EXTI line-11
  handler. Proposed name `g_batt_empty`.
* `0x200001CC` g_flags: bit1 = pod attached (set by the USART2 ISR on the first valid frame),
  bit6 = on charger / sleep inhibit (set by ui_housekeeping on charger detect).
* `0x20000380` / `0x20000370` are the live NVM fields f3 / f4 that `nvm_write` persists (not the RAM
  copies `g_nvm_f3/f4` at 0x458/0x45C that `nvm_load` fills): f3 += 5 per tick while a pod session
  is up (`g_pod_online == 0x10`), f4 += 4 per tick while the powered pod is charging and +4 per
  received frame. So f3 = session time in 20 ms units, f4 ~ pod charge time in 16 ms units.
  (Live record had f3 = 1115, f4 = 4156.)
* `0x200007CE` g_pod_online (pod link state, goes into the TX frame via pod_link_task):
  0 = none, 0x10 = session (set on charger detect by ui_housekeeping and by the USART2 ISR),
  0x20 = pod rail powered, waiting (set by session_task state 1).
* `0x200007D4` g_sess_state: the session_task state 0..3 (below). `enter_stop`, `ui_state7` and
  `pod_power_task` also write it.
* Pod struct `0x20000704`: `[0..1]` u16 ticks the rail has been on, `[2..3]`/`[4..5]` pod_power_task
  wait / ch9-good counters (zeroed by session_task while the rail is on), `[6]` "rail good" flag,
  `[7]` PA6 state (pod_power_on/off), `[8]` 0x80 = pod_power_task is sequencing the rail
  (session_task is idle meanwhile; pod_power_task runs **only** while it is 0x80).

## ui_housekeeping (0x08001024): charger plug / unplug on PA11

Skipped entirely in UI state 2 (blank screen). Gated on g_tick_flags bit7. **PA11 low = charger
present** (the sleep code uses pin 11 as the EXTI wake source for the charger; its handler clears
the battery-empty latch).

* `g_chg_state == 0` (no charger): PA11 high -> nothing. PA11 low -> zero the unplug counter and
  `0x200001E0`, count `0x20000215`; once it has been low for **> 60 ticks (~250 ms)**:
  - clear the low-battery bookkeeping (`0x200001DC` events, `0x200001E4/E6`, the empty latch
    `0x200001E5`), set **g_flags bit6** (sleep inhibit), g_sess_state = 0, zero the screen timers
    (0x228, 0x278, 0x27C, 0x280), clear g_tick_flags bit2 (home needs redrawing);
  - `g_chg_state = 2` if the gauge is already >= 100 %, else **1**;
  - `nvm_load(slot)`, `g_chg_level 0x368 = 1`, `g_pod_online = 0x10`, hold counter 0, zero the
    first 10 bytes of the pod struct, `fill_rect(0,0,80,160, 0x0070B0)` (teal full-screen),
    `0x2000025D = 0`, UI state 0, idle counter 0.
* `g_chg_state != 0` (on charger): PA11 low -> zero the unplug counter `0x20000214`. PA11 high ->
  `0x200002FD = 0`, count `0x20000214`; after **> 100 ticks (~400 ms)** high:
  - if the battery reads full (gauge >= 100 **or** `g_batt_mv > 4250`) **and** a pod session is up
    (`g_pod_online == 0x10`): just `g_chg_state = 2`;
  - else if no pod is online (`g_pod_online == 0`): full reset to idle: clear bit2, UI state 0,
    idle 0, 0x280 = 0, g_sess_state = 0, `0x200001AC &= ~0x40`, unplug counter 0,
    `0x200001B4 &= ~2`, **g_chg_state = 0**, `fill_rect(0,0,80,160, black)`;
  - (pod online but not in session state 0x10 / not full: state unchanged);
  - then `nvm_load(slot)` and **`nvm_write()` if the stored % differs from g_batt_pct** (the gauge
    is persisted on unplug). Note the unplug counter is a byte and is only reset by the full-reset
    branch, so in the other two branches this check repeats every tick until the counter wraps
    (stock behaviour, kept).

Only ui_housekeeping writes `0x200001E0`, `0x200001E4`, `0x200001E6`, `0x2000025D`, `0x200002FD`
(all zeroed, never read anywhere per ramscan): dead variables.

## button_task (0x080019CC): PA0, debounce and single-click gesture

Gated on g_tick_flags bit1. `HAL_GPIO_ReadPin(GPIOA, PIN0)`: **0 = pressed**.

* **Press**: pin low **and** `g_hold_ticks > 5` (held > 20 ms, the debounce): if bit3 (latched)
  is clear, latch it and, once per press: `0x228 = 0`, `g_idle_ctr = 0`, `0x200001A0 &= ~1`;
  if g_tick_flags bit2 ("home drawn") is set it is consumed (cleared) and the press is **not**
  counted, otherwise `g_click_count 0x2BC = 1` if it was 0; `0x280 = 0`.
* **Release**: pin high, *or* pin low but `g_hold_ticks <= 5` (bounce), with `g_hold_ticks == 0`:
  unlatch bit3, `0x200001D4 &= ~0x10`.
* **Gesture evaluation**, when `g_click_count != 0` and the button has been released for
  **>= 10 ticks (40 ms)**:
  - UI state byte == 13 (never produced by this image) -> cancel;
  - `0x2000035C` (UI animation phase) must be 0, 4 or 8, else cancel;
  - `g_click_count` must be exactly 1, else cancel (2+ presses within the 40 ms window = cancel;
    there is no double-click action);
  - **single click**: arm the redraw timer if not armed (`0x1B0 |= 0x20, |= 0x10`, `0x1C6 = 0`),
    `nvm_load(slot)`, `g_mode = nvm.mode`; **`g_mode = (g_mode >= 3) ? 1 : g_mode + 1`** (cycle
    1 -> 2 -> 3 -> 1; 0 -> 1), `nvm_write()` (persists the mode), `0x200001E7 = 0`, **UI state 8**
    (the mode / battery-% screen), `0x280 = 0`, `g_click_count = 0`.
  - cancel: `g_click_count = 0`, `g_click_timer 0x2C8 = 0`, g_tick_flags bit4 cleared.
* There is **no long-press decoding here**: the "13" in the README's "5/10/13" is the UI-state
  compare, not a hold threshold. Long holds are handled elsewhere via `g_hold_ctr 0x200001E3`
  (>= 11 -> sleep in ui_home; >= 11 -> `g_pod_online = 0` in session state 3; nvm_write marks the
  record with 0x666 instead of 0x444 when >= 11 or idle >= 1900).

## session_task (0x0800126C): pod power / charge-state machine

Gated on g_tick_flags2 bit0; returns at once while `pod_seq 0x70C == 0x80` (pod_power_task owns
the rail then).

### Per-tick bookkeeping (always, before the state machine)

1. If the rail has been on > 100 ticks: `pod_rail_flag [6] = (g_pod_online == 0x10) ? 0 : 1`.
2. If `g_chg_state == 1` or `pod_powered [7] == 1`: `[0] += 1`, `[2] = [4] = 0`; else `[0] = 0`.
3. `0x380 += 5` while `g_pod_online == 0x10`; `0x370 += 4` while `g_pod_online == 0x20 &&
   g_chg_level == 1`; `0x370 += 4` when `g_rx_state 0xCC == 1` (a frame arrived this tick).
4. Return if UI state is 1, 2 or 7, or `0x200001A0` bit0 is set.
5. Unless the empty latch is 1:
   - **fresh pod frame** (`g_rx_state == 1`): if `0x280 > 1500` (6 s into the screen) the frame is
     marked stale (`g_rx_state = 2`) and we fall through; otherwise: **if battery >= 3500 mV (and
     not empty) -> `pod_power_on()`** (when latch == 0), else `g_rx_state = 0`; then
     `g_chg_level = pod% < 100 ? 1 : 2`; **return**.
   - else, if a pod is online or charging or `g_chg_level == 1`: `g_idle_ctr = 0` when `[8] == 0`
     (pod activity keeps the device awake).
6. `0x200007B4 += 1`; every **400 ticks (1.6 s)** call `fn_08002104` (power module: gauge timers).
7. `switch (g_sess_state)`.

### State 0: idle (rail off), deciding

* In a session (`g_pod_online == 0x10`):
  - pod mV > **4150** for **> 50 ticks** -> pod full: `g_chg_level = 2` (if < 2), pod% = 100.
  - battery mV > **4350** for **> 50 ticks**, gauge < 100 -> gauge **+1 % whenever
    `0x280 % 3000 == 0`** (once per 12 s of screen time); counter reset once the gauge is 100.
* `[8] == 0x80`, or `g_chg_state == 1` with g_flags bit6 (on USB, charging): `bl_on()`, done.
* Otherwise **`pod_power_off()`**, then:
  - **no pod attached** (g_flags bit1 clear): `pod_power_off()` again, `bl_on()`, `g_chg_level = 0`
    unless it is 2, `0x29C = 0`.
  - pod attached: count `0x29C`; act only when it passes **100 ticks (400 ms)** (then reset):
    * if `g_chg_level == 2` and pod mV < 4030 and pod% < 100 -> `g_chg_level = 1` (pod drained);
    * if `g_chg_level == 2`: `bl_on(); pod_power_off();` (pod full, keep showing it);
    * if `g_pod_online != 0`: nothing (the link is up, the frame path above handles power);
    * **battery > 3550 mV**: if `g_chg_level == 0 && pod mV < 4030`, or pod mV < **4150**:
      `g_chg_level = pod% < 100 ? 1 : 2`, **-> state 1** (power the pod). Else (pod >= 4150):
      `g_chg_level = 2` unless on USB, request a redraw (0x1B0 bit4).
      (The stock asm has a second test "pod mV < 3650 -> empty, else gauge == 0 -> ok" after the
      3550 compare; it is unreachable, mV <= 3550 is always < 3650. Those 4 instructions at
      0x08001550..0x08001556 are the only stock code tasks_cov cannot reach.)
    * **battery <= 3550 mV**: empty with a pod to charge: `0x7CF = 1`, `g_chg_level = 0`,
      **gauge = 0**, `nvm_load` + `nvm_write` if the stored % differs; then, if the latch was clear:
      latch = 1, arm the redraw timer, **-> state 3**, `0x1DC += 1` (empty events),
      `pod_power_off()`, zero 0x280/0x278/0x27C, `0x1E7 = 8`, **UI state 2** (blank screen).

### State 1: power the pod

* On the charger (`g_chg_state == 1`) the empty latch is cleared first.
* Latch set (battery empty): latch = 1, `g_chg_level = 0`, arm redraw timer, zero 0x280/278/27C,
  **pod% := `0x20000350`** (the % to display), `0x35C = 0`, gauge = 0, `nvm_load` + conditional
  `nvm_write`, `0x1E7 = 8`, UI state 2, **-> state 3**.
* Latch clear: **`pod_power_on()`**, `g_pod_online = 0x20`, **-> state 2**.

### State 2: rail on, charging the pod

* On USB and charging (`g_chg_state == 1` and bit6): stay, nothing else.
* **Pod full** (pod mV > 4150 or pod% == 100) for **> 100 ticks**: `g_chg_level = 2` unless on
  USB, **-> state 3**, `pod_power_off()`, redraw request if level 2.
* Any charger state other than 0: reset both counters, stay.
* Battery > 3450 mV and (> 3550 or gauge != 0): fine, reset the low counter.
* Battery **<= 3450 mV**, or 3451..3550 with the gauge at 0, for **> 50 ticks (200 ms)**: if the
  latch is clear: `pod_power_off()`, `g_chg_level = 0`, gauge = 0, `nvm_load` + conditional
  `nvm_write`, latch = 1, **-> state 3**, `0x7CF = 1`, zero 0x280/278/27C, `0x1E7 = 8`, **UI state
  2**, arm the redraw timer.

### State 3: done (pod full or battery empty)

* Only: `g_hold_ctr 0x1E3 >= 11` (long hold) -> `g_pod_online = 0`. Leaving state 3 is done by
  others: ui_housekeeping (charger events -> 0), pod_power_task (`[8]` sequencing done -> 0 or 3),
  enter_stop / ui_state7.

### Summary: when is the pod rail (PA6) on?

* On: by the fresh-frame path when battery >= 3500 mV and the latch is clear (any state), and by
  state 1 (after state 0 decided the pod needs charge and the battery is > 3550 mV).
* Off: every tick in state 0 unless on USB-charging (the rail is simply held off while idle),
  on pod full in state 2 (> 100 ticks above 4150 mV / 100 %), on battery empty (<= 3550 idle,
  <= 3450 while charging, 200 ms debounce), and before STOP (enter_stop).
* Note `pod_power_task` re-asserts PA6 and verifies ch9 > 2400 mV while `[8] == 0x80`; that
  sequencing state is set outside this module (USART2 ISR / fn_08001bb4).

### What gets persisted (via nvm_write, record `{AA55AA55, pct, mode, f3, f4, f5, f6, 12345678}`)

* `pct` = g_batt_pct (u16 at 0x34C): written on charger unplug, on every battery-empty event
  (forced to 0 first), always conditional on differing from the stored value, except
  button_task's write which is unconditional (and carries the new mode).
* `mode` 0x1FD: cycled by the single click.
* f3 / f4: the live counters 0x380 / 0x370 above.
* f5 = slot counter (nvm_write), f6 = 0x666 if going to sleep (hold >= 11 or idle >= 1900) else 0x444.

## Thresholds, all in one place

| constant | where | meaning |
|---|---|---|
| 1500 (0x5DC) ticks | fresh-frame path | frame counts as stale when the screen is > 6 s old |
| 3000 (0xBB8) ticks | state 0 | gauge +1 % every 12 s of screen time while > 4350 mV |
| 400 ticks | pre-switch | fn_08002104 period (1.6 s) |
| 3450 (0xD7A) mV | state 2 | battery low while charging the pod (3450..3550 ok only if gauge != 0) |
| 3500 (0xDAC) mV | fresh frame | minimum battery to power the pod on a frame |
| 3550 (0xDAC+50) mV | state 0 | minimum battery to start charging an attached pod |
| 3650 (0xDAC+150) mV | state 0 | dead test |
| 4030 (0xFBE) mV | state 0 | pod below this = needs charge |
| 4150 (0xFBE+120 = 0x1036) mV | states 0, 2 | pod above this (50 / 100 ticks) = full |
| 4250 (0x109A) mV | ui_housekeeping | battery above this on unplug = treat as full |
| 4350 (0x10FE) mV | state 0 | battery above this for 50 ticks lets the gauge climb |
| 5 / 10 ticks | button_task | press debounce / release window |
| 60 / 100 ticks | ui_housekeeping | charger plug / unplug debounce |
| 50 / 100 / 100 ticks | session_task | pod-full, nopod, state-2 counters |
| 11 | state 3, nvm_write | long hold (g_hold_ctr) |

## Open questions

* What sets `g_pod_online` to 0x10 besides ui_housekeeping (USART2 ISR presumably on a valid
  frame) and who sets `[8] = 0x80` -- outside this module.
* `0x20000350` (pod % shown when the battery is empty in state 1) is written by app_main and
  ui_state1 only; its meaning is for the UI module.
* The 0x0070B0 full-screen colour on charger detect (RGB888 0x00,0x70,0xB0: teal) is drawn
  without clearing `g_ui_state`'s upper bytes, which no code ever writes anyway.
* `fn_08002104` (every 400 ticks) belongs to the power module; it touches 0xD0..0xDC, 0x344/346,
  0x2CC and calls batt_pct_from_mv, i.e. gauge timing.
