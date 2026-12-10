#!/usr/bin/env python3
"""
equiv.py -- differential test: stock asm function vs. its C replacement, in an emulator.

    python3 tools/equiv.py src/led.c                 # every function in the file's REPLACES line
    python3 tools/equiv.py src/led.c led_tick -n 5000

Builds two images: build/baseline (all asm, == stock) and build/eq_<file> (only that C file
linked in), then for N random machine states calls the function in both and compares:
  * return value (r0)
  * the ordered list of writes to peripherals (0x40000000+, 0x50000000+, 0xE0000000+) and flash
  * the ordered list of peripheral *read addresses* (catches missing/extra volatile reads)
  * the real SRAM 0x20000000-0x20001FFF afterwards (the test stack and scratch buffers live in
    emulation-only RAM 0x20002000-0x20003FFF, which real hardware does not have)
  * how the call ended: return / fault / instruction-limit
Peripherals are plain memory filled with random bytes, so a status-polling loop either exits at
once or spins until the limit -- in both builds alike. Functions calling other functions run
those callees for real (the asm versions, or C ones from the same file).

Random state is biased towards small values (0, 1, 2, 0xFF, ...) so equality tests on flags
and state bytes actually get exercised. Per-function argument generators can be added in
tools/equiv_args.py:  ARGS['fn'] = lambda r: [r.small(), r.ram_ptr(16)]

Requires: pip install unicorn capstone pyelftools  (pyelftools optional; falls back to nm)
"""
import sys, os, re, random, subprocess, argparse, struct
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UcError
from unicorn import UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ, UC_HOOK_CODE
from unicorn.arm_const import *

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
STOCK = os.path.join(ROOT, '..', 'dumps', 'flash.bin')
APP = 0x08000000                   # image start (no bootloader)
RET_MAGIC = 0x0800FFF0
SP0 = 0x20003F00                   # emulation-only RAM above the real 8 KB (see Emu.__init__)
RAM_CMP = (0x20000000, 0x20002000)  # the whole real SRAM
MMIO = [(0x40000000, 0x40030000), (0x50000000, 0x50002000), (0xE0000000, 0xE0100000)]
FLASH = (0x08000000, 0x08010000)


