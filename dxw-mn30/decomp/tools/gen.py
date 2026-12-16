#!/usr/bin/env python3
"""gen.py OUT.S [names.txt]
Reassembler for the readable part of the DXW-MN30 B V1.3 firmware (0x08001800..0x08005A9C).

The first 6 KB (0x08000000..0x080017FF) is SDK read-protected: it is not in the dump, and
it stays on the chip untouched. That hidden code calls into this region at fixed addresses
and reads tables here, so the layout here is PINNED:
  * the listing is one section placed at 0x08001800, and every byte keeps its address;
  * a function replaced by C keeps its slot: the slot gets a jump stub (veneer) to the C
    version and the rest of the slot becomes free space for C code (tools/pack.py);
  * branches into the hidden region are emitted as raw encodings (fixed addresses).
"""
import sys, struct, re, os, bisect
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB, CS_MODE_MCLASS

HERE = os.path.dirname(os.path.abspath(__file__))
IMG = os.path.join(HERE, '..', '..', 'mn30_flash.bin')
BASE = 0x08000000
LO = 0x08001800            # first readable byte (end of SDK-protected pages 0..2)
END = 0x08005A9C           # end of the compressed RW image
RODATA = 0x080059C8        # HAL clock tables, region table, compressed RW data
SWITCH8 = 0x08003DC8       # __ARM_common_switch8
HIDDEN_TAIL_END = 0x0800180A   # 0x08001800..0x08001809: tail of a hidden-region function

img = open(IMG, 'rb').read()
out = sys.argv[1]
names, comments = {}, {}
if len(sys.argv) > 2:
    for ln in open(sys.argv[2]):
        ln = ln.split('#', 1)
        c = ln[1].strip() if len(ln) > 1 else ''
        p = ln[0].split()
        if len(p) >= 2:
            a = int(p[0], 16)
            names[a] = p[1]
            if c:
                comments[a] = c

md = Cs(CS_ARCH_ARM, CS_MODE_THUMB | CS_MODE_MCLASS)
def u32(a): return struct.unpack_from('<I', img, a - BASE)[0]
def u16(a): return struct.unpack_from('<H', img, a - BASE)[0]
def dec(a): return next(md.disasm(img[a - BASE:a - BASE + 4], a, 1), None)
def in_img(v): return LO <= v < END
def hidden(v): return BASE <= v < LO

# Entry points: calls/returns observed crossing from the hidden region (BOOT_TRACE.md,
# boot_trace.jsonl.gz), the HardFault vector, and function starts found by gap seeding.
SEEDS = []
for ln in open(os.path.join(HERE, 'entries.txt')):
    q = ln.split('#', 1)[0].split()
    if q:
        SEEDS.append(int(q[0], 16))

BR = re.compile(r'^b(eq|ne|hs|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|cs|cc)?$')
code, data_lit, funcs, labels, adr_targets = {}, set(), set(), set(), set()
switch_tabs, hid_refs = {}, {}

def trace(start):
    work = [start]
    while work:
        a = work.pop()
        while in_img(a) and a < RODATA and a not in code and a >= HIDDEN_TAIL_END:
            if a in data_lit or (a - 2) in data_lit or any(t <= a < t + ((n + 3) & ~1) for t, (n, _) in switch_tabs.items()):
                break
            ins = dec(a)
            if ins is None:
                print('undecodable at %08x' % a); break
            code[a] = ins
            m, op = ins.mnemonic, ins.op_str
            nxt = a + ins.size
            if m == 'bl':
                t = int(op.lstrip('#'), 16)
                if hidden(t):
                    hid_refs[a] = t
                else:
                    funcs.add(t); work.append(t)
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
                t = int(op.lstrip('#'), 16)
                if hidden(t):
                    hid_refs[a] = t
                else:
                    labels.add(t); work.append(t)
                if m == 'b':
                    break
            elif m == 'bx' or (m == 'pop' and 'pc' in op) or (m == 'mov' and op.startswith('pc')):
                break
            if m.startswith('ldr') and '[pc' in op:
                imm = int(op.split('#')[1].rstrip(']'), 0) if '#' in op else 0
                la = ((a + 4) & ~3) + imm
                data_lit.add(la)
                v = u32(la)
                if v & 1 and in_img(v) and (v & ~1) < RODATA and (v & ~1) not in code:
                    funcs.add(v & ~1); work.append(v & ~1)
            if m == 'adr' or (m == 'add' and ', pc,' in op):
                imm = int(op.split('#')[1], 0)
                adr_targets.add(((a + 4) & ~3) + imm)
            a = nxt

