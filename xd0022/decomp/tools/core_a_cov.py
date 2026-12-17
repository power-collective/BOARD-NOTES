"""Directed equivalence for src/board.c (core_a module): equiv.py's emulator with realistic state
planted per trial, for the paths random state cannot reach.

    $PY tools/core_a_cov.py [N]        (after `$PY tools/equiv.py src/board.c` has built both images)

What it plants / patches (identically in both builds):
  * battery floats around every ladder threshold (exact value, +-1 ulp, +-0, negatives, NaN, Inf,
    denormals) with levels 0..6, so each hysteresis edge and the ARMCC compare ordering are hit;
  * the sampler state machine at every counter boundary (0/1/3/4/7/8/10/11/1000/1001);
  * the switch ladder around 299/300/2000/2001/3200/3201 with debounce counters around 20/40/60000;
  * cut-off: resting voltage around 370000/390000, battery around the thresholds;
  * coil measurement with ADC values that give both the 9.9 and the computed result;
  * fn_08009c20 (ms wait on the TIM16 ISR) is entered with r0 = 0 so it returns at once;
  * calls into the main loop / ADC init / NVIC_SystemReset end the trial ('stop:<name>'), so the
    work done before them (vector copy, RAM) is compared;
  * HAL_IWDG_Init / HAL_LPTIM_Init are stubbed to return OK or ERROR to reach Error_Handler;
  * the SPI1 TX DMA handle gets a valid channel / DMA base so HAL_DMA_Init/DeInit run through.
Compared: ending, r0 (non-void), ordered MMIO writes and read addresses, SRAM 0x20000000..0x200013FF
(when both return or stop). Words holding the address of the same function count as equal."""
import sys, struct, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv as E
from unicorn import UcError, UC_HOOK_CODE
from unicorn.arm_const import *

ia = E.load_image('build/baseline'); ib = E.load_image('build/eq_board')
sa = E.symbols('build/baseline/app.elf'); sb = E.symbols('build/eq_board/app.elf')
rev_a = {v & ~1: k for k, v in sa.items() if 0x08000000 <= v < 0x08010000}
rev_b = {v & ~1: k for k, v in sb.items() if 0x08000000 <= v < 0x08010000}

FIX = dict(E.HANDLE_FIXUPS)
FIX[0x200009B4] = 0x40020030          # hdma_spi1_tx -> DMA1_Channel3
FIX[0x200009F0] = 0x40020000          #   .DmaBaseAddress -> DMA1
E.HANDLE_FIXUPS = FIX


def w8(uc, a, v): uc.mem_write(a, struct.pack('<B', v & 0xFF))
def w16(uc, a, v): uc.mem_write(a, struct.pack('<H', v & 0xFFFF))
def w32(uc, a, v): uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))
def wf(uc, a, f): uc.mem_write(a, struct.pack('<f', f))


