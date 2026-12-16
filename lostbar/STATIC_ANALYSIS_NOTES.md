# LOST BAR (`lostbar.bin`) — static analysis findings

Target: **Cmsemicon (中微半导体) CMS32L032**, Cortex-M0+ (ARMv6-M, Thumb) — confirmed by the package
marking `CMS32L032` / `234702J` (board photos, 2026-10-07) and by the vendor CMSIS pack's register
map (README, "The CMSIS pack settles the register map"). **Not** a PuyaSemi PY32, not an STM32,
not a Nations N32G. Register names in this file (SAU, `A/DIR`, "CLR" groups) predate the pack;
the README's map is authoritative.
Image: `lostbar.bin`, 32 KB, md5 `237c9db58782f490d4802f5637f58453`,
**load address `0x00000000`** (this part maps code flash at zero; `0x08000000` reads as zeros
on the live part). Single program, no bootloader split. Last used byte `0x00007827`;
`0x00007828`–`0x00007fff` is erased `0xFF`.
Method: `../../RE_METHODOLOGY.md` §4 (static, radare2). Date: 2026-10-06.
Sibling notes: `../bd0073/`, `../xf0013mb/`, `../bd0099/`, `../bd0053/`
— **none of them are the same silicon and none share the display driver**; see §6.

> **Static inference vs live-confirmed.** Everything below is static unless marked **[LIVE ✔]**
> (agrees with the register/SRAM anchors supplied for the running board, 2026-10-06) or
> **[LIVE ✘]** (disagrees — listed again in §13). Nothing here was re-measured on hardware by
> this pass; no hardware, serial port or debug probe was touched.

Reproduce any listing with:

```sh
r2 -q -a arm -b 16 -m 0x00000000 -e asm.cpu=cortex -e scr.color=0 \
   -c 'aaa; pdf @ 0xADDR' lostbar.bin
```