for s in SEEDS:
    funcs.add(s)
for it in range(8):
    before = (len(code), len(data_lit))
    for s in sorted(funcs):
        trace(s)
    bad = [a for a in code if any(x in data_lit for x in (a, a - 2)) or
           (code[a].size == 4 and (a + 2) in data_lit)]
    for a in bad:
        del code[a]
    if (len(code), len(data_lit)) == before and not bad:
        break

covered = bytearray(END - LO)
for a, ins in code.items():
    covered[a - LO:a - LO + ins.size] = b'\1' * ins.size
for la in data_lit:
    covered[la - LO:la - LO + 4] = b'\2' * 4
for tb, (n, t) in switch_tabs.items():
    for k in range((n + 3) & ~1):
        covered[tb - LO + k] = 3
covered[0:HIDDEN_TAIL_END - LO] = b'\4' * (HIDDEN_TAIL_END - LO)

# pointer words: literal pools and aligned words in rodata
ptr_refs = {}
for la in sorted(data_lit):
    v = u32(la)
    if in_img(v) or v == END:
        ptr_refs[la] = v
for a in range(RODATA, END, 4):
    v = u32(a)
    if in_img(v) or v == END:
        ptr_refs[a] = v
for la, v in ptr_refs.items():
    if v & 1 and (v & ~1) in code:
        funcs.add(v & ~1)
    elif v & 1:
        labels.add(v - 1)
    else:
        labels.add(v)
labels |= adr_targets | data_lit

def lname(a):
    if a in names:
        return names[a]
    if a in funcs:
        return 'fn_%08x' % a
    return 'L_%08x' % a

def sym(v):
    if v == END:
        return '__fw_end'
    if v & 1 and (v & ~1) in funcs:
        return lname(v & ~1)
    if v in funcs:
        return 'L_%08x' % v
    if v & 1:
        return lname(v - 1) + '+1'
    return lname(v)

def hidname(t):
    return names.get(t, 'hid_%08x' % t)

fstarts = sorted(f for f in funcs if f < RODATA)
def owner(x):
    if x < fstarts[0] or x >= RODATA:
        return None
    return fstarts[bisect.bisect_right(fstarts, x) - 1]

fused = set()
def note_ref(src, tgt):
    o1, o2 = owner(src), owner(tgt)
    if o1 is not None and o2 is not None and o1 != o2 and tgt != o2:
        fused.add((o1, o2, tgt))
for a0, ins in code.items():
    m, op = ins.mnemonic, ins.op_str
    if (m == 'bl' or BR.match(m)) and a0 not in hid_refs:
        note_ref(a0, int(op.lstrip('#'), 16))
    if m.startswith('ldr') and '[pc' in op:
        imm = int(op.split('#')[1].rstrip(']'), 0) if '#' in op else 0
        note_ref(a0, ((a0 + 4) & ~3) + imm)
for la, v in ptr_refs.items():
    if v & 1 == 0 or v & ~1 not in funcs:
        note_ref(la, v)
fallthru = []
for i, f in enumerate(fstarts):
    nxt = fstarts[i + 1] if i + 1 < len(fstarts) else RODATA
    last = max((x for x in code if f <= x < nxt), default=None)
    if last is None:
        continue
    ins = code[last]
    if last + ins.size == nxt and not (ins.mnemonic in ('b', 'bx') or (ins.mnemonic == 'pop' and 'pc' in ins.op_str)
                                       or (ins.mnemonic == 'bl' and nxt in switch_tabs)):
        fallthru.append((f, nxt))

# Sections must start and end 4-aligned: gas resolves pc-relative literal offsets assuming a
# 4-aligned section base, and pads a section's end to its alignment. So a function starting at
# 2 mod 4 gets a 'lead' halfword: its stub section starts 2 bytes early and carries the stock
# halfword there (the previous function's last halfword or padding), emitted raw and unguarded.
def lead(f):
    return f - 2 if f % 4 else f
LEADS = {lead(f): f for f in fstarts if lead(f) != f}
# slot of f: f .. lead(next function) (or RODATA), always ending 4-aligned
slot_end = {f: (lead(fstarts[i + 1]) if i + 1 < len(fstarts) else RODATA) for i, f in enumerate(fstarts)}

