# BD0073 (`bd0073.bin`) — static analysis findings

Target: PuyaSemi PY32F030x8 Cortex-M0+ (ARMv6-M, Thumb).
Image: `bd0073.bin`, 64 KB, md5 `0a1077c61acd49af46f559b4d5e203b9`, load `0x08000000`,
**single program** (no bootloader split), last used byte `0x0800f07f`.
Method: `../../RE_METHODOLOGY.md` §4 (static, radare2). Date: 2026-09-17.
Sibling notes: `../xf0013mb/`, `../bd0099/`, `../../firmware-reversing/bd0053/` (BD0053 = same
vendor + same PLS916H LED-array protocol, different code addresses everywhere).

> **Static inference vs live-confirmed.** Everything below is static unless marked **[LIVE ✔]**
> (agrees with the register/SRAM snapshot taken on the running board 2026-09-17:
> `snapshot_live_1.json`, `samples_1.json`, `sram_1.bin`/`sram_2.bin`) or **[LIVE ✘]**
> (disagrees — listed again in §14). Nothing here was re-measured on hardware by this pass.

Reproduce any listing with:

```sh
r2 -q -a arm -b 16 -m 0x08000000 -e asm.cpu=cortex -e scr.color=0 \
   -c 'aaa; pdf @ 0xADDR' bd0073.bin
```

`tools/r2_afl.txt` = full `afl` (211 functions); `tools/r2_fn_summary.txt` = per-function
peripheral-literal + inline-GPIOA + call summary; `tools/r2_periph_scan.py` = census
(with the inline `movs/lsls` fix) → `tools/periph_census.txt`; `tools/r2_show_fn.sh` =
compact per-function listing helper.

---

## 0. Live anchors vs static — agreement table

| Item | Static | Live | |
|---|---|---|---|
| SYSCLK 48 MHz, HSI 24 MHz ×2 PLL, FLASH latency 1 | `fcn.0800732c` (HSI trim `0x1fff0f10`, PLL, SW=2) | 48 MHz, ACR=1 | ✔ |
| SysTick 1 ms → `HAL_IncTick` | `0x080074ba`→`fcn.08004678` (uwTick @`0x20000238`) | RVR 47999 | ✔ |
| VTOR = `0x20000000` (48 vectors copied) | `fcn.080001ec` | VTOR=0x20000000; SRAM table == flash table | ✔ |
| IOPENR A/B/F, AHBENR DMA, APBENR1 TIM3/DBG/PWR/LPTIM, APBENR2 SYSCFG/TIM1/TIM16/ADC | GPIO init, TIM/ADC/LPTIM inits, `fcn.08003194` | 0x23 / 0x301 / 0x98000002 / 0x00120801 | ✔ |
| Vector table (NMI/HF/SVC/PendSV/SysTick/RTC/EXTI×3/DMA1/ADC/LPTIM/TIM16) | §2 | identical | ✔ |
| NVIC ISER = IRQ12,16,17,21 | ADC/TIM3/LPTIM/TIM16 inits | 0x00231000 = IRQ12,**13**,16,17,21 | ✘ IRQ13 (§14) |
| TIM1 PSC 27 ARR 499, CH2 PWM1 active-low CCR=500, CH4 PWM1 CCR=0, MOE | `fcn.08007774` | same | ✔ |
| TIM3 PSC 11 ARR 254 CH1-3 PWM1, animated | `fcn.08007844`, `fcn.08000f20` | same; CCR2:CCR3 = 9:107 ≈ 15:172 (§7) | ✔ |
| TIM16 PSC 47 ARR 1000 UIE | `fcn.080076f8` | same | ✔ |
| ADC CFGR1 DMA-circ/backward/CONT/AWD ch12, TR HT=1755, CHSELR 0x1304, DMA→`0x20000388`×16 | `fcn.08000220`, `fcn.08003110` | same | ✔ |
| Battery = 4914000 / Vref_raw; 8-entry mV ring `0x20000348` | `fcn.08007c64`, `main` | 1210 → 4061 mV; ring 4057..4061 | ✔ |
| Switch on ch2: 364 → position "2" (dual coil) | `fcn.08000b3c` | SRAM `0x200000f6`=2 | ✔ |
| Battery % table → 80 % at 4061 mV | `fcn.080007d8` | SRAM `0x20000120`=0x50 | ✔ |
| IWDG PR=3 RLR=4000, started once, kicked every 20 ms | `fcn.0800591c`, `main` | same | ✔ |
| LPTIM: LSI, PRESC /128, ARR 0x66 single-shot | `fcn.08005958`, `fcn.080074c4` | ARR 0x66, CCIPR LSI; **CFGR reads 1** | ✘ (§14) |
| EXTI IMR lines 0,2,3,5; RTSR 2,3; FTSR 0,2,5 | `fcn.080059b4` (sleep config) | same | ✔ |
| PA0/PA1/PA12/PB2/PB8/PF3 = OUT | only ever configured in pre-sleep park `fcn.080031f8` | OUT | ✔ (implies ≥1 sleep cycle before snapshot) |
| PB4 IN (ODR=1), PF1 IN | `fcn.08000da0` (OUT high) then `fcn.08002a58` (IN) on charger detect | IN, PF0=0/PB5=0 (charger present) | ✔ |
| PF4 IN pull-down | never touched (BOOT0 reset default) | IN PD | ✔ |
| LED array frame buffer animating at idle | `0x20000545[144]`, TX `fcn.08006414` | bytes change between SRAM dumps | ✔ |
| Config page `0x0800f000` = 55AA55AA / cum / 12345678 | `fcn.08006888`/`fcn.08006850` | `0x20000114` = 0x461d68 | ✔ |

