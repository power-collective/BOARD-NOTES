#!/bin/sh
# runall.sh [N] -- full test suite: byte-identical baseline, every module's random equivalence test,
# the directed harnesses, and whole-image boot traces of the all-C build.
# PY = python with unicorn + capstone.
cd "$(dirname "$0")/.." || exit 1
PY=${PY:-python3}; N=${1:-2000}; rc=0
make -s verify || rc=1
make -s >/dev/null || rc=1
for f in src/display.c src/ui.c src/fire.c src/modes.c src/system.c; do
    echo "== equiv $f"; $PY tools/equiv.py $f -n $N || rc=1
done
echo "== equiv (budget) modes"; $PY tools/equiv.py src/modes.c fn_08006a00 fn_08000dd0 fn_08000ae4 -n 500 --limit 2000000 || rc=1
echo "== ui_cov";     $PY tools/ui_cov.py 1000 || rc=1
for f in src/modes.c src/fire.c; do echo "== modes_cov $f"; $PY tools/modes_cov.py $f -n 1000 || rc=1; done
echo "== system_cov"; $PY tools/system_cov.py || rc=1
for a in 0x0000 0x0020; do
    echo "== boottrace idr-a $a"; $PY tools/boottrace.py build/full --ticks 3000 --seeds 3 --idr-a $a || rc=1
done
echo "== suite exit $rc"; exit $rc
