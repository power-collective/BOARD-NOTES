#!/usr/bin/env python3
"""
spiflash_cov.py -- directed harness for src/spiflash.c (complements tools/equiv.py).

    V=a python3 tools/spiflash_cov.py src/spiflash.c [fn ...] [-n 1000]

With plain-memory peripherals the SPI data register echoes the last byte written, so RDSR always
reads 0xA5 (WIP set) and every erase/program spins until the instruction limit, and the record
tag never reads 0xBB. Here a SPI NOR model sits on SPI2:
  * GPIO_SetBits/ResetBits(GPIOA, PA8) are watched (not stubbed) as CS#,
  * SPI_I2S_TransmitData is watched: each byte goes to the model,
  * SPI_I2S_ReceiveData is stubbed: it returns the model's MISO byte for that exchange,
  * SPI2 STS has TXE|RXNE set and DMA ch3 TC is set, so every poll passes.
The model implements 03 READ, 05 RDSR (WIP busy for a random number of polls after erase/program),
06 WREN, 02 PAGE PROGRAM (needs WEL, wraps in the page, ANDs), 20 SECTOR ERASE (needs WEL).
The usage record at 0xF8000 is planted (valid 0xBB tag in ~70 % of trials).
Compared between stock asm and the C build: the CS-framed command log, final flash contents,
peripheral write/read logs, SRAM, r0 and how the call ended.
"""
import sys, os, struct, argparse, re, glob, importlib.util
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
from equiv import Emu, R, build, symbols, load_image, fill, RET_MAGIC, SP0, RAM_CMP
from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import *

GPIOA, SPI2, DMA = 0x40010800, 0x40014400, 0x40020000
CS = 0x100


class Flash:
    def __init__(self, r):
        self.mem = {}
        self.salt = r.getrandbits(32)
        self.blank = r.random() < 0.3
        self.busy = r.choice([0, 0, 1, 3, 7])      # a previous erase/program may still run
        self.wel = r.random() < 0.3
        self.cs = False                  # True = selected (low)
        self.cur = []
        self.log = []
        self.r = r
        rec = [r.getrandbits(8) for _ in range(4)] + [0xBB if r.random() < 0.7 else r.choice([0xFF, 0, 0xBA])]
        for i, b in enumerate(rec):
            self.mem[0xF8000 + i] = b

    def get(self, a):
        a &= 0xFFFFF
        if a in self.mem:
            return self.mem[a]
        if self.blank:
            return 0xFF
        return (a * 2654435761 ^ self.salt) >> 13 & 0xFF

    def select(self, low):
        if low and not self.cs:
            self.cs, self.cur = True, []
        elif not low and self.cs:
            self.cs = False
            self.finish()

    def xfer(self, b):
        if not self.cs:
            self.log.append(('nocs', b))
            return 0xFF
        self.cur.append(b)
        c = self.cur
        if c[0] == 0x05 and len(c) > 1:
            s = (1 if self.busy else 0) | (2 if self.wel else 0)
            if self.busy:
                self.busy -= 1
            return s
        if c[0] == 0x03 and len(c) > 4:
            a = (c[1] << 16 | c[2] << 8 | c[3]) + len(c) - 5
            return self.get(a)
        return 0x00

    def finish(self):
        c = self.cur
        if not c:
            return
        cmd = c[0]
        self.log.append(tuple(c) if cmd != 0x03 else (0x03, tuple(c[1:4]), len(c) - 4))
        if cmd == 0x06:
            self.wel = True
        elif cmd == 0x02 and len(c) >= 4:
            if self.wel and not self.busy:
                a = c[1] << 16 | c[2] << 8 | c[3]
                for i, d in enumerate(c[4:]):
                    p = (a & ~0xFF) | ((a + i) & 0xFF)
                    self.mem[p & 0xFFFFF] = self.get(p) & d
                self.busy = self.r.randrange(0, 6)
            self.wel = False
        elif cmd == 0x20 and len(c) == 4:
            if self.wel and not self.busy:
                a = (c[1] << 16 | c[2] << 8 | c[3]) & 0xFF000
                for i in range(0x1000):
                    self.mem[a + i] = 0xFF
                self.busy = self.r.randrange(0, 10)
            self.wel = False


