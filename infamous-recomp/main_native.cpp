/* local: hot game functions written by hand. Same results bit for bit; PPU_REPLAY (ppu_replay.cpp) checks them on recorded calls.
 * tools/zone_hooks.py sends the calls here. MAIN_NATIVE=0 = the translated originals, 2 = both, compared; in a LIVE_AB run opt: bit 4096 switches them. */
#ifndef _ENABLE_EXTENDED_ALIGNED_STORAGE
#define _ENABLE_EXTENDED_ALIGNED_STORAGE   /* VS2022 library: std::stable_sort on 16-byte aligned elements */
#endif
/* The blocks for this file only. In the installer's build (PORT_PGO_BASENAMES) they have a name: without one, the names of their functions
 * contain a number made of the folder, and the compiler profile fitted those of no other PC. */
#ifdef PORT_PGO_NAMES
#define PORT_LOCAL_NS inline namespace main_native_l
#else
#define PORT_LOCAL_NS namespace
#endif
#include "ps3emu/region_addr.h"
#include "ppu_native.h"
#include "ps3emu/ps3_lab.h"
#include <immintrin.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifndef TR_OFF   /* the hints of the second pass (main_trail.h); TR_OFF only to measure what they are worth */
#define TR_PRE(a) _mm_prefetch((const char*)vm_base + (uint32_t)(a), _MM_HINT_T0)
#else
#define TR_PRE(a) ((void)0)
#endif
/* ---- 00369118: line v2 -> v3 against a plane tree; writes the solid stretches found (0x70 bytes each) to r10, at most r9, returns how many.
 * tree r3: +0 planes (4 floats), +8 nodes (u16 plane, s16 child behind it, s16 child in front; below 0 = leaf), +18 s16 root. Nodes end at r4. */
PORT_LOCAL_NS {
struct Seg { uint32_t node; float t; uint32_t pp; uint8_t solid; __m128i plane; };
inline uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
inline int rd16(uint32_t a) { uint16_t v; memcpy(&v, vm_base + a, 2); return (int16_t)_byteswap_ushort(v); }
inline void wf(uint32_t a, float f) { uint32_t u; memcpy(&u, &f, 4); vm_write32(a, u); }
}
static void n_369118(ppu_context* ctx)
{
    const __m128i sw = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    const __m128 a = _mm_castsi128_ps(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)&ctx->vr[2]), sw)), b = _mm_castsi128_ps(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)&ctx->vr[3]), sw));
    const __m128 ab = _mm_unpacklo_ps(a, b), zz = _mm_unpackhi_ps(a, b), xx = _mm_movelh_ps(ab, ab), yy = _mm_movehl_ps(ab, ab);
    const uint32_t T = (uint32_t)ctx->gpr[3], planes = rd32(T), nodes = rd32(T + 8), nend = (uint32_t)ctx->gpr[4], out0 = (uint32_t)ctx->gpr[10]; const int32_t maxn = (int32_t)ctx->gpr[9];
    auto child = [&](int i) -> uint32_t { if (i < 0) return 0; const uint32_t p = nodes + (uint32_t)i * 6; return p < nend ? p : 0; };
    const __m128 zero = _mm_setzero_ps(), one = _mm_set1_ps(1.0f);
    auto put = [&](uint32_t ea, __m128i v) { alignas(16) uint8_t t[16]; _mm_store_si128((__m128i*)t, v); ppu_stvx16(ea, t); };
    auto point = [&](uint32_t ea, float t) { const __m128 w = _mm_set1_ps(t); put(ea, _mm_shuffle_epi8(_mm_castps_si128(_mm_add_ps(_mm_mul_ps(a, _mm_sub_ps(one, w)), _mm_add_ps(_mm_mul_ps(b, w), zero))), sw)); };
    Seg S[258]; int top = 0; S[0] = { 0, 1.0f, 0, 0, _mm_setzero_si128() };
    Seg c = { child(rd16(T + 0x18)), 0.0f, 0, 0, _mm_setzero_si128() };
    uint32_t out = out0, last = 0; float last_t = 0;
    const int64_t r9in = (int64_t)ctx->gpr[9];
    for (;;) {
        while (c.node) {
            const uint32_t nd = c.node; uint64_t w; memcpy(&w, vm_base + nd, 8);
            const uint32_t pp = planes + (uint32_t)_byteswap_ushort((uint16_t)w) * 16; const int behind = (int16_t)_byteswap_ushort((uint16_t)(w >> 16)), front = (int16_t)_byteswap_ushort((uint16_t)(w >> 32)); TR_PRE(nodes + (uint32_t)behind * 6u); TR_PRE(nodes + (uint32_t)front * 6u);
            const __m128i raw = _mm_load_si128((const __m128i*)(vm_base + (pp & ~15u))); const __m128 p = _mm_castsi128_ps(_mm_shuffle_epi8(raw, sw));
            const __m128 d = _mm_sub_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(p, p, 0x00), xx), _mm_mul_ps(_mm_shuffle_ps(p, p, 0x55), yy)), _mm_mul_ps(_mm_shuffle_ps(p, p, 0xAA), zz)), _mm_shuffle_ps(p, p, 0xFF));
            const int gt = _mm_movemask_ps(_mm_cmpgt_ps(d, zero)) & 3, lt = _mm_movemask_ps(_mm_cmplt_ps(d, zero)) & 3;   /* bit 0 = start, bit 1 = end */
            const bool split = (gt == 1 && lt == 2) || (gt == 2 && lt == 1);
            if (!split) { const int i = (int16_t)_byteswap_ushort((uint16_t)(w >> (gt ? 32 : 16))); const uint32_t q = nodes + (uint32_t)i * 6; c.solid = gt == 0; c.node = q & (uint32_t)-(int)((i >= 0) & (q < nend)); continue; }
            const float d0 = _mm_cvtss_f32(d), d1 = _mm_cvtss_f32(_mm_shuffle_ps(d, d, 1)), t = d0 / (float)(d0 - d1); const bool neg = lt == 1;   /* starts behind */
            if (!(c.t < t)) { c.solid = !neg; c.node = child(neg ? front : behind); if (neg) c.solid = 0; continue; }
            if (!(S[top].t > t)) { c.solid = neg; c.node = child(neg ? behind : front); continue; }
            Seg& n = S[++top]; n.t = t; n.pp = pp; n.plane = raw; n.solid = !neg; n.node = child(neg ? front : behind); c.solid = neg; c.node = child(neg ? behind : front);
        }
        if (c.solid) {
            const Seg& e = S[top];
            if (last && c.t == last_t) { point(last + 0x10, e.t); put(last + 0x30, e.plane); wf(last + 0x44, e.t); last_t = e.t; vm_write32(last + 0x50, e.pp); }
            else {
                if (!((int32_t)((out - out0) / 0x70) < maxn)) { ctx->gpr[3] = (uint64_t)r9in; return; }
                put(out + 0x40, _mm_setzero_si128()); put(out + 0x50, _mm_setzero_si128()); put(out + 0x60, _mm_setzero_si128());
                point(out, c.t); put(out + 0x20, c.plane); point(out + 0x10, e.t); put(out + 0x30, e.plane);
                wf(out + 0x40, c.t); vm_write32(out + 0x4C, c.pp); wf(out + 0x44, e.t); vm_write32(out + 0x50, e.pp); last = out; last_t = e.t; out += 0x70;
            }
        }
        if (top <= 0) break;
        c = S[top--];
    }
    ctx->gpr[3] = (uint64_t)((out - out0) / 0x70);
}

/* ---- 00385F48: the point of the segment v3 -> v4 nearest to v2, seen from above (z left out; a closed form with an estimate refined once).
 * r9: the point (its z and w are those of v3), r10: where on the segment (0..1), word at r1 + 74: the distance; each may be 0 = not wanted.
 * ---- 001E1B78: the same over all the edges of a mesh r3 (poly lists; matrix at r3 + B0): r7 the nearest point, r8 the list it is on. */
PORT_LOCAL_NS {
struct NearK { __m128 eps, one, half; };   /* constants of the original, from the game's memory */
inline float rdf(uint32_t a) { const uint32_t u = rd32(a); float f; memcpy(&f, &u, 4); return f; }
/* per lane: one segment. Same steps in the same order as the original. */
inline __m128 near_t(const NearK& K, __m128 dx, __m128 dy, __m128 px, __m128 py)
{
    const __m128 z = _mm_setzero_ps();
    const __m128 dd = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(dx, dx), z), _mm_add_ps(_mm_mul_ps(dy, dy), z)), z);
    const __m128 pd = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(px, dx), z), _mm_add_ps(_mm_mul_ps(py, dy), z)), z);
    const __m128 r = _mm_div_ps(_mm_set1_ps(1.0f), dd);
    const __m128 r2 = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(K.one, _mm_mul_ps(r, dd)), r), r);
    const __m128 t = _mm_max_ps(z, _mm_min_ps(K.one, _mm_add_ps(_mm_mul_ps(r2, pd), z)));   /* in this order a NaN stays one */
    return _mm_andnot_ps(_mm_cmplt_ps(dd, K.eps), t);
}
inline __m128 near_dist(const NearK& K, __m128 qx, __m128 qy)
{
    const __m128 z = _mm_setzero_ps();
    const __m128 d = _mm_add_ps(_mm_add_ps(_mm_mul_ps(qx, qx), z), _mm_add_ps(_mm_mul_ps(qy, qy), z));
    const __m128 r = _mm_div_ps(_mm_set1_ps(1.0f), _mm_sqrt_ps(d)), rr = _mm_add_ps(_mm_mul_ps(r, r), z), rh = _mm_add_ps(_mm_mul_ps(r, K.half), z);
    const __m128 e = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(K.one, _mm_mul_ps(d, rr)), rh), r);
    return _mm_and_ps(_mm_add_ps(_mm_mul_ps(e, d), z), _mm_cmpgt_ps(d, _mm_set1_ps(1.17549435e-38f)));
}
inline NearK near_k(const ppu_context* ctx)
{
    const uint32_t q = rd32((uint32_t)ctx->gpr[2] - 0x7A00), one = rd32(q - 0x7D40) & ~15u, half = rd32(q - 0x7D3C) & ~15u;
    return { _mm_set1_ps(rdf(q - 0x7FF4)), _mm_set1_ps(rdf(one)), _mm_set1_ps(rdf(half)) };
}
inline __m128i bsw() { return _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12); }
inline __m128 ldv(const void* p) { return _mm_castsi128_ps(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), bsw())); }
inline void stv(uint32_t ea, __m128 v) { alignas(16) uint8_t t[16]; _mm_store_si128((__m128i*)t, _mm_shuffle_epi8(_mm_castps_si128(v), bsw())); ppu_stvx16(ea, t); }
inline __m128 noz(__m128 v) { return _mm_blend_ps(v, _mm_setzero_ps(), 4); }
}
static void n_385F48(ppu_context* ctx)
{
    const NearK K = near_k(ctx); const __m128 P = ldv(&ctx->vr[2]), A = ldv(&ctx->vr[3]), D = noz(_mm_sub_ps(ldv(&ctx->vr[4]), A)), E = noz(_mm_sub_ps(P, A));
    const __m128 t = near_t(K, _mm_shuffle_ps(D, D, 0), _mm_shuffle_ps(D, D, 0x55), _mm_shuffle_ps(E, E, 0), _mm_shuffle_ps(E, E, 0x55)), C = _mm_add_ps(_mm_mul_ps(D, t), A);
    const uint32_t od = rd32((uint32_t)ctx->gpr[1] + 0x74), op = (uint32_t)ctx->gpr[9], ot = (uint32_t)ctx->gpr[10];
    if (ot) wf(ot, _mm_cvtss_f32(t));
    if (op) stv(op, C);
    if (od) { const __m128 Q = _mm_sub_ps(P, C); wf(od, _mm_cvtss_f32(near_dist(K, _mm_shuffle_ps(Q, Q, 0), _mm_shuffle_ps(Q, Q, 0x55)))); }
}
static void n_1E1B78(ppu_context* ctx)
{
    const uint32_t O = (uint32_t)ctx->gpr[3], M = rd32(O + 0x14), L = M + (uint32_t)(((int64_t)(int32_t)(uint32_t)ctx->gpr[4] & 0x3FFFFFFF) << 2) + 0xB0;
    const uint32_t lists = rd32(M + 0x98), edges = rd32(M + 0xA8), pos = rd32(M + 0x90); const uint32_t nl = (uint16_t)rd16(L + 0xA), R = (O + 0xB0) & ~15u;
    const __m128 m0 = ldv(vm_base + R), m1 = ldv(vm_base + R + 16), m2 = ldv(vm_base + R + 32), m3 = ldv(vm_base + R + 48), P = ldv(&ctx->vr[2]), z = _mm_setzero_ps();
    const __m128 Px = _mm_shuffle_ps(P, P, 0), Py = _mm_shuffle_ps(P, P, 0x55); const NearK K = near_k(ctx);
    float best = rdf(rd32(rd32((uint32_t)ctx->gpr[2] - 0x7CEC) - 0x7FF0) + 0x28); int32_t bl = -1; __m128 bp = z;
    auto vert = [&](uint32_t i) -> __m128 {   /* position i through the matrix */
        const __m128 v = ldv(vm_base + (uint32_t)(pos + i * 16));
        return _mm_add_ps(_mm_add_ps(_mm_mul_ps(m2, _mm_shuffle_ps(v, v, 0xAA)), _mm_add_ps(_mm_mul_ps(m1, _mm_shuffle_ps(v, v, 0x55)), _mm_add_ps(_mm_mul_ps(m0, _mm_shuffle_ps(v, v, 0)), z))), m3);
    };
    for (uint32_t l = 0; l < nl; l++) {
        const int32_t a = (uint16_t)rd16(lists + l * 2), n = (int32_t)(uint16_t)rd16(lists + l * 2 + 2) - 1 - a;   /* n edges between n + 1 corners */
        if (n <= 0) continue;
        uint32_t e = edges + (uint32_t)a * 4; __m128 last = vert((uint16_t)rd16(e));
        for (int32_t i = 0; i < n; i += 4) {
            const int k = n - i < 4 ? n - i : 4; __m128 V[5]; V[0] = last;
            for (int j = 1; j <= 4; j++) V[j] = j <= k ? vert((uint16_t)rd16(e + (uint32_t)(i + j) * 4)) : V[j - 1];
            last = V[4];
            const __m128 l0 = _mm_unpacklo_ps(V[0], V[1]), l1 = _mm_unpacklo_ps(V[2], V[3]), h0 = _mm_unpacklo_ps(V[1], V[2]), h1 = _mm_unpacklo_ps(V[3], V[4]);
            const __m128 ax = _mm_movelh_ps(l0, l1), ay = _mm_movehl_ps(l1, l0), dx = _mm_sub_ps(_mm_movelh_ps(h0, h1), ax), dy = _mm_sub_ps(_mm_movehl_ps(h1, h0), ay);
            const __m128 t = near_t(K, dx, dy, _mm_sub_ps(Px, ax), _mm_sub_ps(Py, ay));
            const __m128 d = near_dist(K, _mm_sub_ps(Px, _mm_add_ps(_mm_mul_ps(dx, t), ax)), _mm_sub_ps(Py, _mm_add_ps(_mm_mul_ps(dy, t), ay)));
            int m = _mm_movemask_ps(_mm_cmplt_ps(d, _mm_set1_ps(best))) & ((1 << k) - 1);
            if (__builtin_expect(m == 0, 1)) continue;
            alignas(16) float ds[4], ts[4]; _mm_store_ps(ds, d); _mm_store_ps(ts, t);
            for (int j = 0; j < k; j++) if (ds[j] < best) { best = ds[j]; bl = (int32_t)l; bp = _mm_add_ps(_mm_mul_ps(noz(_mm_sub_ps(V[j + 1], V[j])), _mm_set1_ps(ts[j])), V[j]); }
        }
    }
    stv((uint32_t)ctx->gpr[7], bp); vm_write32((uint32_t)ctx->gpr[8], lists + (uint32_t)bl * 2);
}

