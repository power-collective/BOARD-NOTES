# main: board init (fn_080047a8) and the main loop (fn_0800493a)

C version: `src/main.c`, `include/main.h`. Tests: `tools/main_cov.py` (directed) and `tools/equiv.py`.

## Shape of the code

- `fn_080047a8` is entered once from the hidden region at boot. It never returns. It pushes `{r3, lr}`,
  initialises the board, then branches (`b`, not `bl`) to the loop-back point at `0x080057FA`.
- `fn_0800493a` is not a real function. It is the **top of the main loop**: one pass of the loop body
  ends in `bl fn_0800493a` at `0x080057FA`, which Keil uses as a far unconditional branch. The "calls
  itself once" is just that loop-back. Init loads literals from the loop's pools, so the two share a
  slot and are replaced together.
- C keeps the same structure: `fn_080047a8()` → `fn_0800493a()` → `for (;;) main_step();`. Both are
  `noreturn`. The stub at `0x0800493a` is never reached by stock code once both are replaced.
- The C is 3644 bytes, against 4264 for the stock slot. Everything fits in the two freed slots and
  nothing goes to the shared free tail.
- **Stack while looping.** C uses about 80 bytes plus the callees: init 24, loop 8, step 32, helper up
  to 16. Stock uses 8 bytes plus the callees. The steady-state SP observed live was
  0x20000688..0x200006B8, with the stack top at 0x200006D0 and .bss ending near 0x200002A0, so there is
  room. Still, it is 72 bytes more than stock.

## Time base

- `g_tick` (`0x200000CC`, u8) is incremented by the TIM1 update branch of the timer callback
  (`fn_08002360`). That callback also runs the software PWM. Units used below:
  - **T**: one TIM1 tick.
  - **F = 100 T**: the main loop's "fast" work.
  - **S = 1000 T**: the "slow" work, via the /10 divider `0x200000CD`.
- **The TIM1 rate is set in hidden code. Measured live on 2026-12-08, it is T = 100 µs (10 kHz):**
  24 MHz HSI, PSC 23, ARR 99 (see `../../live/LIVE_CHECKS.md`). That gives F = 10 ms and S = 100 ms,
  a 100 Hz PWM (period 100 T), a puff cut-off of 80 S = 8 s and a lock hold of 28 S = 2.8 s.

## Boot sequence (fn_080047a8)

1. Five hidden calls with no arguments, in this order: `0x08001760`, `0x08000604`, `0x080003A0`,
   `0x080006B0`, `0x08000580`. Nothing is passed or used. Clock and HAL set-up is likely, but it is
   not visible.
2. `RCC->APBENR1 |= PWREN` (bit 28), then a read-back. This is the HAL clock-enable idiom.
3. `0x08001400(0x20000120, &{0x0100001D, 1})`: the shape of `HAL_EXTI_SetConfigLine(&hexti, &cfg)`
   with `Line = EXTI_LINE_29` (direct line, LPTIM1 wake-up) and `Mode = interrupt`.
4. NVIC: IRQ 17 (LPTIM1) gets priority 0 and is enabled (`fn_080018ac(17,0,0)`, `fn_08001894(17)`).
5. Two timer handles are started with interrupts (`fn_08002168`):
   - `0x200001B8`: TIM1, used for the tick and the PWM;
   - `0x200001F8`: TIM14, used for the short-circuit watch while firing.

   Both handles are configured elsewhere.
6. ADC init (`fn_080046f4`, ADC1 handle at `0x20000238`).
7. State defaults:
   - `g_chg_recheck = 1`;
   - `g_batt_level (0xDA) = 188`;
   - `g_awake (0xF1) = 10`;
   - per-coil fire counters `0x130..0x132` = 0.
8. `fn_08003aec`: GPIO idle state. PB3..PB8 and PA8/9/11/15 (the charlieplex) are set to analog, and
   their ODR bits are set.
