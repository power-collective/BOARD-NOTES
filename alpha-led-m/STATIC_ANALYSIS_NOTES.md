# alpha-LED-M (`alpha_led_m.bin`) — static analysis findings

Target: PuyaSemi **PY32F002B / PY32C641**, Cortex-M0+ (ARMv6-M, Thumb).
Board silkscreen `alpha-LED-M-V0.2`, date code 250820.
**Product category: vape** (different brand/form factor from the BD0053/BD0073 boards, same
category). See §4 — this image runs the whole board: the LED array, the battery gauge, the puff
*accounting*, the UI state machine and the **two coil gates PA1 / PB0**, which it switches in
software from the SysTick handler after a coil open / short check (§4.5; gates bench-confirmed in
the README). No firing path gated on the puff flag `0x2000000a` was found (open, §4.5).
Image: `alpha_led_m.bin`, 24 KB, md5 `04b782ece051e42d8f1ad81e15e52af7`, load `0x08000000`,
**single program** (no bootloader split; one vector table at `0x08000000`, VTOR never relocated).
Code+rodata end `0x08003c7e`; a lone 16-byte **config page at `0x08005f80`** sits in the last
4 KB sector, everything between is erased `0xff`.
Method: `../../RE_METHODOLOGY.md` §4 (static, radare2). Date: 2026-09-18.
Sibling notes: `../bd0073/`, `../bd0099/`, `../xf0013mb/` — those are **PY32F030x8** parts with a
different memory map. What carries over: the PLS916H-class LED bit-bang, the `Vrefcal*4095/raw`
battery formula, the mV→% interpolation table, the flash-backed cumulative counter, and the
low-battery lockout. What does **not**: BD0073's TIM1 heater channels (the coils here are
switched by GPIO in software), its ADC analog-watchdog sag cut-off and its DMA (§4.5).

> **Static inference vs live-confirmed.** Everything below is static unless marked **[LIVE ✔]**
> (agrees with the register snapshot taken on the running board, `snapshot_live_1.json`,
> 2026-09-18) or **[LIVE ✘]** (disagrees — repeated in §12). Nothing here was re-measured on
> hardware by this pass; no hardware, serial port or probe was touched.

Reproduce any listing with:

```sh
r2 -q -a arm -b 16 -m 0x08000000 -e asm.cpu=cortex -e scr.color=0 \
   -c 'aaa; pdf @ 0xADDR' alpha_led_m.bin
```

`tools/r2_afl.txt` = full `afl` (175 functions); `tools/full_disasm.txt` = linear `pD` of the
whole image; `tools/r2_periph_scan.py` → `tools/periph_census.txt` = peripheral census with the
inline `movs/lsls` fix; `tools/decode_gpio_table.py` → `tools/gpio_table.txt` = the MX_GPIO_Init
pin table; `tools/r2_show_fn.sh` = per-function listing helper.

---

## 0. Live anchors vs static — agreement table

| Item | Static | Live | |
|---|---|---|---|
| SP `0x200004F8`, reset `0x080000E1`, VTOR `0x08000000` | vector table @`0x08000000`; `SystemInit` writes `SCB->VTOR = 0x40021000<<15 = 0x08000000` | same | ✔ |
| **SYSCLK = 24 MHz** (HSI_FS=4, HSIDIV=1, no PLL on this part) | `SystemInit` `fcn.08002f30` loads OTP `0x1FFF0100` HSI-24 MHz trim into `RCC_ICSCR[15:0]` | CR=0x500 (HSIDIV=0→/1), ICSCR HSI_FS=4, CFGR=0 (SW=HSI) | ✔ |
| **SysTick = 2500 Hz (400 µs)**, RVR 9599, IRQ on | `HAL_InitTick` `fcn.080030a8`: `SystemCoreClock/0x9C4` − 1 = 24e6/2500−1 = 9599; CSR=7 | CSR=0x10007, RVR=0x257F=9599 | ✔ |
| NVIC ISER = 0 — no IRQ ever enabled | no `NVIC_EnableIRQ` reachable; only `fcn.08002980` (SetPriority) is called | ISER=0 | ✔ |
| IOPENR A/B/C | `fcn.080023d0(1)`, `(2)`, `(4)` in `MX_GPIO_Init` | 0x7 | ✔ |
| APBENR2 = TIM1 + ADC only | `fcn.080020b8(1<<20)` ADC, `fcn.08003978(1<<11)` TIM1 | 0x00100800 | ✔ |
| APBENR1 = LPTIM(31) + PWR(28) + DBG(27) | `fcn.08002584` LPTIM, `fcn.0800075c` PWR | 0x98000000 | ✔ |
| No USART/SPI/I2C/TIM14 clock | no enable site; TIM14 literal only in a dead `if (base==TIM1||TIM14)` test | SR/CR1 all 0 | ✔ |
| **TIM1 CH3 on PB5 (AF2)**, PSC 2399, ARR 99, PWM1, CC3E, CC3P=0, MOE | `fcn.080006b0` (GPIOB pin 0x20 → AF2), `fcn.08000704` | CCMR2=0x0070, CCER=0x0100, PSC=0x95F, ARR=0x63, BDTR=0x8000 | ✔ |
| TIM1 CH3 duty CCR3 is **software-animated** — the sole writer is `0x08002bd6` | animation engine `fcn.080033f0`, table `0x08003b38` | CCR3=0x2E=46 (mid-ramp) | ✔ (§4.2) |
| **Breathing ramp period 3.0 s** (idle animation id 5: hold 1500 ms + fade 1500 ms, repeat 0xFF) | `0x08003b74` | measured **3.07 s** trough-to-trough | ✔ |
| **Coil gates PA1 / PB0 switched in software**, no timer channel on them | gate writes in `fcn.08002ec0` / `fcn.08002cf8`, modulator `fcn.08002e20` from SysTick, §4.5 | only TIM1 CH3 enabled; README bench test: PA1 / PB0 are the coil gates | ✔ |
| **ADC ch9 → battery gauge**, two 11-entry mV→% tables | `fcn.08000c24`/`fcn.08000cdc` → `fcn.08000c38` | DR 1274–1281 → 3839–3860 mV | ✔ |
| **Cell is 4.2 V type** (tables top out at 4120 / 4220 mV) | `0x08003a08`, `0x08003a1e` | — | ✔ static |
| **Low-battery lockout** ≤3600 mV, clears ≥3760 mV | `fcn.08000a58` | — | ✔ static |
| **PB2 polled into flag `0x2000000a`** (not EXTI); firing requires PB2 LOW | `fcn.080009e0` reads `GPIOB_IDR & 4`; `fcn.08000fec` | PB2 IN, always 1; the mic is **PB3** (README bench test) | ✔ read / meaning open |
| ADC: polled, CHSELR one channel at a time, SMPR=7, VREFEN | `fcn.08000468` (ADSTART→poll EOC→ADSTP→DR), `fcn.080005d4` init | CR=1, SMPR=7, CCR=0x00400000, CHSELR=0x200 | ✔ |
| **ADC ch9 = VREFINT (internal)**, `VDD_mV = Vrefcal*4095/raw` | `fcn.08000b60`; `Vrefcal` from UID `0x1FFF0022/23` | DR=1299 → 4914000/1299 = 3783 mV | ✔ |
| ADC also uses **ch1 and ch2** (external) | `fcn.080019d0` (mask 0x002), `fcn.08001958` (mask 0x004) | not visible in one snapshot (CHSELR left at 0x200) | ✔ consistent |
| **COMP1 / COMP2 completely unused** | **zero** COMP literals or inline refs in 24 KB; APBENR2 bit21/22 never set | C1_CSR=0x01c00000 but **COMP1EN clock is OFF** | ✘ see §5 — the live read is an unclocked/reset value, not firmware config |
| LPTIM: LSI clocked, PRESC /128, ARR 0x33, **left disabled** | `fcn.08002630` + `fcn.08002584`; `CR.ENABLE` set only in `fcn.08002674` (sleep path) | CFGR=1, ARR=0x33, CR=0 | ✔ |
| IWDG PR=3 (/32), RLR=1000 → ~1 s @ LSI 32.768 kHz | `fcn.08002fac` | PR=3, RLR=0x3E8 | ✔ |
| EXTI: **event (EMR) not interrupt (IMR)**, lines 1/2/3 on port B | `fcn.080018ac` (sleep) arms, `fcn.08001884` (wake) disarms | IMR=0, EXTICR1=0x01010100, RTSR=0xC, FTSR=0x2 | ✔ |
| EXTI EMR bit29 | **never written by firmware** | EMR=0x20000000 | ✘ reset default (§9) |
| PWR_CR1 SRAM_RETV (bit17) set, LPR[15:14] cleared | `fcn.0800075c` | CR1=0x00060000 (bits 17,18) | ✔ bit17; bit18 is a reset default |
| GPIO mode/speed for all 11 configured pins | `MX_GPIO_Init` table `0x08003a34` | MODER/OSPEEDR match exactly for PA1/3/4/5/6/7, PB0/1/2/3, PC1 | ✔ |
| GPIOA PUPDR | table's 4th field is **OSPEEDR**, not PUPDR — no pull is ever programmed on port A | PUPDR=0 | ✔ |
| PC0 AF/pull-up, PA2 AF | **never touched by firmware** | AF0 + pull-up / AF0 | ✘ SWD pins, reset defaults (§3) |
| Persistent **puff-time** page `0x08005f80`, magic `0xADA65822` + checksum | `fcn.08000d70` read, `fcn.08000dd4` write | magic present at `0x08005f80`, counter = 3,256,312 | ✔ |
| PC seen in main loop `0x08002dac`/`0x08002db0` | `fcn.08002da8`, first call of the main loop body | same | ✔ |
| PC seen at `0x0800391c` | `main` `fcn.080038f4` loop, the `0x2000005d` flag test | same | ✔ |
| PC seen at `0x0800011e` | `fcn.080000fc` = `__aeabi_uidiv` (called from everywhere) | same | ✔ |

---

## 1. Boot chain and function inventory

