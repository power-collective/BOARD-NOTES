#!/usr/bin/env python3
"""
modes_cov.py -- directed coverage harness for src/ui.c and src/fire.c (complements equiv.py).

    $PY tools/modes_cov.py src/ui.c   [fn ...] [-n 2000]
    $PY tools/modes_cov.py src/fire.c [fn ...] [-n 2000]

Random RAM rarely reaches the deep paths: the UI handlers need a particular state byte, ms timer
edges (1/2/10/1250/2500/3000 ms), the entry flag, the last animation frame; the draw debounce needs
PA2 levels with ms counters around 1/2/20000; the battery code needs 500-step counters at their
edge and a battery voltage around 4.06 V; the regulation needs coil-sense samples around the
2.00 V threshold; the display callees spin on SPI/DMA flags; HAL_ADCEx_Calibration_Start polls.
This harness reuses equiv.py's emulator but
  * plants realistic state per trial (each field drawn from its edge values);
  * stubs the HAL and the other modules' functions: each stub logs (name, args) -- pointer args
    as the bytes they point at -- and returns a per-trial value; fn_08008694 (coil check /
    heater start) randomly sets D8_FIRING like the real one;
  * measures which of the stock function's instructions ran (baseline), so "OK" comes with a
    coverage figure.
Compared between stock asm and the C build: stub call log, peripheral write/read logs, SRAM
afterwards, r0, and how the call ended.
"""
import sys, os, re, glob, struct, argparse, importlib.util
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
from equiv import Emu, R, build, symbols, load_image, fill, HANDLE_FIXUPS, RET_MAGIC, SP0, RAM_CMP
from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import *

# stub name -> logged args: 'v' value, 'b' byte, 'h' halfword, 's' 5th arg on the stack,
# N = pointer to N bytes (logged by content)
ARITY = {
    # HAL
    'HAL_ADCEx_Calibration_Start': 'v', 'HAL_ADC_Init': [0x30], 'HAL_ADC_ConfigChannel': ['v', 8],
    'HAL_ADC_Start_DMA': 'vvv', 'Error_Handler': '', 'delay_loop': 'v',
    'HAL_TIM_PWM_Init': [0x1C], 'HAL_TIM_PWM_ConfigChannel': ['v', 0x1C, 'v'], 'HAL_TIM_PWM_Start': 'vv',
    'HAL_SPI_IRQHandler': 'v',
    # display
    'fn_08003074': '', 'fn_0800638c': '', 'fn_08009ad4': '', 'fn_08006ad0': '', 'fn_08009d38': '',
    'fn_08006428': 'vvvvs', 'fn_08009dc8': '', 'fn_080085c4': '', 'fn_0800a4cc': '',
    'fn_0800907c': '', 'fn_0800791c': '', 'fn_080072e4': '', 'fn_0800146c': '',
    'fn_08002090': 'b', 'fn_08001bf4': 'b', 'fn_0800636c': 'b', 'fn_08008244': 'h',
    'fn_080075a8': '',
    # core
    'fn_08008694': '', 'fn_08007604': '', 'fn_08009fb0': 'v',
}


def w32(uc, a, v): uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))
def w16(uc, a, v): uc.mem_write(a, struct.pack('<H', v & 0xFFFF))
def w8(uc, a, v):  uc.mem_write(a, bytes([v & 0xFF]))
def fbits(x): return struct.unpack('<I', struct.pack('<f', x))[0]


def bits(r, n):
    return r.getrandbits(n)


