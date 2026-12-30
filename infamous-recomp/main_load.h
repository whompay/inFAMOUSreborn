#include "ps3emu/region_addr.h"
/* local: zone loading and object creation, written by hand (included by main_native.cpp, 2026-12-21). Same results bit for bit.
 *
 * ---- 001E4408(query r3, polygon r4, matrix r5, node r6, sink r7): cuts a convex polygon along the planes of a 2D tree and gives
 * every piece that ends in a leaf to the sink, which cuts it into triangles (00245C98 > 00245B90 > 00245AB0) and keeps
 * those of a minimum size: the places where characters may appear. The original takes two polygons from the scratch heap
 * per cut and turns every point by the matrix again at every node; here the pieces live on the host stack and a point is turned
 * once. Anything unusual (another sink, broken numbers, too many points): nothing kept, the original does it.
 * polygon: +4 points, +10 points of 16 bytes. node: normal x, y, distance, s16 behind, s16 in front (>= 0: nodes further on, -1 nothing,
 * else leaf). sink: +4 total size, +8 triangles of 40 (three points, size, instance), +C how many, +14 at most. */
unsigned g_cut[8];   /* offline test: calls, empty lists, handed back, why: 3 too deep, 4 child 0, 5 one crossing only, 6 too many points */
PORT_LOCAL_NS {
struct SpawnCut {
    enum { MAXP = 48, DEEP = 200 };
    struct Poly { int n; __m128 p[MAXP], t[MAXP]; };
    __m128 R0, R1, R2, R3, one, half, wone; __m128 c12; float edge, minsize, total; int32_t cnt, most, leaves; uint32_t data, inst; bool bad;
    static __m128 vec(uint32_t ea) { const __m128i sw = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12); return _mm_castsi128_ps(_mm_shuffle_epi8(_mm_load_si128((const __m128i*)(vm_base + (ea & ~15u))), sw)); }
    static float rf(uint32_t ea) { uint32_t u = rd32(ea); float f; memcpy(&f, &u, 4); return f; }
    __m128 turn(__m128 p) const
    {
        const __m128 z = _mm_setzero_ps(); __m128 r = _mm_add_ps(_mm_mul_ps(R0, _mm_shuffle_ps(p, p, 0x00)), z);
        r = _mm_add_ps(_mm_mul_ps(R1, _mm_shuffle_ps(p, p, 0x55)), r); r = _mm_add_ps(_mm_mul_ps(R2, _mm_shuffle_ps(p, p, 0xAA)), r); return _mm_add_ps(r, R3);
    }
    static __m128 yzx(__m128 v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(1, 0, 2, 1)); }
    void tri(__m128 a, __m128 b, __m128 c)
    {
        const __m128 z = _mm_setzero_ps(), e2 = _mm_sub_ps(c, a), e1 = _mm_sub_ps(b, a);
        __m128 v = _mm_sub_ps(_mm_add_ps(_mm_mul_ps(e1, yzx(e2)), z), _mm_mul_ps(yzx(e1), e2)); v = yzx(v); v = _mm_add_ps(_mm_mul_ps(v, v), z);
        __m128 s = _mm_add_ps(v, _mm_shuffle_ps(v, v, _MM_SHUFFLE(0, 3, 2, 1))); s = _mm_add_ps(s, _mm_shuffle_ps(v, v, _MM_SHUFFLE(1, 0, 3, 2))); s = _mm_shuffle_ps(s, s, 0);
        const __m128 rs = _mm_div_ps(_mm_set1_ps(1.0f), _mm_sqrt_ps(s)), h = _mm_add_ps(_mm_mul_ps(rs, half), z);
        __m128 q = _mm_sub_ps(one, _mm_mul_ps(s, _mm_add_ps(_mm_mul_ps(rs, rs), z))); q = _mm_add_ps(_mm_mul_ps(q, h), rs); q = _mm_add_ps(_mm_mul_ps(q, s), z);
        q = _mm_and_ps(q, _mm_cmpgt_ps(s, _mm_set1_ps(1.17549435e-38f))); const float size = _mm_cvtss_f32(_mm_add_ps(_mm_mul_ps(c12, q), z));
        if (size < minsize || cnt >= most) return;
        const __m128i sw = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12); const uint32_t e = data + (uint32_t)cnt * 64; const __m128 o[3] = { a, b, c };
        for (uint32_t i = 0; i < 3; i++) vm_put(e + i * 16, _mm_shuffle_epi8(_mm_castps_si128(o[i]), sw));
        wf(e + 0x30, size); vm_write32(e + 0x34, inst); cnt++; total = (float)((double)size + (double)total);
    }
    static void vm_put(uint32_t ea, __m128i v) { alignas(16) uint8_t t[16]; _mm_store_si128((__m128i*)t, v); ppu_stvx16(ea, t); }
    void side(const Poly& q, uint32_t node, int c, int depth)
    {
        if (c >= 0) { if (c == 0) { bad = true; g_cut[4]++; } else walk(q, node + (uint32_t)c * 16, depth + 1); return; }
        if (c == -1 || (c & 0x7FFF) >= leaves) return;
        for (int i = 1; i <= q.n - 2; i++) tri(q.p[0], q.p[i], q.p[i + 1]);
    }
    void walk(const Poly& q, uint32_t node, int depth)
    {
        if (depth > DEEP) { bad = true; g_cut[3]++; return; }
        if (bad || cnt >= most) return;   /* the list is full: nothing can change any more */
        const int n = q.n; const __m128 z = _mm_setzero_ps(), nrm = _mm_setr_ps(rf(node), rf(node + 4), 0.0f, 0.0f); const float dist = rf(node + 8);
        alignas(16) float d[MAXP + 4];
        for (int i = 0; i < n; i += 4) {   /* four points at a time; past the last one: zeros */
            __m128 a = _mm_add_ps(_mm_mul_ps(nrm, q.t[i]), z), b = i + 1 < n ? _mm_add_ps(_mm_mul_ps(nrm, q.t[i + 1]), z) : z, c = i + 2 < n ? _mm_add_ps(_mm_mul_ps(nrm, q.t[i + 2]), z) : z, e = i + 3 < n ? _mm_add_ps(_mm_mul_ps(nrm, q.t[i + 3]), z) : z;
            _MM_TRANSPOSE4_PS(a, b, c, e); _mm_store_ps(d + i, _mm_sub_ps(_mm_add_ps(_mm_add_ps(a, b), c), _mm_set1_ps(dist)));
        }
        int in = -1, out = -1; __m128 pin = z, pout = z; float dp = d[n - 1]; int prev = n - 1;
        for (int i = 0; i < n; prev = i, dp = d[i], i++) {
            const float dc = d[i]; const bool enter = dc >= 0 && 0 > dp, leave = 0 > dc && dp >= 0;
            if (!enter && !leave) continue;
            const float df = dp - dc, r = 1.0f / df; const __m128 dv = _mm_set1_ps(df), rv = _mm_set1_ps(r);
            const __m128 t = _mm_add_ps(_mm_mul_ps(_mm_add_ps(_mm_mul_ps(_mm_sub_ps(enter ? wone : cutone, _mm_mul_ps(rv, dv)), rv), rv), _mm_set1_ps(dp)), z);
            const __m128 x = _mm_add_ps(_mm_mul_ps(t, _mm_sub_ps(q.p[i], q.p[prev])), q.p[prev]);
            if (enter) { in = i; pin = x; } else { out = i; pout = x; }
        }
        const int behind = rd16(node + 0xC), front = rd16(node + 0xE);
        if (in < 0) { if (d[n - 1] < edge) side(q, node, behind, depth); else side(q, node, front, depth); return; }
        if (out < 0 || n + 2 > MAXP) { bad = true; g_cut[out < 0 ? 5 : 6]++; return; }
        /* long: the points before the first cut and after the second one; mid: those between */
        const int lo = in < out ? in : out, hi = in < out ? out : in, k = hi - lo; const __m128 first = in < out ? pin : pout, second = in < out ? pout : pin;
        auto lng = [&](Poly& o) { int m = 0; for (int i = 0; i < lo; i++, m++) { o.p[m] = q.p[i]; o.t[m] = q.t[i]; } o.p[m] = first; o.t[m++] = turn(first); o.p[m] = second; o.t[m++] = turn(second); for (int i = hi; i < n; i++, m++) { o.p[m] = q.p[i]; o.t[m] = q.t[i]; } o.n = m; };
        auto mid = [&](Poly& o) { int m = 0; for (int i = lo; i < hi; i++, m++) { o.p[m] = q.p[i]; o.t[m] = q.t[i]; } o.p[m] = second; o.t[m++] = turn(second); o.p[m] = first; o.t[m++] = turn(first); o.n = k + 2; };
        const bool backlong = in < out; Poly o;
        if (behind != -1) { if (backlong) lng(o); else mid(o); side(o, node, behind, depth); }
        if (front != -1 && !bad) { if (backlong) mid(o); else lng(o); side(o, node, front, depth); }
    }
    __m128 cutone;
};
}
static bool spawn_cut(ppu_context* ctx)
{
    const uint32_t q = (uint32_t)ctx->gpr[3], poly = (uint32_t)ctx->gpr[4], m = (uint32_t)ctx->gpr[5], node = (uint32_t)ctx->gpr[6], sink = (uint32_t)ctx->gpr[7], toc = (uint32_t)ctx->gpr[2];
    if (rd32(rd32(rd32(sink))) != PGM(0x245C98)) return false;
    g_cut[0]++; if ((int32_t)rd32(q + 0x34) <= 0) { g_cut[1]++; return true; }   /* an empty list (most instances): every leaf would be refused, the original still cuts through the whole tree */
    const int n = (int)rd32(poly + 4); if (n < 1 || n > 24) return false;
    SpawnCut c; const uint32_t A = rd32(toc - 0x7CE4), B = rd32(toc - 0x7C5C);
    c.wone = SpawnCut::vec(rd32(A - 0x7FE4)); c.cutone = SpawnCut::vec(rd32(A - 0x7FE0)); c.edge = SpawnCut::rf(A - 0x7FDC);
    c.wone = _mm_shuffle_ps(c.wone, c.wone, 0); c.one = SpawnCut::vec(rd32(B - 0x7FD0)); c.half = SpawnCut::vec(rd32(B - 0x7FCC)); c.minsize = SpawnCut::rf(B - 0x7FC4);
    { __m128 v = SpawnCut::vec(rd32(B - 0x7FC8)); v = _mm_shuffle_ps(v, v, 0); const __m128 r = _mm_div_ps(_mm_set1_ps(1.0f), v); c.c12 = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(c.one, _mm_mul_ps(r, v)), r), r); }
    c.R0 = SpawnCut::vec(m); c.R1 = SpawnCut::vec(m + 16); c.R2 = SpawnCut::vec(m + 32); c.R3 = SpawnCut::vec(m + 48);
    c.data = rd32(sink + 8); c.cnt = (int32_t)rd32(sink + 0xC); c.most = (int32_t)rd32(sink + 0x14); c.total = SpawnCut::rf(sink + 4); c.inst = rd32(q + 0x30); c.leaves = (int32_t)rd32(q + 0x34); c.bad = false;
    if (c.data & 15) return false;
    SpawnCut::Poly p; p.n = n; for (int i = 0; i < n; i++) { p.p[i] = SpawnCut::vec(poly + 16 + (uint32_t)i * 16); p.t[i] = c.turn(p.p[i]); }
    const int32_t was = c.cnt; c.walk(p, node, 0);
    if (c.bad) { g_cut[2]++; return false; }   /* triangles past the old count do not matter: the original writes them again */
    if (c.cnt != was) { vm_write32(sink + 0xC, (uint32_t)c.cnt); wf(sink + 4, c.total); }
    return true;
}
void func_001E4408(ppu_context* ctx);
static void n_1E4408(ppu_context* ctx) { if (!spawn_cut(ctx)) func_001E4408(ctx); }
static void both_1E4408(ppu_context* ctx)   /* the original, then the new one over it: same triangles, count and total */
{
    static unsigned n, bad, fell; const uint32_t sink = (uint32_t)ctx->gpr[7]; const ppu_context c0 = *ctx; const uint32_t cnt = rd32(sink + 0xC), tot = rd32(sink + 4), data = rd32(sink + 8);
    func_001E4408(ctx); drain(ctx); const uint32_t c1 = rd32(sink + 0xC), t1 = rd32(sink + 4); if (rd32(rd32(rd32(sink))) != PGM(0x245C98)) return;
    const size_t len = c1 > cnt ? (size_t)(c1 - cnt) * 64 : 0; static std::vector<uint8_t> was; was.assign(vm_base + data + cnt * 64, vm_base + data + cnt * 64 + len);
    vm_write32(sink + 0xC, cnt); vm_write32(sink + 4, tot); alignas(16) ppu_context c = c0; n++;
    if (!spawn_cut(&c)) { fell++; vm_write32(sink + 0xC, c1); vm_write32(sink + 4, t1); if (len) memcpy(vm_base + data + cnt * 64, was.data(), len); }
    else if (rd32(sink + 0xC) != c1 || rd32(sink + 4) != t1 || (len && memcmp(was.data(), vm_base + data + cnt * 64, len))) { if (++bad <= 20) fprintf(stderr, "[NATIVE] 1E4408 call %u differs: %u/%u triangles\n", n, c1 - cnt, rd32(sink + 0xC) - cnt); }
    if (n % 1000 == 0) fprintf(stderr, "[NATIVE] spawn cut: %u calls compared, %u differ, %u left to the original\n", n, bad, fell);
}
/* ---- 000A2800(world r3, list r4): the pointers in a loaded area's data, saved as places in the file, become addresses. list: how many
 * groups, then kind and length of each, then their packed place lists (003633C8: high bit clear = a place / 4, 4000 = the upper bits
 * of the place, else so many places in a row). Kinds: 0 pointer, 1 pointer to a table entry (index and flag 2), 2 the same with the top bit. Places are
 * translated by a sorted list of parts of 1C (0037C310: +4 size, +8 from, +C where it is now). The time goes to waiting for memory
 * all over the area: here places are found 32 at a time and asked for ahead. */
