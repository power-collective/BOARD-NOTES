#!/usr/bin/env python3
"""gen.py VARIANT OUT.S [names.txt]
Recursive-descent reassembler for the RAZ XD0007 firmware images (0x08000000..APP_END).
Emits GNU-as source that rebuilds the identical bytes, with every in-image
pointer turned into a label so code can be moved/extended."""
import sys, struct, re
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB, CS_MODE_MCLASS

import os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import variants
VNAME, VC = variants.get(sys.argv[1])
BASE = 0x08000000
APP = 0x08000000              # no bootloader: vectors at the start of flash
APP_END = VC['app_end']       # end of the (RLE-compressed) .data load image

img = open(VC['path'], 'rb').read()
out = sys.argv[2]
names = {}
comments = {}
if len(sys.argv) > 3:
    for ln in open(sys.argv[3]):
        ln = ln.split('#', 1)[0].strip()
        if not ln:
            continue
        p = ln.split(None, 2)
        names[int(p[0], 16)] = p[1]
        if len(p) > 2:
            comments[int(p[0], 16)] = p[2]

import os
RAW_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'raw_enc_%s.txt' % VNAME)
force_raw = set(int(x, 16) for x in open(RAW_FILE).read().split()) if os.path.exists(RAW_FILE) else set()
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB | CS_MODE_MCLASS)
md.detail = False

def u32(a): return struct.unpack_from('<I', img, a - BASE)[0]
def u16(a): return struct.unpack_from('<H', img, a - BASE)[0]
def in_app(v): return APP <= v < APP_END

def dec(a):
    return next(md.disasm(img[a - BASE:a - BASE + 4], a, 1), None)

# ---------------------------------------------------------------- discovery
code = {}            # addr -> insn
data_lit = set()     # 4-byte literal addresses
adr_targets = set()
funcs = set()
labels = set()
seeds = []

VEC_N = 48
for i in range(VEC_N):
    v = u32(APP + 4 * i)
    if i > 0 and v & 1 and in_app(v):
        funcs.add(v & ~1); seeds.append(v & ~1)
# region-table function pointers are even
for ent in range(VC['table'], VC['table'] + 32, 16):
    f = u32(ent + 12)
    funcs.add(f & ~1); seeds.append(f & ~1)

SWITCH8 = VC['switch8']   # __ARM_common_switch8
switch_tabs = {}
BR = re.compile(r'^b(eq|ne|hs|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|cs|cc)?$')

DATA_HOLES = []
RODATA = VC['rodata']                      # first byte after the last function's literal pool
def is_hole(a): return any(s <= a < e for s, e in DATA_HOLES)
def trace(start):
    work = [start]
    while work:
        a = work.pop()
        while in_app(a) and a < RODATA and a not in code and not is_hole(a):
            if a in data_lit or (a - 2) in data_lit:
                break
            ins = dec(a)
            if ins is None:
                print('undecodable at %08x' % a); break
            code[a] = ins
            m, op = ins.mnemonic, ins.op_str
            nxt = a + ins.size
            if m == 'bl':
                t = int(op.lstrip('#'), 16); funcs.add(t); work.append(t)
                if t == SWITCH8:
                    tb = nxt; n = img[tb - BASE]
                    offs = list(img[tb - BASE + 1: tb - BASE + 2 + n])
                    tgts = [tb + 2 * x for x in offs]
                    switch_tabs[tb] = (n, tgts)
                    for t2 in tgts:
                        labels.add(t2); work.append(t2)
                    labels.add(tb)
                    break
            elif BR.match(m):
                t = int(op.lstrip('#'), 16); labels.add(t); work.append(t)
                if m == 'b':
                    break
            elif m in ('bx',) or (m == 'pop' and 'pc' in op) or (m == 'mov' and op.startswith('pc')):
                break
            if m.startswith('ldr') and '[pc' in op:
                imm = int(op.split('#')[1].rstrip(']'), 0) if '#' in op else 0
                la = ((a + 4) & ~3) + imm
                data_lit.add(la)
                v = u32(la)
                if v & 1 and in_app(v) and (v & ~1) not in code and not is_hole(v & ~1) and (v & ~1) < RODATA:
                    funcs.add(v & ~1); work.append(v & ~1)
            if m == 'adr' or (m == 'add' and ', pc,' in op):
                imm = int(op.split('#')[1], 0)
                adr_targets.add(((a + 4) & ~3) + imm)
            a = nxt

