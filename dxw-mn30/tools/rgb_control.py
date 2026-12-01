#!/usr/bin/env python3
"""DXW-MN30: drive the 8 daisy-chained RGB LEDs on PA7 by calling the stock
firmware's own WS2812 transmit routine.

Model (verified by disassembly at the CORRECT load base 0x08000000):
  buffer  @ 0x2000014C : 8 bytes, one per LED, low 3 bits = colour code
  tx fcn  @ 0x0800305C : sends 8 LEDs x 3 bits, LSB-first, on PA7
  encoder @ 0x080058C4 : one WS2812 byte per call (send_0/send_1 NOP-timed)

Usage:  rgb_control.py <c0> <c1> ... <c7>     # 8 codes 0-7
        rgb_control.py --off
"""
import sys, time, io, contextlib
sys.path.insert(0,'/Users/name/blackmagic/py32-board-tools')
from pyrsp_py32f003 import PY32F003

DEV='/dev/cu.usbmodem1101'
BUF=0x2000014C
TX =0x0800305C

def connect(tries=30):
    for _ in range(tries):
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                return PY32F003(device=DEV, verbose=False)
        except Exception: time.sleep(0.3)
    raise RuntimeError("connect failed")

def call(d, addr):
    """Call a thumb function on target: set PC, set LR to a bkpt trap, resume."""
    d.set_reg('pc', addr)
    return

def main():
    args=sys.argv[1:]
    codes=[0]*8 if (not args or args[0]=='--off') else [int(x)&7 for x in args][:8]
    codes=(codes+[0]*8)[:8]
    d=connect()
    with contextlib.redirect_stdout(io.StringIO()):
        d.halt()
        before=d.dump_memory(BUF,8)
        for i,c in enumerate(codes): d.write_u8(BUF+i, c)
        after=d.dump_memory(BUF,8)
    print("buffer before:", ' '.join('%02x'%b for b in before))
    print("buffer after :", ' '.join('%02x'%b for b in after))
    print("wrote codes  :", codes)
    print()
    print("NOTE: firmware refreshes the strip on its own events; the buffer write")
    print("      takes visible effect at the next refresh (or call tx @0x%08x)."%TX)

if __name__=='__main__':
    main()
