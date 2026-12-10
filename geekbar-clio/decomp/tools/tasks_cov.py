#!/usr/bin/env python3
"""
tasks_cov.py -- directed coverage harness for src/tasks.c (complements tools/equiv.py).

    $PY tools/tasks_cov.py [fn ...] [-n 3000]

session_task / button_task / ui_housekeeping branch on state bytes (0..3), on counters just past
50 / 60 / 100 ticks and on millivolt readings within a few mV of 3450 / 3500 / 3550 / 4030 / 4150 /
4250 / 4350. Random RAM almost never lands there, so this harness plants realistic state per
trial (every session state, charger state, pod link state, battery / pod mV around each
threshold, PA0 / PA11 levels, counters at the edge, a valid NVM slot pointer) and compares the
stock asm with the C build: how the call ended, the stubbed-call log, peripheral write / read
logs and the whole SRAM afterwards.

Stubs (logged with their arguments, same in both builds): nvm_write (flash HAL, polls BSY
forever on plain-memory peripherals) and fill_rect (SPI DMA, same problem). Everything else runs
for real: pod_power_on/off and bl_on (GPIO writes), nvm_load (RAM / flash reads from the planted
slot), fn_08002104, HAL_GPIO_ReadPin (logged MMIO read).

It also reports stock instruction coverage: which instruction addresses of the stock function
the baseline executed over all trials, and lists the ones never reached.
"""
import sys, os, re, struct, argparse, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import equiv
from equiv import Emu, R, build, symbols, load_image, fill, HANDLE_FIXUPS, RET_MAGIC, SP0, RAM_CMP
from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import *

STUBS = {'nvm_write': 0, 'fill_rect': 5}          # name -> number of args to log (5th from [sp])
GPIOA_IDR = 0x50000010
NVM_SLOT0 = 0x0800D080


def w32(uc, a, v): uc.mem_write(a, struct.pack('<I', v & 0xFFFFFFFF))
def w16(uc, a, v): uc.mem_write(a, struct.pack('<H', v & 0xFFFF))
def w8(uc, a, v):  uc.mem_write(a, bytes([v & 0xFF]))


def ctr(r, n):
    """a counter near its threshold n"""
    return r.choice([0, 0, n - 1, n, n + 1, n + 2, r.randrange(0, n + 5), r.getrandbits(8)])


def batt_mv(r):
    return r.choice([r.randrange(3000, 4500), 0, 3449, 3450, 3451, 3499, 3500, 3549, 3550, 3551, 3649,
                     3650, 4249, 4250, 4251, 4349, 4350, 4351, r.getrandbits(16), r.getrandbits(32)])


def pod_mv(r):
    return r.choice([r.randrange(3500, 4400), 0, 4029, 4030, 4031, 4149, 4150, 4151, r.getrandbits(16),
                     r.getrandbits(32)])


def flags(r, keep_mask, set_bits):
    """random word with the bits in keep_mask forced to set_bits"""
    return (r.getrandbits(32) & ~keep_mask) | set_bits


def plant_slot(uc, r):
    if r.random() < 0.9:
        w32(uc, 0x200004E8, NVM_SLOT0 + 128 * r.randrange(0, 94))     # a real stock slot
    else:
        w32(uc, 0x200004E8, 0x20002000 + 4 * r.randrange(0, 0x3F0))   # some RAM
    w16(uc, 0x2000034C, r.choice([0, 0, 1, 50, 99, 100, 100, 101, r.getrandbits(8)]))


