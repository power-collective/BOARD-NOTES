#!/usr/bin/env python3
"""Capture N settled frames of GPIO+periph state while firmware runs free."""
import sys, time
sys.path.insert(0,'/Users/name/glasgow2')
from pyrsp.rsp import CortexM3
from pyrsp.utils import stop_reply

rsp = CortexM3(port='/dev/cu.usbmodem1101', verbose=False)
REGS = {
 'A_MODER':0x50000000,'A_IDR':0x50000010,'A_ODR':0x50000014,
 'B_MODER':0x50000400,'B_IDR':0x50000410,'B_ODR':0x50000414,
 'F_MODER':0x50001400,'F_IDR':0x50001410,'F_ODR':0x50001414,
 'ADC_CHSELR':0x40012428,'ADC_DR':0x40012440,'ADC_CR':0x40012408,
 'SPI1_SR':0x40013008,'SPI2_SR':0x40003808,
}
def rd(a):
    return int.from_bytes(rsp.dump(4,a),'little') if isinstance(rsp.dump(4,a),(bytes,bytearray)) else None
frames=[]
n=int(sys.argv[1]) if len(sys.argv)>1 else 20
for i in range(n):
    rsp.run(setpc=False)
    time.sleep(0.25)
    rsp.stop()
    f={k:rd(v) for k,v in REGS.items()}
    frames.append(f)
    print(i, ' '.join('%s=%08X'%(k,v) for k,v in f.items()), flush=True)
rsp.run(setpc=False)
print('\n=== per-key variation ===')
for k in REGS:
    vals={f[k] for f in frames}
    if len(vals)>1:
        print('  %-12s VARIES: %s'%(k,' '.join('%08X'%v for v in sorted(vals))))
    else:
        print('  %-12s const  %08X'%(k,frames[0][k]))
