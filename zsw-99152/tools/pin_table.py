import sys,time
sys.path.insert(0,'/Users/name/blackmagic/py32-board-tools')
from utils.pyrsp_py32f003 import PY32F003
d=PY32F003(device='/dev/cu.usbmodem1101'); d.rsp.verbose=False
try: d.halt()
except: pass
# union of modes per pin across many frames -> authoritative pin table
GP={'A':0x50000000,'B':0x50000400,'C':0x50000800}
acc={}
for i in range(25):
    d.resume(); time.sleep(0.2); d.halt()
    for p,b in GP.items():
        mo=d.read_u32(b); pu=d.read_u32(b+0x0C); idr=d.read_u32(b+0x10); odr=d.read_u32(b+0x14)
        for pin in range(16):
            k='P%s%d'%(p,pin)
            e=acc.setdefault(k,{'m':set(),'p':set(),'i':set(),'o':set()})
            e['m'].add((mo>>(pin*2))&3); e['p'].add((pu>>(pin*2))&3)
            e['i'].add((idr>>pin)&1); e['o'].add((odr>>pin)&1)
M={0:'IN',1:'OUT',2:'AF',3:'AN'}; P={0:'-',1:'PU',2:'PD',3:'?'}
print('%-5s %-10s %-4s %-6s %-6s'%('PIN','MODE(s)','PULL','IDR','ODR'))
for p in 'ABC':
    for pin in range(16):
        k='P%s%d'%(p,pin); e=acc[k]
        if e['m']=={0} and e['p']=={0} and len(e['i'])==1 and list(e['i'])[0]==0:
            continue
        print('%-5s %-10s %-4s %-6s %-6s'%(k,'/'.join(M[x] for x in sorted(e['m'])),
              '/'.join(P[x] for x in sorted(e['p'])),
              ''.join(str(x) for x in sorted(e['i'])),
              ''.join(str(x) for x in sorted(e['o']))))
d.close()
