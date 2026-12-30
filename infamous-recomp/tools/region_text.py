"""region_text.py -- renames program addresses in lifted C++ text with the map of region_map.py (code: every paired instruction;
data: runs between anchors with the same shift). back=True: from the other region's addresses to the European ones."""
import bisect, json, re


class Map:
    def __init__(s, path, back=False):
        m = json.load(open(path)); k = (1, 0) if back else (0, 1)
        if 'code' not in m: m['code'] = [(a + 4 * i, b + 4 * i) for a, b, n in m['code_runs'] for i in range(n)]    # region_pack.py
        s.code = {c[k[0]]: c[k[1]] for c in m['code']}
        s.fend = {f[k[0]][1]: f[k[1]][1] for f in m['fn']}
        s.runs = sorted([(a + d, b + d, -d) if back else (a, b, d) for a, b, d, n in m['runs']]); s.lo = [r[0] for r in s.runs]
        s.top = max(s.code) + 4; s.toc = (m['toc'][k[0]], m['toc'][k[1]]); s.miss = {}
    def data(s, v):
        i = bisect.bisect_right(s.lo, v) - 1
        if i >= 0 and v <= s.runs[i][1]: return v + s.runs[i][2]
        if 0 <= i < len(s.runs) - 1 and s.runs[i][2] == s.runs[i + 1][2]: return v + s.runs[i][2]
        return None
    def at(s, v):
        if v in s.code: return s.code[v]
        if v in s.fend: return s.fend[v]
        return s.data(v) if v >= s.top else None
    def names(s, text):
        """func_/loc_ names and the 8-digit code addresses the lifter writes"""
        def f(x):
            v = int(x[2], 16)
            if v < 0x10200: return x[0]
            if v >= s.top:                                          # import stubs behind the code; the table address
                r = s.data(v) if x[1] != '0x' or v < s.top + 0x4000 else s.toc[1] if v == s.toc[0] else v
                return '%s%08X' % (x[1], v if r is None else r)
            r = s.code.get(v, s.fend.get(v))
            if r is None: s.miss[v] = s.miss.get(v, 0) + 1; return x[1] + ('X' if x[1] == '0x' else 'F') + x[2][1:]      # no partner: a name that cannot be mistaken
            return '%s%08X' % (x[1], r)
        return re.sub(r'\b(func_|loc_|0x)(00[0-9A-F]{6})(?=\b|ULL|_|u\b)', f, text)
