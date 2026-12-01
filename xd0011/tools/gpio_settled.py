#!/usr/bin/env python3
"""
Snapshot GPIO only once the firmware has reached steady state.

Halting too early catches reset defaults (PMODE all-ones), which is NOT the pin
map. This resumes/halts until the config registers look initialised, then dumps.
"""
import sys, time, io, contextlib, json
sys.path.insert(0,'/Users/name/blackmagic/py32-board-tools/n32g031-tools')
from pyrsp_n32g031 import N32G031
PORTS={'GPIOA':0x40010800,'GPIOB':0x40010C00,'GPIOC':0x40011000,'GPIOF':0x40011C00}
REGS=[('PMODE',0x00),('POTYPE',0x04),('SR',0x08),('PUPD',0x0C),('PID',0x10),
      ('POD',0x14),('PBSC',0x18),('PLOCK',0x1C),('AFL',0x20),('AFH',0x24),('PBC',0x28),('DS',0x2C)]
SETTLED=0x69a9293c   # GPIOA_PMODE once the firmware has configured its pins

def conn(b=240):
    t0=time.time()
    while time.time()-t0<b:
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                d=N32G031(device='/dev/cu.usbmodem1101'); d.halt()
            return d
        except Exception: time.sleep(0.15)
    raise RuntimeError("no SWD connect — wake the board")

def main():
    out=sys.argv[1] if len(sys.argv)>1 else 'snapshot_settled.json'
    d=conn()
    try:
        for i in range(40):
            with contextlib.redirect_stdout(io.StringIO()):
                pm=d.read_u32(0x40010800)
            if pm==SETTLED: break
            with contextlib.redirect_stdout(io.StringIO()):
                d.resume(); time.sleep(0.25); d.halt()
        else:
            print("warning: never reached the settled config (GPIOA_PMODE=0x%08x)"%pm)
        with contextlib.redirect_stdout(io.StringIO()):
            pc=d.read_pc()
        print("settled at PC=0x%08x, GPIOA_PMODE=0x%08x" % (pc,d.read_u32(0x40010800)))
        snap={}
        for p,base in PORTS.items():
            snap[p]={rn: d.read_u32(base+off) for rn,off in REGS}
    finally:
        try: d.close()
        except Exception: pass
    json.dump(snap, open(out,'w'), indent=1)
    for p in PORTS:
        print("\n%s" % p)
        for rn,_ in REGS:
            print("  %-8s 0x%08x" % (rn,snap[p][rn]))
    print("\nwrote %s" % out)

main()