/* ---- 00383F48: the point of the segment v3 -> v4 nearest to v2, in 3D (00385F48 is the same seen from above).
 * r9: the point, r10: where on the segment (0..1), word at r1 + 74: the distance; each may be 0 = not wanted.
 * ---- 000D12C0: the same along a line of points r3 (+0 the points, 16 bytes each, +4 how many): v2 = the nearest point
 * on any of its segments (0 if under 2 points). 8 ms per frame when a shockwave hits railings (2026-12-20 profile). */
PORT_LOCAL_NS {
struct Near3 { __m128 one, half; float eps; bool flat; };   /* flat: all four lanes of "one" alike (then 4 segments per step) */
inline Near3 near3_k(const ppu_context* ctx)
{
    const uint32_t q = rd32((uint32_t)ctx->gpr[2] - 0x7A00);
    Near3 K = { ldv(vm_base + (rd32(q - 0x7EF0) & ~15u)), ldv(vm_base + (rd32(q - 0x7EEC) & ~15u)), rdf(q - 0x7FF4), false };
    const __m128i o = _mm_castps_si128(K.one); K.flat = _mm_movemask_epi8(_mm_cmpeq_epi32(o, _mm_shuffle_epi32(o, 0))) == 0xFFFF; return K;
}
/* one segment, as the original: t (all lanes), the point, the distance (lane 0 sums, x then y then z) */
inline void near3(const Near3& K, __m128 P, __m128 A, __m128 B, __m128& t, __m128& C, float* dist)
{
    const __m128 z = _mm_setzero_ps(), D = _mm_sub_ps(B, A), E = _mm_sub_ps(P, A);
    const __m128 DD = _mm_add_ps(_mm_mul_ps(D, D), z), PD = _mm_add_ps(_mm_mul_ps(E, D), z);
    alignas(16) float a[4], b[4]; _mm_store_ps(a, DD); _mm_store_ps(b, PD);
    const float dd = (a[0] + a[1]) + a[2], pd = (b[0] + b[1]) + b[2];
    t = z;
    if (!(dd < K.eps)) {
        const __m128 v = _mm_set1_ps(dd), r = _mm_div_ps(_mm_set1_ps(1.0f), v), r2 = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(K.one, _mm_mul_ps(r, v)), r), r);
        t = _mm_max_ps(z, _mm_min_ps(K.one, _mm_add_ps(_mm_mul_ps(r2, _mm_set1_ps(pd)), z)));   /* in this order a NaN stays one */
    }
    C = _mm_add_ps(_mm_mul_ps(D, t), A);
    if (!dist) return;
    const __m128 Q = _mm_sub_ps(C, P), QQ = _mm_add_ps(_mm_mul_ps(Q, Q), z); _mm_store_ps(a, QQ);
    const float d = (a[0] + a[1]) + a[2], one = _mm_cvtss_f32(K.one), half = _mm_cvtss_f32(K.half);
    const float r = 1.0f / sqrtf(d), rr = r * r + 0.0f, rh = r * half + 0.0f, e = (one - d * rr) * rh + r;
    *dist = d > 1.17549435e-38f ? e * d + 0.0f : 0.0f;
}
inline void stvr(ppu_context* ctx, int n, __m128 v) { _mm_storeu_si128((__m128i*)&ctx->vr[n], _mm_shuffle_epi8(_mm_castps_si128(v), bsw())); }
}
static void n_383F48(ppu_context* ctx)
{
    const Near3 K = near3_k(ctx); const uint32_t od = rd32((uint32_t)ctx->gpr[1] + 0x74), op = (uint32_t)ctx->gpr[9], ot = (uint32_t)ctx->gpr[10];
    __m128 t, C; float dist = 0; near3(K, ldv(&ctx->vr[2]), ldv(&ctx->vr[3]), ldv(&ctx->vr[4]), t, C, od ? &dist : nullptr);
    if (ot) wf(ot, _mm_cvtss_f32(t));
    if (op) stv(op & ~15u, C);
    if (od) wf(od, dist);
}
static void n_0D12C0(ppu_context* ctx)
{
    const uint32_t L = (uint32_t)ctx->gpr[3], base = rd32(L); const int32_t n = (int32_t)rd32(L + 4);
    __m128 best_pt = _mm_setzero_ps();
    if (n > 1) {
        const Near3 K = near3_k(ctx); const __m128 P = ldv(&ctx->vr[2]);
        float best = rdf(rd32(rd32((uint32_t)ctx->gpr[2] - 0x7E68) - 0x7FB4) + 0x28);
        auto pt = [&](int32_t i) { return ldv(vm_base + ((base + ((uint32_t)i << 4)) & ~15u)); };
        int32_t bi = -1; float bt = 0;
        if (!K.flat) {   /* per segment, lanes of t may differ */
            __m128 A = pt(0);
            for (int32_t i = 1; i < n; i++) { const __m128 B = pt(i); __m128 t, C; float d; near3(K, P, A, B, t, C, &d); if (best > d) { best = d; best_pt = C; } A = B; }
        } else {
            const __m128 z = _mm_setzero_ps(), one = K.one, half = _mm_set1_ps(_mm_cvtss_f32(K.half)), eps = _mm_set1_ps(K.eps), fmin = _mm_set1_ps(1.17549435e-38f), uno = _mm_set1_ps(1.0f);
            const __m128 px = _mm_shuffle_ps(P, P, 0x00), py = _mm_shuffle_ps(P, P, 0x55), pz = _mm_shuffle_ps(P, P, 0xAA);
            __m128 last = pt(0);
            for (int32_t i = 1; i < n; i += 4) {
                const int k = n - i < 4 ? n - i : 4; __m128 V[5]; V[0] = last;
                for (int j = 1; j <= 4; j++) V[j] = j <= k ? pt(i + j - 1) : V[j - 1];
                last = V[4];
                __m128 a0 = V[0], a1 = V[1], a2 = V[2], a3 = V[3], b0 = V[1], b1 = V[2], b2 = V[3], b3 = V[4];
                _MM_TRANSPOSE4_PS(a0, a1, a2, a3); _MM_TRANSPOSE4_PS(b0, b1, b2, b3);   /* a0 = x of the 4 starts, a1 = y, a2 = z */
                const __m128 dx = _mm_sub_ps(b0, a0), dy = _mm_sub_ps(b1, a1), dz = _mm_sub_ps(b2, a2), ex = _mm_sub_ps(px, a0), ey = _mm_sub_ps(py, a1), ez = _mm_sub_ps(pz, a2);
                const __m128 dd = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(dx, dx), z), _mm_add_ps(_mm_mul_ps(dy, dy), z)), _mm_add_ps(_mm_mul_ps(dz, dz), z));
                const __m128 pd = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(ex, dx), z), _mm_add_ps(_mm_mul_ps(ey, dy), z)), _mm_add_ps(_mm_mul_ps(ez, dz), z));
                const __m128 r = _mm_div_ps(uno, dd), r2 = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(one, _mm_mul_ps(r, dd)), r), r);
                const __m128 t = _mm_andnot_ps(_mm_cmplt_ps(dd, eps), _mm_max_ps(z, _mm_min_ps(one, _mm_add_ps(_mm_mul_ps(r2, pd), z))));
                const __m128 qx = _mm_sub_ps(_mm_add_ps(_mm_mul_ps(dx, t), a0), px), qy = _mm_sub_ps(_mm_add_ps(_mm_mul_ps(dy, t), a1), py), qz = _mm_sub_ps(_mm_add_ps(_mm_mul_ps(dz, t), a2), pz);
                const __m128 d = _mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(qx, qx), z), _mm_add_ps(_mm_mul_ps(qy, qy), z)), _mm_add_ps(_mm_mul_ps(qz, qz), z));
                const __m128 rs = _mm_div_ps(uno, _mm_sqrt_ps(d)), rr = _mm_add_ps(_mm_mul_ps(rs, rs), z), rh = _mm_add_ps(_mm_mul_ps(rs, half), z);
                const __m128 e = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(one, _mm_mul_ps(d, rr)), rh), rs);
                const __m128 dist = _mm_and_ps(_mm_add_ps(_mm_mul_ps(e, d), z), _mm_cmpgt_ps(d, fmin));
                const int m = _mm_movemask_ps(_mm_cmplt_ps(dist, _mm_set1_ps(best))) & ((1 << k) - 1);
                if (__builtin_expect(m == 0, 1)) continue;
                alignas(16) float ds[4], ts[4]; _mm_store_ps(ds, dist); _mm_store_ps(ts, t);
                for (int j = 0; j < k; j++) if (best > ds[j]) { best = ds[j]; bi = i + j; bt = ts[j]; }
            }
            if (bi >= 0) { const __m128 A = pt(bi - 1); best_pt = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(pt(bi), A), _mm_set1_ps(bt)), A); }
        }
    }
    stvr(ctx, 2, best_pt);
}

void func_00369B30(ppu_context* ctx);
/* ---- 00369B30: which part of a solid's plane tree r3 lies within a sphere: copies the nodes whose planes cut it to another tree.
 * r4: +0 the other tree (+8 nodes, +C count, +14 room), +4 end of r3's nodes, +10 sphere, +20 matrix of the solid; r5 node. Returns 0 or 1 = wholly in
 * front or behind, 2 = nodes written (or 1: no room). The planes are the original's: rotated, moved, made unit length with one refining step. */
PORT_LOCAL_NS {
struct Carve { __m128 m[4], c, one, half; float r, eps, leaf; uint32_t planes, nodes, end, out; };
int carve(const Carve& K, uint32_t nd)
{
    for (;;) {
        const uint32_t idx = (uint16_t)rd16(nd); const __m128 p = ldv(vm_base + ((K.planes + idx * 16) & ~15u));
        const __m128 n = _mm_add_ps(_mm_add_ps(_mm_mul_ps(K.m[0], _mm_shuffle_ps(p, p, 0x00)), _mm_mul_ps(K.m[1], _mm_shuffle_ps(p, p, 0x55))), _mm_mul_ps(K.m[2], _mm_shuffle_ps(p, p, 0xAA)));
        const __m128 tn = _mm_mul_ps(K.m[3], n); const auto sum3 = [](__m128 v) { return _mm_add_ss(_mm_add_ss(v, _mm_shuffle_ps(v, v, 0x55)), _mm_shuffle_ps(v, v, 0xAA)); };
        const float d = _mm_cvtss_f32(_mm_add_ss(_mm_shuffle_ps(p, p, 0xFF), sum3(tn))), ll = _mm_cvtss_f32(sum3(_mm_mul_ps(n, n)));
        __m128 u = n; float ud = d;
        if (!(std::fabs(ll) < K.eps)) {
            const float s = 1.0f / _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(ll))); alignas(16) float one[4], half[4]; _mm_store_ps(one, K.one); _mm_store_ps(half, K.half);
            const float q = s * s; float f[4]; for (int i = 0; i < 4; i++) f[i] = (one[i] - ll * q) * (s * half[i]) + s;
            u = _mm_mul_ps(n, _mm_loadu_ps(f)); ud = d * f[3];
        }
        const float dist = _mm_cvtss_f32(sum3(_mm_mul_ps(u, K.c))) - ud; int next;
        if (dist > K.r) next = rd16(nd + 4);
        else if (0.0f - K.r > dist) next = rd16(nd + 2);
        else {   /* the plane cuts the sphere: both sides */
            const auto node = [&](int i) -> uint32_t { if (i < 0) return 0; const uint32_t q = K.nodes + (uint32_t)i * 6; return q < K.end ? q : 0; };
            const uint32_t back = node(rd16(nd + 2)); int rb = 0; uint32_t cb = 0; if (back) { rb = carve(K, back); cb = rd32(K.out + 0xC); }
            const uint32_t front = node(rd16(nd + 4)); const int rf = front ? carve(K, front) : 1;
            if (rf == rb && rb != 2) return rb;
            const int32_t cnt = (int32_t)rd32(K.out + 0xC); if (!(cnt < (int32_t)rd32(K.out + 0x14))) return 1;
            const uint32_t w = rd32(K.out + 8) + (uint32_t)cnt * 6; vm_write32(K.out + 0xC, (uint32_t)(cnt + 1)); vm_write16(w, (uint16_t)idx);
            vm_write16(w + 2, (uint16_t)(rb == 1 ? 1 : rb == 2 ? (int)cb - 1 : -1)); vm_write16(w + 4, (uint16_t)(rf == 1 ? -1 : rf == 2 ? cnt - 1 : 0)); return 2;
        }
        const uint32_t q = K.nodes + (uint32_t)next * 6; if (next < 0 || !(K.end > q) || !q) return dist > K.leaf ? 1 : 0;
        nd = q;
    }
}
}
static void n_369B30(ppu_context* ctx)
{
    const uint32_t T = (uint32_t)ctx->gpr[3], A = (uint32_t)ctx->gpr[4], g = rd32((uint32_t)ctx->gpr[2] - 0x7AA0), M = A + 0x20; Carve K;
    for (int i = 0; i < 4; i++) K.m[i] = ldv(vm_base + ((M + 16 * i) & ~15u));
    K.c = ldv(vm_base + ((A + 0x10) & ~15u)); K.r = _mm_cvtss_f32(_mm_shuffle_ps(K.c, K.c, 0xFF)); K.one = ldv(vm_base + (rd32(g - 0x7F64) & ~15u)); K.half = ldv(vm_base + (rd32(g - 0x7F60) & ~15u));
    K.eps = rdf(g - 0x7FA0); K.leaf = rdf(g - 0x7FEC); K.planes = rd32(T); K.nodes = rd32(T + 8); K.end = rd32(A + 4); K.out = rd32(A);
    ctx->gpr[3] = (uint64_t)(int64_t)carve(K, (uint32_t)ctx->gpr[5]);
}


/* ---- 0035F460: contacts between two physics objects (called for every pair of objects whose boxes touch; explosions make many).
 * r3 world, r4 wanted, r5 and r6 the objects, r7 the pair. An object: +20 sphere, +80 its parts, +A8 owner, +B8 +BC what it is and what it hits.
 * A part: +80 sphere, +94 next, +9C body, +A0 material (+60 what it is, +64 bits 3F0000 = always tested), +A4 +A8 stamps, +AE has a shape of its own.
 * The original goes through the parts of the larger object (often hundreds) with filters first and distance after, and for the near ones through the parts of the
 * smaller one, where it also asks both owners before it looks at the distance. Here both lists are collected once, eight spheres are tested at a time, and only
 * what is near (or always tested) goes on to the filters, in the same order as before. */
