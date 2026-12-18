# XD0011 external SPI NOR — offset map

> **Update 2026-12-17 (decomp).** The per-asset index exists, in the firmware rather than the NOR:
> `{u16 w, u16 h, u32 addr}` records in rodata from `0x08007CC8`. Every asset is mapped, the region is
> contiguous up to `0x344253`, full-screen frames are 128×160, and the panel window has no offset. See
> [`decomp/tools/notes_ui.md`](decomp/tools/notes_ui.md) and [`decomp/tools/notes_lcd.md`](decomp/tools/notes_lcd.md).

Built from `ext_spiflash.bin` (4 MB, md5 `2c3e59a8672279faa78c9dac4eb71def`),
cross-checked against the MCU firmware `xd0011_flash.bin`.

**This map is structural, not a per-asset index.** See "What is not established" —
the per-image offsets could not be recovered from a single dump, and the reason is
interesting rather than a dead end.

## Top-level regions (4 KB granularity, exact)

| Range | Size | Content |
|---|---|---|
| `0x000000`–`0x009FFF` | 40 KB | **flat fill**, the single repeated halfword `0x0003` |
| `0x00A000`–`0x344FFF` | 3 308 KB | **image data** |
| `0x345000`–`0x3FEFFF` | 744 KB | erased (`0xFF`) |
| **`0x3FF000`–`0x3FFFFF`** | 4 KB | **usage-counter sector** (5 bytes used, rest erased) |

The flat-fill run ends mid-halfword-pair at `0x00A002`; the first real image data begins
there with a smooth gradient (`58 06 D0 29 F8 4A F8 6A …`).

## Pixel format: big-endian RGB565 — **established**

Determined by rendering, not assumption. Little-endian produces RGB noise; big-endian
produces coherent colour (flat blacks, saturated reds and oranges) at the same offsets.

This is corroborated by the byte histogram of a dense block at `0x300000`: the most common
values are `FF`, `00`, `E0`, `F8`, `FD`, `C0`, `60` — exactly the high-byte patterns of
saturated RGB565 colours. Only 180 of 256 byte values appear, so the data is **not**
compressed (a compressed stream would be near-flat across all 256).

No file signatures are present anywhere (no PNG/JPEG/GIF/BMP/gzip); the 15 apparent "JPEG"
hits are coincidental `FF D8 FF` byte runs inside pixel data.

## Frame geometry is **dynamic** — this is the key finding

The firmware does not use a fixed frame size. `xd0011_flash.bin` contains a
`set_window(x, y, w, h)` routine at **`0x1938`** that takes all four as arguments:

```
1938:  push {r3-r7,lr}
193a:  mov r4,r0 / mov r5,r1 / mov r6,r2 / mov r7,r3   ; x, y, w, h
1946:  subs r0,r6,#1 ... subs r0,r7,#1                 ; w-1, h-1
194e:  movs r0,#0x2a  bl ...                           ; CASET (column address set)
196e:  movs r0,#0x2b  bl ...                           ; RASET (row address set)
198e:  movs r0,#0x2c  bl ...                           ; RAMWR (write to RAM)
```

Its four callers are at `0x1AD6`, `0x30D0`, `0x65E0`, `0x661C`. Two of them compute the
transfer length immediately afterwards as **width × height × 2**:

```
65e4:  mov  r0,r4
65e6:  muls r0,r5        ; w * h
65e8:  lsls r1,r0,#1     ; * 2 bytes/px  -> byte count
```

**So assets are variable-sized sprites blitted to arbitrary screen rectangles**, not a
grid of identical full-screen frames. That is why no single row stride fits the whole
image, and it is the correct model for this board.

### Why the "128 × 320" reading was wrong

An earlier pass found a perfectly regular `0x14000`-byte period in the entropy profile
(band transitions at `0x1A8000`, `0x1BC000`, `0x1D0000`, … every `0x14000`), which factors
exactly as 128 × 320 × 2. Row-stride autocorrelation also favoured width 128 across four
regions.

**Both were misleading.** Rendering at 128 × 320 produced diagonal-sheared noise. The
`0x14000` period is real but is a property of how similar assets are grouped, not a frame
size. Once the byte order was corrected to big-endian, the width search went flat — no
width scored meaningfully better than its neighbours, which is the signature of data that
is *not* a single uniform raster.

Recorded because the statistics looked convincing and were not.

## Usage counter — `0x3FF000`

```
0x3FF000:  35 99 05 00 BB  FF FF FF ... (rest of the 4 KB sector erased)
```

| Reading | Value | Plausible? |
|---|---|---|
| big-endian (as the RAZ 1 MB notes specify) | 899 220 736 | no |
| **little-endian** | **366 901** | yes |

Same 5-byte format as the documented boards (4-byte value + `0xBB` validity tag), alone in
its own erasable sector, but **relocated to the last sector of the 4 MB part** and
**little-endian** rather than big-endian. The little-endian order is proven by the
firmware's read and write paths, and the second-module diff agrees ([COUNTER_NOTES.md:33](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/COUNTER_NOTES.md#L33)). The value is an
accumulated duration, not a puff count ([COUNTER_NOTES.md:75](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/COUNTER_NOTES.md#L75)).

## What is **not** established

- **Per-asset offsets, sizes and dimensions.** No index table was found in either the SPI
  flash or the MCU firmware:
  - Scanning the SPI image for 8-byte `(u32 offset, u16 w, u16 h)` records produced 607
    "candidates", all false positives inside pixel data.
  - Scanning the firmware for ascending runs of page-aligned u32 offsets in the valid
    range (`0x1000`–`0x345000`) found **zero** runs of 4 or more.
  - Only 29 page-aligned candidate values exist in the whole firmware.

  This suggests assets are addressed by a **computed** index (base + index × size, or via
  a routine that derives the offset) rather than a literal table. Recovering them needs
  either dynamic tracing of the flash-read calls, or decompilation of the callers at
  `0x1AD6` / `0x30D0` / `0x65E0` / `0x661C` to see how their `x/y/w/h` and source offsets
  are produced.

- **What the 40 KB flat fill at `0x000000` is for.** A single repeated `0x0003`
  (near-black in RGB565). Possibly a cleared background buffer or unused reserved space.

## The second-module dump (done, see `COUNTER_NOTES.md`)

Dumping the SPI NOR of a **second board of the same module** and differencing the two
images separates static assets from mutable state. This was done on 2026-09-21: only 2
bytes in the counter record at `0x3FF000` differ, and the byte order is settled as
little-endian. The plan, as written before the dump:

- **Identical regions** = the shipped asset set. Confirms the asset region boundary and
  gives a clean baseline.
- **Differing regions** = per-device state. Expected to isolate the counter sector at
  `0x3FF000`, and to reveal any event log or wear-levelled region not yet found.
- **Byte order settles itself:** two devices with different usage will show which
  interpretation moves sensibly. If device B reads e.g. `12 34 00 00 BB`, little-endian
  gives a small plausible count and big-endian gives hundreds of millions.

`tools/diff_dumps.py` performs this comparison.

## Tooling

```
../../venv/bin/python tools/extract_assets.py --help     # RGB565 renderer (geometry is a parameter)
../../venv/bin/python tools/diff_dumps.py A.bin B.bin    # two-module comparison
```

`extract_assets.py` takes `--width/--height/--base/--stride/--byteswap` precisely because
the geometry is *not* fixed; it is a tool for testing a hypothesis, not a finished
extractor. Use `--byteswap` for the correct big-endian interpretation.
