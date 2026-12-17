"""equiv.py argument generators and known test artefacts for the `modes` module (src/ui.c,
src/fire.c). tools/modes_cov.py is the directed harness."""
import struct

TIM1, TIM3 = 0x40012C00, 0x40000400


def _f(x):
    return struct.unpack('<I', struct.pack('<f', x))[0]


def _target(r):
    # the callers pass 3.45 / 3.25 / 3.0 V; also sweep the plausible range
    # (and odd ones: negative targets reach the >1000 clamp, NaNs the ARMCC compare order)
    return r.choice([_f(r.choice([3.45, 3.25, 3.0, 0.0, 1.0, 4.2, 9.9, -4.0, -0.0])),
                     _f(r.uniform(0, 10)), _f(r.uniform(-10, 0)), 0x7FC00000, 0xFFC00000,
                     r.getrandbits(32)])


ARGS = {
    'fn_08009000': lambda r: [r.choice([TIM1, TIM3]), r.small()],
    'fn_08009004': lambda r: [r.choice([TIM1, TIM3]), r.small()],
    'fn_08006a5c': lambda r: [r.choice([TIM1, TIM3]), r.small()],
    'fn_08008258': lambda r: [r.small() & 0xFFFF],
    'fn_08008274': lambda r: [r.small() & 0xFFFF],
    'fn_08008230': lambda r: [r.small() & 0xFFFF],
    'fn_08002074': lambda r: [r.byte()],
    'fn_080097d4': lambda r: [_target(r)],
}

KNOWN = {
    'fn_08009d50': 'fill_rect (fn_08006428, display) points DMA1_Channel3 CMAR at a stack buffer; '
                   'gcc\'s frame for fn_08009d50 is 8 bytes deeper than ARMCC\'s, so the logged '
                   'CMAR value differs by 8. tools/modes_cov.py (display stubbed) passes',
}