class Emu(E.Emu):
    def __init__(self, image, syms):
        super().__init__(image)
        self.syms = syms

    def run2(self, seed, entry, args, limit, plant, stops=(), zero_arg=(), stubs=None):
        uc, r = self.uc, E.R(seed)
        uc.mem_write(E.FLASH[0], self.image)
        uc.mem_write(0x1FFF0000, E.fill(r, 0x1000, False))
        uc.mem_write(0x20000000, E.fill(r, 0x2000, True))
        for a_, v_ in E.HANDLE_FIXUPS.items():
            uc.mem_write(a_, struct.pack('<I', v_))
        blob = E.fill(r, 0x400 * len(self.BLOCKS), True)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        plant(uc, E.R(seed ^ 0x1234))
        self.wlog, self.rlog = [], []
        stopped = []
        addr_stop = {self.syms[n] & ~1: n for n in stops}
        addr_zero = {self.syms[n] & ~1 for n in zero_arg}
        addr_stub = {self.syms[n] & ~1: v for n, v in (stubs or {}).items()}

        def on_code(uc_, addr, size, _):
            if addr in addr_stop:
                stopped.append(addr_stop[addr]); uc_.emu_stop()
            elif addr in addr_zero:
                uc_.reg_write(UC_ARM_REG_R0, 0)
            elif addr in addr_stub:
                uc_.reg_write(UC_ARM_REG_R0, addr_stub[addr])
                uc_.reg_write(UC_ARM_REG_PC, uc_.reg_read(UC_ARM_REG_LR))
        hooks = []
        for a in list(addr_stop) + list(addr_zero) + list(addr_stub):
            hooks.append(uc.hook_add(UC_HOOK_CODE, on_code, begin=a, end=a))
        regs = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
        for i, reg in enumerate(regs):
            uc.reg_write(reg, args[i] if i < len(args) else 0)
        for reg in (UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R12):
            uc.reg_write(reg, 0xDEAD0000)
        uc.reg_write(UC_ARM_REG_SP, E.SP0)
        uc.reg_write(UC_ARM_REG_LR, E.RET_MAGIC | 1)
        end = 'return'
        try:
            uc.emu_start(entry | 1, E.RET_MAGIC, count=limit)
            if stopped:
                end = 'stop:' + stopped[0]
            elif uc.reg_read(UC_ARM_REG_PC) & ~1 != E.RET_MAGIC:
                end = 'limit'
        except UcError as e:
            end = 'fault:%s' % e
        for h in hooks:
            uc.hook_del(h)
        res = type('Result', (), {})()
        res.end, res.wlog, res.rlog = end, self.wlog, self.rlog
        res.r0 = uc.reg_read(UC_ARM_REG_R0)
        res.ram = bytes(uc.mem_read(E.RAM_CMP[0], E.RAM_CMP[1] - E.RAM_CMP[0]))
        return res


ea, eb = Emu(ia, sa), Emu(ib, sb)


def compare(A, B, void):
    why = []
    if A.end != B.end:
        why.append('end %s vs %s' % (A.end, B.end))
    if A.end == 'return' and B.end == 'return' and A.r0 != B.r0 and not void:
        why.append('r0 %08x vs %08x' % (A.r0, B.r0))
    wa, wb = list(A.wlog), list(B.wlog)
    for i in range(min(len(wa), len(wb))):
        (xa, na, va), (xb, nb, vb) = wa[i], wb[i]
        if xa == xb and va != vb and rev_a.get(va & ~1) is not None and rev_a.get(va & ~1) == rev_b.get(vb & ~1):
            wb[i] = wa[i]
    ra, rb = A.rlog, B.rlog
    if A.end == 'limit' or B.end == 'limit':
        k = min(len(wa), len(wb)); wa, wb = wa[:k], wb[:k]
        k = min(len(ra), len(rb)); ra, rb = ra[:k], rb[:k]
    if wa != wb:
        why.append('MMIO writes differ (%d/%d)' % (len(wa), len(wb)))
    if ra != rb:
        why.append('MMIO reads differ (%d/%d)' % (len(ra), len(rb)))
    if A.ram != B.ram and A.end == B.end and not A.end.startswith(('limit', 'fault')):
        for off in range(0, len(A.ram), 4):
            x, y = A.ram[off:off + 4], B.ram[off:off + 4]
            if x != y:
                va, vb = struct.unpack('<I', x)[0], struct.unpack('<I', y)[0]
                if not (rev_a.get(va & ~1) is not None and rev_a.get(va & ~1) == rev_b.get(vb & ~1)):
                    why.append('RAM %08x: %08x vs %08x' % (E.RAM_CMP[0] + off, va, vb))
                    break
    return why


# ---- planting helpers --------------------------------------------------------------------
VBAT_EDGES = [2.4, 2.5, 3.47, 3.53, 3.59, 3.65, 3.71, 3.77, 3.81, 3.87, 3.93, 3.99]


