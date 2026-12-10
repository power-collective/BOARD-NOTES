# Geekbar Clio Platinum — detachable battery pod

Unmarked ARM MCU on a Geekbar Clio Platinum reusable battery pod. One button,
three pogo pins to a **daughter board that carries the coil, the puff sensor and
its own MCU**, one colour TFT. This board never drives a coil; it talks to the
daughter MCU over a single-wire UART on the pogo pins (see Firmware review).

**Status:** flash dumped + verified, live state interrogated, full firmware review
done (see "Firmware review" below). No coil drive on this board by design.

## Chip identification

Scan reports `PY32Fxxx M0+`. Registers read on the live part:

| Register | Value | Meaning |
|---|---|---|
| CPUID `0xE000ED00` | `0x410CC601` | ARM Cortex-M0+ r0p1 |
| DBGMCU_IDCODE `0x40015800` | `0x60001000` | |
| UID `0x1FFF0E00` | `41503453 38323812 007AC14C 4704DD78` | |
| `0x1FFF0FFC` | `0xFFC80037` | |

Memory extents were **measured, not assumed**:

- **Flash 64 KB** (`0x08000000`–`0x0800FFFF`). Real data to ~`0x0800BFF8`, erased
  `0xFF` to the 64 K boundary, `0x00` past the array. Last non-`FF` byte is
  `0x0800F27F`, so **62080 bytes** are in use.
- **SRAM 8 KB** (`0x20000000`–`0x20001FFF`). Write-readback markers stick through
  `0x20001FF0` and fail at `0x20002000`. Aliasing check clean: the `0x20002000`
  write did not wrap to `0x20000000`, which still held the vector table's initial
  SP. Initial SP `0x20001B98` corroborates.

64 KB / 8 KB Cortex-M0+ is a PY32F030x8 / PY32F003x8-class part — substantially
bigger than the 24K/3K parts in the other vape boards here, which is what lets it
drive a colour framebuffer.

## Read protection — checked BEFORE dumping

| Register | Value | Meaning |
|---|---|---|
| `FLASH_OPTR` | `0x0000FEAA` | RDP byte `0xAA` = **Level 0, unprotected** |
| `FLASH_SDKR` | `0x0000001F` | SDK_STRT=31, SDK_END=0 → STRT > END = **empty range, no SDK protection** |
| `FLASH_WRPR` | `0x0000FFFF` | no write protection |

`SDKR` is the register that mattered on sky-v1.4 and DXW-MN30; it is clear here
and the whole array reads back.

## Firmware

`dumps/flash.bin` — 65536 bytes, md5 `52124cfe20686fbeaad017bcc5e0a794`.
**Dumped twice, both reads identical.**

`dumps/flash.dis` — `arm-none-eabi-objdump -D -b binary -m arm -M force-thumb --adjust-vma=0x08000000`

Vector table: SP `0x20001B98`, Reset `0x080000D9`, NMI `0x08005E69`,
HardFault `0x08005A55`, SVC `0x08007149`, PendSV `0x08006691`, SysTick `0x08007BB1`.
`0x080000EB` is the shared default handler. Enabled in NVIC ISER (`0x10623400`):
IRQ10, 12, 13, 17, 21, 22, 28.

## Clocks

`RCC_CR=0x03000500` (HSI on+ready, **PLL on**, HSE off), `RCC_CFGR=0x00E292DD`
(SW=5, SWS=3, HPRE=0x2, PPRE=0x1).

The RCC register map on this part is the **STM32G0-style** layout (`IOPENR +0x34`,
`AHBENR +0x38`, `APBENR1 +0x3C`, `APBENR2 +0x40`), and so is the peripheral map
(`0x40014400` = **TIM16**, `0x40014800` = **TIM17**, `0x40007000` = PWR,
`0x40007C00` = LPTIM1). An earlier pass mislabelled these.

- `IOPENR = 0x23` → GPIOA, GPIOB, GPIOF
- `AHBENR = 0x301` → DMA1, FLASH, SRAM
- `APBENR1 = 0x90024000` → SPI2, **USART2**, PWR, LPTIM1
- `APBENR2 = 0x00161801` → SYSCFG, TIM1, SPI1, TIM16, TIM17, ADC

**SYSCLK = 48 MHz** (PLL from HSI): `SysTick RVR = 47999` = 1 ms tick. Hence
TIM16 (PSC 47, ARR 3999) = **250 Hz** and TIM17 (PSC 23, ARR 199) = **10 kHz**.

## Display — 80x160 RGB565 TFT on SPI1 (NV3023-class, not ST7735)

This is **not** a 32x128 mono OLED. Evidence:

- Command bytes issued are **0x2A / 0x2B / 0x2C** = CASET / RASET / RAMWR, the
  ST7735/ST7789 window-addressing set. No SSD1306 init table exists in the image.
- The clear routine at `0x08001EC0` sends a constant `0x00` in a 160x160 nested
  loop = **25600 bytes**, and `80 x 160 px x 2 bytes = 25600`. Exact match.
- CASET is built as `x_start = 0`, `x_end = r5 + 0x18`. The **+24 column offset**
  is the usual offset for 80-wide glass on a 132-column controller. The same `+24`
  appears in both draw paths.
