"""Per-image constants for the XD0011 firmware.

m1 : ../xd0011_flash.bin, module #1 (UID 30110636 30303439 7a390f36), dumped 2026-09-21 and again
     2026-12-17 (identical).
"""
import os
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
V = {
    'm1': dict(img='xd0011_flash.bin', app_end=0x080093B4, table=0x08009294, switch8=0x08005CD6, rodata=0x08007C8C),
}
for k, v in V.items():
    v['path'] = os.path.join(ROOT, v['img'])
    v.setdefault('rodata', v['table'])
    v.setdefault('extra_funcs', ())
def get(name=None):
    name = name or os.environ.get('V', 'm1')
    return name, V[name]
