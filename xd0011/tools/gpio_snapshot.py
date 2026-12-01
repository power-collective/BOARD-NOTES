#!/usr/bin/env python3
"""
Live-poll every GPIO port register and diff against the XD0011_NTMB_V1.2 reference
values published by winner10920 (see ../REFERENCE_winner10920.md, "original peripherals").
"""
import sys, time, io, contextlib, json
sys.path.insert(0,'/Users/name/blackmagic/py32-board-tools/n32g031-tools')
from pyrsp_n32g031 import N32G031
DEV='/dev/cu.usbmodem1101'

PORTS={'GPIOA':0x40010800,'GPIOB':0x40010C00,'GPIOC':0x40011000,'GPIOF':0x40011C00}
REGS=[('PMODE',0x00),('POTYPE',0x04),('SR',0x08),('PUPD',0x0C),('PID',0x10),
      ('POD',0x14),('PBSC',0x18),('PLOCK',0x1C),('AFL',0x20),('AFH',0x24),
      ('PBC',0x28),('DS',0x2C)]

# Reference values from the winner10920 doc. None = not published / unreadable there.
REF={
 'GPIOA':{'PMODE':0x69a9293c,'POTYPE':0x00000000,'SR':0x00008f66,'PUPD':0x24004100,
          'PID':0x00009b80,'POD':0x00009120,'PBSC':0,'PLOCK':0,
          'AFL':0xf23fffff,'AFH':0xf00f000f,'PBC':0,'DS':0x00000068},
 'GPIOB':{'PMODE':0xfffe5981,'POTYPE':0x00000010,'SR':0x0000ffe8,'PUPD':0x00000014,
          'PID':0x000000cc,'POD':0x000000c8,'PBSC':0,'PLOCK':0,
          'AFL':0xff0f0fff,'AFH':0xfffffff5,'PBC':0,'DS':0x00000100},
 'GPIOC':{'PMODE':0x0c000000,'POTYPE':0x00000000,'SR':0x00002000,'PUPD':0x50000000,
          'PID':0x0000c000,'POD':0x00000000,'PBSC':0,'PLOCK':0,
          'AFL':0x00000000,'AFH':0xfff00000,'PBC':0,'DS':0x00000000},
 'GPIOF':{'PMODE':0x0000f03f,'POTYPE':0x00000000,'SR':None,'PUPD':0x00000000,
          'PID':0x00000000,'POD':0x00000000,'PBSC':0,'PLOCK':0,
          'AFL':0xff000fff,'AFH':0x00000000,'PBC':0,'DS':0x00000000},
}
MODE={0:'IN',1:'OUT',2:'AF',3:'ANALOG'}   # N32G031 PMODE: 2 bits/pin
PUPD={0:'-',1:'PU',2:'PD',3:'??'}

def connect(tries=60):
    for a in range(tries):
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                return N32G031(device=DEV, verbose=False)
        except Exception: time.sleep(0.25)
    raise RuntimeError("connect failed")

def main():
    d=connect(); snap={}
    try:
        with contextlib.redirect_stdout(io.StringIO()):
            d.halt()
            # make sure every port is clocked before reading, else reads return 0
            try: d.enable_gpio_clocks()
            except Exception: pass
            pc=d.read_pc()
        print("halted at PC=0x%08x" % pc); print()
        for pname,base in PORTS.items():
            vals={}
            for rn,off in REGS:
                with contextlib.redirect_stdout(io.StringIO()):
                    vals[rn]=d.read_u32(base+off)
            snap[pname]=vals
    finally:
        try: d.close()
        except Exception: pass

    print("="*78)
    print("REGISTER DIFF vs winner10920 XD0011_NTMB_V1.2 reference")
    print("="*78)
    for p in PORTS:
        print("\n%s (0x%08X)" % (p,PORTS[p]))
        print("  %-8s %12s %12s   %s" % ("reg","live","reference","status"))
        for rn,_ in REGS:
            live=snap[p][rn]; ref=REF[p].get(rn)
            if ref is None: st="(not published)"; refs="--"
            elif live==ref: st="match"; refs="0x%08x"%ref
            else: st="** DIFFERS (xor 0x%08x)"%(live^ref); refs="0x%08x"%ref
            print("  %-8s   0x%08x %12s   %s" % (rn,live,refs,st))

    print("\n"+"="*78)
    print("PER-PIN DECODE (live)")
    print("="*78)
    for p in PORTS:
        v=snap[p]
        print("\n%s:" % p)
        for pin in range(16):
            m=(v['PMODE']>>(pin*2))&3
            pu=(v['PUPD']>>(pin*2))&3
            od=(v['POTYPE']>>pin)&1
            idr=(v['PID']>>pin)&1
            odr=(v['POD']>>pin)&1
            af=(v['AFL']>>(pin*4))&0xF if pin<8 else (v['AFH']>>((pin-8)*4))&0xF
            # reference mode for the same pin
            rm=(REF[p]['PMODE']>>(pin*2))&3 if REF[p]['PMODE'] is not None else None
            flag='' if rm is None or rm==m else '   <== MODE DIFFERS (ref %s)'%MODE[rm]
            print("  %s%-2d  %-6s pupd=%-2s %s in=%d out=%d af=%-2d%s" %
                  (p[-1],pin,MODE[m],PUPD[pu],'OD' if od else 'PP',idr,odr,af,flag))
    json.dump(snap, open('snapshot_live_1.json','w'), indent=1)
    print("\nwrote snapshot_live_1.json")

main()