- The init sequence (inline code in `0x08005EE4`, which is why no table search found
  it) is **not ST7735**: `0xFF A5` unlock … `0xFF 00` lock, with registers `0x51-53,
  0x61/62, 0x83, 0x86-89, 0x91, 0x93-96, 0xB2, 0xB4, 0xB5, 0xC1, 0xC3, 0xC5`, `0x3A=0x65`,
  `0x36=0x00`, `0x21` INVON, `0x11`, `0x29`. That register set is the **New Vision
  NV3023 family** (a 0.96" 80x160 driver). Init also writes a 1x32 px strip at column
  132 via CASET/RASET/RAMWR — off-glass scratch, purpose unclear.

Both SPI masters are enabled, mode 0 (CPOL=0 CPHA=0), MSB-first:
SPI1 `CR1=0x344` (fPCLK/2, SSM), SPI2 `CR1=0x34C` (fPCLK/4).

### Display helpers (all verified against the disassembly)

| Address | Function |
|---|---|
| `0x08003BE2` | `gpio_write(port, mask, level)` — `[r0,#24]`=**BSRR** if level≠0, `[r0,#40]`=**BRR** if 0 |
| `0x08005B40` | `spi_enable(spi)` — sets CR1 bit 6 (SPE) |
| `0x08005B4A` | `spi_busy(spi)` — SR bit 7 (BSY) |
| `0x08005B56` | `spi_txe(spi)` — SR bit 1 (TXE) |
| `0x08005B62` | `spi_send(spi, byte)` — `strb` to DR |
| `0x08008C40` | `write_cmd(byte)` — PB5=0, PA15=**0**, send, wait TXE+!BSY, PB5=1 |
| `0x08008CE0` | `write_data(byte)` — PB5=0, PA15=**0**, send, wait, PA15=**1** |
| `0x08001E2A` | `set_window(x,y,w,h)` → CASET, RASET, RAMWR |

`write_cmd` and `write_data` are byte-identical except for the PA15 level, which
is what identifies the two control pins:

- **PB5 = CS** (active low)
- **PA15 = DC** (data/command select)
- **PB3 (AF0) = SPI1_SCK**; MOSI is one of PB6/PB7.

Command-parameter scratch buffer: `0x20001768` (4 bytes, big-endian 16-bit pairs).

## ADC — battery sense

`CHSELR = 0x220` → **channels 5 and 9**, matching the init at `0x080003E6`/`0x08000404`
(`movs r0,#5` / `movs r0,#9`). `CFGR1 = 0x24C07007`: CONT=1, DMAEN=1, 12-bit, AWDEN=1.

Both configured channels map to pins that are in **analog mode in every captured
frame**, which cross-checks the static config against live silicon:

| Channel | Pin | Live mode |
|---|---|---|
| ch5 | **PA5** | AN, all 18 frames |
| ch9 | **PB1** | AN, all 18 frames |

### Do not read ADC_DR directly

`DR` is overwritten alternately by the two scanned channels, so sampling it gives
a meaningless bimodal mixture (this cost a wrong turn — see Errors). The real
results land in the **DMA1 CH1 circular buffer**:

`CCR=0x35AF` (CIRC set), `CPAR=0x40012440` (ADC_DR), `CMAR=0x20000AD0`, `CNDTR=11`.

Buffer at `0x20000AD0` holds 11 half-words, channels interleaved:

```
0B7A 0D9E 0B7B 0D9B 0B7B 0DA8 0B7A 0D9E 0B7B 0D9E 0B7A
 ^ch5      ^ch9      (even index = ch5, odd index = ch9)
```

Because the count is odd (11), the phase rotates — which is exactly why raw `DR`
looked erratic.

### Scaling — millivolts, from the firmware's own constant

`battery_read()` at `0x08008BBC`:

```c
sum = 0;
for (i = 0; i < 4; i++) sum += buf[2*i];   // EVEN index = ch5
avg = sum >> 2;
if (avg > 0x0FFF) return cached;
cached = avg;
return (avg * 6000) >> 12;                 // K = 6000 at 0x08008C00
```

`K = 6000` ⇒ **full scale = 6000 mV**, i.e. the result is in **millivolts** and the
external divider is ≈1.82:1 against a 3.3 V reference. This is established from the
constant itself, not inferred from a threshold ladder.

Live: ch5 avg ≈ 2939 counts → **4305 mV**. Cell is LiHV (owner), so this is a normal
full/near-full resting voltage.

A second averager at `0x08001B90` reads the **odd** indices (ch5's counterpart,
ch9) and averages 4 the same way. ch9 sits at ≈3485 counts; under the same 6000 mV
scale that would be 5104 mV, which is not a 1S cell — so ch9 is a different node
(charger/VBUS rail, NTC, or a pod-ID divider). **Not identified.**

## Timers — no compare output reaches a pin

TIM16 and TIM17 are clocked and running, but both have `DIER=1` (update interrupt
only) with `CCMR`, `CCER` and all `CCR` registers **zero** — pure time bases, no PWM
on any pin. TIM1, TIM2 and TIM3 are dormant (not even clocked).

`DBGMCU_CR`/`APBFZ` are all zero and TIM15's `CNT` was confirmed to keep advancing
while the core was halted, so halted-core timer reads are trustworthy here.

## Button — PA0, polled

EXTI is entirely unconfigured (`IMR`/`RTSR`/`FTSR`/`PR` all zero, `SYSCFG_EXTICR1-4`
all zero), so **the button is polled, not interrupt-driven**.

PA0 is the only input with a pull-up, idling high. Verified by pull-resistor test:
forcing PUPDR to pull-down made `IDR` bit 0 follow (`481D`→`481C`→`481D` on restore).
A pin held by an external source would not move with a ~40 kΩ internal pull, so
**PA0 is high-impedance at rest = button to GND, unpressed**. PUPDR restored to
pull-up afterward.

(Note this is the same test that *failed* to resolve the ZSW 99152 ADC pin. It works
here precisely because the node is high-impedance; it is useless against a
low-impedance divider.)

## SPI2 — second bus, DMA-driven, idle

SPI2 is enabled as a master and armed but **not transacting**: `SR=0x02` (TXE set,
BSY clear), `DR` empty. Its init at `0x08004AE0` enables **IRQ9 and IRQ10** and its
pools reference **GPIOF** (`0x50001400`), a DMA block at `0x40020030`, and buffers at
`0x200015C8` / `0x2000160C`.

DMA channels 2 and 3 are configured with `CPAR` pointing at **both** `0x4000380C`
(SPI2_DR) and `0x4001300C` (SPI1_DR); `CNDTR=0` on both (idle).

A second master that stays silent with no cartridge attached looked like the best
candidate for the **pogo-pin data bus**. That is now doubtful: **SPI2 has no pins muxed
out** (see "External asset flash?" below), so it is initialised but electrically
unconnected. Whatever the pogo pins carry, it is not this SPI in its current config.

## External asset flash? — searched for, not found

The 80x160 RGB565 panel needs **25600 bytes for one full-screen image**, which makes an
external asset ROM a very reasonable expectation. It does not appear to be present.

**The internal image holds no bitmap assets.** Entropy per 1 KB block is a flat
5.5–6.2 from `0x08000000` to `0x08009000` — uniform compiled Thumb code — and then
erased `0xFF` to the end. There is no low-entropy, high-redundancy region anywhere
that could be a framebuffer, sprite sheet or palette. Real content is only ~37 KB of
the 62 KB "used" extent.

The only non-erased islands past the code are small persistent-state records, not art:

```
0x0800D000  21 43 34 12 80 D0 00 08 00 ...     magic 0x12344321 + self-pointer
0x0800F200  AA 55 AA 55 64 00 00 00 ... 78 56 34 12
0x0800F220  AA 55 AA 55 63 00 00 00 ... 78 56 34 12
```

Two `AA55AA55`-framed records ending in `0x12345678`, with a counter field differing by
one (0x64 / 0x63) — wear-levelled NVM slots (puff count / settings), 128 bytes each.

**But there is no bus for an external flash either**, which is the stronger argument:

- **No SPI NOR opcodes in the image.** No `0x9F` (RDID), `0xAB` (RES), `0x90` (REMS),
  `0x5A` (SFDP) anywhere as immediates. Any NOR driver needs a read opcode and almost
  always an ID probe. (Searching for `0x03`/`0x05`/`0x06` is useless — small immediates
  are everywhere in ordinary code.)
- **Not enough AF pins exist.** Device-wide there are only five non-debug pins in AF
  mode: PA3(AF4), PB3(AF0), PB6(AF3), PB7(AF1), PF0(AF3). PB3 + one of PB6/PB7 are
  SPI1 SCK/MOSI for the display. `GPIOF AFRL = 0x00000003` means **PF0 is the only
  AF pin on port F**, and `GPIOB AFRH = 0` means **no AF at all on PB8–PB15**. One pin
  cannot form a SCK+MOSI+MISO bus, and reading assets back specifically requires MISO.
- **The idle-high outputs are not chip selects.** PA4 and PB4 both idle high, the
  obvious CS candidates. Pull-testing each (switch to input, force pull-down then
  pull-up) showed **both follow the internal pull** — high-impedance, no external
  pull-up network, nothing attached. Both were restored to OUT / no-pull / ODR=1 and
  verified against their saved values.

So SPI2, despite being enabled and DMA-armed, has **no pins muxed out**. It is
initialised but electrically unconnected in this configuration — which also weakens
the earlier "SPI2 is the pogo data bus" guess.

**Conclusion: the UI is drawn procedurally, and no asset ROM exists.**

The static evidence above is structural (no MISO, no RDID opcode, no real CS), and a
structural argument can always miss a part that is merely idle. It is closed by direct
observation: **the operating device shows only text, no graphics** (confirmed by the
owner, who has run the unit but not opened it).

That removes the *motive* for external storage rather than just the means, which is the
stronger result. The 25600 B/frame figure was the entire reason to expect an asset ROM;
rendered text needs none of it. A glyph table plus rect fills fits easily in 37 KB — and
the ramp at `0x080092CC` (sequential `32 33 34 ... 3F`, a lookup ramp rather than a
string) is consistent with exactly that: a digit/character index, not artwork.

Remaining caveat is now narrow: an I2C EEPROM holding *non-graphical* data (calibration,
pod records) is not excluded — though I2C1/I2C2 are unreferenced and unclocked, so it
would have to be bit-banged. Nothing about the display needs it.

## Firmware review (static + live), 2026-09-29

> **Corrections from the C port, 2026-12-09 (`decomp/`, see `decomp/README.md` and
> `decomp/tools/notes_*.md`).** Every claim below was re-derived from the code and checked by
> emulator equivalence; hardware confirmation is still pending where noted.
>
> - **An external asset flash exists.** A 4 MB SPI NOR on SPI2 (PB6/PB7/PF0 AF pins, CS = PB8) holds
>   all graphics. `fill_rect`'s fifth argument is a NOR address, not an RGB colour; the blit task
>   DMAs NOR bytes straight into `SPI1->DR`. Only opcode 0x03 is used, which is why the RDID/SFDP
>   search found nothing. The "no asset ROM / procedural UI" conclusion below is wrong.
> - **LCD:** PA15 = CS, PB5 = D/C (swapped below). SPI1 MOSI = **PA12** (AF0 in `gpio_init`).
> - **`0x2000036C`** is the charge state (0/1/2), not mV. Battery mV = `0x200002D0`.
> - **ADC scan is backward** and the DMA buffer is 12 samples: `battery_read` averages the even
>   slots = **ch9/PB1**. The battery-vs-5.1 V pin assignment below may be inverted (probe needed).
> - **STOP gate is PA11** (charger status) high, not PA0. The boot screen (state 4) drives no GPIO.
> - Button: press > 5 ticks, release >= 10 ticks cycles the mode 1-2-3; "13" is a UI-state compare.
> - The pod frame parser does not clamp the percentage; the UART error callback leaves USART2 in
>   reset until the next sleep/wake (likely stock bug).


Method: function inventory from `push {..lr}` prologues + `bl` targets (231 functions),
call graph, then each subsystem read from the disassembly and cross-checked against live
RAM/registers. Tools: `tools/funcs.py`, `tools/gpio_census.py`.

### Architecture

Bare-metal superloop. **No RTOS**: `SVC` and `PendSV` vectors point at `bx lr` stubs.
**No bootloader** in flash: the reset vector goes straight into this image, and
nothing else in the array is executable. But `main()` (`0x0800020C`) copies the 48-word
vector table to `0x20000000` and sets **`VTOR = 0x20000000`** — the image is built
bootloader-ready (position-independent vector table) even though none is installed.
Startup: `Reset → SystemInit 0x08007EF0 (reads factory trim at 0x1FFF0F00) → __main
0x080000C0 (scatter-load: RW image 0x08009274, 0x6F8 B compressed by 0x080001B4; ZI
0x14A0 B) → main → app_main 0x08008D38` (never returns).

Stack: `0x20001B98`–`0x20002000` (1128 B). RAM `0x20000000`–`0x200000BF` is the vector
table copy; app variables start at `0x200000C0`.

### Interrupts (NVIC ISER = 0x10623400)

| IRQ | Vector | Role |
|---|---|---|
| 10 | `0x080022F9` | DMA1 CH2/3 (SPI1 TX DMA for the display) |
| 12 | `0x08000445` | ADC — AWD/EOC; `HAL_ADC_IRQHandler`. The **AWD callback is an empty stub** (`0x08003110 = bx lr`). AWD is armed on ch9, HT=1755, but does nothing. |
| 13 | `0x080080C5` | TIM1 BRK/UP (TIM1 clocked, otherwise dormant) |
| 17 | `0x08005B69` | LPTIM1 |
| 21 | `0x08007FB1` | **TIM16, 250 Hz** → `HAL_TIM_IRQHandler` → `PeriodElapsed 0x08005414`: the 4 ms tick |
| 22 | `0x0800803D` | **TIM17, 10 kHz** → same callback → runs `pod_link_task 0x08008164` |
| 28 | `0x08008815` | **USART2 RX** — pod frame parser |
| 5/6/7 | `0x0800239D/23D9/2429` | EXTI0_1 / EXTI2_3 / EXTI4_15 — **enabled only around STOP** (wake sources), which is why EXTI looked unconfigured while running |
| SysTick | `0x08007BB1` | 1 ms `HAL_IncTick` (tick var `0x200006EC`) |

### Main loop (`app_main 0x08008D38`)

Init: `HAL_Init`, clocks (`0x08007B5C`), IWDG, NVM (`nvm_find_latest 0x08006B6C`),
then a **warm-restart path**: if `RCC_CSR` bit 29 (IWDGRSTF) is set *and* the RAM
record at `0x200010B0+0x20` still has magic `0x55AA55AA` / trailer `0x12345678`, the
gauge/mode/counters are restored from SRAM instead of flash. SRAM survives an IWDG
reset, so a watchdog trip is nearly invisible to the user. (Live: `0x200001F8 =
0x20000000` — **the last reset was an IWDG reset**. `DBGMCU` freeze is off, so any
debugger halt > ~4 s trips it; the first flash dump did.)

Per-iteration: `iwdg_kick` → if not suspended: `button_task 0x080019CC`,
`ui_housekeeping 0x08001024`, **`session_task 0x0800126C`** (1888 B, the largest
function: pod power on/off ×8, nvm load/save ×6, thresholds 0x5DC/0xBB8/0xD7A/0xDAC/
0xFBE/0x1036/0x10FE = 1500/3000/3450/3500/4030/4150/4350 mV), `pod_power_task
0x08000F1C` → then a **UI state switch** on `0x20000324`:

| state | handler | notes |
|---|---|---|
| 0 | `0x08007430` (1456 B) | home screen; owns the **sleep decision** |
| 1 | `0x0800623C` | screen with 3-colour bars (0xD6B8/0x8A6B8/0x1076B8) |
| 2 | `0x080024A0` | fill-only screen, `bl_on`, timing 750/5000 |
| 4 | `0x08006874` | **initial state at boot**; drops PB0/PF1 low, reads a pin |
| 7 | `0x0800714C` | timed screen (`tick/250`, `tick/25` phases) |
| 8 | `0x08000D34` | battery-% screen using the mV tables at `0x080091A0` |
| 3,5,6 | none | |

then every 8 loops: `battery_read()` (discarding samples < 2400 mV) → average, and a
60-tick inactivity check that forces state 2.

### Drawing — seven-segment digits, no font

`fill_rect(x,y,w,h,rgb) 0x0800295C` (82 call sites) → `set_window` → `0x08006C84`
SPI1 **DMA** burst. `draw_number 0x08000A90` (616 B) renders digits as **6x11 px
segments built from fill_rect**, with a special case for "100" at y=17. `draw_digit
0x08000838`, `draw_icon 0x08000780`. Two byte paths exist: blocking (`0x08008C40/CE0`)
and IT/DMA (`lcd_cmd 0x08005A84`, `lcd_data 0x08005AD4`, used 32/97 times by the LCD
init). Colours are 24-bit RGB constants converted in `0x08002940`. **There is no glyph
table anywhere** — the `32 33 … 3F` ramp at `0x080092CC` sits inside the compressed RW
init image, not a font. Matches the owner's observation: text only.

Display control pins, all confirmed from code: **PB5 = CS, PA15 = DC, PB3 = SCK,
PB4 = RESET** (1-0-1 pulse in LCD init, held low in STOP), **PA4 = backlight/LCD
power** (`bl_on 0x0800236C`, 11 callers: boot, wake, screen-on), PB0 and PF1 are
driven **high before STOP and low in the state-4 handler** (active-low enables for
the display supply, most likely).

### Pogo link — single-wire UART, 57600 8E1

* **Wire:** PA2 (USART2_TX, AF4) and PA3 (USART2_RX, AF4) are **one net** — driving PA2
  low as an output pulled PA3 low. Turnaround is done with pin modes, not HDSEL
  (`HAL_UART_Init` clears CR3.HDSEL): `0x0800844A` sets PA2=AF4/PA3=IN to transmit;
  `0x0800596A` sets PA2=IN/PA3=AF4 to listen. `rx_enable 0x2000016E` gates the ISR so
  the transmitter ignores its own echo.
* **Pod → battery, 13 bytes** (ISR `0x08008814`): `5C` header … byte 12 = `33`.
  Parsed fields: `[1]` = percentage (clamped ≤100, `/10` → 0–10 bars; live copy
  `0x20000352`), `[2]` → `0x200002D4`, `[3..4]` 16-bit → `0x200002D4`, `[5..8]` 32-bit
  big-endian → `0x20000374` (pod identity; a change triggers `level = value /
  ((([9]<<8|[10]) - 150) * 500)` clamped 0–4 into `0x20000378` — a 5-step gauge),
  `[9..10]` 16-bit. Whole frame is copied to `0x20000818`. First valid frame sets
  bit 1 of `0x200001CC` (pod connected), zeroes `0x20000704` (pod struct) and the
  **idle counter `0x200002C0`**, and may switch UI state to 2. Inter-byte timeout
  counter `0x200000CA` is reset per byte. After each complete frame the ISR **disables
  RXNEIE and clears rx_enable**; the link task re-arms.
* **Battery → pod, 7 bytes** at `0x200007DC` via `HAL_UART_Transmit_IT 0x080059D8`
  from `pod_link_task 0x08008164` (runs from the 10 kHz TIM17 tick, 3-state):
  `[0]=0x80, [1]=0xC5, [2]=0x200007B4[26] + 0x20000368, [3]=mode 0x200001FD,
  [4]=pod_struct[8] | charger_flag, [5]=sum([1..4]) & 0xFF, [6]=0`. After TX it polls
  `ReadPin(PA2)` and a 50-tick guard before switching back to RX.
* **Live now:** USART2 CR1=0x342C (enabled), rx_enable=1, rx_count=0, frame buffer
  zero, tx buffer zero, pod struct zero, PA6=0 → **no pod attached, link idle**.

### Pod power switch — PA6

`pod_power_on 0x08002484`: `PA6=1`, `pod_struct[7]=1`. `pod_power_off 0x08002350`:
`PA6=0`, clears `[6..7]`. Called from `session_task` (6 off / 2 on) and
`pod_power_task 0x08000F1C`, which after asserting PA6 waits 50 ticks, then requires
**ch9 > 2400 mV for 50 consecutive ticks** before declaring the rail good, and
re-asserts every 3000 ticks. PA6 idles **low** (off) with nothing attached.

### Button — PA0, polled with debounce

`HAL_GPIO_ReadPin = 0x08003BD0`. `button_task 0x080019CC` reads `ReadPin(GPIOA, 1)`
each loop; the 250 Hz tick also samples it (`0x080055C0`). Press/hold thresholds in
the task: 5, 10, 13 ticks and a `0x200001E3` counter. Before STOP the power manager
reads PA0 and won't sleep while it is held.

### Power management

`enter_stop 0x08007BB8` (872 B), called from the home screen when
**`idle_ctr 0x200002C0 ≥ 1900` (250 Hz ticks ≈ 7.6 s) or `0x200001E3 ≥ 11`**, unless
bit 6 of `0x200001CC` is set (live: set → sleep inhibited, consistent with being on
the bench/charger). Sequence: DeInit SPI1/SPI2/DMA/ADC/USART2/TIM16/TIM17; drop the
clock to HSI (`0x08007AE0`); GPIO to low-power + **EXTI wake sources** (`0x08005BD4`):
**PA0** (button, EXTI0_1), **PA2/PA3** (pod line activity, EXTI2_3 — the handler calls
`0x08008B7C` to re-arm the UART), **pin 11** (charger status, EXTI4_15 — its handler
clears the charger flag `0x200001E5`); LCD reset low, backlight off, PB0/PF1 high,
`pod_power_off`; then `HAL_PWR_EnterSTOPMode 0x08003DB0` (SLEEPDEEP + WFI). On wake:
IWDG kick, re-init everything, `bl_on`. LPTIM1 is clocked and configured
(CFGR=0xE00) but not running — possibly a periodic wake that is currently unused.
Display timeouts held in RAM: `0x2000037C` (7000 ms at init, 40000 live) and
`0x20000384` (36000 / 35000).

Note: throughout this session the unit was on USB (owner confirmed), which is why the
sleep-inhibit bit is set. The cell is **almost certainly LiHV** (owner) — so a 4.30 V
reading is a normal resting voltage and is *not* evidence of charging on its own. The
firmware agrees: the charging ladder tops out at **4320 mV** and `session_task` uses a
**4350 mV** constant, both meaningless for a 4.20 V chemistry.

**IWDG:** prescaler /32, reload 4000 → ≈3.9 s at LSI 32 kHz. Kicked by
`0x08003C54` (10 sites: main loop, before/after STOP, in long draws).

### NVM — 12 KB wear-levelled record store at 0x0800D000

Layout: header page `0x0800D000` = `{0x12344321, 0x0800D080}`; then **94 slots x 128 B**
(`0x0800D080`–`0x0800FFFF`). A record is 8 words:
`{0xAA55AA55, pct, mode, f3, f4, f5, f6, 0x12345678}`. `nvm_find_latest 0x08006B6C`
scans slots for the first `0xAA55AA55` and loads it (`nvm_load 0x08006AB8` → RAM copies
`0x20000450..0x20000464`, with `pct` clamped ≤100 and `mode` clamped to 0–3).
`nvm_write 0x080069A0`: unlock (`0x080039C4`, keys `0x45670123/0xCDEF89AB`), erase,
program a 128 B page with interrupts masked (`0x080026E4`: 32 words, PGSTRT on the
last), lock, verify. `nvm_format 0x08006A88` erases 3 pages and rewrites the header.

Field meaning from their RAM writers: `pct` ↔ `0x2000034C` (0–100, **decremented in
`0x08001F48`, incremented in `0x08001492/0x08001F8C`**, compared with +5/+10/+20
hysteresis in `0x08002034..70` — a **battery gauge percentage with hysteresis**, live
= 100 at 4.30 V); `mode` ↔ `0x200001FD` (0–3, goes into TX byte 3 → a user setting
sent to the pod, e.g. power level); `f3` ↔ `0x20000380`, `f4` ↔ `0x20000370`
(session/puff counters written in `session_task`), `f5/f6` written in `nvm_write`
itself and the sleep path (`0x08007954`). Live record: `{100, 1, 1115, 4156, 68,
1092}`; the older slot held `{99, 1, 610, 4156, 67, 1092}`.

### Battery tables (`0x080091A0`, used by the state-8 screen)

Five mV ladders: 21 entries 3570→4320 (0–100 % in 5 % steps, **charging curve**),
21 entries 3400→4100 (**discharge curve**), 11 entries 3507→4165 (0–10 bars),
5 entries 3600→4100, 6 entries 3500→4000. `0x08009180/0x08009220` are the HAL HSI
frequency tables (4/8/16/22.12/24 MHz), `0x08009234` the flash-timing trim addresses.

### Things that are NOT in this image

No bootloader, no RTOS, no font/bitmap assets, no SPI-NOR driver, no CRC use beyond
the clock enable, no I2C, no coil/heater control, no PWM output of any kind.

## Live pin map (union over 18 settled frames)

| Pin | Mode | Notes |
|---|---|---|
| PA0 | IN, pull-up | **button** (polled, active low) |
| PA1 | AN | |
| PA2 | IN | **USART2_TX (AF4 when transmitting)** — same net as PA3 |
| PA3 | AF4 | **USART2_RX** — pogo data wire |
| PA4 | OUT, high | **backlight / LCD power enable** (`bl_on`) |
| PA5 | AN | **ADC ch5 = battery sense** |
| PA6 | OUT, low | **pod power switch** (`pod_power_on/off`), low = off |
| PA7–PA10 | AN | |
| PA11 | IN | **charger status** (EXTI11 wake); toggled 0→1 during the session |
| PA12 | AF0 | |
| PA13 | AF0 | **SWDIO — debug, not a board feature** |
| PA14 | AF0 | **SWCLK — debug, not a board feature** |
| PA15 | OUT | **display DC** |
| PB0 | OUT, low | high in STOP, low in run — active-low enable (display supply?) |
| PB1 | AN | **ADC ch9** ≈5.1 V — VBUS vs pogo rail **unconfirmed** (needs Glasgow rail sweep) |
| PB2 | AN | |
| PB3 | AF0 | **SPI1_SCK** |
| PB4 | OUT, high | **LCD RESET** (1-0-1 at init, low in STOP) |
| PB5 | OUT, high | **display CS** (active low) |
| PB6 | AF3, pull-down | SPI1 MOSI candidate |
| PB7 | AF1, pull-down | SPI1 MOSI candidate |
| PB8 | OUT, low, pull-down | |
| PB9–PB15 | IN | unused |
| PF0 | AF3, pull-down | SPI2-related |
| PF1 | OUT, low | same pattern as PB0 |
| PF2, PF3 | AN | |
| PF4, PF5 | IN | |

## Safety

- **PA6 switches power to the daughter board (coil + its MCU).** Do not drive PA6
  high on the bench with a daughter board attached; the daughter MCU decides when to
  fire the coil, and powering it is the only thing this board does to enable that.
- PB0/PF1/PB8 remain partially characterised — do not drive them.
- **Halting the core for more than ~4 s trips the IWDG** (no DBGMCU freeze). The
  firmware recovers via the SRAM warm-restore path, but expect a reset.
- Cells in these units have no protection circuitry, and this one is **LiHV (≈4.35 V
  full)**. Remove the cartridge before flashing or bench work.

## Lessons learned — hardware

What this board taught that transfers to the next one. Process mistakes are in
"Errors made and corrected"; this is about the silicon and the product.

1. **One die, two register-map families.** RCC and the peripheral map are
   STM32G0-style (`APBENR1/2` at `+0x3C/+0x40`; TIM16/TIM17 at `0x40014400/800`),
   but the USART is F1-style (`SR/DR/BRR/CR1` at `+0/+4/+8/+0xC`). Decoding either
   with the other family's offsets produces confident nonsense (zero enables while
   peripherals run; "UART disabled" while it is receiving). Pin the layout from
   something the firmware does — its ISR reads status at `+0` and data at `+4`.
