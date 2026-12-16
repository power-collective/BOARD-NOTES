# RAZ XD0007 (N32G031) -- main loop, time base, sleep, watchdogs, USART2 link (module `system`)

> **Timing correction (integration):** TIM6 is clocked at 24 MHz (APB1 prescaler 4 → timer ×2), so the ISR runs every 504 µs, the tick is 1.008 ms and the slow tick 11.09 ms. Times below that assume 252 µs / 0.5 ms are half the real value. **PB2** is the charger-status input (low = charging), not a button. See ../../XD0007_BOARD.md.


Static analysis of src/system.c (C replacement of the stock code, equivalence-tested against all three
builds a / g1 / w). Function names = tools/proposed_system.txt.

## Time base (TIM6, `LPTIM_TIM6_IRQHandler`)

TIM6: prescaler 0, ARR 0x2F44 (12101 clocks per update), NVIC priority 2 (set up in fn_08004ba8 /
fn_08004fc0). With TIMCLK = PCLK1 = 24 MHz (HCLK 48 MHz / 2) the ISR runs every **504 us**. This rate
is consistent with the firmware's own constants (10 s fire cutoff = 905 slow ticks, 1000 ms credited);
if TIMCLK were 2 x PCLK1 every time below would halve.

| level | rate | work |
|---|---|---|
| every ISR | 504 us | UART frame-gap timer (fn_08005088), fn_08001848 |
| tick (every 2nd ISR) | 1.008 ms | 0x2000004A++, wait_ms countdown, 0x20000078 sat. counter, fn_08006d98, 0x7F bit7, 0x7E bit1, upload timeout, draw-glitch window, fn_08003408, 0x10=1, fn_08006bd4(1), fn_0800238c, fn_08002b28, fn_08002b58, fn_080063b4, busy-wait timer 0x20000058++ (sat. 0xFFFA) |
| slow tick (every 11th tick) | 11.09 ms | [w only: 0x2000004C++], idle counter 0x20000142++ (sat.), 10 s fire limit, loop-stall watchdog, draw-event window, 0x80 bit2, feed 0x20000050, button debounce, fn_08002b48 |

10 s limit: while 0x7F bit5 is set, 0x2000013C counts slow ticks; at >905 (10.04 s): 0x20000140 = 1000,
0x20000158 += 1000, 0x2000013C = 0, idle = 0, if PB2 is low fn_0800646c(), screen 0x20000008 = 8,
fn_08006808().

`wait_ms(n)` (fn_08005eec) spins on the tick counter (hangs if TIM6 is off); `delay_loop(n)`
(fn_08005f00) is a CPU loop of (n+1) x (19 NOPs + ~5 instructions), ~0.5 us per count at 48 MHz.

## Watchdogs (all software, via NVIC_SystemReset; the IWDG is not used)

