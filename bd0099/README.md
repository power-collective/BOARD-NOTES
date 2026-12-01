# BD0099 — PY32F030x8 board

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

- `pod_bd0099.bin` — internal flash dump (verify with a second independent dump)
- `backups/` — verified restore images
