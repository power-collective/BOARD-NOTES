"""Weak-drive charlieplex sweep, one still per pair plus a dark still per anode."""
import os, sys, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from weak import Board, LINES

OUT = sys.argv[1]
os.makedirs(OUT, exist_ok=False)
names = list(LINES)
with Board() as bd:
    for hi in names:
        bd.drive()
        bd.snap('%s/dark_%s.jpg' % (OUT, hi), 15)
        for lo in names:
            if lo != hi:
                bd.drive(hi, lo)
                bd.snap('%s/%s_%s.jpg' % (OUT, hi, lo), 15)
        print(hi, 'done', flush=True)
