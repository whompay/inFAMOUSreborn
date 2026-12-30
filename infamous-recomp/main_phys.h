#include "ps3emu/region_addr.h"
/* Included by main_native.cpp only. The smaller physics pieces, written by hand, same results bit for bit:
 * 000CF3C0 + 00372EF0 (contact solver, with 0036EB90 and 0036E918, its matrix solve), 00487530 (inverse of a placement matrix),
 * 0035C4D0 (new contact), 0035E5D8 (edges of a mesh against the inside of the other one), 0035DBC0 (contacts from where they cut). */
void func_000CF3C0(ppu_context*); void func_00372EF0(ppu_context*); void func_000CEF88(ppu_context*); void func_00387640(ppu_context*); void func_00487BF8(ppu_context*);
void func_00487530(ppu_context*); void func_0035C4D0(ppu_context*); void func_0037DC80(ppu_context*); void func_0035E5D8(ppu_context*); void func_0035DBC0(ppu_context*);
static void n_369118(ppu_context*); static void n_0CEF88(ppu_context*);
PORT_LOCAL_NS {
/* ---- the solver. World L: +4 nodes, +8 the nodes (0x2C each), lists {first, last} at +C active, +14 held at the low end, +1C at the high end, +24 waiting, +2C given up;
 * +34 how many active, +38 room left, +3C rows built, +40 most rows, +54 contacts (0x60 each).
 * Node: +0 flag, +4 key, +8 low, +C high, +10 force, +14 speed, +18 change, +1C its row, +24 next, +28 previous. */
struct Lu { std::vector<float> a, s, x; std::vector<int> p; int n, st; };   /* a: columns one after the other, st apart */
thread_local Lu t_lu;
inline __m128 msub4(__m128 b, __m256d a, __m128 c)   /* -(a * c - b), rounded like the original (double, then float) */
{ return _mm256_cvtpd_ps(_mm256_xor_pd(_mm256_sub_pd(_mm256_mul_pd(a, _mm256_cvtps_pd(c)), _mm256_cvtps_pd(b)), _mm256_set1_pd(-0.0))); }
inline float msub1(float b, float a, float c) { return (float)-((double)a * (double)c - (double)b); }
inline float madd1(float a, float c, float b) { return (float)((double)a * (double)c + (double)b); }
bool lu_factor(Lu& u, float zero, float one, float tiny)   /* 0036EB90. false: no pivot somewhere */
{
    const int n = u.n, st = u.st; float* const A = u.a.data(); float* const s = u.s.data(); bool ok = true;
    for (int i = 0; i < n; i++) { float m = zero; for (int j = 0; j < n; j++) { const float v = std::fabs(A[j * st + i]); if (!((float)(m - v) >= 0.0f)) m = v; } s[i] = one / m; }
    for (int j = 0; j < n; j++) {
        float* const c = A + j * st;
        for (int k = 0; k < j; k++) {
            const __m256d f = _mm256_set1_pd(c[k]); const float* const l = A + k * st; int i = k + 1;
            for (; i + 4 <= n; i += 4) _mm_storeu_ps(c + i, msub4(_mm_loadu_ps(c + i), f, _mm_loadu_ps(l + i)));
            for (; i < n; i++) c[i] = msub1(c[i], c[k], l[i]);
        }
        float big = zero; int at = -1; for (int i = j; i < n; i++) { const float t = std::fabs(c[i]) * s[i]; if (!(big > t)) { big = t; at = i; } }
        if (at != j) { for (int k = 0; k < n; k++) { const float t = A[k * st + at]; A[k * st + at] = A[k * st + j]; A[k * st + j] = t; } const float t = s[at]; s[at] = s[j]; s[j] = t; }
        u.p[j] = at; if (!(big > tiny)) { ok = false; c[j] = tiny * s[j]; }
        if (j + 1 < n) { const float r = one / c[j]; for (int i = j + 1; i < n; i++) c[i] = r * c[i]; }
    }
    return ok;
}
void lu_solve(Lu& u)   /* 0036E918: x in and out */
{
    const int n = u.n, st = u.st; const float* const A = u.a.data(); float* const x = u.x.data();
    for (int i = 0; i < n; i++) { const int k = u.p[i]; const float t = x[k]; x[k] = x[i]; x[i] = t; }
    for (int k = 0; k + 1 < n; k++) {
        const __m256d f = _mm256_set1_pd(x[k]); const float* const l = A + k * st; int i = k + 1;
        for (; i + 4 <= n; i += 4) _mm_storeu_ps(x + i, msub4(_mm_loadu_ps(x + i), f, _mm_loadu_ps(l + i)));
        for (; i < n; i++) x[i] = msub1(x[i], l[i], x[k]);
    }
    for (int i = n - 1; i >= 0; i--) { float t = x[i]; for (int k = i + 1; k < n; k++) t = msub1(t, A[k * st + i], x[k]); x[i] = t / A[i * st + i]; }
}
inline void sol_move(ppu_context* ctx, uint32_t from, uint32_t to, uint32_t nd)   /* a node from one list to the end of another */
{
    if (__builtin_expect(rd32(rd32(rd32((uint32_t)ctx->gpr[2] - 0x7E70) - 0x8000)) != 0, 0)) {   /* someone is going through a list */
        ctx->gpr[3] = from; ctx->gpr[4] = nd; const uint64_t lr = ctx->lr; pcall(ctx, func_00487BF8, PGM(0x000CF514)); ctx->lr = lr; }
    const uint32_t nx = rd32(nd + 0x24), pv = rd32(nd + 0x28);
    if (pv) vm_write32(pv + 0x24, nx); else vm_write32(from, nx);
    if (nx) vm_write32(nx + 0x28, pv); else vm_write32(from + 4, pv);
    vm_write32(nd + 0x28, 0); vm_write32(nd + 0x24, 0); const uint32_t last = rd32(to + 4);
    if (last) { vm_write32(last + 0x24, nd); vm_write32(nd + 0x28, last); } else vm_write32(to, nd);
    vm_write32(to + 4, nd);
}
int sol_step(ppu_context* ctx, const uint32_t L, const uint32_t node)   /* 00372EF0 */
{
    const uint32_t G = rd32((uint32_t)ctx->gpr[2] - 0x7A78), C = L + 0xC, Lo = L + 0x14, Hi = L + 0x1C; int res = 0, it = 0; Lu& u = t_lu;
    const float tiny = rdf(G - 0x7FE0), zero = rdf(G - 0x7FC4), far_ = rdf(G - 0x7FBC), up = rdf(G - 0x7FD8), down = rdf(G - 0x7FD0), inf = rdf(rd32(G - 0x7FF0) + 0x28);
    const uint32_t H = rd32((uint32_t)ctx->gpr[2] - 0x7A8C); const float lzero = rdf(H - 0x7FF4), lone = rdf(H - 0x7FFC);
    static thread_local std::vector<uint32_t> act; static thread_local std::vector<float> ch;
    sol_move(ctx, L + 0x24, C, node); vm_write32(L + 0x34, rd32(L + 0x34) + 1);
    for (;;) {
        const uint32_t nodes = rd32(L + 8); const int cnt = (int32_t)rd32(L + 4);
        act.clear(); for (uint32_t a = rd32(C); a; a = rd32(a + 0x24)) act.push_back(a);
        const int n = u.n = (int)act.size(); u.st = (n + 7) & ~3;
        if (u.a.size() < (size_t)(u.st * n)) u.a.resize((size_t)(u.st * n) * 2);
        if (u.s.size() < (size_t)n + 4) { u.s.resize(n * 2 + 8); u.x.resize(n * 2 + 8); u.p.resize(n * 2 + 8); }
        for (int i = 0; i < n; i++) { const uint32_t row = rd32(act[i] + 0x1C); for (int j = 0; j < n; j++) u.a[(size_t)(j * u.st + i)] = rdf(row + (act[j] - nodes) / 0x2C * 4); }
        if (!lu_factor(u, lzero, lone, tiny)) {   /* two rows say the same: take one out */
            const int32_t left = (int32_t)rd32(L + 0x38) - 1; vm_write32(L + 0x38, (uint32_t)left); uint32_t sel = 0, k = 0; int32_t best = INT32_MIN;
            for (const uint32_t a : act) {
                int32_t key = (int32_t)rd32(a + 4); if (a == node) key += left >= 0 ? -1 : 1;
                if (key > best) { best = key; sel = a; k = 1; }
                else if (key == best) {
                    ctx->gpr[3] = 0; ctx->gpr[4] = (uint64_t)(int64_t)(int32_t)k; const uint64_t lr = ctx->lr; pcall(ctx, func_00387640, PGM(0x00373174)); ctx->lr = lr;
                    if ((int64_t)ctx->gpr[3] == 0) sel = a; k++; }
            }
            const uint32_t row = rd32(sel + 0x1C); const float f = rdf(sel + 0x10);
            for (int i = 0; i < cnt; i++) { const uint32_t a = nodes + (uint32_t)i * 0x2C; wf(a + 0x14, msub1(rdf(a + 0x14), f, rdf(row + (uint32_t)i * 4))); }
            vm_write32(sel + 0x10, 0); sol_move(ctx, C, L + 0x24, sel); vm_write32(L + 0x34, rd32(L + 0x34) - 1); if (sel == node) res = 2; it = 1; continue;
        }
        float* const x = u.x.data(); for (int i = 0; i < n; i++) x[i] = -rdf(act[i] + 0x14);
        lu_solve(u);
        if (cnt > 0) {   /* how every node's speed changes */
            const size_t m = (size_t)(cnt + 3) & ~(size_t)3; if (ch.size() < m) ch.resize(m * 2); float* const s = ch.data(); for (size_t i = 0; i < m; i++) s[i] = zero;
            for (int k = 0; k < n; k++) {
                const uint32_t row = rd32(act[k] + 0x1C); const __m256d f = _mm256_set1_pd(x[k]); int i = 0;
                for (; i + 4 <= cnt; i += 4) _mm_storeu_ps(s + i, _mm256_cvtpd_ps(_mm256_add_pd(_mm256_mul_pd(f, _mm256_cvtps_pd(ldv(vm_base + (uint32_t)(row + (uint32_t)i * 4)))), _mm256_cvtps_pd(_mm_loadu_ps(s + i)))));
                for (; i < cnt; i++) s[i] = madd1(x[k], rdf(row + (uint32_t)i * 4), s[i]);
            }
            for (int i = 0; i < cnt; i++) wf(nodes + (uint32_t)i * 0x2C + 0x18, s[i]);
        }
        float t = far_; uint32_t sel = 0; int why = 0;   /* how far to go before one of them reaches an end */
        for (int i = 0; i < n; i++) {
            const uint32_t a = act[i]; const float v = x[i];
            if (v > up) { const float e = rdf(a + 0xC); if (e == inf) continue; const float q = (e - rdf(a + 0x10)) / v; if (t > q) { t = q; sel = a; why = 4; } }
            else if (v < down) { const float e = rdf(a + 8); if (e == -inf) continue; const float q = (e - rdf(a + 0x10)) / v; if (t > q) { t = q; sel = a; why = 2; } }
        }
        for (uint32_t a = rd32(Lo); a; a = rd32(a + 0x24)) { const float v = rdf(a + 0x18); if (v > down) continue; const float q = -rdf(a + 0x14) / v; if (t > q) { t = q; sel = a; why = 1; } }
        for (uint32_t a = rd32(Hi); a; a = rd32(a + 0x24)) { const float v = rdf(a + 0x18); if (v < up) continue; const float q = -rdf(a + 0x14) / v; if (t > q) { t = q; sel = a; why = 3; } }
        const float g = t >= 0.0f ? t : zero;
        for (int i = 0; i < cnt; i++) { const uint32_t a = nodes + (uint32_t)i * 0x2C; wf(a + 0x14, madd1(g, rdf(a + 0x18), rdf(a + 0x14))); }
        for (int i = 0; i < n; i++) wf(act[i] + 0x10, madd1(g, x[i], rdf(act[i] + 0x10)));
        if (why == 0) return res;
        const bool in = why & 1; vm_write32(L + 0x34, rd32(L + 0x34) + (in ? 1u : ~0u)); const uint32_t side = why <= 2 ? Lo : Hi;
        sol_move(ctx, in ? side : C, in ? C : side, sel); if (!in && sel == node) return res;
        if (++it > 9) return res ? res : 1;
    }
}
inline bool sol_plain(uint32_t L) { uint32_t n = 0; for (uint32_t a = rd32(L + 0xC); a && n < 100000; a = rd32(a + 0x24)) n++; return n == rd32(L + 0x34); }
uint32_t sol_pick(ppu_context* ctx, uint32_t L, uint32_t want)   /* the waiting node to do next */
{
    const uint32_t nodes = rd32(L + 8), rows = rd32(L + 0x54); const bool room = (int32_t)rd32(L + 0x3C) < (int32_t)rd32(L + 0x40);
    uint32_t sel = 0; int32_t key = 0x7FFFFFFF; float val = 0; const float under = rdf(rd32((uint32_t)ctx->gpr[2] - 0x7E70) - 0x7FD4);
    for (uint32_t a = rd32(L + 0x24); a; a = rd32(a + 0x24)) {
        if (!(rd32(rd32(rows + (a - nodes) / 0x2C * 0x60 + 0x50) + 0xC0) & want) || (!room && !rd32(a + 0x1C))) continue;
        const int32_t k = (int32_t)rd32(a + 4); float v = rdf(a + 0x14); if (rd32(a)) v = -std::fabs(v);
        if (k < key) { if (v < under) { sel = a; key = k; val = v; } } else if (k == key && val > v) { sel = a; val = v; }
    }
    return sel;
}
}
static void n_372EF0(ppu_context* ctx)
{
    const uint32_t L = (uint32_t)ctx->gpr[3]; if (!sol_plain(L)) { func_00372EF0(ctx); return; }
    const uint64_t sp = ctx->gpr[1]; vm_write64((uint32_t)(sp - 0xF0), sp); ctx->gpr[1] = sp - 0xF0; const int r = sol_step(ctx, L, (uint32_t)ctx->gpr[4]); ctx->gpr[1] = sp; ctx->gpr[3] = (uint64_t)r;
}
static void n_0CF3C0(ppu_context* ctx)
{
    const uint32_t L = (uint32_t)ctx->gpr[3], want = (uint32_t)ctx->gpr[4]; if (!sol_plain(L)) { func_000CF3C0(ctx); return; }
    const uint64_t sp = ctx->gpr[1], lr = ctx->lr; vm_write64((uint32_t)(sp - 0xF0), sp); ctx->gpr[1] = sp - 0xF0;
    while (const uint32_t a = sol_pick(ctx, L, want)) {
        if (!rd32(a + 0x1C)) { ctx->gpr[3] = L; ctx->gpr[4] = a; ctx->gpr[5] = rd32(L + 0x54) + (a - rd32(L + 8)) / 0x2C * 0x60; pcall(ctx, n_0CEF88, PGM(0x000CF61C)); }
        if (sol_step(ctx, L, a) == 2) sol_move(ctx, L + 0x24, L + 0x2C, a);
    }
    ctx->gpr[1] = sp; ctx->lr = lr;
}