Armed by 0x80 bit1 (set at the end of main's init and after every wake, cleared at sleep entry).
* **tick stall** (fn_080065e4, main loop): 0x20000050 counts main-loop passes, the slow tick clears
  it. > 30000 passes without a slow tick (TIM6 ISR dead) -> reset.
* **main-loop stall** (fn_08004a9c, slow tick): resets when 0x2000004C > 50 (a, g1) / > 500 (w).
  Main loop clears it every pass (fn_08001720). **Only variant w increments it** (in the slow tick),
  so in a/g1 this check is dead code; in w a main loop stuck for > 500 slow ticks (~5.5 s) resets.
  Side effect in w: upload mode does not run fn_08001720, so **w resets ~5.5 s after entering
  UART upload mode** (the upload protocol is unusable on w beyond ~5 s, i.e. a few hundred blocks).
* **busy-wait timeout**: 0x20000058 counts 1 ms ticks; the vendor-modified SPI_I2S_GetStatus /
  DMA_GetFlagStatus reset the chip when it exceeds 50 (any SPI/DMA wait > 50 ms).
* HardFault_Handler = inlined NVIC_SystemReset (any fault reboots). NMI/SVC/PendSV/SysTick empty.

## Clocks (fn_080038b4 clock_config(sysclk_hz, src))

RCC_DeInit; src 0 = HSI, 1 = HSE (hangs forever if the oscillator does not stabilise); 32 MHz ->
FLASH latency 1, PLL x8; 48 MHz -> latency 2, PLL x12; PLL input = src / 2 (RCC_PLL_PRE_2), any other
frequency hangs; HCLK = SYSCLK, PCLK2 = HCLK, PCLK1 = HCLK/2; waits for PLLRDY (RCC_CTRL bit25) and for
the SYSCLK switch. Only call: clock_config(48000000, 0) after STOP (HSI 8 MHz / 2 x 12 = 48 MHz).
(Boot clock comes from the vendor SystemInit: HSI x6 = 48 MHz.)

## Main (0x080064b8)

Init: board_gpio_init, timers (fn_08004d64), PWM/AF (fn_08003858), PB4 low + PA4 high (display
power), ADC (fn_08000e3c), wait_ms(500), SPI2 flash (fn_080041f4), SPI1 (fn_08002f7c), LCD init
(fn_0800261c), usart2_init, fn_08001054, fn_0800401c, 0x82 bit0 = 0, fn_08002bc4, idle = 0,
fn_0800376c, arm watchdogs. Loop:
1. sleep if idle (0x20000142) > 500 slow ticks (**~5.5 s**) and PB2 high (button released) and
   0x2000005E == 0 (no output) and 0x20000008 == 0 (no screen pending); PB2 re-checked just before
   sys_sleep(). The check runs in upload mode too.
2. normal mode (0x2000007C == 0): enter-upload command check, fn_08004fe0, fn_08004a60,
   fn_08006348, feed watchdog, tick-stall check; if UI state 0x20000124 == 2 and 0x20000008 == 0 ->
   fn_0800172c; else if PB2 low (button held) idle = 299 (never sleeps while held); fn_080040c4.
3. upload mode: only upload_poll (UI, firing, watchdog feeding all suspended).
Variant w differs only by one NOP.

## Sleep (fn_0800611c sys_sleep) -- STOP mode

Entry: disarm watchdogs, fn_0800172c, **sleep_park_pins** (ADC, TIM6, SPI1, SPI2 deinit, pins below,
TIM3/TIM1/TIM8 deinit), **sleep_wake_sources_init**, wake reason 0x20000000 = 0, UI state 0x124 = 0,
0x81 bit1 = 0, 0x82 bit0 = 1 (asleep), 0x2000016E = 0, `PWR_EnterSTOPMode(WFI)` (SCB SLEEPDEEP + WFI;
the 1.0.4 library only rewrites PWR_CTRL with its own value, and the PWR clock is never enabled, so
the deep-sleep flavour is the PWR reset default).

Wake sources (only these two; TIM6/ADC are deinitialised and PA2/PA3 are GPIO, so UART traffic
cannot wake it):
* **PA0 rising** (draw sensor, input pull-down, EXTI0, NVIC prio 1) -> wake reason 1
* **PB2 falling** (button, input pull-up, EXTI2, NVIC prio 1) -> wake reason 2

After wake: clock_config(48 MHz, HSI), EXTI0/EXTI2 and their NVIC lines disabled, delay, asleep flag
cleared, **full re-init**: board_gpio_init, fn_08004d64, fn_08003858, PB4 low / PA4 high, ADC,
SPI2 flash, SPI1, USART2; idle = 0, screen 0x20000008 = 1, fn_08006d84, fn_08005564, fn_08002ad8.
(LCD controller init fn_0800261c and wait_ms are NOT repeated.) Then ~250 us later, if PA0 is still
high and again ~100 us later, and no draw fault (0x7F bit1) and not already handled (0x80 bit4): set
0x80 bit4; if 0x7F bits 3/4 clear: set 0x7F bit4, fn_080017ac, sample 0x20000148 x4 -> 0x20000040,
0x2000005A = 0, v = fn_0800329c() -> 0x2000012C (float): v <= 0.6 or v >= 3.0 -> fn_08001828 and
0x7F bit5 cleared (refuse); else fn_08005708, fn_08004588(*(u16*)0x20000004), 0x140/0x13C = 0,
fn_080016fc, fn_08001708, 0x81 bit1 = 0, **0x7F bit5 set, screen 2** (draw-to-wake goes straight to
firing). Finally watchdogs re-armed.

### Pin states in STOP (fn_080045ac + fn_08002290; all slew "speed" 0)

| pin | sleep state | run-mode role |
|---|---|---|
| PA0 | input, pull-down, EXTI0 rising wake | draw sensor |
| PA1 | output PP low, pull-down | battery ADC |
| PA2, PA3 | output open-drain "high" (released), pull-down | USART2 TX/RX |
| PA4 | output PP low, pull-down | display power enable |
| PA5 | output PP **high**, pull-up | LED (TIM1_CH3) |
| PA6 | output OD high (off), no pull | backlight (active low) |
| PA7 | output PP low, pull-down | ADC |
| PA8..PA11 | output PP low, pull-down (flash CS is driven LOW) | SPI NOR CS/SCK/MISO/MOSI |
| PA12 | output PP low, pull-down | unrouted |
| PA13, PA14 | **input floating, no pull -- SWD disconnected while asleep** | SWDIO/SWCLK |
| PA15 | output PP low, pull-down | LCD CS |
| PB0, PB1 | output PP low, pull-down | ADC / unrouted |
| PB2 | input, pull-up, EXTI2 falling wake | button |
| PB3, PB5, PB6, PB7 | output PP low, pull-down | LCD SCK/MOSI/RESET/DC |
| PB4 | output PP **high**, no pull | display control |
| PB8 | output PP low, pull-down | heater gate |
| PC14 | output PP low, pull-down (= ~CHG asserted, charger stays enabled) | charge enable |
| PC15 | output PP low, pull-down | unrouted |

Stock quirk (uninitialised stack): the first 11 GPIO_InitPeripheral calls in sleep_park_pins pass
an uninitialised GPIO_Current (stale stack word, ORed into GPIOx->DS of the port), so
drive-strength bits in sleep depend on what fn_0800172c left on the stack. Same in draw_exti_init
(fn_080018d4, run mode, called at the end of board_gpio_init): GPIO_Pull, GPIO_Current and the
EXTI0_1 NVIC priority are never written. In the stock image they are deterministic: Pull = 2 and
Current = 1 are the PA14 struct left at the same stack depth by swd_pins_init (so PA0 keeps its
pull-down), and the priority byte is byte 1 of a register saved by GPIO_InitPeripheral (0x7F in
an emulated boot -> NVIC level 3 for EXTI0_1). The C port keeps the stock frames of
swd_pins_init / draw_exti_init / sleep_park_pins (naked shims) so Pull/Current come out the same;
the priority byte comes from a register of the (gcc-compiled) caller and differs (an emulated boot
of the C build gives level 0). GPIO_Pull is ORed into GPIOA->PUPD unshifted.

### Run-mode pins set here (board_gpio_init fn_080059b0)

PA13 AF0 pull-up / PA14 AF0 pull-down (SWD); PA1, PA7, PB0 analog; PA5 OD high; PB4 OD high
(main then drives it low); PA4 PP high; PA12 PP output (the following SetBits hits PA4 again, so
PA12 stays low); PC15 input; PC14 PP low (charging enabled); PA0 input pull-down then EXTI0 on
**both edges** (GPIO mode IT_RISING + EXTI_InitPeripheral rising+falling), NVIC EXTI0_1 enabled
(awake: PA0 edges run fn_08003238, which counts "glitches" = edges after which PA0 reads low
at once and ~1 us later; >= 30 glitches in 120 ms or the 0x2000016E counter >= 50 sets 0x7F bit1, which blocks
firing on draw-wake); PB2 input pull-up; PB1 PP low (pull-up). Clocks: RCC APB2 0x301D.

### Button (PB2, active low) -- button_debounce_tick, every slow tick

3 consecutive slow ticks low = pressed (0x81 bit0), 3 high = released (0x80 bit6). Each new press
(after a release) increments 0x20000024 and clears 0x7F bit1 (clears the draw fault). A window of
1000 slow ticks (~11 s) starts with the first press: >= 5 presses in it set 0x80 bit5 (5-click
function, consumed elsewhere).

## USART2 protocol (PA2 = TX, PA3 = RX, AF4)

**57600 baud, 8N1, no flow control**, RX interrupt (NVIC prio 0). Only active while awake (sleep
reconfigures PA2/PA3 as GPIO; RX bytes do not wake the device, but every received byte resets the
5.5 s idle counter, so a host sending continuously keeps it awake). Wake it first with a draw or a
button press.

Framing: no header/length/CRC at the link level. A frame is a burst of bytes; it ends after > 6
TIM6 ISRs (~3-3.5 ms) of RX silence. Frame length decides the type: **<= 3 bytes = command**,
**>= 133 bytes = data block**, 4..132 bytes ignored. Buffer 0x20000194, 257 bytes (the index wraps
to 0 after 257 bytes). Replies are always exactly 3 bytes; the 3rd byte (0x20000063) is never
written and is 0x00.

| host -> device | when | device action | reply |
|---|---|---|---|
| `01 01 AA` | normal mode | enter **upload mode** (0x7C = 1), next good block restarts at flash 0 | `6F 6B 00` ("ok") |
| `01 01 EE` | upload mode | leave upload mode | `6F 6B 00` |
| data block (133 B) | upload mode | see below | `6F 6B 00`, preceded by `55 AA 00` if the checksum is wrong |

Any other command is silently ignored (no reply). There is **no read-back, no status, no
factory-test and no juice-reset command**; the device never transmits anything else.

Data block: bytes 0..127 = data, byte 128 = L, bytes 129..132 = checksum, u32 little endian, which
must equal the 16-bit sum of bytes 0..L-1 (L is normally 128; the upper 16 bits must be 0). On a
mismatch the block is dropped (no write, counter not advanced). On a match: if it is the first block
since entering upload mode, SPI NOR sector 0 is erased (4 KB erase, cmd 0x20) and counters reset;
the 128 data bytes are programmed at flash address **page x 128** (always 128 bytes, whatever L is);
page++; when page reaches a multiple of 32, the next 4 KB sector (page/32 x 4096) is erased. So the
upload writes the external flash **sequentially from address 0**, a sector at a time, with no way
to choose the start address. Upload mode ends with `01 01 EE`, after 10 s (10000 ticks) without any
RX byte (0x7C, 0xA4, 0x60 cleared), or by the idle sleep (5.5 s without RX: the sleep check also
runs in upload mode). In upload mode the normal UI loop does not run.

Use as a back door: it can (re)write the whole SPI NOR image (UI bitmaps, and -- by streaming
7936+ blocks -- the sector at 0xF8000 that holds the juice meter, which then gets erased/rewritten
with whatever is sent, e.g. 0xFF = meter reset per RAZ-RE readme). Everything below the target
offset must be re-sent (from a dump of the original flash), since nothing can be skipped or read.
At 57600 baud a block takes >= 23 ms on the wire (~3+ minutes for 1 MB). Not usable on variant w
beyond ~5.5 s (main-loop-stall watchdog, see above).

## Contradictions / additions to n32g031-tools docs

* "main runs fcn.0800611c only when PB2 reads high" -- PB2 high only *permits* sleep; the trigger
  is the 5.5 s idle counter (plus no output and no pending screen). fn_0800611c is the STOP-mode
  sleep + wake re-init, not a display re-init triggered by PB2.
* PB2 is the push button (pull-up, active low; wake source, 5-click counter, holding it prevents
  sleep), not a charger/2nd sensor input.
* The "SWD gated a few seconds after boot" behaviour = idle sleep after ~5.5 s: PA13/PA14 are
  reconfigured as floating inputs and the core is in STOP. Holding the button keeps it awake.
* USART2 RX "command/config link" = flash upload protocol only (above).
* PC14 (~CHG) is driven low (charging enabled) both awake and asleep.

## Testing (src/system.c)

`tools/equiv.py` (random state, 2000 trials x a/g1/w) passes every function except four callers of
the stale-stack functions (fn_080045ac, fn_080059b0, fn_0800611c, main: KNOWN in
tools/args_system.py). `tools/system_cov.py` (directed: planted thresholds/frames, stubs for
polling/WFI/other-module init, GPIO/NVIC init structs logged with the stale fields masked, a
"world" model that drives the main loop through sleep and upload mode and ends it so SRAM is
compared) passes all 22 functions it targets including those four. Planted-bug check: 18
mutations (thresholds, bit masks, frame constants, pin writes, w-only watchdog) were all detected.
Whole-image boot trace (tools/boottrace.py, C system.c + stock rest, 15000 ticks): only differences
are the EXTI0_1 NVIC priority (above) and a DMA memory-address register holding a stack address
(main's gcc frame is larger than ARMCC's frameless main, so stack buffers sit a few bytes lower).

## Variants

g1 = a for this module. w: slow tick increments 0x2000004C and the main-loop-stall reset threshold
is 500 instead of 50 (so the stall watchdog is live only in w); main has one NOP less.
