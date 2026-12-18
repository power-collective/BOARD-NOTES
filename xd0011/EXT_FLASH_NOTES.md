# XD0011 external SPI NOR — dump and analysis

> **Update 2026-12-17 (decomp).** The firmware uses only commands `03 02 20 06 05`: no JEDEC read and no
> deep power-down. The only program/erase user is the usage record, so there is no event log to find.
> Full-screen frames are 128×160 (`0xA000` bytes). See [`decomp/tools/notes_lcd.md`](decomp/tools/notes_lcd.md).

Dumped **2026-09-21** over SWD using an on-target shellcode reader
(`tools/spiflash/spiflash_n32.c`, ported to N32G031). Full 4 MB captured.

| Item | Value |
|---|---|
| Dump | `ext_spiflash.bin` |
| Size | **4 194 304 bytes (4.00 MB)** |
| md5 | `2c3e59a8672279faa78c9dac4eb71def` |
| Non-trivial bytes | 2 836 313 (67.6 %) |
| Backup | `backups/ext_spiflash.20260921.bin` |

## ⚠ The chip is not what the documentation says

| Source | JEDEC ID | Manufacturer | Size |
|---|---|---|---|
| XD0011 reference doc | `C4 60 14` | Giantech GT25Q80A | 1 MB |
| Other RAZ board (`n32g031-tools`) | `C8 40 14` | GigaDevice GD25Q80 | 1 MB |
| **This board, measured** | **`85 60 16`** | **Puya (0x85)** | **4 MB** |

Read repeatedly on fresh connections, always `85 60 16`. Capacity byte `0x16` → 2^22 = 4 MB.

**Independently verified by an address-wrap test**, not trusted from the ID alone. A 1 MB
part ignores address bit 20, so 0x100000 would alias to 0x000000. It does not:

```
0x000000  00 03 00 03 00 03 00 03 ...
0x100000  00 00 F9 1B F9 1B F9 1B ...   <- different
0x200000  BA 41 BA 40 B2 20 B1 E0 ...   <- real data, beyond any 1MB part
0x3F0000  FF FF FF FF ...
```

So this board carries **4× the documented storage**. Worth feeding upstream to the
winner10920 docs, which list the GT25Q80A.

## Layout

| Region | Size | Contents |
|---|---|---|
| `0x000000`–`0x344FFF` | 3 348 KB | data (display assets — see below) |
| `0x345000`–`0x3FEFFF` | ~744 KB | erased (`0xFF`) |
| **`0x3FF000`** | 4 KB sector | **usage counter record** (5 bytes used) |

Entropy climbs across the data region — 1.00 bits/byte at the start, rising to ~6.1 by
0x280000 — consistent with simple graphics early (flat colour, long runs) and denser
imagery later. Sampling 0x6400-byte windows (the 80×160 RGB565 frame size used by this
family) as 16-bit words gives 11–13 % unique values around 0x200000–0x300000, which is
what real image data looks like. The region near 0x000000 is a single repeating word
(`00 03`), i.e. a flat fill.

## Usage counter — same format, different address and byte order

The RAZ notes place a puff counter at **`0xF8000`**, 4-byte big-endian count plus a
`0xBB` validity tag. On this board the record is a usage accumulator, not a puff count
(see below), and:

- **`0xF8000` holds no such record** — it contains ordinary image data
  (`4A 69 CE 59 F7 9E 18 C3 …`), and the byte at +4 is `0xF7`, not `0xBB`.
- The record is instead at **`0x3FF000`**, the **last 4 KB sector** of the 4 MB part:

```
0x3FF000:  35 99 05 00 BB  FF FF FF ... (rest of sector erased)
```

| Interpretation | Value | Plausible? |
|---|---|---|
| big-endian (as the RAZ notes specify) | 899 220 736 | no |
| **little-endian** | **366 901** | **yes** |