---

## 1. Boot chain and function inventory

Reset `0x080000d5` → `SystemInit` `0x080076bd` (RCC_ICSCR ← factory HSI trim `0x1fff0f04`,
VTOR=flash) → `0x080000c1` (SP=`0x20000aa8`) → Keil `__main` `fcn.0800018c` (scatter/decompress
RW+ZI) → `fcn.080001ec` (copies 48 vectors flash→`0x20000000`, `SCB->VTOR=0x20000000`) →
**`main` = `fcn.08007d08`**.

| Address | Role |
|---|---|
| `fcn.08007d08` | `main`: HAL_Init, board init, 200 ms delay, read config page, 10× battery sample, LED-array init, all-off frame, then the dispatch loop `0x08007df4..0x08007ece` (PC seen live) |
| `fcn.08004690` | `HAL_Init` → `fcn.080046ac` `HAL_InitTick` (SysTick 1 kHz, `fcn.080052e8` SysTick_Config) |
| `fcn.08007488` | **board init** (also re-run after every STOP wake): `fcn.08003194` (RCC_CSR reset-flags → `0x20000174`, RMVF) → `fcn.0800732c` SystemClock_Config → `fcn.0800591c` MX_IWDG_Init → `fcn.080065c8` MX_GPIO_Init → 200 ms → `fcn.08007774` MX_TIM1 → `fcn.08007844` MX_TIM3 → `fcn.080076f8` MX_TIM16 → `fcn.08000220` MX_ADC(+DMA start) → `fcn.08005958` MX_LPTIM |
| `fcn.08006c0c` | **mode 0 = idle/armed loop body** (per 1 ms tick) — §5 |
| `fcn.08005bdc` | **mode 1 = puff / heating** — §6 |
| `fcn.08002ae4` | **mode 2 = post-event status display** (3–5 s: errors, over-puff, boot flash) — §5 |
| `fcn.08000808` | charger poll (every 20 ms in mode 0) — §10 |
| `fcn.08000b3c` | 3-way switch decode from ADC ch2 (`fcn.08006a38` = mean of the 4 ch2 slots) — §9 |
| `fcn.08006a5c` | puff-sensor gesture detector (triple-puff) — §5 |
| `fcn.08006990` / `fcn.08000690` | pre-puff battery gate + **coil check pulse** — §6 |
| `fcn.08000a84` | duty-% solver (constant-RMS-voltage) — §6 |
| `fcn.08006b8a` / `fcn.08006ba6` / `fcn.08006830` | TIM1 CCR2 / CCR4 setters (`fcn.080031bc`/`fcn.080031c8`), heater kill |
| `fcn.08006b54/66/78` → `fcn.080031d4/e0/ec` | TIM3 CCR1/2/3 setters (RGB) |
| `fcn.08000f20`, `fcn.080020b0`, `fcn.08002574`, `fcn.08002828`, `fcn.080028d8` | RGB + array fades — §7 |
| `fcn.0800639c` / `fcn.080063d8` / `fcn.08006414` / `fcn.0800636c` | **PLS916H bit-bang** byte / command / frame / init — §8 |
| `fcn.0800167c`, `fcn.08002160`, `fcn.08000e38`, `fcn.08000ebc`, `fcn.0800248c`, `fcn.08002510`, `fcn.08000ac0` | frame-buffer renderers (expander, 7-seg digit, two 2-digit numbers, BCD split) — §8 |
| `fcn.08002940` | display-id (`0x20000162`) → animation dispatcher (`__ARM_common_switch8` `fcn.08007ccc`); animations `fcn.08001220`, `fcn.08001798`, `fcn.08001c24`, `fcn.0800219c`, `fcn.080026d8`, `fcn.08002638` |
| `fcn.08005b10` | draw main screen (battery %, liquid %, switch glyph) or all-off |
| `fcn.08007c64` | battery mV from the 4 Vref slots — §9 |
| `fcn.080007d8` | mV → percent (20-entry table `0x08008408`) |
| `fcn.08006888` / `fcn.08006850` | read / write config page `0x0800f000` (flash unlock `fcn.080043d8`, erase `fcn.08000750`, program `fcn.0800077c`, lock `fcn.080041fc`) — §13 |
| `fcn.080074c4` | **sleep**: deinit, park pins, EXTI/LPTIM wake config, STOP loop, full re-init — §12 |
| `fcn.080031f8` / `fcn.080059b4` / `fcn.08006958` / `fcn.08006908` | park all pins low / wake-source config / SWD→input / SWD restore |
| `fcn.0800740c` | low-clock RCC config used before STOP |
| `fcn.08004430` / `fcn.080045e4` / `fcn.080045f6` | HAL_GPIO_Init / ReadPin / WritePin |
| `fcn.08003110` | ADC: stop DMA, `HAL_ADC_AnalogWDGConfig(ch,HT,LT,IT)` (`fcn.08003370`), DMA reset, restart DMA 16 hw → `0x20000388` |
| `fcn.08004610` / `fcn.08004668` | HAL_IWDG_Init (KR=0xCCCC @`0x0800461c`) / HAL_IWDG_Refresh (KR=0xAAAA) |
| `fcn.080047c4` | HAL_PWR_EnterSTOPMode (PWR_CR1 bit14, SCR SLEEPDEEP, WFI) |
| `fcn.080000f0` / `fcn.0800011c` | uidiv / sidiv (PC seen live at `0x080000fe..0x08000118` = idle loop doing `/`) |
| `fcn.08000728` | Error_Handler (`b .`) |

