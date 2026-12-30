"""region_us.py -- the official patches and this version's hooks on a lift of another region's program (BCUS98119).
  to_eu <port> <map.json>                    names and file cuts as in the European lift
  patch <root> <base-patches> <map.json>     the official patches: hunks are looked for near their place
  hand  <root> <hand.patch>                  the same for the hand edits
  back  <port> <map.json>                    the region's own addresses again
Hunks without a place are listed and make the run fail unless they are in <map.json>'s "skip"."""
import glob, json, os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from region_text import Map

rd = lambda p: open(p, encoding='latin1', newline='').read()
def wr(p, t): open(p, 'w', encoding='latin1', newline='').write(t)
files = lambda port: [os.path.join(port, 'recompiled', 'ppu_recomp_%03d.cpp' % i) for i in range(5)]
HEAD = re.compile(r'(?m)^void func_[0-9A-FX]{8}\(ppu_context\* ctx\) \{\r?$')


def to_eu(port, mp):
    m = Map(mp, back=True); cuts = json.load(open(mp))['cuts']; T = [m.names(rd(p)) for p in files(port)]
    pre = []; body = []; tail = ''
    for i, t in enumerate(T):
        a = HEAD.search(t).start(); b = len(t)
        if i == 4: b = t.index('\n}\n' if '\r\n' not in t[:500] else '\n}\r\n', t.rindex('\nvoid func_')) + (3 if '\r\n' not in t[:500] else 4)
        pre.append(t[:a]); body.append(t[a:b]); tail = t[b:]
    s = ''.join(x if x.endswith('\n') else x + '\r\n' for x in body); at = [0] + [s.index('void %s(ppu_context* ctx) {' % c) for c in cuts] + [len(s)]
    for i, p in enumerate(files(port)): wr(p, pre[i] + s[at[i]:at[i + 1]] + (tail if i == 4 else ''))
    h = os.path.join(port, 'recompiled', 'ppu_recomp.h'); wr(h, m.names(rd(h)))
    print('  European names: %d addresses without a partner' % len(m.miss))


def back(port, mp):
    """numbers only: the names stay European, so the hand-written code and the compiler profile fit without a change"""
    m = Map(mp); n = [0]
    def f(x):
        if x[1]: return '0x%08X' % int(x[2], 16)                    # had no partner: already its own address
        v = int(x[2], 16)
        if v < 0x10200: return x[0]
        r = m.code.get(v, m.fend.get(v)) if v < m.top else m.data(v) if v < m.top + 0x4000 else m.toc[1] if v == m.toc[0] else v
        if r is None: m.miss[v] = 1; return x[0]
        n[0] += 1; return '0x%08X' % r
    for p in files(port) + [os.path.join(port, 'recompiled', 'ppu_recomp.h')]:
        wr(p, re.sub(r'\b0x(X?)(0[0-9A-F]{6,7})(?=\b|ULL|u\b)', f, rd(p)))
    print('  own addresses again: %d numbers, %d without a partner %s' % (n[0], len(m.miss), [hex(x) for x in m.miss][:10]))


def hunks(L, i):
    """(index after, [(old lines, new lines, first line)])"""
    H = []
    while i < len(L) and L[i].startswith('@@'):
        s, n, k = re.match(r'@@ -(\d+)(?:,(\d+))? \+\d+(?:,(\d+))? @@', L[i]).groups(); i += 1; n, k, s = int(n or 1), int(k or 1), int(s); old = []; new = []
        while n or k:
            c, t = L[i][:1], L[i][1:]; i += 1
            if c == '\\': continue
            if c in ' -': old.append(t); n -= 1
            if c in ' +': new.append(t); k -= 1
            if not c: raise SystemExit('bad patch')
        H.append((old, new, s - 1 if old else s))
    return i, H


