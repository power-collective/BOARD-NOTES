# BD0073 — deep dive into `backups/bd0073_original_20260917.bin` (2026-11-26)

Image: 65536 bytes, md5 `0a1077c61acd49af46f559b4d5e203b9`, **byte-identical** to `bd0073.bin` and
`bd0073_dump1.bin`. The only live deviation is `bd0073.nosleep.bin` (3 bytes at `0x08007285..87`,
the STOP-call → NOP patch). Everything in `STATIC_ANALYSIS_NOTES.md` therefore applies to the
backup verbatim; this pass covers what that document left open or did not look at.

Method: literal-pool cross-reference scan over the whole image (Python), radare2 for the
listings, the local `upstream/py32f030xx.svd` for register bit names, and the two live SRAM
dumps (`sram_1.bin`, `sram_2.bin`) as ground truth. Reproduce listings with the `r2` one-liner in
`STATIC_ANALYSIS_NOTES.md`.

---

## 1. Image layout, exhaustively

| Range | Content |
|---|---|
| `0x08000000–0x080000bf` | vector table (48 entries, copied to `0x20000000` at boot) |
| `0x080000c0–0x08007eff` | code (211 functions) |
| `0x08007f00–0x08007f2f` | literal pool of the mode-0 handler (RAM addresses, 7000, 36000) |
| `0x08007f30` | `AHBPrescTable[16]` = 0,0,0,0,0,0,0,0,1,2,3,4,6,7,8,9 (HAL_RCC_ClockConfig) |
| `0x08007f70` | `APBPrescTable[8]` = 0,0,0,0,1,2,3,4 |
| `0x08007f90` | HSI frequency table[8] = 4 M, 8 M, 16 M, 22.12 M, 24 M, 4 M, 4 M, 4 M — indexed by `RCC_ICSCR.HSI_FS` (bits 13–15) in `fcn.080068dc` |
| `0x08007fb0` | **sqrt duty table, 100 halfwords** (`1000·√((100−i)/100)`, i = 0..99); entry "100" (`0x08008078`) belongs to the next table |
| `0x08008078` | **33 halfwords 4002 → 3300 mV — UNREFERENCED** (§3) |
| `0x080080ba` | **45 halfwords 4009 → 3000 mV — UNREFERENCED** (§3) |
| `0x08008114` | gamma1[101] (0 → 255) |
| `0x08008179` | gamma2[101] (8 → 255, floor 8) |
| `0x080081de–0x080083fc` | PLS916H channel lists (§5) |
| `0x080083fd` | 7-segment font[10] |
| `0x08008408` | battery mV table: **21 halfwords**, 3703 … 4284, **4337**; the lookup loop stops at 20 (§4) |
| `0x08008434` | HSI frequency table[5] again (4 M … 24 M) for `HAL_RCC_GetSysClockFreq` (`fcn.08004b98`) |
| `0x08008448` | `_FlashTimmingParam[8]` = pointers `0x1FFF0F1C, 0F30, 0F44, 0F58, 0F6C, 0F1C, 0F1C, 0F1C` (PY32 HAL flash-timing rows per HSI frequency, used by erase/program) |
| `0x08008468` | Keil `Region$$Table`: `{src 0x08008488, dst 0x20000000, len 0x244, __decompress1}` and `{src 0x0800849c, dst 0x20000244, len 0x864, __zero_init}` |
| `0x08008488–0x0800849b` | **compressed RW init image, 20 bytes** (§2) |
| `0x0800849c–0x0800efff` | 0xFF (27 492 bytes free) |
| `0x0800f000–0x0800f017` | config page (§6) |
| `0x0800f018–0x0800f07f` | 0x00 (programmed zeros — part of the 128-byte page write) |
| `0x0800f080–0x0800ffff` | 0xFF |

No ASCII strings anywhere (`strings -n 4` yields only instruction bytes). No USART/SPI/I2C
literals, confirming again there is no serial path.

## 2. Initial RAM image and memory map

Keil's `__decompress1` (at `0x080001b0`) uses *count − 1* semantics for both nibbles and
extension bytes; decoding the 20-byte stream gives exactly 0x244 bytes. Everything is zero except:

