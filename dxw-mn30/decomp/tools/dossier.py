#!/usr/bin/env python3
"""dossier.py [names.txt] -- per-function summary of build/fw.S: size, callers, callees (hidden ones marked),
peripheral and RAM literals."""
import re, sys, collections
src = open('build/fw.S').read().splitlines()
lit = {}
for ln in src:
    m = re.match(r'(L_[0-9a-f]{8}|\w+):?$', ln.strip())
for i, ln in enumerate(src):
    m = re.match(r'^(L_[0-9a-f]{8}):$', ln)
    if m and i + 1 < len(src):
        n = re.match(r'\s+\.word (\S+)', src[i + 1])
        if n: lit[m.group(1)] = n.group(1)
cur = None; info = collections.OrderedDict()
for ln in src:
    m = re.match(r'^(\w+):$', ln)
    if m and not m.group(1).startswith(('L_', '__slot')) and '.type' in prev:
        cur = m.group(1); info[cur] = dict(calls=[], per=set(), ram=set(), n=0)
    prev = ln
    if cur is None: continue
    s = ln.strip()
    if '@ 0800' in s: info[cur]['n'] += 1
    m = re.match(r'bl (\w+)', s)
    if m: info[cur]['calls'].append(m.group(1))
    m = re.search(r'bl (hid_\w+)\s+\(hidden', s)
    if m: info[cur]['calls'].append('*' + m.group(1))
    m = re.match(r'ldr\w* r\d+, (L_[0-9a-f]{8})', s)
    if m and m.group(1) in lit:
        v = lit[m.group(1)]
        if v.startswith('0x4'): info[cur]['per'].add(v)
        elif v.startswith('0x2'): info[cur]['ram'].add(v)
callers = collections.defaultdict(set)
for f, d in info.items():
    for c in d['calls']: callers[c.lstrip('*')].add(f)
for f, d in info.items():
    print('%s  insns=%d callers=%s' % (f, d['n'], ','.join(sorted(callers[f])) or '-'))
    cs = collections.Counter(d['calls'])
    if cs: print('   calls: ' + ' '.join('%s%s' % (k, 'x%d' % v if v > 1 else '') for k, v in cs.items()))
    if d['per']: print('   periph: ' + ' '.join(sorted(d['per'])))
    if d['ram']: print('   ram: ' + ' '.join(sorted(d['ram'])))
