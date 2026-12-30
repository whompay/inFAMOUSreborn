#!/usr/bin/env python3
"""region_map.py -- address map between two builds of the same game program (BCES00220 -> BCUS98119).
Functions are paired by their instructions with every address masked, then instruction by instruction; data addresses come from
the paired instructions (TOC slots, lis/addi pairs) and from the data segment itself. Holds no game code: addresses only.
usage: region_map.py <EU EBOOT.elf> <EU functions.json> <other EBOOT.elf> <other functions.json> <out.json>"""
import json, struct, sys, bisect, collections, difflib


class Img:
    def __init__(s, elf, fj):
        b = open(elf, 'rb').read(); po = struct.unpack_from('>Q', b, 32)[0]; es, n = struct.unpack_from('>HH', b, 54)
        s.seg = []
        for i in range(n):
            t, fl, off, va, pa, fs, ms, al = struct.unpack_from('>IIQQQQQQ', b, po + i * es)
            if t == 1 and ms: s.seg.append((va, fs, ms, b[off:off + fs]))
        s.fn = sorted({(int(f['start'], 16), int(f['end'], 16)) for f in json.load(open(fj))}); s.toc = int(json.load(open(fj))[0]['toc'], 16)
        s.top = max(v + m for v, _, m, _ in s.seg)
    def r32(s, a):
        for v, fs, _, d in s.seg:
            if v <= a and a + 4 <= v + fs: return struct.unpack_from('>I', d, a - v)[0]
        return None
    def words(s, a, e):
        for v, fs, _, d in s.seg:
            if v <= a and e <= v + fs: return struct.unpack_from('>%dI' % ((e - a) // 4), d, a - v)
        return ()


def norm(w):
    """the instruction without anything that can hold an address"""
    op = w >> 26
    if op == 18: return w & 0xFC000003
    if op == 16: return w & 0xFFFF0003
    if op in (14, 15, 24, 25): return w & 0xFFFF0000                 # addi addis ori oris
    if 32 <= op <= 55 or op in (58, 62): return w & 0xFFFF0000 if (w >> 16) & 31 == 2 else w      # r2 = TOC
    return w


def loose(w): return w & 0xFFFF0000 if 32 <= (w >> 26) <= 55 else norm(w)      # also lo16 displacements of lis-based accesses


def sx(v): return v - 0x10000 if v & 0x8000 else v


def main():
    A, B = Img(sys.argv[1], sys.argv[2]), Img(sys.argv[3], sys.argv[4])
    for I in (A, B):                                                # the last one runs on into the constants
        s0, e0 = I.fn[-1]
        if e0 - s0 > 0x8000: I.fn[-1] = (s0, s0 + 4 * next(k + 1 for k, w in enumerate(I.words(s0, s0 + 0x8000)) if w == 0x4E800020)); I.ro = (I.fn[-1][1], e0)
    print('toc %x %x, functions %d %d' % (A.toc, B.toc, len(A.fn), len(B.fn)))
    ha = [hash(tuple(map(loose, A.words(*f)))) for f in A.fn]; hb = [hash(tuple(map(loose, B.words(*f)))) for f in B.fn]
    pair = {}; gaps = []
    for t, i1, i2, j1, j2 in difflib.SequenceMatcher(None, ha, hb, autojunk=False).get_opcodes():
        if t == 'equal':
            for k in range(i2 - i1): pair[i1 + k] = j1 + k
        else: gaps.append((i1, i2, j1, j2))
    exact = len(pair); part = []
    for i1, i2, j1, j2 in gaps:                                     # what is left: the most similar one inside the same gap
        used = set()
        for i in range(i1, i2):
            wa = list(map(loose, A.words(*A.fn[i]))); best = (0, None)
            for j in range(j1, j2):
                if j in used: continue
                wb = list(map(loose, B.words(*B.fn[j])))
                if not wa or not wb or not .5 < len(wa) / len(wb) < 2: continue
                r = difflib.SequenceMatcher(None, wa, wb, autojunk=False).ratio()
                if r > best[0]: best = (r, j)
            if best[0] > .6: pair[i] = best[1]; used.add(best[1]); part.append((i, best[1], best[0]))
    code = {}; vote = collections.defaultdict(collections.Counter); slot = {}
    for i, j in pair.items():
        a0, a1 = A.fn[i]; b0, b1 = B.fn[j]; wa, wb = A.words(a0, a1), B.words(b0, b1)
        na, nb = list(map(loose, wa)), list(map(loose, wb))
        ops = [(0, 0, len(wa))] if na == nb else [(m.a, m.b, m.size) for m in difflib.SequenceMatcher(None, na, nb, autojunk=False).get_matching_blocks()]
        for x, y, n in ops:
            hi = {}
            for k in range(n):
                p, q = wa[x + k], wb[y + k]; ea, eb = a0 + 4 * (x + k), b0 + 4 * (y + k); code[ea] = eb; op = p >> 26; ra, rt = (p >> 16) & 31, (p >> 21) & 31
                if op == 18 and not p & 2:                          # branch target
                    da, db = ((p & 0x3FFFFFC) ^ 0x2000000) - 0x2000000, ((q & 0x3FFFFFC) ^ 0x2000000) - 0x2000000; vote[ea + da][eb + db] += 1
                if (32 <= op <= 55 or op in (14, 58, 62)) and ra == 2:
                    m = 0xFFFC if op in (58, 62) else 0xFFFF; sa, sb = A.toc + sx(p & m), B.toc + sx(q & m); vote[sa][sb] += 1
                    if op == 32:
                        va, vb = A.r32(sa), B.r32(sb); slot[sa] = sb
                        if va and vb and 0x10000 <= va < A.top and 0x10000 <= vb < B.top: vote[va][vb] += 1
                if op == 15 and ra == 0: hi[rt] = ((p & 0xFFFF) << 16, (q & 0xFFFF) << 16)
                elif ra in hi and (op in (14, 24) or 32 <= op <= 55):
                    f = (lambda h, l: h | l) if op == 24 else (lambda h, l: h + sx(l)); src = (p >> 21) & 31 if op == 24 else ra
                    if src in hi:
                        va, vb = f(hi[src][0], p & 0xFFFF), f(hi[src][1], q & 0xFFFF)
                        if 0x10000 <= va < A.top and 0x10000 <= vb < B.top: vote[va][vb] += 1
                    if op in (14, 24) and rt != ra: hi.pop(rt, None)
    for i, j in pair.items(): vote[A.fn[i][0]][B.fn[j][0]] += 100
    bad = {a: c for a, c in vote.items() if len(c) > 1 and c.most_common(2)[1][1] * 3 > c.most_common(1)[0][1]}
    data = {a: c.most_common(1)[0][0] for a, c in vote.items() if a not in bad}
    lo = A.seg[1][0]; anchors = sorted((a, b) for a, b in data.items() if a >= lo or a >= max(e for _, e in A.fn))
    # shifts between neighbouring anchors: equal on both sides -> everything between moves along
    runs = []
    for a, b in anchors:
        d = b - a
        if runs and runs[-1][2] == d: runs[-1][1] = a; runs[-1][3] += 1
        else: runs.append([a, a, d, 1])
    diff = [(A.fn[i][0], B.fn[j][0], round(r, 3)) for i, j, r in part]
    lost = [A.fn[i][0] for i in range(len(A.fn)) if i not in pair]; new = [B.fn[j][0] for j in range(len(B.fn)) if j not in set(pair.values())]
    print('functions: %d identical, %d changed, %d only here, %d only there' % (exact, len(part), len(lost), len(new)))
    print('instructions paired %d of %d; anchors %d; contradictory %d; data runs %d' % (len(code), sum(e - s for s, e in A.fn) // 4, len(anchors), len(bad), len(runs)))
    json.dump({'toc': [A.toc, B.toc], 'fn': [[A.fn[i], B.fn[j]] for i, j in sorted(pair.items())], 'changed': diff, 'lost': lost, 'new': new, 'code': sorted(code.items()),
               'anchors': anchors, 'runs': runs, 'bad': {hex(a): [(hex(x), n) for x, n in c.most_common(3)] for a, c in bad.items()}}, open(sys.argv[5], 'w'))


main()