9. `delay(10)` (hidden `0x080013D4`).
10. `g_err_hold (0xF0) = 7` S: draws are ignored for about 0.7 s.
11. `g_draw_inhibit (0xEF) = 1`: a draw held at power-on is ignored until it is released.
12. `g_draw = 0`.
13. **Warm or cold** (see the warm-reset block below).
14. IWDG: handle `0x2000019C = {0x40003000, Prescaler 3 (/32), Reload 3000}`, then `0x080016E0(&h)`.
    A non-zero return calls `0x080002A0`, an error handler by shape. With the 32.768 kHz LSI the
    timeout is 3000 × 32 / 32768 ≈ **2.9 s**. The loop refreshes it on every pass (`0x08001738(&h)`).
15. GPIO snapshot: PA5 → `0xD5`/`0xD3`, PA4 → `0xD6`/`0xD4`. Nothing reads these flags again.
    If PF2 (the button) is high (released), `g_btn_last (0x128) = 1`.
16. The main loop starts.

## Warm-reset block 0x200007F0..0x200007FF

This RAM lies outside .data/.bss, so the C startup does not clear it and it survives a reset.

| addr | name | meaning |
|---|---|---|
| 7F0 (u32) | magic | `0x5555AAAA` |
| 7FC (u32) | magic_inv | `0xAAAA5555` |
| 7F4 | level B | 0..3, coil B (PA3) bar, LEDs 4–7 |
| 7F5 | level C | 0..3, coil C (PA1) bar, LEDs 0–3 |
| 7F6/7F7/7F8 | per-coil value | 100 at cold boot. The readable code only reads them: 0 starts the coil's warning blink, and a non-zero value in all three is needed to skip the warning at fire start. They are probably per-coil life %, counted down by hidden code (see below). |
| 7F9 | coil mask | bit0 = A (PA6), bit1 = B (PA3), bit2 = C (PA1). 1 at cold boot |
| 7FA | fault bits | same bit layout; drives the fault blink |

- **Warm path.** It is taken when **either** magic word is valid **and PF3 (the draw sensor) is high
  at reset**, that is, when the reset happened mid-draw (a brown-out or a watchdog reset while firing).
  Then:
  - `g_warm_boot (0xEE) = 1`;
  - the intro is skipped (`g_ready = 1`);
  - if `faults` is 0 or above 7, it becomes 1;
  - the fault display (`fn_08003b24`) is shown.

  The mask, levels and 7F6..7F8 keep their values.
- **Cold path**, taken on every other boot, including a normal reset with valid magic: 7F6..7F8 = 100,
  levels 0, mask 1 (coil A only), faults 0. **So the settings survive a reset only when the reset
  happens mid-draw.**
- Afterwards both magic words are rewritten if either is wrong.

## Main loop pass (fn_0800493a)

Every pass does the following:

1. Refresh the watchdog.
2. Step `0x134` through 0..6. Nothing else reads it.
3. If `g_tick >= 100` (one F), clear the tick and:
   - **intro running** (`g_ready (0x13C) == 0`):
     - If PF1 is high (charger present), measure once: VREFINT on ADC channel 12 (`0x08000C40`),
       then `vbat_mV = 4914000 / raw`, stored at `0xD8`. The constant is 1200 mV × 4095.
       `g_vbat_ok (0x133)` latches at ≥ 3200 mV, and the intro step `fn_080045a0` runs only once it
       is latched.
     - With PF1 low, the intro step always runs.
     - Every S, `fn_08004184` runs.
     - The intro counter `0x13E` sets `g_ready` at **720 F (about 7.2 s)**. During the intro there is
       no button handling and no firing.
   - **otherwise**, in this order:
     - every 5 F: display timeout `fn_080044e4`, then the **blink engine** (below);
     - if not firing: button debounce `fn_080024b4`;
     - every S: **slow work** (below);
     - `g_fault_cnt (0xF5)`: counts down; on reaching 1 it shows the fault display (`fn_08003b24`);
     - `g_chg_poll (0xEA)` and `g_idle_cnt (0xE1)` count up to 40 and saturate.
   - Then, in both cases, the LED animation step `fn_08004394`.
