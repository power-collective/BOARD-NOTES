#!/usr/bin/env python3
"""dossier.py [fw.S] -- per function: size, callers, callees, literal constants (RAM / peripheral
addresses, other values). Reads src/fw.S as generated (labels + '@ addr' comments)."""
import re, sys, collections
src = sys.argv[1] if len(sys.argv) > 1 else 'src/fw.S'
lines = open(src).read().split('\n')
func = None; info = collections.OrderedDict(); lit = {}; label_owner = {}
cur_labels = []
for ln in lines:
    m = re.match(r'^([A-Za-z_][\w.]*):', ln)
    if m:
        name = m.group(1)
        cur_labels.append(name)
        continue
    if ln.strip().startswith('.thumb_func'):
        func = None
    m = re.match(r'^\s+\.type (\S+), %function', ln)
    if m:
        func = m.group(1); info[func] = {'calls': [], 'lits': [], 'size': 0, 'addr': None}
        continue
    m = re.search(r'@ ([0-9a-f]{8})', ln)
    if m and func:
        for l in cur_labels: label_owner[l] = func
        cur_labels = []
        a = int(m.group(1), 16)
        if info[func]['addr'] is None: info[func]['addr'] = a
        s = ln.strip()
        if s.startswith('.word'):
            v = s.split()[1]
            lit[label_owner.get(v, None)] = None
            info[func]['lits'].append(s.split('@')[1].split('=')[-1].strip() if '=' in s else v)
        else:
            b = re.match(r'\s+(bl|b\w*)\s+(\w+)', ln)
            if b and b.group(1) == 'bl': info[func]['calls'].append(b.group(2))
callers = collections.defaultdict(set)
for f, d in info.items():
    for c in d['calls']: callers[c].add(f)
for f, d in info.items():
    if d['addr'] is None: continue
    ls = []
    for v in d['lits']:
        try: x = int(v, 16)
        except ValueError: ls.append(v); continue
        ls.append(v if not (0x08000000 <= x < 0x08010000) else v)
    print('%s @%08x' % (f, d['addr']))
    if callers[f]: print('   from:', ' '.join(sorted(callers[f])))
    cs = list(dict.fromkeys(d['calls']))
    if cs: print('   calls:', ' '.join(cs))
    if ls: print('   lits:', ' '.join(dict.fromkeys(ls)))
