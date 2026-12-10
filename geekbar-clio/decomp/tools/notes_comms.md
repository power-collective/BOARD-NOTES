# comms module: the pogo-pin pod link and the pod power switch

Source: `src/comms.c`, `include/comms.h`. Everything below was read from the stock asm
(`src/fw.S`, `build/baseline/app.elf`) while porting and is backed by the equivalence tests
(`tools/equiv.py`, `tools/comms_cov.py`). Nothing here was measured on hardware.

## Wire and turnaround

* PA2 = USART2_TX (AF4), PA3 = USART2_RX (AF4), one net. HDSEL is never used; direction is set
  with pin modes:
  * `uart_tx_mode` (0x0800844A): PA2 AF4 push-pull / high speed / no pull, PA3 plain input.
  * `uart_rx_mode` (0x08008404): PA2 plain input, PA3 AF4.
  * `HAL_UART_MspInit` (0x08005920) configures **both** PA2 and PA3 as *inputs with pull-down*
    (Mode 0, Pull 2), enables GPIOA + USART2 clocks and NVIC 28 at priority 0. (README says
    "PA2/PA3 AF4" for MspInit: the AF4 setting only comes from the two mode functions.)
  * `uart_rearm_rx` (0x08008B7C, called from EXTI2_3_IRQHandler): both PA2 and PA3 back to plain
    inputs, nothing else (no USART touch). The name is misleading; see proposed names.
* `g_rx_enable` (0x2000016E) is a **16-bit** flag in the ISR and the link task (`ldrh`/`strh`,
  compared with `== 1`). It gates the RX ISR so the transmitter never parses its own echo.
* USART2: 57600 baud, `CR1.M` (9-bit word = 8 data + parity), even parity (`PCE`), 1 stop,
  TX|RX, no flow control (`uart2_init` 0x08008520). F1-style register map (SR +0, DR +4,
  BRR +8, CR1 +0xC).

## Pod -> battery frame, 13 bytes, parsed byte by byte in `USART2_IRQHandler` (0x08008814)

Entry: `SR` is copied to 0x20000180. Only when `SR.RXNE` **and** `g_rx_enable16 == 1` does the
ISR take the byte itself (32-bit read of `DR`, low byte kept in 0x200007F0); anything else goes
to `HAL_UART_IRQHandler` (TXE/TC for `HAL_UART_Transmit_IT`, errors, RX while not listening).

| byte | content | parsed into |
|---|---|---|
| 0 | `5C` header | must match while `rx_count == 0`, else the byte is dropped (also clears bit 4 of 0x200001B4) |
| 1 | pod charge % | `0x20000352` (u16) and `/10` -> `0x20000440` (bars 0..10). **Not clamped** to 100 in the ISR |
| 2 | status byte | `0x200001A0` (byte) |
| 3..4 | u16 big-endian | `0x200002D4` (u32) |
| 5..8 | pod identity, u32 big-endian | `0x20000374`; a change recomputes the 5-step gauge |
| 9..10 | u16 big-endian, call it `w910` | only used in the gauge formula |
| 11 | unknown | copied with the frame, never read individually |
| 12 | `33` trailer | wrong trailer -> frame dropped (receiver still closed, see below) |

Bytes 1..12 are stored at `g_rx_buf[rx_count]` (0x20000804) with no bound other than the
count itself; `rx_count` (0x20000188) is only ever 0..12 in real life. Each stored byte
(1..12, **not** the header) resets the inter-byte timeout 0x200000CA (a 16-bit write).

At byte 12 with a good trailer:

1. **Idle counter** (`g_idle_ctr` 0x200002C0, the 7.6 s sleep timer): reset if
   `g_pod[8] == 0 && 0x200007CE != 0`; otherwise reset unless (`batt_mv16 == 0 && pod% >= 100`)
   or charger flag == 1 or `g_pod[8] == 0x80`.
2. Two app flags veto everything else: `0x20000258 != 0 || 0x20000254 != 0` -> frame end with
   **no copy and no percentage update**.
3. If `g_rx_buf[0] == 0x5C` (always true here): `0x2000030A = 0`, then the identity block.
   **Stock quirk:** `w910`, the identity and bytes 3..4 are all read from `g_rx_frame`
   (0x20000818), i.e. the *previous* frame copy; the new frame is copied over it only in step 5.
   So identity changes are seen one frame late.
   * if `id != g_pod_id`: `level = id / ((w910 - 150) * 500)` with ARMCC's unsigned divide
     (divisor 0 -> quotient 0xFFFFFFFF), stored as a **byte** at 0x20000378 and clamped to 4.
   * `g_pod_id = id`; `0x200002D4 = bytes 3..4`.
   * **First frame** (bit 1 of `g_flags` 0x200001CC clear): zero `g_pod[0..9]`, `0x200000CC = 1`,
     `0x20000280 = 0`, `0x200001D4 &= ~4`, set `g_flags` bit 1 (pod connected),
     `batt_mv16 = 0`, `0x200007CE = 0`, `0x200007D4 = charger ? 3 : 0`; then
     if `0x200001E7 == 0 && charger == 1`: `0x20000278 = 0x2000027C = 0`, `0x20000368 = 0`,
     `g_batt_pct16 = 0`, `0x200001E7 = 8`, UI state (byte) = 2;
     else `0x200007D4 = 0`, `0x200001E7 = 5`, UI state = 2, `0x2000029C = 0`.