4. If the intro is done: run the **draw / sleep state machine**, on every pass regardless of the tick.

### Slow work, every S

- Display/charger state `fn_08004184`, then hold detection `fn_080025b8`.
- While `g_draw == 2`, the puff length `g_puff_len (0xED)` counts up and saturates at 150.
- While drawing **and** firing:
  - `g_firetime (0xDC, u16)` +1;
  - per enabled coil, `0x130/0x131/0x132` +1, followed by a hidden call per coil (`0x08000A90`,
    `0x08000ABC`, `0x08000AE8`). These take no arguments; r0 just holds the new count.
- `g_err_hold` counts down; `g_uptime (0xE6, u16)` +1.
- **Click decoding** (see Button).
- The adjust indicator `0x11C` clears after 50 S; `g_awake (0xF1)` counts down.

### Button (PF2, active low)

These parts live in fn_080024b4 / fn_080025b8; the main loop decodes the clicks.

- **Press edge** (debounced, 2 ms re-check): `g_clicks (0x12A)`++. On the first press,
  `g_click_win (0x12B) = 0`. The hold counter `0x12C` is cleared.
- **Release**: `g_released (0x12E) = 1` and `g_release_wait = 0`, unless the press was consumed by a
  hold.
- **Hold**: `0x12C` counts S while the button is down. At exactly **28 S (about 2.8 s)** it toggles
  the **lock** (`0x11F`, with `0x11E`):
  - locking: mask = 1, levels 0, LEDs off, hidden `0x080009E8(16)`;
  - unlocking: mask = 1, levels 0, an "unlock" animation (`fn_08003b94`).

  Both directions also clear the stealth flag and the adjust indicator.
- **Decoding** happens **3 S after the last release** (if not locked). It sets `0xE4 = 100` and
  `0xE3 = 0`, then:
  - **3 clicks**: toggle `g_stealth (0x135)`. On enable: LEDs off, hidden `0x080009E8(4)`. On
    disable: show the levels. In the LED code, 135 ≥ 2 stops `fn_08003028` driving PB0 low, which is
    probably an LED-off / stealth mode.
  - **level display active** (`disp_mode` 1 or 3, or the adjust blink running):
    - **1 click**: level C +1. The bar goes 0→1→2→3→0; level 0 clears mask bit2, and any other
      level sets it.
    - **2 clicks**: level B +1, the same for bit1.
    - Each step calls hidden `0x08000A20(20)`, redraws the bars (`fn_08002f18(levelB, levelC)`) and
      blinks the changed bar for 20 blink steps. After that the bars stay for 50 S.
    - 4 or more clicks: nothing.
  - **level display not active**: any count other than 3 just shows the levels (`fn_08003b50`,
    `disp_mode = 1`, timeout 100 S ≈ 10 s).
- The click window closes **35 S** after the first press, and then all click state is forgotten.

### Modes and coils

- Three heating outputs, each with a sense pin:
  - **A** = PA6 gate / PA5 sense (ADC ch 5);
  - **B** = PA3 / PA4 (ch 4);
  - **C** = PA1 / PA2 (ch 2).
- The gates are active low.
- **Coil A always fires.** The clicks only add or remove B and C, through their levels.
- The mask is reset to "A only" (with levels 0) when it is invalid (0 or above 7), on lock or unlock,
  and on a cold boot.
- **Levels 1–3 only enable the coil from the main loop's point of view.** No readable code turns a
  level into power. The PWM duty per coil is `target × 100 / sense_mV`, clamped to 50..100 %
  (`fn_08003e8c`/`e04`/`e48`): constant-voltage regulation towards a target. The targets
  `0xFE`/`0x108`/`0x112` are written only by hidden code. The calls right after each coil check
  (`0x08000E60`/`0DA8`/`0E04`, no arguments) are the likely writers, so any level → voltage mapping
  is in hidden code.