def plant_state(uc, r):
    ch = r.choice
    w8(uc, 0x200000D6, ch(list(range(14)) * 3 + [14, 0xFF, bits(r, 8)]))          # g_ui_state
    for a in (0x200000D8, 0x200000D9, 0x200000DA, 0x200000DB, 0x200000DC, 0x200000DD):
        w8(uc, a, bits(r, 8))                                                       # flag bytes
    w16(uc, 0x200000E0, ch([0, 1, 2, 3, 9, 10, 11, 12, 1249, 1250, 1251, 2499, 2500, 2501,
                            2999, 3000, 3001, bits(r, 12), bits(r, 16)]))          # g_state_ms
    w8(uc, 0x20000151, ch([13, 13, 12, 0, 14, bits(r, 8)]))                        # g_anim_frame
    w8(uc, 0x200000F9, ch([0, 0, 0, 1, bits(r, 8)]))                               # g_sleeping
    w16(uc, 0x200000F2, ch([0, 1, 1, 2]))                                          # g_draw_poll
    # ADC copy: switch, coil A, coil B, battery, VREFINT
    w16(uc, 0x200002D0, ch([0, 76, 133, 299, 300, 301, 1999, 2000, 2001, 2602, 3199, 3200,
                            3201, 3863, 4095, bits(r, 12), bits(r, 16)]))
    for a in (0x200002D2, 0x200002D4):
        w16(uc, a, ch([0, 1, 1369, 1370, 1371, 1250, 1251, 2000, 4095, bits(r, 12), bits(r, 16)]))
    w16(uc, 0x200002D6, ch([0, 1, 290, 1365, 2047, 2048, 2218, 2219, 2355, 2356, 2979, 4095,
                            bits(r, 12), bits(r, 16)]))
    w16(uc, 0x200002D8, ch([1489, 1623, 1500, bits(r, 12)]))
    w32(uc, 0x20000204, ch([73, 80, 81, 74, 0, bits(r, 8), bits(r, 32)]))         # g_vdd_k
    # battery
    w8(uc, 0x200001F8, ch([0, 1, 2, 3, 4, 5, 5, 5, 6, bits(r, 8)]))               # g_batt_level
    f406 = fbits(4.06)
    w32(uc, 0x20000214, ch([f406 - 1, f406, f406 + 1, fbits(4.35), fbits(3.9), fbits(0.0),
                            0x80000000, 0x7FC00000, 0xFFC00000, 0xFFFFFFFF, 0x7F800000,
                            0xFF800000, 1, bits(r, 32)]))                           # g_batt_v
    w8(uc, 0x200000E3, ch([0, 1, bits(r, 8)]))                                     # g_chg_anim_on
    w8(uc, 0x200000E4, ch([0, 1, 4, 5, 6, bits(r, 8)]))                            # g_chg_level
    w16(uc, 0x200000E6, ch([0, 498, 499, 500, 501, 350, bits(r, 16)]))            # g_chg_ms
    w16(uc, 0x200000E8, ch([0, 499, 500, 501, bits(r, 16)]))                       # g_blink_ms
    w16(uc, 0x200000DE, ch([0, 4, 5, 6, 199, 200, 201, bits(r, 16)]))             # g_unplug_t
    # draw sensor
    w16(uc, 0x20000244, ch([0, 1, 2, 3, 19999, 20000, 20001, bits(r, 16)]))       # g_draw_hi_ms
    w16(uc, 0x20000246, ch([0, 1, 2, 3, 4, bits(r, 16)]))                          # g_draw_lo_ms
    w16(uc, 0x2000024E, ch([0, 1, 29, 30, bits(r, 16)]))                           # g_puff_count
    idr = bits(r, 32)
    w32(uc, 0x50000010, ch([idr | 4, idr & ~4]))                                   # GPIOA IDR (PA2)
    # heater
    w8(uc, 0x20000228, ch([0, 1, bits(r, 8)]))                                     # g_dual
    w8(uc, 0x20000229, ch([0, 1, bits(r, 8)]))                                     # g_coil_sel
    w8(uc, 0x2000022A, ch([0, 1, bits(r, 8)]))                                     # g_boost
    w16(uc, 0x200001FA, ch([0, 1, 100, 999, 1000, 1001, bits(r, 16)]))            # g_fire_t10
    w16(uc, 0x200001FE, ch([0, 1, 100, bits(r, 16)]))
    w32(uc, 0x2000021C, ch([0, 225999, 226000, bits(r, 32)]))                     # g_usage_t10
    w16(uc, 0x20000230, ch([0, 799, 800, bits(r, 16)]))                            # g_single_t10
    # LEDs / backlight
    w8(uc, 0x200001C0, ch([0, 1, 2, 3, 4, 5, 6, 7, bits(r, 8)]))                   # g_led_mode
    w16(uc, 0x2000023E, ch([0, 3999, 4000, 4001, bits(r, 16)]))                    # g_backlight
    w8(uc, 0x20000218, ch([0, 1, 2, bits(r, 8)]))                                  # g_sw_prev
    # ADC calibration status (bits 30/31 = retry)
    w32(uc, 0x40012444, bits(r, 32) & ch([0x3FFFFFFF, 0x7FFFFFFF, 0xBFFFFFFF, 0xFFFFFFFF]))


