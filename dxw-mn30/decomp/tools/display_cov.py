#!/usr/bin/env python3
"""display_cov.py -- did the equivalence trials reach every stock instruction of the display module?

    $PY tools/display_cov.py [-n 2000]

Runs the same trials as tools/equiv.py (same seeds, args and SETUP from tools/args_display.py) on
the stock build only, records every executed PC, and lists the stock instructions of each replaced
function that no trial executed. Run tools/equiv.py first (it builds build/baseline)."""
import os, re, sys, argparse, importlib.util
from unicorn import UC_HOOK_CODE

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import equiv  # noqa: E402

ROOT = equiv.ROOT


def stock_insns(fn):
    """Instruction addresses of fn in src/fw.S (the asm branch of its #ifdef)."""
    src = open(os.path.join(ROOT, 'src', 'fw.S')).read().splitlines()
    out, on = [], False
    for ln in src:
        if ln.startswith(fn + ':'):
            on = True
        elif on and ln.startswith('#endif'):
            break
        elif on:
            m = re.search(r'@ (0800[0-9a-f]{4})(\s|$)', ln)
            if m and not re.match(r'\s+\.(word|hword|byte)', ln):
                out.append(int(m.group(1), 16))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-n', type=int, default=2000)
    ap.add_argument('--seed', type=int, default=1)
    a = ap.parse_args()
    spec = importlib.util.spec_from_file_location('args_display', os.path.join(HERE, 'args_display.py'))
    mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(mod)
    equiv.ARGC.update(mod.ARGC)
    src = open(os.path.join(ROOT, 'src', 'display.c')).read()
    funcs = re.search(r'REPLACES:(.*?)\*/', src, re.S).group(1).split()
    syms = equiv.symbols('build/baseline/app.elf')
    emu = equiv.Emu(equiv.load_image('build/baseline'))
    seen = set()
    emu.uc.hook_add(UC_HOOK_CODE, lambda uc, addr, size, _: seen.add(addr), begin=0x08001800, end=0x08005FFF)
    total_miss = 0
    for f in funcs:
        for t in range(a.n):
            seed = a.seed * 1000003 + t
            gen = mod.ARGS.get(f)
            args = gen(equiv.R(seed ^ 0x5A5A)) if gen else []
            emu.run(seed, syms[f], args, 50000, t % 4 != 3, mod.SETUP.get(f))
    for f in funcs:
        miss = [x for x in stock_insns(f) if x not in seen]
        total_miss += len(miss)
        print('%-14s %3d insns, %s' % (f, len(stock_insns(f)),
              'all reached' if not miss else 'NOT reached: ' + ' '.join('%08x' % x for x in miss)))
    sys.exit(1 if total_miss else 0)


if __name__ == '__main__':
    main()
