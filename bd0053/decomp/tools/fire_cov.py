#!/usr/bin/env python3
"""
fire_cov.py -- coverage harness for src/fire.c / src/power.c (complements tools/equiv.py).

    python3 tools/fire_cov.py src/fire.c [fn ...] [-n 2000]

Random machine state cannot reach most of the firing/ADC code: thresholds sit in narrow
windows of g_adc_avg (3350..3650 mV), HAL polling loops spin forever on plain-memory
peripherals, and the config-page checks hang in Error_Handler. This harness reuses equiv.py's
emulator but
  * plants scenario values (RAM variables, ADC DMA samples, GPIO IDR, flash page) per trial, and
  * stubs HAL / other-module functions: the stub logs (name, r0..r3) -- pointer args into the
    stack are logged as the 32 bytes they point at -- and returns a per-trial value.
Compared between stock asm and the C build: the stub call log, peripheral write/read logs, SRAM
afterwards, r0, and how the call ended.
"""
import sys, os, random, struct, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
from equiv import Emu, R, build, symbols, load_image, fill, HANDLE_FIXUPS, RET_MAGIC, SP0, RAM_CMP
from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import *

STUBS = ['HAL_ADCEx_Calibration_Start', 'HAL_ADC_Init', 'HAL_NVIC_SetPriority', 'HAL_NVIC_EnableIRQ',
         'HAL_NVIC_DisableIRQ', 'HAL_ADC_AnalogWDGConfig', 'HAL_ADC_ConfigChannel', 'HAL_ADC_Start_DMA',
         'HAL_DMA_Init', 'HAL_DMA_DeInit', 'HAL_SYSCFG_4498_', 'HAL_TIM_PWM_Init',
         'HAL_TIM_PWM_ConfigChannel', 'HAL_TIM_PWM_Start', 'HAL_FLASH_Unlock', 'HAL_FLASH_Lock',
         'HAL_FLASH_Program', 'HAL_FLASHEx_Erase', 'Error_Handler', 'delay_loop', 'HAL_DMA_IRQHandler',
         'boost_fire_tick', 'ui_tick', 'fire_bar_tick', 'show_status', 'liquid_remaining_pct']
# argument registers that carry meaning: 'v' = value, N = pointer, compare N bytes it points at
ARITY = {'HAL_ADCEx_Calibration_Start': 'v', 'HAL_ADC_Init': 'v', 'HAL_NVIC_SetPriority': 'vvv',
         'HAL_NVIC_EnableIRQ': 'v', 'HAL_NVIC_DisableIRQ': 'v', 'HAL_ADC_AnalogWDGConfig': ['v', 20],
         'HAL_ADC_ConfigChannel': 'vv', 'HAL_ADC_Start_DMA': 'vvv', 'HAL_DMA_Init': 'v',
         'HAL_DMA_DeInit': 'v', 'HAL_SYSCFG_4498_': 'v', 'HAL_TIM_PWM_Init': 'v',
         'HAL_TIM_PWM_ConfigChannel': 'vvv', 'HAL_TIM_PWM_Start': 'vv', 'HAL_FLASH_Unlock': '',
         'HAL_FLASH_Lock': '', 'HAL_FLASH_Program': 'vvv', 'HAL_FLASHEx_Erase': [12, 4],
         'Error_Handler': '', 'delay_loop': 'v', 'HAL_DMA_IRQHandler': 'v', 'boost_fire_tick': '',
         'ui_tick': 'v', 'fire_bar_tick': '', 'show_status': '', 'liquid_remaining_pct': 'v', 'cfg_save': 'v',
         'cfg_erase_page': '', 'cfg_blank_check': '', 'cfg_program': '', 'cfg_verify': '',
         'coil_sense': ''}
# stubbed only when the function under test is not the stub itself
STUBS_OUTER = ['cfg_save', 'cfg_erase_page', 'cfg_blank_check', 'cfg_program', 'cfg_verify',
               'coil_sense']

def w32(uc, a, v): uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))
def w16(uc, a, v): uc.mem_write(a, struct.pack('<H', v & 0xFFFF))
def w8(uc, a, v):  uc.mem_write(a, bytes([v & 0xFF]))

