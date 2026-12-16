# DXW-MN30: live checks on the board (2026-12-08)

These checks were done with the Black Magic Probe (enumerated this time as `/dev/cu.usbmodem11101`;
the 2026-09 tools used `/dev/cu.usbmodem1101`, the name depends on the USB port and hub) and an IPEVO Ziggi-HD
webcam above the LED side of the board. Scripts are in `../tools/hw/`, results in this folder.

**Ground rules.** Flash was not written or erased. Nothing below `0x08001800` was read. The coil gates
PA1, PA3 and PA6 were checked to be off before every halt.

## Results

| Question | Answer | Evidence |
|---|---|---|
| TIM1 rate (the firmware tick T) | **10 kHz exactly** | SYSCLK = HSI at 24 MHz (ICSCR HSI_FS = 4, CFGR = 0). TIM1 PSC = 23, ARR = 99 |
| Other timers | TIM14: 30 µs period (PSC 23, ARR 29). SysTick: 1 ms (LOAD 23999). LPTIM1: ARR 256 | Register reads |
| Flash wait states | 0 (FLASH_ACR = 0) | The WS2812 cycle model (1-cycle IOPORT, 0 WS) holds |
| WS2812 byte order | **GRB (WS2812B)**. Code 1 green, 2 red, 3 yellow, 4 blue, 5 cyan, 6 magenta, 7 pink/violet | `rgb_grid.jpg` |
| WS2812 palette `0x20000157` | `02 04 01 06 03 05 07`: the sweep goes red, blue, green, magenta, yellow, cyan, pink. The level-bar colour `palette[5]` is **5 = cyan** | RAM read |
| WS2812 chain order | Top row, left to right, is LEDs 0–3. Bottom row, left to right, is LEDs 4–7. LED k sits above LED k+4 | `rgb_grid.jpg`, frame `idx`. LEDs 2, 3, 6 and 7 were seen; LEDs 0, 1, 4 and 5 are inferred, because the white block's glare covers them |
| PB0 | **Active-low LED power switch.** Low powers the WS2812 chain **and an 11-LED white block** at the left edge. That block lights whenever PB0 is low, whatever the colour codes are. No firmware code addresses it | `rgb_grid.jpg`: `c0` (all codes 0, block lit), `c7_pb0hi` (dark) and `c7_pb0lo` (lit again) |
| Charlieplex | **68 LEDs confirmed, one per used pair.** The 4 unused pairs (PA8 → PB8/PB5/PB4/PB3) light no LED of their own; two of them show only series sneak paths | `led_map.png`, `led_map.json`, `cp_sheet.jpg` |
| Static sets (2026-12-09) | The 16- and 20-LED static sets (`tools/hw/static.py`) light as predicted, at full drive, with the CPU halted. Brightness per LED **could not be measured**: one LED alone saturates even behind a diffuser, and the webcam's auto-exposure keeps the total excess light about the same (460k / 506k / 482k units for 1 / 16 / 20 LEDs) | `static_sets/` |
| The ".data font" | The bytes `3f 06 5b 4f 66 6d 7d 07 7f 6f` are at `0x20000163` in live RAM. They are initialised data, and the code does not use them | RAM read |

## Physical layout of the charlieplexed LEDs

See `led_map.png`. Each functional group is its own cluster on the board:

| Group | Where on the board |
|---|---|
| Coil A (PA6) | The large right-hand arc: icon `17a` is the 7 LEDs on the white arc, the bar `17b` is the 5 LEDs inside it, and `17c` is the 3 LEDs in the white oval |
| Coil B (PA3) | The lower middle fan: `17d` ×5, bar `17e` ×5, `17f` ×2 |
| Coil C (PA1) | The upper middle fan: `182` ×5, bar `183` ×5, `184` ×2 |
| Battery | The two central arcs: `177` ×5, bar `178` ×5, `179` ×3 |
| Selectors | The column of 8 small LEDs: `186` (selector B, set by `0x7F5`) is the top 4, `181` (selector A, set by `0x7F4`) the bottom 4. The two 2×2 blocks beside the column are the fixed `185` (upper) and `180` (lower) |

`led_map.json` gives the anode, cathode, RAM bit and pixel position of each LED, in the camera frame
of `cps/`.

## Method notes, and traps found on the way

- **IWDG keeps running while the CPU is halted.** Setting `DBGMCU APBFZ1.DBG_IWDG_STOP` did not stop
  it. Without `RCC APBENR1.DBGEN` the DBGMCU registers read 0 and ignore writes (what `../BOOT_TRACE.md`
  saw in 2026-09); with `DBGEN` set the bit reads back as 1, and the IWDG still runs. Perhaps the
  freeze must be set before the IWDG starts (not tested). Feed `IWDG_KR = 0xAAAA` at least every 2.9 s for the whole halt.
  `tools/hw/weak.py:Board.wait()` does this.
  - **Symptom of a missed feed.** The chip resets while halted. The probe has DEMCR.VC_CORERESET set,
    so the core then stops at the reset handler (PC = `0x080000D8`). IOPENR reads 0, all GPIO return
    to analog, and pin writes do nothing.
  - **Never restore saved CPU registers after such a reset.** That resumes the main loop on a chip
    with its clocks off, which leaves it inert until the next reset. `tools/hw/rgb2.py` checks a RAM
    canary and IOPENR before it restores anything.
  - **Settings are lost.** A watchdog reset is a cold boot: the warm block returns to its defaults
    (coil A only, levels 0, per-coil values 100).
- **A halted CPU freezes the charlieplex scan** on whatever row it was on. A row left lit by the
  WS2812 transmit's mid-frame scan step therefore stays lit.
- **Full pin drive blooms the whole frame** behind the diffuser. Driving the anode as an *input with
  pull-up* and the cathode as output low gives a dim, point-like LED that the camera can locate
  (`weak.py`, `cpsnap.py`). The PB8 pull-up was too weak to see, so that anode was mapped at full
  drive, using the centroid of the saturated core.
- **Calling a firmware routine while halted.** `rgb2.py` calls `leds_tx_frame`:
  1. mask the NVIC and the SysTick interrupt;
  2. set LR to a `b .` at the unused RAM address `0x200007E0`;
  3. set PC to `0x0800305C`, resume, halt, and check that PC is at the trap;
  4. restore everything afterwards.
- **The camera.** ffmpeg's avfoundation device indices changed between calls; one frame was taken by
  mistake from the built-in camera and deleted. `snap.sh` selects the camera by name, uses the
  1600×1200 mode only that camera has, and rejects any frame of another size.

## Observed state before the checks

The first read, before anything was changed, showed:
- **warm block:** levels B and C = 2 and 2, per-coil values 0 / 71 / 11 (`0x7F6..0x7F8`), coil mask 7,
  no faults;
- **inputs:** PF1 high, PF2 released, PF3 low;
- **supply:** Vdd ≈ 3842 mV (from `0xD8`).

The watchdog resets during testing returned the warm block to its cold defaults. Per-coil values that
go 100 → 0 support the idea that they count something down, such as coil life.