def apply(src, H, name, seen):
    """src: lines. Every hunk goes to the nearest place where its old lines are; then with less context at its ends."""
    out = []; at = 0; off = 0; lost = []
    index = {}
    for i, l in enumerate(src): index.setdefault(l, []).append(i)
    import bisect
    for h, (old, new, s) in enumerate(H):
        done = False
        for cut in range(4):
            a = 0; b = 0
            while a < cut and a < len(old) and a < len(new) and old[a] == new[a]: a += 1
            while b < cut and len(old) - b > a and len(new) - b > a and old[len(old) - 1 - b] == new[len(new) - 1 - b]: b += 1
            o = old[a:len(old) - b]; n = new[a:len(new) - b]
            if not o: break
            k = min(range(len(o)), key=lambda q: len(index.get(o[q], ()))); L = index.get(o[k], ()); want = s + off + a + k
            for p in sorted(L[max(0, bisect.bisect(L, want) - 60):bisect.bisect(L, want) + 60], key=lambda q: abs(q - want)):
                p -= k
                if p >= at and abs(p - s - off - a) < (600, 300, 120, 60)[cut] and src[p:p + len(o)] == o:
                    out += src[at:p] + n; at = p + len(o); off = p - s - a; done = True; seen[cut] = seen.get(cut, 0) + 1; break
            if done: break
        if not done: lost.append((name, h, s, old, new))
    return out + src[at:], lost


def patch_text(root, text, seen, rel=None):
    L = text.split('\n'); i = 0; lost = []
    while i < len(L):
        if L[i].startswith('+++ '):
            f = L[i][4:].split('\t')[0].strip(); f = rel or f; i += 1; i, H = hunks([x for x in L], i); p = os.path.join(root, f); src = rd(p); cr = '\r\n' in src[:3000]
            q = src.replace('\r\n', '\n').split('\n'); H = [([x.rstrip('\r') for x in o], [x.rstrip('\r') for x in n], s) for o, n, s in H]
            q, l = apply(q, H, f, seen); lost += l; q = '\n'.join(q); wr(p, q.replace('\n', '\r\n') if cr else q); print('  %s: %d of %d' % (f.split('/')[-1], len(H) - len(l), len(H)))
        else: i += 1
    return lost


STVX = re.compile(r'(\{ uint64_t ea = [^\n]*? & ~0xFULL; )memcpy\(vm_base \+ \(uint32_t\)ea, &ctx->vr\[(\d+)\], 16\);')
def stores(port):
    """the official patches turn every plain 16-byte store into ppu_stvx16; here where a patch had no place"""
    n = 0
    for p in files(port): t, k = STVX.subn(r'\1ppu_stvx16((uint32_t)ea, &ctx->vr[\2]);', rd(p)); n += k; wr(p, t) if k else None
    return n


def show(lost, mp=None):
    for f, h, s, o, n in lost[:40]:
        d = [('-' + x) for x in o if x not in n] + [('+' + x) for x in n if x not in o]; print('    %s hunk %d line %d: %s' % (f[-7:], h, s, ' | '.join(x.strip()[:90] for x in d[:3])))
    return lost


if __name__ == '__main__':
    c, a = sys.argv[1], sys.argv[2:]; seen = {}
    if c == 'to_eu': to_eu(*a)
    elif c == 'back': back(*a)
    elif c == 'patch':
        lost = []
        for i in list(range(5)) + ['h']:
            f = 'infamous-recomp/recompiled/ppu_recomp' + ('.h' if i == 'h' else '_%03d.cpp' % i); lost += patch_text(a[0], rd(os.path.join(a[1], f + '.patch')), seen, f)
        print('  hunks by context left out:', seen, 'without a place:', len(lost))
        rest = [l for l in lost if [STVX.sub(r'\1ppu_stvx16((uint32_t)ea, &ctx->vr[\2]);', x) for x in l[3]] != l[4]]
        print('  16-byte stores done by rule:', stores(os.path.join(a[0], 'infamous-recomp')), 'edits still missing:', len(rest)); show(rest)
        if rest: raise SystemExit(1)
    elif c == 'hand': lost = patch_text(a[0], rd(a[1]), seen); print('  hand edits by context left out:', seen, 'without a place:', len(lost)); show(lost); sys.exit(1 if lost else 0)