```
reset 0x080000E1  (fcn.080000de)
  └─ blx  fcn.08002f30   SystemInit  — RCC_ICSCR ← OTP HSI-24 MHz trim (0x1FFF0100) and
  │                                    LSI trim (0x1FFF0144); SCB->VTOR = 0x08000000;
  │                                    fcn.08000d34(100) = ~100 × 3000-iteration spin
  └─ bx   0x080000c1     SP = 0x200004F8
        └─ fcn.08000444  Keil __main / scatter-load (table 0x08003bf4..0x08003c14,
        │                fcn.0800337c = __scatterload_copy, fcn.0800338c = zero-init)
        └─ fcn.080000c8 → **main = fcn.080038f4**
```

**`main` = `fcn.080038f4`** (86 bytes):

1. `fcn.08000824` — **early clock/board bring-up**: RCC_CR HSION, wait HSIRDY,
   CFGR HPRE=0 + SW=0 (HSI, /1), wait SWS==0, CFGR PPRE=0; then
   `fcn.080023ec(24000000)` (a non-IRQ SysTick at 1 kHz, CSR=5 — a *blocking* delay base)
   and `fcn.08002448(24000000)` (stores SystemCoreClock).
2. `fcn.08000d50(1000)` — 1000 × 400 µs ≈ **400 ms** power-on settle.
3. `fcn.08002f78` — **full peripheral init**, see below.
4. Loop `0x08003906 .. 0x08003948`, three one-shot flags in SRAM:

| Addr | Flag | Handler |
|---|---|---|
| `0x2000005c` | (set/cleared, no work) | — |
| `0x2000005d` | **tick flag** | `fcn.08003170` IWDG kick → `fcn.08001ef0` buttons → `fcn.08000fec` animation step → `fcn.08001384` mode state machine |
| `0x2000005e` | secondary | `fcn.08000b88` |

Every iteration first calls `fcn.08002da8` (§4). No NVIC interrupt is enabled; the one
exception that runs is **SysTick** (`CSR.TICKINT` set, vector `0x08002F29` → `fcn.08002f28` →
`fcn.080030ec`), which also runs the coil-gate modulator `fcn.08002e20` (§2, §4.5).

`fcn.08002f78` — **peripheral init**, in order:

| Call | Role |
|---|---|
| `fcn.0800339a(1)` | enter critical / disable something (paired with `(0)` at the end) |
| `fcn.080030a8` | **HAL_InitTick** — SysTick = `SystemCoreClock/2500` − 1 = 9599, prio 3, CSR=7 |
| `fcn.080031d0` | **MX_GPIO_Init** — §3 |
| `fcn.080004e4` | **MX_ADC_Init** — §6 |
| `fcn.08003978` | **MX_TIM1_Init** — §3/§4 |
| `fcn.08000504` | read **Vrefint factory calibration** from UID `0x1FFF0022/23` (§6) |
| `fcn.08002630` | **MX_LPTIM_Init** — §7 |
| `fcn.08002fac` | **MX_IWDG_Init** — §8 |
| `fcn.08000d70` | read the **config page** `0x08005f80` — §11 |
| `fcn.08001354` | application state reset |

Function inventory (the ones that matter):