4. (nothing)
5. Copy the 13 bytes to `g_rx_frame`, publish byte 2 -> 0x200001A0, byte 1 -> pod % (u16) and
   pod % / 10 -> 0x20000440.

Frame end (good or bad trailer): `g_rx_enable16 = 0`, `CR1.RXNEIE` cleared, and if the link
task is in state RX (0x20000164 == 2) the "frame done" bit 1 of 0x20000190 is set. The link task
re-arms the receiver only on its next TX -> RX transition.

Frame timeout: `app_main` (0x08008F7C) counts loop iterations in 0x200000CA while the connected
bit is set; > 60 iterations without a stored byte -> pod disconnected (clears `g_flags` bit 1,
0x200000CC, pod %, 0x2000029C, zeroes `g_rx_frame` and 0x20000804 (20 bytes each)). It is a
loop count, not a tick count.

## Battery -> pod reply, 7 bytes at 0x200007DC (`pod_link_task` 0x08008164)

| byte | value |
|---|---|
| 0 | `80` when triggered by the 250 Hz event flag, **`00`** when triggered by the bus-idle detector |
| 1 | `C5` |
| 2 | `0x200007CE + 0x20000368` (level offset + a session value) |
| 3 | `g_mode` 0x200001FD (user setting 0..3, persisted in NVM) |
| 4 | `g_pod[8] \| charger_flag` (0x80 while the pod rail is being brought up) |
| 5 | sum8 of bytes 1..4 (`fn_080079e0`) |
| 6 | `00` |

Sent with `HAL_UART_Transmit_IT(huart2, buf, 7)` after `uart_tx_mode()` (+ `delay_loop(1)` in
the bus-idle case).

## Link task state machine (10 kHz, TIM17 -> `HAL_TIM_PeriodElapsedCallback` -> `pod_link_task`)

State byte 0x20000164: 0 IDLE, 1 TX, 2 RX. Event word 0x20000190: bit 0 = TX complete
(`HAL_UART_TxCpltCallback`, only honoured in TX), bit 1 = frame done (ISR frame end, or
`HAL_UART_RxCpltCallback`, only honoured in RX).

* **IDLE**
  * bit 4 of 0x200001B0 set -> clear it, build reply `80 C5 ..`, `uart_tx_mode`, Transmit_IT,
    state TX. (TIM16 250 Hz sets bit 4 fifty ticks = 200 ms after someone sets bit 5 and
    counts 0x200001C6 past 50.)
  * then, always: read **PA2 as a GPIO** (`HAL_GPIO_ReadPin(GPIOA, 4)`). Low -> 0x20000178++.
    High: if the counter is <= 20 it is reset to 0 (a short high run is noise); else it keeps
    counting and at exactly **50** (i.e. 50 consecutive ticks = 5 ms of PA2 high after a run of
    > 20) the "bus idle" reply goes out: 0x20000310 = 0, 0x20000234 = 0, `g_flags &= ~0x10`,
    counter = 0, reply with byte 0 = **00**, `uart_tx_mode`, `delay_loop(1)`, Transmit_IT,
    state TX. Counter > 50 -> reset to 0.
* **TX**: 0x20000170++ (u16). If TX-complete bit set: ignored until the counter is >= 12 ticks
  (1.2 ms); then counter = 0, clear bits 0 and 1, state RX, 0x2000017C = 0, `uart_rx_mode`,
  `delay_loop(1)`, `g_rx_enable16 = 1`, `CR1.RXNEIE` set. Without TX-complete the counter
  reaching 300 (30 ms) gives up: `uart_rx_mode`, `delay_loop(1)`, state IDLE.
* **RX**: frame-done bit set -> `uart_rx_mode`, `delay_loop(1)`, state IDLE. Else
  0x2000017C++; > 300 ticks (30 ms) -> (if not connected: 0x2000029C = 0), 0x20000310++
  (RX failure counter, zeroed by a good frame), state IDLE, `uart_rx_mode`, `delay_loop(1)`.
  In every RX sub-path 0x20000178 is reset to 0.

`delay_loop(1)` = one call of `delay_inner` = a 44-iteration byte loop (~a few microseconds):
a pin-settle delay around the mode switch.

## Pod power switch (PA6) and `pod_power_task` (0x08000F1C)

