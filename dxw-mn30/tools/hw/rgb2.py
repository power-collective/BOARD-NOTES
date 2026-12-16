"""Call stock leds_tx_frame (0x0800305C) while halted, with IRQs masked and IWDG fed; snap colours;
test PB0; restore. CPU registers are restored only if the chip did not reset meanwhile."""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from weak import Board, q

OUT = sys.argv[1]
os.makedirs(OUT, exist_ok=False)
BUF, TRAP, TX = 0x2000014C, 0x200007E0, 0x0800305C
GB = 0x50000400
with Board() as bd:
    d = bd.d
    q(d.rsp.refresh_regs)
    regs = dict(d.rsp.regs)
    print("halted at pc", regs['pc'], "xpsr", regs['xpsr'])
    iser, stc = bd.R(0xE000E100), bd.R(0xE000E010)
    buf0 = q(d.dump_memory, BUF, 8)
    trap0 = bd.R(TRAP)
    bd.W(0xE000E180, 0xFFFFFFFF)
    bd.W(0xE000E010, stc & ~2)
    q(d.write_u16, TRAP, 0xE7FE)
    canary = 0x200007E8
    bd.W(canary, 0x5AFE5AFE)

    def tx(codes):
        for i, c in enumerate(codes):
            q(d.write_u8, BUF + i, c)
        q(d.write_register, 'lr', TRAP | 1)
        q(d.write_register, 'pc', TX)
        bd.feed()
        q(d.resume)
        time.sleep(0.05)
        q(d.halt)
        pc = q(d.read_pc)
        if pc != TRAP:
            raise RuntimeError("tx did not return to trap: pc=%08x" % pc)
        q(d.write_register, 'sp', int(regs['sp'], 16))
        bd.feed()

    ok = False
    try:
        bd.W(GB + 0x28, 1)                     # PB0 low
        for name, codes in (('c0', [0] * 8), ('c1', [1] * 8), ('c2', [2] * 8), ('c4', [4] * 8),
                            ('c3', [3] * 8), ('c5', [5] * 8), ('c6', [6] * 8), ('c7', [7] * 8),
                            ('idx', [1, 2, 3, 4, 5, 6, 7, 0])):
            tx(codes)
            bd.snap('%s/%s.jpg' % (OUT, name), 15)
            print(name, flush=True)
        tx([7] * 8)
        bd.W(GB + 0x18, 1)                     # PB0 high, frame still latched
        bd.snap('%s/c7_pb0hi.jpg' % OUT, 15)
        bd.W(GB + 0x28, 1)                     # PB0 low again
        bd.snap('%s/c7_pb0lo.jpg' % OUT, 15)
        tx([0] * 8)
        ok = True
    finally:
        alive = bd.R(0x40021034) != 0 and bd.R(canary) == 0x5AFE5AFE
        print("chip still up:", alive)
        for i, b in enumerate(buf0):
            q(d.write_u8, BUF + i, b)
        bd.W(TRAP, trap0)
        if alive:
            for k in ('r0', 'r1', 'r2', 'r3', 'r4', 'r5', 'r6', 'r7', 'r8', 'r9', 'r10', 'r11', 'r12',
                      'sp', 'lr', 'pc', 'xpsr'):
                q(d.write_register, k, int(regs[k], 16))
            bd.W(0xE000E010, stc)
            bd.W(0xE000E100, iser)
        else:
            print("chip reset during test: CPU registers NOT restored; it will boot normally")