def f_near(r):
    """a float32 bit pattern near a ladder threshold, or a special value"""
    k = r.random()
    if k < 0.7:
        v = r.choice(VBAT_EDGES)
        bits = struct.unpack('<I', struct.pack('<f', v))[0] + r.choice([-2, -1, 0, 0, 1, 2])
        # the double compare is against the double constant: also try exact double-rounding cases
        return bits
    return r.choice([0, 0x80000000, 0x7F800000, 0xFF800000, 0x7FC00000, 0xFFC00000, 1, 0x80000001,
                     0x00800000, 0x40800000, 0xC0600000, 0x3F800000, r.getrandbits(32)])


def p_ladder(uc, r):
    w8(uc, 0x200001F8, r.choice([0, 1, 2, 3, 4, 5, 6, 0xFF, r.byte()]))
    w32(uc, 0x20000214, f_near(r))
    w8(uc, 0x200000F8, r.choice([0, 1, 2, 3, 4, 5]))
    w8(uc, 0x20000151, r.choice([13, 13, 0, 12, r.byte()]))
    w8(uc, 0x200000DD, r.choice([0, 8, 0xF7, 0xFF]))
    w8(uc, 0x200000D6, r.choice([0, 1, 2, 3, 4, 13, 14, r.byte()]))


def p_sampler(uc, r):
    p_ladder(uc, r)
    w8(uc, 0x200000F9, r.choice([0, 1, 2, 3, 4, r.byte()]))
    w32(uc, 0x200000FC, r.choice([0, 1, 2, 3, 4, 6, 7, 8, 9, 10, 11, 999, 1000, 1001]))
    w32(uc, 0x20000208, r.choice([0, 1, 353000, 370000, 400000, r.getrandbits(32)]))
    w8(uc, 0x20000144, r.choice([0, 1, 2]))
    for i in range(8):                     # plausible double samples
        uc.mem_write(0x20000258 + 8 * i, struct.pack('<d', 3.3 + r.random()))


def p_hold(uc, r):
    p_sampler(uc, r)
    w8(uc, 0x200000D8, r.choice([0, 0x20, 0xDF, 0xFF, r.byte()]))
    w8(uc, 0x20000100, r.choice([0, 1, 2]))
    w16(uc, 0x20000102, r.choice([0, 1249, 1250, 1251, 0xFFFF]))


def p_switch(uc, r):
    w8(uc, 0x200000DB, r.choice([0, 0x20, 0x80, 0xA0, r.byte()]))
    w8(uc, 0x200000DC, r.choice([0, 0x40, 0x80, 0xC0, r.byte()]))
    w16(uc, 0x200002D0, r.choice([0, 299, 300, 301, 1999, 2000, 2001, 3199, 3200, 3201, 4095, 0xFFFF]))
    for a in (0x20000124, 0x20000126, 0x20000128):
        w16(uc, a, r.choice([0, 19, 20, 21, 39, 40, 41, 59999, 60000, 60001, 0xFFFF]))
    w8(uc, 0x200000D6, r.choice([0, 4, 5, 7, r.byte()]))
    w8(uc, 0x20000218, r.choice([0, 1, 2, 3]))


def p_cutoff(uc, r):
    w32(uc, 0x2000011C, r.choice([369999, 370000, 370001, 389999, 390000, 390001, 0, 0xFFFFFFFF]))
    w32(uc, 0x20000208, r.choice([284999, 285000, 285001, 289999, 290000, 290001, 299999, 300000,
                                  300001, 0, 0xFFFFFFFF]))
    w8(uc, 0x200000D8, r.choice([0, 0x10, 0x20, 0x30, 0xFF, r.byte()]))


def p_dma(uc, r):
    p_cutoff(uc, r)
    vref = r.choice([0, 1, 1489, 1500, 0xFFFF, 0x8000])
    batt = r.choice([0, 1900, 2300, 2048, 0xFFFF])
    for i, v in enumerate([r.getrandbits(12), r.getrandbits(12), r.getrandbits(12), batt, vref]):
        w16(uc, 0x2000037C + 2 * i, v)


def p_dead(uc, r):
    w32(uc, 0x20000214, f_near(r) if r.random() < 0.3 else
        struct.unpack('<I', struct.pack('<f', r.choice([2.4, 2.5])))[0] + r.choice([-1, 0, 1]))
    w8(uc, 0x200000DA, r.choice([0, 0x40, 0xBF, 0xFF]))
    w8(uc, 0x200000D6, r.choice([0, 0, 1, r.byte()]))