### Draw / fire state machine (every pass, intro done)

- `g_draw (0xEB)` is set to 2 by the TIM1 callback (`fn_08002d0c`, every 2 T). That needs PF3 high
  for 50 samples (about 10 ms), and requires `g_err_hold == 0`, `g_draw_inhibit == 0` and not
  charging.
- While charging, a draw held for 200 samples sets `g_draw` and clears the charger state.
- The draw state is cleared after PF3 has been low for 50 samples.

**Idle (`g_draw == 0`)**

1. Every pass: stop the PWM (`fn_08004138`, all gates high) and clear `g_fault_cnt`.
2. **End of a session** (`g_session != 0`):
   - clear the session and `g_idle_cnt`;
   - `g_awake = 15` S;
   - put PA5/PA4/PA2 back to input;
   - if `disp_mode == 2`, set `0x18D = 1` (post-puff display).
3. **Charger poll**, right after waking (`g_chg_recheck`) or every 40 F: if `g_chg (0xE2) == 1`, call
   the hidden pair `0x08000750`, `0x08000778`. The readable code never sets `0xE2` to 1; hidden code
   does.
4. **PB1** goes low (`GPIOB->BRR`, then hidden `0x08000B40`) when `g_idle_cnt` reaches 40 F with no
   draw. The draw-while-charging path drives PB1 high. Its function is still unidentified.
5. **Sleep entry.** All of these must hold:
   - not charging, or the charger display has finished (`0xE3 == 1` and `0xE4 == 0`);
   - every one of these is 0: `0x140` LED animation, `g_awake`, `g_clicks`, button down,
     `0x11C` adjust indicator, `g_fault_cnt`, `disp_mode`, `0x172` blink count, `g_err_hold`.

   Then:
   - clear `0x14B` and the click window;
   - hidden `0x0800035C()`;
   - sense pins PA5/PA4/PA2 to analog;
   - display reset, LEDs off;
   - `fn_080031fc`, **the sleep loop**. Each round it:
     - clears bit 0 of ADC `CR` and of the `+0x10` register of handle `0x200001A8`'s peripheral (the
       LPTIM, going by its IRQ-handler use);
     - calls hidden `0x080005AC` and `0x080002A4`;
     - suspends the SysTick interrupt;
     - enters STOP with the low-power regulator and WFI (`fn_080018c0(PWR_CR1 bit14, 1)`);
     - resumes SysTick and refreshes the IWDG.

     The LPTIM1 / EXTI 29 wake-up presumably keeps the watchdog fed.
   - The loop exits on a **draw (PF3 high)**, a **charger change** (PF1 differs from `g_chg`), or a
     **button press edge**.
   - After waking: hidden `0x08000378()`, `g_awake = 20` S, `g_chg_recheck = 1`, `delay(2)`.

**Draw started (`g_draw == 2`, `g_session != 2`)**

1. Session state: `g_session = 2`, puff length 0, `0x18C = 0`, all PWM enables off,
   `g_awake = 25` S.
2. Locked: stop here, with no fire and no display.
3. Hidden `0x08000750`, `0x08000778`. `0xD8` (vbat mV) is tested right after, so these probably
   refresh it.
4. **vbat < 3180 mV or `g_batt_level == 0`**: `fn_08002cf4` (level := 0, LEDs off, hidden
   `0x080009E8(16)`). No fire.
5. Sanitise the mask and the levels (above 3 → 0).
6. Run the **coil check** for each enabled coil (`fn_08002bb0`/`2928`/`2a6c`), then its hidden
   follow-up. Each check:
   - drives the gate on for 35 µs; a low sense pin means **short** (status 5, fault bit, fault
     display);
   - turns the gate off with the sense pull-up on; a pin still high after 40 µs means **open / no
     coil** (status 30, fault bit);
   - otherwise turns the gate on and measures the sense voltage against the battery; a ratio
     ≤ 93.5 % is a fault (status 5, fault bit). Good gives status 10.