class CovEmu(Emu):
    def __init__(self, image, syms, under_test, track=None):
        super().__init__(image)
        self.calls, self.ret, self.fx = [], {}, {}
        self.stub_at = {syms[n] & ~1: n for n in ARITY if n in syms and n != under_test}
        self.cov = set()

        def on_code(uc, addr, size, _):
            n = self.stub_at.get(addr)
            if n is None:
                return
            args = []
            regs = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
            for i, kind in enumerate(ARITY[n]):
                if kind == 's':
                    sp = uc.reg_read(UC_ARM_REG_SP)
                    args.append(struct.unpack('<I', bytes(uc.mem_read(sp, 4)))[0])
                    continue
                v = uc.reg_read(regs[i])
                if kind == 'b':
                    v &= 0xFF
                elif kind == 'h':
                    v &= 0xFFFF
                elif kind != 'v':
                    v = bytes(uc.mem_read(v, kind)) if 0x20000000 <= v < 0x20002000 - kind else v
                args.append(v)
            self.calls.append((n, tuple(args)))
            if n in self.fx:
                self.fx[n](uc)
            uc.reg_write(UC_ARM_REG_R0, self.ret.get(n, 0))
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        for a_ in self.stub_at:
            self.uc.hook_add(UC_HOOK_CODE, on_code, begin=a_, end=a_)
        if track:
            lo, hi = track
            def on_cov(uc, addr, size, _):
                self.cov.add(addr)
            self.uc.hook_add(UC_HOOK_CODE, on_cov, begin=lo, end=hi - 1)

    def run2(self, seed, entry, args, limit):
        uc, r = self.uc, R(seed)
        uc.mem_write(0x08000000, self.image)
        uc.mem_write(0x20000000, fill(r, 0x2000, True))
        for a_, v_ in HANDLE_FIXUPS.items():
            w32(uc, a_, v_)
        blob = fill(r, 0x400 * len(self.BLOCKS), True)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        rs = R(seed ^ 0x1234)
        plant_state(uc, rs)
        self.ret = {n: rs.choice([0, 0, 0, 0, 1]) for n in self.stub_at.values()}
        self.ret['fn_08009fb0'] = rs.choice([0, 1, 500, 999, 1000, rs.getrandbits(16)])
        fire = rs.random() < 0.5
        self.fx = {'fn_08008694': (lambda uc_: w8(uc_, 0x200000D8, uc_.mem_read(0x200000D8, 1)[0] | 0x20))
                   if fire else (lambda uc_: None)}
        self.calls, self.wlog, self.rlog = [], [], []
        for i, reg in enumerate([UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]):
            uc.reg_write(reg, args[i] if i < len(args) else rs.small())
        for reg in (UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R12):
            uc.reg_write(reg, 0xDEAD0000)
        uc.reg_write(UC_ARM_REG_SP, SP0)
        uc.reg_write(UC_ARM_REG_LR, RET_MAGIC | 1)
        end = 'return'
        try:
            uc.emu_start(entry | 1, RET_MAGIC, count=limit)
            if uc.reg_read(UC_ARM_REG_PC) & ~1 != RET_MAGIC:
                end = 'limit'
        except UcError:
            end = 'fault'
        ram = bytes(uc.mem_read(RAM_CMP[0], RAM_CMP[1] - RAM_CMP[0]))
        return end, uc.reg_read(UC_ARM_REG_R0), list(self.calls), list(self.wlog), list(self.rlog), ram


def fn_range(elf, name):
    """[start, end) of a function in an ELF: up to the next text symbol"""
    out = equiv.sh('arm-none-eabi-nm -n %s' % elf).split('\n')
    addrs = sorted(set(int(l.split()[0], 16) & ~1 for l in out
                       if len(l.split()) == 3 and l.split()[1] in 'tT'
                       and not l.split()[2].startswith(('L_', '$'))))
    syms = symbols(elf)
    a = syms[name] & ~1
    nxt = next(x for x in addrs if x > a)
    return a, nxt


