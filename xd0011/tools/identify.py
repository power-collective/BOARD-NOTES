#!/usr/bin/env python3
"""Identify the attached board: CPUID, DBGMCU, UID, flash vectors, clock tree."""
import sys, time, io, contextlib
sys.path.insert(0,'/Users/name/blackmagic/py32-board-tools/n32g031-tools')
from pyrsp_n32g031 import N32G031

DEV='/dev/cu.usbmodem1101'

def connect(tries=40):
    for a in range(tries):
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                return N32G031(device=DEV, verbose=False)
        except Exception:
            time.sleep(0.3)
    raise RuntimeError("could not connect (stock fw gates SWD ~1s after boot; retry)")

def main():
    d=connect()
    try:
        d.halt()
        print("== identity ==")
        print("PC        = 0x%08x" % d.read_pc())
        print("CPUID     = 0x%08x" % d.read_u32(0xE000ED00))
        d.enable_flitf_clock()
        print("DBGMCU_ID = 0x%08x" % d.read_u32(0x1FFFF508))
        uid=[d.read_u32(0x1FFFF4FC+4*i) for i in range(3)]
        print("UID       = %s" % ' '.join('%08x'%u for u in uid))
        ucid=[d.read_u32(0x1FFFF4D0+4*i) for i in range(4)]
        print("UCID      = %s" % ' '.join('%08x'%u for u in ucid))
        print()
        print("== flash vectors ==")
        print("SP        = 0x%08x" % d.read_u32(0x08000000))
        print("Reset     = 0x%08x" % d.read_u32(0x08000004))
        print("NMI       = 0x%08x" % d.read_u32(0x08000008))
        print("HardFault = 0x%08x" % d.read_u32(0x0800000C))
        print()
        print("== option bytes / protection ==")
        try:
            print("FLASH_OBR = 0x%08x" % d.read_u32(0x4002201C))
            print("FLASH_WRP = 0x%08x" % d.read_u32(0x40022020))
        except Exception as e: print("  err", e)
        print()
        print("== clock tree ==")
        RCC=0x40021000
        for off,nm in ((0x00,'CTRL'),(0x04,'CFG'),(0x14,'AHBPCLKEN'),(0x18,'APB2PCLKEN'),(0x1C,'APB1PCLKEN'),(0x20,'LSCTRL')):
            print("RCC_%-10s = 0x%08x" % (nm, d.read_u32(RCC+off)))
        cfg=d.read_u32(RCC+0x04)
        print("  -> SCLKSW=%d PLLSRC=%d PLLMULFCT=%d (HSI x%d) AHBPRES=%d" %
              (cfg&3,(cfg>>24)&1,(cfg>>16)&0xF,((cfg>>16)&0xF)+3,(cfg>>4)&0xF))
        print("  -> HSITRIM=%d" % ((d.read_u32(RCC)>>3)&0x1F))
        print("FLASH_AC   = 0x%08x" % d.read_u32(0x40022000))
    finally:
        try: d.close()
        except Exception: pass

if __name__=='__main__': main()