Unused-but-linked HAL: TIM14/TIM17 literals appear only in `if (base==TIM1||TIM16||TIM17)`
capability tests (`fcn.08007930`, `fcn.0800575c`, `fcn.080057c4`, `fcn.080079e4..0x08007bdc`);
RTC handler `fcn.08005248` is linked but IRQ2 is never enabled.

## 2. Interrupts

| Vector | Handler | Body / role |
|---|---|---|
| NMI `0x08005b61` | `bx lr` @`0x08005b60` | nothing |
| HardFault `0x08005917` | `nop; b .` @`0x08005918` | hang → IWDG reset ≤3.9 s |
| SVC `0x08006a35` / PendSV `0x080065c5` | `bx lr` | unused |
| SysTick `0x080074bb` | → `fcn.08004678` | `uwTick += uwTickFreq` (`0x20000238`, `0x20000240`) — HAL_Delay only |
| IRQ2 RTC `0x080068f9` | → `fcn.08005248` | linked, never enabled |
| IRQ5/6/7 EXTI `0x08002a8d`/`0x08002aa9`/`0x08002ac9` | clear `0x200000e4` bit4 ("keep sleeping"), `HAL_GPIO_EXTI_IRQHandler(1 / 4+8 / 0x20)` → callback `fcn.0800440c` = `bx lr` | **wake only**; enabled only inside `fcn.080074c4` |
| IRQ9 DMA_CH1 `0x08000de9` | → `fcn.08003d80` HAL_DMA_IRQHandler → `fcn.08003f18` → conv-complete cb `fcn.08003688` = `bx lr` | enabled only while heating (`0x08006db4`, `0x08005d4c`), disabled at puff end; effectively a no-op (§14) |
| IRQ12 ADC_COMP `0x08000459` | → `fcn.080037f6` HAL_ADC_IRQHandler(`0x200003d8`) → **AWD callback `fcn.08003aa8`**: `fcn.08006830` (CCR2=500, CCR4=0, CNT=499 → both heaters off *now*) + `0x200000ec |= 1` | low-battery / sag cut-off |
| IRQ17 LPTIM1 `0x08005949` | → `fcn.0800470e` → cb `fcn.0800470c` = `bx lr` | wake only |
| IRQ21 TIM16 `0x080076e9` | → `fcn.080053f0` HAL_TIM_IRQHandler(`0x20000244`) → **PeriodElapsed `fcn.08005864`** | **1 kHz application tick** (§5) |
| default `0x080000e7` | `b .` @`0x080000e6` | |

`fcn.08007844` enables IRQ16 (TIM3, prio 3) with DIER=0; live ISER also has IRQ13 with no
static enable site (§14). Both point at the `b .` default handler.

## 3. Peripheral census (`tools/periph_census.txt`)

Word-aligned literals: RCC 21, TIM1 12, FLASH 12, GPIOB 11, TIM16 8, GPIOF 7, TIM17 7 (dead),
TIM3 5, SCB 4, DMA 4, PWR 4, ADC 3, EXTI 3, NVIC 3, LPTIM 2, SYSCFG 1, IWDG 1, TIM14 1 (dead).
**GPIOA: 0 literals, 54 inline `movs rX,5; lsls rX,rX,0x1c` materialisations** (the §4 trap) —
GPIOA is the dominant port. No USART/SPI/I2C/CRC/COMP literal exists anywhere → no serial link
of any kind. **[LIVE ✔]** (no USART/SPI/I2C clocks enabled).

## 4. Pin map — every `HAL_GPIO_Init` call site (`fcn.08004430`), decoded

Init struct `{Pin, Mode, Pull, Speed, AF}`; Mode 0=IN 1=OUT 2=AF 3=ANALOG, `0x10x10000`=EXTI IT
(bit21 fall, bit20 rise); Pull 1=up 2=down.

**`MX_GPIO_Init` `fcn.080065c8` (boot and after every wake):**