extern "C" { extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*); void ps3_indirect_call(ppu_context* ctx); }
void func_0035F460(ppu_context*); void func_00362588(ppu_context*); void func_00368CD8(ppu_context*); void func_003688E8(ppu_context*); void func_00362820(ppu_context*); void func_004A7BA0(ppu_context*);
void func_0035AAB0(ppu_context*); void func_0035A298(ppu_context*); void func_0035C618(ppu_context*); void func_0035CD98(ppu_context*); void func_0035CEF0(ppu_context*); void func_0035EE70(ppu_context*); void func_0035EE70_nat(ppu_context*); void func_0035A788(ppu_context*);
int g_pair_eager, g_pair_verify; unsigned g_pair_stale;   /* the offline test: take the scratch block at once like the original; look for parts that changed under the list */
PORT_LOCAL_NS {
struct Parts { static constexpr int MAX = 4096; alignas(32) float x[MAX + 8], y[MAX + 8], z[MAX + 8], r[MAX + 8]; alignas(32) uint32_t f[MAX + 8]; uint32_t p[MAX + 8], m[MAX + 8]; int n; bool flags; };
struct PairHit { uint32_t a, b, k; };
inline void drain(ppu_context* c) { while (g_trampoline_fn) { void (*t)(void*) = g_trampoline_fn; g_trampoline_fn = nullptr; t(c); } }
uint64_t s_tal[256][2];   /* offline test: time and calls per place of 0035F460 */
inline void pcall(ppu_context* c, void (*f)(ppu_context*), uint32_t lr) { c->lr = lr; if (__builtin_expect(g_nat_replay, 0)) { const uint64_t t = __rdtsc(); f(c); drain(c); auto& x = s_tal[lr >> 2 & 255]; x[0] += __rdtsc() - t; x[1]++; return; } f(c); drain(c); }
inline uint32_t pfilt(uint32_t r3, uint32_t r4, uint32_t r5, uint32_t r6)   /* 0035A230 */
{ const uint32_t x = r5 & r4, y = r3 & r6; return ((x & 15) && (y & 15) ? 1u : 0u) | ((x & ~15u) && (y & 15) ? 2u : 0u) | ((y & ~15u) && (x & 15) ? 4u : 0u); }
inline uint32_t pslot(uint32_t owner, uint32_t slot) { return rd32(rd32(owner) + slot); }
inline uint32_t pvcall(ppu_context* c, uint32_t owner, uint32_t slot, uint32_t r4, uint32_t r5, uint32_t r6)
{ const uint32_t d = pslot(owner, slot); c->gpr[3] = owner; c->gpr[4] = r4; c->gpr[5] = r5; c->gpr[6] = r6; vm_write64((uint32_t)c->gpr[1] + 0x28, c->gpr[2]); c->ctr = rd32(d); c->gpr[2] = rd32(d + 4); ps3_indirect_call(c); drain(c); c->gpr[2] = PGM(0x0078BFC0ULL); return (uint32_t)c->gpr[3]; }
bool parts_get(Parts& S, uint32_t b)
{
    int n = 0; uint32_t prev = b;
    while (b) {
        if (n == Parts::MAX) return false;
        _mm_prefetch((const char*)vm_base + (uint32_t)(b + 6 * (b - prev) + 0x80), _MM_HINT_T0); prev = b;
        const uint32_t s = (b + 0x80) & ~15u; const uint32_t v[4] = { rd32(s), rd32(s + 4), rd32(s + 8), rd32(s + 12) };
        memcpy(&S.x[n], &v[0], 4); memcpy(&S.y[n], &v[1], 4); memcpy(&S.z[n], &v[2], 4); memcpy(&S.r[n], &v[3], 4);
        S.p[n] = b; S.m[n] = rd32(b + 0xA0); n++; b = rd32(b + 0x94);
    }
    S.n = n; S.flags = false; return true;
}
void parts_flags(Parts& S)
{
    for (int i = 0; i < S.n; i++) { if (i + 8 < S.n) _mm_prefetch((const char*)vm_base + (uint32_t)(S.m[i + 8] + 0x64), _MM_HINT_T0); S.f[i] = (rd32(S.m[i] + 0x64) & 0x3F0000u) ? ~0u : 0u; }
    S.flags = true;
}
void parts_check(const Parts& S, int from)   /* tests only: is the list still what is in memory? */
{
    for (int i = from; i < S.n; i++) { const uint32_t b = S.p[i], s = (b + 0x80) & ~15u; const uint32_t v[4] = { rd32(s), rd32(s + 4), rd32(s + 8), rd32(s + 12) };
        if (memcmp(&S.x[i], &v[0], 4) || memcmp(&S.y[i], &v[1], 4) || memcmp(&S.z[i], &v[2], 4) || memcmp(&S.r[i], &v[3], 4) || S.m[i] != rd32(b + 0xA0) || rd32(b + 0x94) != (i + 1 < S.n ? S.p[i + 1] : 0) || (S.flags && (S.f[i] != 0) != ((rd32(S.m[i] + 0x64) & 0x3F0000u) != 0))) g_pair_stale++; }
}
thread_local Parts* t_parts;   /* [0] the larger object's, [1] the smaller one's */
constexpr uint32_t kSay1 = PGM(0x474030), kSayOwn = PGM(0x2ADEC0);   /* the owners' "may these touch" (slot DC): always yes; and one that only reads memory. Any other: the original does the pair */
inline void sphere(uint32_t ea, float o[4]) { const uint32_t s = ea & ~15u; const uint32_t v[4] = { rd32(s), rd32(s + 4), rd32(s + 8), rd32(s + 12) }; memcpy(o, v, 16); }
/* which of the eight parts from i on are near the sphere (*near8), and which go on at all */
inline unsigned parts_near(Parts& Q, int i, const float* s, bool all, unsigned* near8)
{
    const __m256 dx = _mm256_sub_ps(_mm256_load_ps(Q.x + i), _mm256_set1_ps(s[0])), dy = _mm256_sub_ps(_mm256_load_ps(Q.y + i), _mm256_set1_ps(s[1])), dz = _mm256_sub_ps(_mm256_load_ps(Q.z + i), _mm256_set1_ps(s[2])), rr = _mm256_add_ps(_mm256_load_ps(Q.r + i), _mm256_set1_ps(s[3]));
    const __m256 dd = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(dx, dx), _mm256_mul_ps(dy, dy)), _mm256_mul_ps(dz, dz));
    const unsigned lanes = Q.n - i >= 8 ? 255u : (1u << (Q.n - i)) - 1; *near8 = (unsigned)_mm256_movemask_ps(_mm256_cmp_ps(_mm256_mul_ps(rr, rr), dd, _CMP_GT_OQ));
    return (all ? 255u : *near8 | (unsigned)_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_load_si256((const __m256i*)(Q.f + i))))) & lanes;
}
/* everything between the objects' filter and the end. O: the object with the larger radius, I: the other. dry: only list what would be hit.
 * false: an object with too many parts, nothing done */
bool pair_parts(ppu_context* ctx, uint32_t world, uint32_t O, uint32_t I, uint32_t pair, bool dry, std::vector<PairHit>* log)
{
    if (!t_parts) t_parts = (Parts*)_mm_malloc(2 * sizeof(Parts), 64);
    Parts &P = t_parts[0], &Q = t_parts[1]; if (!parts_get(P, rd32(O + 0x80))) return false;
    const uint32_t F = (uint32_t)ctx->gpr[1], glob = rd32((uint32_t)ctx->gpr[2] - 0x7AEC), ownO = rd32(O + 0xA8), ownI = rd32(I + 0xA8);
    const bool askO = rd32(pslot(ownO, 0xDC)) != kSay1, askI = rd32(pslot(ownI, 0xDC)) != kSay1; bool have = false, scratch = false;
    if (!dry) { vm_write32(F + 0x90, pair); vm_write32(F + 0x9C, 0); vm_write32(F + 0x94, 0); vm_write32(F + 0x98, 0); }
    auto take = [&] {   /* the work block, for the part with the most corners */
        int32_t n = 0; for (uint32_t a = rd32(O + 0x80); a; a = rd32(a + 0x94)) { const int32_t v = (int32_t)rd32(rd32(a + 0xA0) + 0x48); if (n < v) n = v; }
        n = n + 1 > 0x2AA9 ? 0x2AAA : n + 1; scratch = true;
        ctx->gpr[3] = rd32(glob - 0x8000); pcall(ctx, func_00362588, PGM(0x0035F5BC)); ctx->gpr[4] = (uint64_t)(int64_t)n; ctx->gpr[3] = ctx->gpr[1] + 0xB0; pcall(ctx, func_00368CD8, PGM(0x0035F5CC)); };
    if (g_pair_eager && !dry) take();
    parts_flags(P); const uint32_t I_hits = rd32(I + 0xBC), I_is = rd32(I + 0xB8); float si[4]; sphere(I + 0x20, si);
    for (int pi = 0; pi < P.n; pi += 8) {
        unsigned pn, more = parts_near(P, pi, si, false, &pn);
        while (more) {
            const unsigned pj = _tzcnt_u32(more); more &= more - 1; const uint32_t a = P.p[pi + pj], ma = P.m[pi + pj]; const bool af = P.f[pi + pj] != 0;
            const uint32_t a_is = rd32(ma + 0x60), a_hits = rd32(rd32(rd32(a + 0x9C) + 0x14) + 0x14C); if (!pfilt(I_is, I_hits, a_is, a_hits)) continue;
            if (!have) { if (!parts_get(Q, rd32(I + 0x80))) { if (!pi && !scratch) return false; fprintf(stderr, "[NATIVE] 35F460: too many parts\n"); break; } parts_flags(Q); have = true; }
            if (!dry) vm_write32(F + 0x70, 0);
            int64_t shape = -1; float sa[4]; sphere(a + 0x80, sa); bool redo = false;
            for (int i = 0; i < Q.n; i += 8) {
                unsigned near8, todo = parts_near(Q, i, sa, af, &near8);
                while (todo) {
                    const unsigned j = _tzcnt_u32(todo); todo &= todo - 1; const uint32_t b = Q.p[i + j], mb = Q.m[i + j]; const bool touch = near8 >> j & 1;
                    uint32_t k = pfilt(rd32(mb + 0x60), rd32(rd32(rd32(b + 0x9C) + 0x14) + 0x14C), a_is, a_hits); if (!k) continue;
                    if (askI) k &= pvcall(ctx, ownI, 0xDC, b, a, 0);
                    if (askO && k) k &= pvcall(ctx, ownO, 0xDC, a, b, 0);
                    if (!k) continue;
                    if (dry) { log->push_back({ a, b, k | (touch ? 0x100u : 0u) }); continue; }
                    if (shape == -1) {
                        if (!scratch) take();
                        ctx->gpr[3] = world; ctx->gpr[4] = I; ctx->gpr[5] = O; ctx->gpr[6] = a; ctx->gpr[7] = ma; ctx->gpr[8] = ctx->gpr[1] + 0xB0; ctx->gpr[9] = ctx->gpr[1] + 0x70; pcall(ctx, func_0035AAB0, PGM(0x0035F95C));
                        shape = (int64_t)ctx->gpr[3]; if (shape != 2) continue;
                    }
                    ctx->gpr[4] = (uint64_t)(int64_t)(int32_t)k; ctx->gpr[3] = ctx->gpr[1] + 0x90; pcall(ctx, func_0035A298, PGM(0x0035F798)); const uint32_t slot = (uint32_t)ctx->gpr[3]; bool moved = false;
                    if (rd32(b + 0xA8) != rd32(b + 0xA4) || rd32(a + 0xA8) != rd32(a + 0xA4)) {
                        if (rd32(mb + 0x64) & 0x3F0000u) { ctx->gpr[3] = world; ctx->gpr[4] = b; ctx->gpr[5] = a; ctx->gpr[6] = slot; pcall(ctx, func_0035C618, PGM(0x0035F9AC)); moved = true; }
                        if (rd32(ma + 0x64) & 0x3F0000u) { ctx->gpr[3] = world; ctx->gpr[4] = a; ctx->gpr[5] = b; ctx->gpr[6] = slot; pcall(ctx, func_0035C618, PGM(0x0035F9D4)); moved = true; }
                    }
                    if (touch && rd32(slot) == rd32(F + 0x9C)) {
                        const uint8_t aown = vm_base[a + 0xAE], bown = vm_base[b + 0xAE]; ctx->gpr[3] = world;
                        if (aown && bown) { ctx->gpr[4] = b; ctx->gpr[5] = a; ctx->gpr[6] = slot; pcall(ctx, func_0035CD98, PGM(0x0035FA7C)); }
                        else if (aown) { ctx->gpr[4] = a; ctx->gpr[5] = b; ctx->gpr[6] = 0; ctx->gpr[7] = slot; pcall(ctx, func_0035CEF0, PGM(0x0035FAF0)); }
                        else if (!bown) { ctx->gpr[4] = b; ctx->gpr[5] = a; ctx->gpr[6] = rd32(F + 0x70); ctx->gpr[7] = slot; pcall(ctx, func_0035EE70_nat, PGM(0x0035FAD4)); }
                        else {   /* is part a the whole object? then what 35AAB0 found counts */
                            float so[4], s2[4]; sphere(O + 0x20, so); sphere(a + 0x80, s2); const float eps = rdf(glob - 0x7F50), x = so[0] - s2[0], y = so[1] - s2[1], z = so[2] - s2[2], dist = x * x + y * y + z * z, dr = std::fabs(s2[3] - so[3]);
                            ctx->gpr[6] = dist > eps || dr > eps ? 0 : rd32(F + 0x70); ctx->gpr[4] = b; ctx->gpr[5] = a; ctx->gpr[7] = slot; pcall(ctx, func_0035CEF0, PGM(0x0035FA58));
                        }
                    }
                    ctx->gpr[3] = ctx->gpr[1] + 0x90; ctx->gpr[4] = slot; ctx->gpr[5] = b; ctx->gpr[6] = a; pcall(ctx, func_0035A788, PGM(0x0035F800));
                    if (__builtin_expect(g_pair_verify, 0)) { parts_check(Q, i + (int)j); parts_check(P, pi + (int)pj); }
                    if (moved) { redo = true; parts_get(Q, rd32(b + 0x94)); parts_flags(Q); sphere(a + 0x80, sa); i = -8; todo = 0; }   /* 35C618 may look at more than contacts: list the rest again */
                }
            }
            if (redo) { have = false; parts_get(P, rd32(a + 0x94)); parts_flags(P); sphere(I + 0x20, si); pi = -8; more = 0; }
        }
    }
    if (dry) return true;
    if (scratch) { ctx->gpr[3] = ctx->gpr[1] + 0xB0; pcall(ctx, func_003688E8, PGM(0x0035F80C)); ctx->gpr[3] = rd32(glob - 0x8000); pcall(ctx, func_00362820, PGM(0x0035F818)); }
    if (rd32(F + 0x94)) { ctx->gpr[3] = ctx->gpr[1] + 0x94; pcall(ctx, func_004A7BA0, PGM(0x0035F824)); }
    return true;
}
struct PairArgs { uint32_t world, O, I, pair; uint8_t want; bool plain, meet; };
inline PairArgs pair_args(const ppu_context* c)
{
    const uint32_t x = (uint32_t)c->gpr[5], y = (uint32_t)c->gpr[6]; const bool g = rdf(((x + 0x20) & ~15u) + 12) > rdf(((y + 0x20) & ~15u) + 12);
    PairArgs p = { (uint32_t)c->gpr[3], g ? x : y, g ? y : x, (uint32_t)c->gpr[7], (uint8_t)c->gpr[4], true, false };
    for (uint32_t o : { x, y }) { const uint32_t t = rd32(pslot(rd32(o + 0xA8), 0xDC)); if (t != kSay1 && t != kSayOwn) p.plain = false; }
    p.meet = p.want && pfilt(rd32(p.I + 0xB8), rd32(p.I + 0xBC), rd32(p.O + 0xB8), rd32(p.O + 0xBC)); return p;
}
}
static void n_35F460(ppu_context* ctx)
{
    const PairArgs p = pair_args(ctx); if (p.meet && !p.plain) { func_0035F460(ctx); drain(ctx); return; }
    const uint64_t sp = ctx->gpr[1], lr = ctx->lr, r3 = ctx->gpr[3], r4 = ctx->gpr[4], r5 = ctx->gpr[5], r6 = ctx->gpr[6], r7 = ctx->gpr[7];
    vm_write64((uint32_t)(sp - 0x190), sp); vm_write64((uint32_t)(sp + 0x10), lr); ctx->gpr[1] = sp - 0x190;
    if (p.meet && !pair_parts(ctx, p.world, p.O, p.I, p.pair, false, nullptr)) { ctx->gpr[1] = sp; ctx->lr = lr; ctx->gpr[3] = r3; ctx->gpr[4] = r4; ctx->gpr[5] = r5; ctx->gpr[6] = r6; ctx->gpr[7] = r7; func_0035F460(ctx); drain(ctx); return; }
    for (int k = 0; k < 2; k++) { const uint32_t own = rd32((k ? p.O : p.I) + 0xA8); if (rd32(pslot(own, 0xC0)) != PGM(0x27B648)) pvcall(ctx, own, 0xC0, p.want, k ? p.I : p.O, p.pair); }   /* tell the owners; 27B648 does nothing */
    ctx->gpr[1] = sp; ctx->lr = lr;
}
/* MAIN_NATIVE=2: a pair cannot be done twice in the game (contacts would double), so the new search only lists what it would hit, then the
 * original does the pair and says what it hits (pair_log, put into its code by zone_hooks.py). Per part a the first entry may be missing there: 35AAB0 said no. */