def code_addrs(elf, lo, hi):
    """instruction addresses in [lo, hi), from objdump (literal pools excluded)"""
    out = equiv.sh('arm-none-eabi-objdump -d --start-address=0x%x --stop-address=0x%x %s' % (lo, hi, elf))
    s = set()
    for ln in out.splitlines():
        m = re.match(r'\s*([0-9a-f]+):\s+([0-9a-f]{4})(?: ([0-9a-f]{4}))?\s+(\S+)', ln)
        if m and not m.group(4).startswith('.word') and not m.group(4).startswith('.short'):
            s.add(int(m.group(1), 16))
    return s


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cfile'); ap.add_argument('funcs', nargs='*')
    ap.add_argument('-n', type=int, default=2000); ap.add_argument('--limit', type=int, default=400000)
    ap.add_argument('--seed', type=int, default=777)
    a = ap.parse_args()
    src = open(os.path.join(equiv.ROOT, a.cfile)).read()
    replaced = re.search(r'REPLACES:(.*?)\*/', src, re.S).group(1).split()
    funcs = a.funcs or replaced
    voids = set(n for n in replaced if re.search(r'^\s*void\s+' + n + r'\s*\(', src, re.M))
    argsmod = {}
    for fn in sorted(glob.glob(os.path.join(equiv.HERE, 'args_*.py'))):
        spec = importlib.util.spec_from_file_location(os.path.basename(fn)[:-3], fn)
        mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(mod)
        argsmod.update(getattr(mod, 'ARGS', {}))
    da, db = build(a.cfile)
    sa, sb = symbols(da + '/app.elf'), symbols(db + '/app.elf')
    ia, ib = load_image(da), load_image(db)
    bad = 0
    for f in funcs:
        lo, hi = fn_range(da + '/app.elf', f)
        ins = code_addrs(da + '/app.elf', lo, hi)
        ea, eb = CovEmu(ia, sa, f, (lo, hi)), CovEmu(ib, sb, f)
        fails, ends, first = 0, {}, None
        for t in range(a.n):
            seed = a.seed * 1000003 + t
            gen = argsmod.get(f)
            args = gen(R(seed ^ 0x5A5A)) if gen else []
            A = ea.run2(seed, sa[f], args, a.limit)
            B = eb.run2(seed, sb[f], args, a.limit)
            ends[A[0]] = ends.get(A[0], 0) + 1
            why = []
            if A[0] != B[0]:
                why.append('end %s/%s' % (A[0], B[0]))
            if A[0] == B[0] == 'return' and A[1] != B[1] and f not in voids:
                why.append('r0 %x/%x' % (A[1], B[1]))
            ca, cb = A[2], B[2]
            if 'limit' in (A[0], B[0]):
                k = min(len(ca), len(cb)); ca, cb = ca[:k], cb[:k]
            if ca != cb:
                k = next((i for i in range(min(len(ca), len(cb))) if ca[i] != cb[i]), min(len(ca), len(cb)))
                why.append('call #%d %s / %s' % (k, ca[k] if k < len(ca) else '-', cb[k] if k < len(cb) else '-'))
            for idx, nm in ((3, 'wr'), (4, 'rd')):
                xa, xb = A[idx], B[idx]
                if 'limit' in (A[0], B[0]):
                    k = min(len(xa), len(xb)); xa, xb = xa[:k], xb[:k]
                if xa != xb:
                    k = next((i for i in range(min(len(xa), len(xb))) if xa[i] != xb[i]), min(len(xa), len(xb)))
                    why.append('mmio %s #%d %s / %s' % (nm, k, xa[k] if k < len(xa) else '-', xb[k] if k < len(xb) else '-'))
            if A[0] == B[0] == 'return' and A[5] != B[5]:
                d = [i for i in range(0, len(A[5]), 4) if A[5][i:i + 4] != B[5][i:i + 4]]
                why.append('RAM ' + ' '.join('%08x' % (RAM_CMP[0] + i) for i in d[:6]))
            if why:
                fails += 1
                first = first or (t, why)
        hit = len(ins & ea.cov)
        print('%-24s %s %d/%d  endings %-22s stock coverage %d/%d%s' % (
            f, 'OK  ' if not fails else 'FAIL', fails, a.n,
            ' '.join('%s=%d' % kv for kv in sorted(ends.items())), hit, len(ins),
            '' if hit == len(ins) else '  missed ' + ' '.join('%x' % x for x in sorted(ins - ea.cov)[:8])))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        bad += fails > 0
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