# odd pointers in the read-only data (function-pointer tables) are code entry points
for la in range(RODATA, VC['table'], 4):
    v = u32(la)
    if v & 1 and APP + 0xC0 <= v < RODATA:
        funcs.add(v & ~1); seeds.append(v & ~1)
for extra in VC['extra_funcs']:
    funcs.add(extra); seeds.append(extra)
# iterate until stable (literal marks may truncate earlier sweeps)
for it in range(6):
    before = (len(code), len(data_lit))
    for s in list(seeds) + sorted(funcs):
        trace(s)
    # drop code that overlaps literals, then retrace
    bad = [a for a in code if any(x in data_lit for x in (a, a - 2)) or
           (code[a].size == 4 and (a + 2) in data_lit)]
    for a in bad:
        del code[a]
    if (len(code), len(data_lit)) == before and not bad:
        break

# data-pointer words in non-code regions
covered = bytearray(APP_END - APP)
for a, ins in code.items():
    for k in range(ins.size):
        covered[a - APP + k] = 1
for la in data_lit:
    for k in range(4):
        covered[la - APP + k] = 2
for tb, (n, t) in switch_tabs.items():
    for k in range((n + 2 + 1) & ~1):
        covered[tb - APP + k] = 3

ptr_refs = {}        # word address -> value  (to be symbolized)
def want_label(v):
    """register a symbol target for value v; return (label_addr, thumb_bit)"""
    if v & 1 and (v & ~1) in code and not is_hole(v & ~1):
        funcs.add(v & ~1)
        return v & ~1, 1
    if v & 1:                      # odd byte address in data: label the even halfword
        labels.add(v - 1)
        return v - 1, 1
    labels.add(v)
    return v, 0

for la in sorted(data_lit):
    v = u32(la)
    if in_app(v) or v == APP_END:
        ptr_refs[la] = v
# scan uncovered aligned words too (tables, region table, vectors)
a = APP
while a < APP_END:
    if covered[a - APP] == 0 and a % 4 == 0 and all(covered[a - APP + k] == 0 for k in range(4)):
        v = u32(a)
        if in_app(v) or v == APP_END:
            ptr_refs[a] = v
    a += 2

for la, v in ptr_refs.items():
    want_label(v)
labels |= adr_targets
labels |= data_lit

SFX = '' if VNAME == 'a' else VNAME     # other variants: unnamed labels fn<v>_/L<v>_ (no clash with A names)
def lname(a):
    if a in names:
        return names[a]
    if a in funcs:
        return 'fn%s_%08x' % (SFX, a)
    return 'L%s_%08x' % (SFX, a)

def sym(v):
    if v == APP_END:
        return '__app_image_end'
    if v & 1 and (v & ~1) in funcs and not is_hole(v & ~1):
        return lname(v & ~1)            # thumb_func symbol carries the T bit
    if v in funcs:
        return 'L%s_%08x' % (SFX, v)    # plain alias -> even address
    if v & 1:
        return lname(v - 1) + '+1'
    return lname(v)

# ---------------------------------------------------------------- emission
PERIPH = {}
o = []
w = o.append
w('@ Generated by gen.py from %s -- RAZ XD0007 firmware (variant %s), %08x..%08x' % (VC['img'], VNAME, APP, APP_END))
w('@ Rebuilds byte-identical with BASELINE=1. Every in-image pointer is symbolic.')
w('    .syntax unified')
w('    .cpu cortex-m0')
w('    .thumb')
w('    .section .text.fw,"ax",%progbits')
w('    .p2align 2')
w('    .global __app_vectors')
w('__app_vectors:')

