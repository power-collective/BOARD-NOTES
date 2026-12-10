#!/bin/sh
# runall.sh [N] -- full test suite: byte-identical baseline, every module's random equivalence test,
# every directed harness, and whole-image boot traces of the all-C build.
# PY = python with unicorn + capstone.
cd "$(dirname "$0")/.." || exit 1
PY=${PY:-python3}; N=${1:-2000}; rc=0
make -s verify || rc=1
make -s >/dev/null || rc=1
for f in src/comms.c src/display.c src/power.c src/system.c src/tasks.c src/ui.c; do
    echo "== equiv $f"; $PY tools/equiv.py $f -n $N || rc=1
done
echo "== comms_cov";   $PY tools/comms_cov.py 1000 || rc=1
echo "== display_cov"; $PY tools/display_cov.py || rc=1
echo "== power_cov";   $PY tools/power_cov.py 1000 || rc=1
echo "== system_cov";  $PY tools/system_cov.py -n 300 --loops 300 || rc=1
echo "== tasks_cov";   $PY tools/tasks_cov.py -n 1000 || rc=1
echo "== ui_cov";      $PY tools/ui_cov.py 1000 || rc=1
for idr in 0x0001 0x0000 0x0801; do
    echo "== boottrace idr-a $idr"; $PY tools/boottrace.py build/full --ticks 3000 --seeds 3 --idr-a $idr || rc=1
done
echo "== suite exit $rc"; exit $rc
