#!/usr/bin/env python3
"""DXW-MN30 charlieplex matrix driver / mapper.

Pins PA8, PA9, PA11, PA15 form a charlieplexed group (verified live: MODER
rotates them between OUT and AN/high-Z while the firmware runs). With 4 pins a
charlieplex matrix addresses n(n-1) = 12 LEDs.

To light the LED on pair (hi, lo): drive hi=1, lo=0, tri-state the other two.

MODER: 2 bits/pin, 01 = output, 11 = analog (high-Z).
"""
import sys, time, io, contextlib
sys.path.insert(0,'/Users/name/blackmagic/py32-board-tools')
from pyrsp_py32f003 import PY32F003

DEV='/dev/cu.usbmodem1101'
GPIOA=0x50000000
MODER=GPIOA+0x00; ODR=GPIOA+0x14
IWDG_KR=0x40003000
PINS=[8,9,11,15]

def q(fn,*a):
    with contextlib.redirect_stdout(io.StringIO()): return fn(*a)

def connect(timeout=120):
    t0=time.time()
    while time.time()-t0<timeout:
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                d=PY32F003(device=DEV,verbose=False); d.halt()
            return d
        except Exception: time.sleep(0.2)
    return None

def set_pair(d, base_moder, base_odr, hi, lo):
    """Drive hi high, lo low, tri-state the other charlieplex pins."""
    m=base_moder; o=base_odr
    for p in PINS:
        m &= ~(3<<(2*p))
        if p in (hi,lo): m |= (1<<(2*p))      # output
        else:            m |= (3<<(2*p))      # analog / high-Z
        if p==hi: o |=  (1<<p)
        if p==lo: o &= ~(1<<p)
    q(d.write_u32, ODR, o)
    q(d.write_u32, MODER, m)
    return m,o

def main():
    dwell=float(sys.argv[1]) if len(sys.argv)>1 else 0.6
    d=connect()
    if d is None: print("no wake window"); return 1
    m0=q(d.read_u32,MODER); o0=q(d.read_u32,ODR)
    print("baseline MODER=0x%08x ODR=0x%04x"%(m0,o0))
    print("sweeping all %d ordered pairs; watch which LED lights\n"%(len(PINS)*(len(PINS)-1)))
    try:
        for hi in PINS:
            for lo in PINS:
                if hi==lo: continue
                m,o=set_pair(d,m0,o0,hi,lo)
                print("  PA%-2d(hi) -> PA%-2d(lo)   MODER=0x%08x ODR=0x%04x"%(hi,lo,m,o), flush=True)
                t=time.time()
                while time.time()-t < dwell:
                    q(d.write_u32, IWDG_KR, 0xAAAA)
                    time.sleep(0.05)
    finally:
        q(d.write_u32, MODER, m0); q(d.write_u32, ODR, o0)
        q(d.write_u32, IWDG_KR, 0xAAAA)
        print("\nrestored MODER/ODR")
    return 0

sys.exit(main())