o = []
w = o.append
w('@ Generated by tools/gen.py from mn30_flash.bin -- DXW-MN30 B V1.3 (PY32F030), %08x..%08x' % (LO, END))
w('@ PINNED LAYOUT: this section is linked at 0x%08x and every byte keeps its stock address,' % LO)
w('@ because the SDK-protected code below 0x%08x calls in here at fixed addresses.' % LO)
w('@ A function replaced by C (-DC_<name>) becomes a jump stub to the C version; the rest of its')
w('@ slot is padded and handed to tools/pack.py as free space.')
w('    .syntax unified')
w('    .cpu cortex-m0')
w('    .thumb')
w('    .section .text.fw,"ax",%progbits')
w('    .p2align 2')
w('    .global __fw_start')
w('__fw_start:')

def veneer_words(f):
    """push {r0,r1}; ldr r0,[pc,#k]; str r0,[sp,#4]; pop {r0,pc}; [pad]; .word target.
    Preserves r0-r3, r12, lr and the stack, so it also works as an IRQ entry (lr = EXC_RETURN).
    Raw encodings: the slot may start at a 2 mod 4 address, which gas cannot know."""
    lit = (f + 8 + 3) & ~3
    k = (lit - ((f + 2 + 4) & ~3)) // 4
    hw = [0xb403, 0x4800 | k, 0x9001, 0xbd01] + ([0xffff] if lit != f + 8 else [])
    return hw, lit + 4 - f

def cont_start(f):
    return slot_end[f]     # 4-aligned by construction

def open_slot(f):
    n = lname(f)
    hw, vlen = veneer_words(f)
    w('')
    w('#ifdef C_%s' % n)
    if lead(f) == f:
        w('    .section .text.fw.v_%08x,"ax",%%progbits   @ placed at 0x%08x by tools/pack.py' % (f, f))
    w('    .global __slot_%s' % n)
    w('__slot_%s:                                  @ veneer -> C %s (slot 0x%08x..0x%08x)' % (n, n, f, slot_end[f]))
    w('    .hword ' + ', '.join('0x%04x' % x for x in hw))
    w('    .word %s' % n)
    w('#else')

def close_slot(f):
    n = lname(f)
    w('#endif')
    w('#ifdef C_%s' % n)
    w('    .section .text.fw.c_%08x,"ax",%%progbits   @ stock code continues at 0x%08x' % (f, cont_start(f)))
    w('    .p2align 2                                @ (placed 4-aligned by pack.py; tells gas so)')
    w('#endif')

guard_open = [None]
def guard(f):
    if guard_open[0] is not None:
        close_slot(guard_open[0])
        guard_open[0] = None
    if f is not None:
        open_slot(f)
        guard_open[0] = f

def emit_label(a):
    if a in funcs:
        n = lname(a)
        if a in comments:
            w('@ ' + comments[a])
        w('    .global %s' % n)
        w('    .thumb_func')
        w('    .type %s, %%function' % n)
        w('%s:' % n)
        if any(v == a for v in ptr_refs.values()):
            w('L_%08x:' % a)
    elif a in labels:
        if a in names or a >= RODATA:
            if a in comments:
                w('@ ' + comments[a])
            w('    .global %s' % lname(a))
        w('%s:' % lname(a))

def raw(ins):
    b = ins.bytes
    return ('.inst.n 0x' + b[::-1].hex()) if ins.size == 2 else ('.inst.w 0x' + b[1::-1].hex() + b[3:1:-1].hex())

def fmt_ins(a, ins):
    m, op = ins.mnemonic, ins.op_str
    if a in hid_refs:
        return raw(ins), '%s %s  (hidden region)' % (m, hidname(hid_refs[a]))
    if m == 'bl' or BR.match(m):
        return '%s %s' % (m, lname(int(op.lstrip('#'), 16))), ''
    if m.startswith('ldr') and '[pc' in op:
        imm = int(op.split('#')[1].rstrip(']'), 0) if '#' in op else 0
        return '%s %s, %s' % (m, op.split(',')[0], lname(((a + 4) & ~3) + imm)), ''
    if m == 'adr' or (m == 'add' and ', pc,' in op):
        imm = int(op.split('#')[1], 0)
        return 'adr %s, %s' % (op.split(',')[0], lname(((a + 4) & ~3) + imm)), ''
    if ins.size == 2 and (u16(a) >> 10) in (0b000111,) and ((u16(a) >> 3) & 7) == (u16(a) & 7):
        return raw(ins), '%s %s  (3-operand imm3 form; gas would pick the imm8 form)' % (m, op)
    if m == 'nop':                       # gas -mcpu=cortex-m0 would emit mov r8,r8 (46c0)
        return '.inst.n 0xbf00', 'nop'
    return '%s %s' % (m, op), ''

