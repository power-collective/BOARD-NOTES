#!/usr/bin/env python3
"""Infer Thumb-16 instructions in the SDK-protected region from single-step
register deltas ("shadow on the cave wall").

Each trace record is state BEFORE a step. For consecutive records (a,b) where
a.pc is in the protected region, we know: the instruction at a.pc took the core
from a.regs to b.regs. Many Thumb encodings are uniquely determined by that.

Confidence:
  certain  - only one plausible encoding fits the delta
  likely   - a small family fits and they agree on semantics
  unknown  - effect not distinguishable (e.g. no visible reg change)
"""
import sys, json, collections

PROT_END=0x08001800
REGN=['r0','r1','r2','r3','r4','r5','r6','r7','r8','r9','r10','r11','r12','sp','lr','pc']

def load(path):
    return [json.loads(l) for l in open(path)]

def delta(a,b):
    d={}
    for r in REGN:
        if r in a['regs'] and r in b['regs'] and a['regs'][r]!=b['regs'][r]:
            d[r]=(a['regs'][r],b['regs'][r])
    return d

def infer(a,b):
    """Return (mnemonic, confidence, note)."""
    pa,pb=a['pc'],b['pc']
    d=delta(a,b)
    d.pop('pc',None)
    seq = (pb==pa+2)
    changed=[r for r in d if r!='xpsr']

    # branch / call
    if not seq:
        if 'lr' in d and d['lr'][1]==pa+4|1 or ('lr' in d and (d['lr'][1]&~1)==pa+4):
            # bl/blx: LR = return addr
            for r in changed:
                if r!='lr' and d[r][1]==pb|1: pass
            return ("bl/blx -> 0x%08x"%pb, "certain", "LR=0x%08x"%d['lr'][1])
        if not changed:
            return ("b -> 0x%08x"%pb, "certain", "")
        return ("branch -> 0x%08x"%pb, "likely", "regs changed: %s"%','.join(changed))

    # sequential
    if not changed:
        return ("nop / cmp / test (no reg write)", "unknown", "flags may have changed")
    if len(changed)==1:
        r=changed[0]; old,new=d[r]
        # literal load: value looks like an address or arbitrary constant
        if new<256 and old!=new:
            return ("movs %s, #%d"%(r,new), "likely", "small immediate")
        if (new & 0xFFF00000) in (0x08000000,0x20000000,0x40000000,0x50000000):
            return ("ldr %s, [pc, #..]  ; =0x%08x"%(r,new), "likely", "literal pool load")
        if old!=0 and new==old+1:
            return ("adds %s, #1"%r, "likely", "")
        if old!=0 and new==old-1:
            return ("subs %s, #1"%r, "likely", "")
        return ("write %s = 0x%08x (was 0x%08x)"%(r,new,old), "likely", "")
    if 'sp' in changed and len(changed)>1:
        return ("push/pop", "likely", "sp %s regs=%s"%(
            'dec' if d['sp'][1]<d['sp'][0] else 'inc', ','.join(changed)))
    return ("multi-reg write: %s"%', '.join("%s=0x%08x"%(r,d[r][1]) for r in changed),
            "likely","")

def main():
    path=sys.argv[1] if len(sys.argv)>1 else 'boot_trace.jsonl'
    recs=load(path)
    print("loaded %d records"%len(recs))
    # first observation of each protected PC
    seen={}
    for i in range(len(recs)-1):
        a,b=recs[i],recs[i+1]
        if a['pc']>=PROT_END: continue
        if a['pc'] in seen: continue
        seen[a['pc']]=infer(a,b)
    print("distinct protected PCs decoded: %d\n"%len(seen))
    conf=collections.Counter(v[1] for v in seen.values())
    print("confidence:", dict(conf), "\n")
    for pc in sorted(seen):
        m,c,note=seen[pc]
        print("  0x%08x  [%-8s] %-46s %s"%(pc,c,m,note))

if __name__=='__main__': main()