PORT_LOCAL_NS {
struct Place {
    uint32_t parts; int n; uint32_t hint;
    uint32_t find(uint32_t v)   /* 0: nowhere. hint: the part of the last one found */
    {
        if (hint) { const int32_t d = (int32_t)(v - rd32(hint + 8)); if (d >= 0 && (int32_t)rd32(hint + 4) > d) { const uint32_t b = rd32(hint + 0xC); return b ? b + (uint32_t)d : 0; } }
        for (int lo = 0, hi = n - 1; lo <= hi; ) { const int m = (lo + hi) >> 1; const uint32_t e = parts + (uint32_t)m * 0x1C; const int32_t d = (int32_t)(v - rd32(e + 8));
            if (d < 0) { hi = m - 1; continue; } if ((int32_t)rd32(e + 4) > d) { hint = e; const uint32_t b = rd32(e + 0xC); return b ? b + (uint32_t)d : 0; } lo = m + 1; }
        return 0;
    }
};
}
void func_001988D8(ppu_context* ctx); void func_000A2800(ppu_context* ctx);
static void n_0A2800(ppu_context* ctx)
{
    const uint32_t list = (uint32_t)ctx->gpr[4], T = rd32(rd32((uint32_t)ctx->gpr[2] - 0x7ECC) - 0x7FFC), w = rd32((uint32_t)ctx->gpr[3] + 0x44), o = w ? rd32(w + 0x7C) : 0, dir = o && rd32(o) == 2 ? o + 0x18 : 0;
    const int groups = (int)rd32(list); if (groups <= 0) return;
    Place at = { dir ? rd32(dir) : 0, dir ? (int)rd32(dir + 4) : 0, 0 }, to = at; const uint32_t t0 = rd32(T), t34 = rd32(T + 0x34); uint32_t head = list + 4, data = list + 4 + (uint32_t)groups * 8;
    for (int g = 0; g < groups; g++, head += 8) {
        const uint32_t kind = rd32(head); uint32_t cur = data; const uint32_t end = data = data + rd32(head + 4) * 2; if (kind > 2) continue;
        uint32_t high = 0xFFFFFFFFu, last = 0xFFFFFFFFu; int run = 0; bool more = true;
        while (more) {
            uint32_t p[32]; int k = 0;
            while (k < 32) {   /* the next places */
                uint32_t v;
                if (run > 0) { run--; v = last += 4; }
                else { int32_t h; for (;;) { if (cur >= end) { more = false; break; } h = (int16_t)rd16(cur); cur += 2; if (h >= 0 || !(h & 0x4000)) break; high = (uint32_t)(h & 0x3FFF) << 17; }
                    if (!more) break; if (h >= 0) last = (uint32_t)h * 4 + high; else { run = (h & 0x3FFF) - 1; last += 4; } v = last; }
                if ((int32_t)v < 0) { more = false; break; }   /* taken as the end by the original */
                const uint32_t a = at.find(v); if (!a) continue;
                _mm_prefetch((const char*)vm_base + a, _MM_HINT_T0); p[k++] = a;
            }
            for (int i = 0; i < k; i++) {
                const uint32_t a = p[i], v = to.find(rd32(a)); if (kind == 0) { vm_write32(a, v); continue; }
                if (vm_base[to.hint + 2] == 1) { vm_write32(a, v - t0); continue; }
                const uint32_t x = (uint16_t)rd16(t34 + (v >> 19 & 0x1FFE)); const uint32_t r = x > 0xFF ? 0xFFFFFFFFu : (v & 0xFFFFF) | x << 20;
                if (kind == 1) { vm_write32(a, r); vm_write32(a + 4, (rd32(a + 4) & ~3u) | 2); } else vm_write32(a, x > 0xFF ? r : r | 0x80000000u);
            }
        }
    }
}
static void both_0A2800(ppu_context* ctx)   /* in the game the list is far too big to undo: the places are remembered with what they held, both results compared */
{
    static unsigned n, bad; struct W { uint32_t a, was, res; }; std::vector<W> l; const uint32_t list = (uint32_t)ctx->gpr[4], w = rd32((uint32_t)ctx->gpr[3] + 0x44), o = w ? rd32(w + 0x7C) : 0, dir = o && rd32(o) == 2 ? o + 0x18 : 0; const int N = dir ? (int)rd32(dir + 4) : 0;
    for (int i = 0; i < N; i++) { const uint32_t e = rd32(dir) + (uint32_t)i * 0x1C, b = rd32(e + 0xC), z = rd32(e + 4); if (b) for (uint32_t k = 0; k + 4 <= z; k += 4) l.push_back({ b + k, rd32(b + k), 0 }); }
    (void)list; alignas(16) ppu_context c = *ctx; func_000A2800(ctx); drain(ctx); for (W& x : l) { x.res = rd32(x.a); if (x.res != x.was) vm_write32(x.a, x.was); }
    n_0A2800(&c); unsigned d = 0; for (W& x : l) if (rd32(x.a) != x.res) { d++; vm_write32(x.a, x.res); }
    n++; if (d) bad++; fprintf(stderr, "[NATIVE] pointer fixing %u: %zu words, %u differ (%u calls with differences)\n", n, l.size(), d, bad);
}