def sh(cmd):
    r = subprocess.run(cmd, shell=True, cwd=ROOT, capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write(r.stdout + r.stderr)
        sys.exit('build failed: ' + cmd)
    return r.stdout


def symbols(elf):
    out = sh('arm-none-eabi-nm %s' % elf)
    s = {}
    for ln in out.splitlines():
        p = ln.split()
        if len(p) == 3:
            s[p[2]] = int(p[0], 16)
    return s


def build(cfile):
    sh('make --no-print-directory BASELINE=1 BUILD=build/baseline build/baseline/app.bin')
    tag = os.path.splitext(os.path.basename(cfile))[0]
    b = 'build/eq_' + tag
    sh('make --no-print-directory CSRC="src/rt.c %s" BUILD=%s %s/app.bin' % (cfile, b, b))
    return ('build/baseline', b)


class R(random.Random):
    """random source with helpers for argument generators"""
    def small(self):
        return self.choice([0, 1, 2, 3, 4, 5, 6, 8, 0x10, 0x20, 0x40, 0x7F, 0x80, 0xFF, 0x100, 1000,
                            3000, 3500, 3600, 4000, 0xFFFF, self.getrandbits(8), self.getrandbits(16),
                            self.getrandbits(32)])
    def byte(self):
        return self.choice([0, 0, 0, 1, 2, 3, 4, 5, 8, 0x20, 0x40, 0x80, 0xFF, self.getrandbits(8),
                            self.getrandbits(8)])
    def ram_ptr(self, n=16):
        return 0x20002000 + self.randrange(0, 0x1000 - n) & ~3


# byte -> biased byte: about half of all values land on "interesting" small numbers
_BIAS = bytes([(0, 0, 0, 1, 2, 3, 4, 5, 8, 0x20, 0x40, 0x80, 0xFF)[i % 13] if i < 160 else i
               for i in range(256)])


def fill(r, n, bias):
    b = r.randbytes(n)
    return b.translate(_BIAS) if bias else b


# HAL handle .Instance pointers: keep them valid so code reaches the interesting parts
HANDLE_FIXUPS = {
    0x20000AC4: 0x40003000,   # hiwdg  -> IWDG
    0x20000B20: 0x40012400,   # hadc   -> ADC1
    0x20000B50: 0x200012C0,   # hadc.DMA_Handle -> hdma_adc
    0x200012C0: 0x40020008,   # hdma_adc -> DMA1_Channel1
    0x200012FC: 0x40020000,   # hdma_adc.DmaBaseAddress -> DMA1
    0x20001354: 0x40007C00,   # hlptim -> LPTIM1
    0x200009E0: 0x40004400,   # huart2 -> USART2
    0x20000960: 0x40014400,   # htim16 -> TIM16
    0x200009A0: 0x40014800,   # htim17 -> TIM17
    0x20000860: 0x40012C00,   # htim1  -> TIM1
    0x20000FD4: 0x40013000,   # hspi1  -> SPI1
    0x20001578: 0x40003800,   # hspi2  -> SPI2 (external NOR asset flash)
    0x200015B8: 0x2000160C,   # hspi2.hdmatx -> hdma_spi2_tx
    0x200015BC: 0x200015C8,   # hspi2.hdmarx -> hdma_spi2_rx
    0x200015C8: 0x4002001C,   # hdma_spi2_rx -> DMA1_Channel2
    0x20001604: 0x40020000,   #   .DmaBaseAddress -> DMA1
    0x2000160C: 0x40020030,   # hdma_spi2_tx -> DMA1_Channel3
    0x20001648: 0x40020000,   #   .DmaBaseAddress -> DMA1
}


class Emu:
    """one emulator per image; memory is re-randomised for every trial"""
    BLOCKS = list(range(0x40000000, 0x40030000, 0x400)) + [0x50000000, 0x50000400, 0x50001400,
                                                          0xE000E000, 0xE000E400, 0xE000ED00]

    def __init__(self, image):
        self.image = image
        self.uc = uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        uc.mem_map(FLASH[0], FLASH[1] - FLASH[0])
        uc.mem_map(0x1FFF0000, 0x1000)
        uc.mem_map(0x20000000, 0x4000)          # 8 KB real SRAM + 8 KB emulation-only scratch/stack
        for lo, hi in MMIO:
            uc.mem_map(lo, hi - lo)
        self.wlog, self.rlog = [], []
        def on_w(uc_, acc, addr, size, value, _):
            self.wlog.append((addr, size, value & ((1 << (8 * size)) - 1)))
        def on_r(uc_, acc, addr, size, value, _):
            self.rlog.append((addr, size))
        for lo, hi in MMIO:
            uc.hook_add(UC_HOOK_MEM_WRITE, on_w, begin=lo, end=hi - 1)
            uc.hook_add(UC_HOOK_MEM_READ, on_r, begin=lo, end=hi - 1)
        uc.hook_add(UC_HOOK_MEM_WRITE, on_w, begin=FLASH[0], end=FLASH[1] - 1)

    def run(self, seed, entry, args, limit, bias):
        uc, r = self.uc, R(seed)
        uc.mem_write(FLASH[0], self.image)
        uc.mem_write(0x1FFF0000, fill(r, 0x1000, False))
        uc.mem_write(0x20000000, fill(r, 0x4000, bias))
        if r.random() < 0.9:
            for a_, v_ in HANDLE_FIXUPS.items():
                uc.mem_write(a_, struct.pack('<I', v_))
        blob = fill(r, 0x400 * len(self.BLOCKS), bias)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        self.wlog, self.rlog = [], []
        regs = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
        for i, reg in enumerate(regs):
            uc.reg_write(reg, args[i] if i < len(args) else r.small())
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
            end = 'fault:%s@%08x' % (e, uc.reg_read(UC_ARM_REG_PC))
        res = type('Result', (), {})()
        res.end, res.wlog, res.rlog = end, self.wlog, self.rlog
        res.r0 = uc.reg_read(UC_ARM_REG_R0)
        res.ram = bytes(uc.mem_read(RAM_CMP[0], RAM_CMP[1] - RAM_CMP[0]))
        return res


def load_image(d):
    stock = bytearray(open(STOCK, 'rb').read())
    app = open(os.path.join(ROOT, d, 'app.bin'), 'rb').read()
    stock[APP - 0x08000000:APP - 0x08000000 + len(app)] = app
    return bytes(stock[:0x10000])


def same_symbol(va, vb, syma, symb_by_addr_b, syma_by_addr):
    """RAM word differs only because it holds the address of the same function in each build"""
    na = syma_by_addr.get(va & ~1)
    nb = symb_by_addr_b.get(vb & ~1)
    return na is not None and na == nb


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cfile')
    ap.add_argument('funcs', nargs='*')
    ap.add_argument('-n', type=int, default=1500)
    ap.add_argument('--limit', type=int, default=50000)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    src = open(os.path.join(ROOT, a.cfile)).read()
    m = re.search(r'REPLACES:(.*?)\*/', src, re.S)
    replaced = m.group(1).split() if m else []
    funcs = a.funcs or replaced
    voids = set(n for n in replaced if re.search(r'^\s*(static\s+)?void\s+' + n + r'\s*\(', src, re.M))
    da, db = build(a.cfile)
    sa, sb = symbols(da + '/app.elf'), symbols(db + '/app.elf')
    ia, ib = load_image(da), load_image(db)
    ea, eb = Emu(ia), Emu(ib)
    rev_a = {v & ~1: k for k, v in sa.items() if APP <= v < 0x08010000}
    rev_b = {v & ~1: k for k, v in sb.items() if APP <= v < 0x08010000}
    argsmod = {}                       # tools/equiv_args.py + tools/args_*.py, each defining ARGS
    known = {}                         # ... and optionally KNOWN = {fn: reason} for test artefacts
    import glob, importlib.util
    for fn in [os.path.join(HERE, 'equiv_args.py')] + sorted(glob.glob(os.path.join(HERE, 'args_*.py'))):
        if os.path.exists(fn):
            spec = importlib.util.spec_from_file_location(os.path.basename(fn)[:-3], fn)
            mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(mod)
            argsmod.update(getattr(mod, 'ARGS', {}))
            known.update(getattr(mod, 'KNOWN', {}))
    bad_total = 0
    for f in funcs:
        if f not in sa or f not in sb:
            print('%-28s SKIP (symbol missing: %s)' % (f, 'baseline' if f not in sa else 'C build'))
            continue
        if sa[f] == sb[f] and ia == ib:
            print('%-28s SKIP (not replaced)' % f)
            continue
        fails, ends = 0, {}
        first = None
        for t in range(a.n):
            seed = a.seed * 1000003 + t
            bias = t % 4 != 3
            gen = argsmod.get(f)
            args = gen(R(seed ^ 0x5A5A)) if gen else []
            A = ea.run(seed, sa[f], args, a.limit, bias)
            B = eb.run(seed, sb[f], args, a.limit, bias)
            ends[A.end.split(':')[0]] = ends.get(A.end.split(':')[0], 0) + 1
            why = []
            if A.end != B.end and not (A.end.startswith('fault') and B.end.startswith('fault')):
                why.append('end %s vs %s' % (A.end, B.end))
            if A.end == 'return' and B.end == 'return' and A.r0 != B.r0 and f not in voids:
                why.append('r0 %08x vs %08x' % (A.r0, B.r0))
            # a written value that is a code address counts as equal if it names the same
            # function in both builds (code moves when functions are replaced)
            wa, wb = list(A.wlog), list(B.wlog)
            for i in range(min(len(wa), len(wb))):
                (xa, na, va), (xb, nb, vb) = wa[i], wb[i]
                if xa == xb and na == nb and va != vb and APP <= va < 0x08010000 and \
                        rev_a.get(va & ~1) is not None and rev_a.get(va & ~1) == rev_b.get(vb & ~1):
                    wb[i] = wa[i]
            if A.end == 'limit' or B.end == 'limit':
                k = min(len(wa), len(wb)); wa, wb = wa[:k], wb[:k]
            if wa != wb:
                k = next((i for i in range(min(len(wa), len(wb))) if wa[i] != wb[i]), min(len(wa), len(wb)))
                why.append('MMIO write #%d: %s vs %s (of %d/%d)' % (
                    k, ('%08x/%d=%x' % wa[k]) if k < len(wa) else '-', ('%08x/%d=%x' % wb[k]) if k < len(wb) else '-',
                    len(wa), len(wb)))
            ra, rb = A.rlog, B.rlog
            if A.end == 'limit' or B.end == 'limit':
                k = min(len(ra), len(rb)); ra, rb = ra[:k], rb[:k]
            if ra != rb:
                k = next((i for i in range(min(len(ra), len(rb))) if ra[i] != rb[i]), min(len(ra), len(rb)))
                why.append('MMIO read #%d: %s vs %s (of %d/%d)' % (
                    k, ('%08x/%d' % ra[k]) if k < len(ra) else '-', ('%08x/%d' % rb[k]) if k < len(rb) else '-',
                    len(ra), len(rb)))
            if A.ram != B.ram and A.end == B.end == 'return':
                diffs = []
                for off in range(0, len(A.ram), 4):
                    x, y = A.ram[off:off + 4], B.ram[off:off + 4]
                    if x != y:
                        va, vb = struct.unpack('<I', x)[0], struct.unpack('<I', y)[0]
                        if not same_symbol(va, vb, sa, rev_b, rev_a):
                            diffs.append('%08x: %08x vs %08x' % (RAM_CMP[0] + off, va, vb))
                if diffs:
                    why.append('RAM ' + '; '.join(diffs[:4]) + (' (+%d)' % (len(diffs) - 4) if len(diffs) > 4 else ''))
            if why:
                fails += 1
                if first is None:
                    first = (t, seed, why)
                if a.v:
                    print('   trial %d: %s' % (t, ' | '.join(why)))
        status = 'OK  ' if not fails else ('KNOWN' if f in known else 'FAIL')
        print('%-28s %s %d/%d trials differ   endings %s' % (f, status, fails, a.n,
              ' '.join('%s=%d' % kv for kv in sorted(ends.items()))))
        if first:
            print('   first: trial %d (seed %d): %s' % (first[0], first[1], ' | '.join(first[2])))
        if fails and f in known:
            print('   known test artefact: ' + known[f])
        bad_total += fails > 0 and f not in known
    sys.exit(1 if bad_total else 0)


if __name__ == '__main__':
    main()
