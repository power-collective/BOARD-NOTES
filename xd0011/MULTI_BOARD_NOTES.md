# XD0011 — what comparing multiple modules actually buys

Evidence from two modules (a third is planned). Written to answer two questions:
*do all boards share a pin map?* and *is M-of-N voting on dumps worth doing?*

## 1. Pin maps: **identical** — treat as fixed for this board type

Every **structural** GPIO register matches across both modules *and* the published
reference:

| Register | Meaning | Result |
|---|---|---|
| `PMODE` | in/out/AF/analog per pin | identical on all 4 ports |
| `POTYPE` | push-pull vs open-drain | identical |
| `SR` | slew rate | identical |
| `AFL` / `AFH` | alternate-function select | identical |

`GPIOA_PMODE = 0x69a9293c`, `GPIOB_PMODE = 0xfffe5981`, `GPIOC_PMODE = 0x0c000000`,
`GPIOF_PMODE = 0x0000f03f` on both.

The only structural-looking mismatches were two `PUPD` values on module #1
(`GPIOA 0x24004182` vs `0x24004100`, `GPIOB 0x00000015` vs `0x00000014`) — pins PA0/PA3/PB0
getting pull-downs/ups enabled **later in boot**, not a hardware difference. Module #2,
sampled at a different moment, matched the reference exactly.

> ⚠ **Sample only after the firmware has settled.** An early module-#2 snapshot at
> PC `0x080000d8` (the reset vector) showed `PMODE` all-ones and produced a whole page of
> spurious "differences" — those are **reset defaults, not a pin map**.
> `tools/gpio_settled.py` resumes until `GPIOA_PMODE == 0x69a9293c` before sampling.

**Caveat on scope:** this holds for two modules of the *same* board revision
(XD0011_NTMB_V1.2). It does **not** generalise across revisions — the separate RAZ board
(YK656-XD0007) differs enough that PA12 is a bare pad there and tied to a net here. Pin
maps are fixed *per revision*, not per MCU.

## 2. M-of-N voting on dumps: **not useful here** — reads are already deterministic

Tested directly: module #2's internal flash was dumped twice, in separate sessions with a
reconnect in between.

```
original md5: 40f6baae1b5ff0b7e33158db0e428a58
re-dump  md5: 40f6baae1b5ff0b7e33158db0e428a58
differing bytes: 0
```

**Bit-identical.** The SWD read path either works or fails loudly (the dumper retries per
4 KB segment and errors out if a segment cannot be read); it does not silently return
corrupt data. So voting across repeated dumps of the same board corrects nothing.

### Voting *across different boards* would actively corrupt

The two modules run **different firmware builds**:

```
internal flash: 28 966 of 65 536 bytes differ (44.2%)
13 differing regions, including one contiguous 0x1374-0x9091 (32 030 bytes)
```

A majority vote across boards would blend two genuinely different builds into an image
that matches neither. Cross-board differences here are **real**, not noise.

### What multi-board comparison *is* excellent for

Differencing, not voting. Two dumps reduced a 4 MB search space to **2 bytes** in a single
comparison and located the usage counter with no guessing — see `COUNTER_NOTES.md`. It
also settled the counter's byte order, which a single dump could only guess at.

| Question | Right tool |
|---|---|
| Is this dump corrupt? | re-dump and compare (reads are deterministic; a mismatch means a real fault) |
| Where is the mutable state? | **diff two boards** (`tools/diff_dumps.py`) |
| Is this pin map board-specific? | compare settled GPIO snapshots |
| Which bytes are the counter? | **diff two boards** — 2 bytes out of 4 M |

## 3. What a third module would add

Genuinely useful, for different reasons than voting:

- **A third counter value.** Two points confirmed little-endian; a third tests the model
  further, especially if its usage differs a lot. If all three share the same upper bytes
  (`05 00`), that is evidence about the counter's range or a shared production baseline.
- **Firmware build triage.** Two builds differ by 44 %. A third tells us whether builds
  cluster (two of three matching) or every unit is different — which matters for deciding
  whether "the XD0011 firmware" is even a single thing.
- **Asset-set stability.** The 3.3 MB asset region was byte-identical across two modules
  despite different firmware. A third confirms whether the asset image is truly a fixed
  shipped artifact.
- **Pin-map confidence.** Two agreeing is good; three makes it safe to stop re-checking.

**Dump order for a third board** (cheapest and most informative first):

```
tools/identify.py                                    # confirm distinct UID
tools/dump_flash.py xd0011_b3_flash.bin              # 64 KB, ~1 min
tools/gpio_settled.py snapshot_b3.json               # pin map
tools/dump_spiflash.py ext_spiflash_b3.bin --size 0x400000   # ~19 min, resumable
tools/diff_dumps.py ext_spiflash.bin ext_spiflash_b3.bin
```
