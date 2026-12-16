#!/bin/sh
# Full test suite: every module alone and inside the all-C build, then the directed harnesses.
# usage: PY=<python with unicorn+capstone> tools/runall.sh [N]
PY=${PY:-python3}; N=${1:-2000}
cd "$(dirname "$0")/.." || exit 1
make --no-print-directory verify || exit 1
make --no-print-directory BUILD=build/full >/dev/null || exit 1
for m in system display leds power main; do
  echo "== equiv $m (alone)";    $PY tools/equiv.py src/$m.c -n $N
  echo "== equiv $m (all C)";    $PY tools/equiv.py src/$m.c -n $N --full
done
for c in tools/*_cov.py; do echo "== $c"; $PY $c; done
echo ALLDONE
