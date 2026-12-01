#!/usr/bin/env python3
"""
Compare two SPI NOR dumps from the same module type.

Identical regions = shipped static assets.
Differing regions = per-device mutable state (counters, logs, calibration).

This is the clean way to locate the puff counter and any event log without
guessing, and it settles the counter's byte order: two devices with different
usage show which interpretation yields plausible numbers.

Usage: diff_dumps.py A.bin B.bin [--granularity 0x1000]
"""
import sys, argparse, struct

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument('a'); ap.add_argument('b')
    ap.add_argument('--granularity', type=lambda x:int(x,0), default=0x1000)
    ap.add_argument('--context', type=int, default=48, help='bytes to show per differing region')
    o=ap.parse_args()

    A=open(o.a,'rb').read(); B=open(o.b,'rb').read()
    print("A: %s  %d bytes" % (o.a,len(A)))
    print("B: %s  %d bytes" % (o.b,len(B)))
    if len(A)!=len(B):
        print("!! different sizes — comparing the overlap only")
    n=min(len(A),len(B)); G=o.granularity

    # block-level classification
    blocks=[]
    for off in range(0,n,G):
        ba=A[off:off+G]; bb=B[off:off+G]
        if ba==bb: k='same'
        else:
            nd=sum(1 for x,y in zip(ba,bb) if x!=y)
            k='diff(%d)'%nd
        blocks.append((off,k))

    # collapse runs
    print("\n=== region comparison (%d-byte blocks) ===" % G)
    runs=[]; prev=None; start=0
    for off,k in blocks:
        kk='same' if k=='same' else 'diff'
        if kk!=prev:
            if prev is not None: runs.append((start,off,prev))
            prev=kk; start=off
    runs.append((start,n,prev))
    for a,b,k in runs:
        print("  0x%06X-0x%06X  %7d KB  %s" % (a,b-1,(b-a)//1024,k.upper()))

    # detail on differing blocks
    diffs=[(off,k) for off,k in blocks if k!='same']
    print("\n=== %d differing blocks ===" % len(diffs))
    total=0
    for off,k in diffs:
        ba=A[off:off+G]; bb=B[off:off+G]
        idx=[i for i in range(len(ba)) if ba[i]!=bb[i]]
        total+=len(idx)
        lo,hi=idx[0],idx[-1]
        print("\n  block 0x%06X  %s  first diff +0x%X, last +0x%X" % (off,k,lo,hi))
        s=max(0,lo-4); e=min(len(ba),hi+5)
        print("    A 0x%06X: %s" % (off+s,' '.join('%02X'%x for x in ba[s:min(e,s+o.context)])))
        print("    B 0x%06X: %s" % (off+s,' '.join('%02X'%x for x in bb[s:min(e,s+o.context)])))
        # if it smells like a counter record, decode both ways
        for base in (off+lo-(lo%8), off+lo):
            if base+5<=n and (A[base+4]==0xBB or B[base+4]==0xBB):
                for nm,buf in (('A',A),('B',B)):
                    rec=buf[base:base+5]
                    be=int.from_bytes(rec[:4],'big'); le=int.from_bytes(rec[:4],'little')
                    print("    %s @0x%06X: %s  BE=%d  LE=%d  tag=0x%02X" %
                          (nm,base,' '.join('%02X'%x for x in rec),be,le,rec[4]))
                break
    print("\ntotal differing bytes: %d (%.4f%% of image)" % (total,100*total/n))
    if diffs:
        print("\nInterpretation: identical regions are the shipped asset set;")
        print("differing regions are per-device state. A counter should appear as a")
        print("few bytes in an otherwise-erased sector, and the byte order that gives")
        print("a small plausible number on BOTH devices is the correct one.")
    return 0

sys.exit(main())
