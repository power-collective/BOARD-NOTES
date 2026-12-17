#!/bin/sh
# runall.sh [N] -- full test suite: byte-identical baseline, every module's random equivalence test,
# the directed harnesses, and whole-image boot traces of the all-C build.
# PY = python with unicorn + capstone.
cd "$(dirname "$0")/.." || exit 1
PY=${PY:-python3}; N=${1:-2000}; rc=0
make -s verify || rc=1
make -s >/dev/null || rc=1
for f in src/board.c src/mainloop.c src/fire.c src/ui.c src/display.c; do
    echo "== equiv $f"; $PY tools/equiv.py $f -n $N || rc=1
done
echo "== core_a_cov (board.c)";    $PY tools/core_a_cov.py 1000 || rc=1
echo "== core_b_cov (mainloop.c)"; $PY tools/core_b_cov.py -n 300 --loops 300 || rc=1
for f in src/fire.c src/ui.c; do echo "== modes_cov $f"; $PY tools/modes_cov.py $f -n 1000 || rc=1; done
echo "== display_cov";             $PY tools/display_cov.py 1 || rc=1
for a in 0x0001 0x0005; do
    echo "== boottrace idr-a $a"; $PY tools/boottrace.py build/full --ticks 3000 --seeds 3 --idr-a $a || rc=1
done
echo "== suite exit $rc"; exit $rc
