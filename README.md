# BOARD-NOTES

Reverse-engineering notes for disposable-vape PCBs: identification, protection, firmware dumps,
pin maps, protocols, and for several boards a **rebuildable firmware source** (`decomp/`): the stock
image as GNU assembly that rebuilds byte-identical, with every application function ported to C
and checked against stock by emulator equivalence. Most boards use Puya PY32 parts; xd0011 and
raz-xd0007 use the Nations N32G031, lostbar a Cmsemicon CMS32L032.

Each board folder's `README.md` starts with an **At a glance** table and a **Documents** list, and
ends with a **Corrections log**. Facts that come from code link to the source file and line.

- [Photo to-do list](PHOTOS.md): which photos each board still needs.
- [REVERSE_ENGINEERING.md](REVERSE_ENGINEERING.md): the PCB tracing method (sanding, scanning, layering).
- [datasheets/](datasheets/): component datasheets.

## Boards

| Board | PCB marking | Sold as | MCU | Firmware |
|---|---|---|---|---|
| [bd0085](bd0085/) | BD0085_MB_V0.4 (20250811) | Geekbar Pulse 2 | PY32F030x8, 48 MHz | dumped; **decomp**, 113 functions in C |
| [bd0084](bd0084/) | BD0084 V0.3 | unknown | PY32F030x8, 48 MHz | dumped; **decomp**, 107 functions in C |
| [bd0073](bd0073/) | BD0073_MB_V0.3 (20251121) | unknown (Pulse-X class) | PY32F030x8, 48 MHz | dumped; static notes, live snapshots |
| [bd0053](bd0053/) | bd0053_v05 | Geekbar "Galaxy" / "Pulse X"-type | PY32F030, 48 MHz | dumped; **decomp**, 100 functions in C |
| [bd0099](bd0099/) | BD0099 | Geekbar pod for a "fogger" base | PY32F030x8 | dumped; **decomp** (app), 57 functions in C |
| [xf0013mb](xf0013mb/) | XF0013MB | unknown (pod on a dock) | PY32F030x8 | dumped; **decomp** (app), 77 functions in C |
| [xd0022](xd0022/) | XD0022_MB_V0.6 (20241115) | unknown | PY32F030x8-class, 48 MHz | dumped; **decomp**, 218 functions in C |
| [geekbar-clio](geekbar-clio/) | not recorded (MCU F030EK48) | Geekbar Clio Platinum (battery pod) | PY32F030x8-class, 48 MHz | dumped; **decomp**, 102 functions in C |
| [dxw-mn30](dxw-mn30/) | DXW-MN30 B V1.3 (20250307) | unknown | PY32F030x8-class, 24 MHz | first 6 KB SDK-protected; **decomp** of the readable region, 92 functions in C |
| [raz-xd0007](raz-xd0007/) | YK656-XD0007-A-V2.0 | RAZ TN9000 / KRAZE | Nations N32G031, 48 MHz | 3 builds dumped; **decomp**, 184 functions in C |
| [xd0011](xd0011/) | XD0011_NTMB_V1.1 (V1.1 confirmed on one board) | RAZ / KRAZE | Nations N32G031, 48 MHz | 3 boards dumped (+ 4 MB SPI NOR); **decomp**, 203 functions in C |
| [lostbar](lostbar/) | SEMSE42-BM3131-V13 | LOST BAR | Cmsemicon CMS32L032, 64 MHz | dumped; static notes |
| [alpha-led-m](alpha-led-m/) | alpha-LED-M-V0.2 (250820) | unknown | PY32F002B / C641, 24 MHz | dumped; static notes, bench pin tests |
| [zsw-99152](zsw-99152/) | ZSW 99152_V1.43 (20250830) | unknown | PY32C642-family (sanded off) | dumped (2 units); static notes |
| [sky-v1.4](sky-v1.4/) | sky-v1.4 (2025/08/26) | unknown | PY32F002B / C641 | **SDK-protected, not dumpable**; live notes |
| [bd0027](bd0027/) | bd0027-usb_v1.5 (2023-0925) | unknown | PY32F030K2 | schematic + notes; dumps in the parent workspace |
| [bd0069](bd0069/) | bd0069_mb_v0.5 (20241210) | unknown | PY32Fxxx | not dumped; live GPIO/ADC notes |
| [xl577](xl577/) | XL577 | NORTH BAR | PY32F002Bx | SDK-protected; not dumped |

## Highlights

- **bd0085 / bd0084 / bd0073 / bd0053** are one vendor code base across Geekbar generations: a
  PLS916H 144-channel LED driver ([bd0053 protocol](bd0053/bd0053_v05_led_control.md)), dual
  constant-power heaters, LiHV battery tables. bd0084 swaps the LED driver for a charlieplexed
  7-segment panel and two soft-PWM RGB LEDs.
- **bd0099** talks to its base over a one-wire pulse-width link that can also trigger a firmware
  update: [PROTOCOL.md](bd0099/PROTOCOL.md). **xf0013mb** uses a half-duplex UART dock link
  ([PROTOCOL.md](xf0013mb/PROTOCOL.md)).
- **geekbar-clio** and **xd0022** stream every graphic from a 2 MB SPI NOR straight into the TFT by
  DMA; xd0022 supports three panel controllers and has a usage counter that empties its on-screen
  juice gauge.
- **dxw-mn30** and **sky-v1.4** use Puya SDK protection, which makes protected flash unreadable even
  to the CPU; dxw-mn30's hidden 6 KB was partly reconstructed by single-step tracing.

## Conventions

- `decomp/` projects: `make verify` rebuilds the stock image byte-identical; `make` builds the C
  version; `tools/runall.sh` runs the equivalence tests (needs `unicorn` and `capstone`). Nothing
  built from them has been run on hardware unless the board's notes say so.
- Notes that mention `RE_METHODOLOGY.md`, `puya-vape-tools/`, `firmware-reversing/` or
  `n32g031-tools/` refer to the parent `py32-board-tools` workspace, which is not part of this repo.
- Safety: these boards switch a heater from an unprotected lithium cell. Bench work on a powered
  board with a coil fitted can start a fire; most notes assume the coil is removed or replaced by a
  dummy load.