def sc_session(uc, r):
    w32(uc, 0x2000019C, flags(r, 1, 1 if r.random() < 0.95 else 0))
    w8(uc, 0x2000070C, r.choice([0, 0, 0, 0, 0, 1, 0x80]))                 # pod_seq
    w16(uc, 0x20000704, r.choice([0, 50, 100, 101, 200, r.getrandbits(16)]))
    w16(uc, 0x2000036C, r.choice([0, 0, 0, 1, 1, 2, 3]))                   # g_chg_state
    w8(uc, 0x2000070B, r.choice([0, 1, 1, 2]))                             # pod_powered
    w8(uc, 0x200007CE, r.choice([0, 0, 0x10, 0x10, 0x20, 0x20, 1, 0xFF]))  # g_pod_online
    w8(uc, 0x20000368, r.choice([0, 1, 2, 2, 3]))                          # g_chg_level
    w8(uc, 0x200000CC, r.choice([0, 1, 1, 2, 3]))                          # g_rx_state
    w8(uc, 0x20000324, r.choice([0, 0, 0, 1, 2, 4, 7, 8]))                 # UI state
    w32(uc, 0x200001A0, flags(r, 1, 0 if r.random() < 0.85 else 1))
    w8(uc, 0x200001E5, r.choice([0, 0, 0, 1, 1, 2]))                       # g_charger_flag
    w32(uc, 0x20000280, r.choice([0, 1499, 1500, 1501, 2999, 3000, 6000, r.randrange(0, 5000),
                                  r.getrandbits(32)]))
    w32(uc, 0x200001CC, flags(r, 0x42, r.choice([0, 2, 2, 2]) | r.choice([0, 0, 0x40])))
    w32(uc, 0x200002D0, batt_mv(r))
    w32(uc, 0x200002D4, pod_mv(r))
    w16(uc, 0x20000352, r.choice([0, 50, 99, 100, 100, 101, r.getrandbits(8)]))
    w8(uc, 0x200000C8, ctr(r, 50))
    w8(uc, 0x200000C9, ctr(r, 50))
    w32(uc, 0x2000029C, r.choice([0, 50, 99, 100, 101, 102, r.getrandbits(8), r.getrandbits(32)]))
    w8(uc, 0x2000016A, ctr(r, 50))
    w8(uc, 0x2000016C, ctr(r, 100))
    w8(uc, 0x200007D4, r.choice([0, 0, 0, 1, 2, 2, 3, 4, 0xFF]))           # g_sess_state
    w32(uc, 0x200001B0, flags(r, 0x20, r.choice([0, 0x20])))
    w8(uc, 0x200001E3, r.choice([0, 10, 11, 12, r.getrandbits(8)]))       # g_hold_ctr
    w32(uc, 0x200007B4, r.choice([399, 799, 399, r.randrange(0, 400), r.getrandbits(32)]))
    plant_slot(uc, r)
    # coherent presets on top of the random plant, so the deep paths are reached often enough
    preset = r.choice([None, None, 'idle_nolink', 'idle_session', 'powered', 'frame', 'powerup'])
    if preset:
        w32(uc, 0x2000019C, 1)
        w8(uc, 0x2000070C, 0)
        w8(uc, 0x20000324, 0)
        w32(uc, 0x200001A0, 0)
        w8(uc, 0x200001E5, r.choice([0, 0, 0, 1]))
        w32(uc, 0x200001CC, flags(r, 0x42, 0x02 | r.choice([0, 0, 0x40])))
    if preset == 'idle_nolink':
        w8(uc, 0x200007D4, 0)
        w8(uc, 0x200007CE, 0)
        w8(uc, 0x200000CC, r.choice([0, 2]))
        w32(uc, 0x2000029C, 101)
        w8(uc, 0x20000368, r.choice([0, 0, 1, 2]))
        w16(uc, 0x2000036C, r.choice([0, 0, 1, 2]))
    elif preset == 'idle_session':
        w8(uc, 0x200007D4, 0)
        w8(uc, 0x200007CE, 0x10)
        w8(uc, 0x200000CC, r.choice([0, 2]))
    elif preset == 'powered':
        w8(uc, 0x200007D4, 2)
        w8(uc, 0x200007CE, 0x20)
        w8(uc, 0x200000CC, r.choice([0, 2]))
        w16(uc, 0x2000036C, r.choice([0, 0, 0, 1, 2]))
    elif preset == 'frame':
        w8(uc, 0x200000CC, 1)
        w8(uc, 0x200001E5, 0)
        w32(uc, 0x20000280, r.choice([0, 100, 1499, 1500, 1501]))
    elif preset == 'powerup':
        w8(uc, 0x200007D4, 1)
        w8(uc, 0x200000CC, r.choice([0, 2]))


def sc_button(uc, r):
    w32(uc, 0x20000198, flags(r, 0x02, 0x02 if r.random() < 0.95 else 0))
    w32(uc, GPIOA_IDR, flags(r, 0x01, r.choice([0, 1])))
    w32(uc, 0x200002AC, r.choice([0, 0, 1, 4, 5, 6, 7, 100, 65000, r.getrandbits(32)]))
    w32(uc, 0x200002B0, r.choice([0, 9, 10, 10, 11, 100, r.getrandbits(32)]))
    w32(uc, 0x200002BC, r.choice([0, 0, 1, 1, 1, 2]))
    w8(uc, 0x20000324, r.choice([0, 0, 8, 13, 2]))
    w8(uc, 0x2000035C, r.choice([0, 4, 8, 1, 2]))
    w32(uc, 0x200001B0, flags(r, 0x20, r.choice([0, 0x20])))
    plant_slot(uc, r)


def sc_housekeeping(uc, r):
    w8(uc, 0x20000324, r.choice([0, 0, 0, 2, 8, 1]))
    w32(uc, 0x20000198, flags(r, 0x80, 0x80 if r.random() < 0.95 else 0))
    w16(uc, 0x2000036C, r.choice([0, 0, 1, 2, 3]))
    w32(uc, GPIOA_IDR, flags(r, 0x800, r.choice([0, 0x800])))
    w8(uc, 0x20000215, ctr(r, 60))
    w8(uc, 0x20000214, ctr(r, 100))
    w32(uc, 0x200002D0, batt_mv(r))
    w8(uc, 0x200007CE, r.choice([0, 0, 0x10, 0x10, 0x20]))
    plant_slot(uc, r)


SCEN = {'session_task': sc_session, 'button_task': sc_button, 'ui_housekeeping': sc_housekeeping}


