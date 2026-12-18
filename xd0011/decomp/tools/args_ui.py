# args_ui.py -- argument generators and KNOWN entries for src/ui.c (see tools/equiv.py header)
import struct


def _n(r):
    return r.choice([0, 1, 2, 3, 4, 5, 8, 8, 8, 10, 16, r.randrange(0, 20)])


def _f(x):
    return struct.unpack('<I', struct.pack('<f', x))[0]


def _volts(r):
    # target voltages the firmware uses, values around them, and raw random bit patterns (NaN, inf, ...)
    c = r.random()
    if c < 0.5:
        return _f(r.choice([3.0, 3.3, 3.5, 0.0, 1.0, 4.2, 2.661]))
    if c < 0.85:
        return _f(r.uniform(0.0, 5.0))
    return r.getrandbits(32)


ARGS = {
    # battery gauge frame: 0..6 used; 7..13 still inside the 40x38 tables (juice gauge), beyond that the
    # index would read whatever follows the rodata, which is laid out differently in a C build.
    'fnm1_080020ac': lambda r: [r.choice([0, 1, 2, 3, 4, 5, 6, r.randrange(0, 14)])],
    'filter_trimmed_mean_u16': lambda r: [r.ram_ptr(64), _n(r)],
    'filter_trimmed_mean_u32': lambda r: [r.ram_ptr(96), _n(r)],
    'fnm1_08006100': lambda r: [_volts(r)],
}

# Stack-address artefact (same as the XD0007 ui.c): these functions reach the image blitter / rectangle
# fill (lcd module), which programs DMA CH3/CH5 memory-address registers with the address of a buffer
# on its own stack. gcc gives these callers a 16-byte frame (push {r3,r4,r7,lr} or {r0-r2,lr}) where
# ARMCC used 8 (push {r4,lr} / {r3,lr}), so that one written pointer moves by 8 bytes; every other
# write, read and RAM byte is identical. tools/ui_cov.py masks exactly such stack-window values (and
# logs the byte the DMA would send from there instead) and reports all of them OK, at planted
# thresholds and with the DMA/SPI status flags set so the blits run to the end.
_STACK = 'DMA MADDR = blitter stack address, shifted by the gcc frame size; verified by tools/ui_cov.py'
KNOWN = {f: _STACK for f in ('fnm1_08000f8c', 'fnm1_08005ff4', 'fnm1_080063e4', 'fnm1_08006470',
                             'fnm1_08006654', 'fnm1_08006738', 'fnm1_080070b8', 'fnm1_08007770',
                             'fnm1_08007b38')}

# Pinned real-boot values (include/stale.h): stock never writes some init-struct fields, so its library init
# call reads whatever an earlier call left on the stack. The C port writes the value a real boot gives.
_PIN = ('pinned real-boot value: stock reads uninitialised stack here; the C port pins the value a real boot '
        'gives (include/stale.h; measured by tools/boottrace.py, which is identical stock vs C over 100000 ticks '
        'x 6 seeds, idr-a 0x80/0x88, incl. sleep/wake). Random-state stack therefore differs by design. %s')
KNOWN.update({
    'fnm1_08005e80': _PIN % 'gpio_init_run: its last call draw_exti_init gets GPIO_Pull = 0 on this (boot) path.',
})