def mv(r):
    return r.choice([r.randrange(2500, 4400), r.randrange(2900, 3700), 0, 2949, 2950, 3000, 3099, 3100,
                     3349, 3350, 3449, 3450, 3649, 3650, r.getrandbits(16), r.getrandbits(32)])

def sense(r):
    return r.choice([r.randrange(0, 0x1000), r.randrange(3600, 4096), 0, 400, 401, 3699, 3700,
                     4080, 4081, 4095, r.getrandbits(16)])

def dma(uc, r):
    for i in range(16):
        w16(uc, 0x20000368 + 2 * i, sense(r) if r.random() < 0.8 else r.randrange(1000, 1800))

def sc_fire(uc, r):
    w32(uc, 0x200000CC, r.getrandbits(32) | (1 if r.random() < 0.9 else 0))
    w32(uc, 0x20000104, r.choice([0, 0, 0, 50, 100, 150, 4950, 9000, 49, 99, 8998, 8999, 9001,
                                  r.randrange(0, 10000), 50 * r.randrange(0, 200), r.getrandbits(32)]))
    w8(uc, 0x200000F2, r.choice([0, 1, 2, 2, r.getrandbits(8)]))
    w32(uc, 0x200000E8, r.getrandbits(32))
    w32(uc, 0x200000EC, r.getrandbits(32) & ~(1 if r.random() < 0.7 else 0))
    w32(uc, 0x20000130, mv(r))
    w32(uc, 0x20000110, r.choice([0, 1699999, 1700000, 1999999, 2000000, r.randrange(0, 3000000),
                                  r.getrandbits(32)]))
    a = r.randrange(0, 40); w16(uc, 0x20000114, a)
    w16(uc, 0x20000116, max(0, a + r.randrange(-7, 3)))
    w8(uc, 0x20000118, r.randrange(0, 12))
    w8(uc, 0x2000014D, r.randrange(0, 14))
    w32(uc, 0x50000010, r.getrandbits(32))            # GPIOA IDR (PA3 puff)

def sc_prefire(uc, r):
    w32(uc, 0x20000130, mv(r))
    w16(uc, 0x2000011A, r.choice([0, 0, 1, 50, 100]))
    w32(uc, 0x200000EC, r.getrandbits(32))
    dma(uc, r)

def sc_dma(uc, r):
    dma(uc, r)

def sc_lowbatt(uc, r):
    w32(uc, 0x20000130, mv(r))
    w8(uc, 0x20000118, r.randrange(0, 12))

def sc_cfg(uc, r):
    page = [0x55AA55AA, r.getrandbits(32), 0x12345678] + [0xFFFFFFFF] * 29
    t = r.random()
    if t < 0.3:
        page = [0xFFFFFFFF] * 32
    elif t < 0.5:
        page[r.randrange(0, 3)] = r.getrandbits(32)
    page[1] = r.choice([page[1], 100000, 100001, 0, 4419085])
    if r.random() < 0.1:
        page[r.randrange(0, 32)] = r.getrandbits(32)
    uc.mem_write(0x0800F000, struct.pack('<32I', *page))
    t = r.random()
    if t < 0.8:                                       # RAM image == page (verify passes) ...
        uc.mem_write(0x20000490, struct.pack('<32I', *page))
        if t < 0.4:                                   # ... except one word
            w32(uc, 0x20000490 + 4 * r.randrange(0, 32), r.getrandbits(32))

def sc_vref(uc, r):
    for i in range(4):
        w16(uc, 0x20000368 + 8 * i, r.choice([0, 1, 1170, 1755, 4095, 4096, r.randrange(1000, 2000),
                                              r.getrandbits(16)]))

SCEN = {
    'fire_mode': sc_fire, 'prefire_check': sc_prefire, 'coil_sense': sc_prefire,
    'adc_trimmed_mean': sc_dma, 'HAL_ADC_ConvHalfCpltCallback': sc_dma, 'fire_batt_ok': sc_lowbatt,
    'cfg_blank_check': sc_cfg, 'cfg_verify': sc_cfg, 'cfg_save': sc_cfg, 'cfg_load': sc_cfg,
    'cfg_program': sc_cfg, 'cfg_erase_page': sc_cfg, 'vdd_mv': sc_vref,
}