**Little-endian is proven by the firmware**, not only by plausibility: the write path stores
the low byte first and the read path rebuilds the value with byte 0 as the least-significant
byte ([COUNTER_NOTES.md:45](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/COUNTER_NOTES.md#L45)). **It is not a puff count:** the firmware adds a variable 16-bit amount per event,
not 1, so the value accumulates a duration, probably coil-on time; the unit is not confirmed
([COUNTER_NOTES.md:79](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/COUNTER_NOTES.md#L79)).

So the format carries over — 4-byte count + `0xBB` tag, alone in its own erasable sector —
but **the address moved to the top of the larger chip and the byte order is
little-endian here.** Placing it in the last sector is the same design idea (a dedicated
sector so the counter can be erased without touching assets), just relocated for the
4 MB part.

> Caution: an earlier pass "found" 18 candidate records by scanning for any `0xBB` byte
> followed by a plausible integer. Those were coincidental patterns inside image data, all
> reporting the same value (196611 = `0x00030003`, i.e. the flat-fill pattern). The
> `0x3FF000` record is the real one: it sits alone in an otherwise-erased sector, which is
> what the firmware's erase-then-reprogram cycle produces.

## Not yet done

- [ ] **Extract the images.** The family stores raw RGB565 frames; the RAZ readme has a
      full offset/size table for the 1 MB layout that will not map directly onto 4 MB.
      Needs its own offset map built from this dump.
- [ ] **Confirm the counter's unit by changing it.** Fire the device for a known time,
      re-dump `0x3FF000` (or watch RAM `0x20000134`), and compare the delta with the time.
      The byte order is already settled by the firmware ([COUNTER_NOTES.md:45](https://github.com/power-collective/BOARD-NOTES/blob/main/xd0011/COUNTER_NOTES.md#L45)).
      (Read-only so far; nothing on this chip has been written.)
- [ ] **Find the event log.** The RAZ notes describe a wear-levelled 128-byte-page log at
      `page_index << 7`. Not yet located here.
- [ ] Identify the exact Puya part from `85 60 16`.

## Tooling

```
../../venv/bin/python tools/dump_spiflash.py --jedec               # ID only (safe check)
../../venv/bin/python tools/dump_spiflash.py out.bin --size 0x400000
../../venv/bin/python tools/dump_spiflash.py out.bin --size 0x400000 --resume
```

Reads at ~3.6 KB/s, so a full 4 MB takes about 19 minutes across several sessions.
Checkpoints to disk every 32 KB and `--resume` continues from a partial file, because the
board sleeps and the link drops repeatedly during a long dump.

### Two bugs worth remembering

1. **RAM collision with the live firmware stack.** The first driver put its config block
   and destination buffer at `0x20001600`/`0x20001700`. The firmware's initial SP is
   **`0x200019b8`**, so those addresses are *inside the running stack*. Small reads
   survived by luck; the first 1 KB chunk corrupted the stack and the shellcode died,
   showing up as "FAILED at 0x000000". Moved to `0x20001100`/`0x20001200`, below the
   shellcode's end and well clear of SP. **Check SP before choosing scratch RAM.**
2. **Breakpoint re-catch across runs.** The shellcode ends in an infinite `bkpt` loop.
   Resuming repeatedly left the core parked on that breakpoint and subsequent launches
   silently failed. The driver now re-stores and verifies the image each run and moves the
   PC off the breakpoint after reading results.

### Operational

The stock firmware gates SWD a second or two after boot, so the board must be physically
woken (puff sensor or charger) with the tool already retrying. It re-sleeps during long
dumps; the reconnect path handles that, but expect to wake it a few times.

`SPI2_CTRL1` was observed both live (`0x034F`, SPE=1) and idle (`0x0000`) at launch — the
shellcode sets SPE itself, so the bus does **not** need to be caught mid-access. The
"wait for SPI2" logic in the driver is therefore belt-and-braces, not a requirement.