2. **SYSCLK comes from `SysTick RVR`.** `47999` ⇒ 48 MHz in one read; timer-delta
   measurement over GDB is unusable.
3. **The IWDG runs while halted** (no DBGMCU freeze, ≈3.9 s period). The chip reset
   under the first dump; the firmware warm-restored from SRAM (`IWDGRSTF` + RAM
   magic) and it was only visible in the reset-flags register.
4. **Sizes are measured, not looked up:** 64 KB flash by the `0xFF → 0x00` edge,
   8 KB SRAM by marker walk with an aliasing check.
5. **The pogo bus is a single-wire UART on the TX *and* RX pins of one USART.**
   PA2/PA3 are one net (driving PA2 low pulled PA3 low). Turnaround is by pin-mode
   swap, not HDSEL; RX is gated during TX. 57600 8E1; frames `5C … 33` in and
   `80 C5 … sum8 00` out.
6. **The heater is not here.** Coil + puff sensor + their MCU are on the daughter
   board; this board's only heater-relevant line is the **PA6 power switch**. No
   PWM exists anywhere. The safety focus moves from "gate pins" to "the pin that
   powers the other MCU".
7. **ADC: read the DMA buffer, never `DR`; identify slots by value.** Two scanned
   channels alternate into `DR`; the 11-slot circular buffer rotates phase. Scale
   comes from the firmware's own constant (`×6000>>12` ⇒ mV, ≈1.82:1 divider).
