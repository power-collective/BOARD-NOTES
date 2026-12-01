#!/usr/bin/env python3
"""Settled-state peripheral snapshot for ZSW 99152 (PY32C642, Cortex-M0+).

Resets, lets firmware run to steady state, then halts and dumps the
registers that actually describe pin function. Settled state, not reset
defaults -- see RE_METHODOLOGY.md 3a.
"""
import sys, time
sys.path.insert(0, '/Users/name/blackmagic/py32-board-tools')
from utils.pyrsp_py32f003 import PY32F003

GPIO = {'A': 0x50000000, 'B': 0x50000400, 'C': 0x50000800}
REGS = [('MODER',0x00),('OTYPER',0x04),('OSPEEDR',0x08),('PUPDR',0x0C),
        ('IDR',0x10),('ODR',0x14),('AFRL',0x20),('AFRH',0x24)]
MODES = {0:'IN',1:'OUT',2:'AF',3:'AN'}
PULLS = {0:'-',1:'PU',2:'PD',3:'??'}

def settle(d, secs=3.0):
    d.resume(); time.sleep(secs); d.halt()

def snap(d):
    out = {}
    for port, base in GPIO.items():
        out[port] = {n: d.read_u32(base+o) for n, o in REGS}
    return out

def show(s):
    for port in 'ABC':
        r = s[port]
        print("\n=== GPIO%s  MODER=%08X PUPDR=%08X IDR=%08X ODR=%08X AFRL=%08X AFRH=%08X"
              % (port, r['MODER'], r['PUPDR'], r['IDR'], r['ODR'], r['AFRL'], r['AFRH']))
        for pin in range(16):
            m = (r['MODER'] >> (pin*2)) & 3
            if m == 0 and not ((r['PUPDR'] >> (pin*2)) & 3):
                continue  # plain floating input: usually unused
            pu = PULLS[(r['PUPDR'] >> (pin*2)) & 3]
            idr = (r['IDR'] >> pin) & 1
            odr = (r['ODR'] >> pin) & 1
            ot = 'OD' if (r['OTYPER'] >> pin) & 1 else 'PP'
            af = (r['AFRH'] >> ((pin-8)*4)) & 0xF if pin >= 8 else (r['AFRL'] >> (pin*4)) & 0xF
            extra = ' AF%d' % af if MODES[m] == 'AF' else ''
            print("  P%s%-2d %-3s %-2s %-2s IDR=%d ODR=%d%s"
                  % (port, pin, MODES[m], pu, ot if MODES[m]=='OUT' else '  ', idr, odr, extra))

if __name__ == '__main__':
    d = PY32F003(device='/dev/cu.usbmodem1101')
    d.halt()
    settle(d)
    s = snap(d)
    show(s)
    print("\n=== RCC ===")
    for n, a in [('AHBENR',0x40021014),('APBENR1',0x40021018),('APBENR2',0x4002101C),('IOPENR',0x40021034)]:
        print("  %-8s 0x%08X" % (n, d.read_u32(a)))
    d.close()
