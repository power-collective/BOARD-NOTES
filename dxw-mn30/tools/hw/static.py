"""Static (non-multiplexed) charlieplex sets, held while halted with the IWDG fed and PB0 high
(white block + RGB rail off). One still per case. Restores GPIO and resumes."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from weak import Board, LINES

GB = 0x50000400
CASES = {
    'dark':   ([], []),
    'one185': (['PB8'], ['PA9']),
    'set16':  (['PB8', 'PB6', 'PB5', 'PB4'], ['PB3', 'PA15', 'PA11', 'PA9']),
    'set20':  (['PB8', 'PB6', 'PB5', 'PB4', 'PB3'], ['PA15', 'PA11', 'PA9', 'PA8']),
}
OUT = sys.argv[1]
os.makedirs(OUT, exist_ok=False)


def drive_sets(bd, H, L):
    m = {b: bd.saved[b][0] for b in (0x50000000, GB)}
    o = {b: bd.saved[b][1] for b in (0x50000000, GB)}
    for n, (b, p) in LINES.items():
        m[b] &= ~(3 << 2 * p)
        if n in H or n in L:
            m[b] |= 1 << 2 * p
            if n in H:
                o[b] |= 1 << p
            else:
                o[b] &= ~(1 << p)
        else:
            m[b] |= 3 << 2 * p
    for b in m:
        bd.W(b + 0x14, o[b])
    for b in m:
        bd.W(b, m[b])


with Board() as bd:
    bd.W(GB + 0x18, 1)          # PB0 high: LED rail off
    for name, (H, L) in CASES.items():
        drive_sets(bd, H, L)
        bd.snap('%s/%s.jpg' % (OUT, name), 15)
        print(name, flush=True)
    drive_sets(bd, [], [])
