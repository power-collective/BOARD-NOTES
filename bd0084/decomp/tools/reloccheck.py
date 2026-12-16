#!/usr/bin/env python3
"""reloccheck.py A.elf B.elf -- compare two builds' disassembly with addresses stripped and data
words that point into the image replaced by their symbol. Used to prove fw.S is fully symbolic:
a build with padding inserted must differ from the baseline only at the padding."""
import sys, re, subprocess
def norm(elf):
    syms = {}
    for ln in subprocess.run(['arm-none-eabi-nm', elf], capture_output=True, text=True).stdout.split('\n'):
        p = ln.split()
        if len(p) == 3: syms.setdefault(int(p[0], 16), p[2])
    out = []
    for ln in subprocess.run(['arm-none-eabi-objdump', '-d', '-z', '-j', '.text', '--no-show-raw-insn', elf],
                             capture_output=True, text=True).stdout.split('\n')[3:]:
        ln = re.sub(r'^\s*[0-9a-f]+:\s*', '', ln)
        ln = re.sub(r'^[0-9a-f]{8} <', '<', ln)
        ln = re.sub(r'\b[0-9a-f]{7,8} <', '<', ln)
        ln = re.sub(r'; \(.*\)', '', ln)
        def w(m):
            v = int(m.group(1), 16)
            return '=' + syms.get(v & ~1, syms.get(v, m.group(1))) + ('+1' if v & 1 else '') if 0x08000000 <= v < 0x08010000 else m.group(0)
        ln = re.sub(r'\.word\s+0x([0-9a-f]+)', w, ln)
        ln = re.sub(r'#\d+\s*@ 0x[0-9a-f]+', '#pc', ln)
        ln = re.sub(r'\[pc, #\d+\]', '[pc]', ln)
        if ln.strip(): out.append(ln)
    return out
a, b = norm(sys.argv[1]), norm(sys.argv[2])
import difflib
d = [l for l in difflib.unified_diff(a, b, lineterm='', n=0) if not l.startswith(('---', '+++', '@@'))]
print('\n'.join(d[:40])); print(len(d), 'differing lines')