PORT_LOCAL_NS {
inline __m128 yz(__m128 v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(1, 0, 2, 1)); }
template <int I> inline __m128 sp4(__m128 v) { return _mm_shuffle_ps(v, v, I * 0x55); }
inline __m128 ma(__m128 a, __m128 c, __m128 b) { return _mm_add_ps(_mm_mul_ps(a, c), b); }
inline __m128 ldg(uint32_t ea) { return ldv(vm_base + (ea & ~15u)); }
inline void stg(uint32_t ea, __m128 v) { stv(ea & ~15u, v); }
inline __m128 withw(__m128 v, __m128 w) { return _mm_blend_ps(v, w, 8); }
inline float sum3(__m128 q) { alignas(16) float t[4]; _mm_store_ps(t, q); return (t[0] + t[1]) + t[2]; }   /* x + y, then z */
struct Mat { __m128 r[4]; };
inline Mat mat_get(uint32_t ea) { return { { ldg(ea), ldg(ea + 16), ldg(ea + 32), ldg(ea + 48) } }; }
inline __m128 xf3(const Mat& m, __m128 v) { return ma(m.r[2], sp4<2>(v), ma(m.r[1], sp4<1>(v), ma(m.r[0], sp4<0>(v), _mm_setzero_ps()))); }   /* without the move */
/* the inverse of a placement, as the game does it: r[0..2] its rows for x, y, z, r[3] the move */
inline Mat mat_inv(const Mat& m, __m128 one)
{
    const __m128 z = _mm_setzero_ps(), a = m.r[0], b = m.r[1], c = m.r[2], ay = yz(a), by = yz(b), cy = yz(c), W = _mm_setr_ps(0, 0, 0, 1);
    const __m128 ab = yz(_mm_sub_ps(ma(a, by, z), _mm_mul_ps(ay, b))), ca = yz(_mm_sub_ps(ma(c, ay, z), _mm_mul_ps(cy, a))), bc = yz(_mm_sub_ps(ma(b, cy, z), _mm_mul_ps(by, c)));
    const __m128 det = _mm_set1_ps(sum3(ma(ab, c, z))), r = _mm_div_ps(_mm_set1_ps(1.0f), det), e = _mm_blend_ps(ma(_mm_sub_ps(one, _mm_mul_ps(r, det)), r, r), z, 8), t = _mm_sub_ps(z, m.r[3]);
    const __m128 m0 = _mm_unpacklo_ps(bc, ab), m1 = _mm_unpackhi_ps(bc, ab), n0 = _mm_unpacklo_ps(ca, z), n1 = _mm_unpackhi_ps(ca, z);
    const __m128 x = _mm_unpacklo_ps(m0, n0), y = _mm_unpackhi_ps(m0, n0), w = _mm_unpacklo_ps(m1, n1), s = ma(w, sp4<2>(t), ma(y, sp4<1>(t), ma(x, sp4<0>(t), z)));
    return { { ma(x, e, z), ma(y, e, z), ma(w, e, z), ma(s, e, W) } };
}
inline Mat mat_invt(const Mat& m, __m128 one)   /* what 00487530 leaves: the inverse turned on its side, the last row the matrix's own move */
{
    const __m128 z = _mm_setzero_ps(); Mat i = mat_inv(m, one); for (int k = 0; k < 3; k++) i.r[k] = _mm_blend_ps(i.r[k], z, 8);
    i.r[3] = withw(i.r[3], one); _MM_TRANSPOSE4_PS(i.r[0], i.r[1], i.r[2], i.r[3]); i.r[3] = withw(m.r[3], one); return i;
}
struct PlaneK { __m128 one, half; float eps; };
inline __m128 pl_norm(const PlaneK& K, __m128 p)   /* to length 1, unless it has none */
{
    const __m128 z = _mm_setzero_ps(); const float d = sum3(ma(p, p, z)); if (std::fabs(d) < K.eps) return p;
    const __m128 D = _mm_set1_ps(d), r = _mm_set1_ps(1.0f / sqrtf(d)), rr = ma(r, r, z), rh = ma(r, K.half, z); return ma(p, ma(_mm_sub_ps(K.one, _mm_mul_ps(D, rr)), rh, r), z);
}
inline __m128 pl_move(const Mat& i, __m128 p)   /* a plane through a matrix (i: from mat_invt) */
{ const __m128 z = _mm_setzero_ps(), n = xf3(i, p); return withw(n, _mm_add_ps(p, _mm_set1_ps(sum3(ma(i.r[3], _mm_blend_ps(n, z, 8), z))))); }
}
static void n_487530(ppu_context* ctx)
{
    const uint32_t d = (uint32_t)ctx->gpr[3], s = (uint32_t)ctx->gpr[4]; const __m128 one = ldg(rd32(rd32((uint32_t)ctx->gpr[2] - 0x7E88) - 0x7FA8));
    const Mat i = mat_invt(mat_get(s), one); for (int k = 0; k < 3; k++) stg(d + 16 * k, i.r[k]);
    stg(d + 48, d == s ? withw(_mm_setzero_ps(), one) : withw(ldg(s + 48), one));
    ctx->gpr[3] = d;
}
/* ---- 00369698: a segment (vr2, vr3; world) against the plane tree of an object that is turned and moved. r4: the object's place, r5: its inverse.
 * The tree (00369118) works in the object's own space; what it finds (count r3, 70 bytes each at the word r1 + 7C) comes back into the world:
 * two points (+0, +10) and the planes there (+20, +30). */