class CovEmu(Emu):
    def __init__(self, image, syms, cover=None):
        super().__init__(image)
        self.calls = []
        self.stub_at = {syms[n] & ~1: n for n in STUBS if n in syms}
        self.hit = set()
        regs = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)

        def on_stub(uc, addr, size, _):
            n = self.stub_at[addr]
            args = [uc.reg_read(reg) for reg in regs[:min(4, STUBS[n])]]
            if STUBS[n] > 4:
                args.append(struct.unpack('<I', bytes(uc.mem_read(uc.reg_read(UC_ARM_REG_SP), 4)))[0])
            self.calls.append((n, tuple(args)))
            uc.reg_write(UC_ARM_REG_R0, 0)
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR) | 1)
        for a in self.stub_at:
            self.uc.hook_add(UC_HOOK_CODE, on_stub, begin=a, end=a)
        if cover:
            def on_code(uc, addr, size, _):
                self.hit.add(addr)
            self.uc.hook_add(UC_HOOK_CODE, on_code, begin=cover[0], end=cover[1] - 1)

    def run2(self, seed, entry, limit, scen):
        uc, r = self.uc, R(seed)
        uc.mem_write(0x08000000, self.image)
        uc.mem_write(0x20000000, fill(r, 0x2000, True))
        for a_, v_ in HANDLE_FIXUPS.items():
            w32(uc, a_, v_)
        blob = fill(r, 0x400 * len(self.BLOCKS), True)
        for i, base in enumerate(self.BLOCKS):
            uc.mem_write(base, blob[i * 0x400:(i + 1) * 0x400])
        rs = R(seed ^ 0x1234)
        scen(uc, rs)
        self.calls, self.wlog, self.rlog = [], [], []
        for reg in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3):
            uc.reg_write(reg, rs.small())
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


def stock_insns(elf, start, stop):
    """instruction addresses (not literal-pool words) of the stock function"""
    out = subprocess.run(['arm-none-eabi-objdump', '-d', elf, '--start-address=0x%x' % start,
                          '--stop-address=0x%x' % stop], capture_output=True, text=True).stdout
    insns = []
    for ln in out.splitlines():
        m = re.match(r'^ ([0-9a-f]+):\s+([0-9a-f]{4})(?: ([0-9a-f]{4}))?\s+(\S+)', ln)
        if m and m.group(4) != '.word':
            insns.append(int(m.group(1), 16))
    return insns


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('funcs', nargs='*')
    ap.add_argument('-n', type=int, default=3000)
    ap.add_argument('--limit', type=int, default=200000)
    ap.add_argument('--seed', type=int, default=777)
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    cfile = 'src/tasks.c'
    src = open(os.path.join(equiv.ROOT, cfile)).read()
    replaced = re.search(r'REPLACES:(.*?)\*/', src, re.S).group(1).split()
    funcs = a.funcs or replaced
    da, db = build(cfile)
    sa, sb = symbols(da + '/app.elf'), symbols(db + '/app.elf')
    ia, ib = load_image(da), load_image(db)
    code_syms = sorted(v & ~1 for k, v in sa.items() if 0x08000000 <= v < 0x0800D000 and not k.startswith('L_'))
    bad = 0
    for f in funcs:
        start = sa[f] & ~1
        stop = next(v for v in code_syms if v > start)
        ea, eb = CovEmu(ia, sa, (start, stop)), CovEmu(ib, sb)
        fails, ends, first = 0, {}, None
        for t in range(a.n):
            seed = a.seed * 1000003 + t
            A = ea.run2(seed, sa[f], a.limit, SCEN[f])
            B = eb.run2(seed, sb[f], a.limit, SCEN[f])
            ends[A[0]] = ends.get(A[0], 0) + 1
            why = []
            if A[0] != B[0]:
                why.append('end %s/%s' % (A[0], B[0]))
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
                    why.append('mmio %s #%d %s / %s (of %d/%d)' % (nm, k, xa[k] if k < len(xa) else '-',
                                                                  xb[k] if k < len(xb) else '-', len(xa), len(xb)))
            if A[0] == B[0] == 'return' and A[5] != B[5]:
                d = [i for i in range(0, len(A[5]), 4) if A[5][i:i + 4] != B[5][i:i + 4]]
                why.append('RAM ' + ' '.join('%08x:%s/%s' % (RAM_CMP[0] + i, A[5][i:i + 4].hex(), B[5][i:i + 4].hex())
                                             for i in d[:6]))
            if why:
                fails += 1
                first = first or (t, why)
                if a.v:
                    print('   trial %d: %s' % (t, ' | '.join(why)))
        insns = stock_insns(da + '/app.elf', start, stop)
        missed = [x for x in insns if x not in ea.hit]
        print('%-20s %s %d/%d trials differ  endings %s  stock insns hit %d/%d' % (
            f, 'OK  ' if not fails else 'FAIL', fails, a.n, ' '.join('%s=%d' % kv for kv in sorted(ends.items())),
            len(insns) - len(missed), len(insns)))
        if first:
            print('   first: trial %d: %s' % (first[0], ' | '.join(first[1])))
        if missed:
            print('   not reached: ' + ' '.join('%08x' % x for x in missed[:40]) + (' ...' if len(missed) > 40 else ''))
        bad += fails > 0
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
