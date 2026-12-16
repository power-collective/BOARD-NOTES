"""Halt with IWDG frozen; poll IOPENR + a RAM canary until the chip resets (or timeout); print RCC CSR."""
import sys, time, io, contextlib
sys.path.insert(0, '/Users/name/blackmagic/py32-board-tools')
from pyrsp_py32f003 import PY32F003


def q(f, *a):
    with contextlib.redirect_stdout(io.StringIO()):
        return f(*a)


for _ in range(200):
    try:
        with contextlib.redirect_stdout(io.StringIO()):
            d = PY32F003(device='/dev/cu.usbmodem11101', verbose=False)
            d.halt()
        break
    except Exception:
        time.sleep(0.2)
R = lambda a: q(d.read_u32, a)
W = lambda a, v: q(d.write_u32, a, v)
print("at halt: IOPENR=%08x CSR=%08x PC=%08x DEMCR=%08x" % (R(0x40021034), R(0x40021024), q(d.read_pc), R(0xE000EDFC)))
apb = R(0x4002103C)
W(0x4002103C, apb | (1 << 27))
W(0x40015808, R(0x40015808) | (1 << 12))
W(0x40003000, 0xAAAA)
CAN = 0x200007E8
W(CAN, 0xC0FFEE11)
W(0x40021024, R(0x40021024) | (1 << 23))     # RMVF: clear reset flags so a new one is visible
print("flags cleared: CSR=%08x APBFZ1=%08x" % (R(0x40021024), R(0x40015808)))
t0 = time.time()
TMAX = float(sys.argv[1]) if len(sys.argv) > 1 else 12
while time.time() - t0 < TMAX:
    io_, can = R(0x40021034), R(CAN)
    if io_ == 0 or can != 0xC0FFEE11:
        print("RESET at %.2f s: IOPENR=%08x canary=%08x CSR=%08x PC=%08x" % (
            time.time() - t0, io_, can, R(0x40021024), q(d.read_pc)))
        break
    time.sleep(0.2)
else:
    print("no reset in %.0f s; CSR=%08x" % (TMAX, R(0x40021024)))
d.close()