class CovEmu(Emu):
    def __init__(self, image, syms, under_test):
        super().__init__(image)
        self.calls = []
        self.ret = {}
        names = STUBS + [n for n in STUBS_OUTER if n != under_test]
        self.stub_at = {syms[n] & ~1: n for n in names if n in syms and n != under_test}
        def on_code(uc, addr, size, _):
            n = self.stub_at.get(addr)
            if n is None:
                return
            args = []
            for reg, kind in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), ARITY[n]):
                v = uc.reg_read(reg)
                if kind != 'v':
                    v = bytes(uc.mem_read(v, kind)) if 0x20000000 <= v < 0x20002000 else v
                args.append(v)
            self.calls.append((n, tuple(args)))
            uc.reg_write(UC_ARM_REG_R0, self.ret.get(n, 0))
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        for a in self.stub_at:
            self.uc.hook_add(UC_HOOK_CODE, on_code, begin=a, end=a)

    def run2(self, seed, entry, args, limit, scen):
        uc, r = self.uc, R(seed)
        uc.mem_write(0x08000000, self.image)
        uc.mem_write(0x20000000, fill(r, 0x2000, True))
        for a_, v_ in HANDLE_FIXUPS.items():
            w32(uc, a_, v_)
        blob = fill(r, 0x400 * len(self.BLOCKS), True)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        rs = R(seed ^ 0x1234)
        if scen:
            scen(uc, rs)
        self.ret = {n: rs.choice([0, 0, 0, 0, 1]) for n in self.stub_at.values()}
        self.ret['liquid_remaining_pct'] = rs.choice([0, 4, 5, 6, 50, 100])
        self.ret['coil_sense'] = rs.choice([0, 299, 300, 800, 2200, 2201, 9999])
        self.ret['HAL_FLASH_Program'] = rs.choice([0, 0, 0, 1])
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
        except UcError as e:
            end = 'fault'
        ram = bytes(uc.mem_read(RAM_CMP[0], RAM_CMP[1] - RAM_CMP[0]))
        return end, uc.reg_read(UC_ARM_REG_R0), list(self.calls), list(self.wlog), list(self.rlog), ram


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cfile'); ap.add_argument('funcs', nargs='*')
    ap.add_argument('-n', type=int, default=2000); ap.add_argument('--limit', type=int, default=200000)
    a = ap.parse_args()
    import re, glob, importlib.util
    src = open(os.path.join(equiv.ROOT, a.cfile)).read()
    replaced = re.search(r'REPLACES:(.*?)\*/', src, re.S).group(1).split()
    funcs = a.funcs or replaced
    voids = set(n for n in replaced if re.search(r'^\s*(__attribute__\(\([^)]*\)\)\s*)?void\s+' + n + r'\s*\(', src, re.M))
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
        ea, eb = CovEmu(ia, sa, f), CovEmu(ib, sb, f)
        fails, ends, first = 0, {}, None
        for t in range(a.n):
            seed = 777 * 1000003 + t
            gen = argsmod.get(f)
            args = gen(R(seed ^ 0x5A5A)) if gen else []
            A = ea.run2(seed, sa[f], args, a.limit, SCEN.get(f))
            B = eb.run2(seed, sb[f], args, a.limit, SCEN.get(f))
            ends[A[0]] = ends.get(A[0], 0) + 1
            why = []
            if A[0] != B[0]: why.append('end %s/%s' % (A[0], B[0]))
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
                d = [i for i in range(0, len(A[5]), 4) if A[5][i:i+4] != B[5][i:i+4]]
                why.append('RAM ' + ' '.join('%08x' % (RAM_CMP[0] + i) for i in d[:6]))
            if why:
                fails += 1
                first = first or (t, why)
        print('%-26s %s %d/%d  endings %s' % (f, 'OK  ' if not fails else 'FAIL', fails, a.n,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        bad += fails > 0
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
