#!/usr/bin/env python3
"""
Pull-toggle routing test: is a pin connected to a net, or a bare pad?

Set the pin to input, toggle the internal pull-up/pull-down, watch PID.
  - follows the pull  -> high-Z, nothing attached (bare pad / NC)
  - stuck at a value  -> tied to a net
Always include a known-routed control pin to validate the method.

Usage: probe_routing.py [PIN ...]      (default: 12 0 1)
"""
import sys, time, io, contextlib
sys.path.insert(0,'/Users/name/blackmagic/py32-board-tools/n32g031-tools')
from pyrsp_n32g031 import N32G031
GPIOA=0x40010800; PMODE=0x0; PUPD=0xC; PID=0x10
PINS=[int(a) for a in sys.argv[1:]] or [12,0,1]

def conn(budget=240):
    t0=time.time()
    while time.time()-t0<budget:
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                d=N32G031(device='/dev/cu.usbmodem1101'); d.halt()
            return d
        except Exception: time.sleep(0.15)
    raise RuntimeError("no connect in %ds (wake the board)"%budget)

d=conn()
try:
    om=d.read_u32(GPIOA+PMODE); op=d.read_u32(GPIOA+PUPD)
    for pin in PINS:
        m=d.read_u32(GPIOA+PMODE); m&=~(3<<(pin*2)); d.write_u32(GPIOA+PMODE,m)
        r={}
        for pull,lbl in ((1,'PU'),(2,'PD')):
            p=d.read_u32(GPIOA+PUPD); p&=~(3<<(pin*2)); p|=(pull<<(pin*2))
            d.write_u32(GPIOA+PUPD,p); time.sleep(0.06)
            r[lbl]=(d.read_u32(GPIOA+PID)>>pin)&1
        v="FOLLOWS PULL -> bare pad/high-Z" if r['PU']!=r['PD'] else "STUCK at %d -> tied to a net"%r['PU']
        print("PA%-2d  PU->%d PD->%d   %s" % (pin,r['PU'],r['PD'],v))
    d.write_u32(GPIOA+PUPD,op); d.write_u32(GPIOA+PMODE,om)
    print("\nrestored PMODE=0x%08x PUPD=0x%08x"%(d.read_u32(GPIOA+PMODE),d.read_u32(GPIOA+PUPD)))
finally:
    try: d.close()
    except Exception: pass
