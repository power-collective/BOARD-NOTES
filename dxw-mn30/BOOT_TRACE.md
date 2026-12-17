# Reconstructing the SDK-protected 6 KB by single-step inference

The first 6 KB (`0x08000000`–`0x080017FF`) **cannot be read** — a data load from
it HardFaults (see `SDK_PROTECTION.md`). But the core *executes* it, so the
instructions can be inferred from register deltas while single-stepping.

## Why single-stepping dodges the sleep problem

The board sleeps within seconds of free-running, which made every
catch-the-window attempt unreliable. Stepping never resumes the core, so it can
never reach its `WFI`/sleep path.

**Measured: 24,161 steps in 60 s, 0 errors, ~403 steps/s, no resume.** The
target stayed alive the whole time. Sleep is a non-issue for this method.

## Catching boot from instruction zero

`reset()` + `halt()` races. The reliable path is BMP's vector catch:

```
monitor vector_catch enable reset hard
```

then reset. The core halts at the reset vector before executing anything.

**Post-reset PC = `0x080000D8`** — recovered without reading the vector table.

## The IWDG is the real blocker — and DBGMCU cannot stop it

The first long trace looked like it was stuck in a `.bss` loop: 20,000 steps,
`prot-PCs` frozen at 37. It was not a loop. **The core was being reset 240
times, roughly every 57 steps**, from whatever address it happened to be at.

Cause: the IWDG is LSI-clocked and runs in real time, while single-stepping is
thousands of times slower than real execution. Config read live:
`PR=3` (LSI/32), `RLR=0xBB8`, `WINR=0xFFF`.

**DBGMCU cannot freeze the watchdog on this part.** In this 2026-09 run `CR`,
`APBFZ1` and `APBFZ2` all read `0x00000000`, and still read `0x00000000` after
writing `0xFFFFFFFF`. The 2026-12 live checks found why the writes did not stick:
the DBGMCU block is clocked by `RCC APBENR1.DBGEN`. With `DBGEN` set,
`APBFZ1.DBG_IWDG_STOP` does read back 1, **but the IWDG still keeps running while
the core is halted** (possibly the freeze must be set before the IWDG is started;
not tested). So either way the watchdog cannot be frozen from the debugger
([`live/LIVE_CHECKS.md`](live/LIVE_CHECKS.md), "Method notes"). (This matches
the xd0022 note ([`xd0022/UNIT0_2026-07.md`](../xd0022/UNIT0_2026-07.md)) for the PY32F030 class.)

### Fix: kick the dog from the host

Write `0xAAAA` to `IWDG_KR` (`0x40003000`) every few steps from the debugger.
`tools/trace_boot.py` does this every `kick_every` steps (default 8; 4 used in
practice).

Effect, same binary, same rig:

| | protected PCs | resets |
|---|---|---|
| no kick, 20,000 steps | 37 (frozen) | 240 |
| kick every 4, 6,000 steps | **200**, `0x080000C0`–`0x080017CC` | **0** |

The tracer also detects re-entry to the reset vector and aborts with
`watchdog_reset_loop` rather than silently spinning.

## Tools

- `tools/trace_boot.py` — arms vector catch, resets, single-steps, logs full
  register state per step as JSONL. Follows calls out into readable flash and
  back; stops on HardFault (`0x080024AE`) or step cap.
- `tools/infer_insns.py` — turns consecutive register deltas into inferred
  instructions with a confidence label.

## Result of the full traced run

25,620 steps, **1 reset-vector visit** (i.e. the watchdog kick held for the
entire run), stopped when execution settled into the steady-state main loop
cycling `0x080013F2`–`0x080016D8`.

| | |
|---|---|
| distinct protected PCs reached | **927 of 3072 halfword slots — 30.2%** |
| span | `0x080000C0` .. `0x080017CC` |
| contiguous runs | 84 (largest `0x08001520`–`0x080015F4`, 107 halfwords) |
| inference confidence | 96 certain · 525 likely · **306 unknown** |

Artifacts: `boot_trace.jsonl.gz` (raw per-step register state),
`inferred_insns.txt` (per-PC inference).

### Why only 30%

A reset-to-idle trace only reaches code that **actually executes on this boot**.
The remaining 70% is error paths, other button/draw branches, and routines
reached only from states this run never entered. Raising coverage means driving
the board into those states (press during boot, fault injection, different
charge state), not tracing longer — the run had already plateaued.

### Calls out of the protected region

Only **10 distinct** call targets from protected code into readable flash, e.g.
`0x0800207C`, `0x080018AC`, `0x080020CC`. These are exact (LR is observed), so
the boundary between the hidden bootloader and the visible application is
well-defined and small.

## What the first 37 protected PCs are

Decoded from a 12,500-step trace. This is the **C runtime startup**:

| Range | Role |
|---|---|
| `0x080000C0`–`0x080000DE` | entry: set SP from literal (`0x200006D0`), call init, jump to app via `0x08003D0C` |
| `0x08000190`–`0x080001A6` | outer loop over a table at `0x08005A5C`, with `r1 = 0x20000000` — the **`.data` copy / `.bss` zero** loop |
| `0x080001B4`–`0x080001E4` | inner copy loop — where ~215 iterations are spent |

Confidence on that first pass: 8 certain, 23 likely, 6 unknown.

**Certain** results are the control-flow ones, where the delta is unambiguous:
`0x080000C4` is `bl → 0x08000190` (LR = `0x080000C9`), `0x080000DE` is
`b → 0x080000C0`, `0x080001E4` is `b → 0x080001DE`.

## Limits of the method — read this before trusting the output

The decoder in `infer_insns.py` is a **first-pass heuristic, not a Thumb
solver**. Known bad labels in the current output:

- `0x080001B4` "ldr sp,[pc,…]" — almost certainly a `pop`/`ldmia`, not a
  literal load; SP changing is what gave it away as a load.
- `0x080001BC` "write r3 = 0x10000000" — a shift result (`lsls`), not a load.
- Every "movs rN, #k" is a guess from a small new value; `adds`/`subs`/`ands`
  with the same result are indistinguishable without flag analysis.
- "unknown" rows are instructions with no architectural register write —
  `cmp`, `tst`, `nop`, and any store. **Stores are invisible to this method**
  unless the written memory is also sampled.

What is genuinely recoverable: control flow (exact), literal-pool constants
(exact, since the loaded value is observed), and the general shape of each
routine. What is not: byte-exact encodings. **This yields a functional
reconstruction, not a flashable image.**

## Free vectors, without reading the table

Provoking an exception and reading where PC lands recovers that vector
directly. Already obtained:

| Vector | Address | How |
|---|---|---|
| **Reset** | `0x080000D8` | vector catch on reset |
| **HardFault** | `0x080024AE` | faulting load from the protected region |

`0x080024AE` disassembles (in readable flash) to `nop; b .` — an infinite loop,
which is why PC stuck there across every step after a fault.

## Cost

~400 steps/s. The `.bss`/`.data` init loop alone burns thousands of steps on 37
addresses, so wall-clock is dominated by loop iterations, not by region size.
Coverage grows only when execution reaches *new* addresses.
