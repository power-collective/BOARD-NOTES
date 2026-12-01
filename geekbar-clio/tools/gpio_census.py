#!/usr/bin/env python3
"""Every gpio_write(port,mask,level) and HAL_GPIO_Init(port,{pin,mode,pull}) call site."""
import re,sys,struct
d=open('dumps/flash.bin','rb').read()
lines=[l for l in open('dumps/flash.dis').read().split('\n') if re.match(r'\s*[0-9a-f]+:',l)]
def parse(l):
    m=re.match(r'\s*([0-9a-f]+):\s+[0-9a-f ]+?\s{2,}(\S+)\s*(.*)$',l); return int(m.group(1),16),m.group(2),m.group(3)
ins=[parse(l) for l in lines]
PORT={0x50000000:'GPIOA',0x50000400:'GPIOB',0x50001400:'GPIOF'}
def pool(a): return struct.unpack('<I',d[a-0x08000000:a-0x08000000+4])[0]
lo=int(sys.argv[1],16) if len(sys.argv)>1 else 0; hi=int(sys.argv[2],16) if len(sys.argv)>2 else 0x08010000
def track(i):
    """walk back up to 14 insns tracking r0,r1,r2 and [sp,#4..16]"""
    r={};sp={}
    for j in range(i-1,max(0,i-16),-1):
        a,op,arg=ins[j]
        if op in('bl','pop','bx'): break
        m=re.match(r'r(\d), #(\d+)',arg)
        if op=='movs' and m and 'r%s'%m.group(1) not in r: r['r'+m.group(1)]=int(m.group(2)); continue
        m=re.match(r'r(\d), r(\d), #(\d+)',arg)
        if op=='lsls' and m and m.group(1)==m.group(2):
            k='r'+m.group(1)
            if k in r and isinstance(r[k],int): r[k]=r[k]<<int(m.group(3))
            continue
        m=re.match(r'r(\d), \[pc, #\d+\]\s+@ \(0x([0-9a-f]+)\)',arg)
        if op=='ldr' and m and 'r'+m.group(1) not in r: r['r'+m.group(1)]=pool(int(m.group(2),16)); continue
        m=re.match(r'r(\d), \[sp, #(\d+)\]',arg)
        if op=='str' and m:
            k='r'+m.group(1)
            if k in r and int(m.group(2)) not in sp: sp[int(m.group(2))]=r[k]
            continue
        m=re.match(r'r(\d), #(\d+)',arg)
        if op=='adds' and m and 'r'+m.group(1) in r: r['r'+m.group(1)]+=int(m.group(2))
    return r,sp
for i,(a,op,arg) in enumerate(ins):
    if not(lo<=a<hi) or op!='bl': continue
    t=int(arg.split()[0],16)
    if t==0x08003BE2:
        r,_=track(i); p=PORT.get(r.get('r0'),hex(r.get('r0',0))); m=r.get('r1'); lv=r.get('r2')
        pins=[k for k in range(16) if isinstance(m,int) and m>>k&1] if isinstance(m,int) else '?'
        print('  0x%08X  gpio_write(%s, pins %s, level=%s)'%(a,p,pins,lv))
    elif t==0x08003A1C:
        r,sp=track(i); p=PORT.get(r.get('r0'),hex(r.get('r0',0)))
        pin=sp.get(4); mode=sp.get(8); pull=sp.get(12)
        MODE={0:'IN',1:'OUT',2:'AF',3:'AN',0x10210000:'IT_FALL',0x10110000:'IT_RISE',0x10310000:'IT_BOTH',0x11:'OUT_OD'}
        pins=[k for k in range(16) if isinstance(pin,int) and pin>>k&1] if isinstance(pin,int) else '?'
        print('  0x%08X  GPIO_Init(%s, pins %s, mode=%s, pull=%s)'%(a,p,pins,MODE.get(mode,hex(mode) if isinstance(mode,int) else '?'),{0:'none',1:'up',2:'down'}.get(pull,pull)))