7. **Refuse**, showing the fault display (`fn_08003b24`), if any enabled coil has `target == 0`
   or status ≥ 30.
8. Also refuse, silently, if locked, if `0xD2` is set, or if the fault display is active (`0x14B`).
9. **Start**: `fn_08004098` sets the duty to 95 % on all three channels and sets `g_firing = 1`, so the
   PWM interrupt drives only the coils whose enable `0xF2..0xF4` gets set. Then: LEDs to the "firing"
   display (`disp_mode = 2`), clear the faults and the adjust indicator.
10. If any of 7F6..7F8 is 0 or `g_batt_level ≤ 10`, start the **warning blink** (`0x18B`, 40 steps).

**Firing (`g_session == 2`)**

- **Sense sampling.** Each coil's on-time step counter `0xFA`/`0x10C`/`0x118` is set to 1 by the PWM
  interrupt after 5 on-ticks of each PWM period. When it reads 1, the loop:
  - reads VREFINT (`0x08000CF8(12)`) → vbat under load in mV (`0xDE`);
  - for each coil at 1: disables its PWM, switches the sense pin to analog, reads it
    (`0x08000CF8(ch)`), stores `sense_mV = (raw − 55) × 1200 / vref_raw` (`0xC6`/`0xC8`/`0x114`),
    switches the pin back, waits 15 µs (hidden `0x08000718`), re-enables the PWM and flags
    "measured".
- **Duty update** on "measured":
  - if this is the only enabled coil, first call hidden `0x08000750`;
  - if vbat ≤ **2550 mV**: stop, then the low-battery path `fn_08002cf4`;
  - otherwise recompute that coil's duty (target / sense, 50–100 %).
- **Short watch** (in the TIM14 callback, not here): a sense pin going low while its gate is driven
  stops everything. It sets the coil's fault bit and status 5, and `g_fault_cnt = 10`, so the fault
  display follows about 90 ms later.
- **Puff cut-off.** When `g_puff_len == 80` S (**about 8 s**) and still firing:
  1. stop;
  2. `0xD2 = 1`, which is immediately cleared again by `fn_08004770`;
  3. LEDs off and hidden `0x08000A58(16)`;
  4. `faults = 1`.

  No refire happens until the draw ends, because the session stays 2 until `g_draw` returns to 0.

### Blink engine (every 5 F, about 50 ms)

- It runs only while one of the blink modes is set: `0x176`, `0x187`, `0x188`, `0x189`, `0x18B`.
- It steps once every `0x174` calls and spends one of the `0x172` steps per mode that runs.

| mode | used for | what blinks | when the steps run out |
|---|---|---|---|
| 0x176 | (set by other modules) | segments 178/179 | — |
| 0x187 | (set by other modules) | 177/178/179 | — |
| 0x189 | **adjust** | the bar of the level just changed (`0x181` for B, `0x186` for C), redrawn each step | levels shown for 50 S |
| 0x188 | **fault** | for each bit in `faults`, that coil's segment group: A = 17A/17B/17C, B = 17D/17E/17F, C = 182/183/184 | faults cleared |
| 0x18B | **warning** | segment 178 if `batt_level ≤ 10`; a coil's group segment (17B/17E/183) if its 7F6/7F7/7F8 is 0 | — |

## Hidden entry points seen from here

These are described only by their call sites. ARGC is in `tools/args_main.py`. The stock code is Keil
with little optimisation and sets up every argument right before its call. A call with nothing set up
is therefore counted as taking no arguments: r0 then holds a leftover, such as a counter just stored.

