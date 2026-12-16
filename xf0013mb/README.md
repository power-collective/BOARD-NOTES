# XF0013MB — dual-heater pod with a single-wire dock link

Pod controller board with two P-FET heater outputs on TIM1, an RGB status LED, a draw sensor, a
charge-detect input and a half-duplex USART link to a dock ("home base"), which can also reflash it
through the stock AN3155 bootloader. Flash was dumped and verified live on 2026-07-30 and an
IWDG-disarm patch was flashed and verified on the unit. Static and live findings are in
[`STATIC_ANALYSIS_NOTES.md`](STATIC_ANALYSIS_NOTES.md); the application was turned into
rebuildable source in [`decomp/`](decomp/README.md) on 2026-12-04, which corrected the pin map
([`PINOUT.md`](PINOUT.md)) and the dock protocol ([`PROTOCOL.md`](PROTOCOL.md)).

## At a glance

| | |
|---|---|
| PCB marking | `XF0013MB` (as named in the notes; revision and date code not recorded); firmware ID record `"XF"` at `0x08002000` |
| Product | unknown (pod that docks on a base) |
| MCU | Puya PY32F030x8/F003x8 (DBGMCU IDCODE `0x60001000`), Cortex-M0+ r0p1, 48 MHz (HSI 24 MHz × 2 PLL), 64 KB flash / RAM size not measured |
| Protection | none: FLASH_OPTR `0x0000BEAA`, RDP level 0, IWDG_SW = 1 (software watchdog) |
| Firmware dump | [`pod.bin`](pod.bin), md5 `bf993a31c59d4fe92053c371e3cbdcee`, three independent live dumps identical; same image as `backups/pod.bin.orig.latest` and `backups/pod.bin.orig.20260730T055624Z` |
| Firmware status | rebuildable app source in [`decomp/`](decomp/README.md): all 77 application functions in C, each passes `equiv.py` (emulator); stock bootloader + config page reused; not run on hardware. The unit runs [`pod.patched.bin`](pod.patched.bin) (md5 `4eb751eb199cc1a67aae5473e7d30011`, IWDG init NOPed at `0x08005e0c`, read back after flashing) |
| Key pins | PA1 coil A gate (TIM1_CH4) and PB6 coil B gate (TIM1_CH3), low = heating; PA0/PA7 coil sense (ADC); PA4/PA5/PA6 RGB LED (TIM3, active low); PA12 draw sensor; PF1 charge detect (low = charging); PA2 dock link (USART1 half-duplex, open-drain); PB5 driven low, purpose unknown |
| Bring-up | Glasgow `probe-rs` applet, SWD at 100 kHz, target on its own LiPo; the stock ≈ 98.6 ms runtime IWDG kills free-running attaches within ~1 s, so the unit carries the IWDG-disarm patch; restore with `backups/pod.bin.orig.latest` |
| Open questions | dock baud rate (57600 per `PROTOCOL.md` vs 3596 per the static notes: read `USART1 + 0x08` live); PB5 role; which physical load is on PA1 vs PB6; whether the pod resets every ~4.9 s asleep; whether charging blocks a draw |

## Documents

- [`README.md`](README.md) — this file
- [`STATIC_ANALYSIS_NOTES.md`](STATIC_ANALYSIS_NOTES.md) — live confirmation (identity, dumps, running-app snapshot), two-program layout, dispatcher, dual constant-power heater, RGB LED, ADC, pin map, watchdog and the IWDG-disarm patch (§6b), dock link and AN3155 bootloader, config page
- [`PINOUT.md`](PINOUT.md) — MCU-pin map with run/sleep configuration and confidence, plus corrections from the C port
- [`PROTOCOL.md`](PROTOCOL.md) — dock link: physical layer, 6-byte poll frame, 10-byte telemetry reply, link state, DFU path, host sketch, corrections from the C port
- [`decomp/README.md`](decomp/README.md) — rebuildable app source: status, tests, known differences from stock, build, adding features
- `decomp/funcs_found.txt`, `decomp/gaps.txt` — function start addresses and the non-code regions (address, length, first bytes) from the `fw.S` generation
- [`pod.bin`](pod.bin) — stock 64 KB flash image
- [`pod.patched.bin`](pod.patched.bin) — IWDG-disarmed image (4 bytes changed at `0x08005e0c`), flashed on the unit
- [`backups/`](backups/) — `pod.bin.orig.latest` / `pod.bin.orig.20260730T055624Z` (stock restore images), `pod.patched.20260730T060332Z.bin` (patched image)

## Notes

- **Dock link baud rate.** `STATIC_ANALYSIS_NOTES.md` ("Dock link baud — RESOLVED: ~3596 baud")
  reads the live `0x3424` as BRR (superseded: see [`PROTOCOL.md`](PROTOCOL.md) §1, which reads it
  as CR1 under the F1-style USART register map and gives 57600 8E1; still to be confirmed live).
- **PF1.** The running-app snapshot in `STATIC_ANALYSIS_NOTES.md` calls PF1 "the button"
  (superseded: see [`PINOUT.md`](PINOUT.md) and the decomp, where PF1 is charge / external-power
  detect, low = charging).
- **PA12 pull and LED colour index.** The `PINOUT.md` summary table lists PA12 with pull-down and
  its LED section treats the colour index as a 3-bit mask (superseded: see "Corrections from the C
  port" at the end of [`PINOUT.md`](PINOUT.md)).
