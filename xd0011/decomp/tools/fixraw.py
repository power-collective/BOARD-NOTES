#!/usr/bin/env python3
"""Add every instruction whose GAS encoding differs from stock to raw_enc.txt."""
"""fixraw.py VARIANT BUILT.bin FW.S"""
import re, sys, os
here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, here)
import variants
vn, vc = variants.get(sys.argv[1])
a = open(sys.argv[2], 'rb').read(); b = open(vc['path'], 'rb').read()[:vc['app_end'] - 0x08000000]
diff = set(0x08000000 + i for i in range(len(a)) if a[i] != b[i])
starts = []
for ln in open(sys.argv[3]):
    m = re.search(r'@ ([0-9a-f]{8})', ln)
    if m and not ln.lstrip().startswith(('.word', '.hword', '.byte')):
        starts.append(int(m.group(1), 16))
starts.sort()
import bisect
hit = set()
for d in diff:
    i = bisect.bisect_right(starts, d) - 1
    hit.add(starts[i])
p = os.path.join(here, 'raw_enc_%s.txt' % vn)
old = set(open(p).read().split()) if os.path.exists(p) else set()
new = old | set('%08x' % h for h in hit)
open(p, 'w').write('\n'.join(sorted(new)) + '\n')
print('raw encodings: %d (+%d)' % (len(new), len(new) - len(old)))