| addr | args | seen as |
|---|---|---|
| 08001760, 08000604, 080003A0, 080006B0, 08000580 | 0 | first five boot calls |
| 08001400 | (0x20000120, &{0x0100001D,1}) | HAL_EXTI_SetConfigLine shape: EXTI line 29, interrupt |
| 080016E0 | (&iwdg) → status | IWDG init; non-zero → 080002A0 |
| 080002A0 | 0 | error handler by shape |
| 08001738 | (&iwdg) | IWDG refresh, every loop pass |
| 080013D4 | (n) | delay; n = 10 at boot, 2 after a wake (ms by context) |
| 08000718 | (n) | short delay; 15 after a sense sample, 35/40 in the coil checks (µs by context) |
| 08000C40 | (ch) → raw | ADC read: 12 = VREFINT (intro, coil checks) |
| 08000CF8 | (ch) → raw | ADC read, used while firing: 12, 5, 4, 2 |
| 08000A90 / 0ABC / 0AE8 | 0 | per coil A/B/C, every S of firing |
| 08000E60 / 0DA8 / 0E04 | 0 | after the coil A/B/C check, before its target is tested |
| 08000750, 08000778 | 0 | charger poll, fire start; 0750 alone in the duty update. Before vbat (0xD8) is tested |
| 0800035C / 08000378 | 0 | just before / just after the sleep loop |
| 08000B40 | 0 | right after PB1 is driven low |
| 080009E8 | (x) | 4: stealth on; 16: lock, low battery |
| 08000A20 | (20) | on each level change |
| 08000A58 | (16) | fault display, puff cut-off |

## Tests and coverage

- **`tools/main_cov.py`.** Each trial uses equiv.py's random fill, plants every branch variable from a
  set of threshold values, and picks a scenario: idle → sleep, fire start, firing, click decode, blink
  step or intro.
  - A read hook toggles the sense pins high/low so that coil checks can pass.
  - The `wfi`/`wfe`/`sev` in the stock sleep helper are turned into NOPs so a trial can run through a
    sleep and its wake-up.
  - The hidden stub's return value is keyed on the ARGC arguments only.
  - The ADC returns realistic counts.
- Results, 1000 init trials and 4000 loop passes:
  - **0 differences** in MMIO writes, reads, hidden calls or RAM;
  - **100 % of stock instructions** executed (1641 of 1641, not counting one padding halfword);
  - **166/169 conditional branches** went both ways. The other three can't go both ways in stock:
    - `0x08005292` tests `0xF5` after the code zeroed it;
    - `0x08005454`/`0x0800545C` test `0x11E`/`0x11F == 1` after an earlier `!= 0` already returned.
- **`tools/equiv.py`.** Neither function returns, so trials end at the instruction limit and only log
  prefixes are compared. Both are KNOWN: equiv.py keys a stubbed hidden call's return value on all of
  r0–r3. The ADC read and the IWDG init then see different leftover r1–r3 and return different values.
  With equiv.py's stub patched to key on the ARGC arguments only, both functions are 0/2000.
- **Planted bugs**, all reverted:

| bug | result |
|---|---|
| cut-off 80 → 81 | caught |
| coil B check gated on bit 2 | caught |
| fire threshold `< 3180` → `<= 3180` | caught |
| click window 35 → 34 | caught |
| boot snapshot reads PA3 instead of PA4 | caught |
| intro threshold `>= 3200` → `> 3200` | not caught: a true no-op, because 4914000/raw never equals 3200 |

## Open questions

- What writes the coil targets `0xFE/0x108/0x112`, `g_chg (0xE2) = 1`, `g_batt_level (0xDA)` and
  7F6..7F8. In each case it is hidden code.
- The function of PB1 (low when idle, high on a draw while charging) and PB0 (driven low by the LED
  code unless stealth).
- What the hidden per-coil calls `0x08000A90`/`ABC`/`AE8` do with the fire time. A coil-life count
  down in 7F6..7F8 would explain the warning blink, but this is unverified.
