#!/usr/bin/env python3
"""Single-step the DXW-MN30 from reset and log full register state, to
reconstruct the SDK-protected first 6 KB (0x08000000-0x080017FF) by inference.

Why this works: SDK protection faults *data reads* of that region but the core
*executes* it fine, and single-stepping never lets the core free-run into its
sleep path -- verified 24k steps / 60s / 0 errors with no resume.

Stops when PC leaves the protected region (>= 0x08001800), on fault
(PC == 0x080024AE, the HardFault spin), or at the step cap.

Output: JSONL, one record per step:
  {"n":, "pc":, "insn":, "regs":{...}, "xpsr":}
`insn` is the halfword at PC AFTER the step target is known -- for PCs inside
the protected region it is null (unreadable), which is the whole point: the
encoding must be inferred from the register delta.
"""
import sys, time, io, contextlib, json
sys.path.insert(0,'/Users/name/blackmagic/py32-board-tools')
from pyrsp_py32f003 import PY32F003

DEV='/dev/cu.usbmodem1101'
IWDG=0x40003000
IWDG_KR=IWDG+0x00
IWDG_RELOAD=0xAAAA           # refresh the down-counter
PROT_END=0x08001800
HARDFAULT=0x080024AE
REGS=('r0','r1','r2','r3','r4','r5','r6','r7','r8','r9','r10','r11','r12','sp','lr','pc','xpsr')

def q(fn,*a):
    with contextlib.redirect_stdout(io.StringIO()): return fn(*a)

def connect(timeout=300):
    t0=time.time()
    while time.time()-t0<timeout:
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                d=PY32F003(device=DEV,verbose=False); d.halt()
            return d
        except Exception: time.sleep(0.2)
    return None

def main():
    cap=int(sys.argv[1]) if len(sys.argv)>1 else 20000
    out=sys.argv[2] if len(sys.argv)>2 else 'boot_trace.jsonl'
    kick_every=int(sys.argv[3]) if len(sys.argv)>3 else 8

    d=connect()
    if d is None: print("no wake window"); return 1
    print("connected")

    # arm reset vector catch so we halt at the first instruction out of reset
    try:
        q(d.rsp.command, b'vector_catch enable reset hard')
        print("vector_catch armed (reset, hard)")
    except Exception as e:
        print("vector_catch failed: %s"%str(e)[:60])

    q(d.reset, True)
    time.sleep(0.2)
    q(d.halt)
    q(d.rsp.refresh_regs)
    pc0=int(d.rsp.regs['pc'],16)
    print("post-reset PC = 0x%08x"%pc0)
    if pc0>=PROT_END:
        print("WARNING: reset PC is outside the protected region -- "
              "vector catch may not have taken; trace will not cover boot")

    f=open(out,'w'); n=0; t0=time.time(); stop=None; prot_seen=set(); resets=0
    try:
        while n<cap:
            q(d.rsp.refresh_regs)
            regs={r:int(d.rsp.regs[r],16) for r in REGS if r in d.rsp.regs}
            pc=regs.get('pc',0)
            insn=None
            if pc>=PROT_END:                      # readable -> record encoding
                try: insn=int.from_bytes(bytes(q(d.dump_memory,pc,2)),'little')
                except Exception: pass
            f.write(json.dumps({"n":n,"pc":pc,"insn":insn,"regs":regs})+"\n")
            if pc==HARDFAULT: stop="hardfault"; break
            if n>4 and pc==pc0: resets+=1
            if resets>3: stop="watchdog_reset_loop(%d)"%resets; break
            # do NOT stop when execution leaves the region: boot calls out into
            # readable flash and returns. Track coverage instead.
            if pc < PROT_END: prot_seen.add(pc)
            try: q(d.rsp.step)
            except Exception as e: stop="step_error:%s"%str(e)[:40]; break
            n+=1
            # IWDG cannot be frozen on this part (DBGMCU reads 0 / ignores
            # writes), and single-stepping is far slower than real time, so
            # kick the dog from the host every few steps or it resets us.
            if n % kick_every == 0:
                try: q(d.write_u32, IWDG_KR, IWDG_RELOAD)
                except Exception: pass
            if n%2000==0:
                f.flush()
                print("  %6d steps  %.1fs  PC=0x%08x  prot-PCs=%d"%(
                    n,time.time()-t0,pc,len(prot_seen)), flush=True)
    finally:
        f.close()
    if stop is None: stop="step_cap"
    print("stopped: %s after %d steps (%.1fs) -> %s"%(stop,n,time.time()-t0,out))
    if prot_seen:
        lo,hi=min(prot_seen),max(prot_seen)
        print("protected-region PCs visited: %d distinct, 0x%08x..0x%08x"%(len(prot_seen),lo,hi))
        print("  that is %d of the %d halfword slots in the region (%.1f%%)"%(
            len(prot_seen), (PROT_END-0x08000000)//2,
            100.0*len(prot_seen)/((PROT_END-0x08000000)//2)))
    return 0

sys.exit(main())
