#!/usr/bin/env python3
"""
equiv.py -- differential test: stock asm function vs. its C replacement, in an emulator.

    python3 tools/equiv.py src/leds.c                 # every function in the file's REPLACES line
    python3 tools/equiv.py src/leds.c ws2812_tx -n 5000

Builds build/baseline (all asm, == stock) and build/eq_<file> (only that C file), then for N random
machine states calls the function at its stock address in both. In the C build that address holds
the jump stub, so the stub is tested too. Compared:
  * return value r0 (unless the C prototype returns void)
  * ordered peripheral writes (0x40000000+, 0x50000000+ IOPORT, 0xE0000000+) and read addresses
  * every call into the SDK-protected region (target, r0-r3, and 16 bytes behind each RAM pointer
    argument); stack addresses are compared as "stack"
  * SRAM 0x20000000-0x200007FF afterwards
  * how the call ended: return / fault / instruction limit

THE HIDDEN REGION (0x08000000..0x080017FF) is not in the dump. Each call into it is answered by a
stub (HIDDEN below): the division and copy helpers are emulated; any other function just returns a
deterministic pseudo-random r0 (the same in both builds for the same call sequence and arguments).
"""
import sys, os, re, random, subprocess, argparse, struct, hashlib
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UcError
from unicorn import UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ, UC_HOOK_CODE
from unicorn.arm_const import *

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
STOCK = os.path.join(ROOT, '..', 'mn30_flash.bin')
LO = 0x08001800
RET_MAGIC = 0x0800FFF0
SP0 = 0x20001F00
STACK = (0x20001000, 0x20002000)
RAM_CMP = (0x20000000, 0x20000800)
MMIO = [(0x40000000, 0x40030000), (0x50000000, 0x50002000), (0xE0000000, 0xE0100000)]
FLASH = (0x08000000, 0x08010000)
REGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]


