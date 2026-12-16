"""Weak-drive test: anode = input with pull-up, cathode = output low, others analog.
Keeps the IWDG fed while halted; snaps the IPEVO; restores and resumes."""
import sys, time, io, contextlib, subprocess
sys.path.insert(0, '/Users/name/blackmagic/py32-board-tools')
from pyrsp_py32f003 import PY32F003


def q(f, *a):
    with contextlib.redirect_stdout(io.StringIO()):
        return f(*a)


GA, GB = 0x50000000, 0x50000400
LINES = {'PB8': (GB, 8), 'PB6': (GB, 6), 'PB5': (GB, 5), 'PB4': (GB, 4), 'PB3': (GB, 3),
         'PA15': (GA, 15), 'PA11': (GA, 11), 'PA9': (GA, 9), 'PA8': (GA, 8)}


class Board:
    def __enter__(self):
        for _ in range(200):
            try:
                with contextlib.redirect_stdout(io.StringIO()):
                    self.d = PY32F003(device='/dev/cu.usbmodem11101', verbose=False)
                    self.d.halt()
                break
            except Exception:
                time.sleep(0.2)
        self.feed()
        ma, oa = self.R(GA), self.R(GA + 0x14)
        for p in (1, 3, 6):
            if ((ma >> (2 * p)) & 3) == 1 and not (oa >> p) & 1:
                self.d.close()
                raise SystemExit("coil gate PA%d on - abort" % p)
        self.saved = {b: (self.R(b), self.R(b + 0x14), self.R(b + 0x0C)) for b in (GA, GB)}
        return self

    def R(self, a): return q(self.d.read_u32, a)
    def W(self, a, v): q(self.d.write_u32, a, v)
    def feed(self): self.W(0x40003000, 0xAAAA)

    def wait(self, t):
        e = time.time() + t
        while True:
            self.feed()
            r = e - time.time()
            if r <= 0:
                return
            time.sleep(min(0.3, r))

    def drive(self, hi=None, lo=None, weak=True):
        m = {b: self.saved[b][0] for b in (GA, GB)}
        o = {b: self.saved[b][1] for b in (GA, GB)}
        pu = {b: self.saved[b][2] for b in (GA, GB)}
        for n, (b, p) in LINES.items():
            m[b] &= ~(3 << 2 * p)
            pu[b] &= ~(3 << 2 * p)
            if n == lo:
                m[b] |= 1 << 2 * p
                o[b] &= ~(1 << p)
            elif n == hi and weak:
                pu[b] |= 1 << 2 * p          # input + pull-up
            elif n == hi:
                m[b] |= 1 << 2 * p
                o[b] |= 1 << p
            else:
                m[b] |= 3 << 2 * p           # analog
        for b in (GA, GB):
            self.W(b + 0x14, o[b])
            self.W(b + 0x0C, pu[b])
            self.W(b, m[b])

    def snap(self, name, skip=20):
        p = subprocess.Popen(['./snap.sh', name, str(skip)])
        while p.poll() is None:
            self.wait(0.2)

    def __exit__(self, *a):
        for b in (GA, GB):
            self.W(b + 0x14, self.saved[b][1])
            self.W(b + 0x0C, self.saved[b][2])
            self.W(b, self.saved[b][0])
        self.feed()
        alive = self.R(0x40021034)
        self.d.close()
        print("closed; IOPENR at exit %08x" % alive)


if __name__ == '__main__':
    with Board() as bd:
        bd.drive()
        bd.snap('w_dark.jpg')
        bd.drive('PB6', 'PB8', weak=True)
        bd.snap('w_pb6_pb8.jpg')
        bd.drive('PA9', 'PA8', weak=True)
        bd.snap('w_pa9_pa8.jpg')
