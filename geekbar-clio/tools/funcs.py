#!/usr/bin/env python3
"""Function inventory + call graph from the objdump listing."""
import re,sys,collections
lines=open('dumps/flash.dis').read().split('\n')
ins=[]
for l in lines:
    m=re.match(r'\s*([0-9a-f]+):\s+([0-9a-f ]+?)\s{2,}(\S+)\s*(.*)$',l)
    if m: ins.append((int(m.group(1),16),m.group(3),m.group(4)))
addr_idx={a:i for i,(a,_,_) in enumerate(ins)}
# call targets
calls=collections.defaultdict(list)
for a,op,arg in ins:
    if op=='bl':
        t=int(arg.split()[0],16); calls[t].append(a)
# prologues
prol=set()
for a,op,arg in ins:
    if op=='push' and 'lr' in arg: prol.add(a)
funcs=sorted(prol|set(calls))
# function end = next function start
print('functions (prologue or call target):',len(funcs))
print('called-but-no-push (leaf):',len(set(calls)-prol))
out=[]
for i,f in enumerate(funcs):
    end=funcs[i+1] if i+1<len(funcs) else 0x08009300
    # count bl inside
    j=addr_idx.get(f)
    callees=set(); n=0
    if j is not None:
        while j<len(ins) and ins[j][0]<end:
            if ins[j][1]=='bl': callees.add(int(ins[j][2].split()[0],16))
            n+=1; j+=1
    out.append((f,end-f,len(calls[f]),len(callees),n))
import json
json.dump({'funcs':[(hex(f),s,c,ce) for f,s,c,ce,n in out],'callers':{hex(k):[hex(x) for x in v] for k,v in calls.items()}},open('/tmp/claude-501/-Users-name-blackmagic-py32-board-tools/f382ce0f-00b8-41ec-9957-f29bc18afca9/scratchpad/cg.json','w'))
print('\nlargest functions:')
for f,s,c,ce,n in sorted(out,key=lambda x:-x[1])[:25]:
    print('  0x%08X  size %5d  callers %3d  callees %3d'%(f,s,c,ce))
print('\nmost-called:')
for f,s,c,ce,n in sorted(out,key=lambda x:-x[2])[:25]:
    print('  0x%08X  size %5d  callers %3d'%(f,s,c))