static thread_local std::vector<PairHit>* t_plog;
extern "C" void pair_log(ppu_context* ctx) { if (t_plog) t_plog->push_back({ (uint32_t)ctx->gpr[27], (uint32_t)ctx->gpr[31], (uint32_t)ctx->gpr[4] | ((uint32_t)ctx->gpr[20] ? 0x100u : 0u) }); }
static bool pair_both(ppu_context* ctx)
{
    static std::atomic<unsigned> n, bad, hits; static thread_local std::vector<PairHit> w, g; w.clear(); g.clear(); const PairArgs p = pair_args(ctx); bool listed = true;
    if (p.meet && p.plain) { alignas(16) ppu_context c = *ctx; c.gpr[1] -= 0x190; listed = pair_parts(&c, p.world, p.O, p.I, p.pair, true, &g); } else listed = !p.meet;
    t_plog = &w; func_0035F460(ctx); drain(ctx); t_plog = nullptr; if (!listed) return true;
    size_t j = 0; bool ok = true; for (size_t i = 0; i < g.size(); i++) { if (j < w.size() && w[j].a == g[i].a && w[j].b == g[i].b && w[j].k == g[i].k) { j++; continue; } if (i && g[i - 1].a == g[i].a) { ok = false; break; } } ok = ok && j == w.size();
    hits += (unsigned)w.size(); const unsigned c = ++n; if (!ok) { const unsigned b = ++bad; if (b <= 20) fprintf(stderr, "[NATIVE] 35F460 call %u differs: %zu hits, %zu found (objects %08X %08X)\n", c, w.size(), g.size(), p.O, p.I); }
    if (c % 10000 == 0) fprintf(stderr, "[NATIVE] 35F460: %u pairs compared, %u part hits, %u differ\n", c, hits.load(), bad.load()); return ok;
}
static void both_369B30(ppu_context* ctx)   /* original, then the new one from the same count: same answer, same nodes */
{
    static std::atomic<unsigned> n, bad; static thread_local bool in; if (in) { func_00369B30(ctx); return; }
    alignas(16) ppu_context c = *ctx; const uint32_t o = rd32((uint32_t)c.gpr[4]), nd = rd32(o + 8), k0 = rd32(o + 0xC); in = true; func_00369B30(ctx); drain(ctx); in = false;
    const uint32_t k1 = rd32(o + 0xC); static thread_local std::vector<uint8_t> was; was.assign(vm_base + nd + k0 * 6, vm_base + nd + k1 * 6); vm_write32(o + 0xC, k0); n_369B30(&c); const unsigned i = ++n;
    if (c.gpr[3] != ctx->gpr[3] || rd32(o + 0xC) != k1 || (!was.empty() && memcmp(was.data(), vm_base + nd + k0 * 6, was.size()))) { const unsigned b = ++bad; if (b <= 20) fprintf(stderr, "[NATIVE] 369B30 call %u differs: %u/%u, %u/%u nodes\n", i, (uint32_t)ctx->gpr[3], (uint32_t)c.gpr[3], k1 - k0, rd32(o + 0xC) - k0);  vm_write32(o + 0xC, k1); if (!was.empty()) memcpy(vm_base + nd + k0 * 6, was.data(), was.size()); }
    if (i % 10000 == 0) fprintf(stderr, "[NATIVE] 369B30: %u calls compared, %u differ\n", i, bad.load());
}
extern "C" int pair_both_test(ppu_context* ctx) { return pair_both(ctx); }
void pair_tally(double us, double calls)   /* prints and clears */
{
    static const struct { uint32_t lr; const char* n; } K[] = { { PGM(0x35F5BC), "scratch begin" }, { PGM(0x35F5CC), "scratch block" }, { PGM(0x35F95C), "35AAB0 part against object" }, { PGM(0x35F798), "35A298" }, { PGM(0x35F9AC), "35C618 b" }, { PGM(0x35F9D4), "35C618 a" }, { PGM(0x35FA7C), "35CD98" }, { PGM(0x35FAF0), "35CEF0 a" }, { PGM(0x35FA58), "35CEF0 b" }, { PGM(0x35FAD4), "35EE70 mesh" }, { PGM(0x35F800), "35A788" }, { PGM(0x35F80C), "scratch free" }, { PGM(0x35F818), "scratch end" }, { PGM(0x35F824), "4A7BA0" } };
    for (auto& k : K) { auto& x = s_tal[k.lr >> 2 & 255]; if (x[1]) fprintf(stderr, "[TALLY]   %-28s %6.2f a call of 35F460, %7.3f us each, %6.2f us a call\n", k.n, x[1] / calls, x[0] * us / x[1], x[0] * us / calls); }
    memset(s_tal, 0, sizeof s_tal);
}

extern "C" extern PPU_THREAD_LOCAL ppu_context* g_active_ctx;   /* ppu_loader.cpp */
#include "main_phys.h"
#include "main_load.h"
#include "main_heap.h"
#include "main_tree.h"
#include "main_jump.h"
#include "main_shock.h"
#include "main_fx.h"
#include "main_debris.h"
#include "main_draw.h"
#include "main_trail.h"
#include "main_scene.h"
#include "main_list.h"
#include "main_anim.h"
#include "main_script.h"
#include "main_walk.h"
#include "main_char.h"
extern "C" { extern volatile int g_lab_far; }
#include "main_char2.h"
#include "main_world.h"
#include "main_world2.h"
#include "main_r17.h"
#include "main_r17b.h"
#include "main_sound.h"
#include "main_fade.h"
#include "main_cmds.h"
#include "main_map.h"
#include "main_tv.h"
#include "main_blocks.h"

void func_00284BC8(ppu_context* ctx); void func_00369698(ppu_context* ctx); void func_00026970(ppu_context* ctx); void func_00369118(ppu_context* ctx); void func_00385F48(ppu_context* ctx); void func_001E1B78(ppu_context* ctx); void func_00383F48(ppu_context* ctx); void func_000D12C0(ppu_context* ctx);
static const NatEntry kNat[] = { { PGM(0x369118), func_00369118, n_369118, NAT_R3 }, { PGM(0x385F48), func_00385F48, n_385F48, 0 }, { PGM(0x1E1B78), func_001E1B78, n_1E1B78, 0 },
                                  { PGM(0x383F48), func_00383F48, n_383F48, 0 }, { PGM(0x0D12C0), func_000D12C0, n_0D12C0, NAT_V2 }, { PGM(0x35F460), func_0035F460, n_35F460, 0 }, { PGM(0x369B30), func_00369B30, n_369B30, NAT_R3 },
                                  { PGM(0x0CF3C0), func_000CF3C0, n_0CF3C0, 0 }, { PGM(0x372EF0), func_00372EF0, n_372EF0, NAT_R3 }, { PGM(0x487530), func_00487530, n_487530, NAT_R3 }, { PGM(0x35C4D0), func_0035C4D0, n_35C4D0, 0 }, { PGM(0x35E5D8), func_0035E5D8, n_35E5D8, NAT_R3 }, { PGM(0x35DBC0), func_0035DBC0, n_35DBC0, 0 }, { PGM(0x0CEF88), func_000CEF88, n_0CEF88, 0 },
                                  { PGM(0x1E4408), func_001E4408, n_1E4408, 0 }, { PGM(0x0A2800), func_000A2800, n_0A2800, 0 }, { PGM(0x38D220), func_0038D220, n_38D220, NAT_R3 },
                                  { PGM(0x389200), func_00389200, n_389200, 0 }, { PGM(0x1C0C00), func_001C0C00, n_1C0C00, 0 }, { PGM(0x1C1D18), func_001C1D18, n_1C1D18, NAT_V2 }, { PGM(0x1C1EF8), func_001C1EF8, n_1C1EF8, NAT_V2 }, { PGM(0x1C46C8), func_001C46C8, n_1C46C8, NAT_R3 }, { PGM(0x1C66B8), func_001C66B8, n_1C66B8, NAT_R3 }, { PGM(0x1C5E30), func_001C5E30, n_1C5E30, 0 }, { PGM(0x1B7070), func_001B7070, n_1B7070, 0 },
                                  { PGM(0x0D9BE0), func_000D9BE0, n_0D9BE0, NAT_F1 }, { PGM(0x0DA6D8), func_000DA6D8, n_0DA6D8, 0 },
                                  { PGM(0x2CF5C8), func_002CF5C8, n_2CF5C8, NAT_R3 }, { PGM(0x2235C0), func_002235C0, n_2235C0, NAT_R3 }, { PGM(0x222D30), func_00222D30, n_222D30, NAT_R3 }, { PGM(0x2601F8), func_002601F8, n_2601F8, 0 },
                                  { PGM(0x21FB90), func_0021FB90, n_21FB90, 0 }, { PGM(0x21F4B8), func_0021F4B8, n_21F4B8, NAT_R3 }, { PGM(0x2223C8), func_002223C8, n_2223C8, 0 }, { PGM(0x21EB68), func_0021EB68, n_21EB68, 0 }, { PGM(0x21E880), func_0021E880, n_21E880, NAT_R3 }, { PGM(0x22D2D0), func_0022D2D0, n_22D2D0, NAT_R3 }, { PGM(0x22CED8), func_0022CED8, n_22CED8, 0 }, { PGM(0x22E680), func_0022E680, n_22E680, NAT_R3 },
                                  { PGM(0x35B480), func_0035B480, n_35B480, NAT_R3 }, { PGM(0x204138), func_00204138, n_204138, 0 }, { PGM(0x2078F8), func_002078F8, n_2078F8, 0 }, { PGM(0x207D10), func_00207D10, n_207D10, 0 }, { PGM(0x35EE70), func_0035EE70, n_35EE70, 0 }, { PGM(0x3E0400), func_003E0400, n_3E0400, 0 },
                                  { PGM(0x114F60), func_00114F60, n_114F60, NAT_R3 }, { PGM(0x14C6F0), func_0014C6F0, n_14C6F0, 0 }, { PGM(0x0B0880), func_000B0880, n_0B0880, 0 },
                                  { PGM(0x2AF2F8), func_002AF2F8, n_2AF2F8, 0 }, { PGM(0x3305E0), func_003305E0, n_3305E0, 0 }, { PGM(0x2BA8B0), func_002BA8B0, n_2BA8B0, 0 }, { PGM(0x41AA70), func_0041AA70, n_41AA70, 0 },
                                  { PGM(0x41AF30), func_0041AF30, n_41AF30, 0 }, { PGM(0x41AE60), func_0041AE60, n_41AE60, 0 }, { PGM(0x41AD20), func_0041AD20, n_41AD20, 0 }, { PGM(0x41AC80), func_0041AC80, n_41AC80, 0 }, { PGM(0x41B180), func_0041B180, n_41B180, 0 }, { PGM(0x41B030), func_0041B030, n_41B030, 0 }, { PGM(0x41A950), func_0041A950, n_41A950, 0 }, { PGM(0x25CD40), func_0025CD40, n_25CD40, 0 }, { PGM(0x25BB90), func_0025BB90, n_25BB90, 0 }, { PGM(0x25B920), func_0025B920, n_25B920, 0 }, { PGM(0x25CF00), func_0025CF00, n_25CF00, 0 }, { PGM(0x25B9C8), func_0025B9C8, n_25B9C8, 0 }, { PGM(0x323E40), func_00323E40, n_323E40, 0 }, { PGM(0x258278), func_00258278, n_258278, 0 }, { PGM(0x31E090), func_0031E090, n_31E090, 0 }, { PGM(0x260C10), func_00260C10, n_260C10, 0 }, { PGM(0x25E418), func_0025E418, n_25E418, 0 },
                                  { PGM(0x14D858), func_0014D858, n_14D858, 0 }, { PGM(0x253028), func_00253028, n_253028, 0 }, { PGM(0x0C95C8), func_000C95C8, n_0C95C8, 0 }, { PGM(0x0CB050), func_000CB050, n_0CB050, 0 }, { PGM(0x0C7C90), func_000C7C90, n_0C7C90, 0 }, { PGM(0x261910), func_00261910, n_261910, 0 }, { PGM(0x169F90), func_00169F90, n_169F90, 0 }, { PGM(0x44A5A8), func_0044A5A8, n_44A5A8, 0 }, { PGM(0x337030), func_00337030, n_337030, 1 },
                                  { PGM(0x299AF8), func_00299AF8, n_299AF8, 0 }, { PGM(0x29B460), func_0029B460, n_29B460, 0 }, { PGM(0x447DAC), func_00447DAC, n_447DAC, 1 },
                                  { PGM(0x026970), func_00026970, n_026970, NAT_R3 },
                                  { PGM(0x355188), func_00355188, n_355188, 8 }, { PGM(0x355280), func_00355280, n_355280, 8 }, { PGM(0x353A80), func_00353A80, n_353A80, 8 },
                                  { PGM(0x355B10), func_00355B10, n_355B10, 0 }, { PGM(0x3582E0), func_003582E0, n_3582E0, 8 }, { PGM(0x3814A0), func_003814A0, n_3814A0, 0 },
                                  { PGM(0x202D00), func_00202D00, n_202D00, 0 }, { PGM(0x202E98), func_00202E98, n_202E98, 0 }, { PGM(0x354D88), func_00354D88, n_354D88, 0 },
                                  { PGM(0x114250), func_00114250, n_114250, 0 }, { PGM(0x0285A0), func_000285A0, n_0285A0, 1 }, { PGM(0x4BBFA8), func_004BBFA8, n_4BBFA8, 1 },
                                  { PGM(0x4D1288), func_004D1288, n_4D1288, 1 }, { PGM(0x497638), func_00497638, n_497638, 1 },
                                  { PGM(0x280E28), func_00280E28, n_280E28, 1 }, { PGM(0x3546A0), func_003546A0, n_3546A0, 1 }, { PGM(0x355420), func_00355420, n_355420, 0 }, { PGM(0x219BA8), func_00219BA8, n_219BA8, 0 }, { PGM(0x3559D0), func_003559D0, n_3559D0, 0 }, { PGM(0x0C1620), func_000C1620, n_0C1620, 0 }, { PGM(0x284BC8), func_00284BC8, n_284BC8, 0 }, { PGM(0x369698), func_00369698, n_369698, NAT_R3 },
                                  /* 104: main_world.h */
                                  { PGM(0x383290), func_00383290, n_383290, NAT_R3 }, { PGM(0x202598), func_00202598, n_202598, NAT_R3 }, { PGM(0x2065C0), func_002065C0, n_2065C0, NAT_R3 }, { PGM(0x208300), func_00208300, n_208300, 0 }, { PGM(0x2061E0), func_002061E0, n_2061E0, NAT_R3 },
                                  { PGM(0x11F230), func_0011F230, n_11F230, 0 }, { PGM(0x452AB0), func_00452AB0, n_452AB0, NAT_R3 }, { PGM(0x1E5040), func_001E5040, n_1E5040, 0 }, { PGM(0x1E56B8), func_001E56B8, n_1E56B8, 0 },
                                  { PGM(0x024A10), func_00024A10, n_024A10, 0 }, { PGM(0x3243F8), func_003243F8, n_3243F8, 0 }, { PGM(0x1DB8B8), func_001DB8B8, n_1DB8B8, NAT_R3 },
                                  /* 116: main_world2.h */
                                  { PGM(0x189A08), func_00189A08, n_189A08, NAT_R3 }, { PGM(0x21D4B0), func_0021D4B0, n_21D4B0, 0 }, { PGM(0x2B3418), func_002B3418, n_2B3418, 0 }, { PGM(0x2B3DB8), func_002B3DB8, n_2B3DB8, 0 }, { PGM(0x2B4088), func_002B4088, n_2B4088, 0 },
                                  /* 121: main_sound.h */
                                  { PGM(0x4FED30), func_004FED30, n_4FED30, NAT_R3 }, { PGM(0x4FE4F8), func_004FE4F8, n_4FE4F8, NAT_R3 }, { PGM(0x50D4E8), func_0050D4E8, n_50D4E8, NAT_R3 }, { PGM(0x4FD140), func_004FD140, n_4FD140, NAT_R3 },
                                  /* 125: main_r17.h */
                                  { PGM(0x1D7E50), func_001D7E50, n_1D7E50, NAT_R3 },{ PGM(0x114BC0), func_00114BC0, n_114BC0, 0 },{ PGM(0x324160), func_00324160, n_324160, NAT_R3 },{ PGM(0x0B1470), func_000B1470, n_0B1470, 0 },
                                  { PGM(0x0B1730), func_000B1730, n_0B1730, 0 },{ PGM(0x0EFDE0), func_000EFDE0, n_0EFDE0, NAT_R3 },{ PGM(0x362680), func_00362680, n_362680, NAT_R3 },{ PGM(0x361A30), func_00361A30, n_361A30, NAT_R3 },
                                  { PGM(0x21A610), func_0021A610, n_21A610, 0 },{ PGM(0x0DB480), func_000DB480, n_0DB480, NAT_R3 },{ PGM(0x31F6B8), func_0031F6B8, n_31F6B8, 0 },{ PGM(0x34B660), func_0034B660, n_34B660, 0 },
                                  /* 137: main_r17b.h */
                                  { PGM(0x045F90), func_00045F90, n_045F90, 0 }, { PGM(0x337B48), func_00337B48, n_337B48, 0 }, { PGM(0x221F90), func_00221F90, n_221F90, 0 }, { PGM(0x16A2A8), func_0016A2A8, n_16A2A8, 0 },
                                  { PGM(0x287058), func_00287058, n_287058, 0 }, { PGM(0x098520), func_00098520, n_098520, 0 }, { PGM(0x0B0ED0), func_000B0ED0, n_0B0ED0, 0 }, { PGM(0x20A340), func_0020A340, n_20A340, 0 },
                                  { PGM(0x20AB18), func_0020AB18, n_20AB18, 0 }, { PGM(0x25E190), func_0025E190, n_25E190, 0 }, { PGM(0x0B1608), func_000B1608, n_0B1608, 0 }, { PGM(0x21C6FC), func_0021C6FC, n_21C6FC, NAT_R3 },
                                  { PGM(0x444738), func_00444738, n_444738, NAT_F1 }, };
