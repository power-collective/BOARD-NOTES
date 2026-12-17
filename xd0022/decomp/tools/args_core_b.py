"""Argument generators for src/mainloop.c (module core_b), used by tools/equiv.py.
Array arguments point into RAMC (0x20001200..0x200013FF): inside equiv's compared RAM window and
unused by the stock firmware, so sorted arrays are compared too."""
import struct

RAMC = 0x20001200


def _arr(r, nbytes):
    return RAMC + (r.randrange(0, 0x200 - nbytes) & ~7)


def _n(r):
    return r.choice([0, 1, 2, 3, 4, 4, 4, 5, 6, 8, 8, 8, 10, 12, r.small()])


def _float(r):
    return r.choice([struct.unpack('<I', struct.pack('<f', r.uniform(2.5, 4.5)))[0],
                     struct.unpack('<I', struct.pack('<f', r.uniform(0, 10)))[0],
                     0x40400000, 0x40800000, 0, 0x80000000, r.getrandbits(32)])


ARGS = {
    'fn_08007830': lambda r: [48000000, 0],
    'fn_08007c60': lambda r: [RAMC + r.randrange(0, 0x100), r.small(),
                              r.choice([0, 1, 12, 0xFFFF, 0x10000, 0x1FFFE, 0x20005, r.small()])],
    'fn_08009c20': lambda r: [r.choice([0, 1, 2, 10, 200])],
    'fn_08009c34': lambda r: [r.choice([0, 1, 0x14, 0x50, 200, 500, r.small()])],
    'fn_080092e8': lambda r: [_arr(r, 64), _n(r)],
    'fn_08009758': lambda r: [_arr(r, 128), _n(r)],
    'fn_08009ee0': lambda r: [_arr(r, 128), r.choice([0, 1, 2, 3, r.small()]), _n(r)],
    'fn_08009fb0': lambda r: [_float(r)],
}

_FLASH_RMW = ('with random state some HAL handle .Instance (e.g. the never-fixed-up handle '
              '0x200009B4, or any handle when equiv skips the fix-ups) points into flash, and the HAL '
              'de-init / stop routines then read-modify-write flash words whose contents differ '
              'between the two images because code moved (every differing write is to 0x0800xxxx). '
              'tools/core_b_cov.py (sleep, board scenarios, HAL de-inits stubbed) passes.')
KNOWN = {
    'fn_08008288': _FLASH_RMW,
    'fn_0800a02c': _FLASH_RMW,
    'fn_0800ab2c': 'stock never initialises GPIO_InitTypeDef.Pull and so writes PUPDR from a stale '
                   'stack word (random in this test, at a different offset in the C frame). On the '
                   'device the word is always 0: the only caller fn_08008288 runs fn_08006888 just '
                   'before, whose struct has Pull = 0 at that address; the C sets GPIO_NOPULL. '
                   'fn_08008288 / fn_0800a02c (which contain that real call sequence) pass, and '
                   'tools/core_b_cov.py checks it with a planted stack.',
}
