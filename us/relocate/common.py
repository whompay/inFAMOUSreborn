import re,collections
A=re.compile(r'(?<=func_)[0-9A-F]{8}|(?<=loc_)[0-9A-F]{8}|0x[0-9A-Fa-f]{5,8}(?![0-9A-Fa-f])')
T=re.compile(r'(?<=\] \+ )-0x[4-7][0-9A-F]{3}(?![0-9A-F])')
def norm(l): return T.sub('-@',A.sub('@',l))
def read(p): return open(p,'rb').read().decode('latin1').replace('\r\n','\n').split('\n')
def load_us(S):
    ALL=[];BASE=[]
    for n in range(5): BASE.append(len(ALL)); ALL+=read(f'{S}/lift/ppu_recomp_00{n}.cpp')
    return ALL,BASE
def hunks(p):
    hs=[];h=None
    for l in read(p):
        m=re.match(r'@@ -(\d+)(?:,(\d+))? ',l)
        if m: h={'at':int(m[1])-1,'hdr':l,'body':[]};hs.append(h)
        elif h and l[:1] in (' ','-','+'): h['body'].append(l)
    for h in hs: h['old']=[l[1:] for l in h['body'] if l[0]!='+']
    return hs
