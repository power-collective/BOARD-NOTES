# BD0099 — Geekbar pod (pod half of a pod + base system)

Round pod board with its own 1S LiPo, one coil output (TF+1) and a draw sensor; it docks on a base
(charger / "fogger") that feeds 5 V in and talks to the pod over a one-wire pulse-width link.
Flash dumped and verified on 2026-07-30 (static notes in
[`STATIC_ANALYSIS_NOTES.md`](STATIC_ANALYSIS_NOTES.md)); the application was turned into
rebuildable source in [`decomp/`](decomp/README.md) on 2026-12-10, and the pod-to-base link is
written up in [`PROTOCOL.md`](PROTOCOL.md). Same MCU, vendor HAL and bootloader design as
[`../xf0013mb/`](../xf0013mb/README.md), but much simpler.

## At a glance

| | |
|---|---|
| PCB marking | `BD0099` (photo `bd0099.png`; firmware ID block `"BDc"` at `0x08002000`); revision and date code not recorded |
| Product | Geekbar pod that also works on a "fogger" base (per `PROTOCOL.md`); product name unknown |
| MCU | Puya PY32F030x8/F003x8 (DBGMCU IDCODE `0x60001000`, U7, QFN), Cortex-M0+ r0p1, 48 MHz (HSI 24 MHz × 2 PLL), 64 KB flash / RAM size not measured |
| Protection | none: FLASH_OPTR `0x0000BEAA`, RDP level 0, IWDG_SW = 1 (software watchdog) |
| Firmware dump | [`pod_bd0099.bin`](pod_bd0099.bin), md5 `2db1463ba262829ae57f96d06c39dcb6`, two independent dumps identical (cold power-cycle between); identical copy in `backups/` |
| Firmware status | rebuildable app source in [`decomp/`](decomp/README.md): all 57 application functions in C, emulator-verified; stock bootloader reused; not run on hardware |
| Key pins | PA1 heater gate (TIM1_CH4, 3 kHz, low = on, coil on TF+1); PB5 draw sensor (live-confirmed); PB6 link sense + bootloader AN3155 UART (115200 8E1); PB7 link drive (open-drain); PA2 dock sense (low = on base); PA0 coil sense (ADC); PA3 held low (unknown) |
| Bring-up | Glasgow `probe-rs` applet over the USB probe string (not `tcp:`), 4.2 V into the LiPo pads; runtime IWDG ≈ 98.6 ms kills free-running attaches; IWDG-disarm patch target `0x08005034` identified, not applied |
| Open questions | PB6–PB7 continuity (one wire?) and where the idle pull-up is; what the base does with each code; PA3 wiring; PA2 = on-base or charge-input; live TIM1 frequency |

## Documents

- [`README.md`](README.md) — this file: identity, bring-up commands
- [`STATIC_ANALYSIS_NOTES.md`](STATIC_ANALYSIS_NOTES.md) — static + live analysis: two-image layout, IRQs, board ID block, silkscreen vs firmware, pin map, heater, ADC, watchdog and patch target, differences from XF0013MB (corrected in places by the C port, see the note at its top)
- [`PROTOCOL.md`](PROTOCOL.md) — pod ↔ base one-wire pulse-width link on PB6/PB7: frames, power class, DFU trigger, status codes
- [`decomp/README.md`](decomp/README.md) — rebuildable app source: status, corrections to the static notes, tests, build and flash
- [`decomp/tools/notes_fire.md`](decomp/tools/notes_fire.md) — draw state machine, coil check, constant-power heater, ADC, battery, config page
- [`decomp/tools/notes_system.md`](decomp/tools/notes_system.md) — boot, clocks, event dispatcher, TIM3 link task, sleep/wake, IWDG
- [`decomp/tools/PORTING.md`](decomp/tools/PORTING.md) — conventions used for the C port
- [`bd0099.png`](bd0099.png) — photo of the board (silkscreen U7, TX2, TF+1, TVBST1/2, SMK)
- [`pod_bd0099.bin`](pod_bd0099.bin) — stock 64 KB flash image
- [`backups/`](backups/) — `pod_bd0099.orig.20260731T002052Z.bin`, restore image (same md5)

## Notes

Sibling of `../xf0013mb/`. Same MCU class, same two-image (bootloader + app)
flash layout.

## Identity (live, 2026-07-30)

| | |
|---|---|
| CPUID | `0x410CC601` → Cortex-M0+ r0p1 |
| DBGMCU IDCODE | `0x60001000` → Puya DEV_ID `0x1000` → PY32F030x8/F003x8 |
| UID | `0x4150354A 0x3836310A 0x00C2475C` |
| Flash | 64 KB |
| Bootloader vectors | SP `0x20000648`, reset `0x080000D9` |
| **App vectors @0x08001000** | SP `0x20000728`, reset `0x080010D9` |

Trim/engineering bytes: `0x1FFF0F00`=`0x000010C9`, `0x1FFF0F04`=`0x000030C9`,
`0x1FFF0F10`=`0x00009106`.

## Bring-up

Powered from the Glasgow rail into the LiPo pads at 4.2 V (no Vsense connected),
SWCLK=A0 / SWDIO=A1. USB probe string (NOT the tcp: socket form):

```sh
glasgow safe; glasgow run probe-rs -V A=4.2 --swclk A0 --swdio A1 &
probe-rs gdb --probe 20b7:9db1:C3-20240303T140559Z:1:0 --protocol=swd \
  --speed=1000 --gdb-connection-string 127.0.0.1:1337 \
  --chip=py32f030x8 --reset-halt &
```

The stub is one-shot (one client then exit) — relaunch the `probe-rs gdb` line
before each tool run.

## Files

- `pod_bd0099.bin` — internal flash dump (verify with a second independent dump) (superseded: verified, two independent dumps identical, see `STATIC_ANALYSIS_NOTES.md`)
- `backups/` — verified restore images