even_alias_needed = set(v for v in ptr_refs.values() if not v & 1 and v in funcs)

def emit_label(a):
    if a in funcs:
        n = lname(a)
        if a in comments:
            w('@ ' + comments[a])
        w('    .global %s' % n)
        w('    .thumb_func')
        w('    .type %s, %%function' % n)
        w('%s:' % n)
        if a in even_alias_needed:
            w('L%s_%08x:' % (SFX, a))
    elif a in labels:
        if a in names or a >= RODATA:          # rodata labels are global so C can use the tables
            if a in comments:
                w('@ ' + comments[a])
            w('    .global %s' % lname(a))
        w('%s:' % lname(a))

def fmt_ins(a, ins):
    m, op = ins.mnemonic, ins.op_str
    if m == 'bl' or BR.match(m):
        t = int(op.lstrip('#'), 16)
        return '%s %s' % (m, lname(t))
    if m.startswith('ldr') and '[pc' in op:
        imm = int(op.split('#')[1].rstrip(']'), 0) if '#' in op else 0
        la = ((a + 4) & ~3) + imm
        return '%s %s, %s' % (m, op.split(',')[0], lname(la))
    if m == 'adr' or (m == 'add' and ', pc,' in op):
        imm = int(op.split('#')[1], 0)
        return 'adr %s, %s' % (op.split(',')[0], lname(((a + 4) & ~3) + imm))
    return '%s %s' % (m, op)

fstarts = sorted(f for f in funcs if f < RODATA)
import bisect
def owner(x):
    if x < fstarts[0] or x >= RODATA or is_hole(x):
        return None
    return fstarts[bisect.bisect_right(fstarts, x) - 1]

# cross-function references to internal labels -> functions that must be replaced together
fused = set()
def note_ref(src, tgt):
    o1, o2 = owner(src), owner(tgt)
    if o1 is not None and o2 is not None and o1 != o2 and tgt != o2:
        fused.add((o1, o2, tgt))
for a0, ins in code.items():
    m, op = ins.mnemonic, ins.op_str
    if m == 'bl' or BR.match(m):
        note_ref(a0, int(op.lstrip('#'), 16))
    if m.startswith('ldr') and '[pc' in op:
        imm = int(op.split('#')[1].rstrip(']'), 0) if '#' in op else 0
        note_ref(a0, ((a0 + 4) & ~3) + imm)
for la, v in ptr_refs.items():
    if v & 1 == 0 or v & ~1 not in funcs:
        note_ref(la, v)
# functions whose last instruction falls through into the next one
TERM = ('b', 'bx', 'pop', 'mov')
fallthru = []
for i, f in enumerate(fstarts):
    nxt = fstarts[i + 1] if i + 1 < len(fstarts) else RODATA
    last = max((x for x in code if f <= x < nxt), default=None)
    if last is None:
        continue
    ins = code[last]
    end = last + ins.size
    if end == nxt and not (ins.mnemonic in ('b', 'bx') or (ins.mnemonic == 'pop' and 'pc' in ins.op_str)
                           or (ins.mnemonic == 'bl' and nxt in switch_tabs)):
        fallthru.append((f, nxt))

a = APP
data_run = []
guard_open = [False]
def guard(f):
    if guard_open[0]:
        w('#endif')
        guard_open[0] = False
    if f is not None:
        w('')
        w('#ifndef C_%s' % lname(f))
        guard_open[0] = True
def flush():
    global data_run
    if data_run:
        w('    .hword ' + ', '.join('0x%04x' % x for x in data_run))
        data_run = []

