# XD0011 usage counter — resolved by two-module comparison

> **Update 2026-12-17 (decomp).** The unit is settled: heater-on time in 10.08 ms ticks, ×1.67 for BOOST
> (dual-coil) puffs, so module #1's 366 901 is about 61.6 minutes of firing. The "+8" accumulator is `ram_148`,
> the single-coil rotation subtotal (RAM only). See [`decomp/tools/notes_fire.md`](decomp/tools/notes_fire.md)
> and the [README](README.md#firmware-from-the-decomp-2026-12-17).

Two complete 4 MB SPI NOR dumps from different physical modules, differenced, then
confirmed against the firmware that reads and writes the record.

## The diff: 2 bytes out of 4 MB

| Module | UID | SPI dump md5 | Internal fw md5 |
|---|---|---|---|
| #1 | `30110636 30303439 7a390f36` | `2c3e59a8672279faa78c9dac4eb71def` | `bffb2feb83ebc26e26c2f6915e90c67c` |
| #2 | `31110636 38323730 7c520d33` | `12a33491b1504691890eaf5f69e0577c` | `40f6baae1b5ff0b7e33158db0e428a58` |

```
0x000000-0x3FEFFF   4092 KB   IDENTICAL
0x3FF000-0x3FFFFF      4 KB   DIFFERS  (2 bytes)
```

**The entire 3.3 MB asset region is byte-identical between the two modules.** Only the
counter record differs, and only in its low two bytes:

```
#1  0x3FF000:  35 99 05 00 BB
#2  0x3FF000:  CE 93 05 00 BB
```

This also independently confirms the asset-region boundary from `OFFSET_MAP.md`: the data
ends at `0x344FFF` and everything up to `0x3FEFFF` is erased on both devices.

> Note the two modules run **different firmware builds** (different internal-flash md5,
> different initial SP: `0x200019b8` vs `0x200019d0`) yet share a byte-identical asset
> image. Asset set and firmware revision are versioned independently.

## Byte order: little-endian — **proven twice**

| Reading | #1 | #2 | Verdict |
|---|---|---|---|
| big-endian (as the RAZ 1 MB notes specify) | 899 220 736 | 3 465 741 568 | implausible; delta 2.57 billion |
| **little-endian** | **366 901** | **365 518** | two similar values, delta 1 383 |

The upper two bytes are identical on both devices (`05 00` → `0x0005`); only the low 16
bits differ. That is exactly what two similarly-used devices should look like.

**Confirmed directly in the firmware**, so this is not just inference from plausibility.

### Write path — `0x5160`

```
5160:  ldr  r0,[r0,#0x24]      ; the counter, RAM 0x20000134
5162:  uxtb r1,r0              ; byte 0 = bits  0.. 7   <- LOW byte first
5166:  strb r1,[r0,#0]
516a:  ...  >>8  -> strb [r0,#1]   ; byte 1 = bits  8..15
517a:  ...  >>16 -> strb [r0,#2]   ; byte 2 = bits 16..23
518a:  lsrs r1,r0,#24 -> strb [r0,#3] ; byte 3 = bits 24..31
5192:  movs r1,#0xBB
5194:  strb r1,[r0,#4]         ; validity tag
519c:  movs r2,#5              ; length 5
51a2:  bl   0x73bc             ; -> flash write
```

### Read path — `0x4630`

```
4636:  ldrb r0,[sp,#4]
4638:  cmp  r0,#0xBB           ; tag check
463a:  bne  0x4672             ; -> store 0 if invalid
463e:  ldrb r0,[sp,#3]         ; assemble from the TOP byte down,
4648:  lsls r1,r0,#8           ; shifting left 8 each step:
464c:  ldrb r0,[sp,#2]  orrs   ; byte3<<24 | byte2<<16 | byte1<<8 | byte0
465a:  ldrb r0,[sp,#1]  orrs
4668:  ldrb r1,[sp,#0]  orrs
```

Both agree: **byte 0 is the least-significant byte**. Little-endian.

## It is NOT a puff count — it accumulates a *duration*

366 901 is far too high to be puffs on a disposable. The firmware settles it.

The counter is incremented at **`0x781E`**:

```
781e:  ldr  r0,[r0,#0x24]      ; current counter
7820:  ldrh r1,[r1,#6]         ; a 16-bit value from the device struct
7822:  adds r0,r0,r1           ; += that value   <- NOT "+= 1"
7826:  str  r0,[r1,#0x24]      ; write back
7828:  ldrh r0,[r0,#8]         ; a second accumulator at +8
782e:  adds r0,r0,r1           ; += the same value
7832:  strh r0,[r1,#8]
```

**It adds a variable 16-bit quantity, not a constant 1.** So the record accumulates
something measured per-event — almost certainly coil-on time — with a second, narrower
accumulator at `+8` tracking the same quantity (plausibly a session or per-cartridge
subtotal that resets).

Plausible unit, if the increment is milliseconds of coil-on time:

| Interpretation | #1 = 366 901 |
|---|---|
| 0.1 s ticks | 10.2 hours of coil-on time |
| milliseconds | 6.1 minutes |
| puffs at ~2 s each | 204 hours (implausible) |

The 0.1 s reading gives the most sensible lifetime figure for a disposable. **Not yet
confirmed** — see below.

## RAM location

The live counter is a field in a device struct at **`0x20000110`**, offset `+0x24`, i.e.
**RAM `0x20000134`**. The same literal appears 53 times across the firmware, so that
struct is the main device-state block. A second 16-bit accumulator sits at `+8` of a
different struct (literal at `0x7874`).

## Still open

- [ ] **Confirm the unit.** Watch RAM `0x20000134` and the `+6` increment value across a
      real fire event: halt, read, fire for a known duration, re-read. The delta against
      wall-clock time gives the unit directly. (Requires a live fire under debug — do it
      with the cartridge removed.)
- [ ] **What the `+8` 16-bit accumulator is.** Same increment, narrower field — a
      resettable subtotal?
- [ ] Whether the counter gates anything. The RAZ notes tested three 1 MB boards and found
      the counter is display/telemetry only, **not** a fire lockout. Unverified here.

## Method note

The two-module diff was decisive and cheap: it reduced a 4 MB search space to 2 bytes in
one comparison, located the record without any guessing, and settled the byte order that a
single dump could only guess at. An earlier single-dump attempt to find counter records by
scanning for `0xBB` tags produced 18 false positives inside image data.

**For any future "where is the mutable state" question on these boards: dump two devices
and diff them.** `tools/diff_dumps.py`.
