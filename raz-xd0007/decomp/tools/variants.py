"""Per-image constants for the three RAZ XD0007 firmware builds.

a  : rz_a.bin  = XD0007_MB_V0.6B dump = n32g031-tools/stock_firmware.bin (YK656-XD0007-A-V2.0, FLASH_FLAG 0xf7fff7ff)
g1 : rz_g1.bin = XD0007_MB_V0.6G1 dump (RAZ-RE repo)
w  : rz_w.bin  = n32g031-tools/stock_firmware_v2.bin with the dump's per-64-byte word rotation undone
                 (FLASH_FLAG 0xffffffff board, "white display")
"""
import os
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
V = {
    'a':  dict(img='rz_a.bin',  app_end=0x08007F68, table=0x08007F30, switch8=0x080058FA, rodata=0x08006DE8),
    'g1': dict(img='rz_g1.bin', app_end=0x08007F8C, table=0x08007F54, switch8=0x08005912, rodata=0x08006E0C),
    'w':  dict(img='rz_w.bin',  app_end=0x080082CC, table=0x08008294, switch8=0x080059DE, rodata=0x08006ECC),
}
for k, v in V.items():
    v['path'] = os.path.join(ROOT, v['img'])
    v.setdefault('rodata', v['table'])
    v.setdefault('extra_funcs', ())
def get(name=None):
    name = name or os.environ.get('V', 'a')
    return name, V[name]
