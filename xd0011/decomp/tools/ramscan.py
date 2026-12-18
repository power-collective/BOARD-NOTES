#!/usr/bin/env python3
"""ramscan.py fw.S -- which SRAM addresses each function touches (base literal + [rX,#imm])."""
import re, sys, collections
lit = {}
cur = None
lines = open(sys.argv[1]).read().split('\n')
for l in lines:                                    # label -> literal value
    m = re.match(r'^(L[a-z0-9]*_[0-9a-f]+):', l)
    if m: last = m.group(1)
    m2 = re.match(r'\s+\.word 0x(2000[0-9a-f]{4})', l)
    if m2 and last: lit[last] = int(m2.group(1), 16)
    if not l.startswith('L_'): last = None if not m else last
acc = collections.defaultdict(lambda: collections.defaultdict(set))
W = {'ldr': 4, 'str': 4, 'ldrh': 2, 'strh': 2, 'ldrb': 1, 'strb': 1, 'ldrsh': 2, 'ldrsb': 1}
reg = {}
for l in lines:
    m = re.match(r'^([A-Za-z_][\w]*):', l)
    if m and not m.group(1).startswith('L_'):
        cur = m.group(1); reg = {}
    if re.match(r'^L_', l):
        reg = {}            # branch target: forget register knowledge
    m = re.match(r'\s+(\w+)\s+(r\d+), (L[a-z0-9]*_[0-9a-f]+)', l)
    if m and m.group(3) in lit:
        reg[m.group(2)] = lit[m.group(3)]; continue
    m = re.match(r'\s+(ldr|str|ldrh|strh|ldrb|strb|ldrsh|ldrsb)\s+(r\d+), \[(r\d+)(?:, #(0x[0-9a-f]+|\d+))?\]', l)
    if m:
        op, rt, rn, imm = m.groups()
        if rn in reg:
            a = reg[rn] + (int(imm, 0) if imm else 0)
            acc[a][cur].add(('r' if op.startswith('ldr') else 'w') + str(W[op]))
        if op.startswith('ldr') and rt in reg:
            del reg[rt]
        continue
    m = re.match(r'\s+\w+\s+(r\d+)', l)
    if m and m.group(1) in reg:
        del reg[m.group(1)]
for a in sorted(acc):
    print('%08x  %s' % (a, '  '.join('%s(%s)' % (f, ','.join(sorted(k))) for f, k in sorted(acc[a].items()))))