static void n_369698(ppu_context* ctx)
{
    const uint32_t sp = (uint32_t)ctx->gpr[1], G = rd32((uint32_t)ctx->gpr[2] - 0x7AA0), at = rd32(sp + 0x7C), place = (uint32_t)ctx->gpr[4]; { const uint32_t T = (uint32_t)ctx->gpr[3]; TR_PRE(rd32(T)); TR_PRE(rd32(T + 8)); } const __m128 one = _mm_set1_ps(rdf(rd32(G - 0x7F7C) & ~15u));
    const __m128i sw = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12); const Mat in = mat_get((uint32_t)ctx->gpr[5]);
    for (int k = 2; k < 4; k++) {
        const __m128 v = _mm_castsi128_ps(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)&ctx->vr[k]), sw));
        _mm_storeu_si128((__m128i*)&ctx->vr[k], _mm_shuffle_epi8(_mm_castps_si128(_mm_add_ps(xf3(in, v), in.r[3])), sw));
    }
    ctx->gpr[4] = ctx->gpr[6]; ctx->gpr[9] = (uint64_t)(int64_t)(int32_t)rd32(sp + 0x74); ctx->gpr[10] = at; n_369118(ctx);
    const int32_t n = (int32_t)ctx->gpr[3]; ctx->gpr[3] = (uint64_t)(int64_t)n; if (n <= 0) return;
    const Mat m = mat_get(place); Mat iw = mat_invt(m, ldg(rd32(rd32((uint32_t)ctx->gpr[2] - 0x7E88) - 0x7FA8))); iw.r[3] = withw(iw.r[3], one); const PlaneK K = { one, ldg(rd32(G - 0x7F78)), rdf(G - 0x7FA0) };
    for (uint32_t c = at, e = at + (uint32_t)n * 0x70; c != e; c += 0x70) {
        stg(c, _mm_add_ps(xf3(m, ldg(c)), m.r[3])); stg(c + 0x10, _mm_add_ps(xf3(m, ldg(c + 0x10)), m.r[3]));
        stg(c + 0x20, pl_norm(K, pl_move(iw, ldg(c + 0x20)))); stg(c + 0x30, pl_norm(K, pl_move(iw, ldg(c + 0x30))));
    }
}

