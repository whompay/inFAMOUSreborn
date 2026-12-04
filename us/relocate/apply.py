"""usage (repo root): python us/relocate/apply.py WORK"""
import sys,pickle,os,re,collections
from common import *
S=sys.argv[1]
res,pairs,toc,BASE=pickle.load(open(S+'/align.pkl','rb')); ALL,_=load_us(S)
addr={k:next(iter(v)) for k,v in pairs.items()}
disp={k:next(iter(v)) for k,v in toc.items() if len(v)==1}
# Movie-pool patch jump target, which no aligned block covers.
addr[0x001850EC]=0x00185254
STV=re.compile(r'memcpy\(vm_base \+ \(uint32_t\)ea, &(ctx->vr\[\d+\]), 16\);')
rule=lambda l:STV.sub(r'ppu_stvx16((uint32_t)ea, &\1);',l)
def groups(body):
    out=[];i=0;cur=None
    for l in body:
        if l[0]==' ': cur=None;i+=1;continue
        if cur is None: cur=[i,[],[]];out.append(cur)
        if l[0]=='-': cur[1].append(l[1:]);i+=1
        else: cur[2].append(l[1:])
    return out
kept=0;edits={};manual=[];unmapped=collections.Counter();mech=hand=0
for n,hs in res.items():
    for j,h in enumerate(hs):
        for at,old,new in groups(h['body']):
            if [rule(x) for x in old]==new: mech+=1;continue
            hand+=1
            if h['pos'] is None: manual.append((n,j,old,new));continue
            p=h['pos']+at; us=ALL[p:p+len(old)]
            la={};ld={}
            for e,u in zip(h['old'],ALL[h['pos']:]):
                la.update(zip(A.findall(e),A.findall(u)));ld.update(zip(T.findall(e),T.findall(u)))
            def ta(m):
                t=m[0]
                if t in la: return la[t]
                v=int(t,16)
                if v in addr: return ('0x%0*X'%(len(t)-2,addr[v])) if t[:2]=='0x' else '%08X'%addr[v]
                unmapped[t]+=1;return t
            def td(m):
                t=m[0]
                if t in ld: return ld[t]
                v=int(t,16)
                return '-0x%X'%-disp[v] if v in disp else t
            edits[p,len(old)]=[T.sub(td,A.sub(ta,x)) for x in new]
os.makedirs(S+'/patched',exist_ok=True)
ENDS=BASE[1:]+[len(ALL)];stores=0
def write(name,lines): open(S+'/patched/'+name,'wb').write((chr(13)+chr(10)).join(lines).encode('latin1'))
for n,(lo,hi) in enumerate(zip(BASE,ENDS)):
    out=ALL[lo:hi];last=10**12
    for (p,k),new in sorted(edits.items(),reverse=True):
        if lo<=p<hi:
            assert p+k<=min(last,hi),('overlap',p);last=p;out[p-lo:p-lo+k]=new
    # Add-only blocks have nothing to align on.
    extra=[x for m in manual if m[0]==n and not m[2] for x in m[3]]
    if extra:
        at=next(i for i,l in enumerate(out) if l.startswith('extern "C" void ps3_hle_call('))+1;out[at:at]=extra
    stores+=sum(bool(STV.search(l)) for l in out)
    write('ppu_recomp_00%d.cpp'%n,[rule(l) for l in out])
hd=read(S+'/lift/ppu_recomp.h')
for h in reversed(hunks('installer/patches/infamous-recomp/recompiled/ppu_recomp.h.patch')):
    o=[norm(x) for x in h['old']];m=[i for i in range(len(hd)) if [norm(x) for x in hd[i:i+len(o)]]==o]
    assert len(m)==1,('header hunk',h['hdr'],len(m))
    new=[l[1:] for l in h['body'] if l[0]!='-'];hd[m[0]:m[0]+len(o)]=new
write('ppu_recomp.h',hd)
print('hunk edits: mechanical',mech,'other',hand,'applied',len(edits),'| vector stores rewritten',stores)
print('unmapped addresses:',dict(unmapped),'| not applied:',[(m[0],m[1]) for m in manual if m[2]])
# The three blocks left over only change comments.
if unmapped or [(m[0],m[1]) for m in manual if m[2]]!=[(1,0),(3,0),(4,0)]:
    sys.exit('the PPU patches did not all apply')