| Addr | Init | Live (`sram_1`) | Identity |
|---|---|---|---|
| `0x200000c0` | 8 000 000 | 48 000 000 | `SystemCoreClock` (HAL default 8 MHz, updated by `HAL_RCC_ClockConfig`) |
| `0x20000224[6]` | `08 10 20 40 80 ff` | same | **unreferenced** 6-level brightness/mask table (no literal reaches `0x20000220..0x2000022f`; the neighbouring `0x2000021c` is only ever indexed 0–3) |
| `0x2000023c` | 4 | 3 | `uwTickPrio` (HAL "invalid" sentinel `1<<__NVIC_PRIO_BITS`, set to 3 by `HAL_InitTick`) |
| `0x20000240` | 1 | 1 | `uwTickFreq` = 1 kHz |

Memory map derived from the scatter table and the highest RAM literal in code:

```
0x20000000  vector table copy (0xc0)            RW (zero-initialised in the image)
0x200000c0  RW variables                        to 0x20000244
0x20000244  ZI variables                        last code-referenced object 0x20000690
≈0x200006a8 stack (grows down)                  top = 0x20000aa8 (initial SP, Keil Stack_Size 0x400)
0x20000aa8  unused SRAM to 0x20002000           live content is power-up noise, never written
```

**Stack high-water mark (live, both SRAM dumps): 220 bytes** (`0x200009cc..0x20000aa8`); the ZI fill
below it is untouched. Total RAM footprint 2728 of 8192 bytes.

`0x20000174` (reset-cause word): `fcn.08003194` stores `RCC_CSR[31:24]` then sets RMVF. It is
**write-only** (single literal reference) and is re-run after every STOP wake, so it reads 0 live.
No reset-cause forensics are possible from this firmware.

## 3. The two unreferenced voltage curves

No word-aligned literal in the image points at `0x08008078` or `0x080080ba`, and the only user of
the preceding sqrt table (`fcn.08000a84`) indexes `tbl[100−k]` with k ≥ 1 (x ≥ 602 for any
reachable Vtarget/Vbat), so it never reads past entry 99. Both curves are **dead const data**:

| Table | Entries | Range | Shape |
|---|---|---|---|
| `0x08008078` | 33 | 4002 → 3300 mV | monotone, step ≈ 29 → 17 mV |
| `0x080080ba` | 45 | 4009 → 3000 mV | monotone, step ≈ 35 → 15 mV |

They look like battery-sag or discharge-vs-time curves ending at **3300 / 3000 mV cut-offs** — the
cut-offs of a 4.2 V product, not this 4.35 V one (this firmware refuses below 3350 and stops at
2950). Most likely inherited from a sibling product in the same source tree and kept by the linker
because the `.c` file's other const arrays are live. Evidence of a shared codebase, nothing more.

## 4. Battery table has a 21st entry

`0x08008408` holds 21 halfwords; the last is **4337 mV**, the natural next step after 4284
(+53, like 4233 → 4284 = +51). `fcn.080007d8` loops `while (i < 20)` so 4337 is never used
(it would read as 105 %). Independent corroboration that the table was built for a ≈4.35 V cell.

## 5. Channel-list correction: `0x90` is a null-channel sink, not a separator

The renderer `fcn.0800167c(bright, list, n)` writes `frame[list[i]] = bright` for an explicit
count `n`. The display dispatcher calls it with `n = 0x42 (66)` on `0x0800820e`, which spans every
`0x90` byte between `0x08008213` and `0x0800824f`. Channel **144 = `0x20000545 + 0x90 =
0x200005d5`**, one byte past the 144-byte frame, in the 3-byte padding before the DMA handle at
`0x200005d8`. Live SRAM confirms the sink is written (`0x200005d5` = `0x21` in `sram_1`, `0xff` in
`sram_2`). So the lists are padded to fixed strides with a harmless dummy channel; the
"0x90-separated lists" reading in `STATIC_ANALYSIS_NOTES.md` §8 is only a convenient view.
Likewise the "53-entry list" at `0x080081de` is three adjacent groups used with their own counts:
32 (two 7-seg numbers + ch 32/43), 16 at `0x080081fe` (ch 76-78,80,71-74,51-54,112-115), 5 at
`0x0800820e` (ch 86-88,84,85).

Brightness constants hidden as mid-table literals: `0x08008154+6` = gamma1[70] = **78** (main-screen
digit brightness, `fcn.08005b10`); `0x08008174+4` = gamma1[100] = 255; `0x08008174−0x60+i` =
gamma1[i]. All gamma1 — no third table exists.

### Display-id catalogue (`fcn.08002940`, `__ARM_common_switch8` table at `0x0800294a`, 16 cases)