def p_coil(uc, r):
    batt = r.choice([1700, 2000, 2300, 2600, 0, 0xFFFF])
    sense = r.choice([0, 100, 1800, 2000, 2300, 2600, 4095, batt, batt + 20])
    vref = r.choice([1489, 1500, 1, 0, 0xFFFF])
    w16(uc, 0x200002D6, batt)
    w16(uc, 0x200002D2, sense)
    w16(uc, 0x200002D4, r.choice([sense, 0, 2000]))
    w16(uc, 0x200002D8, vref)


def p_pvd(uc, r):
    w32(uc, 0x40007014, r.choice([0, 0x800, 0xFFFFFFFF, 0xFFFFF7FF]))
    w8(uc, 0x200000D8, r.choice([0, 0x20, 0xDF, 0xFF]))


def p_coilwatch(uc, r):
    w8(uc, 0x200000D8, r.choice([0, 0x10, 0xEF, 0xFF]))
    w8(uc, 0x200000D9, r.choice([0, 2, 0xFD, 0xFF]))
    w16(uc, 0x200002D2, r.choice([0, 999, 1000, 1001, 0xFFFF]))
    w16(uc, 0x200002D4, r.choice([0, 999, 1000, 1001, 0xFFFF]))
    w16(uc, 0x2000013E, r.choice([0, 29, 30, 31, 0xFFFF]))


def p_drawwin(uc, r):
    w16(uc, 0x20000248, r.choice([0, 699, 700, 701, 0xFFFF]))
    w16(uc, 0x2000024A, r.choice([0, 119, 120, 121, 0xFFFF]))
    w16(uc, 0x2000024C, r.choice([0, 49, 50, 51, 0xFFFF]))
    w16(uc, 0x2000024E, r.choice([0, 29, 30, 31, 0xFFFF]))
    w8(uc, 0x200000D8, r.choice([0, 2, 0xFD, 0xFF]))


def p_gpioa(uc, r):
    w32(uc, 0x50000010, r.choice([0, 0x04, 0x40, 0x42, 0x02, 0x44, 0xFFFF, r.getrandbits(16)]))
    w8(uc, 0x200000DD, r.choice([0, 8, 0xF7, 0xFF]))
    w8(uc, 0x200000DB, r.choice([0, 1, 0xFE, 0xFF]))


def p_hist(uc, r):
    w8(uc, 0x20000114, r.choice([0, 1, 6, 7, 8, 9, 0xFF]))
    w8(uc, 0x200000D8, r.choice([0, 0x10, 0xEF, 0xFF]))


def p_154c(uc, r):
    w8(uc, 0x20000144, r.choice([0, 1, 2]))
    w8(uc, 0x200000DD, r.choice([0, 8, 0xF7, 0xFF]))


def p_fade(uc, r):
    w16(uc, 0x200001C2, r.choice([0, 1, 10, 20, 100, 0xFFFF, r.getrandbits(16)]))
    w16(uc, 0x200001C4, r.choice([0, 1, 199, 200, 201, 0xFFFF]))


def p_iwdg(uc, r):
    w32(uc, 0x4000300C, 0)


def p_none(uc, r):
    pass


def p_boot(uc, r):
    p_sampler(uc, r)
    for i in range(8):
        w16(uc, 0x200002DC + 2 * i, r.choice([0, 2000, 2300, 0xFFFF, r.getrandbits(16)]))


