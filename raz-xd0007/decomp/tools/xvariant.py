#!/usr/bin/env python3
"""xvariant.py A B [--names] [--diff] -- compare two variants' generated asm (src/fw_<v>.S).

Functions are paired by order (both images come from one code base; the linker kept the
object order), allowing inserted/deleted functions via a sequence alignment on normalised
bodies. Every label address of B is then mapped to the A address it corresponds to, and each
function's text is compared *with* literal-pool values (RAM addresses, constants), so a changed
constant or a corrupt dump word shows up -- unlike a plain normalised match.

  --diff        print a unified diff for every function that differs
  --rodata      compare the read-only data (after mapping pointers)
  --names OUT   write B's names file from tools/names_<A>.txt via the pairing
"""
import sys, re, os, difflib, argparse
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import variants

FN = re.compile(r'^(\w+):$')
ADDR = re.compile(r'@ ([0-9a-f]{8})')


def parse(v):
    """-> list of (name, start_addr, [lines]) for every function, plus rodata lines"""
    # compare unnamed (address-labelled) listings so the label addresses are the real ones
    out = os.path.join(ROOT, 'build', 'xv_%s.S' % v)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    import subprocess
    subprocess.run([sys.executable, os.path.join(HERE, 'gen.py'), v, out], check=True, capture_output=True)
    L = open(out).read().replace('fn%s_' % v, 'fn_').replace('L%s_' % v, 'L_').split('\n')
    funcs, cur, rod = [], None, []
    in_rod = False
    pending = None
    for ln in L:
        if ln.startswith('__fw_rodata:'):
            in_rod = True; cur = None; continue
        if in_rod:
            rod.append(ln); continue
        m = re.match(r'^#ifndef C_(\w+)$', ln)
        if m:
            pending = m.group(1); continue
        m = FN.match(ln)
        if m and pending and m.group(1) == pending:
            cur = [pending, None, []]; funcs.append(cur); pending = None; continue
        if ln.startswith('#endif'):
            cur = None; continue
        if cur is not None:
            a = ADDR.search(ln)
            if a and cur[1] is None:
                cur[1] = int(a.group(1), 16)
            cur[2].append(ln)
    return funcs, rod


def label_addrs(lines):
    """addresses of every label defined inside a function, relative order"""
    out, nxt = [], None
    for ln in lines:
        m = re.match(r'^(L_|fn_)([0-9a-f]{8}):$', ln)
        if m:
            out.append(int(m.group(2), 16))
    return out


