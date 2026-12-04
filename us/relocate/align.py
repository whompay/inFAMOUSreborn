import sys,collections,bisect,pickle
from common import *
S=sys.argv[1]; ALL,BASE=load_us(S)
UN=[norm(l) for l in ALL]; IDX=collections.defaultdict(list)
for i,l in enumerate(UN): IDX[l].append(i)
res={};tot=collections.Counter();pairs=collections.defaultdict(collections.Counter);toc=collections.defaultdict(collections.Counter)
for n in range(5):
    hs=hunks(f'installer/patches/infamous-recomp/recompiled/ppu_recomp_00{n}.cpp.patch')
    for h in hs:
        o=[norm(x) for x in h['old']]
        k=min(range(len(o)),key=lambda j:len(IDX.get(o[j],())))
        h['c']=[i-k for i in IDX.get(o[k],()) if i>=k and UN[i-k:i-k+len(o)]==o]
    a=[(j,h['c'][0]) for j,h in enumerate(hs) if len(h['c'])==1]
    tails=[];tid=[];back={}
    for t,(j,p) in enumerate(a):
        q=bisect.bisect_left(tails,p); back[t]=tid[q-1] if q else None
        if q==len(tails): tails.append(p);tid.append(t)
        else: tails[q]=p;tid[q]=t
    chain=[];t=tid[-1]
    while t is not None: chain.append(a[t]);t=back[t]
    chain.reverse();keys=[j for j,_ in chain]
    off=lambda j,p:p-hs[j]['at']
    for j,h in enumerate(hs):
        q=bisect.bisect_left(keys,j)
        if q<len(keys) and keys[q]==j: h['pos'],h['how']=chain[q][1],'unique';continue
        prev=off(*chain[q-1]) if q else None; nxt=off(*chain[q]) if q<len(chain) else None
        lo=chain[q-1][1] if q else -1; hi=chain[q][1] if q<len(chain) else 10**9
        c=sorted({p for p in h['c'] if lo<p<hi})
        exact=[p for p in c if p-h['at'] in (prev,nxt)]
        if len(exact)==1: h['pos'],h['how']=exact[0],'by-offset'
        elif len(c)==1: h['pos'],h['how']=c[0],'only-in-window'
        else: h['pos'],h['how']=None,('no-candidate' if not c else 'undecided')
    for h in hs:
        tot[h['how']]+=1
        if h['pos'] is not None:
            for e,l in zip(h['old'],ALL[h['pos']:h['pos']+len(h['old'])]):
                for x,y in zip(A.findall(e),A.findall(l)): pairs[int(x,16)][int(y,16)]+=1
                for x,y in zip(T.findall(e),T.findall(l)): toc[int(x,16)][int(y,16)]+=1
    res[n]=hs
bad={k:dict(v) for k,v in pairs.items() if len(v)>1}
print(tot,'\naddresses',len(pairs),'inconsistent',len(bad),list(bad.items())[:5])
print('TOC-style displacements',len(toc),'context dependent',sum(len(v)>1 for v in toc.values()))
pickle.dump((res,{k:dict(v) for k,v in pairs.items()},{k:dict(v) for k,v in toc.items()},BASE),open(S+'/align.pkl','wb'))
if bad: sys.exit('the PPU patches do not line up with this lift')