| id | Action | Used for (from §5 of the static notes) |
|---|---|---|
| 0 | clear 23-ch graphic `0x0800825a` → id 6 | blank after charger removal |
| 1 | `fcn.08002828` gamma fade on the 23-ch graphic | |
| 2 | `fcn.08001524` (switch glyph + graphic sweep) then `fcn.08001c24` | switch-change animation |
| 3 | `fcn.08002828` | |
| 4 | `fcn.0800219c` full sweep over every list | boot animation |
| 5 | 23-ch graphic → 255 → id 6 | |
| 6 | hold (no-op) | steady state after any one-shot |
| 7 | `fcn.0800214c(255)` dots list full | 3–4 s timeout step |
| 8 | `fcn.080028d8(dots, 9)` fade dots | |
| 9 | `fcn.08002828` + `fcn.08001c24` | **charging** (live id) |
| 10 | clear graphic + columns(66) + group16 → id 6 | over-puff blink "off" phase |
| 11 | same lists → 255 → id 6 | over-puff blink "on" phase |
| 12 | clear group16 + columns(66) → id 6 (graphic kept) | timeout fade-out |
| 13 | `fcn.080028d8(graphic, 23)` fade graphic | |
| 14 | no-op | |
| 15 | `fcn.08002574` RGB charging fade | |

## 6. Config page: the "second copy" is a RAM-buffer leak, and the write path

`fcn.08006850(cum)` fills words 0–2 of the 128-byte RAM buffer `0x200004b0` with
`{0x55AA55AA, cum, 0x12345678}`, then: unlock → **page erase** (`TypeErase = 2 = PAGEERASE`,
1 page = 128 B at `0x0800f000`) → verify all 32 words are `0xFFFFFFFF` (`fcn.0800072c`) →
**program the whole 128-byte buffer** (`TypeProgram = 1 = PAGE`) → lock → verify readback
(`fcn.080007a8`). Any verify failure calls `Error_Handler` = `b .` → IWDG reset ≤ 3.9 s, after
which the half-erased page fails the magic test and the counter restarts at 0 (liquid shows 100 %).

`fcn.08006888` (boot) copies the three flash words into **words 3–5 of the same buffer**
(`0x200004bc..c7`). That is why `0x0800f00c` holds a second `55AA55AA / value / 12345678`: it is
simply the boot-time read-back that happened to sit in the buffer when the page was last written.
So the stored values tell a story:

| Word | Value | Meaning |
|---|---|---|
| `0x0800f004` | 4 595 048 ms | cumulative puff time at the last write |
| `0x0800f010` | 2705 ms | what flash held at the boot *of the session that did that write* |

2705 ≤ 100 000 → rejected by the `> 100000` sanity test → that session started from 0 and
accumulated 4.59 M ms (≈ 76 min coil-on, ≈ 2300 puffs) without a reset. Then one reset occurred,
and the current session booted reading 4 595 048 (accepted; live `0x20000114` matches, and live
`0x200004bc..` holds exactly those words). Words 0–2 of the live buffer are still zero → **no
puff-end write has happened since the current boot**, consistent with the charging interlock
blocking every puff in our captures.

Wear: one 128-byte page erase/program **per puff**, no wear levelling, always the same page. At the
≈ 2300 puffs so far that is harmless; a device marketed at 10 k+ puffs would meet the flash's
rated erase-cycle count on this one page (check the PY32F030 datasheet figure before relying on a
number). The counter also saturates nothing — it is a plain uint32 of ms.

## 7. Static resolution of `STATIC_ANALYSIS_NOTES.md` §14 open items

1. **IRQ13 — not real.** `0x00231000` = bits 12, 16, 17, 21 exactly (0x1000 + 0x10000 + 0x20000 +
   0x200000). Bit 13 would make it `0x00233000`. All nine `HAL_NVIC_EnableIRQ` call sites pass
   constants (12, 17, 5, 6, 7, 9, 9, 21, 16) and the function masks to 5 bits. Live and static agree.
   `fcn.08004780` (literal `0xE000E180` = ICER) is `HAL_NVIC_DisableIRQ`, not SetPriority — its
   callers disable IRQ9 at boot/puff-end and IRQ21/5/6/7 around STOP, as the notes already describe.
2. **LPTIM CFGR "reads 1" — snapshot-tool bug.** `tools/snapshot_bmp.py` had `CFGR = LPTIM+0x10,
   CR = LPTIM+0x14`; the SVD and the code (`fcn.0800473c` writes `[base+0x0c]`, the STOP loop writes
   `[base+0x10]` ENABLE/SNGSTRT and `[base+0x08]` IER) say CFGR = 0x0C, CR = 0x10, ARR = 0x18.
   The "1" was `CR.ENABLE`. Offsets fixed in the tool (this commit); re-snapshot to see PRESC = 7<<9.
