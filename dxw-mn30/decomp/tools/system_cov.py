#!/usr/bin/env python3
"""system_cov.py -- directed equivalence checks for src/system.c that random states cannot reach.

    $PY tools/system_cov.py            # builds via equiv.build(), then runs the directed cases

1. sys_sleep_until_wake (sleep loop). Unicorn stops at the WFI inside HAL_PWR_EnterSTOPMode, so equiv.py only
   sees the first pass up to STOP. Here the WFI at 0x080018F2 (asm HAL code, identical in both builds)
   is patched to a NOP in both images, and the GPIOF input is changed at the k-th IWDG refresh, so the
   wake tests and the loop-back run: every PF1/PF2/PF3 level x stored level x iteration count.
2. adc_init (ADC set-up). The stub return of hidden 0x08000E88 is a hash of r0-r3; the C build has
   different scratch in r2/r3, so equiv.py sees different returns. Here 0x08000E88 returns a forced
   value (0, 1, 3, 0xFFFFFFFF) so both the OK and the error-handler paths are compared.
3. HAL_TIM_PeriodElapsedCallback with every combination of the channel flags and the sense-pin levels on TIM14.
"""
import sys, os, struct, itertools
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import equiv
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_PC, UC_ARM_REG_LR

WFI_AT = 0x080018F2 - 0x08000000


def patched(d):
    img = bytearray(equiv.load_image(d))
    assert img[WFI_AT:WFI_AT + 2] == b'\x30\xbf', 'WFI not at 0x080018F2'
    img[WFI_AT:WFI_AT + 2] = b'\x00\xbf'
    return bytes(img)


class Emu(equiv.Emu):
    force = {}          # hidden addr -> r0
    on_call = None      # fn(emu, addr) run at each hidden call

    def on_hidden(self, uc, addr, size, _):
        super().on_hidden(uc, addr, size, _)
        if addr in self.force:
            uc.reg_write(UC_ARM_REG_R0, self.force[addr])
        if self.on_call:
            self.on_call(self, addr)


def compare(tag, A, B):
    why = []
    if A.end != B.end:
        why.append('end %s vs %s' % (A.end, B.end))
    lim = 'limit' in (A.end, B.end)       # no wake: both loop forever; compare the common prefix
    for nm, xa, xb in (('MMIO write', A.wlog, B.wlog), ('MMIO read', A.rlog, B.rlog), ('hidden', A.hlog, B.hlog)):
        if lim:
            k = min(len(xa), len(xb)); xa, xb = xa[:k], xb[:k]
        if xa != xb:
            k = equiv.first_diff(xa, xb)
            why.append('%s #%d: %r vs %r' % (nm, k, xa[k] if k < len(xa) else '-', xb[k] if k < len(xb) else '-'))
    if A.ram != B.ram and not lim:
        why.append('RAM differs')
    return why


def main():
    da, db = equiv.build('src/system.c')
    sa = equiv.symbols(da + '/app.elf')
    ea, eb = Emu(patched(da)), Emu(patched(db))
    fails = total = 0

    # 1. sleep loop
    ends = {}
    for idr0, idr1, e2, b128, k in itertools.product(range(16), (0, 2, 4, 8, 6), (0, 1, 2), (0, 1, 2), (1, 2, 4)):
        def setup(uc, r):
            uc.mem_write(0x20000238, struct.pack('<I', 0x40012400))
            uc.mem_write(0x200001A8, struct.pack('<I', 0x40007C00))
            uc.mem_write(0x50001410, struct.pack('<I', idr0))
            uc.mem_write(0x200000E2, bytes([e2]))
            uc.mem_write(0x20000128, bytes([b128]))
        st = {'n': 0}

        def on_call(emu, addr):
            if addr == 0x08001738:           # IWDG refresh: change the inputs at the k-th wake
                st['n'] += 1
                if st['n'] == k:
                    emu.uc.mem_write(0x50001410, struct.pack('<I', idr1))
        res = []
        for e in (ea, eb):
            st['n'] = 0
            e.on_call = on_call
            res.append(e.run(7 + idr0, sa['sys_sleep_until_wake'], [], 20000, True, setup))
            e.on_call = None
        total += 1
        ends[res[0].end] = ends.get(res[0].end, 0) + 1
        w = compare('sleep', *res)
        if w:
            fails += 1
            if fails < 5:
                print('sleep idr0=%x idr1=%x e2=%d b=%d k=%d: %s' % (idr0, idr1, e2, b128, k, ' | '.join(w)))
    print('sys_sleep_until_wake  directed: %d cases, endings %s' % (total, ends))

    # 2. ADC init: both return paths of hidden 0x08000E88
    n = 0
    for v in (0, 1, 3, 0xFFFFFFFF):
        for seed in range(50):
            ea.force = eb.force = {0x08000E88: v}
            A = ea.run(seed, sa['adc_init'], [], 20000, seed & 1)
            B = eb.run(seed, sa['adc_init'], [], 20000, seed & 1)
            n += 1; total += 1
            w = compare('adc', A, B)
            if w:
                fails += 1
                print('adc ret=%x seed=%d: %s' % (v, seed, ' | '.join(w)))
    ea.force = eb.force = {}
    print('adc_init  directed: %d cases (forced 0x08000E88 return 0/1/3/-1)' % n)

    # 3. TIM14 sense check: all flag x pin combinations
    n = 0
    for f2, f3, f4, f6, idr in itertools.product((0, 1, 2), (0, 1, 2), (0, 1, 2), (0, 1), range(0, 64, 4)):
        def setup(uc, r):
            uc.mem_write(0x200001F8, struct.pack('<I', 0x40002000))
            uc.mem_write(0x200000F2, bytes([f2, f3, f4]))
            uc.mem_write(0x200000F6, bytes([f6]))
            uc.mem_write(0x50000010, struct.pack('<I', idr))
        A = ea.run(idr, sa['HAL_TIM_PeriodElapsedCallback'], [0x200001F8], 50000, True, setup)
        B = eb.run(idr, sa['HAL_TIM_PeriodElapsedCallback'], [0x200001F8], 50000, True, setup)
        n += 1; total += 1
        w = compare('tim14', A, B)
        if w:
            fails += 1
            if fails < 5:
                print('tim14 %d%d%d f6=%d idr=%x: %s' % (f2, f3, f4, f6, idr, ' | '.join(w)))
    print('HAL_TIM_PeriodElapsedCallback  directed: %d TIM14 cases' % n)
    print('%s: %d/%d directed cases differ' % ('OK' if not fails else 'FAIL', fails, total))
    sys.exit(1 if fails else 0)


if __name__ == '__main__':
    main()
