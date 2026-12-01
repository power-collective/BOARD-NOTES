#!/usr/bin/env python3
"""Dump 64KB internal flash in segments (stock fw gates SWD; reconnect per segment)."""
import sys, time, io, contextlib, hashlib
sys.path.insert(0,'/Users/name/blackmagic/py32-board-tools/n32g031-tools')
from pyrsp_n32g031 import N32G031
DEV='/dev/cu.usbmodem1101'
OUT=sys.argv[1] if len(sys.argv)>1 else 'xd0011_flash.bin'
BASE=0x08000000; SIZE=64*1024; SEG=4096

def connect(tries=60):
    for a in range(tries):
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                return N32G031(device=DEV, verbose=False)
        except Exception: time.sleep(0.25)
    raise RuntimeError("connect failed")

def main():
    d=connect(); data=bytearray()
    try:
        with contextlib.redirect_stdout(io.StringIO()): d.halt()
        off=0
        while off < SIZE:
            got=None
            for attempt in range(8):
                try:
                    with contextlib.redirect_stdout(io.StringIO()):
                        d.halt()
                        got=d.dump_memory(BASE+off, SEG)
                    if got and len(got)==SEG: break
                    got=None
                except Exception:
                    try: d.close()
                    except Exception: pass
                    d=connect()
            if got is None:
                print("FAILED at 0x%08x" % (BASE+off)); return 1
            data+=got; off+=SEG
            print("  0x%08x  %5d/%d KB" % (BASE+off, off//1024, SIZE//1024), flush=True)
    finally:
        try: d.close()
        except Exception: pass
    open(OUT,'wb').write(bytes(data))
    print()
    print("wrote %s  %d bytes  md5=%s" % (OUT, len(data), hashlib.md5(data).hexdigest()))
    nonff=sum(1 for b in data if b!=0xFF)
    last=max((i for i,b in enumerate(data) if b!=0xFF), default=-1)
    print("populated: %d bytes (%.1f%%), last non-FF at 0x%04x" % (nonff,100*nonff/len(data),last))
    return 0

sys.exit(main())