* `pod_power_on` (0x08002484): PA6 = 1, `g_pod[7]` (0x2000070B) = 1.
* `pod_power_off` (0x08002350): PA6 = 0, `g_pod[7] = g_pod[6] = 0`.
* `pod_power_task`, from the main loop, one step per 250 Hz tick (bit 1 of 0x2000019C, set by
  the TIM16 callback, cleared here before anything else) and only while **`g_pod[8] == 0x80`**
  ("power-up pending"; `g_pod[8]` is also reply byte 4). State byte 0x2000010A:
  * 0 ASSERT: `pod_power_on`, 0x20000706 = 0x20000708 = 0, state 1.
  * 1 SETTLE: if `g_pod[7] == 0` -> `pod_power_on` again; if `g_pod[7] != 1` -> nothing.
    0x20000706++; when it is a multiple of **3000** ticks (12 s) -> state 0, counter 0
    (re-assert). After **> 50** ticks (200 ms): `ch9_read()` (mean of the four ch9 slots of
    the ADC DMA buffer) **> 2400** -> 0x20000708++; > 50 consecutive good ticks ->
    `g_pod[8] = 0` (pending cleared), 0x200007D4 = charger ? 3 : 0, state 0 and the 8-byte
    block 0x2000010A..0x20000111 zeroed. A reading <= 2400 resets 0x20000708 to 0.
  * 2, 3: nothing.
  ADC ch9 is PB1; the README calls it a ~5.1 V node. 2400 is in the buffer's millivolt
  scaling, so "the pod rail is above 2.4 V".

## Small routines

* `fn_080022d0(dst, src, n)`: byte copy whose counter is kept in a byte after the first step
  (so n > 256 copies `1 + ((n-1) & 0xFF)`); used once, to copy the 13-byte frame.
* `fn_080079e0(p, len)`: 8-bit sum of `len` bytes with a byte index and a signed compare
  (len > 255 never terminates); used for reply byte 5 with len 4.
* `fn_08008492` = `UART_AdvFeatureConfig` (Puya HAL): autobaud branch only
  (`AdvFeatureInit & 0x40` -> CR3.ABREN/ABRMODE from `AutoBaudRateEnable/Mode`). Stays asm.
* `fn_08005890` = `bx lr`, called by `HAL_UART_IRQHandler` after clearing the IDLE flag when
  `SR.IDLE && CR1.IDLEIE`: the weak "idle line" callback (`HAL_UART_IdleCallback` in Puya's
  HAL naming). Stays asm.
* `HAL_UART_ErrorCallback` (0x080056C0): `HAL_UART_DeInit(huart2)`, then sets
  **`RCC->APBRSTR1.USART2RST` and never clears it**, then `uart2_init()`. `uart2_init` only
  enables the clock, so after a UART error USART2 stays held in reset. The only code that
  clears bit 17 is `enter_stop` (0x08007C54..62: set, clear, `delay_loop(5)`), i.e. the link
  recovers at the next sleep/wake cycle, not before. Likely a stock bug (the HAL's own error
  recovery would be set-then-clear); a parity/framing error silently kills the link until the
  unit sleeps. Worth checking on hardware before changing.
* `HAL_UART_RxCpltCallback`: in state RX: frame-done bit, 0x20000310 = 0. Only reachable via
  the HAL's own RX path (the app ISR bypasses it while `rx_enable == 1`).
* `HAL_UART_TxCpltCallback`: in state TX: TX-complete bit.

## Widths that `fw_ram.h` guesses differently (defined in `comms.h`)

0x2000016E rx_enable u16; 0x200000CA rx_timeout u16 (+0x200000CC a separate byte flag);
0x2000036C batt_mv u16; 0x20000352 pod_pct u16; 0x2000034C batt_pct u16; 0x20000378 pod_level
**u8**; 0x20000324 ui_state **u8**; 0x2000019C / 0x200001B0 / 0x200001D4 read as bytes, written
as u32.

## Open questions

* Meaning of 0x20000254 / 0x20000258 (both veto a received frame; only the ISR reads them,
  nothing in this image writes them -- `.data` initial values?), 0x20000234, 0x2000030A,
  bit 4 of 0x200001B4, frame byte 11, and the semantic of `w910` / the gauge formula
  `id / ((w910 - 150) * 500)` (the identity is probably not an identity but a pod
  capacity/usage counter; the 5-step level then is "used / (something - 150) * 500").
* Why the bus-idle reply carries header 0x00 instead of 0x80: deliberate "unsolicited" marker
  or a bug (`movs r0,#0` where `#0x80` was meant).
* Whether the stale-frame identity computation (step 3 above) is intended.
* The APBRSTR1 USART2RST stuck-reset path.

## Testing

`$PY tools/equiv.py src/comms.c -n 2000`: 15/15 OK. `$PY tools/comms_cov.py 3000 --cov`: three
scenarios (ISR fed a frame byte by byte with planted app state; link task stepped 10x from each
state with PA2 and the event bits driven; power task stepped 6x around its thresholds), 0
differing walks, every probed stock basic block hit (counts printed with `--cov`).
Planted bugs: wrong pin in `pod_power_on` (caught by equiv.py 2000/2000 and the harness),
`<=` instead of `<` on the frame length in the ISR (equiv.py 0/2000, harness 507/1000),
turnaround threshold 49 instead of 50 (equiv.py 0/2000, harness 384/1000). All reverted.
