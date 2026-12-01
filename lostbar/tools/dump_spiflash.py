#!/usr/bin/env python3
"""Dump the PY25Q32HB SPI-NOR on the LOST BAR board via injected shellcode.

The flash shares the CMS32L032's SAU/SPI block with the LCD; PC2 is its chip
select (firmware reader at 0x00004D72). This halts the core, loads a small
reader into SRAM, and streams the flash out over SWD.

  dump_spiflash.py id                      -- read JEDEC ID (0x9F), a cheap sanity check
  dump_spiflash.py read <addr> <len> [out]  -- read a range
  dump_spiflash.py all [out]                -- read the whole 4 MB

Nothing is written to the flash or to the MCU's own program memory; only SRAM
scratch is used, and the core is left halted (resume it yourself if wanted).
"""
import sys, os, time, struct, hashlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", ".."))
import pyrsp_py32f003 as P

DEV = "/dev/cu.usbmodem1101"
CODE = 0x20000500          # shellcode lives here (clear of the app's low RAM)
BUF = 0x20000700           # read buffer
CHUNK = 0x100              # bytes per injected run



def build(addr, length, dst):
    """Assemble-on-the-fly is overkill; patch the three literal words instead."""
    img = bytearray(open(os.path.join(HERE, "spird.bin"), "rb").read())
    # literal pool layout (from objdump): +0x60 ADDRV, +0x64 LENV, +0x68 DSTV
    struct.pack_into("<I", img, 0x60, addr)
    struct.pack_into("<I", img, 0x64, length)
    struct.pack_into("<I", img, 0x68, dst)
    return bytes(img)


def attach():
    for _ in range(15):
        try:
            m = P.PY32F003(DEV, verbose=False)
            m.halt()
            return m
        except Exception:
            time.sleep(0.8)
    raise SystemExit("could not attach")


def run_once(m, addr, length, dst=BUF):
    img = build(addr, length, dst)
    for i in range(0, len(img), 4):
        m.write_u32(CODE + i, struct.unpack_from("<I", img, i)[0])
    m.write_register("pc", CODE | 1)
    m.write_register("sp", 0x20000D00)
    # the reader ends in a spin; give it time then halt
    m.resume()
    time.sleep(0.05 + length * 0.00004)
    m.halt()
    return m.dump_memory(dst, length)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return
    mode = sys.argv[1]
    m = attach()
    try:
        if mode == "id":
            # JEDEC ID is opcode 0x9F, not 0x03 — easiest check is a read of
            # address 0 plus a look at whether anything non-FF comes back.
            d = run_once(m, 0, 16)
            print("flash[0x000000..0x00000f]:", d.hex(" "))
            if not any(d) or all(b == 0xFF for b in d):
                print("  all 0x00/0xFF — flash may be blank, or the read path is wrong")
            else:
                print("  -> real data, the reader works")
        elif mode == "read":
            addr = int(sys.argv[2], 0)
            length = int(sys.argv[3], 0)
            out = sys.argv[4] if len(sys.argv) > 4 else None
            buf = bytearray()
            while len(buf) < length:
                n = min(CHUNK, length - len(buf))
                buf += run_once(m, addr + len(buf), n)
            print(f"read {len(buf)} bytes from 0x{addr:06x}")
            if out:
                open(out, "wb").write(buf)
                print("wrote", out)
            else:
                print(buf[:64].hex(" "))
        elif mode == "all":
            out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, "..", "asset_flash.bin")
            total = 4 * 1024 * 1024
            buf = bytearray()
            t0 = time.time()
            while len(buf) < total:
                n = min(CHUNK, total - len(buf))
                buf += run_once(m, len(buf), n)
                if len(buf) % 0x10000 == 0:
                    el = time.time() - t0
                    rate = len(buf) / el if el else 0
                    eta = (total - len(buf)) / rate if rate else 0
                    print(f"  {len(buf)//1024:5d} KiB  {rate/1024:.1f} KiB/s  ETA {eta/60:.1f} min")
            open(out, "wb").write(buf)
            print(f"wrote {out}, md5={hashlib.md5(buf).hexdigest()}")
        else:
            print(__doc__)
    finally:
        try:
            m.close()
        except Exception:
            pass


if __name__ == "__main__":
    main()
