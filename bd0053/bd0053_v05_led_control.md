# BD0053_V05 Firmware Reverse Engineering - PLS916H LED Driver Protocol

> ## ERRATA (2026-11-26, re-verified against the image and a full decode of `output.nb`)
>
> 1. **There is ONE LED driver, not four.** Decoding `output.nb` at every bit alignment finds
>    986 valid frames (header, 144 data, sum8, tail all check) spaced **exactly 1297 bits = 162·8+1**
>    apart. The extra bit is the end-of-frame latch pulse (one CLK edge with DIN high). A byte-aligned
>    SPI decoder therefore drifts one bit per frame: the "0xAD7F80…", "0xD6BFC0…", "0x6B5FE0…"
>    chunks are `5A FF 01…` shifted by 1, 2, 3 bits, and their "repeating 0x32 / 0x19 / 0xC8" are the
>    gamma byte 0x64 shifted. The second half of `output.nb` is zero padding.
> 2. **The "extra delay?" stores in `fcn.080052c0` are a second DIN pin.** `lsls r2,r2,2` turns
>    0x400 (PA10) into 0x1000 (**PA12**); both BSRR (and both BRR) writes are real. PA12 is also
>    configured output-high at boot (`0x080055d0..0x080055f8`) and parked low before STOP.
> 3. The tail sequence `0x080053c4..d6` is `CLK=0; delay(4); CLK=1; CLK=0` on PA9 via
>    `HAL_GPIO_WritePin` (`fcn.08000974(x)` = PA9, `fcn.0800099a(x)` = PA10), not a 3 µs reset.
> 4. `output2.vcd` is a single-channel capture (59 bursts of 96 clocks, 917 ns/bit, 80.35 ms
>    period, 3-byte-periodic inter-byte gaps). That is 12 bytes per burst — it is **not** a PLS916H
>    frame segment. Its bit time fits a 48 MHz PY32; this board also runs at 48 MHz (HSI 24 MHz × PLL,
>    [decomp/src/system.c:237](https://github.com/power-collective/BOARD-NOTES/blob/main/bd0053/decomp/src/system.c#L237)), so the clock does not rule this board out, but the 12-byte bursts do not match
>    its PLS916H traffic either. Provenance unknown.
>
> Hardware summary now lives in `README.md` § "LED ARRAY — PLS916H".

## Overview

This document describes the reverse engineering of the BD0053_V05 firmware (Cortex-M0, 64KB) to understand the PLS916H LED driver protocol implementation.

**Firmware:** `bd0053_v05.bin`
**Architecture:** ARM Cortex-M0
**Size:** 64KB (65,536 bytes)
**SPI Log:** `output.nb` (319,798 bytes, 247 PLS916H packets captured)

## Reverse Engineering Process

### Tools Used
- `arm-none-eabi-objdump` - Disassembly
- `xxd` - Hex dump analysis
- `radare2` with `r2pipe` - Deep binary analysis
- `py32f0xx.h` - Peripheral definitions

### Methodology
1. Analyzed SPI transaction log to identify packet structure
2. Validated against reverse-engineered driver (`pls916h.cpp`)
3. Searched firmware for protocol constants (header/tail bytes, packet size)
4. Located and disassembled key functions
5. Identified GPIO pin assignments from register operations

## SPI Transaction Log Analysis

### Packet Structure (Verified from Captures)

**Total packet size:** 162 bytes

```
Header  (13 bytes): 5A FF 01 5A 24 21 3D 01 83 5A FF 02 5B
Data    (144 bytes): LED channel brightness values
Checksum (1 byte):  8-bit sum of data bytes
Tail    (4 bytes):  5A FF 04 5D
```

### Transaction Statistics

- **Total packets captured:** 247 PLS916H packets
- **Inter-packet gap:** 486-487 bytes (consistent)
- **Gap ratio:** 3:1 (3× packet size)
- **Bytes before first packet:** 325 bytes

### LED Animation Pattern

| Packet | 0x00 Count | 0xFF Count | Other | Interpretation |
|--------|-----------|-----------|-------|----------------|
| #1     | 55/144    | 14/144    | 75    | Initial state/transition |
| #2     | 57/144    | 39/144    | 48    | Transitioning |
| #3-247 | 74/144    | 42/144    | 28    | Stable repeating pattern |

### Inter-Packet Data Characteristics

The 486-byte gaps contain three distinct 162-byte chunks, suggesting **3 additional LED drivers** on the same SPI bus:

- **Chunk 1:** Starts with `0xAD7F80...`, contains repeating `0x32` (decimal 50)
- **Chunk 2:** Starts with `0xD6BFC0...`, contains repeating `0x19` (decimal 25)
- **Chunk 3:** Starts with `0x6B5FE0...`, contains repeating `0xC8` (decimal 200)

**Hypothesis:** Four LED drivers total (1 PLS916H + 3 others) in round-robin fashion, possibly for RGB+W channels or matrix addressing.

## Firmware Function Map

### 1. SPI Bit-Bang Transmit Function

**Address:** `0x080052c0`
**Function:** `fcn.080052c0(uint8_t byte_to_send)`

**Description:**
Implements GPIO bit-banging SPI (not hardware SPI peripheral).

**Disassembly:**
```assembly
0x080052c0:  movs  r1, #0           ; Bit counter
0x080052c2:  b.n   0x8005302        ; Jump to loop check

; Main bit-bang loop (8 iterations)
0x080052c4:  movs  r2, #1
0x080052c6:  lsls  r2, r2, #9       ; r2 = 0x200 (Pin 9 = CLK)
0x080052c8:  movs  r3, #5
0x080052ca:  lsls  r3, r3, #28      ; r3 = 0x50000000 (GPIOA base)
0x080052cc:  str   r2, [r3, #40]    ; CLK LOW (write to BRR at offset 0x28)

0x080052ce:  movs  r2, #0x80        ; Test bit 7
0x080052d0:  ands  r2, r0           ; AND with data byte
0x080052d2:  cmp   r2, #0           ; Check if bit is set
0x080052d4:  beq   0x80052e2        ; If 0, jump to set MOSI low

; Data bit = 1: Set MOSI HIGH
0x080052d6:  movs  r2, #1
0x080052d8:  lsls  r2, r2, #10      ; r2 = 0x400 (Pin 10 = MOSI)
0x080052da:  str   r2, [r3, #24]    ; MOSI HIGH (write to BSRR at offset 0x18)
0x080052dc:  lsls  r2, r2, #2       ; Extra delay?
0x080052de:  str   r2, [r3, #24]
0x080052e0:  b.n   0x80052f0

; Data bit = 0: Set MOSI LOW
0x080052e2:  movs  r2, #1
0x080052e4:  lsls  r2, r2, #10      ; r2 = 0x400 (Pin 10 = MOSI)
0x080052e8:  lsls  r3, r3, #28      ; Reload GPIO base
0x080052ea:  str   r2, [r3, #40]    ; MOSI LOW (write to BRR at offset 0x28)
0x080052ec:  lsls  r2, r2, #2
0x080052ee:  str   r2, [r3, #40]

; Set CLK HIGH and shift data
0x080052f0:  movs  r2, #1
0x080052f2:  lsls  r2, r2, #9       ; r2 = 0x200 (Pin 9 = CLK)
0x080052f6:  lsls  r3, r3, #28      ; r3 = GPIOA base
0x080052f8:  str   r2, [r3, #24]    ; CLK HIGH (write to BSRR)
0x080052fa:  lsls  r2, r0, #25      ; Shift byte left (prepare next bit)
0x080052fc:  lsrs  r0, r2, #24
0x080052fe:  adds  r2, r1, #1       ; Increment bit counter
0x08005300:  uxtb  r1, r2

; Loop check
0x08005302:  cmp   r1, #8           ; Sent 8 bits?
0x08005304:  blt   0x80052c4        ; If not, continue loop

; Final CLK LOW
0x08005306:  movs  r2, #1
0x08005308:  lsls  r2, r2, #9
0x0800530a:  movs  r3, #5
0x0800530c:  lsls  r3, r3, #28
0x0800530e:  str   r2, [r3, #40]    ; CLK LOW
0x08005310:  bx    lr               ; Return
```

**GPIO Operations:**
- Base address: `0x50000000` (GPIOA)
- BSRR offset: `0x18` (Set bits HIGH)
- BRR offset: `0x28` (Set bits LOW)
- Sends 8 bits MSB-first

**Called by:** Header constructor, data loop (11 total call sites)

---

### 2. Header/Tail Constructor Function

**Address:** `0x08005314`
**Function:** `fcn.08005314(uint8_t cmd_type)`

**Description:**
Constructs protocol frame markers with command bytes.

**Disassembly:**
```assembly
0x08005314:  push  {r4, r5, r6, lr}
0x08005316:  mov   r4, r0           ; Save cmd_type parameter
0x08005318:  movs  r6, #0

; Send first two header bytes (always 0x5A 0xFF)
0x0800531a:  movs  r0, #0x5a        ; First byte = 0x5A
0x0800531c:  bl    0x80052c0        ; Call SPI send
0x08005320:  movs  r0, #0xff        ; Second byte = 0xFF
0x08005322:  bl    0x80052c0        ; Call SPI send

; Construct third and fourth bytes based on cmd_type
0x08005326:  ldr   r0, [pc, #36]    ; Load from 0x0800534c = 0x20000510
0x08005328:  strb  r4, [r0, #1]     ; Store cmd_type
0x0800532a:  ldrb  r0, [r0, #0]     ; Load state byte
0x0800532c:  lsls  r0, r0, #4       ; state << 4
0x0800532e:  ldr   r1, [pc, #28]
0x08005330:  ldrb  r1, [r1, #1]     ; Load cmd_type
0x08005332:  adds  r0, r0, r1       ; third_byte = (state << 4) + cmd_type
0x08005334:  uxtb  r5, r0           ; Mask to 8-bit
0x08005336:  mov   r0, r5
0x08005338:  bl    0x80052c0        ; Send third byte

0x0800533c:  mov   r0, r5
0x0800533e:  adds  r0, #0x59        ; fourth_byte = third_byte + 0x59
0x08005340:  uxtb  r6, r0
0x08005342:  mov   r0, r6
0x08005344:  bl    0x80052c0        ; Send fourth byte
0x08005348:  pop   {r4, r5, r6, pc}
```

**Command Type Values:**
- `cmd_type = 1`: Generates `5A FF 01 5A` (pre-data command)
- `cmd_type = 2`: Generates `5A FF 02 5B` (data packet header)
- `cmd_type = 4`: Generates `5A FF 04 5D` (tail marker)

**Pattern:**
```
Byte 1: 0x5A (constant)
Byte 2: 0xFF (constant)
Byte 3: (state << 4) + cmd_type
Byte 4: Byte 3 + 0x59
```

**Called by:** Main data transmission function at different stages

---

### 3. Checksum Calculation Function

**Address:** `0x080053f0`
**Function:** `fcn.080053f0()`

**Description:**
Calculates and sends 8-bit additive checksum over 4 bytes.

**Disassembly:**
```assembly
0x080053f0:  push  {r4, lr}
0x080053f2:  movs  r4, #0           ; Clear checksum

; Send 4 bytes and accumulate sum
0x080053f4:  ldr   r1, [pc, #64]    ; r1 = 0x200001fd (data buffer)
0x080053f6:  ldrb  r0, [r1, #0]     ; Load byte 0
0x080053f8:  bl    0x80052c0        ; Send byte 0

0x080053fc:  ldr   r1, [pc, #56]
0x080053fe:  ldrb  r0, [r1, #1]     ; Load byte 1
0x08005400:  bl    0x80052c0        ; Send byte 1

0x08005404:  ldr   r1, [pc, #48]
0x08005406:  ldrb  r0, [r1, #2]     ; Load byte 2
0x08005408:  bl    0x80052c0        ; Send byte 2

0x0800540c:  ldr   r1, [pc, #40]
0x0800540e:  ldrb  r0, [r1, #3]     ; Load byte 3
0x08005410:  bl    0x80052c0        ; Send byte 3

; Calculate checksum: sum of all 4 bytes
0x08005414:  ldr   r0, [pc, #32]
0x08005416:  ldrb  r0, [r0, #0]     ; byte[0]
0x08005418:  ldr   r1, [pc, #28]
0x0800541a:  ldrb  r1, [r1, #1]     ; byte[1]
0x0800541c:  adds  r0, r0, r1       ; sum = byte[0] + byte[1]
0x0800541e:  ldr   r1, [pc, #20]
0x08005420:  ldrb  r1, [r1, #2]     ; byte[2]
0x08005422:  adds  r0, r0, r1       ; sum += byte[2]
0x08005424:  ldr   r1, [pc, #12]
0x08005426:  ldrb  r1, [r1, #3]     ; byte[3]
0x08005428:  adds  r0, r0, r1       ; sum += byte[3]
0x0800542a:  uxtb  r4, r0           ; Mask to 8-bit (checksum = sum & 0xFF)

; Send checksum
0x0800542c:  mov   r0, r4
0x0800542e:  bl    0x80052c0        ; Send checksum byte
0x08005432:  pop   {r4, pc}
```

**Data Source:** RAM address `0x200001fd` (4-byte buffer)

**Algorithm:**
```c
checksum = (byte[0] + byte[1] + byte[2] + byte[3]) & 0xFF;
```

**Matches:** The reverse-engineered driver's `chk8_pls916h()` function exactly!

---

### 4. Main Data Transmission Function

**Address:** `0x08005350`
**Function:** `fcn.08005350(uint8_t *data_buffer)`

**Description:**
Orchestrates full packet transmission with header, data, checksum, and tail.

**Disassembly (key sections):**
```assembly
0x08005350:  push  {r4, r5, r6, lr}
0x08005352:  mov   r5, r0           ; Save data_buffer pointer
0x08005354:  movs  r6, #0

; If first packet (state == 0)
0x08005356:  ldr   r0, [pc, #140]   ; Load state from 0x200001f6
0x08005358:  ldrb  r0, [r0, #0]
0x0800535a:  cmp   r0, #0
0x0800535c:  bne   0x8005374        ; Skip initialization if not first

; First packet initialization
0x0800535e:  movs  r0, #1
0x08005360:  bl    0x8005314        ; Send header cmd=1 (5A FF 01 5A)
0x08005364:  bl    0x80053f0        ; Send checksum block
0x08005368:  movs  r0, #2
0x0800536a:  bl    0x8005314        ; Send header cmd=2 (5A FF 02 5B)
0x0800536e:  movs  r0, #0
0x08005370:  ldr   r1, [pc, #116]
0x08005372:  strb  r0, [r1, #0]     ; Reset checksum accumulator

; Main data transmission loop
0x08005374:  ldr   r0, [pc, #108]   ; r0 = packet counter
0x08005376:  ldrb  r0, [r0, #0]
0x08005378:  mov   r6, r0
0x0800537a:  adds  r6, #16          ; Process 16 bytes at a time
0x0800537c:  ldr   r0, [pc, #100]
0x0800537e:  ldrb  r4, [r0, #0]     ; r4 = current index
0x08005380:  b.n   0x80053a2        ; Jump to loop check

; Loop body
0x08005382:  ldrb  r0, [r5, r4]     ; Load data[i]
0x08005384:  bl    0x80052c0        ; Send byte via SPI
0x08005388:  ldrb  r0, [r5, r4]     ; Reload data[i]
0x0800538a:  ldr   r1, [pc, #92]    ; Load checksum accumulator
0x0800538c:  ldrb  r1, [r1, #0]
0x0800538e:  adds  r0, r0, r1       ; Add to running checksum
0x08005390:  ldr   r1, [pc, #84]
0x08005392:  strb  r0, [r1, #0]     ; Store checksum
0x08005394:  ldr   r0, [pc, #76]    ; Increment packet counter
0x08005396:  ldrb  r0, [r0, #0]
0x08005398:  adds  r0, r0, #1
0x0800539a:  ldr   r1, [pc, #72]
0x0800539c:  strb  r0, [r1, #0]
0x0800539e:  adds  r0, r4, #1       ; i++
0x080053a0:  uxth  r4, r0

; Loop check
0x080053a2:  cmp   r4, r6           ; i < (counter + 16)?
0x080053a4:  blt   0x8005382        ; Continue loop

; Check if packet complete (counter reached threshold)
0x080053a6:  ldr   r0, [pc, #68]
0x080053a8:  ldrb  r0, [r0, #2]
0x080053aa:  adds  r0, r0, #1
0x080053ac:  lsls  r6, r0, #4       ; r6 = (some_value + 1) * 16
0x080053ae:  ldr   r0, [pc, #52]
0x080053b0:  ldrb  r0, [r0, #0]
0x080053b2:  cmp   r0, r6           ; counter >= threshold?
0x080053b4:  blt   0x80053e0        ; If not, exit

; Packet complete: send checksum and tail
0x080053b6:  ldr   r0, [pc, #48]
0x080053b8:  ldrb  r0, [r0, #0]     ; Load final checksum
0x080053ba:  bl    0x80052c0        ; Send checksum byte
0x080053be:  movs  r0, #4
0x080053c0:  bl    0x8005314        ; Send tail cmd=4 (5A FF 04 5D)

; Reset timing/delays
0x080053c4:  movs  r0, #0
0x080053c6:  bl    0x8000974        ; Delay function
0x080053ca:  bl    0x80009c0        ; Another delay/reset
0x080053ce:  movs  r0, #1
0x080053d0:  bl    0x8000974
0x080053d4:  movs  r0, #0
0x080053d6:  bl    0x8000974
0x080053da:  movs  r0, #0
0x080053dc:  ldr   r1, [pc, #4]
0x080053de:  strb  r0, [r1, #0]     ; Reset packet counter

0x080053e0:  pop   {r4, r5, r6, pc}
```

**RAM Addresses Used:**
- `0x200001f6`: Packet counter/state
- `0x200001f7`: Running checksum accumulator
- `0x20000510`: Configuration structure

**Transmission Flow:**
1. First packet only: Send cmd=1 header, checksum block, cmd=2 header
2. Loop through data buffer in 16-byte chunks
3. For each byte: send via SPI, add to running checksum
4. When complete: send final checksum, send cmd=4 tail
5. Trigger delays/resets (possibly generates the 3µs reset pulse)

---

## GPIO Pin Assignments

**Base Address:** `0x50000000` = `GPIOA_BASE` (from `py32f0xx.h`)

| Pin  | Signal | Bit Pattern | Function |
|------|--------|-------------|----------|
| PA9  | CLK    | 0x200 (1<<9) | Serial Clock |
| PA10 | MOSI/DIN | 0x400 (1<<10) | Data Out to LED driver |

**GPIO Registers Used:**
- **BSRR** (Bit Set/Reset Register, offset `0x18`): Set pins HIGH
- **BRR** (Bit Reset Register, offset `0x28`): Set pins LOW

**Matches:** Comments in `pls916h.cpp`:
```cpp
// SCK -> CLK
// MOSI -> DIN
```

---

## Protocol Constants Located

### Direct Constants in Code

| Value | Hex  | Location(s) | Description |
|-------|------|-------------|-------------|
| 90    | 0x5A | 0x531a, 0x22a0 | Header/tail marker byte |
| 255   | 0xFF | 0x5320 | Header second byte |
| 144   | 0x90 | 0x39b | Packet data size (cmp r1, #144) |

### Constructed Sequences

The 13-byte header is **NOT stored verbatim** but constructed dynamically:

```
5A FF 01 5A [middle bytes] 5A FF 02 5B
```

The 4-byte tail is constructed:
```
5A FF 04 5D
```

### Missing Header Bytes

The bytes `24 21 3D 01 83` (positions 4-8 in the full header) are likely:
- Sent by the checksum function (`fcn.080053f0`)
- Stored in the 4-byte buffer at `0x200001fd`
- Set up during initialization

---

## Key Findings Summary

✅ **Protocol uses GPIO bit-banging** - Not hardware SPI peripheral
✅ **Header dynamically constructed** - Uses command bytes (0x01, 0x02, 0x04)
✅ **Data size: 144 bytes** (0x90) - Matches reverse-engineered driver
✅ **Checksum: 8-bit additive sum** - Matches driver implementation exactly
✅ **Transmission in 16-byte chunks** - Loop increments by 16
✅ **GPIO pins identified:** PA9 (CLK), PA10 (MOSI/DIN)
✅ **Four LED drivers total** - Based on inter-packet gap analysis

---

## Additional Observations

### Multi-Driver Architecture

The SPI log shows a 3:1 ratio of inter-packet data, suggesting **4 LED drivers** sharing the SPI bus:
1. **PLS916H** (identified and analyzed)
2. **Driver 2** (starts with 0xAD, uses 0x32 values)
3. **Driver 3** (starts with 0xD6, uses 0x19 values)
4. **Driver 4** (starts with 0x6B, uses 0xC8 values)

**Possible configurations:**
- RGB + White channels on separate drivers
- 4×144 = 576 total LED channels
- Matrix addressing with 4 driver chips

### Reset/Timing Pulse

The delays/reset calls at the end of packet transmission (0x80053c4-0x80053d6) likely generate the **3µs reset pulse** mentioned in the `pls916h.cpp` comment:

```cpp
// Protocol is generally standard SPI @1mhz w/ a 3uS pulse on clock line
// to signify end of transmission.
```

---

## Verification Against Driver Code

All findings match the reverse-engineered `pls916h.cpp` driver:

| Feature | Driver | Firmware | Match |
|---------|--------|----------|-------|
| Header size | 13 bytes | 13 bytes (constructed) | ✅ |
| Data size | 144 bytes | 144 bytes (0x90) | ✅ |
| Checksum | 8-bit sum | 8-bit sum | ✅ |
| Tail size | 4 bytes | 4 bytes | ✅ |
| CLK pin | SCK | PA9 | ✅ |
| Data pin | MOSI | PA10 | ✅ |
| Total packet | 162 bytes | 162 bytes | ✅ |

---

## Future Investigation

To fully document the protocol:

1. **Locate middle header bytes** (24 21 3D 01 83):
   - Examine initialization code
   - Check RAM at 0x200001fd during execution
   - Trace data flow into checksum function

2. **Identify other LED drivers**:
   - Analyze inter-packet data chunks
   - Determine if same or different driver models
   - Map to physical LED matrix

3. **Understand state machine**:
   - Track packet counter behavior
   - Determine when 16-byte chunks transition
   - Analyze threshold calculations

---

## Tools and References

**Disassembly:**
```bash
arm-none-eabi-objdump -D -b binary -m arm -M force-thumb \
  --start-address=0x5314 --stop-address=0x5432 bd0053_v05.bin
```

**Radare2 Analysis:**
```python
import r2pipe
r2 = r2pipe.open('bd0053_v05.bin', flags=['-a', 'arm', '-b', '16', '-m', '0x08000000'])
r2.cmd('aaa')  # Deep analysis
r2.cmd('pdf @ 0x08005314')  # Disassemble function
```

**Hex Search:**
```python
# Search for byte patterns
fw = open('bd0053_v05.bin', 'rb').read()
pattern = bytes([0x5a, 0xff])
positions = [i for i in range(len(fw)-1) if fw[i:i+2] == pattern]
```

---

**Document Version:** 1.0
**Date:** 2024-12-15
**Analysis by:** Reverse engineering session using ARM toolchain + radare2