def sh(cmd):
    r = subprocess.run(cmd, shell=True, cwd=ROOT, capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write(r.stdout + r.stderr)
        sys.exit('build failed: ' + cmd)
    return r.stdout


def symbols(elf):
    s = {}
    for ln in sh('arm-none-eabi-nm %s' % elf).splitlines():
        p = ln.split()
        if len(p) == 3:
            s[p[2]] = int(p[0], 16)
    return s


def build(cfile, extra='', full=False):
    sh('make --no-print-directory BASELINE=1 BUILD=build/baseline build/baseline/app.bin')
    if full:                          # the C build with every src/*.c linked in
        sh('make --no-print-directory BUILD=build/full %s build/full/app.bin' % extra)
        return 'build/baseline', 'build/full'
    tag = os.path.splitext(os.path.basename(cfile))[0]
    b = 'build/eq_%s' % tag
    sh('make --no-print-directory CSRC="%s" BUILD=%s %s %s/app.bin' % (cfile, b, extra, b))
    return 'build/baseline', b


class R(random.Random):
    def small(self):
        return self.choice([0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0x10, 0x20, 0x40, 0x7F, 0x80, 0xFF, 0x100,
                            1000, 0xFFFF, self.getrandbits(8), self.getrandbits(16), self.getrandbits(32)])
    def byte(self):
        return self.choice([0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 0x80, 0xFF, self.getrandbits(8)])


_BIAS = bytes([(0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0x80, 0xFF)[i % 15] if i < 180 else i for i in range(256)])


def fill(r, n, bias):
    b = r.randbytes(n)
    return b.translate(_BIAS) if bias else b


def _udiv(a, b):
    return (a // b if b else 0) & 0xFFFFFFFF, (a % b if b else a) & 0xFFFFFFFF


def h_udiv(uc, a):
    q, m = _udiv(a[0], a[1])
    uc.reg_write(UC_ARM_REG_R0, q); uc.reg_write(UC_ARM_REG_R1, m)
    return True


def h_memcpy(uc, a):
    if a[2] < 0x400:
        uc.mem_write(a[0], bytes(uc.mem_read(a[1], a[2])))
    return True


# known library helpers in the hidden region, emulated (still logged)
HIDDEN = {
    0x080000F4: ('__aeabi_uidiv?', h_udiv),
    0x08000120: ('__aeabi_uidiv', h_udiv),
    0x08000148: ('__aeabi_memcpy', h_memcpy),
}
sys.path.insert(0, HERE)
import hidden_api
for k, v in hidden_api.EMULATE.items():
    HIDDEN.setdefault(k, v)
ARGC = dict(hidden_api.ARGC)


class Emu:
    BLOCKS = list(range(0x40000000, 0x40030000, 0x400)) + [0x50000000, 0x50000400, 0x50001400,
                                                          0xE000E000, 0xE000E400, 0xE000ED00]

    def __init__(self, image):
        self.image = image
        self.uc = uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        uc.mem_map(FLASH[0], FLASH[1] - FLASH[0])
        uc.mem_map(0x1FFF0000, 0x1000)
        uc.mem_map(0x20000000, 0x2000)
        for lo, hi in MMIO:
            uc.mem_map(lo, hi - lo)
        def on_w(uc_, acc, addr, size, value, _):
            self.wlog.append((addr, size, value & ((1 << (8 * size)) - 1)))
        def on_r(uc_, acc, addr, size, value, _):
            self.rlog.append((addr, size))
        for lo, hi in MMIO:
            uc.hook_add(UC_HOOK_MEM_WRITE, on_w, begin=lo, end=hi - 1)
            uc.hook_add(UC_HOOK_MEM_READ, on_r, begin=lo, end=hi - 1)
        uc.hook_add(UC_HOOK_MEM_WRITE, on_w, begin=FLASH[0], end=FLASH[1] - 1)
        uc.hook_add(UC_HOOK_CODE, self.on_hidden, begin=FLASH[0], end=LO - 1)

    def argrepr(self, v):
        if STACK[0] <= v < STACK[1]:
            return ('stack', bytes(self.uc.mem_read(v, 16)))
        if 0x20000000 <= v < 0x20000800:
            return (v, bytes(self.uc.mem_read(v, 16)))
        return v

    def on_hidden(self, uc, addr, size, _):
        a = [uc.reg_read(r) for r in REGS]
        n = ARGC.get(addr, 4)
        self.hlog.append((addr,) + tuple(self.argrepr(x) for x in a[:n]))
        h = HIDDEN.get(addr)
        if h is None or not h[1](uc, a):
            self.ncall[addr] = self.ncall.get(addr, 0) + 1
            key = [x if not STACK[0] <= x < STACK[1] else 0 for x in a[:n]] + [0] * (4 - n)   # ARGC args only
            d = hashlib.blake2b(struct.pack('<QIIIIII', self.seed, addr, *key, self.ncall[addr]), digest_size=4).digest()
            v = struct.unpack('<I', d)[0]
            v = (v & 0xFF if v & 0x300 else v & 0xFFF) if v & 0x1000 else v & 1
            uc.reg_write(UC_ARM_REG_R0, v)
        uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)

    def run(self, seed, entry, args, limit, bias, setup=None):
        uc, r = self.uc, R(seed)
        self.seed, self.ncall = seed, {}
        uc.mem_write(FLASH[0], self.image)
        uc.mem_write(0x1FFF0000, fill(r, 0x1000, False))
        uc.mem_write(0x20000000, fill(r, 0x2000, bias))
        blob = fill(r, 0x400 * len(self.BLOCKS), bias)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        if setup:
            setup(uc, R(seed ^ 0x1234))
        self.wlog, self.rlog, self.hlog = [], [], []
        for i, reg in enumerate(REGS):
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
        res.end, res.wlog, res.rlog, res.hlog = end, self.wlog, self.rlog, self.hlog
        res.r0 = uc.reg_read(UC_ARM_REG_R0)
        res.ram = bytes(uc.mem_read(RAM_CMP[0], RAM_CMP[1] - RAM_CMP[0]))
        return res


def load_image(d):
    img = bytearray(open(STOCK, 'rb').read())
    app = open(os.path.join(ROOT, d, 'app.bin'), 'rb').read()
    img[LO - 0x08000000:LO - 0x08000000 + len(app)] = app
    return bytes(img[:0x10000])


def first_diff(x, y):
    return next((i for i in range(min(len(x), len(y))) if x[i] != y[i]), min(len(x), len(y)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cfile')
    ap.add_argument('funcs', nargs='*')
    ap.add_argument('-n', type=int, default=1500)
    ap.add_argument('--limit', type=int, default=50000)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--make', default='', help='extra make arguments for the C build')
    ap.add_argument('-v', action='store_true')
    ap.add_argument('--full', action='store_true', help='test inside the all-C build (every src/*.c)')
    a = ap.parse_args()
    src = open(os.path.join(ROOT, a.cfile)).read()
    m = re.search(r'REPLACES:(.*?)\*/', src, re.S)
    replaced = m.group(1).split() if m else []
    funcs = a.funcs or replaced
    voids = set(n for n in replaced if re.search(r'^\s*(static\s+)?void\s+' + n + r'\s*\(', src, re.M))
    da, db = build(a.cfile, a.make, a.full)
    sa, sb = symbols(da + '/app.elf'), symbols(db + '/app.elf')
    ea, eb = Emu(load_image(da)), Emu(load_image(db))
    argsmod, known, setups = {}, {}, {}
    import glob, importlib.util
    for fn in sorted(glob.glob(os.path.join(HERE, 'args_*.py'))):
        spec = importlib.util.spec_from_file_location(os.path.basename(fn)[:-3], fn)
        mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(mod)
        argsmod.update(getattr(mod, 'ARGS', {}))
        known.update(getattr(mod, 'KNOWN', {}))
        setups.update(getattr(mod, 'SETUP', {}))
        ARGC.update(getattr(mod, 'ARGC', {}))
    bad_total = 0
    for f in funcs:
        if f not in sa:
            print('%-28s SKIP (no such stock function)' % f); continue
        entry = sa[f]                     # the stock address: in the C build it holds the jump stub
        if ('__slot_' + f) not in sb:
            print('%-28s SKIP (not replaced in the C build)' % f); continue
        fails, ends, first = 0, {}, None
        for t in range(a.n):
            seed = a.seed * 1000003 + t
            bias = t % 4 != 3
            gen = argsmod.get(f)
            args = gen(R(seed ^ 0x5A5A)) if gen else []
            A = ea.run(seed, entry, args, a.limit, bias, setups.get(f))
            B = eb.run(seed, entry, args, a.limit, bias, setups.get(f))
            ends[A.end.split(':')[0]] = ends.get(A.end.split(':')[0], 0) + 1
            why = []
            if A.end != B.end and not (A.end.startswith('fault') and B.end.startswith('fault')):
                why.append('end %s vs %s' % (A.end, B.end))
            if A.end == B.end == 'return' and A.r0 != B.r0 and f not in voids:
                why.append('r0 %08x vs %08x' % (A.r0, B.r0))
            lim = A.end == 'limit' or B.end == 'limit'
            for nm, xa, xb in (('MMIO write', A.wlog, B.wlog), ('MMIO read', A.rlog, B.rlog),
                               ('hidden call', A.hlog, B.hlog)):
                if lim:
                    k = min(len(xa), len(xb)); xa, xb = xa[:k], xb[:k]
                if xa != xb:
                    k = first_diff(xa, xb)
                    def show(L):
                        if k >= len(L): return '-'
                        e = L[k]
                        return ' '.join(('%08x' % v) if isinstance(v, int) else
                                        ('%s:%s' % (v[0] if isinstance(v[0], str) else '%08x' % v[0], v[1][:8].hex()))
                                        for v in (e if isinstance(e, tuple) else (e,)))
                    why.append('%s #%d: %s vs %s (of %d/%d)' % (nm, k, show(xa), show(xb), len(xa), len(xb)))
            if A.ram != B.ram and A.end == B.end == 'return':
                diffs = ['%08x: %08x vs %08x' % ((RAM_CMP[0] + o,) + struct.unpack('<II', A.ram[o:o + 4] + B.ram[o:o + 4]))
                         for o in range(0, len(A.ram), 4) if A.ram[o:o + 4] != B.ram[o:o + 4]]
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