PORT_LOCAL_NS {
/* ---- 000CEF88: a contact's row, "a push here changes the speed at every contact by this much".
 * Contact row (0x60): two sides of 0x20 (+0 speed change, +10 spin change of that body), +40 direction, +50 the contact, +54 speed change per contact. */
inline __m128 no_w(__m128 v) { return _mm_blend_ps(v, _mm_setzero_ps(), 8); }
inline float root1(float d) { return 1.0f / sqrtf(d); }
struct RowK { float one, half, one3, half3, oneL, halfL; };   /* the same two numbers, from the three places the game keeps them */
inline RowK row_k(ppu_context* ctx)
{
    const uint32_t a = rd32((uint32_t)ctx->gpr[2] - 0x7CC4), b = rd32((uint32_t)ctx->gpr[2] - 0x7A08); auto g = [](uint32_t p) { return rdf(rd32(p) & ~15u); };
    return { g(a - 0x7F58), g(a - 0x7F54), g(b - 0x7EE0), g(b - 0x7EDC), g(a - 0x7F28), g(a - 0x7F24) };
}
inline float inv_len(float d, float one, float half) { const float r = root1(d), rr = r * r + 0.0f, rh = r * half + 0.0f; return (one - d * rr) * rh + r; }
inline __m128 bod_mid(uint32_t o)   /* 00355188: a body's centre in the world */
{
    const __m128 p = _mm_add_ps(ldg(o + 0x90), no_w(ldg(rd32(o + 0x14) + 0x80))); const uint32_t k = rd32(o + 0x1C); if (!vm_base[o + 0x64] || !k) return p;
    const uint32_t m = rd32(k + 0xF8) + ((rd32(o + 0x60) + 1) << 6); return _mm_add_ps(xf3(mat_get(m), p), ldg(m + 48));
}
inline __m128 crs(__m128 a, __m128 b) { return yz(_mm_sub_ps(ma(a, yz(b), _mm_setzero_ps()), _mm_mul_ps(yz(a), b))); }
inline __m128 bod_push(const RowK& K, uint32_t b, __m128 n)   /* 002027B0: over its mass and scale */
{
    const uint32_t m = rd32(b + 0x14) + 0xB0; const __m128 z = _mm_setzero_ps(); float r[3]; for (int i = 0; i < 3; i++) { const __m128 v = ldg(m + 16 * i); r[i] = inv_len(sum3(ma(v, v, z)), K.one, K.half); }
    const __m128 M = ldg(rd32(b + 0x10) + 0xA0), i = _mm_div_ps(_mm_set1_ps(1.0f), M), q = ma(ma(_mm_sub_ps(_mm_set1_ps(K.one), _mm_mul_ps(i, M)), i, i), n, z);
    float s = r[0] * r[1] + 0.0f; s = s * r[2] + 0.0f; return ma(q, _mm_set1_ps(s), z);
}
inline float vmax1(float a, float b) { return a != a ? a + a : b != b ? b + b : a > b ? a : b > a ? b : std::signbit(a) ? b : a; }
inline __m128 bod_spin(const RowK& K, uint32_t b, __m128 t)   /* 00203CD0 (with 003810D0): a turning push over its inertia */
{
    const uint32_t m = rd32(b + 0x14) + 0xB0; const __m128 z = _mm_setzero_ps(), a0 = ldg(m), a1 = ldg(m + 16), a2 = ldg(m + 32);
    auto len = [&](__m128 v) { const float d = sum3(ma(v, v, z)); return d > 0x1p-126f ? inv_len(d, K.oneL, K.halfL) * d + 0.0f : 0.0f; };
    auto nrm = [&](__m128 v) { return ma(v, _mm_set1_ps(inv_len(sum3(ma(v, v, z)), K.one3, K.half3)), z); };
    const float l0 = len(a0), l1 = len(a1), l2 = len(a2); float s = vmax1(l0, vmax1(l1, l2)); s = s * s + 0.0f; s = s * l0 + 0.0f; s = s * l1 + 0.0f; s = s * l2 + 0.0f; { const float r = 1.0f / s; s = (K.oneL - r * s) * r + r; }
    const __m128 x = nrm(a0), c = nrm(crs(x, a1)), y = nrm(crs(c, x)), X = no_w(x), Y = no_w(y), C = no_w(c);
    const __m128 q0 = _mm_unpacklo_ps(X, C), q1 = _mm_unpackhi_ps(X, C), w0 = _mm_unpacklo_ps(Y, z), w1 = _mm_unpackhi_ps(Y, z);
    const __m128 n = no_w(ma(_mm_unpacklo_ps(q1, w1), sp4<2>(t), ma(_mm_unpackhi_ps(q0, w0), sp4<1>(t), ma(sp4<0>(t), _mm_unpacklo_ps(q0, w0), z))));
    const uint32_t I = rd32(b + 0x10) + 0x60; const __m128 u = ma(ldg(I + 32), sp4<2>(n), ma(ldg(I + 16), sp4<1>(n), ma(ldg(I), sp4<0>(n), z)));
    return ma(_mm_set1_ps(s), ma(C, sp4<2>(u), ma(Y, sp4<1>(u), ma(X, sp4<0>(u), z))), z);
}
inline void row_side(const RowK& K, uint32_t row, uint32_t c, uint32_t body, int side, __m128 mid)   /* 00204078 */
{
    const uint32_t b = body + 0x120; __m128 n = ldg(row + 0x40); if (side) n = _mm_sub_ps(_mm_setzero_ps(), n);
    stg(row + side * 0x20, bod_push(K, b, n));
    const __m128 t = vm_base[b + 0x34] ? _mm_setzero_ps() : bod_spin(K, b, crs(_mm_sub_ps(ldg(c + 0x10 + side * 0x50), mid), n));   /* +34: it does not turn */
    stg(row + side * 0x20 + 0x10, t);
}
/* got: use these two blocks instead of asking for new ones (the in-game check) */
void sol_row(ppu_context* ctx, uint32_t L, uint32_t node, uint32_t row, const uint32_t* got)
{
    const RowK K = row_k(ctx); const uint32_t c = rd32(row + 0x50), ba = rd32(c + 0xC), bb = rd32(c + 0x5C); vm_write32(L + 0x3C, rd32(L + 0x3C) + 1);
    const int32_t ra = (int32_t)rd32(ba + 0x150), rb = (int32_t)rd32(bb + 0x150); const uint8_t fa = vm_base[rd32(ba + 0x148) + 0xC4], fb = vm_base[rd32(bb + 0x148) + 0xC4];
    const bool A = ra > rb || (ra == rb && fa == 1 && fb != 0), B = ra < rb || (ra == rb && fb == 1 && fa != 0);   /* the higher one moves; on a tie, who may */
    const __m128 ma_ = bod_mid(rd32(ba + 0x134)), mb_ = ba == bb ? ma_ : bod_mid(rd32(bb + 0x134));
    if (A) row_side(K, row, c, ba, 0, ma_);
    if (B) row_side(K, row, c, bb, 1, mb_);
    vm_write32(node + 4, rd32(c + 0xD4) << 1);
    const uint32_t S = (uint32_t)ctx->gpr[1], G = rd32((uint32_t)ctx->gpr[2] - 0x7E70), heap = rd32(G - 0x7FDC), nc = rd32(L + 0x44), n = rd32(L + 4); uint32_t out, res;
    auto ask = [&](uint32_t opd, uint32_t bytes) {   /* 16-byte aligned scratch */
        vm_write32(S + 0x8C, bytes); vm_write32(S + 0x90, 0x10); ctx->gpr[3] = heap; ctx->gpr[4] = S + 0x8C; vm_write64(S + 0x28, ctx->gpr[2]); ctx->ctr = rd32(opd); ctx->gpr[2] = rd32(opd + 4);
        ps3_indirect_call(ctx); drain(ctx); ctx->gpr[2] = PGM(0x0078BFC0ULL); return (uint32_t)ctx->gpr[3]; };
    if (got) out = got[0]; else { const uint32_t f = rd32(G - 0x7FD8); out = ask(f & 1 ? rd32(rd32(heap) + f - 1) : f, nc << 4); }
    vm_write32(row + 0x54, out);
    const __m128 z = _mm_setzero_ps(), v0 = ldg(row), w0 = ldg(row + 0x10), v1 = ldg(row + 0x20), w1 = ldg(row + 0x30); const uint32_t list = rd32(L + 0x48);
    auto at = [&](uint32_t e) {   /* speed change at one side of a contact (00200D40) */
        const uint32_t b = rd32(e + 0xC); if (b == 0) return z; if (b == ba) return _mm_add_ps(v0, crs(w0, _mm_sub_ps(ldg(e + 0x10), ma_))); if (b == bb) return _mm_add_ps(v1, crs(w1, _mm_sub_ps(ldg(e + 0x10), mb_))); return z; };
    for (int32_t j = 0; j < (int32_t)nc; j++) { const uint32_t e = rd32(list + (uint32_t)j * 4); stg(out + (uint32_t)j * 16, _mm_sub_ps(at(e), at(e + 0x50))); }
    if (got) res = got[1]; else res = ask(rd32(rd32(heap)), rd32(L) << 2);
    vm_write32(node + 0x1C, res);
    const uint32_t rows = rd32(L + 0x54); for (int32_t i = 0; i < (int32_t)n; i++) { const uint32_t r = rows + (uint32_t)i * 0x60; wf(res + (uint32_t)i * 4, sum3(ma(ldg(r + 0x40), ldg(out + (rd32(rd32(r + 0x50) + 0xD8) << 4)), z))); }
}
}
static void n_0CEF88(ppu_context* ctx)
{
    const uint64_t sp = ctx->gpr[1], lr = ctx->lr; vm_write64((uint32_t)(sp - 0x170), sp); ctx->gpr[1] = sp - 0x170;
    sol_row(ctx, (uint32_t)ctx->gpr[3], (uint32_t)ctx->gpr[4], (uint32_t)ctx->gpr[5], nullptr); ctx->gpr[1] = sp; ctx->lr = lr;
}