8. **The cell is LiHV.** 4.30 V at rest is normal; the firmware's ladders end at
   4320/4350 mV. Don't read 4.3 V as "charging" on this class.
9. **ch9 ≈5.1 V while on USB is not yet VBUS.** A boosted pogo rail reads the same.
   Only a Glasgow-controlled input-rail sweep settles it — left open on purpose.
10. **Display is NV3023-family, not ST7735.** CASET/RASET/RAMWR plus a +24 offset
    is common to all 80x160 parts; the `0xFF A5` unlock and `0x83/0x86–89/0x93–96/
    0xC1/C3/C5` set identify the controller. The init is inline code, so table
    searches miss it. Control pins: PB5 CS, PA15 DC, PB3 SCK, PB4 RESET, PA4
    backlight/power.
11. **No asset store, and a UI can genuinely need none.** Digits are 6×11 px
    seven-segment rectangles from `fill_rect`; the "font ramp" was the compressed
    RW init image. Evidence that removes the *need* for a part (owner: text only)
    beats evidence that fails to find it (no opcodes, no MISO pin).
12. **NVM is a 12 KB wear-levelled record store at the top of flash** (header
    `12344321` + pointer, 94 × 128 B slots, `AA55AA55 … 12345678` records). The
    battery percentage is persisted with hysteresis; expect this on anything with
    a gauge that must not jump after reset.