9. **PWR_CR1 bits.** The STOP loop sets **bit 9 = VOS** (voltage-scaling range; the compiler
   derived the mask as `(0x40021000 << 16) >> 19`, which the notes misread as 0x800) and clears it on
   exit; `HAL_PWR_EnterSTOPMode(LowPower)` sets **bit 14 = LPR** before `SLEEPDEEP + WFI`. The
   pre-STOP RCC config `fcn.0800740c` is: `HAL_RCC_ClockConfig(SYSCLK|HCLK|PCLK ← HSISYS, latency 1)`
   then `HAL_RCC_OscConfig(HSI|LSI: HSI ON, div 1, **24 MHz** factory trim `0x1FFF0F10` | HSI_FS=4,
   LSI ON, PLL OFF)`. So the device sits at 24 MHz HSI with the PLL off, not at a "low" clock.

Still open (need hardware): items 4, 5, 7 of §14 and everything in `README.md` "Open items".
Items 3, 6, 8 are documented quirks, not questions.

## 8. Small facts worth keeping

- `fcn.08002458`: liquid % = `100 − (cum − 80000) / 27000`, clamped; quotient ≥ 100 → 0 %.
  Pod capacity therefore 2 780 000 ms; the first 80 s are "free".
- Puff-end `×0.64` for dual-coil is `(ms · 0x1A4) >> 8` = ×0.6406.
- The duty solver's loop would wrap `k` to 0xFF if `x < 100`; unreachable (x ≥ 602).
- HAL fingerprint: PY32F0xx HAL (`uwTickPrio` sentinel 4, `SystemCoreClock` 8 MHz default,
  `_FlashTimmingParam` ROM pointers, HSI_FS frequency tables) built with Keil armcc
  (`__decompress1`, `__ARM_common_switch8`, `__aeabi_uidivmod` at `0x080000f0`).
- SRAM above `0x20000aa8` is power-up noise in both dumps: the firmware never touches it, and
  nothing we loaded over SWD lives there either.

## 9. PLS916H channel partition (added same day)

Taking each ROM list with the count the code actually passes, the groups **partition all 144
channels exactly, no overlap, none missing** — the same validation that confirmed BD0053's map.

| Group | n | Channels (firmware draw order) | Role |
|---|---|---|---|
| digits + marks `0x080081de` | 32 | 0–14, 16–30, 32, 43 | display 1 (battery %) tens 0–6 / ones 8–14 / "1" 7, marker 32; display 2 (liquid %) tens 16–22 / ones 24–30 / "1" 23, marker 43 |
| group16 `0x080081fe` | 16 | 76,77,78,80,71,72,73,74,51,52,53,54,112,113,114,115 | cleared/lit with the status screen (ids 10–12) |
| group5 `0x0800820e` | 5 | 86,87,88,84,85 | status screen element |
| columns `0x08008214..4d` | 49 | 9 groups of 5 + 2 pairs: 91,92,93,81,82 / 94,96,97,106,107 / 99,100,101,119,120 / 108,109,110,124,125 / 121,122,123,65,66 / 48,49,50,56,57 / 58,59,60,139,140 / 132,133,134,137,138 / 129,130,131,67,68 / 141,142 / 117,118 | sweep animation (`fcn.08001220`), stride 6 with a `0x90` sink |
| dots `0x08008251` | 9 | 15,31,47,63,79,95,111,127,143 | every 16th channel = one "dot" per driver bank; breathing bar |
| graphic `0x0800825a` | 23 | 83,89,75,98,90,102,103,104,105,116,126,70,62,61,64,46,55,45,44,69,128,135,136 | charging / large icon (ids 0,1,5,9,13) |
| switch6 `0x080083b7` | 6 | 33–38 | switch-position glyph, pos 2 |
| switch4 `0x080083bd` | 4 | 39–42 | switch-position glyph, pos 1 |

Differences from BD0053: the two 7-seg displays sit at 0–15 / 16–31 instead of 0–15 / 40–55,
the 14-step and 12-step gauges are gone (replaced by the 9-dot bar and the 49-channel column
sweep), and the glyph set is different — so `pls916h_channels.h` does **not** transfer; a
`bd0073` header would need to be generated from the table above. Protocol, header bytes
(`5A FF 01 5A | 24 21 3D 01 83 | 5A FF 02 5B … sum8 … 5A FF 04 5D`), bit order and latch pulse are
identical, only the pins moved (PA9/PA10 → PB6/PB7).
