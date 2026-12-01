# SDK read protection on DXW-MN30 — what it blocks (tested 2026-09-22)

`FLASH_SDKR = 0x00000200` → `SDK_STRT=0`, `SDK_END=2` (field layout from
`upstream/py32f030xx.svd`). Protected region: **flash pages 0–2 =
`0x08000000`–`0x080017FF`, 6 KB**.

## The debugger sees zeros

`dump_memory(0x08000000, 64)` returns 64/64 zero bytes, while `0x08001800`
onward reads real content. This is what made the 2025 analysis mis-set the
load base (see README "Corrections").

## The CORE IS ALSO BLOCKED — a read raises a HardFault

Tested by placing a 3-instruction probe in RAM and single-stepping it:

```
ldrb r5, [r1, r4]      ; r1 = source, r4 = 0
bkpt
```

| `r1` | region | result |
|---|---|---|
| `0x08000000` | **protected** | **PC → `0x080024AE`**, `r5` unchanged (`0xEEEEEEEE`) |
| `0x08001800` | unprotected flash | PC advances, `r5 = 0x48` ✓ |
| `0x20000000` | SRAM | PC advances, `r5 = 0xD0` ✓ |

The two control reads succeed with the identical instruction, so the probe is
sound and only the protected access diverts. `xpsr = 0x61000003` → IPSR = 3 =
**HardFault**; `0x080024AE` is the HardFault handler.

**Conclusion: SDK protection is enforced against the CPU itself, not merely the
debug port. No on-target shellcode can read those 6 KB.** The read-back
approach is ruled out — not "returns zeros", but "faults".

## Consequences

- The vector table is **unrecoverable by any read**. It lives in the protected
  region and nothing can fetch it as data.
- Reconstruction must be **inferential** (single-step the boot path and read
  register deltas), or by **provoking interrupts** and observing where PC lands
  — the HardFault vector is already known this way: **`0x080024AE`**.
- The core *executes* from the region fine — normal operation runs from it
  every boot. Only **data reads** fault. The distinction is instruction fetch
  vs. load.
- The handler at `0x080024AE` is in **readable** flash (above `0x08001800`) and
  disassembles to `nop; b .` — an infinite loop. That is why PC stuck there on
  every step after the faulting load, and why the earlier runs reported
  "stepped 1040 instructions" while getting nowhere.

## First vector recovered for free

The HardFault handler entry is **`0x080024AE`**, obtained by causing a fault
rather than by reading the vector table. The same trick generalises: provoke a
given exception and read the resulting PC to recover that vector.

## RAM map (measured, same session)

Writable SRAM is **`0x20000000`–`0x200007FF` (2 KB)**; every write at or above
`0x20000800` reads back as zero. SP observed `0x20000688`–`0x200006B8`, so
usable scratch above the stack is only ~0x140 bytes. Earlier attempts using
`0x20000B00` failed for this reason, not because of protection.
