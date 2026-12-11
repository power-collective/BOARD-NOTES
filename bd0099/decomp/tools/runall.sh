#!/bin/sh
# runall.sh [N] -- full test suite: byte-identical baseline, every module's random equivalence test,
# the directed harnesses, and whole-image boot traces of the all-C build.
# PY = python with unicorn + capstone.
cd "$(dirname "$0")/.." || exit 1
PY=${PY:-python3}; N=${1:-2000}; rc=0
make -s verify || rc=1
make -s >/dev/null || rc=1
for f in src/fire.c src/system.c; do echo "== equiv $f"; $PY tools/equiv.py $f -n $N || rc=1; done
echo "== fire_cov";   $PY tools/fire_cov.py src/fire.c -n 1000 || rc=1
echo "== system_cov"; $PY tools/system_cov.py -n 200 || rc=1
for b in 0x00 0x20; do
    echo "== boottrace idr-b $b"; $PY tools/boottrace.py build/full --ticks 3000 --seeds 3 --idr-b $b || rc=1
done
echo "== suite exit $rc"; exit $rc