13. **EXTI can look unused on a running snapshot** when it is only configured
    around STOP. The wake sources (PA0 button, PA2/PA3 line activity, PA11 charger)
    were only visible in the sleep-entry code and the EXTI IRQ handlers.
14. **`VTOR` pointing at SRAM with no bootloader present** is a build convention,
    not evidence of a second stage — check the reset vector and the flash content
    before assuming a loader.
15. **Pull-resistor nudging is a high-impedance-only test.** It named the button
    and cleared PA4/PB4 of external loads here, and could not touch a battery
    divider on the previous board. Same test, opposite usefulness, by node
    impedance.

## Errors made and corrected

Recorded so they are not repeated:

1. **"USART2 is disabled (UE=0)."** Wrong — and the *original* half-duplex guess was
   right. The USART on this part has the **F1-style register map** (`SR +0`, `DR +4`,
   `BRR +8`, `CR1 +0xC`). What was read as "CR1=0xD0" is `SR` (TXE|TC|IDLE), and
   `+0x0C = 0x342C` is CR1 with **UE=1, M=1, PCE=1, RXNEIE, TE, RE**. `+0x08 = 0x341 =
   833` → 48 MHz/833 = **57.6 kbaud**. USART2 is live, **57600 8E1**, RX-interrupt
   driven. See Firmware review.