For raw linear listings (r2's `aaa` leaves much of this image unfunctioned):

```sh
tools/show.sh 0x5ab0 30        # <addr> [n instructions]
```

`tools/r2_afl.txt` = full `afl` (149 functions); `tools/periph_scan.py` → `tools/periph_census.txt`
= MMIO census via real `ldr rX,[pc]` literal resolution **plus** the ARMv6-M inline
`movs/lsls` construction; `tools/offsets.py` → `tools/periph_offsets.txt` = per-base register
offset map; `tools/pin_map.py` → `tools/pin_map.txt` = GPIO pin map; `tools/gpio_sites.py`
= `GPIO_SetMode` call sites; `tools/irq_map.py` → `tools/irq_map.txt` = interrupt-flag block;
`tools/lcd_init.py` = decoded LCD init sequence; `tools/decompress_rw.py` → `tools/rw_init.bin`
= the decompressed initialised-RW image (this is where the font lives — §6).

---

## 0. Live anchors vs static — agreement table

| Item | Static | Live | |
|---|---|---|---|
| Load address `0x00000000` | whole image self-consistent at base 0 | code at 0, `0x08000000` reads 0 | ✔ |
| Vector `[0]` SP = `0x20000DC8` | `0x000000d8` literal, loaded into SP by `__main` `0x000000c4` | `0x20000DC8` | ✔ |
| Vector `[1]` reset = `0x00005AB1` | reset body at `0x00005ab0` | `0x00005AB1` | ✔ |
| Vector `[2]` NMI `0x5AB9`, `[3]` HardFault `0x5ABB` | `b .` stubs at `0x5ab8`/`0x5aba` | same | ✔ |
| Vector `[7]` = `0x00000000` | slots 4–10, 12, 13 are literal zero in the image | `0x00000000` | ✔ |
| 4 KB SRAM | scatter-load ZI ends `0x20000DC7`; SP `0x20000DC8` | `0x20000000`–`0x20000FFF` writable | ✔ |
| PC cycling `0x2A0/2A4/2B0/2B4/2C8/2CC` | **this is the `main` dispatch loop** `0x000002a0..0x000002d4` (§2) | same | ✔ |
| PC seen at `0x00005AB0` after reset | reset handler | — | ✔ |
| PC seen at `0x0000398C` | inside the 1 ms task (`0x3980` = delay helper) | — | ✔ |
| `SYST_RVR = 0x31FF` (12799) | `SysTick_Config` `0x5706`: `RVR = SystemCoreClock/5000 − 1` | 12799 ⇒ **SysTick = 5 kHz = 200 µs**, SYSCLK = **64 MHz** | ✔ |
| SYSCLK 64 MHz | clock decoder `0x599c`, index 8 of the frequency table (§3) | implied by RVR | ✔ |
| `NVIC_ISER` = `0xFFFFFFFF` | `SystemInit` `0x5a2a` writes `~0` to `0xE000E100` **and** `0xE000E280` | `0xFFFFFFFF` | ✔ **explained** |
| SRAM `0x20000000`–`0xBF` = 8-px-wide glyph bitmaps | **initialised RW data**: decompressed from flash `0x7728` by the scatter-load (§6). Digits 0–9, 16 B/glyph, 10 rows used | same bytes | ✔ |
| SRAM `0x200000E0`–`0x2000012F` non-zero | tail of the same RW region (counters/colour state) | non-zero | ✔ |
| SRAM `0x20000130`+ non-zero in patches | ZI region; live values are runtime state, §5 | non-zero | ✔ |
| SRAM `0x20000D00`–`0x20000FFF` | stack (SP `0x20000DC8`) **and** the retained-state block at `0x20000FC0` (§11) | non-zero | ✔ |
| Live peripherals respond only at `0x40006000`/`0x40018xxx`/`0x4001B000`/`0x40021400`/`0x40021C00`/`0x40022000` | census finds `0x40006xxx`, `0x4001B000`, `0x40021000`, `0x40021C20`, `0x40020xxx`, `0x40028000`, `0x40040000`–`0x40045Bxx` | code also drives `0x40040xxx`/`0x40041xxx`/`0x40045xxx`, which the live scan reported as reading zero | ✘ §13.1 |
| `0x00100000` reads `0x00005ABB` repeatedly | **no code anywhere references `0x00100000`** (the one apparent hit, `0x5ccc`, is a 64-bit divide constant, not an address) | responds | ✘ §13.2 |

---

## 1. Vendor / part identification

### 1.1 Method

`tools/periph_scan.py` resolves every `ldr rX,[pc,#imm]` to the literal it actually loads
(a blind word scan over a 32 KB Thumb image is ~95 % false positives — code bytes alias MMIO
constants), **and** decodes the ARMv6-M inline base construction `movs rX,#N; lsls rX,rX,#k`
that a literal-only scan misses. Result: **exactly one** inline materialisation in the whole
image (`0x5ccc`, and it is a false positive — a `1<<20` divide constant), so on this part all
peripheral bases come from the literal pool.

### 1.2 Census (`tools/periph_census.txt`, `tools/periph_offsets.txt`)

| Base | Refs | Register width | Role (§) |
|---|---|---|---|
| `0x40040000`–`0x40040090` | 138 | **8-bit** | **GPIO**, 4 ports, byte-per-port interleaved (§5) |
| `0x40040820`, `0x40040460`, `0x40040860` | 10/2/1 | 8-bit | GPIO aux (port mode control / open-drain) |
| `0x40006000` + 4·n | 20 | **8-bit, stride 4** | **interrupt request flags**, one byte per IRQ (§4) |
| `0x40006020` + 4·n | 26 | 8-bit, stride 4 | interrupt **mask/done** flags (§4, §6) |
| `0x40006100` / `0x40006120` / `0x40006140` / `0x40006040` | 8/5/1/2 | 8-bit, stride 4 | mirrored enable/priority banks |
| `0x40041500` (+`0x40041540`) | 13 + 6 | **16-bit**, data reg 8-bit | **SAU / SPI** → LCD (§6) |
| `0x40041100` (+`0x40041140`) | 11 + 1 | 16-bit | **TAU / timer**, IRQ11 (§4) |
| `0x40045000` | 5 | 8-bit ctrl, **16-bit result @+0x0E** | **ADC** (§8) |
| `0x40020420` / `0x40020800` / `0x40020000` | 9/2/3 | 8-bit / 32-bit | **CGC** clock-generation + protect-key (§3) |
| `0x40021000` (+0x01), `0x40021C20` (+0x00) | 2 / 2 | 8-bit | clock trim / **HOCO divider select** (§3) |
| `0x4001B000` (+0x04) | 2 | 32-bit | written 0 in `SystemInit`; unidentified |
| `0x40028000` (+0x20) | 1 | 32-bit | **software reset** (`str 1` then `b .`), `0x51da` |
| `0x40044B20`, `0x40045B20` | 1 / 4 | 8-bit | ADC/analog aux |
| `0xE000E010`/`E100`/`E280`/`E400`/`ED00` | — | 32-bit | SysTick / NVIC / SCB |

**No USART, no I²C, no CRC, no DMA literal anywhere.** The only serial link is the SAU channel
that drives the LCD.

### 1.3 Identification — the register census (now confirmed: CMS32L032)

The fingerprint is unusual and internally consistent:

- **Code flash at `0x00000000`**, SRAM at `0x20000000`, 4 KB.
- **Byte-wide, port-interleaved GPIO** at `0x40040000`: the configurator `0x000050c4` takes
  `(port, pin, mode)` and uses `port` as a **byte index 0..3 added to a register address**, with
  six 16-byte register groups at base `+0x20/+0x30/+0x40/+0x50/+0x60/+0x70`. That is the
  Renesas **RL78 SFR port model** (`PM0..PM3`, `P0..P3`, `PU`, `PD`, `POM`, `PMC`), not an
  ARM/ST `GPIOx->MODER` struct.
- **An interrupt-request block in front of the NVIC** at `0x40006000`, byte-wide, stride 4, with
  mirrored enable banks — the RL78 `IFxx`/`MKxx`/`PRxx` model.
- **SAU (Serial Array Unit)**: control registers at `0x40041500`, and the **data register at
  base + 0x40** (`0x40041540`, byte write at `+0x02`). `SDRmn` at `SAU_base + 0x40` is a
  verbatim RL78 SAU signature and is the single strongest structural match found.
- **ADC with a 16-bit result register** (`0x40045000 + 0x0E`) — RL78 `ADCR`.
- **Clock table of exactly 64/48/32/24/16/12/8/6/4/3/2 MHz** (§3): two option-byte-selected HOCO
  bases (64 and 48 MHz) each divided by 1/2/4/8/16/32. An RL78-style `HOCODIV`.

A delegated web search identified this as **Cmsemicon CMS32L0xx** (an RL78-derived peripheral
set on a Cortex-M0+ core) and reported two quoted confirmations from the CMS32L051 user manual:
GPIO base `0x40040000`, interrupt controller `0x40006000`–`0x40006FFF`, and the
`PM0=0x0020, PM1=0x0021, PM2=0x0022, PM3=0x0023` byte-interleaved port layout. On flash/SRAM
size this pass guessed **CMS32L031** (32 KB flash, 4 KB SRAM, 64 MHz).

**Settled since (2026-10-07):** the package marking reads **CMS32L032**, and the vendor CMSIS
pack (`upstream/CMS32L032_CMSIS-PACK/`, in the parent py32-board-tools workspace) confirms the
family and gives the real names: `0x40041100` = SCI0, `0x40041500` = SCI1 (`0x40041540` /
`0x40041542` = `SDR10` / `SDR11`), PORT `+0x60` = `PMC`, `+0x70` = `PSET`, `+0x80` = `PCLR`,
`+0x800` = `PxxCFG` pin routing. See the README for the full map.

Ruled out by direct contradiction: STM32, PY32, N32G, MM32, HT32, AT32, APM32, HK32, CH32,
LKS32, ACM32, HC32, ES32 (all map flash at `0x08000000` and use 32-bit GPIO structs);
NXP LPC8xx (flash at 0 but GPIO at `0xA0000000`, no `0x40006000` block).

---

## 2. Boot chain and the tight loop

```
reset 0x00005AB1
  └ 0x00005ab0  blx [0x5b0c] = 0x000059FF  → SystemInit 0x000059fe
  └ 0x00005ab4  bx  [0x5b10] = 0x000000C5  → __main 0x000000c4
       ├ SP ← 0x20000DC8          (literal 0x000000d8)
       ├ bl 0x00005ed4            = __scatterload
       │    table 0x00007708..0x00007728, two entries:
       │      {src 0x00007728, dst 0x20000000, size 0x130} fn 0x00005F19 = __decompress1
       │      {src 0x00007790, dst 0x20000130, size 0xC98} fn 0x00005FE9 = __zero
       └ bx  [0x000000d0] = 0x0000027F  → main 0x0000027e
```

`SystemInit` `0x000059fe`:
`strb 0x80 → [0x40020420+0x05]`; writes the 4-byte protect/unlock key **`1A 2B 3C 4D`** to
`0x40020400+0x0C..0x0F`; `str 0 → [0x4001B000+0x04]`; computes `SystemCoreClock` (§3) into
`0x2000012C`; **`str ~0 → 0xE000E280` (NVIC ICPR) and `→ 0xE000E100` (NVIC ISER)** — this is
what makes the live `NVIC_ISER` read `0xFFFFFFFF` **[LIVE ✔ explained]**; writes `0xC0C0C0C0`
to `0xE000E400+0x00..0x1C` (all NVIC IPR, every IRQ priority 3); `strb 0xAC → [0x40021000+0x01]`.

`main` `0x0000027e`:

```
bl 0x491c                                  ; housekeeping / watchdog kick
if (*(u32*)0x20000FFC != 0xFFAA5500)       ; 0x20000FC0 + 0x3C — retained-state magic (§11)
    bl 0x3980(200)                         ;   cold boot: 200 ms settle
bl 0x476c                                  ; peripheral init (clock, GPIO, SAU, LCD, ADC)
bl 0x012c                                  ; board/application init (§11)
r4 = 0x20000350                            ; the tick-flag block
  ┌──> 0x2a0  if (r4[0x0d]) { r4[0x0d]=0; bl 0x2f1a;  bl 0x491c }   ; 1 ms  task  (§9)
  │    0x2b0  if (r4[0x0b]) { r4[0x0b]=0; bl 0x3e94; bl 0x3e7c;
  │                                        bl 0x2118; bl 0x4032 }   ; 10 ms task  (§6,§8)
  └──  0x2c8  if (r4[0x0a]) { r4[0x0a]=0; bl 0x41d0 }               ; slow task   (§9)
       0x2d4  b 0x2a0
```

**The loop the PC was observed cycling in (`0x2A0 / 0x2A4 / 0x2B0 / 0x2B4 / 0x2C8 / 0x2CC`) is
exactly this dispatcher** — `0x2a0`+`0x2a4` is the 1 ms flag test, `0x2b0`+`0x2b4` the 10 ms
test, `0x2c8`+`0x2cc` the slow test. The core spends essentially all its time here because all
three flags are usually clear: it is a **polling idle loop**, not a delay. **[LIVE ✔]**

The flags are set by the SysTick handler (§4).

---

## 3. Clock setup and the real SYSCLK

`SystemCoreClockGet` `0x0000599c`:

```c
idx = ((*(u8*)0x000000C2 >> 3 << 3) | *(u8*)0x40021C20) - 0xE0;
switch (idx) { ... }                    ; __ARM_common_switch8 (0x5fbe), table at 0x59b6
```

The table (`tools/periph_census.txt` + the decoded jump table) is:

| idx | 0 | 1 | 2 | 3 | 4 | 8 | 9 | 10 | 11 | 12 | 13 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| MHz | 48 | 24 | 12 | 6 | 3 | **64** | 32 | 16 | 8 | 4 | 2 |

i.e. **bit 3 of the index selects the HOCO base (clear → 48 MHz, set → 64 MHz) and the low 3
bits select a ÷1/2/4/8/16/32 divider.** Indices 5, 6, 7, 14 fall through to a `pop` with `r0`
undefined (a don't-care). `0x000000C2` is a **byte inside the vector-table area that is being
used as a configuration/option field** — in this image it reads `0xE8`, and `0xE8 >> 3 << 3 =
0xE8`, so with the live `0x40021C20` byte of `0x20` the index is `0xE8 - 0xE0 = 8` → **64 MHz**.

`SystemCoreClock` is stored at `0x2000012C` by `0x000059f2`.

`SysTick_Config` `0x00005706`:

```c
rvr = SystemCoreClock / 5000 - 1;       ; 0x1388 = 5000, udiv = 0x5b14
if (rvr <= 0xFFFFFF) { SYST_RVR = rvr; SHP[1] |= 3<<22; SYST_CVR = 0; SYST_CSR = 7; }
```

**Reconciliation with the live anchor:** `SYST_RVR = 0x31FF = 12799` ⇒
`SystemCoreClock = (12799+1) × 5000 = 64 000 000`. So **SYSCLK = 64 MHz and the SysTick tick is
200 µs (5 kHz), not 1 ms.** The brief's "12.8 MHz if 1 ms" reading is resolved: the reload is
not 1 ms. The 1 ms and 10 ms application ticks are derived in software by the SysTick handler
(§4). **[LIVE ✔]**

---

## 4. Vector table and interrupts

Full table decoded in §0's method; the shape is unusual and worth stating plainly:

**There is no shared default handler.** Every unused slot points at its **own** two-byte
`b .` stub in the dense run `0x00005AB8`–`0x00005B0A`, each 2 bytes after the last. So a
spurious interrupt hangs in a distinct address, which is actually a convenience for live
debugging (the PC tells you which vector fired).

| Vector | Target | Body |
|---|---|---|
| NMI `0x5AB9`, HardFault `0x5ABB`, SVC `0x5AC3`, PendSV `0x5AC7` | `0x5ab8`/`0x5aba`/`0x5ac2`/`0x5ac6` | `b .` — hang |
| slots 4–10, 12, 13 | `0x00000000` | literal zero (ARM reserved) **[LIVE ✔]** |
| **SysTick `0x0000492D`** | `0x0000492c` | **the master tick** — §4.1 |
| **IRQ0 `0x00005A51`** | `0x00005a50` | `strb 0 → [0x40006000+0x00]` |
| **IRQ1 `0x00004A4D`** | `0x00004a4c` | `strb 0 → [0x40006000+0x04]` |
| **IRQ2 `0x00004A55`** | `0x00004a54` | `strb 0 → [0x40006000+0x08]` |
| **IRQ3 `0x00004A5D`** | `0x00004a5c` | `strb 0 → [0x40006000+0x0C]` |
| **IRQ4 `0x00004A65`** | `0x00004a64` | `strb 0 → [0x40006000+0x10]` |
| **IRQ6 `0x00004A45`** | `0x00004a44` | `strb 0 → [0x40006000+0x18]` |
| **IRQ11 `0x00004A6D`** | `0x00004a6c` | **TAU/timer** — reads a 3-bit field at `0x40041100+0x02`, writes it to `+0x06`; if zero calls `0x4aee`; then `strb 0 → [0x40006020+0x0C]` |
| IRQ5, 7, 8, 9, 10, 12–31 | `0x5AD5`, `0x5AD9`…`0x5B09` | individual `b .` stubs |

**Which peripherals therefore matter:** only the **TAU timer (IRQ11)** and **SysTick** carry
application logic. IRQ0–4 and IRQ6 are bare acknowledge stubs for the SAU/ADC/port-interrupt
sources: they exist so the hardware flag is cleared and the **polling** code in `0x40006020+4n`
can see the "done" edge (§6, §8). This is a **fully polled design** with interrupts used only
as completion flags.

Note that `SystemInit` enables **all 32 IRQs** in the NVIC (`ISER ← ~0`) and sets every priority
to 3. The per-source masking is done in the `0x40006100`/`0x40006120` banks, not in the NVIC.

### 4.1 SysTick handler `0x0000492c` — the tick divider

`r5 = 0x20000350`, `r4 = 0x20000130`, `r7 = 0x20000130 + 0x260 = 0x20000390`.

```
[0x20000350+0x14]++                       ; 200 µs sub-counter
if (++ >= 5) {                            ; ---- 1 ms ----
    [0x20000350+0x14] = 0
    [0x20000350+0x0d] = 1                 ; main-loop 1 ms flag   (→ 0x2a0)
    bl 0x2e12                             ; puff-sensor sampler (§9)
    if (++[0x20000350+0x15] >= 10) {      ; ---- 10 ms ----
        [0x20000350+0x15] = 0
        [0x20000350+0x0b] = 1             ; main-loop 10 ms flag  (→ 0x2b0)
        ... screen-timeout and fade counters, puff-duration accumulator ...
    }
}
```

So: **SysTick 200 µs → 1 ms application tick → 10 ms application tick.** The third main-loop
flag (`+0x0a`) is set elsewhere (by the 10 ms task) for the slow/UI job at `0x41d0`.

---

## 5. GPIO — model and pin map

### 5.1 Register model (recovered from the configurator `0x000050c4`)

`GPIO_SetMode(port, pin, mode)`; `port` ∈ {0,1,2,3} = **A,B,C,D** and is used as a **byte index**
added to each register address. `pin` becomes `bit = 1 << pin`. Six byte-wide register groups:

| Address | Name used here | Role (inferred from the mode bodies) |
|---|---|---|
| `0x40040020 + port` | **B** | pull-up enable (set for all input/AF modes, clear for push-pull out) |
| `0x40040030 + port` | **E** | pull-down enable |
| `0x40040040 + port` | **C** | open-drain / output-mode select |
| `0x40040050 + port` | **D** | peripheral/alternate-function select |
| `0x40040060 + port` | **A / DIR** | direction (RL78 `PM`: **1 = input, 0 = output** — mode 3 sets it, and mode 3 is the only mode that touches nothing else) |
| `0x40040070 + port` | **SET** | output **set** (write a mask → pin high) |
| `0x40040080 + port` | **CLR** | output **clear** (write a mask → pin low) |
| `0x40040090 + port` | **IN** | input data |

The 8 modes (switch table at `0x50e2`, bodies `0x50ec`…`0x517c`):

| mode | DIR | B (PU) | C (OD/AF) | D (AF-sel) | E (PD) | meaning |
|---|---|---|---|---|---|---|
| 0 | clr | **set** | clr | clr | clr | output, pull-up on |
| 1 | clr | **set** | clr | clr | **set** | output, PU + PD |
| 2 | clr | **set** | clr | clr | clr | (identical to mode 0) |
| 3 | **set** | — | — | — | — | **input** |
| 4 | clr | clr | — | clr | — | **push-pull output** |
| 5 | clr | clr | — | **set** | — | **alternate function** |
| 6 | clr | **set** | **set** | clr | clr | output, open-drain |
| 7 | — | — | — | — | — | no-op |

> ⚠ The mode→electrical mapping above is **inference** from which bits each body sets/clears
> plus the known RL78 register family; it is not read off a datasheet. The DIR polarity
> (1 = input) is inferred from mode 3 being the pure-input case. See §13.4.

### 5.2 Pin map

`MX_GPIO_Init` `0x0000576e` — the only bulk configuration site:

| Site | Pin | Call | Then |
|---|---|---|---|
| `0x5776` | **PD4** | mode 4 (push-pull out) | `SET` at `0x57b0` → **high** |
| `0x5780` | **PD5** | mode 4 | `SET` at `0x57b4` → **high** |
| `0x578a` | **PD6** | mode 4 | `SET` at `0x57b8` → **high** |
| `0x5794` | **PC2** | mode 1 (out, PU+PD) | — |
| `0x579e` | **PC3** | mode 1 | — |
| `0x57a8` | **PC2** | mode 3 (**input**) — overrides the line above | — |

Full map, combining the init above with every output `SET`/`CLR` mask and every input read
(`tools/pin_map.txt`):

| Pin | Direction | Role | Evidence |
|---|---|---|---|
| **PD7** | out | **LCD D/C** (0 = command, 1 = data) | `0x4ac` clears it before a byte, sets it after (§6) |
| **PD6** | out | **LCD RESET** | `0x56c` init: high → low → 2 ms → high → 10 ms → low → 2 ms, then SLPOUT |
| **PD5** | out | **open: LCD chip select or backlight** | driven high at init; 14 `SET PD 0x20` sites in the UI code; the flash→LCD blit `0x4D72` drives it HIGH for the flash opcode / address and LOW for the pixel data (`0x4D7C`, `0x4DA8`), which fits an active-low panel CS (README open item 12) |
| **PD4** | out | aux enable (driven high at init, never changed) | `0x57b0` only — *inference*, see §13.5 |
| **PD2** | out | UI / indicator | 9× `SET`, 2× `CLR` in the animation code |
| **PD1** | **in** | **puff sensor** | `0x2f24` + debounced re-read `0x2f60`; also `0x41f2`, `0x44ce` (§9) |
| **PD0** | **in** | **button** | `0x2e18` (1 ms sampler), `0x41f8` (§9) |
| **PD... bit4** | **in** | **charger detect** | `0x3ab8`, `0x41fe`, `0x44d8` — gates battery display and blocks puffs (§10) |
| **PC6** | out | **heater / load enable** | 10× `SET`, 2× `CLR`, paired with PB1 in the puff path (§7) |
| **PC2** | out | **SPI-NOR chip select**, active low (README "PC2 is the SPI flash chip select") | `0x5794` / `0x57a8` init; driven LOW at `0x4D84` and HIGH at `0x4DD8` around every flash transfer |
| **PC3** | AF | **SDO11**, SPI data out | `P23CFG = 0x33` written at `0x4FF8` (code from the CMS32L032 SVD; live `0x0033`); GPIO mode 1 at `0x579e` is overridden by the routing |
| **PC4** | AF | **SCLK11**, SPI clock | `P24CFG = 0x2B` written at `0x4FC8` (live `0x002B`) |
| **PB1** | out | **heater / load enable (second)** | 6× `SET`, always paired with PC6 (§7) |
| **PB2**, **PB3** | out | UI / aux | `0x2222`/`0x23dc` (PB3), `0x23fa`/`0x425c` (PB2) |
| **PA7** | out | aux | 1× `SET` (`0x394e`), 3× `CLR` (`0x321e`, `0x3288`, `0x3570`) |

Ports A and B are barely used; **port D carries the whole LCD interface and both inputs**.
No pin is ever configured as an EXTI/wake source — consistent with §4 (polled design).

---

## 6. The display path — **colour TFT LCD over SPI, MIPI DCS**

This is **not** an LED-array driver, and it is **not** the PLS916H family used by BD0053/BD0073.
There is no `5A FF` framing, no 144-byte frame buffer and no bit-bang clock/data pair.

### 6.1 Where the "glyph bitmaps" in SRAM come from

The live SRAM bytes at `0x20000000`–`0xBF` are **initialised RW data**, decompressed out of
flash at boot by scatter-load entry `{src 0x00007728, dst 0x20000000, size 0x130}` using the
Keil `__decompress1` routine at `0x00005F18`. `tools/decompress_rw.py` reimplements it
(the literal-count and run-count loops are both bottom-tested, which is what makes a naïve
transcription slip). Decompressed, `0x2000001F` onward is a **digit font**:

```
glyph n at 0x2000001F + 16*n, 10 rows used of 16 bytes, 8 px wide, MSB = leftmost
```

```
 0        1        2        3        4        5        6        7        8        9
...##... ...#.... ..####.. ..####.. ..#..... .######. ...##... .######. ..####.. ...###..
..#..#.. ...###.. .#....#. .#....#. ..##.... ......#. ..#..#.. .#....#. .#....#. ..#...#.
.#....#. ...#.... .#....#. .#....#. ..##.... ......#. ......#. ..#..... .#....#. .#....#.
.#....#. ...#.... .#....#. .#...... ..#.#... ......#. ......#. ..#..... .#....#. .#....#.
.#....#. ...#.... .#...... ..#..... ..#..#.. ...####. ..###.#. ...#.... ..#..#.. .#....#.
.#....#. ...#.... ..#..... ...##... ..#..#.. ..#...#. .#...##. ...#.... ...##... .##...#.
.#....#. ...#.... ...#.... ..#..... ..#...#. .#...... .#....#. ....#... ..#..#.. .#.###..
.#....#. ...#.... ....#... .#...... #######. .#...... .#....#. ....#... .#....#. .#......
.#....#. ...#.... .....#.. .#....#. ..#..... .#....#. .#....#. ....#... .#....#. .#......
..#..#.. ...#.... .#....#. .#....#. ..#..... ..#...#. .#...#.. ....#... .#....#. ..#..#..
```

Glyph 10 (`0x200000BF`) is blank = space. **There is no font table in flash in plain form** —
searching for these byte patterns in the image finds nothing, because they only exist compressed.
That is why the earlier flash search came up empty. **[LIVE ✔]**

A pointer to this table lives at `0x20000014` (14 literal-pool references), so the glyph for
digit *d* is at `0x20000014 + 16*d + 0x0B`.

### 6.2 The interface

**SAU (SPI) at `0x40041500`, data register `0x40041540`, byte write at `+0x02`.**

```c
void SPI_SendByte(u8 b)              // 0x00005016
{
    *(u8*)0x40006020 = 0;            // clear the SAU 'transfer done' flag
    *(u8*)(0x40041500 + 0x40 + 2) = b;   // = 0x40041542, SDR low byte — starts the transfer
    while (*(u8*)0x40006020 == 0) ;  // spin until the IRQ stub (§4) sets it
}
```

`SDRmn` living at `SAU_base + 0x40` is the RL78 Serial Array Unit layout (§1.3).

```c
void LCD_Cmd(u8 c)  { *(u8*)0x40040083 = 0x80; SPI_SendByte(c); *(u8*)0x40040073 = 0x80; }  // 0x4ac
void LCD_Data(u8 d) { SPI_SendByte(d); }                                                    // 0x3ee
```

`0x40040083` = **CLR** port D mask `0x80` → **PD7 low = command**; `0x40040073` = **SET** PD7 →
data. (This is also what fixes the SET/CLR polarity of the two output register banks for §5.)

SAU init `0x00004f58`: `SPS` (`+0x06`) ← 7, a 16-bit word `0x8021` → `+0x0A`, mode word built as
`(1<<13) | (x<<12) | 0xC007` → `+0x0E`, `SDR` (`+0x40+0x02`) ← 0, then `SS`/`SOE`/`SO` bits in
`+0x12`/`+0x14`/`+0x16`/`+0x18`/`+0x1A`. The argument selects one of four CPOL/CPHA combinations
(`r0` 0/1 clear a bit in `+0x18`, `r0` 2/3 set it). **Frame = 8 bits, MSB first, one byte per
transfer** (the byte is written whole into `SDR`; there is no software bit loop anywhere).
The configured mode is the `r0 == 0` case at the only call site, i.e. **CPOL = 0, CPHA = 0**
— *inference from the bit pattern, see §13.7*.

### 6.3 Panel and protocol

`LCD_Init` `0x0000056c`, decoded in full by `tools/lcd_init.py`:

```
PD6 high → low, 2 ms → high, 10 ms → low, 2 ms          ; hardware reset
CMD 0x11 SLPOUT, 10 ms
CMD 0xFF data 0xA5                                       ; vendor command-set unlock
CMD 0x3E data 0x08
CMD 0x3A data 0x65                                       ; COLMOD = 16 bpp RGB565
CMD 0x82 0x00   CMD 0x98 0x00   CMD 0x63 0x0F   CMD 0x64 0x0F
CMD 0xB4 0x34   CMD 0xB5 0x30   CMD 0x83 0x13   CMD 0x86 0x04
CMD 0x87 0x16   CMD 0x88 0x28   CMD 0x89 0x2F   CMD 0x93 0x63
CMD 0x96 0x81   CMD 0xC3 0x11   CMD 0xE6 0x00   CMD 0x99 0x01
CMD 0x70..0x7F  0x07 0x19 0x1A 0x13 0x19 0x1D 0x47 0x0A 0x07 0x47 0x05 0x09 0x0D 0x0C 0x0C 0x08
CMD 0xA0..0xAC  0x0B 0x36 0x09 0x0D 0x08 0x23 0x3B 0x04 0x00 0x38 0x0A 0x12 ...
```

`0x2A` **CASET**, `0x2B` **RASET**, `0x2C` **RAMWR** are the window/write commands used by the
blitter. The `0xFF/0xA5` unlock plus the `0x70–0x7F` / `0xA0–0xAC` gamma banks are a
**Sitronix/Fitipower-style vendor controller** (ST7735/ILI9163-compatible DCS core with a
vendor register page). The exact panel IC is **not** determinable from the firmware — §13.8.

Window setter `0x00000856`:

```c
LCD_Cmd(0x2A); LCD_Data(x0>>8); LCD_Data(x0); LCD_Data(0); LCD_Data(x1);   // CASET
LCD_Cmd(0x2B); LCD_Data(y0>>8); LCD_Data(y0); LCD_Data(0); LCD_Data(y1);   // RASET
LCD_Cmd(0x2C);                                                             // RAMWR
```

Glyph blitter `0x000008b0(x, y, w, h, bitmap)`:
reads **background** colour from `*(u16*)(0x20000014 + 0x2A)` and **foreground** from
`*(u16*)(0x20000014 + 0x2C)`, both RGB565; sets the window; then for each pixel pushes
**two bytes, high byte first** (`0x932`/`0x950` branches select fg/bg). So the frame is
streamed pixel-by-pixel with no RAM frame buffer — consistent with only 4 KB of SRAM.

**Summary of the display answer:** SPI (SAU), 8-bit frames, MSB first, CPOL 0 / CPHA 0,
**PD7 = D/C, PD6 = RESET, PD5 = probably the panel chip select (or backlight, open)**, SPI data
out on PC3 (`P23CFG = SDO11`, `0x4FF8`) and clock on PC4 (`P24CFG = SCLK11`, `0x4FC8`), 16 bpp
RGB565, MIPI DCS command set with a vendor unlock.

---

## 7. Heater / coil control

**There is no PWM and no duty-cycle solver in this image.** No timer compare register is ever
written with a heater duty, there is no `√` or squared-ratio table (the BD0073 `fcn.08000a84`
pattern is absent), and no "wattage" or target-voltage table exists.

What the firmware does instead:

- **`PC6` and `PB1` are driven together** as the load enable. Every `SET PC 0x40` is immediately
  followed by `SET PB 0x02` (`0x2ad0`+`0x2ad4`, `0x2b38`+`0x2b3c`, `0x2b6a`+`0x2b6e`,
  `0x3110`+`0x3114`, `0x35ac`+`0x35b8`, `0x43b8`+`0x43c4`), and `CLR PC 0x40` at `0x2a5a`/`0x3956`
  turns it off. That is **plain GPIO on/off switching of the coil**, not modulation.
- The "power level" that *is* computed is a small integer selected from the battery voltage
  (`0x3ab0`): **0x37 (55), 0x3C (60) or 0x41 (65)**, written to `*(u32*)(base+0x38)`:

  | Battery | value |
  |---|---|
  | > 4050 mV | 0x37 = 55 |
  | 3650–4050 mV | 0x3C = 60 |
  | < 3650 mV | 0x41 = 65 |
  | charger present (PD bit4 low) | 0x0F = 15 at `0x3ae0` |

  The value rises as the battery falls, which is the shape of a **conduction-time** or
  **displayed-wattage** figure rather than a duty. Given there is no PWM, the most likely reading
  is that this is the **number of milliseconds of coil-on time per unit**, or simply the wattage
  number shown on the LCD. **This is inference — see §13.9.** The heater is switched by the
  10 ms task, so any power control it does achieve is at 10 ms granularity.
- **No coil-resistance sense path exists.** There is no `R = Rref × raw/(4095−raw)` computation,
  no open-coil raw-value window, and only one ADC channel is ever sampled (§8). The siblings'
  coil-check pulse has no counterpart here.

---

## 8. ADC

Base **`0x40045000`**, done-flag **`0x40006054`**.

```c
u16 ADC_ReadAverage(u8 channel, u8 count)        // 0x00005672
{
    *(u8*)0x40006054 = 0;
    *(u8*)(0x40045000 + 0x08) = channel;         // channel select
    sum = 0;
    for (i = 0; i < count; i++) {
        *(u8*)0x40045000 |= 0x80;                // start conversion
        while (*(u8*)0x40006054 == 0) ;          // wait (IRQ stub sets it)
        *(u8*)0x40006054 = 0;
        sum += *(u16*)(0x40045000 + 0x0E);       // 16-bit result register
    }
    return sum / count;                          // udiv 0x5b14
}
```

ADC enable/init `0x00005630`: `strb 1 → [0x40006140+0x14]`, `*(u8*)0x40020420 |= 0x20`
(peripheral clock), then control bytes at `+0x00`/`+0x02`/`+0x04`/`+0x06`/`+0x0A`/`+0x0B`
(`0xFF` into `+0x0B`), `NVIC` enable via `0xE000E280`.

**Only one channel is ever sampled.** The single call site is `0x00003a84`:

```c
raw = ADC_ReadAverage(0x81, 0x14);        // channel 0x81, 20 samples averaged
mV  = (3000 * <ref>) / raw;               // 0x3a8e literal 3000, udiv 0x5b14
```

i.e. a **Vref-ratiometric battery measurement** of the same shape as the sibling boards
(`VDD = K / raw`), with `K` built from 3000 (mV) times a stored reference word read from
`[r0+4]` of the state struct. There is **no coil-sense channel and no switch-position channel**.

### 8.1 Battery percentage — a piecewise-linear ladder, **not** a lookup table

`0x00003c70`. This is the §8 deliverable, and it answers the cell-chemistry question:

| mV range | percent |
|---|---|
| ≥ **4120** | **100** (clamp) |
| 3980 – 4120 | `(mV − 3970)/10 + 86` → 87…100 |
| 3830 – 3980 | `(mV − 3830)/6 + 61` → 61…86 |
| 3770 – 3830 | `(mV − 3770)/4 + 46` → 46…61 |
| 3730 – 3770 | `(mV − 3730)/2 + 26` → 26…46 |
| 3650 – 3730 | `(mV − 3650)/4 + 6` → 6…26 |
| 3300 – 3650 | `(mV − 3300)/70 + 1` → 1…6 |
| < 3250 | 1, then 0 |

**The top entry is 4120 mV → 100 %, so this is a conventional 4.2 V Li-ion cell, not a 4.35 V
high-voltage type.** (A 4.35 V pack would clamp around 4250–4300 mV.) There are **no 11- or
20-entry mV tables** anywhere in the image — I searched the whole 32 KB for monotonic 16-bit runs
in 2500–4500 mV and monotonic byte runs in 0–100 and found none.

Other battery constants in the literal pool: **3770, 3750, 3650, 3300, 3050, 2989, 2780, 2750,
2450, 2150** mV, and **4095** (ADC full-scale, used as a railed-reading guard at `0x2ab4`,
`0x2b1c`, `0x335e`, `0x3462`, `0x378a`).

---

## 9. Puff detection, the button and the state machine

- **PD1 = puff / airflow sensor.** Sampled in the 1 ms task `0x00002f1a`: read `0x40040093`,
  test bit 1; if asserted, `bl 0x396c(30)` (a short settle) and **re-read the same bit** at
  `0x2f60` — a straightforward **two-sample debounce**. On a confirmed edge it sets a latch at
  `[r4+6]`, chooses between two 16-bit values (`0` or `0x10`) written to `[r5+0x1A]` depending
  on `[r6+0x1E]`, and drops into the puff branch.
- **PD0 = button.** Sampled in the SysTick-driven 1 ms sampler `0x00002e12`: bit 0 is read, the
  level is mapped to 0 or 4 and **compared against the previous sample** (`[r0+8]`); if equal a
  counter `[r0+0x0C]` increments (saturating), if different the counter resets. At **10 counts
  (≈10 ms)** the debounced level is accepted and a 0x11-keyed action dispatches. So: **polled,
  1 ms sample rate, 10 ms debounce, with long-press accumulation** in the same counter.
- **The state machine** is a small integer in the `0x20000350` block driven by the three
  main-loop tasks (§2): the 1 ms task does input sampling and the puff edge, the 10 ms task
  (`0x3e94` → `0x3e7c` → `0x2118` → `0x4032`) does battery sampling, heater switching and screen
  rendering, and the slow task (`0x41d0`) does the UI/menu. Puffing is gated at `0x41ec` by a
  chain of conditions: **PD1 asserted ∧ PD0 state ∧ charger absent ∧ a lock byte `[r0+1]` clear
  ∧ two 16-bit timers (`[r0+0x24]`, `[r0+0x20]`) both zero** — i.e. a cooldown/lockout pair.

---

## 10. Safety cut-offs

Everything found, stated with its evidence:

- **Charger lockout.** `0x000041fe` and `0x000044d8` test port-D bit 4; when the charger is
  present the puff path is skipped entirely and the power value is forced to `0x0F` (`0x3ae0`).
  **Charging blocks puffing.** [evidence: direct branch]
- **Low-battery lockout.** The percentage ladder (§8.1) bottoms out at **3300 mV → 1 %** and
  **< 3250 mV → 0**; `0x3300` is also compared directly at `0x3d14`/`0x3d2c`/`0x3e00`/`0x3e18`.
  `2989` (`0x51e0`) sits immediately before the **software-reset** write at `0x51da`
  (`str → 0x40028000+0x20`, then `b .`) — i.e. **below ≈2.99 V the firmware resets the chip.**
  [evidence: adjacency + the reset write; the *causal* link is inference, §13.10]
- **Cooldown / lockout timers.** Two 16-bit counters (`[r0+0x24]`, `[r0+0x20]`) must both be zero
  before a puff is allowed (`0x420e`, `0x4218`); they are loaded elsewhere in the puff-end path.
  A **maximum puff duration** is therefore enforced indirectly, but I did **not** find an explicit
  "max puff ms" constant of the sibling boards' kind (BD0073's 9000 ms). §13.11.
- **ADC rail guard.** `4095` is compared at five sites (§8) — a full-scale reading is rejected.
- **No over-temperature sensing, no coil open/short check, no coil-resistance measurement.**
  Only one ADC channel exists (§8), so there is physically no path for any of these.

---

## 11. Persistent state

**There is no flash config page.** The image contains five debug strings —
`" FlashWriteStart Add %d "` (`0x0307`), `" FlashWriteData %d %d %d %d"` (`0x032B`),
`"FlashWriteEnd "` (`0x034C`), `"FlashChipStart "` (`0x0360`), `"FlashChipEnd "` (`0x0374`) —
but **no code references any of them** (verified by resolving every literal-pool entry in the
image), and there is no flash-unlock key sequence, no page-erase and no program loop. They are
dead linker-retained text from a library the vendor did not strip.

Persistence is instead a **retained-SRAM block at `0x20000FC0`**, guarded by the magic word
**`0xFFAA5500`** at `0x20000FFC` (`0x20000FC0 + 0x3C`):

```c
// main 0x27e
if (*(u32*)0x20000FFC != 0xFFAA5500)  delay_ms(200);          // cold boot
// board init 0x12c
if (*(u32*)0x20000FFC == 0xFFAA5500) {                        // warm boot: restore
    *(u8*) (0x200003B0 + 0x1C) = 8;
    bl 0x30fe;
    *(u16*)(0x20000330 + 0x24) = 0xF9;
    *(u32*)(0x20000130 + 0x7C) = *(u32*)(0x20000FC0 + 0x38);  // restore the counter
    ...
} else {                                                       // cold boot: initialise
    *(u8*) (0x200003B0 + 0x1C) = 3;
    *(u32*)(0x20000130 + 0x7C) = 0x00033770;                   // = 210 800
    *(u32*)(0x20000FC0 + 0x38) = 0x00033770;
    ...
}
```

| Offset | Address | Meaning |
|---|---|---|
| `+0x34` | `0x20000FF4` | secondary counter (written at `0x3ada`, `0x3ae2`) |
| `+0x38` | `0x20000FF8` | **main cumulative counter**, cold-boot value **`0x33770` = 210 800** |
| `+0x3C` | `0x20000FFC` | **magic `0xFFAA5500`** |

The counter **decrements** (SysTick handler `0x4988`–`0x49a4`: `−0x11` or `−0x0A` per step, and
clamped to 0), so **`0x33770` = 210 800 is an initial budget that counts down, not a puff count
that accumulates** — i.e. a **pod/battery life allowance**. This is the opposite polarity to the
BD0053/BD0073 `cum += puff_ms` scheme.

Because the state lives in SRAM and not flash, **it is lost on a power cycle** — it survives only
a warm reset (including the `0x40028000` software reset of §10). Current values cannot be read
statically; they would need a live SRAM dump at `0x20000FC0`.

---

## 12. Strings and constant tables

- **Strings:** only the five dead `Flash*` debug strings listed in §11. No product name, no
  version string, no menu text. All on-screen text is drawn from the digit font (§6.1).
- **Font:** 11 glyphs (digits 0–9 + blank), 16 bytes each, in **compressed** RW data at flash
  `0x00007728`, expanding to `0x2000001F`. See `tools/rw_init.bin`.
- **Scatter table:** `0x00007708`–`0x00007727`, two entries (§2).
- **LCD init script:** ~60 command/data pairs embedded as immediates in `0x0000056c`–`0x000007E0`
  (not a table — each is a `movs r0,#imm; bl` pair). Decoded in `tools/lcd_init.py` output.
- **Clock frequency table:** eleven 32-bit literals `0x5A60`–`0x5A88` = 64/48/32/24/16/12/8/6/4/3/2
  MHz, reached through the `__ARM_common_switch8` byte table at `0x59B6` (§3).
- **Battery constants:** §8.1 and the literal list in §8. **No mV→% table, no gamma table, no
  7-segment table, no channel-map tables** — none of the sibling boards' ROM tables exist here.
- `0xC0C0C0C0` (`0x5AA0`) = the NVIC IPR fill written by `SystemInit` (§2).
- `0xFFAA5500` (`0x0138`, `0x02E4`) = the retained-state magic (§11).
- `0x00033770` (`0x0184`) = the cold-boot counter budget (§11).

---

## 13. Open items — and what is inference rather than evidence

1. **[LIVE ✘] The live peripheral scan and the firmware disagree about which blocks exist.**
   The scan reported non-zero only at `0x40006000`, `0x40018000`–`0x40018C00`, `0x4001B000`,
   `0x40021400`, `0x40021C00`, `0x40022000`; but the firmware actively drives
   `0x40040000`–`0x40045Bxx` (GPIO, SAU, TAU, ADC) and `0x40020420`. Two readings are possible:
   those blocks read zero when their peripheral clock is gated (the scan may have run before/
   after init), or the scan's address list was not exhaustive. **The live read wins on the
   blocks it covered**, but the firmware's writes are unambiguous, so I take both as real and
   flag the gap. Re-scanning `0x40040000`–`0x40046000` on the running board would settle it.
   The four 0x400-spaced blocks at `0x40018000`+ are **not referenced by this firmware at all**.
2. **[LIVE ✘] `0x00100000` responds, but no code references it.** The single apparent hit in the
   inline-construction scan (`0x5ccc`: `movs r1,1; lsls r1,r1,#20`) is a `1<<20` constant inside
   a 64-bit division routine, not an address. So the region is a hardware alias or an
   option/NVR block the firmware never touches; the repeated `0x00005ABB` it returns is the
   HardFault vector value, which suggests it is **aliasing the low flash** rather than being a
   distinct memory. Not resolvable statically.
3. ~~Part identification~~ **Resolved:** CMS32L032 (package marking + vendor CMSIS pack; README).
   `0x40041100` is SCI0 and `0x40041500` SCI1, not TAU / SAU.
4. **The GPIO mode→electrical mapping in §5.1 is inference** from which register bits each of the
   8 mode bodies touches, plus the RL78 register-family analogy. The DIR polarity (1 = input)
   in particular is deduced from mode 3 being the only pure-input case.
5. **PD4's role is unknown.** It is configured push-pull and driven high once at init, then never
   touched. "Aux enable" is a guess.
6. ~~PC2 configured out then in~~ **Resolved:** PC2 is the SPI-NOR chip select (README). The
   "mode 3 = input" reading of `0x57a8` came from the pre-CMSIS register model; the flash reader
   drives PC2 as an output around every transfer (`0x4D84` low, `0x4DD8` high).
7. **SPI CPOL/CPHA = 0/0 is inference** from the `r0 == 0` branch being taken at the only call
   site and from which bit of `+0x18` that branch clears. The bit's polarity is not documented.
8. **The LCD controller IC is not identifiable from the firmware.** The DCS core is
   ST7735/ILI9163-compatible and the `0xFF/0xA5` unlock plus `0x70–0x7F`/`0xA0–0xAC` gamma banks
   point at a Sitronix/Fitipower-style vendor part, but many clones share this. Panel resolution
   is also not fixed in the init (no explicit CASET/RASET at init); it would have to come from
   the runtime window values.
9. **The "power level" 0x37/0x3C/0x41 (§7) is a number whose units I cannot establish.** It is
   selected by battery voltage, rises as the battery falls, and is stored into the state struct.
   Conduction-time, displayed wattage and a gamma/brightness index are all consistent with the
   code. Since there is no PWM anywhere, it is **not** a duty cycle.
10. **The 2989 mV → software-reset link is inference** from adjacency (`0x51e0` literal, `0x51da`
    reset write). The comparison that consumes 2989 was not traced to the reset branch.
11. **No explicit maximum-puff-duration constant was found.** Puff length is accumulated in the
    SysTick handler and two lockout timers gate the next puff, but the load value for those
    timers was not traced.
12. **IRQ0–IRQ4 and IRQ6 are acknowledge-only stubs**; which peripheral owns each slot is not
    determinable without the vendor's IRQ table. By usage, `0x40006020+0x00` is the SAU
    transfer-done flag (§6.2) and `0x40006054` is the ADC done flag (§8), so IRQ0 and the
    IRQ behind `0x40006140`/`+0x54` are SAU and ADC respectively — but the numbering is a guess.
13. **The retained-state block's live values were not read.** §11 gives the layout and the
    cold-boot value; the current counter would need a live dump of `0x20000FC0`–`0x20000FFF`.