| Address | Role |
|---|---|
| `fcn.080038f4` | **main** |
| `fcn.08000824` | early clock bring-up (HSI 24 MHz, /1) |
| `fcn.08002f30` | `SystemInit` |
| `fcn.08002f78` | peripheral init (table above) |
| `fcn.080030a8` | `HAL_InitTick` — the real 2500 Hz SysTick |
| `fcn.080023ec` | second SysTick config, `arg/1000`, CSR=5 (no IRQ) — blocking-delay base |
| `fcn.080031d0` | `MX_GPIO_Init`, table-driven from `0x08003a34` |
| `fcn.08002270` | `HAL_GPIO_Init` (full version, only used for the TIM1 AF pin) |
| `fcn.080023a0`, `fcn.080023a4` | GPIO **BRR** (+0x28) — drive pin **LOW** (two identical thunks) |
| `fcn.080023a8`, `fcn.080023ac`, `fcn.080023b0` | GPIO **BSRR** (+0x18) — drive pin **HIGH** (three identical thunks) |
| `fcn.0800236a` / `fcn.0800237c` / `fcn.0800238e` | read IDR / IDR / ODR |
| `fcn.080006b0` | TIM1 CH3 PWM channel config + **PB5 → AF2** |
| `fcn.08000704` | TIM1 time base: PSC 2399, ARR 99, BDTR MOE, CR1 CEN |
| `fcn.080004e4` / `fcn.080005d4` / `fcn.08000578` | ADC init / config / **calibration** |
| `fcn.08000468` | **polled ADC read** (arg = CHSELR mask) |
| `fcn.08000b60` | **VDD in mV** = `Vrefcal × 4095 / raw(ch9)` |
| `fcn.08001958` / `fcn.080019d0` | read ADC **ch2** / **ch1** with PA5 excitation (§6) |
| `fcn.08000504` | Vrefint calibration from UID (§6) |
| `fcn.08002d50` | level-bar percentage `(V²/Vmax²)×100`, clamped 0..100 |
| `fcn.08000c38` | **mV → battery %**, 11-entry interpolating table lookup |
| `fcn.08000c24` / `fcn.08000cdc` | battery % via table **A** `0x08003a08` / table **B** `0x08003a1e` |
| `fcn.08000ca8` / `fcn.08000ad4` | battery re-read + rate-limit / **10-sample battery average** |
| `fcn.08000a58` | **low-battery lockout** — 3600 mV trip, 3760 mV release |
| `fcn.08000c08` / `fcn.08000ab4` / `fcn.08000b30` | liquid counter set / read as % / **debit** |
| `fcn.080009e0` | polled PB2 + debounce, sets flag `0x2000000a` (PB2's meaning open, §4.3) |
| `fcn.080033f0` | **LED animation engine**, table `0x08003b38` (the breathing ramp) |
| `fcn.08002b40` | TIM channel config — contains the **sole `TIM1->CCR3` write** at `0x08002bd6` |
| `fcn.080008fc` / `fcn.08000940` / `fcn.08000984` | LED-driver **START** / **STOP** / **byte** bit-bang (§10) |
| `fcn.080039f4` | one-byte LED-driver command (START + byte + STOP) |
| `fcn.080032b8` | 64-bit LED-driver **config frame** |
| `fcn.0800291c` | **frame push** — 8 bit-planes × 8 bytes from `0x200000a4` |
| `fcn.080008ac` | LED-driver **init sequence** `0x1F, 0x78, 0x84, cfg(7,0), 0x8C` |
| `fcn.080026d0` | **blink-code sequencer**, table `0x08003af4` (§4.7) |
| `fcn.08001fd8` | blank the 8-byte frame buffer and push it |
| `fcn.08001ef0` | **button handler** — PB3 / PB1 debounce + multi-press (§4.1) |
| `fcn.08002cb6` | generic edge/debounce helper |
| `fcn.08002c70` | event dispatch (class, code) |
| `fcn.08001914` / `fcn.08000fec` | animation-step frame fetch / dispatch |
| `fcn.08001384` | **mode state machine**, `switch` on `0x2000001a` via `fcn.08003360` |
| `fcn.08003360` | `__ARM_common_switch8` |
| `fcn.08002da8` | main-loop pre-step: in mode 10, wait for both coil gates off (PB0/PA1 high) and snapshot two percentages |
| `fcn.08002e20` / `fcn.08002ec0` / `fcn.08002cf8` | coil-gate modulator (from SysTick) / gate update / both gates off (§4.5) |
| `fcn.0800304c` | **sleep entry** — §9 |
| `fcn.08003184` | **wake / re-init** — §9 |
| `fcn.08003028` | STOP loop body (LPTIM start, WFE, IWDG kick) |
| `fcn.0800075c` | **STOP mode**: PWR clock, PWR_CR1, SCB SLEEPDEEP, `sev; wfe; wfe` |
| `fcn.080018ac` / `fcn.08001884` | EXTI wake arm / disarm (§9) |
| `fcn.08002584` / `fcn.08002630` / `fcn.08002674` | LPTIM clock (LSI) / init / **start** (§7) |
| `fcn.08002fac` / `fcn.08003170` | **IWDG start** / **IWDG kick** (§8) |
| `fcn.08000d70` / `fcn.08000dd4` / `fcn.08000e9c` | config page read / write / checksum (§11) |
| `fcn.08000e1c` / `fcn.0800186c` | flash program / flash read (keys `0x45670123`/`0xCDEF89AB` @ `0x08001eb8`) |
| `fcn.080000fc` / `fcn.08000128` / `fcn.08000150` | `__aeabi_uidiv` / `idiv` / 64-bit shift |
| `fcn.08000d34` / `fcn.08000d62` / `fcn.08000d50` | spin ×3000 / spin ×8 / delay in 400 µs ticks |
| `fcn.080000d8` | innermost `subs/bne` delay loop |

## 2. Interrupts — the vector table is almost empty

| Offset | Vector | Value | Points at |
|---|---|---|---|
| `0x00` | initial SP | `0x200004F8` | top of the 3 KB SRAM |
| `0x04` | Reset | `0x080000E1` | `fcn.080000de` |
| `0x08` | NMI | `0x0800297F` | `fcn.0800297e` |
| `0x0C` | HardFault | `0x08001ECD` | `fcn.08001ecc` |
| `0x2C` | SVC | `0x08002CB5` | `fcn.08002cb4` |
| `0x38` | PendSV | `0x08002C6D` | `fcn.08002c6c` |
| `0x3C` | **SysTick** | `0x08002F29` | `fcn.08002f28` → `fcn.080030ec` |
| `0x4C`,`0x50` | IRQ3 FLASH, IRQ4 RCC | `0x080000F3` | `0x080000f2` = `b .` (default) |
| `0x54` | IRQ5 EXTI0_1 | `0x08000E31` | `fcn.08000e30` |
| `0x58` | IRQ6 EXTI2_3 | `0x08000E55` | `fcn.08000e54` |
| `0x5C` | IRQ7 EXTI4_15 | `0x08000E79` | `fcn.08000e78` |
| `0x70`,`0x74`,`0x78` | IRQ12 ADC_COMP, IRQ13 TIM1_BRK_UP, IRQ14 TIM1_CC | `0x080000F3` | default `b .` |
| `0x84` | IRQ17 LPTIM1 | `0x0800257D` | `fcn.0800257c` |
| `0x8C` | IRQ19 TIM14 | `0x080000F3` | default `b .` |
| all others | | `0x00000000` | **unpopulated** |

**Every one of these is dead code.** `NVIC_ISER = 0` [LIVE ✔] and there is no
`NVIC_EnableIRQ` call anywhere in the image, so the three EXTI handlers and the LPTIM handler
never run. The EXTI lines are armed as **events** (EMR), not interrupts, precisely because no
IRQ is enabled (§9).

SysTick is the exception (exception 15, not gated by ISER): `CSR.TICKINT` is set and the slot
points at `fcn.08002f28` → `fcn.080030ec`, which runs every 400 µs and calls the coil-gate
modulator `fcn.08002e20` ([tools/full_disasm.txt:7132](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L7132); §4.5). Everything else is polled.

## 3. Clocks, timing constants, peripheral census, and the pin map

### 3.1 Clock tree — SYSCLK is 24 MHz, **not** 9.6 MHz

The prompt's working assumption of a 1 ms tick gives 9.6 MHz; the code says otherwise:

- `SystemInit` `fcn.08002f30` copies the **24 MHz** HSI trim word from OTP `0x1FFF0100`
  (`RCC_HSICALIBRATION_24MHz`) into `RCC_ICSCR[15:0]`. That word carries `HSI_FS` in bits [15:13];
  live `ICSCR = 0x013192E4` → `(0x92E4 >> 13) & 7 = 4`, and the HAL's table is
  `{0,0,0,0,24 MHz,48 MHz,0,0}` → **HSI = 24 MHz**.
- `RCC_CR = 0x500`: HSION(8) + HSIRDY(10); `HSIDIV[13:11] = 0` → **÷1**.
- `RCC_CFGR = 0`: SW = HSISYS, HPRE = ÷1, PPRE = ÷1. There is no PLL on this part.

→ **SYSCLK = HCLK = PCLK = 24.000 MHz** [LIVE ✔].

### 3.2 Derived timing constants

| Constant | Where | Value |
|---|---|---|
| SysTick reload | `fcn.080030a8`: `SystemCoreClock / 0x9C4` − 1 | 24e6/2500 − 1 = **9599** → **400 µs tick, 2500 Hz** |
| second SysTick | `fcn.080023ec`: `arg / 1000` − 1, CSR=5 | 23999 → 1 kHz, no IRQ (blocking delays) |
| TIM1 PWM | PSC 2399, ARR 99 | 24e6 / 2400 / 100 = **100 Hz** |
| TIM1 duty | CCR3 / 100 | live 46 → 46 % |
| generic delay | `fcn.08000d62(n)` → `fcn.080000d8(n×8)` | ≈ n × 8 core iterations |
| boot settle | `fcn.08000d50(1000)` | 1000 × 400 µs = **400 ms** |
| IWDG | PR=3 (/32), RLR=1000, LSI 32.768 kHz | 32768/32 = 1024 Hz → **≈ 977 ms** |
| LPTIM | LSI /128, ARR 0x33=51 | 32768/128 = 256 Hz → **≈ 203 ms** one-shot |
| config-page write threshold | `0xBB8` = 3000 ticks | **1.2 s** of accumulated puff time |
| puff display refresh | `0x1964` = 6500 ticks | **2.6 s** |
| low-battery trip / release | `0xE1<<4` / `0xEB<<4` | **3600 mV** / **3760 mV** |
| idle breathe animation | table `0x08003b74` | 1500 + 1500 ms = **3.0 s** period |

> ⚠ **[LIVE ✘] on the PWM frequency.** The prompt computed 40 Hz from an assumed 9.6 MHz
> SYSCLK. With the decoded 24 MHz the same PSC/ARR give **100 Hz**. The register values agree with
> the live read; only the assumed clock differed. Everything downstream (tick, delays, IWDG) shifts
> by the same 2.5× factor.

### 3.3 Peripheral census — corrected for the inline-GPIO trap

`tools/r2_periph_scan.py` → `tools/periph_census.txt`. The §4 trap is live here: **GPIOA
(`0x50000000`) is built inline** as `movs rX,5; lsls rX,rX,0x1c` at 30 sites and appears only
6 times in the literal pool, so a naive word scan ranks it 8th when it is in fact the
**dominant port**.

| Peripheral | literal | inline | **total** | Verdict |
|---|---:|---:|---:|---|
| **GPIOA** | 6 | **30** | **36** | dominant — LED bit-bang CLK/DIN, coil 2 gate (PA1), coil-sense excitation (PA5) |
| GPIOB | 18 | 0 | 18 | TIM1 CH3 AF pin, buttons, one output |
| EXTI | 14 | 0 | 14 | wake events only |
| RCC | 14 | 0 | 14 | |
| FLASH | 11 | 0 | 11 | config-page self-program |
| TIM1 | 10 | 0 | 10 | the only running timer |
| ADC | 7 | 0 | 7 | |
| TIM14 | 6 | 0 | 6 | **dead** — only the `if (base==TIM1 \|\| base==TIM14)` test in `fcn.08002454` |
| LPTIM | 3 | 0 | 3 | sleep timing |
| GPIOC | 3 | 0 | 3 | PC1 only |
| SCB | 3 | 0 | 3 | VTOR, SCR |
| IWDG | 2 | 0 | 2 | |
| PWR | 1 | 0 | 1 | |
| UID | 1 | 0 | 1 | Vrefint calibration |
| NVIC | 1 | 0 | 1 | SetPriority only |
| **COMP1 / COMP2** | **0** | **0** | **0** | **absent — see §5** |
| SYSCFG, USART1, SPI1, I2C1, CRC, DBGMCU | 0 | 0 | 0 | absent |

### 3.4 GPIO init sites decoded

`MX_GPIO_Init` = `fcn.080031d0`. It enables IOPENR A/B/C, parks a few pins, then walks an
**11-entry × 16-byte table at `0x08003a34`** (`tools/decode_gpio_table.py`), each entry
`{port_base, 1<<pin, MODER value, OSPEEDR value}`, writing `GPIOx->MODER` (+0x00) and
`GPIOx->OSPEEDR` (+0x08). **The 4th field is OSPEEDR, not PUPDR** — the firmware never programs
a pull on any port-A pin, which is why live `GPIOA_PUPDR = 0`.

| Table entry | Pin | MODER | OSPEEDR | Live MODER/OSPEEDR | |
|---|---|---|---|---|---|
| 0 `0x08003a34` | **PB2** | INPUT | low | INPUT / 0 | ✔ |
| 1 `0x08003a44` | **PB0** | OUTPUT | high | OUTPUT / 2 | ✔ |
| 2 `0x08003a54` | **PA1** | OUTPUT | high | OUTPUT / 2 | ✔ |
| 3 `0x08003a64` | **PA4** | ANALOG | high | ANALOG / 2 | ✔ |
| 4 `0x08003a74` | **PA3** | ANALOG | high | ANALOG / 2 | ✔ |
| 5 `0x08003a84` | **PA5** | OUTPUT | high | OUTPUT / 2 | ✔ |
| 6 `0x08003a94` | **PB3** | INPUT | low | INPUT / 0 | ✔ |
| 7 `0x08003aa4` | **PB1** | INPUT | low | INPUT / 0 (PUPDR=1 pull-up) | ✔ mode; pull-up not from this table |
| 8 `0x08003ab4` | **PA6** | OUTPUT | high | OUTPUT / 2 | ✔ |
| 9 `0x08003ac4` | **PA7** | OUTPUT | high | OUTPUT / 2 | ✔ |
| 10 `0x08003ad4` | **PC1** | OUTPUT | very-high | OUTPUT / 3 | ✔ |

Plus, outside the table:

- **PB5 → AF2 = TIM1_CH3** — `fcn.080006b0` calls the full `HAL_GPIO_Init` `fcn.08002270` with
  `{Pin 0x20, Mode 2 (AF_PP), Speed 2, Alternate 2}` on `GPIOB`. Live `PB5 = AF`,
  `GPIOB_AFRL = 0x00200000` → AFR[5] = 2. **[LIVE ✔] — PB5 is TIM1_CH3.**
- `fcn.080031d0` also does `GPIOC->BRR = 2` (PC1 low), BSRR/BRR parking of PA1/PA5/PB0/PA6/PA7,
  and calls `fcn.080008ac` (LED-driver init) mid-init.

**Untouched by firmware** — every remaining live AF/pull is a **reset default**, not a
configuration:

| Pin | Live | Explanation |
|---|---|---|
| **PA2** | AF0, IDR=1 | reset default — on this part PA2 is a **SWD pin** (AF0 = SWJ) |
| **PC0** | AF0, pull-up, IDR=1 | reset default — the other **SWD pin** |
| **PB6** | AF0, speed 3, IDR=0 | never written; reset/boot default |
| **PA0, PB4, PB7** | ANALOG | GPIO reset default (analog) — never configured, almost certainly not bonded or unused |
| **PC2..PC7** | INPUT | reset default — not bonded on this package |

[LIVE ✘] noted in §12: the prompt read PA2/PC0/PB6's AF as firmware configuration; statically
they are never written.

## 4. What the board does — a vape's display / gauge controller

**alpha-LED-M-V0.2 is a vape**, and this 24 KB image is its **UI and battery-management half**.
It owns the 64-channel LED array, the battery gauge, the puff-time accounting, the liquid-remaining
estimate, the button UI, deep sleep, and the **two coil gates** (switched in software, §4.5).
The pin roles below are corrected to the README's bench-tested pin map.

### 4.1 Pin map

| Pin | Direction | Role |
|---|---|---|
| **PA6** | OUT | **LED driver CLK** (bit-bang, §10) |
| **PA7** | OUT | **LED driver DIN** (bit-bang, §10) |
| **PB5** | AF2 | **TIM1_CH3 PWM**, 100 Hz, PWM1 active-high, duty = CCR3/100 — the **LED-array master brightness / dimming** line. §4.2 |
| **PC1** | OUT | listed under `fcn.080008fc` in the census, but the README found no PC1 write in that function's disassembly; function **unknown** (bench: toggling it had no visible effect). Live low. |
| **PA1** | OUT | **coil 2 gate**, active-low P-FET (README bench test); LOW = on. Driven by `fcn.08002ec0` (on while `[0x51] <= [0x53]`). Live high (off). |
| **PB0** | OUT | **coil 1 gate**, active-low P-FET (README bench test); LOW = on. Driven by `fcn.08002ec0` (on while `[0x51] <= [0x52]`). Live high (off). |
| **PA5** | OUT | **coil-sense excitation**: LOW for 20 ms across each ch1/ch2 conversion drives both outputs through a ≈6.8 Ω leg (README bench test), HIGH otherwise (`fcn.08001958`/`fcn.080019d0`). Live high (idle). |
| **PB2** | IN | **open**: polled into flag `0x2000000a` (§4.3), and firing requires it LOW (§4.5). Always read 1. Likely the `det` / `ok` line from the charge board (README). |
| **PB3** | IN | **mic / puff sensor**, idles LOW, asserts HIGH (README bench test). Also blocks sleep. |
| **PB1** | IN, pull-up | **button**, cycles the power level (README bench test). Idle 1 (released). |
| **PA3, PA4** | ANALOG | ADC ch1 / ch2 (order open, §12.7) — the coil-sense inputs read with PA5 excitation |
| PA0, PB4, PB7 | ANALOG | reset default, never configured |
| PA2, PC0 | AF0 | **SWD** pins, reset default |

### 4.2 The TIM1 CH3 PWM is the LED, not a heater — confirmed

The coordinator's measurement settles this, and the static image explains it exactly:

- **The sole writer of `TIM1->CCR3`** in the entire image is `0x08002bd6`
  (`str r0, [r2, 0x3c]`, inside the generic TIM channel-config helper `fcn.08002b40`).
  No timer channel reaches the coil gates; the coils are switched in software (§4.5).
- CCR3 is driven by an **animation engine**, `fcn.080033f0(anim_id)`, reading a
  **12-byte-per-entry table at `0x08003b38`**. Entry layout
  `{u8 n_steps, u16 fade_in, u16 hold, u16 fade_out, u16 gap, u8 repeats}`, all u16 fields
  **scaled ×10** (`muls r1, 0xa` at `0x08003434`/`0x08003460`):

  | id | addr | fade_in | hold | fade_out | gap | repeats | reading |
  |---|---|---|---|---|---|---|---|
  | 0 | `0x08003b38` | — | — | — | — | 6 | (n_steps = 0, inert) |
  | 1 | `0x08003b44` | 0 | 1200 ms | 0 | 0 | 1 | one-shot 1.2 s on |
  | 2 | `0x08003b50` | 0 | 0 | 2000 ms | — | 1 | 2 s fade-out |
  | 3 | `0x08003b5c` | 0 | 500 ms | 15000 ms | 0 | **0xFF** | slow 15 s fade, forever |
  | 4 | `0x08003b68` | 0 | 1500 ms | 1500 ms | 0 | 2 | **breathe ×2** |
  | 5 | `0x08003b74` | 0 | 1500 ms | 1500 ms | 0 | **0xFF** | **breathe forever — 3.0 s period** |
  | 6 | `0x08003b80` | 200 ms | 200 ms | 200 ms | 0 | 3 | fast triple blink |
  | 7 | `0x08003b8c` | 0 | 0 | 30000 ms | — | 1 | 30 s fade |

  **Animation id 5 is 1500 + 1500 = 3000 ms trough-to-trough, repeating forever** — the measured
  **3.07 s breathing ramp** [LIVE ✔]. Live `CCR3 = 46` is a mid-ramp sample of exactly this.
- The coils are not on a timer at all: PA1 / PB0 are GPIO gates switched by a 50-step software
  modulator from SysTick (§4.5).

### 4.3 PB2 polled into flag `0x2000000a` (physical meaning open)

`fcn.080009e0`, called every tick from `fcn.08000b88`:

```
raw = (GPIOB->IDR & 4) ? 1 : 0             // PB2
if (debounce(raw, state @0x20000011))      // fcn.08002cb6, 4-byte {last, timer, reload, stable}
    if (state.stable == 1) {               // PB2 high
        if (0x20000015 == 0) {             // rising edge, once per puff
            0x20000015 = 1
            v = VDD_mV()                   // fcn.08000b60
            0x2000000b = battery_pct(v - 20) + 2   // fcn.08000c24
            fcn.08000c08()                 // recompute liquid counter
        }
        0x2000000a = 1                     // called the "puff flag" below
    } else
        0x2000000a = 0
```

EXTI `IMR = 0` [LIVE ✔], so this is a **polled level read**, exactly as the coordinator expected.
The debounce helper `fcn.08002cb6(value, state4)` is shared with both buttons.

`0x2000000a` (the puff flag) gates two things and **only** two things:
1. the `0x080013e0` arm of the state machine — idle → active mode transition;
2. the `0x080015de` arm — the **puff display/accounting** path (below).

The flag itself never reaches a GPIO write or a timer register. PB2's level does matter to the
coils: firing requires PB2 **LOW** (§4.5), and PB2 has read HIGH in every capture. The mic is
PB3 (README bench test), so PB2 is probably a charge-board status line (`det` / `ok`), not a
draw sensor; that is still open.

### 4.4 Puff accounting, liquid remaining, and the safety thresholds

| Function | Role |
|---|---|
| `fcn.08000b60` | VDD in mV = `Vrefcal × 4095 / raw(ch9)` (§6.3) |
| `fcn.08000ad4` | **10-sample battery average** → `0x20000008` (accumulate 10, `/10`) |
| `fcn.08000c38(tbl, mV)` | 11-entry / 10-segment **linear-interpolating mV → %**, clamped 1..100 |
| `fcn.08000c24` | battery % using table **A** `0x08003a08` |
| `fcn.08000cdc` | battery % using table **B** `0x08003a1e` → `0x2000001e` |
| `fcn.08000c08` | `liquid_counter (0x2000000c) = battery_pct (0x2000000b) × 7300` |
| `fcn.08000ab4` | `liquid_pct = 0x2000000c / 7300`, min 1 |
| `fcn.08000b30(n)` | **consume**: `0x2000000c -= n`; returns 1 when it hits 0 (empty) |
| `fcn.08000a58` | **low-battery lockout** (below) |

**The two battery tables — full contents.** Both are 11 × u16 mV, 10 % per segment:

| | 0 % | 10 | 20 | 30 | 40 | 50 | 60 | 70 | 80 | 90 | **100 %** |
|---|---|---|---|---|---|---|---|---|---|---|---|
| **A** `0x08003a08` | 3620 | 3692 | 3733 | 3752 | 3775 | 3809 | 3854 | 3920 | 3986 | 4050 | **4120** |
| **B** `0x08003a1e` | 3750 | 3859 | 3911 | 3934 | 3966 | 4010 | 4064 | 4112 | 4170 | 4200 | **4220** |

> **Answering the BD0073 question directly: this is a plain 4.2 V Li-ion cell, not a 4.35 V
> high-voltage type.** BD0073's table topped out at **4284 mV**, which is only explicable as a
> 4.35 V cell read at rest. Here the top entries are **4120 mV** (loaded/sagging curve, table A)
> and **4220 mV** (open-circuit curve, table B) — both consistent with a standard 4.2 V cell and
> well below any 4.35 V part's full-charge point. The two tables are the **loaded** and
> **resting** discharge curves: table A is used for the live/under-draw gauge (`fcn.08000ca8`,
> `fcn.08000b88`) and table B for the settled reading taken every 6500 ticks in the puff arm
> (`0x0800169a`).

**Safety thresholds found:**

| Threshold | Where | Value |
|---|---|---|
| **Low-battery lockout** | `fcn.08000a58` | `VDD ≤ 0xE1<<4 = ` **3600 mV** → set bit2 of `0x20000038`; clears at `VDD ≥ 0xEB<<4 = ` **3760 mV** (160 mV hysteresis). While the bit is set, `0x2000000c` and `0x2000000b` are **zeroed** — the gauge reads empty and the UI refuses. |
| **Empty-liquid cutoff** | `fcn.08000b30` | counter hits 0 → returns 1, state machine stops crediting puffs |
| **Puff display window** | `0x080015de` arm | `0x1964 = 6500` ticks = **2.6 s** — the re-measure/refresh interval during a puff |
| **Post-puff hold** | `0x08001626`, `0x080015d0` | `0x96 = 150` ticks = **60 ms**; `0x32 = 50` ticks = **20 ms** |
| **Battery-% rate limit** | `fcn.08000ca8` | the displayed % may only fall, and only if the new value is ≥ 25 below the old (`adds r0, 0x19`) — anti-flicker |

Note what is **absent** versus BD0073: there is **no max-puff timeout** (no 9000 ms constant) and
**no ADC analog-watchdog sag cut-off** (`TR = 0x0fff0000`, `IER = 0`, AWD bits clear — §6.1).
There **is** a coil open / short check: mode 9 flags `R <= 700` and `R >= 3000` (mΩ) before
firing (§4.5).

### 4.5 Coil drive — two gates switched in software, no timer channel

Corrected 2026-12-16. The first pass called this a "no heater drive" image; the bench tests in
the README (PA1 / PB0 are the coil gates, active-low P-FETs) overturned that, and a re-read of
the listing finds the software path that switches them. Every pin write goes through four
2-instruction thunks — `fcn.080023a8`/`fcn.080023ac`/`fcn.080023b0` write **BSRR (+0x18) =
HIGH**, `fcn.080023a0`/`fcn.080023a4` write **BRR (+0x28) = LOW** — and a census of their call
sites (29 sites, 8 calling functions) is complete:

| Caller | Pins | Purpose |
|---|---|---|
| `fcn.080008fc` | PA6, PA7, **PC1** | LED-driver **START** framing |
| `fcn.08000940` | PA6, PA7 | LED-driver **STOP** framing |
| `fcn.08000984` | PA6, PA7 | LED-driver **byte shift-out** |
| `fcn.080008d8` | PA6, PA7, PC1 | pre-sleep park |
| `fcn.08001958` | PB0, PA1, **PA5** | coil-sense read, ADC ch2: both gates HIGH (off), PA5 LOW (excitation on) for 20 ms |
| `fcn.080019d0` | PB0, PA1, **PA5** | coil-sense read, ADC ch1: same |
| `fcn.08002cf8` | PB0, PA1 | **both gates HIGH = both coils off**, and clear the run flag `0x20000050[0]` ([tools/full_disasm.txt:6566](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L6566)) |
| `fcn.08002ec0` | PB0, PA1 | **gate update**: PB0 LOW (coil 1 on) while `[0x51] <= [0x52]`, PA1 LOW (coil 2 on) while `[0x51] <= [0x53]`, else HIGH ([tools/full_disasm.txt:6843](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L6843)) |

The firing chain, from the listing (static, not yet seen on hardware because the coils were
removed):

1. `fcn.08000fec` pops an input event from the queue that the button / mic handler
   `fcn.08001ef0` fills. On an "asserted" event it fires **only if PB2 reads LOW**
   ([tools/full_disasm.txt:2401](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L2401)) and `0x2000003a[0x14] != 0`; then it turns both gates off and sets mode
   **9** ([tools/full_disasm.txt:2422](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L2422)). On the matching release event it calls `fcn.08002cf8` (gates off).
   Which pin's event this is was not mapped; PB3 (the bench-confirmed mic) is the candidate.
2. Mode 9 (`0x08001420`, in `fcn.08001384`) measures both coils (`fcn.08001958` / `fcn.080019d0`,
   §6.4), flags `R <= 700` ([tools/full_disasm.txt:2948](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L2948)) as short (`0x20000038` bit 0) and `R >= 3000` as
   open (bit 3), loads the per-level targets from the table at `0x08003B2C`, sets both on-times
   `0x2000003a[8]` / `[9]` to 100, starts the modulator with `fcn.08002e78` ([tools/full_disasm.txt:3035](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L3035)),
   applies the gates, and moves to mode 10 ([tools/full_disasm.txt:3037](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L3037)).
3. The modulator `fcn.08002e20` ([tools/full_disasm.txt:6735](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L6735)) runs from the **SysTick handler**
   `fcn.08002f28` → `fcn.080030ec` every 400 µs ([tools/full_disasm.txt:7132](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L7132)): while `0x20000050[0]` is set
   it counts `[0x51]` 0..49 (a **50-step, 20 ms frame**, [tools/full_disasm.txt:6751](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L6751)), calls `fcn.08002ec0`
   each step, and at the end of each frame reloads the two on-times as `[0x3a+8] / 2` and
   `[0x3a+9] / 2`.
4. Mode 10 waits in `fcn.08002da8` for both gates to be off between pulses (PB0 and PA1 HIGH,
   `[0x51] >= 3`) before sampling VDD; `fcn.08001284` returning 1 stops the drive (gates off).

So there is no timer PWM on the coils (TIM1 runs only CH3, the LED dimming on PB5; TIM14 is
unclocked), but there is a software on-time modulator with a coil open / short check. What is
**not** in the image: a max-puff timeout constant like BD0073's 9000 ms and an ADC
analog-watchdog sag cut-off (§4.4, §6.1).

**Open:** no firing path was found that is gated on the puff flag `0x2000000a` (§4.3); firing
is gated on an input event plus PB2 LOW. Which event (PB3 mic vs PB1 button) starts it, what
`0x2000003a[0x14]` enables, and how `fcn.08002d50` (`V²/Vref² × 100`, the form of a
constant-RMS duty) feeds `[0x3a+8]` / `[9]` were not traced. A puff with a coil or a
0.8–1.8 Ω dummy load fitted settles all three.

### 4.6 The UI state machine

`fcn.08001384`, once per tick, switches on the mode byte at `0x2000001a` via
`__ARM_common_switch8` (`fcn.08003360`, inline table at `0x080013b6`). Two down-counters run every
tick: `0x2000001c` (−1) and `0x20000020` (−20). Recovered arms:

- **Mode 0/1 — idle → active.** If the puff flag `0x2000000a` is set → mode 1. Else when
  `0x2000001c` expires → `fcn.0800304c` = **sleep** (§9). On wake, loop
  `fcn.08003028` (STOP) / `fcn.08003184` (wake test) until a source qualifies, then
  `fcn.08000ca8` (battery re-read) + `fcn.08000a58` (lockout check) and arm 150 ticks.
- **Mode 2 — post-event display**, entered from `fcn.08002da8` and the puff arm.
- **Mode 4/8 — puff display** (`0x080015de`): if the puff flag is clear, run animation 12 and
  render the battery/liquid screen (`fcn.0800283c`); if set, render the live puff screen
  (`fcn.08002854`), refresh the settled battery % through table B every **6500 ticks (2.6 s)**,
  and debit the liquid counter.
- **Mode 9 — coil check and fire** (`0x08001420`; the first pass called this arm mode 7, but the
  `switch8` table at `0x080013b5` sends index 9 here, and `fcn.08000fec` writes 9 before it,
  [tools/full_disasm.txt:2422](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L2422)): `fcn.08001958` (ch2) and `fcn.080019d0` (ch1) → `0x2000003a+4`/`+6`,
  compared against `0xAF<<2 = 700` and `3000`; then the gate modulator starts and the mode
  becomes 10 (§4.5). The other arm numbers were not re-checked against the table.
- **Mode 10** is the live one [LIVE ✔] (PC anchor `0x08002dac`): `fcn.08002da8` sees `mode == 0xA`,
  requires **PB0 and PA1 both high** (both coil gates off, i.e. between pulses) and
  `0x20000050[1] >= 3`, then snapshots VDD and two percentages and advances to mode 2.
- Animation ids are dispatched with `fcn.080033f0(id)` from 12 sites: id 5 (breathe forever) is
  the idle state, id 12 the puff screen, ids 0–7 per the §4.2 table.

`fcn.08002d50(sel)` is the **level-bar percentage**: `(V_sel² × 100) / V_ref²`, clamped 0..100 —
a power ratio against the measured supply, the form of a constant-RMS duty; how it feeds the
gate on-times `[0x3a+8]` / `[9]` that `fcn.08002ec0` compares against was not traced (§4.5).

### 4.7 The flash-pattern (blink) sequencer

`fcn.080026d0(id)` reads a separate **8-byte-per-entry table at `0x08003af4`** and drives the
**LED-array frame buffer** (not the PWM):

```
+0  u8  flags   bit0 = clear-frame-first, bit1 = mask against the base frame,
                bit2 = zero bytes 2..3, bit3 = zero bytes 4..5, bit4 = mask byte 2 to 7 bits
+2  u16 on_ticks     +4  u16 off_ticks     +6  u8 repeats (0xFF = forever)
```

| id | flags | on | off | repeats | ≈ timing |
|---|---|---|---|---|---|
| 0 | 0x0f | 25 | 25 | 6 | 10 ms / 10 ms × 6 |
| 1 | 0x10 | 25 | 25 | 10 | 10/10 × 10 |
| 2 | 0x10 | 25 | 25 | 6 | 10/10 × 6 |
| 3 | 0x10 | 25 | 25 | 4 | 10/10 × 4 |
| 4 | 0x04 | 25 | 25 | 0xFF | continuous 50 Hz blink |
| 5 | 0x10 | 25 | 25 | 3 | 10/10 × 3 |
| 6 | 0x04 | 25 | 25 | 6 | 10/10 × 6 |

State block at `0x200000a4`: bytes 0..7 = base frame, 8..15 = working frame, `+0x10` u16 tick,
`+0x12`/`+0x14` u16 deadlines, `+0x16` u8 repeats left, `+0x17` u8 phase. Each transition pushes
either the working frame or the base frame via `fcn.0800291c` — LED on / LED off. These are the
**status/error blink codes** (low battery, empty, fault).

## 5. COMP1 — **not used by this firmware**

The prompt flagged `COMP1_CSR = 0x01c00000` as "COMP1 is ACTIVE" and a significant feature. The
static image says the opposite, and so does a second look at the live data:

1. **Zero references.** A full 24 KB scan (`tools/r2_periph_scan.py`, both the word-aligned
   literal pass and the inline `movs/lsls` pass, plus a byte-granular unaligned scan) finds
   **no occurrence of `0x40010200` or `0x40010210`** anywhere in the image.
2. **The clock is off.** COMP1 sits on `RCC_APBENR2` bit 21 (`RCC_APBENR2_COMP1EN`), COMP2 on
   bit 22. Live `APBENR2 = 0x00100800` = bit 20 (ADC) + bit 11 (TIM1) only — **both COMP enable
   bits are clear**, so the block is unclocked. The firmware's only APBENR2 writes are
   `fcn.080020b8(1<<20)` and `fcn.08003978(1<<11)`.
3. **The value decodes as "disabled".** Against `py32f002bx5.h` / `py32f002b_ll_comp.h`:

   | Field | Bits | Value | Meaning |
   |---|---|---|---|
   | `EN` | 0 | **0** | **comparator disabled** |
   | `INNSEL` | 5 | 0 | minus = IO1 (PB0 for COMP1) |
   | `INPSEL` | 9 | 0 | plus = IO1 |
   | `WINMODE` | 11 | 0 | window mode off |
   | `POLARITY` | 15 | 0 | not inverted |
   | `COMP_VCDIV` | 25:22 | **0b0111 = 7** | VREFCMP ÷ 8/16 |
   | `COMP_VCDIV_EN` | 26 | **0** | **divider disabled** |
   | `COMP_VCSEL` | 27 | 0 | reference = VREFBUF |
   | `COMP_OUT` | 30 | 0 | output low |

   `EN = 0` and `VCDIV_EN = 0`: nothing is enabled. The only non-zero field is the VCDIV
   *value*, which is inert while its enable is clear.

**Conclusion: COMP1 is a reset/undriven read, not a firmware feature.** There is no current
sense, zero-cross or over-current detection in this image. The board's only analog sensing is the
ADC (§6). This is the one place where the live read *looked* like a feature and the static image
settles it — noted as a **[LIVE ✘]** in §0 and §12.

## 6. ADC — polled; ch9 is the **battery gauge**, ch1/ch2 are resistive sense

### 6.1 Init

`fcn.080004e4`:
- `fcn.08002094(ADC)` — RCC_APBRSTR2 bit20 pulse (reset the ADC block)
- `fcn.080020b8(1<<20)` — APBENR2 ADCEN
- `fcn.080005d4` — **MX_ADC_Init**: `CFGR1` ← `1<<28` (resolution/align field),
  `SMPR = 7` (longest sample time), `CFGR2` ← `0x10000000` (clock mode),
  `CHSELR = 0` initially, `ADC_CCR (0x40012708)` ← `1<<22` = **VREFEN, no temp sensor**,
  then a `SystemCoreClock/0x30D40 (200000) × 10` calibration-settle spin
- `fcn.08000578` — **ADC calibration**: if `CR.ADEN == 0`, set `CR |= 1<<31` (ADCAL) and poll
  bit31 until clear, with a 1000-iteration timeout

Live `CR=1, CFGR1=0x1000, CFGR2=0x10000000, SMPR=7, CCR=0x00400000, IER=0` [LIVE ✔].
`CCSR = 0x20000000` = `OFFSUC` — offset calibration succeeded, consistent with `fcn.08000578`
having run.

`TR = 0x0fff0000` (HT = 0xFFF, LT = 0) with `IER = 0` and the AWD bits clear: the analog
watchdog is **not used** (unlike the BD0073 sibling, which cuts the heater from an AWD ISR).

### 6.2 The polled read

**`fcn.08000468(mask)`** — this part has **no DMA**, so every conversion is polled:

```
ADC_Disable(fcn.08001ff4)
CHSELR = mask & 0x7FF          (fcn.0800208c)
ADC_Enable(fcn.0800068c)
delay(2)
CR |= 4                        ADSTART
delay(2)
loop up to 1000: poll ISR bit2 (EOC)
CR  = 4                        ADSTP
return DR (offset 0x40) as u16
```

Three call sites, three channels:

| Caller | mask literal | `& 0x7FF` | Channel |
|---|---|---|---|
| `fcn.08000b60` | `0xA4000200` | `0x200` | **9 = VREFINT (internal)** |
| `fcn.08001958` | `0x08000004` | `0x004` | **2** (external) |
| `fcn.080019d0` | `0x04000002` | `0x002` | **1** (external) |

Live `CHSELR = 0x200` — the snapshot caught it parked on the VREFINT read [LIVE ✔], which is
where it spends most of its time because the battery gauge is the most frequent conversion.

**Channel 9 *is* the battery sense** — via the ratiometric trick, not a divider. On PY32F002B
channel 9 is not a pin: it is `ADC_CHANNEL_VREFINT` (`py32f002b_hal_adc.h:560`), the internal
1.2 V reference. Converting a *fixed* reference against VDD as the ADC's full-scale yields VDD
itself, so **there is no battery divider on this board and no battery pin** — VDD *is* the cell,
exactly as on the XF0013MB sibling. §6.3.

### 6.3 The battery calculation — `4914000 / raw` **is** present

`fcn.08000504`, run once at init, reads the **factory Vrefint calibration from the UID block**:

```
b3 = *(u8*)0x1FFF0023 ;  b2 = *(u8*)0x1FFF0022
Vrefcal_mV = bcd(b3) * 100 + bcd(b2)          (fcn.08000cf0 = BCD→binary)
if (Vrefcal_mV > 1250 || Vrefcal_mV < 1150) Vrefcal_mV = 1200
store at 0x20000004
```

`fcn.08000b60` then computes the supply:

```
raw = ADC_read(ch9 = VREFINT)
VDD_mV = (Vrefcal_mV << 12) - Vrefcal_mV   // = Vrefcal_mV * 4095
         / raw
```

With the default calibration 1200 mV this is literally **`4914000 / raw`** — **the same constant
as the BD0073 / XF0013MB siblings** [LIVE ✔ on the formula].

> **On finding "4914000" in the image:** the literal is *not* present and cannot be, because the
> firmware computes it at runtime from the part's own UID calibration. `(1200 << 12) - 1200` is
> built by a shift and a subtract (`lsls r2, r1, 0xc` / `subs r0, r2, r1` at `0x08000b6e`–
> `0x08000b70`) from the u16 at `0x20000004`. The constants that *are* in flash are the
> calibration clamp bounds **`0x4E2 = 1250`** and `1250 − 100 = 1150` at `0x0800054c`, and the
> fallback **`0x4B0 = 1200`** at `0x0800053a`. So the sibling formula is present in a
> *calibrated* form: `Vrefcal × 4095 / raw`, degenerating to exactly `4914000 / raw` on any part
> whose UID calibration is the nominal 1200 mV.

Live readings: `DR = 1299` → **3783 mV**; the coordinator's steady 1274–1281 →
**4914000/1274 = 3857 mV** to **4914000/1281 = 3836 mV**, i.e. **≈3.85 V** — a textbook
mid-charge Li-ion cell, and the two mV→% tables (§4.4) bracket it at roughly 80–90 %.

### 6.4 The two external channels

`fcn.08001958` (ch2) and `fcn.080019d0` (ch1) are byte-identical apart from the channel mask:

```
PB0 = HIGH                       0x08001962  fcn.080023ac (BSRR)   ← coil 1 gate off
PA1 = HIGH                       0x0800196c  fcn.080023ac (BSRR)   ← coil 2 gate off
PA5 = LOW                        0x08001976  fcn.080023a0 (BRR)    ← excitation ON, settle
delay(50) = 20 ms                0x0800197c
raw = ADC_read(ch)               0x08001982  fcn.08000468
PA5 = HIGH                       0x0800198e  fcn.080023ac (BSRR)   ← excitation off
if (raw >= 0xFFE) return 0xFFFF                                    // rail / open circuit
r = raw * 0x1CE8 (7400) / (0xFFF - raw)
return (r >= 0xFFFF) ? 0xFFFF : (u16)r
```

`raw × 7400 / (4095 − raw)` is the classic **resistive-divider inversion**: with a 7400 mΩ
reference leg it returns the *lower* leg's resistance in mΩ. PA5 is driven **low** for the 20 ms
settle and restored high afterwards: LOW switches the excitation on.
The `0xFFE` guard returns a sentinel `0xFFFF` for an open circuit.

This is the **coil-resistance check** (corrected 2026-12-16; the first pass read it as a
resistor-coded pod ID). The README's bench test found that PA5 weakly drives *both* coil
outputs through a **≈6.8 Ω** leg, which matches the 7400 mΩ constant to about 9 %, and both
gates are held off during the read. A 0.8–1.8 Ω coil lands mid-scale. Mode 9 flags
`R <= 700` mΩ as short and `R >= 3000` mΩ as open before firing (§4.5); the results are kept in
`0x2000003a+4`/`+6`. With the coils removed the reads return the open sentinel.

## 7. LPTIM — the sleep alarm, started only inside STOP

Three functions:

- **`fcn.08002584`** (clock): `RCC_CSR |= LSION`, poll `LSIRDY`; `RCC_CCIPR` LPTIM clock select
  ← LSI; `RCC_APBENR1 |= 1<<31` (LPTIMEN). Live `CCIPR = 0x00040000`, `APBENR1` bit31 set ✔.
- **`fcn.08002630`** (`MX_LPTIM_Init`, called from `fcn.08002f78`): clears `EMR` bit29, sets
  `IMR`… then `fcn.08002584`, then `fcn.08002414(LPTIM, {CFGR = 7<<9, 0})` — `7<<9 = 0xE00` is
  `PRESC = 7` → **÷128**. It does **not** set `CR.ENABLE`.
- **`fcn.08002674`** (start, called **only** from `fcn.08003028`, the STOP loop):
  `CFGR |= 2`, `CR |= 1` (ENABLE), `ARR = 0x33` (51), then `CR |= 2` (single-shot start).

So LPTIM is **configured at boot and left stopped** — exactly the live picture
(`CFGR = 1, CR = 0, ARR = 0x33, CNT = 0`, `ISR = 0x12`) [LIVE ✔]. It runs **only while asleep**,
as the periodic wake alarm: LSI 32.768 kHz ÷ 128 = 256 Hz, ARR 51 → **≈ 203 ms** per STOP
interval. Its IRQ17 vector (`fcn.0800257c`) is populated but **never enabled**, so the wake is by
**event**, not interrupt (§9).

## 8. IWDG — start site and both kick sites

**Start** — `fcn.08002fac` (`MX_IWDG_Init`):

```
0x08002fae  RCC_CSR (0x40021060) |= LSION ; poll LSIRDY
0x08002fd4  IWDG_KR  = 0xCCCC        ← START
0x08002fdc  IWDG_KR  = 0x5555        ← unlock
0x08002fe0  IWDG_PR  = 3             ← /32
0x08002fea  IWDG_RLR = 0x3E8 = 1000
0x08002ff0  poll IWDG_SR[1:0] until 0
0x0800300c  IWDG_KR  = 0xAAAA        ← first reload
```

PR = 3, RLR = 1000, LSI 32.768 kHz → 32768/32 = 1024 Hz → **timeout ≈ 977 ms** [LIVE ✔].

**The single call site — the NOP-patch target:**

```
address : 0x08002f98      (inside fcn.08002f78, the peripheral init)
bytes   : 00 f0 08 f8     bl fcn.08002fac
patch   : 00 bf 00 bf     nop ; nop
```

Patching those 4 bytes disarms the watchdog without touching the IWDG driver itself, exactly the
recipe in `RE_METHODOLOGY.md` §2. (Check `FLASH_OPTR.IWDG_SW` first — live `OPTR` reads
`0x00000000`, which is almost certainly the AP failing to read the option bytes on this part
rather than a genuine hardware-IWDG configuration. The fact that the firmware writes
`KR = 0xCCCC` at all is itself evidence of a *software* IWDG; a hardware IWDG would already be
running at reset and the start write would be redundant.)

**Kick sites — exactly two**, both calling `fcn.08003170` (`IWDG_KR = 0xAAAA` at `0x08003176`):

| Call site | Context | Period |
|---|---|---|
| `0x08003926` | `main` loop, inside the `0x2000005d` tick-flag arm | every tick-flag service |
| `0x08003040` | `fcn.08003028`, the STOP loop, right after each WFE wake | every ≈ 203 ms LPTIM interval |

The second one is why the watchdog survives sleep: the LPTIM event wakes the core roughly every
200 ms, well inside the ~977 ms window, and the core kicks and goes straight back to STOP.

## 9. Sleep / low power

**Entry — `fcn.0800304c`:**

1. `fcn.08000dd4` — **persist the cumulative puff-time counter** to the config page (§11)
2. `fcn.0800339a(1)` — critical section
3. `fcn.08002cf8` — PB0 low, PA1 low, clear `0x20000050`
4. `GPIOA->BSRR = 0x20` — **PA5 high**
5. `fcn.080033cc` — blank the display state
6. `fcn.080039a4` — **TIM1 down**: deinit (`fcn.08002454`), clear APBENR2 TIM1EN,
   set **PB5 back to OUTPUT** and drive it high (so the PWM line parks high, not floating)
7. `fcn.08001fd8` — blank the LED frame buffer and push it (all LEDs off)
8. `fcn.080008d8` — **park the bit-bang pins**: PA6 low, PA7 low, **PC1 high**
9. `fcn.08000550` — ADC reset + clock off
10. `SysTick->CSR &= ~2` then `CSR = 0`, `CVR = 0`; zero `0x20000064`
11. `fcn.080018ac` — **arm the EXTI wake events** (below)
12. `fcn.08001ed0`, `fcn.0800339a(0)`

**The STOP loop — `fcn.08003028`,** called from the mode-0 arm of `fcn.08001384`:

```
if (PB3 is asserted) return                 // external hold → stay awake
fcn.08002674   // LPTIM: ENABLE + single-shot, ≈203 ms
fcn.0800075c   // STOP mode
fcn.08003170   // IWDG kick
```

**`fcn.0800075c` — the actual STOP:**

```
RCC_APBENR1 |= 1<<28            PWREN
PWR_CR1 &= ~(3<<14)             LPR = 0  (main regulator, not low-power run)
PWR_CR1 |= 1<<17                SRAM_RETV  (SRAM retention in Stop)
SCB->SCR |= 4                   SLEEPDEEP
sev ; wfe ; wfe                 ← EVENT-based sleep
SCB->SCR &= ~4
```

Live `PWR_CR1 = 0x00060000` = bit17 (**SRAM_RETV**, set here) + bit18 (`SRAM_RETV_DLP`, a reset
default the firmware never writes) [LIVE ✔ on bit17].

The `sev; wfe; wfe` idiom is the standard ARM way to enter an event-sleep with no pending-event
race, and it is **why the whole design has `NVIC_ISER = 0`**: STOP is left by an *event*, so no
interrupt needs to be enabled and no ISR needs to run. This is internally consistent and explains
the otherwise-puzzling "populated vector table, zero enabled interrupts".

**Wake sources — `fcn.080018ac`** (arm) / **`fcn.08001884`** (disarm):

```
fcn.08002244(port=1, 0x31000)   EXTICR line 1 → port B    → PB1
fcn.08002244(port=1, 0x31800)   EXTICR line 2 → port B    → PB2
fcn.08002244(port=1, 0x30800)   EXTICR line 3 → port B    → PB3
line 2 (mask 4): trigger 1 → RTSR |= 4      rising
line 3 (mask 8): trigger 1 → RTSR |= 8      rising
line 1 (mask 2): trigger 2 → FTSR |= 2      falling
then EMR |= 2|4|8               ← EVENT mask, NOT IMR
```

(`fcn.0800214c` = IMR at `0x40021880+0`; `fcn.0800212c`/`fcn.080020ec` = EMR at `0x40021880+4`;
`fcn.0800215c`/`fcn.0800213c` = RTSR/FTSR at `0x40021800+0/+4`.)

Live `EXTICR1 = 0x01010100` → lines 1,2,3 all map to port index 1 = **GPIOB**, line 0 → port A;
`RTSR = 0xC` (lines 2,3 rising), `FTSR = 0x2` (line 1 falling); `IMR = 0` **[LIVE ✔ on all
four]**. So the wake sources are exactly **PB1 falling, PB2 rising, PB3 rising** — the three
input pins, i.e. *the buttons and the external hold line*, plus the LPTIM alarm.

Live `EMR = 0x20000000` is **bit 29 only** — none of lines 1/2/3. That is consistent, not
contradictory: the board was **awake** when snapshotted, and `fcn.08001884` (called from the wake
path `fcn.08003184`) clears IMR and EMR for lines 1,2,3 on wake. **Bit 29 is never written by any
instruction in the image** — it is a reset/undocumented default, not the wake event the prompt
assumed. [LIVE ✘], §12.

**Wake test — `fcn.08003184`:** returns 1 (and does a full re-init: `HAL_InitTick`,
`MX_GPIO_Init`, `MX_ADC_Init`, `MX_TIM1_Init`, EXTI disarm) if **PB3 asserted**, or
**PB2 asserted**, or `fcn.080033a0` (PB1 low, i.e. button pressed through its pull-up). Otherwise
it returns 0 and `fcn.08001384` loops back into `fcn.08003028` for another ≈203 ms STOP.

## 10. The serial output — a bit-banged LED driver on PA6/PA7

With no USART, SPI or I2C clock enabled, the only serial traffic is bit-banged. It is on
**PA6 = CLK** and **PA7 = DIN**, and it is the same family of protocol the BD0073 sibling drives
on PB6/PB7 (there identified as **PLS916H**).

### 10.1 Primitives

**`fcn.08000984(byte)` — shift out 8 bits, MSB first:**

```
for (i = 0; i < 8; i++) {
    PA6 = 0                       (BRR 0x40)     ← clock low
    delay(2)
    PA7 = (byte & 0x80) ? 1 : 0   (BSRR/BRR 0x80) ← data
    delay(2)
    PA6 = 1                       (BSRR 0x40)    ← clock rising edge latches
    byte <<= 1
    delay(2)
}
```

**`fcn.080008fc` — START:** `PA7=1, d, PA6=1, d, PA7=0, d, PA6=0, d`
(data falls while clock is high — an I²C-style START).

**`fcn.08000940` — STOP:** `PA6=0, d, PA7=0, d, PA6=1, d, PA7=1, d`
(data rises while clock is high — an I²C-style STOP).

**`fcn.080039f4(cmd)`** = START + one byte + STOP.

### 10.2 Frames

**`fcn.080032b8(cfg_hi, cfg_lo)` — the 64-bit configuration frame:**

```
fcn.080039f4( (cfg_hi << 3) | 0x40 )    // command byte
START
send 0x20                                // frame marker
for (i = 0; i < 32; i++)  send( (cfg64 >> i) & 1 ? 0xFF : 0x00 )
for (i = 0; i < 16; i++)  send( 0x00 )   // 16 zero separator
for (i = 32; i < 64; i++) send( (cfg64 >> i) & 1 ? 0xFF : 0x00 )
STOP
```

Each *bit* of the payload is sent as a whole **`0xFF` or `0x00` byte** — the classic
one-byte-per-bit encoding these LED drivers use so the receiver can slice on pulse width.

**`fcn.0800291c(frame8)` — the frame push (the display update):**

```
fcn.080039f4(0x78)        // "begin frame" command
START
send 0x20                 // frame marker
for (plane = 0; plane < 8; plane++) {
    if (plane == 4) for (k = 0; k < 16; k++) send(0x00)   // mid-frame separator
    for (byte = 0; byte < 8; byte++)
        send( (frame8[byte] >> plane) & 1 ? 0xFF : 0x00 )
}
STOP
```

This is a **bit-plane transposed push of an 8 × 8 array**: 8 bytes in SRAM, 8 bit-planes out, so
**64 LED channels**, one bit each — consistent with the 64-bit config frame above.

### 10.3 The frame buffer and the init sequence

- **Frame buffer: `0x200000a4`, 8 bytes** (base frame), with a second 8-byte working copy at
  `0x200000ac` and the sequencer state at `0x200000b4..0x200000bb` (§4.7).
- `fcn.08001fd8` = memset the buffer to 0 and push → **all LEDs off**.
- **`fcn.080008ac` — driver init**, called from the middle of `MX_GPIO_Init`:

  ```
  delay(200)                 ≈ 80 ms
  fcn.080039f4(0x1F)         command
  fcn.080039f4(0x78)         command
  fcn.080039f4(0x84)         command
  fcn.080032b8(7, 0)         64-bit config, high word 7 → command byte (7<<3)|0x40 = 0x78
  fcn.080039f4(0x8C)         command
  ```

Compare BD0073 §8 (`fcn.0800639c`/`fcn.080063d8`/`fcn.08006414`/`fcn.0800636c` = byte/command/
frame/init on PB6=CLK, PB7=DIN). Same four-function shape, same one-byte-per-bit encoding, same
`0x78` frame command — **the same LED-array driver family, re-pinned to PA6/PA7 on this board.**

## 11. Strings, tables and flash data

- **No printable strings at all** in the image (`strings -n 4` yields only code fragments).
- **`0x08003a34`, 11 × 16 B** — the `MX_GPIO_Init` pin table (§3.4).
- **`0x08003a08`, 11 × u16** — battery **mV → % table A** (loaded curve), 3620…**4120** mV (§4.4).
- **`0x08003a1e`, 11 × u16** — battery **mV → % table B** (resting curve), 3750…**4220** mV (§4.4).
- **`0x08003af4`, 7 × 8 B** — the blink-code table (§4.7).
- **`0x08003b38`, 8 × 12 B** — the **LED animation table** (§4.2); id 5 is the 3.0 s breathe.
- **`0x08003b2c`** — a u16 table indexed by `0x2000003a[0x11] × 4 + sel × 2`, read by
  `fcn.08002f0c` from four call sites in the mode state machine: per-level threshold presets
  (values `0x0de8` = 3560, `0x0ce4` = 3300, `0x0d48` = 3400). These are the **per-level, per-coil
  target voltages in mV** (level 0 = one coil at 3560, levels 1 / 2 = both coils at 3300 / 3400),
  read in the mode-9 firing arm (§4.5; README "Power levels").
- **`0x08003bd4 .. 0x08003bf0`** — eight pointers to `0x1FFF011C` / `0x1FFF0130` (OTP trim words),
  referenced by the scatter-load table, not by application code.
- **`0x08003bf4 .. 0x08003c14`** — the Keil scatter-load descriptor
  (`RO 0x08003c9c → RW 0x20000088, 0x470 bytes`; `ZI 0x20000000, 0x88 bytes`).
- **`0x08005f80` — the persistent config page**, 16 bytes in the last 4 KB sector:

  | Offset | Field | Live image |
  |---|---|---|
  | `+0x0` | magic | `0xADA65822` |
  | `+0x4` | (unused) | `0x00000000` |
  | `+0x8` | **cumulative puff-time counter** | `0x0031B1F8` = 3,256,312 |
  | `+0xC` | **checksum** = byte-sum of `+0x0..+0xB` | `0x000003A7` = 935 |

  Read by `fcn.08000d70` at boot (`fcn.0800186c` copies 16 bytes out of flash; if the magic or
  the checksum fails, the whole record is zeroed and the counter restarts at 0). Written by
  `fcn.08000dd4` on **every sleep entry**, but only when `stored + 0xBB8 (3000) <= current`, i.e.
  at most once per **1.2 s of accumulated time** — an erase/write-endurance guard identical in
  spirit to BD0073's.

  **This is the direct analogue of BD0073's `0x0800F000` page.** BD0073 framed its record as
  `55AA55AA / cumulative / 12345678` (magic before *and* after the payload); this board uses a
  **single leading magic `0xADA65822` plus a trailing byte-sum checksum** over the first 12 bytes
  (`fcn.08000e9c`) instead of a trailing magic — same job, slightly stronger framing. The counter
  at `0x20000058` is the **cumulative puff/run time**, and at 3,256,312 ticks × 400 µs it
  represents **≈21.7 minutes** of accumulated logged time on this unit.

  The **liquid-remaining** estimate is *not* stored here — it is recomputed at each boot and each
  puff from the battery percentage (`fcn.08000c08`: `liquid = battery_pct × 7300`) and debited by
  `fcn.08000b30` during use (§4.4). So unlike BD0073, this board derives "liquid %" from the
  **battery state**, not from a persisted heating-milliseconds total.
  Flash unlock keys `0x45670123` / `0xCDEF89AB` are at `0x08001eb8`/`0x08001ebc`, so the
  firmware self-programs this one page; nothing else in flash is ever written.
- Everything from `0x08003c80` to `0x08005f7f` and `0x08005f90`… is erased `0xff`.

## 12. Open items and disagreements with the live snapshot

**Resolved by the vape reframe** (these were open in the first pass): the TIM1 CH3 PWM is the
**LED breathing animation**, not heater drive (§4.2, and the 3.07 s measurement matches animation
id 5 exactly); ADC ch9 is the **battery gauge** via the Vrefint-ratiometric trick (§6.3); PB2 is
polled into flag `0x2000000a` and gates firing, physical meaning open (§4.3; the mic is PB3); the `0x08005f80` page is the **cumulative puff-time counter**
(§11); and the two 11-entry tables at `0x08003a08`/`0x08003a1e` are the **battery mV→% curves**,
topping out at 4120/4220 mV → a **4.2 V cell, not a 4.35 V one** (§4.4).

**Where static and live disagree — and who wins:**

1. **COMP1 is *not* active.** [LIVE ✘ → static wins, with live corroboration]. The prompt read
   `C1_CSR = 0x01c00000` as an active comparator. There are **zero** COMP references in the
   image, and live `APBENR2` has **COMP1EN clear**, so the block is unclocked; decoding the CSR
   shows `EN = 0` and `VCDIV_EN = 0`. It is an undriven register read. §5.
2. **SYSCLK is 24 MHz, so the PWM is 100 Hz, not 40 Hz, and the tick is 400 µs, not 1 ms.**
   [static resolves an ambiguity the live read alone could not]. `SystemInit` loads the OTP
   **24 MHz** HSI trim and `HSI_FS = 4` decodes to 24 MHz with `HSIDIV = ÷1`; `HAL_InitTick`
   divides by **2500**, not 1000. The register values themselves all agree with the live read —
   only the assumed clock differed. **Every timing number in the prompt should be multiplied by
   2.5.** §3.1–3.2.
3. **ADC channel 9 is VREFINT, not a pin.** On PY32F002B ch9 = `ADC_CHANNEL_VREFINT` and ch8 =
   the temperature sensor. The question "channel 9 → which pin" has no answer; the conversion is
   the internal reference, which is exactly what the ratiometric supply formula needs. §6.2.
4. **PA2 / PC0 / PB6 are not configured by firmware.** Their live AF/pull values are reset
   defaults. PA2 and PC0 are the **SWD pins** (AF0 = SWJ on this part) — the debugger's own
   presence explains the pull-up on PC0. §3.4.
5. **EXTI `EMR` bit 29 is never written.** No instruction in the image touches it. The firmware's
   wake events are lines 1/2/3 (PB1/PB2/PB3), armed on sleep and cleared on wake — which is why
   a snapshot of the *awake* board shows them clear. §9.
6. **EXTI `IMR = 0` is by design, not an oversight**, and generalises: `NVIC_ISER = 0` because the
   whole firmware is polled and sleeps on `wfe`, not `wfi`. Every populated vector slot is dead
   code. §2.

**Genuinely open:**

7. **Which pin is ADC channel 1 and which is channel 2.** The firmware reads ch1 (`fcn.080019d0`)
   and ch2 (`fcn.08001958`); the ANALOG-mode pins the firmware configures are **PA3 and PA4**
   (PA0/PB4/PB7 are ANALOG only as a reset default). So {ch1, ch2} = {PA3, PA4} in some order, but
   the channel→pin table is package-specific and lives in the datasheet, not in any header in this
   workspace. The one anchor available — the LL example pairing `LL_ADC_CHANNEL_4` with
   `GPIOA PIN_7` — suggests `chN → PA(N+3)`, which would give **ch1 = PA4, ch2 = PA5**; but PA5 is
   a digital output here, so that extrapolation fails. **Resolve by driving PA3 and PA4 to known
   voltages and reading `fcn.08001958`/`fcn.080019d0`'s results out of `0x2000003a+4`/`+6`.**
8. ~~What the `raw × 7400 / (4095 − raw)` sense is physically~~ **Resolved:** the coil-resistance
   check, 7400 mΩ reference (README bench: ≈6.8 Ω leg from PA5 to both outputs), PA5 LOW =
   excitation on (§6.4).
9. **What starts firing.** The coils are on PA1 / PB0 and are switched here (§4.5). Open: no firing
   path gated on the puff flag `0x2000000a` was found; firing starts from an input event in
   `fcn.08000fec` and requires PB2 LOW ([tools/full_disasm.txt:2401](https://github.com/power-collective/BOARD-NOTES/blob/main/alpha-led-m/tools/full_disasm.txt#L2401)). Which event (PB3 mic or PB1 button), and
   what PB2 is (`det` / `ok` from the charge board?), need a puff with a coil or dummy load fitted.
10. **The exact LED-driver part.** The protocol shape (START/STOP framing, one byte per bit, the
   `0x1F/0x78/0x84/0x8C` command set, a 64-bit config frame, an 8 × 8 bit-plane push) matches the
   PLS916H family the sibling boards use, but the command bytes differ from BD0073's. The
   **64 channels** and the **8-byte frame buffer at `0x200000a4`** are solid; the channel→physical
   LED map is not recoverable statically.
11. ~~PA1 / PB0 as indicator LEDs~~ **Resolved (README bench test):** they are the coil gates,
    active-low P-FETs. `fcn.08002ec0`'s comparisons are a 50-step software on-time modulator
    (`[0x51]` counts the step, `[0x52]` / `[0x53]` are the on-times), §4.5.
12. **The mode state machine's full arm set.** `fcn.08001384`'s inline `switch8` table at
    `0x080013b6` confuses radare2's linear sweep (the table bytes disassemble as garbage), so
    arms were recovered by following the reachable branch targets. Decoding the table itself
    (count byte `0x12` at `0x080013b4`, entries from `0x080013b5`, target = `0x080013b5 + 2 × entry`)
    gives index 8 → `0x080013e0`, 9 → `0x08001420` (coil check + fire), 10 → `0x08001510`; the
    first pass's numbering of the other arms (0, 1, 7, 8) was not re-checked against it.
13. **`FLASH_OPTR` reads `0x00000000`.** The static image implies a *software* IWDG (it writes
    `KR = 0xCCCC` to start it, which is meaningless for a hardware IWDG), so `OPTR`'s all-zero
    read is far more likely an AP read failure on this part than a real option-byte value.
    Confirm before relying on the §8 NOP patch.
14. **`fcn.08002da8`'s mode-10 gate is the one live PC anchor** (`0x08002dac`/`0x08002db0`), so
    the board was sitting in mode 10 with the gate failing — either PB0/PA1 not both high or
    `0x20000050[1] < 3`. What puts the board *into* mode 10, and what "3" counts, were not traced.