2. **"PA3 toggles IN⇄AF, so it's a half-duplex line turning around."** Half right. The
   one-time transition in frames 0–1 was startup, but the firmware *does* turn the
   line around by swapping pin modes: PA2 → AF4 (TX) + PA3 → IN to transmit, then
   PA2 → IN + PA3 → AF4 (RX) to listen. PA2 and PA3 are the **same net** (driving
   PA2 low pulled PA3 low).
3. **"The 160x160 loop is a framebuffer flush from `0x20001768`."** Wrong. The byte
   sent is loaded from `[sp,#4]` which is set to 0 and never incremented — it is a
   **clear-to-black**, and `0x20001768` is the 4-byte command-parameter buffer, not a
   framebuffer.
4. **"GPIOA is unused"** (from the literal census). Wrong — the known literal-pool
   blind spot. GPIOA is built inline as `movs r0,#5; lsls r0,#28` at `0x08001EAA` and
   elsewhere. My first pattern scan missed it because it only stepped word-aligned
   offsets. `IOPENR=0x23` proves GPIOA is clocked.
5. **Peripheral-literal census with a loose address range** produced mostly false hits
   from unaligned code bytes. Only exact word-aligned base matches are meaningful.
6. **Averaging raw `ADC_DR` across frames.** Meaningless — two channels alternate into
   one register. Had to go to the DMA buffer.