const NatEntry* nat_find(uint32_t a) { for (const NatEntry& e : kNat) if (a && e.addr == a) return &e; return nullptr; }
static int s_nat_ref;   /* the fuzz test runs the originals with this on */
static int nat_on() { if (__builtin_expect(s_nat_ref, 0)) return 0; static const int env = [] { const char* e = getenv("MAIN_NATIVE"); return e ? atoi(e) : 1; }(); return g_lab_on && g_lab_opt >= 0 ? (g_lab_opt & 4096) != 0 : env; }
static void both_369118(ppu_context* ctx)   /* original, then the new one over it: same count, same stretches */
{
    static std::atomic<unsigned> n, bad; alignas(16) ppu_context c = *ctx; func_00369118(ctx); const uint32_t k = (uint32_t)ctx->gpr[3], o = (uint32_t)c.gpr[10]; const size_t len = k <= 64 ? k * 0x70 : 0;
    static thread_local uint8_t was[64 * 0x70]; memcpy(was, vm_base + o, len); n_369118(&c); const unsigned i = ++n;
    if (c.gpr[3] != ctx->gpr[3] || memcmp(was, vm_base + o, len)) { const unsigned b = ++bad; if (b <= 20) fprintf(stderr, "[NATIVE] 369118 call %u differs: %u/%u\n", i, k, (uint32_t)c.gpr[3]); }
    if (i % 100000 == 0) fprintf(stderr, "[NATIVE] 369118: %u calls compared, %u differ\n", i, bad.load());
}
static void both_near(ppu_context* ctx, const NatEntry& e)   /* up to three results of 16, 4 and 4 bytes */
{
    static std::atomic<unsigned> n, bad; alignas(16) ppu_context c = *ctx; const bool mesh = e.addr == PGM(0x1E1B78);
    const uint32_t o[3] = { (uint32_t)(mesh ? c.gpr[7] : c.gpr[9]) & ~15u, (uint32_t)(mesh ? c.gpr[8] : c.gpr[10]), mesh ? 0u : rd32((uint32_t)c.gpr[1] + 0x74) }; uint8_t was[3][16]; bool ok = true;
    e.orig(ctx); for (int k = 0; k < 3; k++) if (o[k]) memcpy(was[k], vm_base + o[k], k ? 4 : 16);
    e.neu(&c); for (int k = 0; k < 3; k++) if (o[k] && memcmp(was[k], vm_base + o[k], k ? 4 : 16)) ok = false;
    const unsigned i = ++n; if (!ok) { const unsigned b = ++bad; if (b <= 20) fprintf(stderr, "[NATIVE] %X call %u differs\n", e.addr, i); }
    if (i % 100000 == 0) fprintf(stderr, "[NATIVE] nearest point: %u calls compared, %u differ\n", i, bad.load());
}
static void both_v2(ppu_context* ctx, const NatEntry& e)   /* result in v2 */
{
    static std::atomic<unsigned> n, bad; alignas(16) ppu_context c = *ctx; e.orig(ctx); e.neu(&c); const unsigned i = ++n;
    if (memcmp(&c.vr[2], &ctx->vr[2], 16)) { const unsigned b = ++bad; if (b <= 20) fprintf(stderr, "[NATIVE] %X call %u differs\n", e.addr, i); }
    if (i % 10000 == 0) fprintf(stderr, "[NATIVE] %X: %u calls compared, %u differ\n", e.addr, i, bad.load());
}
static void phys_both(ppu_context* ctx, int i) { static void (*const f[])(ppu_context*) = { both_0CF3C0, both_372EF0, both_487530, both_35C4D0, both_35E5D8, both_35DBC0, both_0CEF88 }; f[i - 7](ctx); }
/* PHYS_AB=<seconds>: the fps run flips the physics rewrites (from 0035F460 on in the table) between original and new that often and prints the time per second */
static const int s_phab = [] { const char* e = getenv("PHYS_AB"); return e ? atoi(e) : 0; }(); static bool s_phnew = true;
static void phys_run(ppu_context* ctx, const NatEntry& e, int i)
{
    if (__builtin_expect(!s_phab, 1)) { e.neu(ctx); return; }
    if (i != 5 && i != 7) { (s_phnew ? e.neu : e.orig)(ctx); return; }
    using clk = std::chrono::steady_clock; const auto us = [](clk::duration d) { return (double)std::chrono::duration_cast<std::chrono::nanoseconds>(d).count() / 1e3; };
    static double sum, sol; static unsigned n; static const clk::time_point t0 = clk::now(); static clk::time_point last = t0; const clk::time_point a = clk::now();
    if (i == 7) { (s_phnew ? e.neu : e.orig)(ctx); drain(ctx); sol += us(clk::now() - a); return; }
    if (us(a - last) >= 1e6) { fprintf(stderr, "[PHYSAB] t=%.1f new=%d ms=%.2f solver=%.2f pairs=%u over=%.0f\n", us(a - t0) / 1e6, s_phnew, sum / 1e3, sol / 1e3, n, us(a - last) / 1e3); sum = sol = 0; n = 0; last = a; s_phnew = (int)(us(a - t0) / 1e6) / s_phab % 2 == 0; }
    (s_phnew ? e.neu : e.orig)(ctx); drain(ctx); sum += us(clk::now() - a); n++;
}
#define NAT(fn, i) void func_##fn##_nat(ppu_context* ctx) { const NatEntry& e = kNat[i]; if (__builtin_expect(g_nat_replay, 0)) { const int r = nat_enter(e.addr, e.orig, e.neu, e.ret, ctx); if (r == 2) return; (r ? e.neu : e.orig)(ctx); return; } const int on = nat_on(); if (on == 2) { if (i == 0) both_369118(ctx); else if (i == 5) pair_both(ctx); else if (i == 6) both_369B30(ctx); else if (i >= 7) phys_both(ctx, i); else if (e.ret & NAT_V2) both_v2(ctx, e); else both_near(ctx, e); } else if (on) { if (i >= 5) phys_run(ctx, e, i); else e.neu(ctx); } else e.orig(ctx); }
NAT(00369118, 0)
NAT(00385F48, 1)
NAT(001E1B78, 2)
NAT(00383F48, 3)
NAT(000D12C0, 4)
/* 002B46B8(mover r3, flags r4, movement object r5): moves a character and keeps it on the ground: its upward speed becomes (height of the surface - height now) / frame
 * time, so that it is there one frame later. Where Cole hits the edge just under the top of a pillar that is 10-24 cm at once, and when the game takes him for flying in the
 * next frame he keeps the speed: ~600 cm/s at the original's 30 fps, a hop; 1000-4200 cm/s at 120-180 fps, up to 40 m into the air (caught with a write watch, 5 of 5
 * launches from the call in 0026B3C8).
 * The fix: Cole only, and only when the height correction (over 3 cm beyond his speed) sends him UP faster than an ordinary jump (671 cm/s); falling, gliding, thunder drop and sideways speed are never
 * touched, and jumps (also off wires) set their speed before this function: the speed he keeps (+38 of the movement object) goes toward it by
 * frame time * 30, as if the step had taken 1/30 s. The place (+50) is untouched; about 30 fps and below nothing changes.
 * SNAP_FIX=0: as the game does it; SNAP_LOG=1 names every time, 2 also the smaller ones it leaves alone. */