def norm(lines, amap=None):
    """strip addresses/encodings; map label names through amap (B addr -> A addr)"""
    out = []
    for ln in lines:
        t = re.sub(r'\s*@ [0-9a-f]{8}.*$', '', ln).rstrip()
        if amap is None:
            t = re.sub(r'\b(fn|L)_080[0-9a-f]{5}', 'LBL', t)
        else:
            t = re.sub(r'\b(fn|L)_(080[0-9a-f]{5})',
                       lambda m: 'X_%08x' % amap(int(m.group(2), 16)), t)
        out.append(t)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('a'); ap.add_argument('b')
    ap.add_argument('--diff', action='store_true')
    ap.add_argument('--rodata', action='store_true')
    ap.add_argument('--names')
    o = ap.parse_args()
    fa, ra = parse(o.a)
    fb, rb = parse(o.b)
    ka = [tuple(norm(f[2])) for f in fa]
    kb = [tuple(norm(f[2])) for f in fb]
    sm = difflib.SequenceMatcher(None, ka, kb, autojunk=False)
    pairs = []          # (ia, ib)
    for tag, i1, i2, j1, j2 in sm.get_opcodes():
        if tag == 'equal' or (tag == 'replace' and i2 - i1 == j2 - j1):
            pairs += list(zip(range(i1, i2), range(j1, j2)))
        else:
            # unequal replace/insert/delete: pair greedily by similarity
            for j in range(j1, j2):
                best = max(range(i1, i2), key=lambda i: difflib.SequenceMatcher(None, ka[i], kb[j]).ratio(),
                           default=None)
                if best is not None and difflib.SequenceMatcher(None, ka[best], kb[j]).ratio() > 0.6:
                    pairs.append((best, j))
                else:
                    print('only in %s: %s (%d lines)' % (o.b, fb[j][0], len(fb[j][2])))
            paired_a = set(p[0] for p in pairs)
            for i in range(i1, i2):
                if i not in paired_a:
                    print('only in %s: %s (%d lines)' % (o.a, fa[i][0], len(fa[i][2])))
    amap = {}
    for ia, ib in pairs:
        la, lb = label_addrs(fa[ia][2]), label_addrs(fb[ib][2])
        amap[fb[ib][1]] = fa[ia][1]
        if len(la) == len(lb):
            amap.update(zip(lb, la))
        else:
            # align the bodies and pair label lines inside equal runs
            A_, B_ = fa[ia][2], fb[ib][2]
            sm2 = difflib.SequenceMatcher(None, norm(A_), norm(B_), autojunk=False)
            for tag, i1, i2, j1, j2 in sm2.get_opcodes():
                if tag != 'equal':
                    continue
                for k in range(i2 - i1):
                    ma = re.match(r'^(?:L_|fn_)([0-9a-f]{8}):$', A_[i1 + k])
                    mb = re.match(r'^(?:L_|fn_)([0-9a-f]{8}):$', B_[j1 + k])
                    if ma and mb:
                        amap[int(mb.group(1), 16)] = int(ma.group(1), 16)
    # rodata labels: pair by order
    rla = [int(m.group(1), 16) for m in (re.match(r'^L_([0-9a-f]{8}):', x) for x in ra) if m]
    rlb = [int(m.group(1), 16) for m in (re.match(r'^L_([0-9a-f]{8}):', x) for x in rb) if m]
    if len(rla) == len(rlb):
        amap.update(zip(rlb, rla))
    ndiff = 0
    for ia, ib in pairs:
        A = norm(fa[ia][2], lambda x: x)
        B = norm(fb[ib][2], lambda x: amap.get(x, 0xEEEEEEEE))
        if A != B:
            ndiff += 1
            print('DIFF %s (%s) ~ %s (%s)' % (fa[ia][0], o.a, fb[ib][0], o.b))
            if o.diff:
                for l in difflib.unified_diff(A, B, lineterm='', n=1):
                    if not l.startswith(('---', '+++')):
                        print('    ' + l)
    print('%d paired, %d differ' % (len(pairs), ndiff))
    if o.rodata:
        A = norm(ra, lambda x: x); B = norm(rb, lambda x: amap.get(x, 0xEEEEEEEE))
        for l in difflib.unified_diff(A, B, lineterm='', n=1):
            if not l.startswith(('---', '+++')):
                print('  rodata ' + l)
    if o.names:
        names = {}
        p = os.path.join(HERE, 'names_%s.txt' % o.a)
        for ln in open(p):
            s = ln.split('#', 1)
            q = s[0].split()
            if len(q) >= 2:
                names[int(q[0], 16)] = (q[1], ('#' + s[1].rstrip('\n')) if len(s) > 1 else '')
        inv = {}
        for bk, ak in amap.items():
            inv.setdefault(ak, bk)
        with open(o.names, 'w') as f:
            f.write('# generated by xvariant.py from names_%s.txt -- edit names_%s.txt instead\n' % (o.a, o.a))
            for ak in sorted(names):
                if ak in inv:
                    n, c = names[ak]
                    f.write('%08x %s %s\n' % (inv[ak], n, c))
                elif ak < 0x20000000:
                    print('unmapped name: %08x %s' % (ak, names[ak][0]))
            # unnamed functions and rodata labels keep image A's address-based name in every
            # variant, so one C file links against all three builds
            fstart_a = set(f[1] for f in fa)
            rod_a = set(rla)
            for bk, ak in sorted(amap.items()):
                if ak in names or bk == ak and False:
                    continue
                if ak in fstart_a:
                    f.write('%08x fn_%08x\n' % (bk, ak))
                elif ak in rod_a:
                    f.write('%08x L_%08x\n' % (bk, ak))


if __name__ == '__main__':
    main()
