/* local: the search tree over a zone's objects, written by hand (included by main_native.cpp, 2026-12-21). Same results bit for bit.
 *
 * ---- 0038D220(builder r3), node in r3: puts boxes together two by two until one is left, always the two whose common box has the
 * shortest diagonal. builder: +4 leaves {data, count}, +14 / +18 first and last node without a parent (node: +8 next, +C previous),
 * +1C how many, +20 queue of pairs {?, data +24, count +28, room +30}, +34 node allocator, +68 list of starts. node, 70 bytes: +0 kind,
 * +4 parent, +10 / +20 box, +60 / +64 children, +68 diagonal. pair: node, node, diagonal, 4 bytes that nobody sets.
 * The original keeps the queue in game memory, reads both nodes of a pair for every question and makes one pair at a time. Here nodes
 * and queue live on the host, a new node is paired with 8 others at once, and the queue goes back to game memory as the original would
 * leave it. quick() needs no queue: of every node it only knows the closest older one. The same pairs come out as long as no two of
 * the shortest are equally long; then the queue decides, so run() does it all again. Every zone that enters or leaves starts this again for all its objects, up to 64 at a time. */
#include "ps3emu/region_addr.h"
#include <algorithm>
void func_0038D220(ppu_context*); void func_0044A5A8(ppu_context*); void func_004D47F8(ppu_context*); void func_00362410(ppu_context*); void func_004D4460(ppu_context*);
uint64_t g_tree_t[6]; unsigned g_tree_n[5];   /* offline test: calls, handed back, merges, sorted by the original, pairs of equal length */
PORT_LOCAL_NS {
struct TreeBuild {
    struct Node { uint32_t ea; bool parent; float size; __m128 lo, hi; int a, b; };
    struct Pair { int a, b; float size; uint32_t pad; };
    std::vector<Node> nd; std::vector<Pair> q; std::vector<int> act; std::vector<float> box[6]; std::vector<int> made; std::vector<uint32_t> leaf; size_t cnt, hi; uint32_t B, pad, first; bool dry; ppu_context* ctx; uint64_t sp;
    static __m128 load(uint32_t ea) { const __m128i sw = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12); return _mm_castsi128_ps(_mm_shuffle_epi8(_mm_load_si128((const __m128i*)(vm_base + (ea & ~15u))), sw)); }
    static void store(uint32_t ea, __m128 v) { const __m128i sw = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12); alignas(16) uint8_t t[16]; _mm_store_si128((__m128i*)t, _mm_shuffle_epi8(_mm_castps_si128(v), sw)); ppu_stvx16(ea & ~15u, t); }
    /* the console's min and max: a broken number stays one, -0 is smaller than 0 */
    static __m128 nanof(__m128 a, __m128 b, __m128 r) { const __m128 na = _mm_cmpunord_ps(a, a), nb = _mm_cmpunord_ps(b, b); r = _mm_blendv_ps(r, _mm_add_ps(b, b), nb); return _mm_blendv_ps(r, _mm_add_ps(a, a), na); }
    static __m128 least(__m128 a, __m128 b) { return nanof(a, b, _mm_or_ps(_mm_min_ps(a, b), _mm_min_ps(b, a))); }
    static __m128 most(__m128 a, __m128 b) { return nanof(a, b, _mm_and_ps(_mm_max_ps(a, b), _mm_max_ps(b, a))); }
    static bool usual(__m128 v) { const __m128 m = _mm_andnot_ps(_mm_set1_ps(-0.0f), v); return (_mm_movemask_ps(_mm_cmple_ps(m, _mm_set1_ps(1e18f))) & 7) == 7; }
    static __m256 length(__m256 x, __m256 y, __m256 z)
    {
        const __m256 one = _mm256_set1_ps(1.0f), s = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(x, x), _mm256_mul_ps(y, y)), _mm256_mul_ps(z, z)), r = _mm256_div_ps(one, _mm256_sqrt_ps(s));
        __m256 k = _mm256_sub_ps(one, _mm256_mul_ps(s, _mm256_mul_ps(r, r))); k = _mm256_add_ps(_mm256_mul_ps(k, _mm256_mul_ps(r, _mm256_set1_ps(0.5f))), r);
        return _mm256_and_ps(_mm256_add_ps(_mm256_mul_ps(k, s), _mm256_setzero_ps()), _mm256_cmp_ps(s, _mm256_set1_ps(1.17549435e-38f), _CMP_GT_OQ));
    }
    void call(void (*f)(ppu_context*), uint64_t down) { ctx->gpr[1] = sp - down; f(ctx); drain(ctx); ctx->gpr[1] = sp; }
    void put(size_t i, const Pair& p) { q[i] = p; if (i >= hi) hi = i + 1; }
    void flush() { if (dry) return; const uint32_t d = rd32(B + 0x24); for (size_t i = 0; i < hi; i++) { const Pair& p = q[i]; uint32_t u; memcpy(&u, &p.size, 4); store(d + (uint32_t)i * 16, _mm_castsi128_ps(_mm_setr_epi32((int)nd[(size_t)p.a].ea, (int)nd[(size_t)p.b].ea, (int)u, (int)p.pad))); } }
    void rise(size_t i) { const Pair p = q[i]; while (i > 0) { const size_t u = (i - 1) >> 1; if (!(q[u].size > p.size)) break; put(i, q[u]); i = u; } put(i, p); }
    void push(const Pair& p)
    {
        if (!dry && rd32(B + 0x30) < cnt + 1) { const uint64_t tt = __rdtsc(); flush(); vm_write32(B + 0x28, (uint32_t)cnt); ctx->gpr[3] = B + 0x24; ctx->gpr[4] = cnt + 1; call(func_004D47F8, 0xB0 + 0xD0 + 0xA0); hi = cnt; mark(4, tt); }
        if (q.size() <= cnt) q.resize(cnt * 2 + 256);
        put(cnt, p); rise(cnt++);
    }
    void pop()
    {
        const size_t n = cnt, last = n - 1; const Pair l = q[last]; size_t i = 0;
        for (;;) {
            const size_t c = 2 * i + 1; if (c >= last) break;
            const size_t d = c + 1;
            if (l.size > q[c].size) { const size_t m = q[c].size > q[d].size ? d : c; put(i, q[m]); i = m; }
            else { if (!(l.size > q[d].size)) break; const size_t m = q[c].size > q[d].size ? d : c; put(i, q[m]); i = m; }
        }
        if (i != last) put(i, l);
        cnt = last;
    }
    bool fresh(const Pair& p) const { return !nd[(size_t)p.a].parent && !nd[(size_t)p.b].parent; }
    void add(int id)   /* 0038CBF0 */
    {
        const size_t n = act.size();
        if ((int64_t)cnt > (int64_t)(2 * n * n)) { size_t k = 0; for (size_t i = 0; i < cnt; i++) if (fresh(q[i])) { put(k, q[i]); rise(k++); } cnt = k; }
        const Node& N = nd[(size_t)id]; alignas(16) float l[4], h[4]; _mm_store_ps(l, N.lo); _mm_store_ps(h, N.hi);
        alignas(32) float r[8];
        for (size_t i = 0; i < n; i += 8) {
            __m256 d[3]; for (int k = 0; k < 3; k++) d[k] = _mm256_sub_ps(_mm256_max_ps(_mm256_set1_ps(h[k]), _mm256_loadu_ps(&box[k + 3][i])), _mm256_min_ps(_mm256_set1_ps(l[k]), _mm256_loadu_ps(&box[k][i])));
            _mm256_store_ps(r, length(d[0], d[1], d[2]));
            for (size_t j = i; j < n && j < i + 8; j++) push({ id, act[j], r[j - i], pad });
        }
        if (!dry) {
            const uint32_t t = rd32(B + 0x18), e = N.ea;
            if (t) { vm_write32(t + 8, e); vm_write32(e + 0xC, t); } else vm_write32(B + 0x14, e);
            vm_write32(B + 0x18, e); vm_write32(B + 0x1C, (uint32_t)n + 1);
        }
        act.push_back(id); for (int k = 0; k < 3; k++) { room(box[k], n); room(box[k + 3], n); box[k][n] = l[k]; box[k + 3][n] = h[k]; }
    }
    static void room(std::vector<float>& v, size_t n) { if (v.size() < n + 9) v.resize(n * 2 + 64); }
    void unlink(uint32_t e)
    {
        const uint32_t nx = rd32(e + 8), pv = rd32(e + 0xC);
        if (pv) vm_write32(pv + 8, nx); else vm_write32(B + 0x14, nx);
        if (nx) vm_write32(nx + 0xC, pv); else vm_write32(B + 0x18, pv);
        vm_write32(e + 0xC, 0); vm_write32(e + 8, 0);
    }
    void gone(int id) { const size_t n = act.size(); size_t i = 0; while (i < n && act[i] != id) i++; if (i == n) return; act.erase(act.begin() + (long long)i); for (auto& v : box) memmove(&v[i], &v[i + 1], (n - 1 - i) * 4); }
    void mark(int k, uint64_t t) { g_tree_t[k] += __rdtsc() - t; }
    void merge(const Pair& p)   /* 0038D050 with 0038CEF0 */
    {
        Node& a = nd[(size_t)p.a]; Node& b = nd[(size_t)p.b]; Node m; m.parent = false; m.a = p.a; m.b = p.b; m.lo = least(a.lo, b.lo); m.hi = most(a.hi, b.hi); m.ea = 0;
        { alignas(16) float d[4]; _mm_store_ps(d, _mm_sub_ps(m.hi, m.lo)); m.size = _mm256_cvtss_f32(length(_mm256_set1_ps(d[0]), _mm256_set1_ps(d[1]), _mm256_set1_ps(d[2]))); }
        a.parent = b.parent = true;
        if (!dry) {
            ctx->gpr[3] = 0x70; ctx->gpr[4] = B + 0x34; ctx->lr = PGM(0x0038D094); { const uint64_t t = __rdtsc(); call(func_00362410, 0xB0 + 0xB0); mark(3, t); } const uint32_t e = m.ea = (uint32_t)ctx->gpr[3];
            vm_write32(e + 4, 0); vm_write32(e + 0xC, 0); vm_write32(e + 8, 0); vm_write32(a.ea + 4, e); vm_write32(e + 0x60, a.ea); vm_write32(e, 4); vm_write32(e + 0x40, 0xFFFFFFFFu); vm_write32(e + 0x6C, 0); vm_write32(b.ea + 4, e); vm_write32(e + 0x64, b.ea);
            store(e + 0x30, _mm_setzero_ps()); store(e + 0x50, _mm_setzero_ps()); store(e + 0x10, m.lo); store(e + 0x20, m.hi); uint32_t u; memcpy(&u, &m.size, 4); vm_write32(e + 0x68, u);
            const uint32_t it = rd32(rd32((uint32_t)ctx->gpr[2] - 0x79F0) - 0x8000);
            for (const uint32_t x : { a.ea, b.ea }) { if (rd32(it)) { ctx->gpr[3] = B + 0x14; ctx->gpr[4] = x; ctx->lr = PGM(0x0038D0C8); call(func_004D4460, 0xB0 + 0xB0); } unlink(x); }
            vm_write32(B + 0x1C, (uint32_t)act.size() - 2);
        }
        gone(p.a); gone(p.b); nd.push_back(m); made.push_back((int)nd.size() - 1); add((int)nd.size() - 1);
    }
    /* false: nothing touched, something unusual */
    bool begin(ppu_context* c, bool d)
    {
        ctx = c; dry = d; B = (uint32_t)c->gpr[3]; pad = (uint32_t)c->gpr[21]; nd.clear(); act.clear(); made.clear(); cnt = hi = 0;
        const uint32_t dt = rd32(B + 4); const int32_t n = (int32_t)rd32(B + 8);
        if (rd32(B + 0x28) || rd32(B + 0x14) || rd32(B + 0x18) || n < 0 || n > 4096) return false;
        const int32_t st = (int32_t)rd32(B + 0x6C); first = st > 0 ? rd32(rd32(B + 0x68) + (uint32_t)(st - 1) * 4) : 0; if (first > (uint32_t)n) return false;
        for (int32_t i = (int32_t)first; i < n; i++) { const uint32_t e = rd32(dt + (uint32_t)i * 4); if (!e || (e & 15) || rd32(e + 4) || !usual(load(e + 0x10)) || !usual(load(e + 0x20))) return false; }
        return true;
    }
    void sort() { const uint32_t n = rd32(B + 8) - first; if (!dry && (int32_t)rd32(B + 0x6C) > 0) vm_write32(B + 0x6C, rd32(B + 0x6C) - 1);
        ctx->gpr[3] = rd32(B + 4) + first * 4; ctx->gpr[4] = n; ctx->gpr[5] = 4; ctx->gpr[6] = rd32(rd32((uint32_t)ctx->gpr[2] - 0x79F0) - 0x7F50); ctx->lr = PGM(0x0038D2BC); call(func_0044A5A8, 0xB0); }
    /* the leaves are sorted; the last node made, or the only leaf, or -1 */
    int run() { leaves(); if (!dry) vm_write32(B + 0x1C, 0); return queue(); }
    int queue()
    {
        const uint32_t n = (uint32_t)nleaf;
        uint32_t left = n;
        for (;;) {
            while (cnt && !fresh(q[0])) pop();
            if (left && !(cnt && !(nd[left - 1].size < q[0].size))) { left--; if (!dry) vm_write32(B + 8, first + left); add((int)left); }
            else if (cnt) { const Pair p = q[0]; pop(); merge(p); }
            else break;
        }
        return act.empty() ? -1 : act[0];
    }
    /* ---- the same without the queue, nothing written. false: two pairs equally good */
    std::vector<float> nc, tmp; std::vector<int> nw; std::vector<uint8_t> nt;
    void closest(size_t p)   /* of the node at place p: the best partner among those before it */
    {
        const __m256 l0 = _mm256_set1_ps(box[0][p]), l1 = _mm256_set1_ps(box[1][p]), l2 = _mm256_set1_ps(box[2][p]), h0 = _mm256_set1_ps(box[3][p]), h1 = _mm256_set1_ps(box[4][p]), h2 = _mm256_set1_ps(box[5][p]);
        const float inf = 3.4e38f; __m256 best = _mm256_set1_ps(inf); if (tmp.size() < p + 8) tmp.resize(p * 2 + 64); if (!p) { nc[p] = inf; nw[p] = -1; nt[p] = 0; return; }
        for (size_t i = 0; i < p; i += 8) {
            __m256 r = length(_mm256_sub_ps(_mm256_max_ps(h0, _mm256_loadu_ps(&box[3][i])), _mm256_min_ps(l0, _mm256_loadu_ps(&box[0][i]))), _mm256_sub_ps(_mm256_max_ps(h1, _mm256_loadu_ps(&box[4][i])), _mm256_min_ps(l1, _mm256_loadu_ps(&box[1][i]))), _mm256_sub_ps(_mm256_max_ps(h2, _mm256_loadu_ps(&box[5][i])), _mm256_min_ps(l2, _mm256_loadu_ps(&box[2][i]))));
            if (p - i < 8) r = _mm256_blendv_ps(_mm256_set1_ps(inf), r, _mm256_castsi256_ps(_mm256_cmpgt_epi32(_mm256_set1_epi32((int)(p - i)), _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7))));
            _mm256_storeu_ps(&tmp[i], r); best = _mm256_min_ps(best, r);
        }
        __m128 b = _mm_min_ps(_mm256_castps256_ps128(best), _mm256_extractf128_ps(best, 1)); b = _mm_min_ps(b, _mm_movehl_ps(b, b)); b = _mm_min_ss(b, _mm_shuffle_ps(b, b, 1)); best = _mm256_broadcastss_ps(b);
        int hits = 0, at = 0; for (size_t i = 0; i < p; i += 8) { const int m = _mm256_movemask_ps(_mm256_cmp_ps(_mm256_loadu_ps(&tmp[i]), best, _CMP_EQ_OQ)); if (m) { if (!hits) at = (int)i + (int)_tzcnt_u32((unsigned)m); hits += (int)_mm_popcnt_u32((unsigned)m); } }
        nc[p] = _mm_cvtss_f32(b); nw[p] = act[(size_t)at]; nt[p] = hits > 1;
    }
    void place(int id)
    {
        const size_t n = act.size(); const Node& N = nd[(size_t)id]; alignas(16) float l[4], h[4]; _mm_store_ps(l, N.lo); _mm_store_ps(h, N.hi);
        for (int k = 0; k < 3; k++) { room(box[k], n); room(box[k + 3], n); box[k][n] = l[k]; box[k + 3][n] = h[k]; }
        act.push_back(id); if (nc.size() < n + 9) { nc.resize(n * 2 + 64); nw.resize(n * 2 + 64); nt.resize(n * 2 + 64); }
        closest(n);
    }
    void leave(int id)
    {
        const size_t n = act.size(); size_t i = 0; while (act[i] != id) i++; const size_t m = n - 1 - i;
        act.erase(act.begin() + (long long)i); for (auto& v : box) memmove(&v[i], &v[i + 1], m * 4); memmove(&nc[i], &nc[i + 1], m * 4); memmove(&nw[i], &nw[i + 1], m * 4); memmove(&nt[i], &nt[i + 1], m);
    }
    bool quick(int& top)
    {
        size_t left = nd.size();
        for (;;) {
            const size_t n = act.size(); size_t w = 0; float best = 3.4e38f;
            for (size_t i = 1; i < n; i++) if (nc[i] < best) { best = nc[i]; w = i; }
            if (left && !(w && !(nd[left - 1].size < best))) { left--; place((int)left); continue; }
            if (!w) { if (n > 1) return false; break; }
            if (nt[w]) return false; for (size_t i = w + 1; i < n; i++) if (nc[i] == best) return false;
            Node m; m.parent = false; m.a = act[w]; m.b = nw[w]; m.ea = 0; const Node &a = nd[(size_t)m.a], &b = nd[(size_t)m.b]; m.lo = least(a.lo, b.lo); m.hi = most(a.hi, b.hi);
            { alignas(16) float d[4]; _mm_store_ps(d, _mm_sub_ps(m.hi, m.lo)); m.size = _mm256_cvtss_f32(length(_mm256_set1_ps(d[0]), _mm256_set1_ps(d[1]), _mm256_set1_ps(d[2]))); }
            leave(m.a); leave(m.b); for (size_t i = 0; i < act.size(); i++) if (nt[i] || nw[i] == m.a || nw[i] == m.b) closest(i);
            nd.push_back(m); made.push_back((int)nd.size() - 1); place((int)nd.size() - 1);
        }
        top = act.empty() ? -1 : act[0]; return true;
    }
    /* what quick() found, into game memory: the nodes in the order in which the original asks for them */
    void write(int top)
    {
        for (const int i : made) {
            Node& m = nd[(size_t)i]; ctx->gpr[3] = 0x70; ctx->gpr[4] = B + 0x34; ctx->lr = PGM(0x0038D094); call(func_00362410, 0xB0 + 0xB0); const uint32_t e = m.ea = (uint32_t)ctx->gpr[3], a = nd[(size_t)m.a].ea, b = nd[(size_t)m.b].ea;
            const __m128 z = _mm_setzero_ps(); store(e, _mm_castsi128_ps(_mm_setr_epi32(4, 0, 0, 0))); store(e + 0x10, m.lo); store(e + 0x20, m.hi); store(e + 0x30, z); vm_write32(e + 0x40, 0xFFFFFFFFu); store(e + 0x50, z);
            uint32_t u; memcpy(&u, &m.size, 4); store(e + 0x60, _mm_castsi128_ps(_mm_setr_epi32((int)a, (int)b, (int)u, 0))); vm_write32(a + 4, e); vm_write32(b + 4, e);
        }
        for (size_t i = 0; i < nleaf; i++) { vm_write32(nd[i].ea + 8, 0); vm_write32(nd[i].ea + 0xC, 0); }
        vm_write32(B + 8, first); vm_write32(B + 0x1C, top >= 0 ? 1 : 0); g_tree_n[2] += (unsigned)made.size();
    }
    size_t nleaf; void leaves() { const uint32_t dt = rd32(B + 4), n = rd32(B + 8) - first; nleaf = n; nd.clear(); act.clear(); made.clear(); cnt = hi = 0; for (uint32_t i = 0; i < n; i++) { Node x; x.ea = rd32(dt + (first + i) * 4); x.parent = false; x.size = rdf(x.ea + 0x68); x.lo = load(x.ea + 0x10); x.hi = load(x.ea + 0x20); x.a = x.b = -1; nd.push_back(x); } }
    /* by falling size; false when two are the same size (then only the original's own sort knows the order) */
    std::vector<std::pair<float, uint32_t>> so;
    bool order()
    {
        const uint32_t dt = rd32(B + 4) + first * 4, n = rd32(B + 8) - first; so.resize(n); for (uint32_t i = 0; i < n; i++) { const uint32_t e = rd32(dt + i * 4); so[i] = { rdf(e + 0x68), e }; if (so[i].first != so[i].first) return false; }
        std::sort(so.begin(), so.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (uint32_t i = 1; i < n; i++) if (so[i].first == so[i - 1].first) return false;
        for (uint32_t i = 0; i < n; i++) vm_write32(dt + i * 4, so[i].second);
        if ((int32_t)rd32(B + 0x6C) > 0) vm_write32(B + 0x6C, rd32(B + 0x6C) - 1);
        return true;
    }
    void end(int top)
    {
        flush(); vm_write32(B + 0x28, 0);
        if (top >= 0) unlink(nd[(size_t)top].ea);
        g_tree_n[2] += (unsigned)made.size();
    }
};
thread_local TreeBuild t_tree;
}
static void both_38D220(ppu_context* ctx);
static void n_38D220(ppu_context* ctx)
{
    static const bool both = getenv("PPU_REPLAY_TREEBOTH") != nullptr; if (__builtin_expect(both, 0)) { both_38D220(ctx); return; }   /* offline test of the check mode */
    TreeBuild& T = t_tree; T.sp = ctx->gpr[1]; g_tree_n[0]++;
    if (!T.begin(ctx, false)) { g_tree_n[1]++; func_0038D220(ctx); return; }
    const uint64_t lr = ctx->lr, t0 = __rdtsc(); int t = -1; static const int slow = [] { const char* e = getenv("TREE_QUEUE"); return e ? atoi(e) : 0; }();   /* 1: always with the queue (byte for byte what the original leaves behind) */
    if (slow) T.sort(); else if (!T.order()) { T.sort(); g_tree_n[3]++; } const uint64_t t1 = __rdtsc(); uint64_t t2;
    if (!slow && !rd32(rd32(rd32((uint32_t)ctx->gpr[2] - 0x79F0) - 0x8000)) && (T.leaves(), T.quick(t))) { t2 = __rdtsc(); T.write(t); }
    else { if (!slow) g_tree_n[4]++; t = T.run(); t2 = __rdtsc(); T.end(t); } g_tree_t[0] += t1 - t0; g_tree_t[1] += t2 - t1; g_tree_t[2] += __rdtsc() - t2;
    ctx->gpr[1] = T.sp; ctx->lr = lr; ctx->gpr[3] = t >= 0 ? T.nd[(size_t)t].ea : 0;
}
static bool tree_twins(const TreeBuild& A, const TreeBuild& C, int, int)   /* the same nodes made in the same order */
{
    for (size_t i = 0; i < A.nd.size(); i++) { const auto &a = A.nd[i], &c = C.nd[i]; if (a.a != c.a || a.b != c.b || memcmp(&a.size, &c.size, 4) || memcmp(&a.lo, &c.lo, 16) || memcmp(&a.hi, &c.hi, 16)) return false; }
    return true;
}
/* offline: <n> invented sets of boxes, many with equal ones, quick() against the queue */
void tree_fuzz(int N, uint64_t sd, char* out, size_t len)
{
    auto rng = [&]() { uint64_t z = (sd += 0x9E3779B97F4A7C15ull); z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull; z = (z ^ (z >> 27)) * 0x94D049BB133111EBull; return z ^ (z >> 31); }; auto u = [&]() { return (float)((double)(rng() >> 40) * 0x1p-24); };
    static TreeBuild Q, T; unsigned bad = 0, eq = 0; uint64_t tq = 0, tt = 0, nodes = 0;
    for (int k = 0; k < N; k++) {
        const int n = (int)(rng() % (rng() % 8 ? 65 : 400)), kind = (int)(rng() % 4); std::vector<TreeBuild::Node> v;
        for (int i = 0; i < n; i++) { TreeBuild::Node x; const float w = kind == 1 ? 40.f : 900.f, sz = kind == 2 ? 0.f : u() * u() * 60.f; float l[3], h[3]; for (int j = 0; j < 3; j++) { l[j] = (u() - .5f) * w - 40000.f * (float)(j == 0); if (kind == 3) l[j] = (float)(int)(l[j] / 25) * 25; h[j] = l[j] + (kind == 3 ? 25.f : sz * u()); }
            x.ea = (uint32_t)i; x.parent = false; x.lo = _mm_setr_ps(l[0], l[1], l[2], u()); x.hi = _mm_setr_ps(h[0], h[1], h[2], u()); x.a = x.b = -1; x.size = _mm256_cvtss_f32(TreeBuild::length(_mm256_set1_ps(h[0] - l[0]), _mm256_set1_ps(h[1] - l[1]), _mm256_set1_ps(h[2] - l[2]))); if (i && kind == 0 && rng() % 6 == 0) { x = v[rng() % v.size()]; x.ea = (uint32_t)i; } v.push_back(x); }
        std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.size > b.size; });
        for (TreeBuild* b : { &Q, &T }) { b->dry = true; b->ctx = nullptr; b->pad = 0; b->nd = v; b->nleaf = v.size(); b->act.clear(); b->made.clear(); b->cnt = b->hi = 0; }
        int a = -1; const uint64_t t0 = __rdtsc(); const bool f = Q.quick(a); const uint64_t t1 = __rdtsc(); const int c = T.queue(); tt += __rdtsc() - t1; tq += t1 - t0; nodes += v.size();
        if (!f) eq++; else if (a != c || Q.nd.size() != T.nd.size() || !tree_twins(Q, T, a, c)) bad++;
    }
    snprintf(out, len, "%d invented sets, %u differ, %u with equal pairs; cycles per box: queue %.0f, without %.0f", N, bad, eq, (double)tt / (double)(nodes | 1), (double)tq / (double)(nodes | 1));
}
static bool tree_same(const TreeBuild& T, int i, uint32_t e, int deep)
{
    const TreeBuild::Node& n = T.nd[(size_t)i];
    if (n.a < 0) return n.ea == e;
    if (deep > 4096 || !e || rdf(e + 0x68) != n.size || rd32(e) != 4) return false;
    const __m128 lo = TreeBuild::load(e + 0x10), hi = TreeBuild::load(e + 0x20); if (memcmp(&lo, &n.lo, 16) || memcmp(&hi, &n.hi, 16)) return false;
    return tree_same(T, n.a, rd32(e + 0x60), deep + 1) && tree_same(T, n.b, rd32(e + 0x64), deep + 1);
}
static void both_38D220(ppu_context* ctx)   /* in the game: the new one only on the host, then the original, then the two trees compared */
{
    static unsigned n, bad, odd, equal; TreeBuild& T = t_tree; const uint32_t B = (uint32_t)ctx->gpr[3]; T.sp = ctx->gpr[1]; int t = -1; bool ok = false;
    if (T.begin(ctx, true)) {
        alignas(16) ppu_context c = *ctx; T.ctx = &c; const uint32_t d = rd32(B + 4), k = rd32(B + 8); std::vector<uint32_t> was(k); for (uint32_t i = 0; i < k; i++) was[i] = rd32(d + i * 4);
        static TreeBuild Q; Q.sp = T.sp; Q.begin(&c, true);   /* before sort(), which uses the registers */
        T.sort(); Q.leaves(); int tq = -1; const bool fq = Q.quick(tq); t = T.run();
        if (!fq) equal++; else if (tq != t || Q.nd.size() != T.nd.size() || !tree_twins(Q, T, tq, t)) { if (++bad <= 20) fprintf(stderr, "[NATIVE] tree %u: without the queue it differs\n", n); }
        for (uint32_t i = 0; i < k; i++) vm_write32(d + i * 4, was[i]); ok = true;
    } else odd++;
    func_0038D220(ctx); drain(ctx); n++;
    if (ok && !(t < 0 ? !(uint32_t)ctx->gpr[3] : tree_same(T, t, (uint32_t)ctx->gpr[3], 0))) { if (++bad <= 20) fprintf(stderr, "[NATIVE] tree %u differs: %zu nodes\n", n, T.nd.size()); }
    if (n % 200 == 0) fprintf(stderr, "[NATIVE] tree: %u compared, %u differ, %u unusual, %u with equal pairs\n", n - odd, bad, odd, equal);
}