void func_002B46B8(ppu_context*);
void func_002B46B8_nat(ppu_context* ctx)
{
    static const int on = [] { const char* e = getenv("SNAP_FIX"); return e && *e ? atoi(e) : 1; }(), log = [] { const char* e = getenv("SNAP_LOG"); return e ? atoi(e) : 0; }();
    if (!on && !log) { func_002B46B8(ctx); drain(ctx); return; }
    const uint32_t C = (uint32_t)ctx->gpr[5], lr = (uint32_t)ctx->lr;
    uint32_t cole = rd32(PGM(0x00767B7C)); for (const uint32_t o : { 0xB7B4u, 0x978u, 0xF4u }) cole = cole >= 0x10000u && cole < 0xD0000000u ? rd32(cole + o) : 0;
    if (!cole || C != cole) { func_002B46B8(ctx); drain(ctx); return; }
    const float dt = rdf(0x007BC658), k = dt * 30.0f, was = rdf(C + 0x18);
    func_002B46B8(ctx); drain(ctx);
    if (!(dt > 0.0f && k < 0.98f)) return;
    const float raw = rdf(C + 0x38), from = was > 0.0f ? was : 0.0f, v = from + (raw - from) * k;
    if (!((raw - from) * dt > 3.0f && raw < 100000.0f)) return;
    if (raw <= 700.0f) { if (log > 1) fprintf(stderr, "[SNAP] left alone, from %08X: speed up %.0f -> %.0f\n", lr, was, raw); return; }
    if (log) fprintf(stderr, "[SNAP] mover from %08X: speed up %.0f, height correction %.1f cm in %.4f s gives %.0f -> %.0f%s\n", lr, was, (raw - was) * dt, dt, raw, v, on ? "" : " (off)");
    if (on) { uint32_t u; memcpy(&u, &v, 4); vm_write32(C + 0x38, u); }
}
NAT(0035F460, 5)
NAT(00369B30, 6)
NAT(000CF3C0, 7)
NAT(00372EF0, 8)
NAT(00487530, 9)
NAT(0035C4D0, 10)
NAT(0035E5D8, 11)
NAT(0035DBC0, 12)
NAT(000CEF88, 13)
/* the loading steps (main_load.h): no part of the physics measurements */
#define NATL(fn, i, both) void func_##fn##_nat(ppu_context* ctx) { const NatEntry& e = kNat[i]; if (__builtin_expect(g_nat_replay, 0)) { const int r = nat_enter(e.addr, e.orig, e.neu, e.ret, ctx); if (r == 2) return; (r ? e.neu : e.orig)(ctx); return; } const int on = nat_on(); if (load_old() || (i == 16 && tree_old())) e.orig(ctx); else if (on == 2) both(ctx); else (on ? e.neu : e.orig)(ctx); }
NATL(001E4408, 14, both_1E4408)
NATL(000A2800, 15, both_0A2800)
NATL(0038D220, 16, both_38D220)
/* the jump assist (main_jump.h) */
#include "jump_fuzz.h"
/* MAIN_NATIVE=2: the original first (with everything it calls original too), then the new one from the same start; what they give back must match bit for bit */
static bool s_jold;   /* JUMP_AB: the originals' turn */
static void jump_both(ppu_context* ctx, const NatEntry& e, int k)
{
    struct Act { ppu_context* a; Act() : a(g_active_ctx) {} ~Act() { g_active_ctx = a; } } act;   /* a call through a pointer marks its context as the active one: not the copy, once this is over */
    static std::atomic<unsigned> cn[8], cb[8]; alignas(16) ppu_context c = *ctx; struct R { uint32_t ea, len; } r[2] = {}; uint8_t pre[2][0x40], was[2][0x40]; std::vector<uint32_t> list; bool ok = true;
    const uint32_t r3 = (uint32_t)c.gpr[3], r5 = (uint32_t)c.gpr[5], r6 = (uint32_t)c.gpr[6], r7 = (uint32_t)c.gpr[7], r8 = (uint32_t)c.gpr[8], r9 = (uint32_t)c.gpr[9];
    switch (k) {
    case 0: r[0] = { r7, 4 }; r[1] = { r8, 24 }; break;
    case 1: r[0] = { r5, 24 }; r[1] = { r6, 0x40 }; break;
    case 4: r[0] = { r3, 16 }; break;
    case 5: r[0] = { r3, 0x40 }; break;
    case 6: r[0] = { r7, 16 }; break;
    case 7: r[0] = { r8, 24 }; r[1] = { r9, 0x40 }; break;
    }
    for (int q = 0; q < 2; q++) if (r[q].ea) memcpy(pre[q], vm_base + r[q].ea, r[q].len);
    { struct Ref { Ref() { t_jref = true; } ~Ref() { t_jref = false; } } ref; e.orig(ctx); drain(ctx); }
    for (int q = 0; q < 2; q++) if (r[q].ea) memcpy(was[q], vm_base + r[q].ea, r[q].len);
    if (k == 6) { const uint32_t a = rd32(r7), n = rd32(r7 + 4); for (uint32_t j = 0; j < n * 3; j++) list.push_back(rd32(a + 4 * j));
        for (uint32_t j = 0; j < n; j++) if (const uint32_t o = rd32(a + 12 * j)) { alignas(16) ppu_context y = *ctx; y.gpr[3] = o + 8; y.gpr[4] = a + 12 * j; func_0037CA98(&y); drain(&y); } }
    /* the object a details block holds on to stays: the new code lets go of it itself */
    for (int q = 0; q < 2; q++) if (r[q].ea) { const uint32_t skip = q && (k == 1 || k == 7) ? 4 : 0; memcpy(vm_base + r[q].ea + skip, pre[q] + skip, r[q].len - skip); }
    e.neu(&c); drain(&c);
    if (k == 2 || k == 3) ok = !memcmp(&c.vr[2], &ctx->vr[2], 16);
    else if (k == 6) { const uint32_t a = rd32(r7), n = rd32(r7 + 4); ok = n * 3 == list.size(); for (uint32_t j = 0; ok && j < n * 3; j++) ok = rd32(a + 4 * j) == list[j]; }
    else for (int q = 0; q < 2; q++) if (r[q].ea && memcmp(was[q], vm_base + r[q].ea, r[q].len)) ok = false;
    const unsigned n = ++cn[k]; if (!ok) { const unsigned b = ++cb[k]; if (b <= 20) { fprintf(stderr, "[NATIVE] %X call %u differs:", e.addr, n);
        for (int q = 0; q < 2; q++) if (r[q].ea && k != 6) for (uint32_t j = 0; j < r[q].len; j += 4) { uint32_t x; memcpy(&x, was[q] + j, 4); x = _byteswap_ulong(x); const uint32_t y = rd32(r[q].ea + j); if (x != y) fprintf(stderr, " [%d+%X] %08X/%08X", q, j, x, y); }
        fprintf(stderr, "\n"); } }
    static const unsigned every[8] = { 1000, 1000, 10000, 1000, 1000, 1000, 50, 100 }; if (n % every[k] == 0 || n == 1 || n == 10) fprintf(stderr, "[NATIVE] jump %X: %u calls compared, %u differ\n", e.addr, n, cb[k].load());
}
#define NATJ(fn, i) void func_##fn##_nat(ppu_context* ctx) { const NatEntry& e = kNat[i]; if (__builtin_expect(g_nat_replay, 0)) { if (jfuzz_rounds()) { if (i == 23 && s_jed.empty()) jfuzz_boxes(ctx); if (i == 17) jfuzz(ctx); } const int r = nat_enter(e.addr, e.orig, e.neu, e.ret, ctx); if (r == 2) return; (r ? e.neu : e.orig)(ctx); return; } const int on = t_jref || s_jold ? 0 : nat_on(); if (on == 2) jump_both(ctx, e, i - 17); else (on ? e.neu : e.orig)(ctx); }
NATJ(00389200, 17)
NATJ(001C0C00, 18)
NATJ(001C1D18, 19)
NATJ(001C1EF8, 20)
NATJ(001C46C8, 21)
NATJ(001C66B8, 22)
NATJ(001C5E30, 23)
NATJ(001B7070, 24)
/* While Cole is in the air 0015D200 does two things each frame: it looks for the best place to land on or to grab (four fifths of the time), and it steers him to the place it has.
 * 00155448 asks if the place is fixed; then the game keeps it and does not look, and steers as always. So the frames in between can keep it too. JUMP_HZ=<n>: looks n times a second
 * (0 = every frame, the default; 30 = about as on the PS3; settings menu: Parkour Grab Search), and at once when a jump begins, when Cole's state changes, when the place is gone or when the stick asks for something clearly different. */
void func_00155448(ppu_context*);
static uint32_t s_jobj, s_jplace, s_jstate[3]; static __m128 s_jstick; static double s_jnext, s_jlast; static bool s_jfresh; static unsigned s_jwhy[5];   /* looked because of: begin, state, place, stick, time */
static double jnow() { return (double)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() / 1e6; }
void func_00155448_new(ppu_context* ctx) { s_jobj = 0; func_00155448(ctx); }   /* from 0015DC28: a jump begins */
extern "C" volatile int g_set_jump_hz;   /* rsx_ui_overlay.c: the settings menu, -1 = as started */
void func_00155448_air(ppu_context* ctx)
{
    static const int env_hz = [] { const char* e = getenv("JUMP_HZ"); return e ? atoi(e) : 0; }(); const int set = g_set_jump_hz, hz = set >= 0 ? set : env_hz; const double every = hz > 0 ? 1000.0 / hz : 0.0;
    const uint32_t a = (uint32_t)ctx->gpr[3]; func_00155448(ctx); drain(ctx);
    if (every <= 0 || (ctx->gpr[3] & 0xFF) || __builtin_expect(g_nat_replay, 0)) return;
    const double now = jnow(); const uint32_t place = rd32(a + 0x210), st[3] = { rd32(a + 0x110), rd32(a + 0xDC), rd32(a + 0x120) }; const __m128 stick = ldv(&ctx->vr[31]); const float was = jlen2(s_jstick), is = jlen2(stick);
    if (s_jfresh) { s_jplace = place; s_jfresh = false; }
    const int why = a != s_jobj || now - s_jlast > 100 ? 0 : memcmp(st, s_jstate, sizeof st) ? 1 : s_jplace && !place ? 2 : !(jlen2(_mm_sub_ps(stick, s_jstick)) <= 0.04f * (was > is ? was : is)) ? 3 : now >= s_jnext - 3.0 ? 4 : -1;
    s_jlast = now; if (why < 0) { ctx->gpr[3] = 1; return; }
    s_jnext = why == 4 && s_jnext + every > now + every * 0.5 ? s_jnext + every : now + every;
    s_jobj = a; memcpy(s_jstate, st, sizeof st); s_jstick = stick; s_jfresh = true; s_jwhy[why]++;
}
/* 0015EA48 = the whole jump assist, once per frame while Cole is in the air. JUMP_LOG=1: per second its time, how often it looked and why, and the length of the frames in the air */
void func_0015EA48(ppu_context*);
void func_0015EA48_nat(ppu_context* ctx)
{
    static const bool on = [] { const char* e = getenv("JUMP_LOG"); return e && atoi(e); }(); if (__builtin_expect(!on, 1)) { func_0015EA48(ctx); return; }
    static const double t0 = jnow(); static double prev = t0, sum, worst, air; static unsigned n, fr; static int sec = 0; const double a = jnow();
    if (const double d = a - prev; d < 60 && n) { air += d; fr++; } prev = a;
    if ((int)((a - t0) / 1e3) != sec) { if (n) fprintf(stderr, "[JUMP] t=%d calls=%u ms=%.3f worst=%.3f frame=%.3f looked: begin %u state %u place %u stick %u time %u\n", sec, n, sum / n, worst, fr ? air / fr : 0.0, s_jwhy[0], s_jwhy[1], s_jwhy[2], s_jwhy[3], s_jwhy[4]);
        sum = worst = air = 0; n = fr = 0; memset(s_jwhy, 0, sizeof s_jwhy); sec = (int)((a - t0) / 1e3); }
    func_0015EA48(ctx); drain(ctx); const double t = jnow() - a; sum += t; if (t > worst) worst = t; n++;
}

/* the shockwave (main_shock.h), and what else runs then */
static bool s_sold;   /* SHOCK_AB: the originals' turn */
static unsigned s_scnt[3];   /* this frame: chargeable objects held against the others, effects handed to the SPUs, bodies held against each other */
#define NATS(fn, i) void func_##fn##_nat(ppu_context* ctx) { const NatEntry& e = kNat[i]; if (__builtin_expect(g_nat_replay, 0)) { const int r = nat_enter(e.addr, e.orig, e.neu, e.ret, ctx); if (r == 2) return; (r ? e.neu : e.orig)(ctx); return; } if (i == 26) s_scnt[0]++; if (i == 27 || i == 36) s_scnt[1]++; if (i == 43) s_scnt[2]++; const int on = s_sold ? 0 : nat_on(); if (on == 2) shock_both(ctx, e, i - 25); else (on ? e.neu : e.orig)(ctx); }
/* MAIN_NATIVE=2: where a function only gives something back, the original first, then the new one from the same start, compared bit for bit. Those that change the game (new sparks, jobs,
 * contacts) cannot be done twice: they take turns, call by call, so that the new code runs next to the original and what the original calls inside is compared. */
static bool shock_same(const uint8_t* a, const uint8_t* b, size_t n)
{
    for (size_t i = 0; i < n; i += 4) { uint32_t x, y; memcpy(&x, a + i, 4); memcpy(&y, b + i, 4); if (x == y) continue; if ((_byteswap_ulong(x) & 0x7FFFFFFF) > 0x7F800000 && (_byteswap_ulong(y) & 0x7FFFFFFF) > 0x7F800000) continue; return false; }
    return true;
}
static void shock_both(ppu_context* ctx, const NatEntry& e, int k)
{
    struct Act { ppu_context* a; Act() : a(g_active_ctx) {} ~Act() { g_active_ctx = a; } } act;   /* a call through a pointer marks its context as the active one: not the copy, once this is over */
    static std::atomic<unsigned> cn[19], cb[19]; const unsigned n = ++cn[k]; alignas(16) ppu_context c = *ctx; struct R { uint32_t ea, len; } r[4] = {}; static thread_local std::vector<uint8_t> was[4]; bool ok = true, turns = false;
    auto keep = [&]() { for (int q = 0; q < 4; q++) if (r[q].len) was[q].assign(vm_base + r[q].ea, vm_base + r[q].ea + r[q].len); };
    auto same = [&]() { for (int q = 0; q < 4; q++) if (r[q].len && !shock_same(was[q].data(), vm_base + r[q].ea, r[q].len)) ok = false; };
    switch (e.addr) {
    case PGM(0x0D9BE0): { e.orig(ctx); drain(ctx); e.neu(&c); drain(&c); const float x = (float)ctx->fpr[1], y = (float)c.fpr[1]; ok = !memcmp(&x, &y, 4) || (x != x && y != y); break; }
    case PGM(0x21E880): r[0] = { (uint32_t)c.gpr[3], 64 }; e.orig(ctx); drain(ctx); keep(); e.neu(&c); drain(&c); same(); break;
    case PGM(0x21EB68): for (int q = 0; q < 4; q++) if (const uint32_t o = (uint32_t)c.gpr[4 + q]) r[q] = { o, 64 }; e.orig(ctx); drain(ctx); keep(); e.neu(&c); drain(&c); same(); break;
    case PGM(0x35B480): e.orig(ctx); drain(ctx); { const uint32_t m = (uint32_t)ctx->gpr[3]; if (m <= 1024) for (int q = 0; q < 1; q++) r[0] = { (uint32_t)c.gpr[8], m * 0x70 }; keep(); e.neu(&c); drain(&c); same(); ok = ok && (uint32_t)c.gpr[3] == m; } break;
    case PGM(0x204138): { const uint32_t G = (uint32_t)c.gpr[3]; V lo, hi, mid; db_box(&c, G, lo, hi, mid);   /* G first: db_box uses r3 */ alignas(16) __m128i t[3] = { _mm_shuffle_epi8(_mm_castps_si128(lo), bsw()), _mm_shuffle_epi8(_mm_castps_si128(hi), bsw()), _mm_shuffle_epi8(_mm_castps_si128(mid), bsw()) }; e.orig(ctx); drain(ctx); static const bool wrong = getenv("CAR_CHECK_BAD") != nullptr; if (wrong) ((uint32_t*)t)[n % 3 * 4 + n / 3 % 3] ^= 0x01000000;   /* the check itself put to the test: the last bit of one number */
        /* before it returns, the object may have stretched the box to one more point (32E930, 2B2C10: 202460, which also clears the fourth numbers): middle as it was, each side the same or, one of the two, further out, and only then a larger radius */
        ok = shock_same((const uint8_t*)t + 32, vm_base + G + 32, 12); bool out = false; for (int q = 0; ok && q < 3; q++) { uint32_t w[2]; float v[2]; for (int h = 0; h < 2; h++) { memcpy(&w[h], (const uint8_t*)t + h * 16 + q * 4, 4); w[h] = _byteswap_ulong(w[h]); memcpy(&v[h], &w[h], 4); }
            const bool l = w[0] == rd32(G + q * 4), h = w[1] == rd32(G + 16 + q * 4); ok = (l && h) || (l && rdf(G + 16 + q * 4) > v[1]) || (h && rdf(G + q * 4) < v[0]); out = out || !(l && h); }
        if (ok) { uint32_t w; memcpy(&w, (const uint8_t*)t + 44, 4); w = _byteswap_ulong(w); float v; memcpy(&v, &w, 4); ok = w == rd32(G + 44) || (out && rdf(G + 44) > v); }
        if (!ok && cb[k] < 20) { const uint32_t O = rd32(G + 0xA8), own = rd32(O + 0x130); fprintf(stderr, "[NATIVE] car box %08X of %08X, then %06X, own box %08X..%08X:", G, O, rd32(rd32(rd32(O) + 0xC8)), rd32(own), rd32(own + 16)); for (int q = 0; q < 12; q++) { uint32_t w; memcpy(&w, (const uint8_t*)t + q * 4, 4); w = _byteswap_ulong(w); if (w != rd32(G + q * 4)) fprintf(stderr, " +%X %08X/%08X", q * 4, rd32(G + q * 4), w); } fprintf(stderr, "\n"); }
        break; }
    case PGM(0x2601F8): {
        const uint32_t env = rd32((uint32_t)c.gpr[2] - 0x7C2C), g = rd32(rd32(env - 0x7FD8)), st = rd32(env - 0x7FF8) + 0x8F8, cur = rd32(g + 8), end = rd32(g + 4), m0 = rd32(st);
        e.orig(ctx); drain(ctx); const uint32_t to = rd32(g + 8), m1 = rd32(st); if (rd32(g + 4) != end || to < cur || to - cur > 4096) break;   /* a new buffer: nothing to hold it against */
        if (to > cur) r[0] = { cur, to - cur }; keep(); vm_write32(g + 8, cur); vm_write32(st, m0); e.neu(&c); drain(&c); same(); ok = ok && rd32(g + 8) == to && rd32(st) == m1; break; }
    default: turns = true; (n & 1 ? e.neu : e.orig)(ctx); break;
    }
    if (!ok) { const unsigned b = ++cb[k]; if (b <= 20) fprintf(stderr, "[NATIVE] car %X call %u differs\n", e.addr, n); }
    if (n == 1 || n == 100 || n % 5000 == 0) { if (turns) fprintf(stderr, "[NATIVE] car %X: %u calls, every other one by the new code\n", e.addr, n); else fprintf(stderr, "[NATIVE] car %X: %u calls compared, %u differ\n", e.addr, n, cb[k].load()); }
}
/* SHOCK_AB=<seconds> with LIVE_AB=base,off=trail_loop: the four parts of the shockwave rewrite, SPU job included, flip between new and original that often; one line per frame goes to SHOCK_AB_OUT:
 * time, length of the frame, 0 = new / 1 = original, the three counts */