while a < APP_END:
    # literal pools must stay word aligned when code before them changes size: drop the stock
    # 2-byte zero pad and emit .p2align instead (a no-op when already aligned)
    if a % 4 == 2 and u16(a) == 0 and (a + 2) in data_lit and a not in labels and a not in funcs \
            and a not in code:
        flush()
        a += 2
        continue
    if a % 4 == 0 and a in data_lit and (a - 4) not in data_lit:
        flush()
        w('    .p2align 2, 0')
    if a in fstarts:
        flush(); guard(a)
    if any(a == h[0] for h in DATA_HOLES):
        flush(); guard(None)
        w('@ firmware ID bytes: "XF", 0x0D (reply byte 7), 0x1C (reply byte 6)')
        w('    .global fw_id')
        w('fw_id:')
    if a == RODATA:
        flush(); guard(None)
        w('')
        w('@ ---------------------------------------------------------------- read-only data')
        w('__fw_rodata:')
    if a in funcs or a in labels:
        flush(); emit_label(a)
    if a in switch_tabs:
        flush()
        n, tg = switch_tabs[a]
        w('    .byte %d                                @ %08x  __ARM_common_switch8 table: count, then (target-table)/2' % (n, a))
        for t in tg:
            w('    .byte (%s - %s) / 2' % (lname(t), lname(a)))
        if (n + 2) & 1:
            w('    .byte 0x%02x                            @ pad' % img[a - BASE + n + 2])
        a += (n + 2 + 1) & ~1
        continue
    if a in code:
        flush()
        ins = code[a]
        if a in force_raw:
            enc = ins.bytes[::-1].hex() if ins.size == 2 else (ins.bytes[1::-1].hex() + ins.bytes[3:1:-1].hex())
            w('    %-36s @ %08x  %s %s' % ('.inst.n 0x' + enc if ins.size == 2 else '.inst.w 0x' + enc, a, ins.mnemonic, ins.op_str))
            a += ins.size
            continue
        w('    %-36s @ %08x  %s' % (fmt_ins(a, ins), a, ins.bytes[::-1].hex() if ins.size == 2 else ''))
        a += ins.size
        continue
    if a % 4 == 0 and (a in data_lit or a in ptr_refs or a < APP + 4 * VEC_N):
        flush()
        v = u32(a)
        if a in ptr_refs:
            w('    .word %-30s @ %08x  =0x%08x' % (sym(v), a, v))
        else:
            w('    .word 0x%08x %24s @ %08x' % (v, '', a))
        a += 4
        continue
    data_run.append(u16(a))
    if len(data_run) == 8:
        flush()
    a += 2
flush()
w('    .global __app_image_end')
w('__app_image_end:')
open(out, 'w').write('\n'.join(o) + '\n')

nc = sum(i.size for i in code.values())
print('code bytes %d, funcs %d, literals %d, ptr refs %d' % (nc, len(funcs), len(data_lit), len(ptr_refs)))
# report pointer refs to unusual places
for la, v in sorted(ptr_refs.items()):
    t = v & ~1 if v & 1 else v
    kind = 'fn' if (v & 1 and t in code) else ('code-even' if v in code else 'data')
    if kind != 'fn':
        print('  ptr @%08x -> %08x (%s)' % (la, v, kind))
for o1, o2, t in sorted(fused):
    print('  internal ref: %s -> %s (label %08x inside %s): replace both together' % (lname(o1), lname(t), t, lname(o2)))
for f, n in fallthru:
    print('  fall-through: %s runs into %s' % (lname(f), lname(n)))

# ---- gap report
gaps = []
a = APP
while a < APP_END:
    if covered[a - APP] == 0:
        s = a
        while a < APP_END and covered[a - APP] == 0:
            a += 1
        gaps.append((s, a - s))
    else:
        a += 1
for s0, n in gaps:
    if n > 2:
        print('  data gap %08x +%d' % (s0, n))