PORT_LOCAL_NS {
/* ---- contacts. 0035C0F8 fills one (0xE0 bytes): two sides of 0x50 (+0 part, +4 its body's number, +8 owner, +C object, +10 the point, +20 in the part's own space, +30 speed there, +40 what was hit) */
struct NewContact { uint32_t kind, a, b, type, fa[2], fb[2]; float dist; __m128 at, plane; };
inline uint32_t surf(uint32_t part, uint32_t idx)   /* 00200EA8 */
{
    const uint32_t m = rd32(part + 0xA0) + 0x10; if (vm_base[part + 0xAE]) return rd32(m + 0x18); if (idx == 0xFFFF) return 0;
    return (uint32_t)(uint16_t)rd16(rd32(m + 0x10) + idx * 6 + 4) * 28 + rd32(m + 0x18);
}
void con_grip(uint32_t G, uint32_t c)   /* 0035AD18: friction and bounce from the two surfaces */
{
    const float none = rdf(G - 0x7FDC), half = rdf(G - 0x7FE4); float f88[2] = { -1.0f, -1.0f }, f80[2] = { -1.0f, -1.0f }; int32_t t[2] = { -1, -1 };
    for (int k = 0; k < 2; k++) {
        const uint32_t p = rd32(c + 0x50 * k), h = c + (k ? 0x90 : 0x40); const uint32_t m0 = surf(p, (uint16_t)rd16(h + 4)), m1 = surf(p, (uint16_t)rd16(h + 6)); if (!m0) continue;
        for (int j = 0; j < 2; j++) { const float x = rdf(m0 + 0x10 + 4 * j), y = rdf(m1 + 0x10 + 4 * j); float& o = j ? f80[k] : f88[k]; if (x == none) { if (!(y == none)) o = y; } else o = y == none ? x : (float)(x + y) * half; }
        if (f88[k] == none && f80[k] == none) t[k] = (int32_t)rd32(m0 + 0x18);
    }
    if (t[0] != -1 && t[1] != -1) { const uint32_t e = rd32(G - 0x7FE8) + (uint32_t)(t[0] * 11 + t[1]) * 8; wf(c + 0xC8, rdf(e)); wf(c + 0xCC, rdf(e + 4)); return; }
    for (int j = 0; j < 2; j++) {
        const float* f = j ? f80 : f88; const uint32_t o = c + 0xC8 + 4 * j;
        if (f[0] == none) { if (!(f[1] == none)) wf(o, f[1]); } else if (f[1] == none) wf(o, f[0]); else wf(o, (float)(f[0] - f[1]) >= 0.0f ? f[1] : f[0]);
    }
}
inline void vcall_at(ppu_context* c, uint32_t obj, uint32_t slot)
{ const uint32_t d = pslot(obj, slot); vm_write64((uint32_t)c->gpr[1] + 0x28, c->gpr[2]); c->ctr = rd32(d); c->gpr[2] = rd32(d + 4); ps3_indirect_call(c); drain(c); c->gpr[2] = PGM(0x0078BFC0ULL); }
void con_fill(ppu_context* ctx, uint32_t c, const NewContact& q, bool calls)   /* 0035C0F8. ctx->gpr[1]: a frame of ours with 0xC0 free bytes above it */
{
    const uint32_t G = rd32((uint32_t)ctx->gpr[2] - 0x7AEC), F = (uint32_t)ctx->gpr[1]; const __m128 z = _mm_setzero_ps(), one = ldg(rd32(G - 0x7F9C));
    wf(c + 0xC4, q.dist); vm_write32(c + 0xCC, 0x3F000000); vm_write32(c + 0xC8, 0x3F000000); stg(c + 0xA0, q.plane); vm_write32(c + 0xC0, q.kind); vm_write32(c + 0xD8, ~0u); vm_write32(c + 0xD0, q.type); vm_write32(c + 0xDC, 0);
    const __m128 at[2] = { q.at, _mm_sub_ps(q.at, ma(_mm_set1_ps(q.dist), q.plane, z)) }; int32_t pri = 7; uint32_t own[2] = { 0, 0 }, num[2] = { ~0u, ~0u };
    for (int k = 0; k < 2; k++) {
        const uint32_t s = c + 0x50 * k, p = k ? q.b : q.a; vm_write32(s, p); stg(s + 0x10, at[k]); if (calls) stg(s + 0x30, z);
        if (!p) { vm_write32(s + 4, ~0u); vm_write32(s + 8, 0); vm_write32(s + 0xC, 0); pri = 0; stg(s + 0x20, ldg(s + 0x10)); continue; }
        const uint32_t m = rd32(p + 0x9C), o = rd32(rd32(m + 0x28) + 0xA8); own[k] = rd32(m + 0x14); num[k] = (uint32_t)((int32_t)rd32(rd32(p + 0xA0) + 0x64) >> 22);
        vm_write32(s + 8, own[k]); vm_write32(s + 4, num[k]); vm_write32(s + 0xC, o);
        const Mat i = mat_inv(mat_get(p + 0x40), one); const __m128 v = withw(at[k], one);
        stg(s + 0x20, _mm_add_ps(xf3(i, v), i.r[3])); const int32_t r = (int32_t)rd32(o + 0x150); if (pri > r) pri = r;
    }
    vm_write32(c + 0xD4, (uint32_t)(pri & ~(pri >> 31))); for (int j = 0; j < 2; j++) { vm_write32(c + 0x40 + 4 * j, q.fa[j]); vm_write32(c + 0x90 + 4 * j, q.fb[j]); }
    con_grip(G, c); if (!calls) return;
    const __m128 w1 = ldg(rd32(rd32((uint32_t)ctx->gpr[2] - 0x7AF0) - 0x8000));
    for (int k = 0; k < 2; k++) if (own[k]) {   /* 0035B070 + 00353A80: where the point is in the owner's old placement */
        const uint32_t s = c + 0x50 * k; const __m128 v = ldg(s + 0x10); ctx->gpr[3] = F + 0x70; ctx->gpr[4] = own[k]; ctx->gpr[5] = (uint64_t)(int64_t)(int32_t)num[k]; vcall_at(ctx, own[k], 0x50);
        const Mat m = mat_get(F + 0x70); stg(s + 0x30, withw(_mm_add_ps(xf3(m, v), m.r[3]), _mm_shuffle_ps(w1, w1, 0))); }
    for (int k = 0; k < 2; k++) if (const uint32_t o = rd32(c + 0x50 * k + 8)) { ctx->gpr[3] = o; ctx->gpr[4] = c; ctx->gpr[5] = (uint64_t)k; vcall_at(ctx, o, 0xB8); }
    stg(c + 0xB0, _mm_sub_ps(ldg(c + 0x30), ldg(c + 0x80)));
    for (int k = 0; k < 2; k++) if (const uint32_t o = rd32(c + 0x50 * k + 8)) { ctx->gpr[3] = o; ctx->gpr[4] = c; ctx->gpr[5] = (uint64_t)k; vcall_at(ctx, o, 0xB4); }
}
void con_add(ppu_context* ctx, uint32_t W, uint32_t list, const NewContact& q)   /* 0035C4D0 */
{
    uint32_t c = rd32(W + 0x20); if (!c && rd32(W + 0xC)) { ctx->gpr[3] = W; pcall(ctx, func_0037DC80, PGM(0x0035C5F8)); c = rd32(W + 0x20); }
    if (c) { vm_write32(W + 0x3C, rd32(W + 0x3C) + 1); vm_write32(W + 0x20, rd32(c)); }
    con_fill(ctx, c, q, true); vm_write32(c + 0xDC, rd32(list)); vm_write32(list, c);
}
inline NewContact con_args(const ppu_context* c)
{
    const uint32_t F = (uint32_t)c->gpr[1], a = rd32(F + 0x84), b = rd32(F + 0x8C); const float d = (float)c->fpr[1];
    return { (uint32_t)c->gpr[4], (uint32_t)c->gpr[5], (uint32_t)c->gpr[6], rd32(F + 0x7C), { rd32(a), rd32(a + 4) }, { rd32(b), rd32(b + 4) }, d, ldv(&c->vr[2]), ldv(&c->vr[3]) };
}
}
static void n_35C4D0(ppu_context* ctx)
{
    const uint64_t sp = ctx->gpr[1], lr = ctx->lr; const NewContact q = con_args(ctx); const uint32_t W = (uint32_t)ctx->gpr[3], list = rd32((uint32_t)sp + 0x94);
    vm_write64((uint32_t)(sp - 0x100), sp); ctx->gpr[1] = sp - 0x100; con_add(ctx, W, list, q); ctx->gpr[1] = sp; ctx->lr = lr;
}
/* ---- 0035E5D8: every edge of part r5's mesh (once per edge) through the inside of part r4 (tree r6); the stretches found go to r8, at most r7, in world space; returns how many */
static void n_35E5D8(ppu_context* ctx)
{
    const uint32_t A = (uint32_t)ctx->gpr[4], B = (uint32_t)ctx->gpr[5], tree = (uint32_t)ctx->gpr[6], out = (uint32_t)ctx->gpr[8], G = rd32((uint32_t)ctx->gpr[2] - 0x7AEC), M = rd32(B + 0xA0) + 0x10; const int32_t maxn = (int32_t)ctx->gpr[7];
    const __m128 one = ldg(rd32(G - 0x7F58)); const Mat pa = mat_get(A + 0x40), pb = mat_get(B + 0x40), ia = mat_inv(pa, one);
    Mat T; for (int k = 0; k < 4; k++) T.r[k] = xf3(ia, pb.r[k]);
    T.r[3] = _mm_add_ps(T.r[3], ia.r[3]);
    const uint32_t verts = rd32(M), edges = rd32(M + 8), polys = rd32(M + 0x10), np = rd32(M + 0x28) & 0xFFFF; int32_t n = 0, had = 0;
    auto vert = [&](uint32_t i) { const uint32_t e = verts + i * 12; return _mm_add_ps(xf3(T, _mm_setr_ps(rdf(e), rdf(e + 4), rdf(e + 8), 0.0f)), T.r[3]); };
    for (uint32_t p = 0; p < np; p++) {
        const int32_t first = (uint16_t)rd16(polys + p * 6), last = (int32_t)(uint16_t)rd16(polys + p * 6 + 6) - 1;
        for (int32_t e = first; e < last; e++) {
            const uint32_t q = edges + (uint32_t)e * 4; const int adj = rd16(q + 6); if (adj < 0 || p > (uint32_t)adj) continue;
            const uint32_t v0 = (uint16_t)rd16(q), v1 = (uint16_t)rd16(q + 4); stvr(ctx, 2, vert(v0)); stvr(ctx, 3, vert(v1));
            ctx->gpr[3] = tree; ctx->gpr[4] = ~0ull; ctx->gpr[9] = (uint64_t)(int64_t)(int32_t)(maxn - n); ctx->gpr[10] = out + (uint32_t)n * 0x70; n_369118(ctx); n += (int32_t)ctx->gpr[3];
            for (; had < n; had++) { const uint32_t o = out + (uint32_t)had * 0x70; vm_write16(o + 0x58, (uint16_t)v0); vm_write16(o + 0x54, (uint16_t)p); vm_write16(o + 0x5A, (uint16_t)v1); vm_write16(o + 0x56, (uint16_t)adj); }
        }
    }
    Mat iw = mat_invt(pa, ldg(rd32(rd32((uint32_t)ctx->gpr[2] - 0x7E88) - 0x7FA8))); iw.r[3] = withw(iw.r[3], one); const PlaneK K = { one, ldg(rd32(G - 0x7F54)), rdf(G - 0x7FB0) };
    for (int32_t i = 0; i < n; i++) {
        const uint32_t o = out + (uint32_t)i * 0x70;
        for (int k = 0; k < 2; k++) stg(o + 16 * k, _mm_add_ps(xf3(pa, ldg(o + 16 * k)), pa.r[3]));
        for (int k = 2; k < 4; k++) stg(o + 16 * k, pl_norm(K, pl_move(iw, ldg(o + 16 * k))));
    }
    ctx->gpr[3] = (uint64_t)(int64_t)n;
}
/* ---- 0035DBC0: parts r4 and r5 cut each other. r8: places {corners of r4 inside r5, edge stretches}; for each, over the groups of faces of r5 that met there, the face that
 * needs the shortest way out gives the direction, and every corner and stretch behind it becomes a contact (list r9). r6: the groups. */