extern "C" { extern void (*volatile g_flip_hook)(void); void ps3_lab_live(int i); }
static int s_shab; static FILE* s_shf;
static void shock_frame()
{
    using clk = std::chrono::steady_clock; static const clk::time_point t0 = clk::now(); static clk::time_point last = t0; static int block = -1; const clk::time_point now = clk::now(); const auto ms = [](clk::duration d) { return (double)std::chrono::duration_cast<std::chrono::nanoseconds>(d).count() / 1e6; };
    const double t = ms(now - t0); fprintf(s_shf, "%.1f %.3f %d %u %u %u\n", t, ms(now - last), (int)s_sold, s_scnt[0], s_scnt[1], s_scnt[2]); last = now; s_scnt[0] = s_scnt[1] = s_scnt[2] = 0;
    if (const int b = (int)(t / 1000) / s_shab; b != block) { block = b; s_sold = b & 1; ps3_lab_live(b & 1); fflush(s_shf); }
}
static const bool s_shinit = [] { const char* e = getenv("SHOCK_AB"); const char* o = getenv("SHOCK_AB_OUT"); s_shab = e ? atoi(e) : 0; if (s_shab > 0 && o && (s_shf = fopen(o, "w"))) g_flip_hook = shock_frame; return true; }();
NATS(000D9BE0, 25)
NATS(000DA6D8, 26)
NATS(002CF5C8, 27)
NATS(002235C0, 28)
NATS(00222D30, 29)
NATS(002601F8, 30)
NATS(0021FB90, 31)
NATS(0021F4B8, 32)
NATS(002223C8, 33)
NATS(0021EB68, 34)
NATS(0021E880, 35)
NATS(0022D2D0, 36)
NATS(0035B480, 39)
NATS(0035EE70, 43)
NATS(00207D10, 42)
NATS(00204138, 40)
NATS(002078F8, 41)
/* main_list.h: MAIN_NATIVE=2 lets the two take turns */
#define NATT(fn, i) void func_##fn##_nat(ppu_context* ctx) { const NatEntry& e = kNat[i]; if (__builtin_expect(g_nat_replay, 0)) { const int r = nat_enter(e.addr, e.orig, e.neu, e.ret, ctx); if (r == 2) return; (r ? e.neu : e.orig)(ctx); return; } \
    static unsigned n; const int on = nat_on(); if (on == 2 && (++n == 1000 || n % 1000000 == 0)) fprintf(stderr, "[NATIVE] %X: %u, every other one by the new code\n", e.addr, n); (on == 1 || (on == 2 && (n & 1)) ? e.neu : e.orig)(ctx); }
NATT(002AF2F8, 48)
NATT(003305E0, 49)
NATT(002BA8B0, 50)
NATT(0041AA70, 51)
/* main_walk.h: as above; LIVE_AB opt bit 524288 lets the originals do it */
#define NATW(fn, i) void func_##fn##_nat(ppu_context* ctx) { const NatEntry& e = kNat[i]; if (__builtin_expect(g_nat_replay, 0)) { const int r = nat_enter(e.addr, e.orig, e.neu, e.ret, ctx); if (r == 2) return; (r ? e.neu : e.orig)(ctx); return; } \
    static unsigned n; int on = nat_on(); if (__builtin_expect(g_lab_on && g_lab_opt >= 0 && (g_lab_opt & 524288), 0)) on = 0; if (on == 2 && (++n == 1000 || n % 1000000 == 0)) fprintf(stderr, "[NATIVE] %X: %u, every other one by the new code\n", e.addr, n); (on == 1 || (on == 2 && (n & 1)) ? e.neu : e.orig)(ctx); }
NATW(0041AF30, 52)
NATW(0041AE60, 53)
NATW(0041AD20, 54)
NATW(0041AC80, 55)
NATW(0041B180, 56)
NATW(0041B030, 57)
NATW(0041A950, 58)
NATW(0025CD40, 59)
#define func_0025BB90_nat func_0025BB90_natw
NATW(0025BB90, 60)
#undef func_0025BB90_nat
/* the film grain (lr 000BCC68: strength x 5; block r24: +0x54 strength, +0x5C size) and colour fading (lr 000BCF38) of the final image step.
 * GRAIN_LOG=1 logs changes; GRAIN_TEST=<file with "strength fading size"> sets them by hand (tests only) */
extern "C" __declspec(dllimport) unsigned long __stdcall GetTickCount(void);
static const char* const s_grf = getenv("GRAIN_TEST"); static const bool s_grl = s_grf || getenv("GRAIN_LOG");
static void grain_note(ppu_context* ctx, int w)
{
    static float t[3] = { -1, -1, -1 }, was[3] = { -1, -1, -1 }; const uint32_t B = (uint32_t)ctx->gpr[24];
    if (s_grf && !w) { static unsigned long last = 0; const unsigned long now = GetTickCount(); if (now - last > 200) { last = now; if (FILE* f = fopen(s_grf, "r")) { if (fscanf(f, "%f %f %f", t, t + 1, t + 2) != 3) t[0] = -1; fclose(f); } } }
    const float v = (float)ctx->fpr[1]; auto rf = [&](uint32_t e) { const uint32_t x = vm_read32(e); float r; memcpy(&r, &x, 4); return r; };
    const float z = w ? was[2] : rf(B + 0x5C);
    if (v != was[w] || z != was[2]) { was[w] = v; was[2] = z; static int n = 0; if (n++ < 400) fprintf(stderr, "[GRAIN] strength %g fading %g size %g\n", was[0], was[1], z); }
    if (t[0] >= 0) { ctx->fpr[1] = t[w]; if (!w && t[2] > 0) { uint32_t x; memcpy(&x, &t[2], 4); vm_write32(B + 0x5C, x); } }
}
void func_0025BB90_nat(ppu_context* ctx)
{
    if (__builtin_expect(s_grl, 0) && (ctx->lr == PGM(0xBCC68) || ctx->lr == PGM(0xBCF38))) grain_note(ctx, ctx->lr == PGM(0xBCF38));
    func_0025BB90_natw(ctx);
}
NATW(0025B920, 61)
NATW(0025CF00, 62)
NATW(0025B9C8, 63)
NATW(00323E40, 64)
NATW(00258278, 65)
NATW(0031E090, 66)
NATW(00260C10, 67)
NATW(0025E418, 68)
NATW(0014D858, 69)
NATW(00253028, 70)
NATW(000C95C8, 71)
NATW(000CB050, 72)
NATW(000C7C90, 73)
NATW(00261910, 74)
NATW(00169F90, 75)
NATW(0044A5A8, 76)
NATW(00337030, 77)
/* the characters: main_char.h, main_char2.h; LIVE_AB opt bit 2097152 = off */
#define NATC(fn, i) void func_##fn##_nat(ppu_context* ctx) { const NatEntry& e = kNat[i]; if (__builtin_expect(g_nat_replay, 0)) { const int r = nat_enter(e.addr, e.orig, e.neu, e.ret, ctx); if (r == 2) return; (r ? e.neu : e.orig)(ctx); return; } \
    static unsigned n; int on = nat_on(); if (__builtin_expect(g_lab_on && g_lab_opt >= 0 && (g_lab_opt & 2097152), 0)) on = 0; if (on == 2 && (++n == 1000 || n % 1000000 == 0)) fprintf(stderr, "[NATIVE] %X: %u, every other one by the new code\n", e.addr, n); (on == 1 || (on == 2 && (n & 1)) ? e.neu : e.orig)(ctx); }
NATC(00026970, 81)
NATC(00355188, 82)
NATC(00355280, 83)
NATC(00353A80, 84)
NATC(00355B10, 85)
NATC(003582E0, 86)
NATC(003814A0, 87)
NATC(00202D00, 88)
NATC(00202E98, 89)
NATC(00354D88, 90)
NATC(00114250, 91)
NATC(000285A0, 92)
NATC(004BBFA8, 93)
NATC(004D1288, 94)
NATC(00497638, 95)
NATC(00280E28, 96)
NATC(003546A0, 97)
NATC(00355420, 98)
NATC(00219BA8, 99)
NATC(003559D0, 100) NATC(000C1620, 101) NATC(00284BC8, 102)
/* the world update: main_world.h; LIVE_AB opt bit 16777216 = off, with the older ones that only pointers call (world_init) */
static inline bool world_old() { return __builtin_expect(g_lab_on && g_lab_opt >= 0 && (g_lab_opt & 16777216), 0); }
#define NATO(fn, i) void func_##fn##_nat(ppu_context* ctx) { const NatEntry& e = kNat[i]; if (__builtin_expect(g_nat_replay, 0)) { const int r = nat_enter(e.addr, e.orig, e.neu, e.ret, ctx); if (r == 2) return; (r ? e.neu : e.orig)(ctx); return; } \
    static unsigned n; int on = nat_on(); if (world_old()) on = 0; (on == 1 || (on == 2 && (++n & 1)) ? e.neu : e.orig)(ctx); }
NATO(00383290, 104) NATO(00202598, 105) NATO(002065C0, 106) NATO(00208300, 107) NATO(002061E0, 108) NATO(0011F230, 109) NATO(00452AB0, 110) NATO(001E5040, 111) NATO(001E56B8, 112) NATO(00024A10, 113) NATO(003243F8, 114) NATO(001DB8B8, 115)
NATO(00189A08, 116) NATO(0021D4B0, 117) NATO(002B3418, 118) NATO(002B3DB8, 119) NATO(002B4088, 120)
NATO(004FED30, 121) NATO(004FE4F8, 122) NATO(0050D4E8, 123) NATO(004FD140, 124)
NATO(000B0880, 47) NATO(0014C6F0, 46)   /* finished long ago, but their callers still named the originals */
void w_touch(ppu_context* c) { func_002B3418_nat(c); }
/* the hottest lifted functions of 2026-12-29: main_r17.h; LIVE_AB opt bit 33554432 = off */
static inline bool r17_old() { return __builtin_expect(g_lab_on && g_lab_opt >= 0 && (g_lab_opt & 33554432), 0); }
#define NATV(fn, i) void func_##fn##_nat(ppu_context* ctx) { const NatEntry& e = kNat[i]; if (__builtin_expect(g_nat_replay, 0)) { const int r = nat_enter(e.addr, e.orig, e.neu, e.ret, ctx); if (r == 2) return; (r ? e.neu : e.orig)(ctx); return; } \
    static unsigned n; int on = nat_on(); if (r17_old()) on = 0; if (__builtin_expect(on == 1, 1)) { e.neu(ctx); return; } if (on != 2) { e.orig(ctx); return; } ((++n & 1) ? e.neu : e.orig)(ctx); }
