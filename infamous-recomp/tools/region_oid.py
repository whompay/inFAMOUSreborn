"""region_oid.py <root> <EU oid_manifest.txt> <other oid_manifest.txt>  -- the other disc's object ids for every OID() in the source,
found by name (upper and lower case differ between the discs). Appends them to region_us_addr.h."""
import glob, re, sys
root, a, b = sys.argv[1:4]
rd = lambda p: [l.lower() for l in open(p, encoding='latin1').read().replace('\r', '').split('\n')]
e, u = rd(a), rd(b); ix = {}
for i, l in enumerate(u): ix.setdefault(l, []).append(i)
T = {}
for f in glob.glob(root + '/infamous-recomp/*.cpp') + glob.glob(root + '/infamous-recomp/*.h'):
    for x in re.findall(r'\bOID\((0x[0-9A-Fa-f]+u?)\)', open(f, encoding='latin1').read()):
        c = ix.get(e[int(x.rstrip('u'), 16)], []); assert len(c) == 1, (x, e[int(x.rstrip('u'), 16)], c); T[x] = c[0]
p = root + '/ps3recomp/include/ps3emu/region_us_addr.h'; s = re.sub(r'#define OID_.*\n', '', open(p).read())
open(p, 'w', newline='\n').write(s + ''.join('#define OID_%s 0x%Xu\n' % (k, v) for k, v in sorted(T.items()))); print(len(T), 'object ids')