7. **RCC enable-register offsets** were read at `+0x14/+0x18/+0x1C` (zeros while SPI and
   ADC ran), then at `+0x34/+0x38/+0x3C` with the wrong names. The G0 layout is
   `IOPENR +0x34`, `AHBENR +0x38`, `APBENR1 +0x3C`, `APBENR2 +0x40`.
8. **Timers labelled TIM14/TIM15** — they are TIM16/TIM17 (G0 map), which is what
   their IRQ vectors (21/22) said all along.
9. **"SPI2 is the pogo data bus", then "SPI2 is unmuxed so the bus is bit-banged".**
   Neither; the bus is USART2 on PA2/PA3, which the very first snapshot showed in AF4.
10. **Display called ST7735** from a shared command set; it is NV3023-family.
11. **Pool-extraction regex matched 7 hex digits after the leading `8`** (pool
    addresses have 6), so two rounds of "pools: []" and an empty increment search were
    silent false negatives. Verified tooling on a known hit before trusting a null.
12. **First GPIO census walked backwards** and applied `lsls` before seeing the `movs`,
    printing GPIOA as `0x5`. Rewritten to simulate forward from the window start.

## Open questions

- **Coil/heater drive** — resolved: not on this board. The coil, puff sensor and their
  MCU are on the pogo-connected daughter board (owner's information, consistent with
  everything found: no PWM, no gate, and a UART link that carries pod status).