NATV(0029B460, 79)   /* had only ever been called from its neighbour */
/*V*/ NATV(001D7E50, 125) NATV(00114BC0, 126) NATV(00324160, 127) NATV(000B1470, 128) NATV(000B1730, 129) NATV(000EFDE0, 130) NATV(00362680, 131) NATV(00361A30, 132) NATV(0021A610, 133) NATV(000DB480, 134) NATV(0031F6B8, 135) NATV(0034B660, 136)
/*V*/ NATV(00045F90, 137) NATV(00337B48, 138) NATV(00221F90, 139) NATV(0016A2A8, 140) NATV(00287058, 141) NATV(00098520, 142) NATV(000B0ED0, 143) NATV(0020A340, 144) NATV(0020AB18, 145) NATV(0025E190, 146) NATV(000B1608, 147) NATV(0021C6FC, 148) NATV(00444738, 149)
/* The game's own table of addresses names the originals, so a rewrite that is reached through a pointer has to be put in there: until 2026-12-27 some finished ones never ran. */
#define NATP(fn) static void func_##fn##_ptr(ppu_context* ctx) { if (world_old()) func_##fn(ctx); else func_##fn##_nat(ctx); }
NATP(00222D30) NATP(0022D2D0) NATP(002223C8) NATP(0021FB90) NATP(0041AA70) NATP(00355B10) NATP(002601F8)
extern "C" void world_init(void)
{
    static const struct { uint32_t a; void (*f)(ppu_context*); } t[] = { { PGM(0x222D30), func_00222D30_ptr }, { PGM(0x22D2D0), func_0022D2D0_ptr }, { PGM(0x2223C8), func_002223C8_ptr }, { PGM(0x21FB90), func_0021FB90_ptr }, { PGM(0x41AA70), func_0041AA70_ptr }, { PGM(0x355B10), func_00355B10_ptr }, { PGM(0x2601F8), func_002601F8_ptr },
        { PGM(0x2065C0), func_002065C0_nat }, { PGM(0x208300), func_00208300_nat }, { PGM(0x2061E0), func_002061E0_nat }, { PGM(0x11F230), func_0011F230_nat }, { PGM(0x024A10), func_00024A10_nat }, { PGM(0x3243F8), func_003243F8_nat }, { PGM(0x1DB8B8), func_001DB8B8_nat }, { PGM(0x2B4088), func_002B4088_nat },
        /*R17*/ { PGM(0x1D7E50), func_001D7E50_nat }, { PGM(0x114BC0), func_00114BC0_nat }, { PGM(0x324160), func_00324160_nat }, { PGM(0x0B1470), func_000B1470_nat }, { PGM(0x0B1730), func_000B1730_nat }, { PGM(0x0EFDE0), func_000EFDE0_nat }, { PGM(0x362680), func_00362680_nat }, { PGM(0x361A30), func_00361A30_nat }, { PGM(0x21A610), func_0021A610_nat }, { PGM(0x0DB480), func_000DB480_nat }, { PGM(0x31F6B8), func_0031F6B8_nat }, { PGM(0x34B660), func_0034B660_nat },
        /*R17b*/ { PGM(0x045F90), func_00045F90_nat }, { PGM(0x337B48), func_00337B48_nat }, { PGM(0x221F90), func_00221F90_nat }, { PGM(0x16A2A8), func_0016A2A8_nat }, { PGM(0x287058), func_00287058_nat }, { PGM(0x098520), func_00098520_nat }, { PGM(0x0B0ED0), func_000B0ED0_nat }, { PGM(0x20A340), func_0020A340_nat }, { PGM(0x20AB18), func_0020AB18_nat }, { PGM(0x25E190), func_0025E190_nat }, { PGM(0x0B1608), func_000B1608_nat }, { PGM(0x21C6FC), func_0021C6FC_nat }, { PGM(0x444738), func_00444738_nat } };
    if (const char* e = getenv("WORLD_PTR")) if (*e == '0') return;
    for (const auto& x : t) ppu_register_function(x.a, x.f);
}
/* 369698 (main_phys.h); LIVE_AB opt bit 8388608 = off */
void func_00369698_nat(ppu_context* ctx)
{
    const NatEntry& e = kNat[103]; if (__builtin_expect(g_nat_replay, 0)) { const int r = nat_enter(e.addr, e.orig, e.neu, e.ret, ctx); if (r == 2) return; (r ? e.neu : e.orig)(ctx); return; }
    static unsigned n; int on = nat_on(); if (__builtin_expect(g_lab_on && g_lab_opt >= 0 && (g_lab_opt & 8388608), 0)) on = 0; (on == 1 || (on == 2 && (++n & 1)) ? e.neu : e.orig)(ctx);
}
void func_00447DAC_nat(ppu_context* ctx) { if (nat_on() && !(g_lab_on && g_lab_opt >= 0 && (g_lab_opt & 524288)) && wk_copy(ctx)) return; func_00447DAC(ctx); }
/* one drawn piece for the SPUs (main_draw.h). It changes the command buffers and the queue, so MAIN_NATIVE=2 lets the two take turns */
void func_003E0400_nat(ppu_context* ctx)
{
    const NatEntry& e = kNat[44]; if (__builtin_expect(g_nat_replay, 0)) { const int r = nat_enter(e.addr, e.orig, e.neu, e.ret, ctx); if (r == 2) return; (r ? e.neu : e.orig)(ctx); return; }
    const int on = nat_on(); if (__builtin_expect(on == 1, 1)) { n_3E0400(ctx); return; }
    static unsigned n; if (on == 2) { if (++n == 1000 || n % 1000000 == 0) fprintf(stderr, "[NATIVE] draws: %u, every other one by the new code\n", n); if (n & 1) { n_3E0400(ctx); return; } }
    func_003E0400(ctx);
}
/* one placed object for the draw lists (main_scene.h). MAIN_NATIVE=2: the original does the work, the new test for "in view" must agree with it; then the new code takes every other call */
void func_00114F60_nat(ppu_context* ctx)
{
    const NatEntry& e = kNat[45]; if (__builtin_expect(g_nat_replay, 0)) { const int r = nat_enter(e.addr, e.orig, e.neu, e.ret, ctx); if (r == 2) return; (r ? e.neu : e.orig)(ctx); return; }
    const int on = nat_on(); if (__builtin_expect(on == 1, 1)) { n_114F60(ctx); return; }
    if (on == 2) {
        static unsigned n, bad; if (++n % 1000000 == 0 || n == 10000) fprintf(stderr, "[NATIVE] scene: %u objects, %u differ\n", n, bad);
        if (n & 1) { n_114F60(ctx); return; }
        const uint32_t O = (uint32_t)ctx->gpr[3], V = (uint32_t)ctx->gpr[4]; float d2, s; uint32_t T; int seen = 3;
        if (dr8(O + 0x98) && (dr16(O + 0x92) & rd32(V + 0x284) & 7)) { alignas(16) ppu_context c = *ctx; seen = sc_seen(&c, O, V, d2, s, T); }
        func_00114F60(ctx); drain(ctx); if (!seen && (ctx->gpr[3] & 0xFF) && bad++ < 20) fprintf(stderr, "[NATIVE] scene: object %08X differs\n", O);
        return;
    }
    func_00114F60(ctx);
}
/* PPU_REPLAY_GAME: the entry the game calls, check mode and all */
void (*nat_game(uint32_t a))(ppu_context*) { switch (a) { case PGM(0xD9BE0): return func_000D9BE0_nat; case PGM(0xDA6D8): return func_000DA6D8_nat; case PGM(0x2CF5C8): return func_002CF5C8_nat; case PGM(0x2235C0): return func_002235C0_nat; case PGM(0x222D30): return func_00222D30_nat; case PGM(0x2601F8): return func_002601F8_nat; case PGM(0x21FB90): return func_0021FB90_nat; case PGM(0x21F4B8): return func_0021F4B8_nat; case PGM(0x2223C8): return func_002223C8_nat; case PGM(0x21EB68): return func_0021EB68_nat; case PGM(0x21E880): return func_0021E880_nat; case PGM(0x22D2D0): return func_0022D2D0_nat; case PGM(0x35B480): return func_0035B480_nat; case PGM(0x35EE70): return func_0035EE70_nat; case PGM(0x207D10): return func_00207D10_nat; case PGM(0x204138): return func_00204138_nat; case PGM(0x2078F8): return func_002078F8_nat; } return nullptr; }

/* NAT_FUZZ=<rounds> with PPU_REPLAY=<recording> (ppu_replay.cpp): random lines of points through the originals of 000D12C0 and
 * 00383F48 and through the new ones; the game's constants come from the recording's memory. Scratch: 1 MB of fresh guest memory. */
extern "C" { extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*); }
extern "C" int nat_fuzz(const ppu_context* c0, uint32_t S)
{
    uint64_t sd = 0x9E3779B97F4A7C15ull; auto rng = [&]() { uint64_t z = (sd += 0x9E3779B97F4A7C15ull); z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull; z = (z ^ (z >> 27)) * 0x94D049BB133111EBull; return z ^ (z >> 31); };
    auto u01 = [&]() { return (double)(rng() >> 11) * 0x1.0p-53; };
    auto bits = [](float f) { uint32_t u; memcpy(&u, &f, 4); return u; };
    auto flt = [](uint32_t u) { float f; memcpy(&f, &u, 4); return f; };
    auto special = [&]() -> float { static const uint32_t k[] = { 0x7FC00000, 0xFFC00000, 0x7F800001, 0x7F800000, 0xFF800000, 0x00000001, 0x00700000, 0x80000000, 0, 0x7F7FFFFF, 0x00800000, 0x3F800000 };
        return flt(k[rng() % (sizeof k / 4)]); };
    auto put4 = [&](uint32_t ea, const float* v) { for (int j = 0; j < 4; j++) vm_write32(ea + 4 * j, bits(v[j])); };
    auto vreg = [&](ppu_context& c, int n, const float* v) { uint8_t* p = (uint8_t*)&c.vr[n]; for (int j = 0; j < 4; j++) { const uint32_t u = _byteswap_ulong(bits(v[j])); memcpy(p + 4 * j, &u, 4); } };
    const int rounds = getenv("NAT_FUZZ") ? atoi(getenv("NAT_FUZZ")) : 0; const int R = rounds > 0 ? rounds : 200000;
    const uint32_t LST = S, PTS = S + 0x1000, OUT = S + 0x80000, STK = S + 0xF0000;
    const uint32_t q = rd32((uint32_t)c0->gpr[2] - 0x7A00), onea = rd32(q - 0x7EF0) & ~15u; uint8_t one_save[16]; memcpy(one_save, vm_base + onea, 16);
    { const Near3 K = near3_k(c0); alignas(16) float o[4], h[4]; _mm_store_ps(o, K.one); _mm_store_ps(h, K.half);
      fprintf(stderr, "[FUZZ] constants: one %g %g %g %g, half %g %g %g %g, eps %g, start distance %g\n", o[0], o[1], o[2], o[3], h[0], h[1], h[2], h[3], K.eps,
              rdf(rd32(rd32((uint32_t)c0->gpr[2] - 0x7E68) - 0x7FB4) + 0x28)); }
    /* two results agree when equal bit for bit, or both NaN (the NaN's sign and payload follow the compiler's operand order) */
    auto same = [](const void* x, const void* y, size_t n, unsigned& nanonly) { const uint8_t* p = (const uint8_t*)x; const uint8_t* q = (const uint8_t*)y; bool nn = false;
        for (size_t j = 0; j < n; j += 4) { uint32_t u, v; memcpy(&u, p + j, 4); memcpy(&v, q + j, 4); if (u == v) continue;
            const uint32_t a2 = _byteswap_ulong(u), b2 = _byteswap_ulong(v); if ((a2 & 0x7FFFFFFF) > 0x7F800000 && (b2 & 0x7FFFFFFF) > 0x7F800000) { nn = true; continue; } return false; }
        if (nn) nanonly++; return true; };
    unsigned nan1 = 0, nan2 = 0;
    unsigned bad = 0, badl = 0; uint64_t segs = 0, to = 0, tn = 0, nl = 0, ll = 0;
    static const int NS[] = { -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 13, 64, 257 };
    for (int it = 0; it < R; it++) {
        if (it == R * 9 / 10) { const float o2[4] = { 1, 1, 1, 0.5f }; put4(onea, o2); fprintf(stderr, "[FUZZ] last tenth: \"one\" lanes not alike\n"); }
        const int n = rng() % 3 ? NS[rng() % 14] : (int)(rng() % 300);
        const double sc[] = { 0, 1e-3, 0.5, 10, 300, 5e4 }; const double cen = (u01() * 2 - 1) * 1e5, st = sc[rng() % 6], sp = rng() % 4 ? 1e-30 : 0.02;
        const uint32_t base = PTS + (rng() % 4 ? 0 : (uint32_t)(rng() % 16));
        float prev[4] = { (float)cen, (float)(cen * 0.3), (float)(cen * -0.2), 1 }, P[4];
        const int nn = n < 0 ? 0 : n;
        for (int i = 0; i < nn + 1; i++) {
            float v[4];
            for (int j = 0; j < 4; j++) v[j] = (float)(prev[j] + (u01() * 2 - 1) * st);
            const unsigned r = (unsigned)(rng() % 100);
            if (r < 8) memcpy(v, prev, 16);                                         /* the same point again */
            else if (r < 12) { memcpy(v, prev, 16); const int j = (int)(rng() % 3); v[j] = flt(bits(v[j]) + 1); }   /* one step off */
            for (int j = 0; j < 4; j++) if (u01() < sp) v[j] = special();
            if (rng() % 4 == 0) v[3] = flt((uint32_t)rng());
            put4(((base + ((uint32_t)i << 4)) & ~15u), v); memcpy(prev, v, 16);
        }
        { const uint32_t pi = nn ? (uint32_t)(rng() % (uint32_t)nn) : 0; const uint32_t ea = (base + (pi << 4)) & ~15u; const unsigned r = (unsigned)(rng() % 10);
          for (int j = 0; j < 4; j++) P[j] = flt(rd32(ea + 4 * j));
          if (r < 7) for (int j = 0; j < 3; j++) P[j] = (float)(P[j] + (u01() * 2 - 1) * (rng() % 2 ? st : 1000));
          else if (r == 7) for (int j = 0; j < 3; j++) P[j] = (float)((P[j] + flt(rd32(ea + 16 + 4 * j))) * 0.5f);
          for (int j = 0; j < 4; j++) if (u01() < sp) P[j] = special(); }
        vm_write32(LST, base); vm_write32(LST + 4, (uint32_t)n);
        alignas(16) ppu_context a = *c0; for (int k = 0; k < 32; k++) { const float j4[4] = { (float)u01(), (float)rng(), flt((uint32_t)rng()), 7 }; vreg(a, k, j4); }
        for (int k = 3; k < 13; k++) a.gpr[k] = rng(); a.gpr[1] = STK; a.gpr[3] = LST; a.lr = 0x10; vreg(a, 2, P);
        alignas(16) ppu_context b = a, in = a;
        uint64_t t0 = __rdtsc(); s_nat_ref = 1; func_000D12C0(&a); while (g_trampoline_fn) { void (*f)(void*) = g_trampoline_fn; g_trampoline_fn = 0; f(&a); } s_nat_ref = 0;
        uint64_t t1 = __rdtsc(); n_0D12C0(&b); uint64_t t2 = __rdtsc(); to += t1 - t0; tn += t2 - t1; segs += nn > 1 ? nn - 1 : 0; nl++;
        bool ok = same(&a.vr[2], &b.vr[2], 16, nan1) && a.gpr[1] == in.gpr[1] && a.gpr[2] == in.gpr[2];
        for (int k = 13; k < 32; k++) ok = ok && a.gpr[k] == in.gpr[k];
        for (int k = 14; k < 32; k++) ok = ok && !memcmp(&a.fpr[k], &in.fpr[k], 8);
        for (int k = 20; k < 32; k++) ok = ok && !memcmp(&a.vr[k], &in.vr[k], 16);
        if (!ok && ++badl <= 12) { const uint32_t* x = (const uint32_t*)&a.vr[2]; const uint32_t* y = (const uint32_t*)&b.vr[2];
            fprintf(stderr, "[FUZZ] line %d (%d points) differs: %08X %08X %08X %08X / %08X %08X %08X %08X\n", it, n, _byteswap_ulong(x[0]), _byteswap_ulong(x[1]), _byteswap_ulong(x[2]),
                    _byteswap_ulong(x[3]), _byteswap_ulong(y[0]), _byteswap_ulong(y[1]), _byteswap_ulong(y[2]), _byteswap_ulong(y[3])); }
        /* the single segment: points i, i + 1 of this line (or the query), outputs wanted or not */
        for (int s2 = 0; s2 < 8 && nn > 0; s2++) {
            const uint32_t i0 = (uint32_t)(rng() % (uint32_t)nn); alignas(16) ppu_context c = in;
            for (int k = 0; k < 2; k++) { float v[4]; const uint32_t ea = (base + ((i0 + k) << 4)) & ~15u; for (int j = 0; j < 4; j++) v[j] = flt(rd32(ea + 4 * j)); vreg(c, 3 + k, v); }
            if (rng() % 8 == 0) memcpy(&c.vr[4], &c.vr[3], 16);
            const unsigned w = (unsigned)rng(); c.gpr[9] = w & 1 ? OUT + (uint32_t)(rng() % 16) : 0; c.gpr[10] = w & 2 ? OUT + 0x40 : 0; vm_write32(STK + 0x74, w & 4 ? OUT + 0x50 : 0);
            alignas(16) ppu_context d = c; uint8_t r1[0x60], r2[0x60];
            memset(vm_base + OUT, 0xA5, 0x60); s_nat_ref = 1; func_00383F48(&c); s_nat_ref = 0; memcpy(r1, vm_base + OUT, 0x60);
            memset(vm_base + OUT, 0xA5, 0x60); n_383F48(&d); memcpy(r2, vm_base + OUT, 0x60); ll++;
            if (!same(r1, r2, 0x60, nan2) && ++bad <= 12) { fprintf(stderr, "[FUZZ] segment %d.%d (outputs %u) differs:", it, s2, w & 7); for (int j = 0; j < 0x60; j += 4) if (memcmp(r1 + j, r2 + j, 4)) fprintf(stderr, " +%02X %08X/%08X", j, _byteswap_ulong(*(uint32_t*)(r1 + j)), _byteswap_ulong(*(uint32_t*)(r2 + j))); fprintf(stderr, "\n"); }
        }
    }
    memcpy(vm_base + onea, one_save, 16);
    const auto w0 = std::chrono::steady_clock::now(); const uint64_t c0t = __rdtsc(); while (std::chrono::steady_clock::now() - w0 < std::chrono::milliseconds(50)) {}
    const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - w0).count() / (double)(__rdtsc() - c0t);
    fprintf(stderr, "[FUZZ] %llu lines (%llu segments): %u differ; %llu single segments: %u differ\n", (unsigned long long)nl, (unsigned long long)segs, badl, (unsigned long long)ll, bad);
    fprintf(stderr, "[FUZZ] of the agreeing: %u lines and %u single segments differ only in which NaN (both NaN)\n", nan1, nan2);
    fprintf(stderr, "[FUZZ] time per segment: original %.1f ns, new %.1f ns\n", to * ns / (double)(segs ? segs : 1), tn * ns / (double)(segs ? segs : 1));
    fflush(stderr); return bad || badl ? 3 : 1;
}