| Site | Pin | Config | Use |
|---|---|---|---|
| `0x0800665a` | PA11 | AF2 → TIM1_CH4 | heater B (§6) |
| `0x0800666a` | PB3 | AF1 → TIM1_CH2 | heater A |
| `0x08006684` | PA2 | OUT, low (`0x08006690`) | transient; overridden at `0x080067f4` → **ANALOG (ADC ch2, 3-way switch)** |
| `0x0800669e`/`0x080066b8` | PA4, PA5 | OUT low | transient |
| `0x080066e2`/`0x08006700`/`0x0800671e` | PA4, PA5, PA6 | AF13, AF13, AF1 → TIM3_CH1/2/3 | RGB LED (§7) |
| `0x08006742`/`0x0800674e` | PB6, PB7 | OUT; both written HIGH (`0x08006758`,`0x08006762`) | **PLS916H CLK / DIN** (§8) |
| `0x0800677a` | PF2 | IN pull-up | never read anywhere (§14) |
| `0x08006792` | PA3 | IN pull-down | **puff sensor** (read at `0x08005864`, `0x08006a5c`, `0x08006c0c`, `0x08005bdc`, `0x08002ae4`, `0x080074c4`) |
| `0x080067aa` | PF0 | IN pull-up | charger detect A (§10) |
| `0x080067b6` | PB5 | IN pull-up | charger detect B |
| `0x080067ca`/`0x080067de` | PB1, PB0 | ANALOG | ADC ch9 / ch8 = heater output monitors |
| `0x0800680e` | PA15 | OUT, **low** (`0x0800681c`) | array enable, active-low (inference: driven HIGH only while in STOP, `0x080059cc`) |