RET_CB = 0x0800FFF1
SCEN = [
    # name, plant, args(r), void, extra kwargs
    ('main', p_none, lambda r: [], False, dict(stops=['fn_0800a518'])),
    ('fn_08000e58', p_none, lambda r: [], True, dict(stops=['fn_08000a24'])),
    ('fn_08000fd4', p_boot, lambda r: [], True, dict(zero_arg=['fn_08009c20'])),
    ('fn_080017bc', p_ladder, lambda r: [], True, {}),
    ('fn_08001008', p_ladder, lambda r: [], True, {}),
    ('fn_08001218', p_sampler, lambda r: [], True, {}),
    ('fn_08000f74', p_hold, lambda r: [], True, {}),
    ('fn_08003258', p_switch, lambda r: [], True, {}),
    ('fn_080016f8', p_cutoff, lambda r: [300000, 290000, 285000], True, {}),
    ('DMA1_Channel1_IRQHandler', p_dma, lambda r: [], True, {}),
    ('fn_08006400', p_dma, lambda r: [], False, {}),
    ('fn_08006ae4', p_dead, lambda r: [], True, {}),
    ('fn_08006b90', p_coil, lambda r: [], False, {}),
    ('fn_08006dac', p_coil, lambda r: [], False, {}),
    ('fn_080047d8', p_pvd, lambda r: [], True, {}),
    ('fn_08002760', p_coilwatch, lambda r: [], True, dict(stops=['fn_0800727c'])),
    ('fn_080027bc', p_drawwin, lambda r: [], True, {}),
    ('fn_080027f8', p_drawwin, lambda r: [], True, {}),
    ('fn_08006b5c', p_gpioa, lambda r: [], True, {}),
    ('fn_08003218', p_gpioa, lambda r: [], True, {}),
    ('HAL_GPIO_EXTI_Callback', p_gpioa, lambda r: [r.choice([1, 2, 4, 8, 0])], True, {}),
    ('fn_08001620', p_hist, lambda r: [], True, {}),
    ('fn_0800154c', p_154c, lambda r: [], True, {}),
    ('fn_0800347c', p_ladder, lambda r: [], True, {}),
    ('fn_08001330', p_fade, lambda r: [r.choice([1, 2, 5, 10, 0, 0xFFFFFFFF]), RET_CB], True, {}),
    ('fn_08001378', p_fade, lambda r: [r.choice([1, 2, 5, 10, 0, 0xFFFFFFFF]), RET_CB], True, {}),
    ('fn_080013c0', p_none, lambda r: (lambda a: [a, a if r.random() < 0.5 else a + 4,
                                                  r.choice([0, 1, 4, 64, 300])])(0x20000400), False, {}),
    ('fn_08006448', p_none, lambda r: [0, 0, r.choice([0, 1, 2, 3, 4, 7])], True, {}),
    ('fn_08006888', p_none, lambda r: [], True, {}),
    ('iwdg_init', p_iwdg, lambda r: [], True, dict(stops=['Error_Handler'])),
    ('iwdg_init', p_none, lambda r: [], True,
     dict(stops=['Error_Handler'], stubs={'HAL_IWDG_Init': 1})),
    ('lptim_init', p_none, lambda r: [], True, dict(stops=['Error_Handler'])),
    ('lptim_init', p_none, lambda r: [], True,
     dict(stops=['Error_Handler'], stubs={'HAL_LPTIM_Init': 1})),
]


def main():
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 400
    only = sys.argv[2:]
    bad = 0
    for i, (name, plant, args, void, kw) in enumerate(SCEN):
        if only and name not in only:
            continue
        fails, ends, first = 0, {}, None
        for t in range(n):
            seed = 7000003 * (i + 1) + t
            ar = args(E.R(seed ^ 0x77))
            A = ea.run2(seed, sa[name], ar, 2000000, plant, **kw)
            B = eb.run2(seed, sb[name], ar, 2000000, plant, **kw)
            k = A.end.split(':')[0] if not A.end.startswith('stop') else A.end
            ends[k] = ends.get(k, 0) + 1
            why = compare(A, B, void)
            if why:
                fails += 1
                first = first or (t, why)
        tag = name + (' [%s]' % ','.join('%s=%s' % kv for kv in kw.get('stubs', {}).items()) if kw.get('stubs') else '')
        print('%-40s %s %d/%d differ   endings %s' % (tag, 'OK  ' if not fails else 'FAIL', fails, n,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        bad += fails > 0
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
