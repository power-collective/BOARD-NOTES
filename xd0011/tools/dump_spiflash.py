#!/usr/bin/env python3
"""
Dump the external SPI NOR (GT25Q80A / GD25Q80, 1MB) on the N32G031 XD0011 board.

Uses an on-target shellcode reader (tools/spiflash/spiflash_n32.bin): one SWD
round-trip per byte would take hours and overrun the watchdog, so the shellcode
reads a chunk at full SPI speed into RAM and the host slurps it over SWD.

IMPORTANT: the stock firmware only powers up SPI2 during a flash access. The bus
must be live (SPI2_CTRL1 SPE=1) before the shellcode runs, or reads return junk.
This script waits for that condition.

Usage:
  dump_spiflash.py --jedec              read the chip ID only (safe check first)
  dump_spiflash.py out.bin [--size N]   dump (default 1MB)
"""
import sys, time, io, contextlib, hashlib, struct, argparse
sys.path.insert(0,'/Users/name/blackmagic/py32-board-tools/n32g031-tools')
from pyrsp_n32g031 import N32G031

DEV='/dev/cu.usbmodem1101'
SC   = 'tools/spiflash/spiflash_n32.bin'
SC_ADDR  = 0x20001000
CFG_ADDR = 0x20001100
DEST     = 0x20001200       # chunk buffer. MUST stay below the firmware stack:
                            # initial SP = 0x200019b8, so anything above that is live stack.
CHUNK    = 0x400            # 1KB/run; dest 0x20001200+0x400 = 0x20001600, clear of SP
SPI2_CTRL1 = 0x40014400
MAGIC = 0x5F1A5F1A

def connect(budget=240):
    t0=time.time()
    while time.time()-t0 < budget:
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                d=N32G031(device=DEV, verbose=False); d.halt()
            return d
        except Exception: time.sleep(0.15)
    raise RuntimeError("no SWD connect in %ds — wake the board (puff/charger)"%budget)

def spi_live(d):
    try: return (d.read_u32(SPI2_CTRL1) >> 6) & 1
    except Exception: return 0

def wait_spi(d, budget=60):
    """Stock fw enables SPI2 only during flash access; catch it live."""
    t0=time.time()
    while time.time()-t0 < budget:
        if spi_live(d):
            return True, d
        time.sleep(0.05)
        try:
            with contextlib.redirect_stdout(io.StringIO()): d.resume(); time.sleep(0.05); d.halt()
        except Exception:
            try: d.close()
            except Exception: pass
            d=connect()
    return spi_live(d)==1, d

def run_sc(d, op, addr, length, _sc_cache=[]):
    if not _sc_cache: _sc_cache.append(open(SC,'rb').read())
    sc=_sc_cache[0]
    for attempt in range(6):
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                d.halt()
                # Re-store every run: a previous run left the core sitting on a bkpt,
                # and any stale state in the cfg block would be re-consumed.
                d.rsp.store(sc, SC_ADDR)
                if d.dump_memory(SC_ADDR, len(sc)) != sc:
                    raise RuntimeError("shellcode verify failed")
                d.write_u32(CFG_ADDR+0x04, addr)
                d.write_u32(CFG_ADDR+0x08, length)
                d.write_u32(CFG_ADDR+0x0C, DEST)
                d.write_u32(CFG_ADDR+0x10, 0)
                d.write_u32(CFG_ADDR+0x14, op)
                d.write_u32(CFG_ADDR+0x00, MAGIC)
                d.write_register('pc', SC_ADDR|1)
                d.resume()
            # shellcode is fast; give it a moment then halt and check status
            time.sleep(0.05 + length*2e-5)
            with contextlib.redirect_stdout(io.StringIO()):
                d.halt(); st=d.read_u32(CFG_ADDR+0x10)
            if st==2:
                with contextlib.redirect_stdout(io.StringIO()):
                    data=d.dump_memory(DEST, length)
                    # Park the PC off the bkpt so the next run starts clean.
                    d.write_u32(CFG_ADDR+0x00, 0)
                    d.write_register('pc', SC_ADDR|1)
                return data, d
            # status != 2: give it longer once before treating as a failure
            time.sleep(0.15)
            with contextlib.redirect_stdout(io.StringIO()):
                d.halt(); st=d.read_u32(CFG_ADDR+0x10)
            if st==2:
                with contextlib.redirect_stdout(io.StringIO()):
                    data=d.dump_memory(DEST, length)
                    d.write_u32(CFG_ADDR+0x00, 0); d.write_register('pc', SC_ADDR|1)
                return data, d
        except Exception:
            try: d.close()
            except Exception: pass
            d=connect()
    return None, d

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument('out', nargs='?', default='ext_spiflash.bin')
    ap.add_argument('--jedec', action='store_true')
    ap.add_argument('--size', type=lambda x:int(x,0), default=1024*1024)
    ap.add_argument('--resume', action='store_true',
                    help='append to an existing partial dump instead of restarting')
    a=ap.parse_args()

    d=connect()
    try:
        print("SWD up. SPI2_CTRL1 = 0x%08x (SPE=%d)" % (d.read_u32(SPI2_CTRL1), spi_live(d)))
        ok,d = wait_spi(d)
        print("SPI2 live: %s" % ok)
        if not ok:
            print("\nSPI2 never came up. The stock firmware powers it only during a flash")
            print("access — trigger one (puff / display update) while this runs.")
            return 1

        jd,d = run_sc(d, 1, 0, 3)
        if jd is None: print("JEDEC read failed"); return 1
        print("JEDEC ID: %s" % ' '.join('%02X'%b for b in jd))
        known={b'\xc8\x40\x14':'GigaDevice GD25Q80 (1MB)', b'\xc4\x60\x14':'GT25Q80A (1MB)'}
        print("  -> %s" % known.get(bytes(jd), 'unrecognised — check before trusting the dump'))
        if a.jedec: return 0
        if bytes(jd) in (b'\x00\x00\x00', b'\xff\xff\xff'):
            print("  !! all-%02X: bus not really live. Aborting." % jd[0]); return 1

        out=bytearray(); off=0
        if a.resume:
            try:
                out=bytearray(open(a.out,'rb').read())
                off=len(out) - (len(out) % CHUNK)   # drop any partial trailing chunk
                out=out[:off]
                print("resuming from 0x%06x (%d KB already captured)" % (off, off//1024))
            except FileNotFoundError:
                print("no existing %s; starting fresh" % a.out)
        print("\ndumping %d bytes in %d-byte chunks..." % (a.size, CHUNK))
        t0=time.time(); start_off=off
        while off < a.size:
            n=min(CHUNK, a.size-off)
            chunk,d = run_sc(d, 0, off, n)
            if chunk is None:
                print("\nFAILED at 0x%06x" % off); break
            out+=chunk; off+=n
            if (off % 0x8000)==0 or off>=a.size:
                el=time.time()-t0
                done=off-start_off
                print("  0x%06x  %4d/%d KB  %.0fs  (%.1f KB/s)" %
                      (off, off//1024, a.size//1024, el, (done/1024)/el if el else 0), flush=True)
                open(a.out,'wb').write(bytes(out))   # checkpoint so a kill loses <32KB
    finally:
        try: d.close()
        except Exception: pass

    if out:
        open(a.out,'wb').write(bytes(out))
        print("\nwrote %s  %d bytes  md5=%s" % (a.out,len(out),hashlib.md5(bytes(out)).hexdigest()))
        nz=sum(1 for b in out if b not in (0x00,0xFF))
        print("non-trivial bytes: %d (%.1f%%)" % (nz, 100*nz/len(out)))
    return 0

sys.exit(main())