**Other sites:** `fcn.08000da0` PB4+PF1 → OUT **high**; `fcn.08002a58` PB4+PF1 → IN (§10).
`fcn.080031f8` (pre-STOP park): PB8,PB7,PB6,PB4,PB3,PB2, PA15,PA12,PA5,PA4,PA6,PA1,PA0, PF3 →
OUT low — **this is the only place PA0/PA1/PA12/PB2/PB8/PF3 are ever configured**; they are
NC/unused, and the live "OUT" state on them is residue of a previous sleep cycle (re-init
doesn't touch them). `fcn.080059b4` (wake config, §12): PA15 HIGH; PA11/PB3 OUT low; PA4/5/6
OUT low; PB5, PF0 EXTI-falling PU; PA3 EXTI-rising PD; PA2 EXTI-both. `fcn.08006958` PA13/14 →
IN before STOP; `fcn.08006908` PA13/14 → AF0 after wake (SWD drops during STOP). PA7–PA10
and PF4 are never configured (reset analog / BOOT0 pull-down). **[LIVE ✔]** all of the above.

## 5. Architecture: TIM16 1 kHz tick, flag words, 3-mode dispatcher

`fcn.08005864` (TIM16 update, 1 ms): `0x200000cc |= 0x21` (bit0 = tick pending, bit5 =
battery-sample pending); `0x2000014a`++ → every 20: `|= 0x40` (20 ms pending); `0x200000f8`++
(ms since puff release); PA3 low → `0x2000010c=0`, PA3 high → `0x2000010c`++ (puff length,
cap 65000) and `0x200000f8=0`; if `0x200000e8` bit2: `0x20000110`++ (gesture window).

`main` loop `0x08007df4`: `switch(0x200000f4)` 0→`fcn.08006c0c`, 1→`fcn.08005bdc`,
2→`fcn.08002ae4`; then if bit5: read battery (`fcn.08007c64`) into ring `0x20000348[0x20000140]`,
every 8th sample → `0x2000013c` = mean; push one 16-byte LED-array chunk (`fcn.08002a50`); if
bit6 (20 ms): **IWDG refresh** `0x08007eb4`, and if mode 0 and display≠4: charger poll
`fcn.08000808(1)`.

Key SRAM variables (all **[LIVE ✔]** where a value is quoted):

| Addr | Meaning |
|---|---|
| `0x200000cc` | flags: b0 tick, b1 puff lock-out, b2 charging, b4 charger-was-present, b5 sample, b6 20 ms, b7 "puff just ended" |
| `0x200000e8` | b0 woke-from-STOP, b1 puff armed (release ≥20 ms), b2 gesture window open, b6 coil-alternate, b7 boot/switch-change flash |
| `0x200000ec` | per-puff error byte: b0 AWD sag trip, b1 open coil, b2 low battery, b4 pod empty (≤5 %), b5 over-puff |
| `0x200000f0` | b3 PB4/PF1 driven, b5 display timeout |
| `0x200000f4` | mode 0/1/2 (boot starts in 2) |
| `0x200000f5`/`f6` | switch debounce / **switch position** 0=OFF 1=single-coil 2=dual-coil (live 2) |
| `0x200000f8` | ms since PA3 fell (sleep timer) |
| `0x200000fd` | liquid remaining % (live 0) |
| `0x20000108` | ms in current mode (wraps 60000→20000) |
| `0x2000010c` | puff length ms |
| `0x20000110/112/113` | gesture: window ms / puff count / **triple-puff flag** (3 puffs, window 300–1500 ms → `0x20000113=1`, consumed by the idle loop as "switch display mode", auto-clears after 3 s) |
| `0x20000114` | **cumulative puff-ms**, flash-backed (live 4 595 048) |
| `0x20000118/11a` | puffs on coil A / B (used to alternate) |
| `0x2000011e`/`0x20000120` | displayed % (slews) / measured % (live 96 / 80) |
| `0x20000124/128`, `0x2000012c/130` | gauge slew accumulators + rates (rates picked at `0x08007146..0x080071ea` from the displayed-vs-measured gap: 1300/1900/2500/3800/5400/6300/9500 ms) |
| `0x20000138` / `0x2000013c` | mV at puff start / **battery mV** (live 4059) |
| `0x20000148` | heater duty % |
| `0x20000162` | display id (live 9 = charging) |
| `0x2000020e/20f`, `0x2000021c[4]` | PLS916H TX index / checksum / 4 config bytes `24 21 3D 01` |
| `0x20000348[8]` | mV ring; `0x20000388[16]` ADC DMA; `0x20000545[144]` frame |
| `0x2000037c`, `0x200003d8`, `0x200005d8`, `0x2000066c`, `0x20000244`, `0x20000284`, `0x200002c4` | IWDG, ADC, DMA, LPTIM, TIM16, TIM1, TIM3 handles |

Mode 0 (`fcn.08006c0c`) sequence per tick: switch decode `fcn.08000b3c`; gesture `fcn.08006a5c`;
**puff start** = PA3 high ∧ switch≠OFF ∧ `0x200000cc` b2 clear (not charging) ∧ b1 clear ∧
`0x2000010c` > 25 ms → arm AWD at (Vstart−1100 mV) (`0x08006d7a`), `fcn.08006990` gate+coil
check → OK: enable IRQ9, mode=1; fail: AWD back to 1755/2.80 V, mode=2 (error display).
Display timeouts 3 s/4 s/5 s/6 s/7 s/8 s/9 s/10 s/15 s select display ids 7/8/0xc/0xd/0xf and
fade-outs. Sleep: `0x200000f8` > 20000 ms, or switch OFF ∧ > 3000 ms → `fcn.080074c4`.

Mode 2 (`fcn.08002ae4`): id 0xa "status" screen; b5 over-puff → blink 0xa/0xb 1 Hz for 3 s;
b1 open-coil / b0 short → blink battery digits 1 Hz for 3 s; b2 low-battery → 5 s;
`0x200000e8` b7 → all-white RGB + full glyphs 5 s (boot / switch change); b4 empty → 5 s;
otherwise straight back to mode 0.

## 6. Heater control (TIM1 CH2 = PB3 coil A, CH4 = PA11 coil B)

- PSC/ARR written by `TIM_Base_SetConfig` `fcn.08007930` (`0x0800798c` ARR, `0x08007988` PSC) from
  the handle filled at `0x0800779c` (ARR 499) / `0x080077a2` (PSC 27) → 48 MHz/28/500 = 3.43 kHz.
  **[LIVE ✔]**
- CH2: PWM1, `OCPolarity=2` (active-low) + NPolarity, pulse 500 → pin LOW = off; CH4: PWM1
  active-high, pulse 0 → LOW = off. **[LIVE ✔]** Both pins HIGH = coil on.
- Setters: `fcn.08006b8a(pct)` → `CCR2 = 500 − 5·pct` (`0x080031be`); `fcn.08006ba6(pct)` →
  `CCR4 = 5·pct` (`0x080031c8`). `pct` ∈ 0..100 → duty 0..100 % of the 500-count period.
  `fcn.08006830` = emergency off (also writes CNT=499 to force the update).
- **Duty formula** `fcn.08000a84(Vtarget_mV, Vbat_mV)`: if Vbat ≤ Vtarget → 100 %; else
  x = Vtarget·1000/Vbat and pct = largest k with `tbl[100−k] ≤ x`, where
  `tbl[i] @0x08007fb0 = 1000·√((100−i)/100)` (101 halfwords 1000…100). I.e. **pct = (Vtarget/Vbat)²
  → constant RMS voltage on the coil = constant power**. Targets (mV) chosen per 5 ms in
  `fcn.08005bdc` from Vbat and sag (Vstart−Vnow), `0x08005d98..0x08005f48`:

| Switch pos | Vbat | sag ≤ thr | sag > thr | thr |
|---|---|---|---|---|
| 2 (dual) | < 3100 | both coils @ 2650 | one coil @ 2900 | 700 |
| 2 | < 3300 | both @ 2750 | one @ 3100 | 800 |
| 2 | < 3650 | both @ 2950 | one @ 3200 | 800 |
| 2 | ≥ 3650 | CH4 @ 3050 (2950 once cum ≥ 2 000 000 ms), CH2 @ 2750 | — | |
| 1 (single) | any | one coil @ 3200 (3050 once cum ≥ 2 000 000) | | |
| after AWD trip (pos 2 only, `0x20000215`) | | one coil @ 3050, cap 84 % (`0x08005d64`) | | |

"One coil" alternates A/B per puff via `0x200000e8` b6 (balanced by `0x20000118/11a`).
- **Coil check** `fcn.08000690` (before every puff): both channels **100 %** for 50 ms, read ch9/ch8
  (mean-of-middle-two of 4 rounds, `fcn.0800040c`), then off. Both readings in [3700, 4085]
  raw → 800 (OK); any < 3700 → 0 → `0x200000ec` b0; any > 4085 → 9999 → b1 (open coil).
  ⚠ **No GPIO write anywhere in this function** — it only calls the two duty setters, writes
  TIM1 CNT, delays 50 ms, and reads the ADC. So the sense path on PB0/PB1 is passive: no
  firmware-switched measurement load exists on either output (see README, output transistors).
- **Gates** `fcn.08006990`: Vbat < 3350 mV (3450 if displayed % = 0) → b2 low-battery, no puff.
- **Cut-offs** in `fcn.08005bdc`: AWD sag > 1100 mV below Vstart (ADC IRQ, `fcn.08003aa8`;
  pos 2 gets one re-arm at reduced duty, pos 1 ends the puff); **max puff 9000 ms**
  (`0x08006112`, sets b5); Vbat < 2950 mV for 20 consecutive ms (`fcn.08006bc0`); PA3 release.
  On every end: heaters off, AWD → HT 1755 (2.80 V) no-IT, IRQ9 off, `0x20000114 += puff_ms`
  (×0.64 for pos 2, `0x080060ae`), and on a normal release the value is **written to flash**
  (`fcn.08006850`, `0x08006234`).
- "Wattage" is not a variable: power is fixed by the (switch position, Vbat) → Vtarget table above.

## 7. RGB status LED (TIM3 CH1=PA4, CH2=PA5, CH3=PA6, active-high, ARR 254)

CCR values come from the 101-entry gamma table `0x08008114` (0…255, index 0–100). Colour
triples are (CCR1, CCR2, CCR3):

| Event | Site | Colour |
|---|---|---|
| Idle breathing (period 4 s, index = t/20 up then down) | `fcn.08000f20` | pos 2: (0, g·15/255, g·172/255); pos 1: (0, g·78/255, 0) |
| Puff / steady | `fcn.080020b0(pos, bright)` | pos 2: (0, 21, 255); pos 1: (0, 153, 0) |
| Charging fade (index `0x20000166` 80→0, 10 ms steps) | `fcn.08002574` | pos 2: (0, 0, g); pos 1: (0, g, 0) |
| Boot / switch-change flash, empty-pod | `0x08002e7e`, `0x08002f68` | (255, 255, 255) |
| Off (timeouts, sleep, low battery) | `0x08006f76`, `0x080070b6`, `0x08000f80` | (0, 0, 0) |

**[LIVE ✔]** the sampled fade CCR2:CCR3 = 9:107 ≈ 15:172 is the pos-2 breathing ramp. Which
channel is R/G/B is not knowable statically; pos 2 = "CH3 + a little CH2", pos 1 = "CH2 only".
Low-battery has no dedicated colour: the LED is off and the array shows the error screen.

## 8. LED array — PLS916H, bit-banged on **PB6 = CLK, PB7 = DIN**, PA15 = enable

Same driver family as BD0053 (which used PA9/PA10); here PA9/PA10 are unconfigured.

- `fcn.0800639c(byte)`: 8× { `BRR=0x40` (PB6 low); `BSRR/BRR=0x80` ← bit7 (PB7); `BSRR=0x40` (PB6
  high); `<<1` }; CLK left low. MSB first, data latched on the rising edge. Direct GPIOB
  BSRR/BRR writes, ~1 µs/bit.
- `fcn.080063d8(cmd)`: `5A FF (cfg[0]<<4|cmd) sum` → `5A FF 01 5A`, `5A FF 02 5B`, `5A FF 04 5D`.
- `fcn.080064b4`: 4 config bytes `0x2000021c` = `24 21 3D 01` + checksum `83` (built by
  `fcn.08006548/08006598/0800655c/080064fc` from the struct at `0x20000530`, initialised by
  `fcn.080062d8`: 0,1,8,1,0,0,3,1,1,1,0,0,0x24,0…,1) — **byte-identical to BD0053's header**.
- `fcn.08006414(buf)`: streams the frame **16 bytes per call** (index `0x2000020e`, running sum
  `0x2000020f`); first call sends cmd1 + config + cmd2; after (cfg[2]+1)·16 = **144 bytes** sends
  sum + cmd4 and a PB6 low-high-low latch pulse (`fcn.08000a2c`) with a 4-loop delay. Called once
  per 1 ms tick from `main` (`fcn.08002a50` → `fcn.0800635c`) → a full frame every ~9 ms.
- `fcn.0800636c` (init, at boot and after wake): PB7=1, PB6=1, struct + config bytes.
  `fcn.08006320(v)`: fill all 144 with v and send (used for "all off").
- **Frame buffer `0x20000545[144]`** (config struct `0x20000530[0x15]` precedes it) **[LIVE ✔]**.
- Renderers: `fcn.0800167c(bright, list, n)` = BD0053's expander; `fcn.08002160(base, digit,
  bright)` = 7-seg (table `0x080083fd`: 3F 06 5B 4F 66 6D 7D 07 7F 6F, base+0..6 = A..G, base<137);
  `fcn.08000ac0` splits a number into BCD (`0x20000217..0x2000021b`); `fcn.08000e38/08000ebc(val,
  bright)` = **display 1** (tens ch 0–6, ones ch 8–14, ch 7 = "≥100", ch 32 = 100-marker) = battery %;
  `fcn.0800248c/08002510` = **display 2** (ch 16–22 / 24–30, ch 23, ch 43) = liquid %.
  `fcn.08002458(cum)`: `% = 100 − (cum−80000)/27000` (clamped) → pod capacity ≈ 2 780 000 puff-ms.
- ROM channel lists `0x080081de..0x080083fc`, `0x90`-separated (decoded in the analysis log):
  e.g. `0x080081de` (53 ch: both number displays + extras) used by "all digits" fills,
  `0x08008251` (9 ch: 15,31,47,…,143 = the 8 per-digit "dots" + …) = breathing bar,
  `0x080083b7` (6 ch 33–38) / `0x080083bd` (4 ch 39–42) = switch-position glyphs,
  `0x0800825a` (23 ch) = charging/large graphic, `0x08008214..0x0800824d` = 5-ch column groups
  (animation sweeps in `fcn.08001220`). Gamma tables: `0x08008114` (0→255) and `0x08008179`
  (8→255), both 101 entries. No `5A FF` literal in ROM (bytes are built in code, as on BD0053).

## 9. ADC

`fcn.08000220`: ADC clock, calibration `fcn.08003444`, Init (backward scan, CONT, DMA circular,
SMPR=7, software trigger), ranks ch8, ch9, ch2, ch12, NVIC IRQ12 prio 0, then
`fcn.08003110(12, 1755, 0, 0)` = AWD single-channel on ch12 (Vrefint), HT=1755, and
`HAL_ADC_Start_DMA(0x20000388, 16)`. **[LIVE ✔]** CFGR1/TR/CHSELR/DMA all match.

DMA layout (backward scan): per round `[ch12 Vref, ch9 PB1, ch8 PB0, ch2 PA2]` ×4 rounds.
Slot readers: `fcn.0800040c(n)` (n=1 ch9, n=2 ch8: sum of 4 − max − min, /2), `fcn.08006a38`
(mean of the 4 ch2 slots), `fcn.08007c64` (mean of the 4 Vref slots; `mV = 4914000/raw`,
raw>4095 → keep last). **[LIVE ✔]** 1210 → 4061 mV, ring 4057…4061.

- **Switch on ch2** (`fcn.08000b3c`, 50-iteration debounce, hysteresis): raw < 300 → OFF;
  from OFF: 300–599 → pos 2, ≥600 → pos 1; pos 1 → pos 2 when < 1000 (→ OFF when < 300);
  pos 2 → pos 1 when > 1000. Live 364 → pos 2 **[LIVE ✔]**.
- **ch8/ch9** (heater output monitors) gate only the coil check (§6): 3700..4085 raw window.
- **Battery %**: `fcn.080007d8` counts table `0x08008408` entries (3703…4284 mV, 20) below
  mV+60, ×5. **Thresholds**: 3350/3450 refuse, 2950 mid-puff, AWD 2800 idle (HT 1755) /
  Vstart−1100 during a puff; charging "top-up" hints 4200 mV → displayed ≥90 (`0x0800089a`),
  3900 mV (`0x08002fb8`).
- **AWD path**: IRQ12 → `fcn.080037f6` → `fcn.08003aa8` → heaters off + `0x200000ec` b0 →
  handled in `fcn.08005bdc` (§6). `fcn.08003110` is also what re-arms it; `HAL_ADC_AnalogWDGConfig`
  `fcn.08003370` sets/clears IER.AWDIE from the IT flag (`0x080033fe..0x08003436`).

## 10. Charger inputs and PB4/PF1

`fcn.08000808` (mode 0, every 20 ms): **charger present = PF0 low OR PB5 low** (both pull-up,
both falling-edge EXTI wake lines). On first detection: clear `0x200000f0` b3, 10×20 ms battery
sample, if > 4200 mV bump displayed % to ≥90, **PB4+PF1 → inputs** (`fcn.08002a58`), display id 9
(switch on) or 0, `0x200000cc |= 0x14` (charging + present), `0x2000012c += 10` (gauge climbs).
On removal: **PB4+PF1 → outputs HIGH** (`fcn.08000da0`), redraw, clear b2/b4. So PB4/PF1 are a
pair driven high on battery and tri-stated while charging — most likely a charger-IC
control/ISET pair (or a boost/array supply enable); not resolvable statically. During STOP they
are inputs (`fcn.080059b4`). Live: PF0=0, PB5=0, PB4/PF1 IN, id 9 → **the board was on a charger
at snapshot time** **[LIVE ✔]**. PF2 (IN PU) is never read; PF4 = BOOT0 untouched.
Charging never blocks the display, but blocks puffs (`0x200000cc` b2 test at `0x08006d50`).

## 11. IWDG

- Started in `fcn.0800591c` (handle `0x2000037c`, PR=3 (/32), RLR=4000 → ~3.9 s at 32.768 kHz
  LSI) via `fcn.08004610` (KR=0xCCCC @`0x0800461c`, 0x5555, PR, RLR, wait SR, 0xAAAA).
- **Single call chain**: `fcn.08004610` ← only `0x08005930` (`bl fcn.08004610`, bytes `fe f7 6e fe`);
  `fcn.0800591c` ← only **`0x08007492`** in board init (`bl fcn.0800591c`, bytes `fe f7 43 fa`).
  Board init also runs after every wake, so NOP-ing `0x08007492` (→ `00 bf 00 bf`) disarms it
  for both cold boot and post-STOP; FLASH_OPTR IWDG_SW=1 (software) **[LIVE ✔]** so no hardware
  auto-start.
- Kicked: `main` every 20 ms (`0x08007eb4`) and once per STOP-loop iteration (`0x0800761c`).
  Note `HAL_IWDG_Refresh` returns non-zero → `Error_Handler` at `0x08007624` (never, it always
  returns 0).

## 12. Sleep / wake (`fcn.080074c4`, called from `0x08007284`)

Entry: DMA abort + AHB DMA clock off + DMA reset; `HAL_ADC_DeInit`, ADC clock off; IRQ21 off,
TIM16 stop, clock off; TIM3 ch3/ch4 stop + TIM1 deinit, TIM1 clock off (`APBENR2 &= ~bit11`);
`fcn.0800740c` (HSI to low speed, SYSCLK = HSI, no PLL); `fcn.080031f8` park pins;
`fcn.080059b4`: PB4/PF1 IN, **PA15 HIGH**, PA11/PB3 OUT low, PA4-6 OUT low, EXTI PR clear,
**wake lines: PB5↓, PF0↓ (charger), PA3↑ (puff), PA2↕ (switch)**, NVIC IRQ5/6/7 prio 1;
`0x200000e4 |= 0x10`; SWD pins → inputs.
Loop (`0x08007572`) while `0x200000e4` b4: SysTick off; PWR clock on; `PWR_CR1 |= 0x800`;
LPTIM CR restart, **single-shot, ARR=0x66 (102 ticks of LSI/128 ≈ 0.4 s)**, ARRM IRQ; if PA3 low ∧
PB5 high ∧ PF0 high → `HAL_PWR_EnterSTOPMode(LPR, WFI)`; else clear b4. After wake: SysTick on,
**IWDG refresh**. Any EXTI ISR clears b4 → exit; LPTIM wake just kicks the watchdog and re-enters.
Exit: `PWR_CR1 &= ~bit9`, IRQ5/6/7 off, **full `fcn.08007488` board init**, SWD restored
(`fcn.08006908`), PB4/PF1 re-driven if b3. `main` then re-inits the array and blanks it
(`0x0800729c`). **[LIVE ✔]** EXTI IMR/RTSR/FTSR residue matches exactly.

## 13. Config page `0x0800f000`

`{0x55AA55AA, cumulative_puff_ms, 0x12345678}` (+ an older copy at `+0x10` = 2705). Written by
`fcn.08006850` after every normal puff release (page erase + 3-word program); read at boot by
`fcn.08006888` → `0x20000114`, but **only accepted if > 100000**, else 0 (looks like an inverted
sanity check — a fresh pod's counter is discarded until it exceeds 100 s; §14). Live 4 595 048 ms
> 2 780 000 → liquid display 0 %, `0x200000ec` b4 set after each puff (empty screen).

## 14. Open items

> **2026-11-26 update** — items 1, 2 and 9 are resolved statically, see `STATIC_DEEP_DIVE_20261126.md` §7:
> (1) `0x00231000` is bits 12/16/17/21 — there never was an IRQ13; (2) the LPTIM "CFGR" value was CR
> read through a wrong offset in `tools/snapshot_bmp.py` (now fixed); (9) the pre-STOP bit is
> PWR_CR1.VOS (bit 9), LPR is bit 14, and `fcn.0800740c` selects 24 MHz HSI with PLL off. The same
> document maps the full ROM data region, decodes the RW init image, and corrects §8's "0x90
> separator" (it is a null-channel sink at `0x200005d5`).

1. **IRQ13 (TIM1_BRK_UP_TRG_COM) is set in the live NVIC ISER** but no static `HAL_NVIC_EnableIRQ(13)`
   site exists (only IRQ 5,6,7,9,12,16,17,21 are enabled by code); its vector is the `b .`
   default handler. Harmless while TIM1 DIER=0, but its origin (HAL quirk? debugger residue?)
   is unexplained. Same `b .` risk for IRQ16 (TIM3), which *is* enabled by `fcn.08007844`.
2. **LPTIM CFGR reads 1 live** while `fcn.0800473c` writes PRESC=7<<9 (0xE00). Either the
   snapshot's LPTIM offsets are off by one register or CFGR is re-written elsewhere; not found.
3. IRQ9 (DMA) is enabled during a puff but its callback chain ends in `bx lr` — vestigial.
4. PB4/PF1 function (driven high on battery, hi-Z when charging) — needs a meter on the
   charger IC. PA15 = array enable is an inference from "low awake / high in STOP".
5. PF2 (input pull-up) is configured but never read. PA0/PA1/PA12/PB2/PB8/PF3 are NC.
6. `fcn.08006888` discards a stored counter ≤ 100 000 ms — probable bug; and the second copy at
   `0x0800f010` is not referenced by code.
7. RGB channel→colour mapping and the physical PLS916H channel→pixel map need the per-channel
   toggle test (`firmware-reversing/bd0053/gen_test_frames.py` style); the ROM lists give the
   groups but not the geometry.
8. `0x200000e8` b3/b4 and `0x200000f0` b1 semantics not fully traced (display-only).
9. The exact PWR_CR1 bit set before STOP (`0x40021000 >> 19` = 0x800) and `fcn.0800740c`'s
   HSI setting were not decoded against the SVD.
