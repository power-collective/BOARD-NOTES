#!/bin/sh
# runall.sh [N] -- full test suite: byte-identical baseline, every module's random equivalence test,
# the directed harnesses, and whole-image boot traces of the all-C build. PY = python with unicorn +
# capstone.
cd "$(dirname "$0")/.." || exit 1
PY=${PY:-python3}; N=${1:-2000}; rc=0; export V=m1
make -s verify || rc=1
make -s V=m1 >/dev/null || rc=1
for f in src/sys_a_tick_irq.c src/mainloop.c src/fire.c src/power.c src/ui.c src/lcd.c src/spiflash.c; do
    echo "== equiv $f"; $PY tools/equiv.py $f -n $N || rc=1
done
echo "== sys_a_cov";  $PY tools/sys_a_cov.py -n $N || rc=1
echo "== sys_b_cov";  $PY tools/sys_b_cov.py -n $N || rc=1
for f in src/fire.c src/power.c; do echo "== fire_cov $f"; $PY tools/fire_cov.py $f -n $N || rc=1; done
echo "== ui_cov";     $PY tools/ui_cov.py -n 1500 || rc=1
echo "== lcd_cov";    $PY tools/lcd_cov.py $N || rc=1
# no masks: the stale-stack init-struct fields are pinned to their real-boot values (include/stale.h).
# Ignored: DMA CH5 MADDR (0x40020064), the address of a stack buffer, which follows gcc's frame sizes.
for a in 0x80 0x88; do
    echo "== boottrace idr-a $a"
    $PY tools/boottrace.py --ticks 40000 --seeds 3 --idr-a $a --ignore 0x40020064 || rc=1
done
echo "== suite exit $rc"; exit $rc