PORT_LOCAL_NS {
struct CutSet { std::vector<float> x, y, z; std::vector<__m128> p; std::vector<uint32_t> id; };
uint32_t face_group(uint32_t T, uint32_t face)   /* 0035AB70: its entry, made if there is none */
{
    const uint32_t b = rd32(T); const int32_t n = (int32_t)rd32(T + 4); for (int32_t i = 0; i < n; i++) if (rd32(b + (uint32_t)i * 16) == face) return b + (uint32_t)i * 16;
    const uint32_t e = b + (uint32_t)n * 16; vm_write32(T + 4, (uint32_t)n + 1); vm_write32(e, face); vm_write32(e + 4, e); vm_write32(e + 8, e); vm_write32(e + 0xC, e); return e;
}
inline float cut_dist(__m128 pl, __m128 p) { return sum3(ma(pl, p, _mm_setzero_ps())) - _mm_cvtss_f32(sp4<3>(pl)); }
float cut_min(const CutSet& s, __m128 pl, float from)   /* least distance; NaN if any is */
{
    const __m128 z = _mm_setzero_ps(), a = sp4<0>(pl), b = sp4<1>(pl), c = sp4<2>(pl), d = sp4<3>(pl); __m128 m = _mm_set1_ps(from), bad = _mm_cmpunord_ps(m, m);
    for (size_t i = 0; i < s.x.size(); i += 4) {
        const __m128 v = _mm_sub_ps(_mm_add_ps(_mm_add_ps(ma(a, _mm_loadu_ps(&s.x[i]), z), ma(b, _mm_loadu_ps(&s.y[i]), z)), ma(c, _mm_loadu_ps(&s.z[i]), z)), d);
        bad = _mm_or_ps(bad, _mm_cmpunord_ps(v, v)); m = _mm_min_ps(m, v); }
    if (_mm_movemask_ps(bad)) return NAN; m = _mm_min_ps(m, _mm_movehl_ps(m, m)); return _mm_cvtss_f32(_mm_min_ss(m, _mm_shuffle_ps(m, m, 1)));
}
inline void cut_put(CutSet& s, __m128 p, uint32_t id) { alignas(16) float t[4]; _mm_store_ps(t, p); s.x.push_back(t[0]); s.y.push_back(t[1]); s.z.push_back(t[2]); s.p.push_back(p); s.id.push_back(id); }
inline void cut_pad(CutSet& s) { while (s.x.size() & 3) { s.x.push_back(float(s.x.back())); s.y.push_back(float(s.y.back())); s.z.push_back(float(s.z.back())); } }
inline void cut_clear(CutSet& s) { s.x.clear(); s.y.clear(); s.z.clear(); s.p.clear(); s.id.clear(); }
void cuts(ppu_context* ctx, std::vector<NewContact>* dry)
{
    const uint32_t W = (uint32_t)ctx->gpr[3], A = (uint32_t)ctx->gpr[4], B = (uint32_t)ctx->gpr[5], T = (uint32_t)ctx->gpr[6], S = (uint32_t)ctx->gpr[8], list = (uint32_t)ctx->gpr[9], G = rd32((uint32_t)ctx->gpr[2] - 0x7AEC);
    if ((int32_t)rd32(S + 4) <= 0) return;
    const __m128 one = ldg(rd32(G - 0x7F60)); const PlaneK K = { one, ldg(rd32(G - 0x7F5C)), rdf(G - 0x7FB0) }; const float big = rdf(rd32(G - 0x7FD0) + 0x28);
    const uint32_t planes = rd32(rd32(B + 0xA0) + 0x30), verts = rd32(rd32(A + 0xA0) + 0x10); const Mat m = mat_get(A + 0x40);
    Mat ib = mat_invt(mat_get(B + 0x40), ldg(rd32(rd32((uint32_t)ctx->gpr[2] - 0x7E88) - 0x7FA8))); ib.r[3] = withw(ib.r[3], one);
    static thread_local CutSet cv, ch; static thread_local std::vector<uint32_t> grp;
    for (int32_t i = 0; i < (int32_t)rd32(S + 4); i++) {
        const uint32_t E = rd32(S) + (uint32_t)i * 16, h0 = rd32(E + 8); if (!h0) continue;
        grp.clear();
        for (uint32_t h = h0; h; h = rd32(h + 0x5C)) { const uint32_t r = rd32(face_group(T, (uint32_t)((int32_t)(rd32(h + 0x50) - planes) >> 4)) + 4); bool f = false; for (uint32_t g : grp) f = f || g == r; if (!f) grp.push_back(r); }
        cut_clear(cv); cut_clear(ch);
        for (uint32_t v = rd32(E); v; v = rd32(v + 8)) { const uint32_t k = rd32(v), e = verts + k * 12; cut_put(cv, _mm_add_ps(xf3(m, _mm_setr_ps(rdf(e), rdf(e + 4), rdf(e + 8), 1.0f)), m.r[3]), k); }
        for (uint32_t h = h0; h; h = rd32(h + 0x5C)) cut_put(ch, ldg(h + 0x10), h);
        cut_pad(cv); cut_pad(ch);
        for (const uint32_t g : grp) {
            __m128 pl = _mm_setzero_ps(); float best = -big, corner = -big; uint32_t face = ~0u, hh = 0;
            for (uint32_t f = g;;) {
                const uint32_t k = rd32(f); const __m128 q = pl_norm(K, pl_norm(K, pl_move(ib, ldg(planes + (k << 4))))); const float c = cut_min(cv, q, big), d = cut_min(ch, q, c);
                if (d > best) { best = d; corner = c; pl = q; face = k; hh = h0; }
                f = rd32(f + 0xC); if (f == g) break;
            }
            const uint32_t fw = face << 16, ff = (face & 0xFFFF) * 0x10001u;
            for (size_t j = 0; j < cv.p.size(); j++) {
                const float d = cut_dist(pl, cv.p[j]); if (d >= 0.0f) continue;
                const NewContact q = { 7, A, B, 1, { cv.id[j], rd32(hh + 0x54) }, { fw, ff }, d, cv.p[j], pl }; if (dry) dry->push_back(q); else con_add(ctx, W, list, q); }
            for (size_t j = 0; j < ch.p.size(); j++) {
                const float d = cut_dist(pl, ch.p[j]); if (d > corner) continue; const uint32_t h = ch.id[j];
                const NewContact q = { 7, A, B, 2, { rd32(h + 0x58), rd32(h + 0x54) }, { fw, ff }, d, ch.p[j], pl }; if (dry) dry->push_back(q); else con_add(ctx, W, list, q); }
        }
    }
}
}
static void n_35DBC0(ppu_context* ctx)
{ const uint64_t sp = ctx->gpr[1], lr = ctx->lr; vm_write64((uint32_t)(sp - 0x480), sp); ctx->gpr[1] = sp - 0x480; cuts(ctx, nullptr); ctx->gpr[1] = sp; ctx->lr = lr; }

