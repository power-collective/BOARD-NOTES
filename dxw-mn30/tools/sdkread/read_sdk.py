#!/usr/bin/env python3
"""Test whether the CORE can read the SDK-protected flash region that the
debugger sees as zeros, by running a copy loop on the target itself.

Scratch RAM is chosen ABOVE the live stack. Check SP first (XD0011 lesson:
scratch inside the stack corrupts the target and fails intermittently).

  shellcode @ 0x20000B00 (40 bytes)
  config    @ 0x20000C00
  dest      @ 0x20000D00

Usage: read_sdk.py [src] [len]      default: 0x08000000 0x100
"""
import sys, time, io, contextlib, hashlib
sys.path.insert(0,'/Users/name/blackmagic/py32-board-tools')
from pyrsp_py32f003 import PY32F003

DEV='/dev/cu.usbmodem1101'
SC_ADDR=0x20000B00; CFG=0x20000C00; DEST=0x20000D00
MAGIC=0x5DA55DA5

def connect(timeout=900):
    t0=time.time()
    while time.time()-t0 < timeout:
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                d=PY32F003(device=DEV, verbose=False); d.halt()
            return d
        except Exception:
            time.sleep(0.25)
    raise RuntimeError("no SWD wake window; press the button / draw on the board")

def main():
    src = int(sys.argv[1],0) if len(sys.argv)>1 else 0x08000000
    ln  = int(sys.argv[2],0) if len(sys.argv)>2 else 0x100
    sc  = open('/tmp/sdkread.bin','rb').read()

    d=connect()
    with contextlib.redirect_stdout(io.StringIO()):
        sp=d.read_register('sp'); pc=d.read_pc()
    print("PC=0x%08x  SP=0x%08x"%(pc,sp))
    if SC_ADDR < sp:
        print("WARNING: scratch 0x%08x is BELOW SP 0x%08x (stack region!)"%(SC_ADDR,sp))

    # baseline: what the DEBUGGER sees for this range
    with contextlib.redirect_stdout(io.StringIO()):
        dbg=d.dump_memory(src, min(ln,64))
    print("debugger sees [%s...] (%d zero of %d)"%(
        ' '.join('%02x'%b for b in dbg[:16]), sum(1 for b in dbg if b==0), len(dbg)))

    # load shellcode + config
    with contextlib.redirect_stdout(io.StringIO()):
        for i in range(0,len(sc),4):
            w=int.from_bytes(sc[i:i+4].ljust(4,b'\0'),'little')
            d.write_u32(SC_ADDR+i, w)
        back=d.dump_memory(SC_ADDR,len(sc))
    if bytes(back)!=sc:
        print("SHELLCODE VERIFY FAILED"); return 1
    print("shellcode verified at 0x%08x (%d bytes)"%(SC_ADDR,len(sc)))

    with contextlib.redirect_stdout(io.StringIO()):
        d.write_u32(CFG+0x00, MAGIC)
        d.write_u32(CFG+0x04, src)
        d.write_u32(CFG+0x08, ln)
        d.write_u32(CFG+0x0C, DEST)
        d.write_u32(CFG+0x10, 0)
        for i in range(0, ln, 4): d.write_u32(DEST+i, 0xA5A5A5A5)  # poison
        d.write_register('pc', SC_ADDR)
        d.resume()
    time.sleep(0.5)
    with contextlib.redirect_stdout(io.StringIO()):
        d.halt()
        st=d.read_u32(CFG+0x10); npc=d.read_pc()
        out=d.dump_memory(DEST, ln)
    print("status=%d  PC after=0x%08x"%(st,npc))
    print("core read [%s...]"%' '.join('%02x'%b for b in out[:16]))
    zeros=sum(1 for b in out if b==0); pois=sum(1 for b in out if b==0xA5)
    print("  %d zeros, %d still-poison, %d other, of %d"%(zeros,pois,ln-zeros-pois,ln))
    if pois==ln:
        print("=> shellcode did NOT run")
    elif zeros==ln:
        print("=> CORE IS ALSO BLOCKED: protected region reads as zeros from the core too")
    else:
        print("=> *** CORE CAN READ IT *** SDK protection filters the debug port only")
        open('/tmp/sdk_region.bin','wb').write(bytes(out))
        print("   saved /tmp/sdk_region.bin  md5=%s"%hashlib.md5(bytes(out)).hexdigest())
    return 0

sys.exit(main())