class CovEmu(Emu):
    def __init__(self, image, syms):
        super().__init__(image)
        self.fl = None
        hooks = {syms['GPIO_SetBits'] & ~1: 'set', syms['GPIO_ResetBits'] & ~1: 'reset',
                 syms['SPI_I2S_TransmitData'] & ~1: 'tx', syms['SPI_I2S_ReceiveData'] & ~1: 'rx'}
        self.miso = 0

        def on_code(uc, addr, size, _):
            k = hooks.get(addr)
            if k is None or self.fl is None:
                return
            r0, r1 = uc.reg_read(UC_ARM_REG_R0), uc.reg_read(UC_ARM_REG_R1)
            if k in ('set', 'reset'):
                if r0 == GPIOA and r1 & CS:
                    self.fl.select(k == 'reset')
            elif k == 'tx':
                if r0 == SPI2:
                    self.miso = self.fl.xfer(r1 & 0xFF)
            elif k == 'rx' and r0 == SPI2:
                uc.reg_write(UC_ARM_REG_R0, self.miso)
                uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        for a in hooks:
            self.uc.hook_add(UC_HOOK_CODE, on_code, begin=a, end=a)

    def run2(self, seed, entry, args, limit):
        uc, r = self.uc, R(seed)
        uc.mem_write(0x08000000, self.image)
        uc.mem_write(0x20000000, fill(r, 0x2000, True))
        blob = fill(r, 0x400 * len(self.BLOCKS), True)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        rs = R(seed ^ 0x1234)
        uc.mem_write(SPI2 + 8, struct.pack('<H', 0x0003))                 # STS: RNE | TE
        uc.mem_write(DMA, struct.pack('<I', 0x200 | rs.getrandbits(32)))  # INTSTS: TC3
        self.fl = Flash(R(seed ^ 0x777))
        self.miso = 0
        self.wlog, self.rlog = [], []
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
        fl = self.fl
        self.fl = None
        return (end, uc.reg_read(UC_ARM_REG_R0), list(fl.log), sorted(fl.mem.items()),
                list(self.wlog), list(self.rlog), ram)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cfile'); ap.add_argument('funcs', nargs='*')
    ap.add_argument('-n', type=int, default=1000); ap.add_argument('--limit', type=int, default=400000)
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
    ea, eb = CovEmu(load_image(da), sa), CovEmu(load_image(db), sb)
    bad = 0
    for f in funcs:
        fails, ends, first, ncmd = 0, {}, None, 0
        for t in range(a.n):
            seed = 4242 * 1000003 + t
            gen = argsmod.get(f)
            args = gen(R(seed ^ 0x5A5A)) if gen else []
            A = ea.run2(seed, sa[f], args, a.limit)
            B = eb.run2(seed, sb[f], args, a.limit)
            ends[A[0]] = ends.get(A[0], 0) + 1
            ncmd += len(A[2])
            why = []
            if A[0] != B[0]: why.append('end %s/%s' % (A[0], B[0]))
            if A[0] == B[0] == 'return' and A[1] != B[1] and f not in voids:
                why.append('r0 %x/%x' % (A[1], B[1]))
            for idx, nm in ((2, 'flash cmds'), (4, 'mmio wr'), (5, 'mmio rd')):
                xa, xb = A[idx], B[idx]
                if 'limit' in (A[0], B[0]):
                    k = min(len(xa), len(xb)); xa, xb = xa[:k], xb[:k]
                if xa != xb:
                    k = next((i for i in range(min(len(xa), len(xb))) if xa[i] != xb[i]), min(len(xa), len(xb)))
                    why.append('%s #%d %s / %s' % (nm, k, xa[k] if k < len(xa) else '-', xb[k] if k < len(xb) else '-'))
            if A[0] == B[0] == 'return':
                if A[3] != B[3]:
                    why.append('flash contents differ')
                if A[6] != B[6]:
                    d = [i for i in range(0, len(A[6]), 4) if A[6][i:i + 4] != B[6][i:i + 4]]
                    why.append('RAM ' + ' '.join('%08x' % (RAM_CMP[0] + i) for i in d[:6]))
            if why:
                fails += 1
                first = first or (t, why)
        print('%-14s %s %d/%d  endings %s  (%.1f flash cmds/trial)' % (
            f, 'OK  ' if not fails else 'FAIL', fails, a.n,
            ' '.join('%s=%d' % kv for kv in sorted(ends.items())), ncmd / max(1, a.n)))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        bad += fails > 0
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