- **Pogo pin mapping** — data pin = PA2/PA3 single-wire UART (established). The
  switched-power pin is controlled by **PA6** via `pod_power_on/off()` (established from
  code); whether PA6 drives a FET directly or an enable is not known. Ground is the third.
- **Where display assets come from** — no assets in internal flash and no wired external
  bus found. Procedural drawing is the leading explanation; a PCB look would confirm.
- **ADC ch9 / PB1 — UNCONFIRMED.** Reads ≈5.1 V. The unit **was on USB for the whole
  session** (owner confirmed), so VBUS is the natural candidate, but that is
  correlation only: a boosted pogo rail would read the same while the charger is
  present, and the pod task's "ch9 > 2400 mV after asserting PA6" check fits either.
  **To close:** power the unit from a Glasgow-controlled rail instead of USB and step
  it (e.g. 4.5 → 5.5 V); if ch9 tracks the rail it is VBUS sense, if it holds it is a
  regulated pogo rail. Not done yet — do not treat ch9 = VBUS as established.
- **PA3 AF4** — resolved: USART2_RX.
- **SPI1 MOSI** — PB6 (AF3) or PB7 (AF1); not disambiguated.
- **Display controller exact part** — NV3023-family by register set; exact variant
  unconfirmed without a teardown.

## Tools

- `tools/snapshot.gdb` — one-shot peripheral + GPIO dump
- `tools/oneframe.gdb` — single settled frame; run in a shell loop for N frames
- `tools/funcs.py` — function inventory (prologues + `bl` targets) and call graph
  from the objdump listing; writes `cg.json` used by the review scripts
- `tools/gpio_census.py [lo hi]` — every `gpio_write(port,mask,level)` and
  `HAL_GPIO_Init(port,{pin,mode,pull})` call site with arguments resolved by
  forward-simulating the preceding instructions (handles the inline GPIOA idiom)
- `tools/frames.py` — pyrsp version, **does not work with this BMP**: pyrsp's attach
  expects a bare `T05` and this probe returns `T05thread:1;`. Kept for reference.

Transport: Black Magic Probe (ESP32-C6, v1.6.1-107) on `/dev/cu.usbmodem1101`.
Note several other `/dev/cu.usbmodem*` devices are present; only 1101 is the BMP.

Capturing frames via `continue &` + `interrupt` in a single GDB session races
("Cannot execute this command while the target is running"). Use N independent
short GDB invocations instead.