/* ---- MAIN_NATIVE=2: original and new in the running game */
static thread_local uint32_t t_sol_want, t_sol_new;   /* what the outer solver looks for; the node whose row was built just now */
unsigned g_sol_late;   /* asked after the row was built (it changes the key and the room), the pick looks different: not an error */
static void phys_say(uint32_t fn, std::atomic<unsigned>* c, bool ok, unsigned every, const char* what)
{
    const unsigned i = ++c[0]; if (!ok) { const unsigned b = ++c[1]; if (b <= 20) fprintf(stderr, "[NATIVE] %X call %u differs%s\n", fn, i, what); }
    if (i % every == 0) fprintf(stderr, "[NATIVE] %X: %u calls compared, %u differ\n", fn, i, c[1].load());
}
static void both_0CF3C0(ppu_context* ctx)   /* the original; each step inside is done twice (below), and the pick is compared */
{
    static std::atomic<unsigned> n[2]; const uint32_t L = (uint32_t)ctx->gpr[3], w = (uint32_t)ctx->gpr[4]; alignas(16) ppu_context c = *ctx;
    t_sol_want = w; func_000CF3C0(ctx); drain(ctx); t_sol_want = 0; phys_say(PGM(0xCF3C0), n, sol_pick(&c, L, w) == 0, 10000, " (not finished)");
}
static bool same_num(const uint8_t* a, const uint8_t* b, uint32_t n)   /* equal, or both not a number */
{ for (uint32_t i = 0; i < n; i += 4) { uint32_t x, y; memcpy(&x, a + i, 4); memcpy(&y, b + i, 4); if (x != y && ((_byteswap_ulong(x) & 0x7FFFFFFF) <= 0x7F800000 || (_byteswap_ulong(y) & 0x7FFFFFFF) <= 0x7F800000)) return false; } return true; }
static void both_372EF0(ppu_context* ctx)
{
    static std::atomic<unsigned> n[2]; const uint32_t L = (uint32_t)ctx->gpr[3], a = (uint32_t)ctx->gpr[4]; bool pick = !t_sol_want || sol_pick(ctx, L, t_sol_want) == a;
    if (t_sol_new == a) { if (!pick) g_sol_late++; pick = true; } t_sol_new = 0;   /* compared before its row was built, in both_0CEF88 */
    const struct { uint32_t p, n; } R[3] = { { L, 0x60 }, { rd32(L + 8), rd32(L + 4) * 0x2C }, { rd32(rd32((uint32_t)ctx->gpr[2] - 0x79F4) - 0x8000), 0x810 } };
    static thread_local std::vector<uint8_t> v0[3], v1[3]; for (int k = 0; k < 3; k++) v0[k].assign(vm_base + R[k].p, vm_base + R[k].p + R[k].n);
    alignas(16) ppu_context c = *ctx; func_00372EF0(ctx); drain(ctx);
    for (int k = 0; k < 3; k++) { v1[k].assign(vm_base + R[k].p, vm_base + R[k].p + R[k].n); memcpy(vm_base + R[k].p, v0[k].data(), R[k].n); }
    n_372EF0(&c); drain(&c); bool ok = c.gpr[3] == ctx->gpr[3];
    for (int k = 0; k < 3; k++) if (memcmp(vm_base + R[k].p, v1[k].data(), R[k].n)) { ok = ok && k < 2 && same_num(vm_base + R[k].p, v1[k].data(), R[k].n); memcpy(vm_base + R[k].p, v1[k].data(), R[k].n); }
    phys_say(PGM(0x372EF0), n, ok && pick, 10000, pick ? "" : " (other pick)");
}
static void both_487530(ppu_context* ctx)
{
    static std::atomic<unsigned> n[2]; alignas(16) ppu_context c = *ctx; const uint32_t d = (uint32_t)c.gpr[3], s = (uint32_t)c.gpr[4]; func_00487530(ctx); if (d - s + 63 < 127) return;
    uint8_t w[64]; uint8_t* const o = vm_base + (d & ~15u); memcpy(w, o, 64); n_487530(&c); const bool ok = !memcmp(w, o, 64); if (!ok) memcpy(o, w, 64); phys_say(PGM(0x487530), n, ok, 100000, "");
}
static bool same_contact(uint32_t c, const uint8_t* was)   /* everything set before the owners are asked */
{
    for (uint32_t o = 0; o < 0xD8; o += 4) if (!((o >= 0x30 && o < 0x40) || (o >= 0x80 && o < 0x90) || (o >= 0xB0 && o < 0xC0) || o == 0xC8 || o == 0xCC) && memcmp(vm_base + c + o, was + o, 4)) return false;
    return true;
}
static void both_35C4D0(ppu_context* ctx)
{
    static std::atomic<unsigned> n[2]; alignas(16) ppu_context c = *ctx; const NewContact q = con_args(ctx); const uint32_t list = rd32((uint32_t)c.gpr[1] + 0x94); func_0035C4D0(ctx); drain(ctx);
    const uint32_t k = rd32(list); if (!k) return; uint8_t was[0xE0]; memcpy(was, vm_base + k, 0xE0); c.gpr[1] -= 0x200; con_fill(&c, k, q, false); const bool ok = same_contact(k, was); memcpy(vm_base + k, was, 0xE0);
    phys_say(PGM(0x35C4D0), n, ok, 10000, "");
}
static void both_35E5D8(ppu_context* ctx)
{
    static std::atomic<unsigned> n[2]; static thread_local std::vector<uint8_t> was; alignas(16) ppu_context c = *ctx; const uint32_t o = (uint32_t)c.gpr[8]; func_0035E5D8(ctx); drain(ctx);
    const size_t len = (size_t)(uint32_t)ctx->gpr[3] * 0x70; was.assign(vm_base + o, vm_base + o + len);
    n_35E5D8(&c); const bool ok = c.gpr[3] == ctx->gpr[3] && !memcmp(was.data(), vm_base + o, len); if (!ok) memcpy(vm_base + o, was.data(), len); phys_say(PGM(0x35E5D8), n, ok, 1000, "");
}
static void both_35DBC0(ppu_context* ctx)
{
    static std::atomic<unsigned> n[2]; static thread_local std::vector<NewContact> v; v.clear(); alignas(16) ppu_context c = *ctx; const uint32_t list = (uint32_t)c.gpr[9], old = rd32(list); func_0035DBC0(ctx); drain(ctx);
    c.gpr[1] -= 0x480; cuts(&c, &v); size_t i = v.size(); bool ok = true; uint32_t k = rd32(list);
    for (; k && k != old && i; k = rd32(k + 0xDC)) {
        const NewContact& q = v[--i]; auto eq = [&](uint32_t ea, __m128 x) { const __m128 p = ldg(ea); return !memcmp(&p, &x, 16); };
        ok = ok && eq(k + 0x10, q.at) && eq(k + 0xA0, q.plane) && rdf(k + 0xC4) == q.dist && rd32(k + 0xD0) == q.type && rd32(k + 0xC0) == q.kind && rd32(k) == q.a && rd32(k + 0x50) == q.b
            && (q.type == 1 ? !((rd32(k + 0x40) ^ q.fa[0]) & 0xFFFF0000u) || rd32(k + 0x40) == q.fa[0] : rd32(k + 0x40) == q.fa[0]) && rd32(k + 0x44) == q.fa[1] && !((rd32(k + 0x90) ^ q.fb[0]) >> 16) && rd32(k + 0x94) == q.fb[1];
    }
    phys_say(PGM(0x35DBC0), n, ok && k == old && !i, 1000, "");
}
static void both_0CEF88(ppu_context* ctx)   /* the new one fills the original's two blocks again, asks for no memory */
{
    static std::atomic<unsigned> n[2]; const uint32_t L = (uint32_t)ctx->gpr[3], a = (uint32_t)ctx->gpr[4], r = (uint32_t)ctx->gpr[5]; alignas(16) ppu_context c = *ctx;
    const bool pick = !t_sol_want || sol_pick(ctx, L, t_sol_want) == a; t_sol_new = a;
    struct { uint32_t p, n; } R[5] = { { L, 0x60 }, { a, 0x2C }, { r, 0x60 }, { 0, 0 }, { 0, 0 } }; static thread_local std::vector<uint8_t> v0[5], v1[5];
    for (int k = 0; k < 3; k++) v0[k].assign(vm_base + R[k].p, vm_base + R[k].p + R[k].n);
    func_000CEF88(ctx); drain(ctx); const uint32_t got[2] = { rd32(r + 0x54), rd32(a + 0x1C) }; R[3] = { got[0], rd32(L + 0x44) * 16 }; R[4] = { got[1], rd32(L + 4) * 4 };
    for (int k = 0; k < 5; k++) v1[k].assign(vm_base + R[k].p, vm_base + R[k].p + R[k].n);
    for (int k = 0; k < 3; k++) memcpy(vm_base + R[k].p, v0[k].data(), R[k].n);
    for (int k = 3; k < 5; k++) memset(vm_base + R[k].p, 0x55, R[k].n);
    sol_row(&c, L, a, r, got); bool ok = true;
    for (int k = 0; k < 5; k++) if (memcmp(vm_base + R[k].p, v1[k].data(), R[k].n)) { ok = ok && same_num(vm_base + R[k].p, v1[k].data(), R[k].n); memcpy(vm_base + R[k].p, v1[k].data(), R[k].n); }
    phys_say(PGM(0xCEF88), n, ok && pick, 10000, pick ? "" : " (other pick)");
}
