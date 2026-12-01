#!/usr/bin/env python3
"""
Extract RGB565 frames from the XD0011 external SPI NOR dump.

Geometry derived from the dump itself, not assumed:
  - width  128 px, from row-stride autocorrelation across four high-detail regions
  - frame  0x14000 bytes = 128 x 320 px, from a perfectly regular band-transition
           period in the entropy profile
  - grid   frames sit at 0x4000 + n*0x14000

Usage: extract_assets.py [--out DIR] [--dump FILE] [--width W] [--height H]
                         [--base OFF] [--stride N] [--count N]
"""
import sys, os, struct, argparse

def rgb565_to_rgb(buf, w, h):
    px = struct.unpack('<%dH' % (w*h), buf[:w*h*2])
    out = bytearray(w*h*3)
    for i, v in enumerate(px):
        r = (v >> 11) & 0x1F; g = (v >> 5) & 0x3F; b = v & 0x1F
        out[i*3+0] = (r*255+15)//31
        out[i*3+1] = (g*255+31)//63
        out[i*3+2] = (b*255+15)//31
    return bytes(out)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dump', default='ext_spiflash.bin')
    ap.add_argument('--out', default='assets_extracted')
    ap.add_argument('--width', type=int, default=128)
    ap.add_argument('--height', type=int, default=320)
    ap.add_argument('--base', type=lambda x: int(x, 0), default=0x4000)
    ap.add_argument('--stride', type=lambda x: int(x, 0), default=0x14000)
    ap.add_argument('--count', type=int, default=0, help='0 = as many as fit')
    ap.add_argument('--byteswap', action='store_true', help='treat frames as big-endian RGB565')
    a = ap.parse_args()

    d = open(a.dump, 'rb').read()
    os.makedirs(a.out, exist_ok=True)
    try:
        from PIL import Image
    except ImportError:
        print("Pillow required: pip install pillow"); return 1

    fsz = a.width * a.height * 2
    n = a.count or (len(d) - a.base) // a.stride
    written = 0
    for i in range(n):
        off = a.base + i*a.stride
        blk = d[off:off+fsz]
        if len(blk) < fsz: break
        if all(b == 0xFF for b in blk):
            continue                      # erased
        if a.byteswap:
            blk = bytes(b for pair in zip(blk[1::2], blk[0::2]) for b in pair)
        img = Image.frombytes('RGB', (a.width, a.height), rgb565_to_rgb(blk, a.width, a.height))
        path = os.path.join(a.out, 'frame_%02d_0x%06X.png' % (i, off))
        img.save(path)
        written += 1
    print("wrote %d frames to %s/ (%dx%d, stride 0x%X from 0x%X)" %
          (written, a.out, a.width, a.height, a.stride, a.base))
    return 0

sys.exit(main())