data_run = []
def flush():
    global data_run
    if data_run:
        w('    .hword ' + ', '.join('0x%04x' % x for x in data_run))
        data_run = []

a = LO
w('@ 0x%08x..0x%08x: last instructions of a function in the hidden region' % (LO, HIDDEN_TAIL_END - 1))
def next_lead_inside(a, size):
    return next((L for L in LEADS if a < L < a + size), None)

while a < END:
    if a in LEADS:
        f = LEADS[a]
        flush(); guard(None)
        w('')
        w('#ifdef C_%s' % lname(f))
        w('    .section .text.fw.v_%08x,"ax",%%progbits   @ placed at 0x%08x by tools/pack.py' % (f, a))
        w('#endif')
        if a in funcs or a in labels:
            emit_label(a)
        w('    .hword 0x%04x                        @ %08x  last stock halfword before %s (kept in place)' % (u16(a), a, lname(f)))
        a += 2
        continue
    if a in fstarts:
        flush(); guard(a)
    if a == RODATA:
        flush(); guard(None)
        w('')
        w('@ ---------------------------------------------------------------- read-only data')
        w('@ also read by the hidden region (region table at 0x08005A5C, compressed RW data) -- pinned')
        w('__fw_rodata:')
    if a in funcs or a in labels:
        flush(); emit_label(a)
    if a in switch_tabs and next_lead_inside(a, (switch_tabs[a][0] + 3) & ~1):
        raise SystemExit('switch table at %08x straddles a slot boundary' % a)
    if a in code and next_lead_inside(a, code[a].size):
        flush()
        ins = code[a]
        w('    .hword 0x%04x                        @ %08x  first half of %s %s (second half is the next slot\'s lead)' % (u16(a), a, ins.mnemonic, ins.op_str))
        a += 2
        continue
    if a in switch_tabs:
        flush()
        n, tg = switch_tabs[a]
        w('    .byte %d                                @ %08x  __ARM_common_switch8 table: count, then (target-table)/2' % (n, a))
        for t in tg:
            w('    .byte (%s - %s) / 2' % (lname(t), lname(a)))
        if (n + 2) & 1:
            w('    .byte 0x%02x                            @ pad' % img[a - BASE + n + 2])
        a += (n + 3) & ~1
        continue
    if a in code:
        flush()
        ins = code[a]
        s, c = fmt_ins(a, ins)
        w('    %-36s @ %08x  %s' % (s, a, c or (ins.bytes[::-1].hex() if ins.size == 2 else '')))
        a += ins.size
        continue
    if a % 4 == 0 and (a in data_lit or a in ptr_refs) and not next_lead_inside(a, 4):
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
guard(None)
w('    .global __fw_end')
w('__fw_end:')
open(out, 'w').write('\n'.join(o) + '\n')

nc = sum(i.size for i in code.values())
print('code bytes %d, funcs %d, literals %d, ptr refs %d, hidden-region branches %d (%d targets)' % (
    nc, len(fstarts), len(data_lit), len(ptr_refs), len(hid_refs), len(set(hid_refs.values()))))
for o1, o2, t in sorted(fused):
    print('  internal ref: %s -> %s (label %08x inside %s)' % (lname(o1), lname(t), t, lname(o2)))
for f, n in fallthru:
    print('  fall-through: %s runs into %s' % (lname(f), lname(n)))
a = LO
while a < END:
    if covered[a - LO] == 0:
        s = a
        while a < END and covered[a - LO] == 0:
            a += 1
        if a - s > 2 or u16(s) != 0:
            print('  data gap %08x +%d' % (s, a - s))
    else:
        a += 1
SIDE = os.path.abspath(out) == os.path.abspath(os.path.join(HERE, '..', 'src', 'fw.S'))
if not SIDE:
    sys.exit(0)        # a check run: leave tools/slots.txt and tools/hidden_calls.txt alone
with open(os.path.join(HERE, 'slots.txt'), 'w') as f:
    for x in fstarts:
        f.write('%08x %08x %08x %08x %08x %s\n' % (x, lead(x), slot_end[x], x + veneer_words(x)[1], cont_start(x), lname(x)))
with open(os.path.join(HERE, 'hidden_calls.txt'), 'w') as f:
    for a0, t in sorted(hid_refs.items()):
        f.write('%08x %08x %s %s\n' % (a0, t, code[a0].mnemonic, lname(owner(a0)) if owner(a0) else '?'))
