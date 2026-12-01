#!/usr/bin/env python3
"""Decode the LCD init sequence at 0x0000056c by walking the Thumb stream and
recording every `movs r0,#imm; bl 0x4ac` (command) and `movs r0,#imm; bl 0x3ee`
(data) pair, plus `movs r0,#n; bl 0x3980` (delay n ms) and the PD6/RESET toggles."""
import struct, os
d = open(os.path.join(os.path.dirname(__file__), "..", "lostbar.bin"), "rb").read()
CMD, DAT, DLY = 0x4ac, 0x3ee, 0x3980

def bl(a):
    h1, h2 = struct.unpack_from("<HH", d, a)
    if (h1 & 0xF800) != 0xF000 or (h2 & 0xF800) != 0xF800: return None
    imm = ((h1 & 0x7FF) << 12) | ((h2 & 0x7FF) << 1)
    if imm & 0x400000: imm -= 0x800000
    return a + 4 + imm

START, END = 0x56c, 0x7e0
r0 = None; out = []
a = START
while a < END:
    h = struct.unpack_from("<H", d, a)[0]
    t = bl(a)
    if (h & 0xFF00) == 0x2000:                 # movs r0,#imm
        r0 = h & 0xFF; a += 2; continue
    if t == CMD: out.append(("CMD", r0, a)); a += 4; continue
    if t == DAT: out.append(("DAT", r0, a)); a += 4; continue
    if t == DLY: out.append(("DELAY_ms", r0, a)); a += 4; continue
    if (h & 0xF800) == 0x7000:                 # strb -> a GPIO toggle
        out.append(("GPIO", None, a)); a += 2; continue
    a += 2

line = []
for kind, v, at in out:
    if kind == "CMD":
        if line: print("    data: " + " ".join(f"0x{x:02x}" for x in line)); line = []
        print(f"0x{at:04x}  CMD 0x{v:02x}" + f"   <- {DCS.get(v,'')}" if (DCS := {
            0x01:"SWRESET",0x10:"SLPIN",0x11:"SLPOUT",0x20:"INVOFF",0x21:"INVON",
            0x28:"DISPOFF",0x29:"DISPON",0x2A:"CASET",0x2B:"RASET",0x2C:"RAMWR",
            0x36:"MADCTL",0x3A:"COLMOD",0x3E:"?",0xB1:"FRMCTR1",0xB2:"FRMCTR2",
            0xB3:"FRMCTR3",0xB4:"INVCTR",0xB6:"DISSET5",0xC0:"PWCTR1",0xC1:"PWCTR2",
            0xC2:"PWCTR3",0xC3:"PWCTR4",0xC4:"PWCTR5",0xC5:"VMCTR1",0xFF:"VENDOR-UNLOCK",
        }).get(v) else f"0x{at:04x}  CMD 0x{v:02x}")
    elif kind == "DAT": line.append(v)
    elif kind == "DELAY_ms":
        if line: print("    data: " + " ".join(f"0x{x:02x}" for x in line)); line = []
        print(f"0x{at:04x}  delay {v} ms")
    else:
        if line: print("    data: " + " ".join(f"0x{x:02x}" for x in line)); line = []
        print(f"0x{at:04x}  (GPIO toggle)")
if line: print("    data: " + " ".join(f"0x{x:02x}" for x in line))
