#include "ps3emu/region_addr.h"
/* Included by main_native.cpp only. 00114F60, one placed object handed to the draw lists, written by hand, same results bit for bit:
 * is it close enough and in view (its sphere or box against the view's tree of planes), then for each of its parts the materials to draw
 * (0014C6F0) and their place in the view's lists (000B0880: a hash table by material and mesh; blocks of 8 entries).
 * r3 the object, r4 the view, r5 the draw settings, r6 which kind of pass; r3 back: 1 = something was handed over. */
void func_00114F60(ppu_context*); void func_0014C6F0(ppu_context*); void func_000B0880(ppu_context*); void func_00332570(ppu_context*); void func_00362410(ppu_context*);
void func_00324160(ppu_context*); void func_0014C340(ppu_context*); void func_0014BD70(ppu_context*); void func_00337878(ppu_context*); void func_00337030(ppu_context*);
extern "C" int car_v233_off(void);   /* car_v233.h: none of its options is on */
PORT_LOCAL_NS {
inline float sc_len(float d)   /* square root as the game takes it: an estimate and one step */
{
    if (!(d > 1.17549435e-38f)) return 0.0f;
    const float r = 1.0f / _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(d))); return ((1.0f - d * (r * r)) * (r * 0.5f) + r) * d + 0.0f;
}
inline float sc_half(uint32_t h) { const uint32_t e = (h & 0x7C00) << 13, u = (h & 0x8000) << 16 | (h & 0x3FF) << 13 | (e ? e + 0x38000000 : 0); float f; memcpy(&f, &u, 4); return f; }
inline __m128 sc_w1(__m128 v) { return _mm_blend_ps(v, _mm_set1_ps(1.0f), 8); }
inline float sc_sum3(__m128 v) { return _mm_cvtss_f32(_mm_add_ss(_mm_add_ss(v, _mm_shuffle_ps(v, v, 0x55)), _mm_shuffle_ps(v, v, 0xAA))); }
/* view planes: a tree {plane, in front of it +10, behind it +14}. Outside every way = 0. A sphere cut by a plane goes on as the smaller one that is left on each side */
int sc_sphere(uint32_t tree, __m128 s)   /* -1: too deep, ask the original */
{
    struct { uint32_t n; __m128 s; } L[64]; int k = 0; uint32_t n = rd32(tree + 4);
    for (;;) {
        const __m128 p = ldv(vm_base + (n & ~15u)); const float r = _mm_cvtss_f32(_mm_shuffle_ps(s, s, 0xFF)), d = sc_sum3(_mm_mul_ps(p, s)) - _mm_cvtss_f32(_mm_shuffle_ps(p, p, 0xFF));
        if (0.0f - r > d) { n = rd32(n + 0x10); if (n) continue; if (!k) return 0; k--; n = L[k].n; s = L[k].s; continue; }
        if (d > r) { n = rd32(n + 0x14); if (n) continue; return 1; }
        const __m128 cut = _mm_blend_ps(_mm_sub_ps(s, _mm_add_ps(_mm_mul_ps(_mm_set1_ps(d), p), _mm_setzero_ps())), _mm_set1_ps(sc_len(r * r - d * d)), 8);
        if (const uint32_t f = rd32(n + 0x10)) { if (k == 64) return -1; L[k].n = f; L[k++].s = d > 0.0f ? cut : s; }
        n = rd32(n + 0x14); if (!n) return 1;
        if (d < 0.0f) s = cut;
    }
}
int sc_box(uint32_t tree, uint32_t b)
{
    const __m128 lo = sc_w1(ldv(vm_base + (b & ~15u))), hi = sc_w1(ldv(vm_base + ((b + 16) & ~15u))), ab = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF)), big = _mm_set1_ps(1e30f);
    if (_mm_movemask_ps(_mm_and_ps(_mm_cmplt_ps(_mm_and_ps(lo, ab), big), _mm_cmplt_ps(_mm_and_ps(hi, ab), big))) != 15) return -1;
    uint32_t L[64], n = rd32(tree + 4); int k = 0;
    for (;;) {
        const __m128 p = ldv(vm_base + (n & ~15u)), a = _mm_mul_ps(p, lo), c = _mm_mul_ps(p, hi), w = _mm_shuffle_ps(p, p, 0xFF);
        const float nr = sc_sum3(_mm_min_ps(a, c)) - _mm_cvtss_f32(w), fr = sc_sum3(_mm_max_ps(a, c)) - _mm_cvtss_f32(w);
        if (!(nr > 0.0f)) {
            const uint32_t f = rd32(n + 0x10);
            if (fr < 0.0f) { n = f; if (n) continue; if (!k) return 0; n = L[--k]; continue; }
            if (f) { if (k == 64) return -1; L[k++] = f; }
        }
        n = rd32(n + 0x14); if (!n) return 1;
    }
}
int sc_ask(ppu_context* c, void (*fn)(ppu_context*), uint32_t tree, uint32_t box, __m128 s)
{
    JFrame f(c, 0x90); c->gpr[3] = tree; c->gpr[4] = box; _mm_storeu_si128((__m128i*)&c->vr[2], _mm_shuffle_epi8(_mm_castps_si128(s), bsw())); fn(c); drain(c); return (c->gpr[3] & 0xFF) != 0;
}
/* limits by distance: table entry a (from) and b + 1 (to), as squares */
inline bool sc_range(uint32_t tab, uint32_t a, uint32_t b, float s, float d2)
{
    const float x = rdf(tab + a * 4) * s; if (x * x > d2) return false;
    const float y = rdf(tab + b * 4 + 4) * s; return !(d2 > y * y);
}
/* 00355188: where an object is: its place, or where the bone it hangs on has carried it */
inline __m128 sc_pos(uint32_t o)
{
    const uint32_t sk = dr8(o + 0x64) ? rd32(o + 0x1C) : 0; const __m128 z = _mm_setzero_ps(); __m128 p = _mm_add_ps(ldv(vm_base + ((o + 0x90) & ~15u)), _mm_blend_ps(ldv(vm_base + ((rd32(o + 0x14) + 0x80) & ~15u)), z, 8));
    if (!sk) return p;
    const uint8_t* m = vm_base + ((rd32(sk + 0xF8) + (rd32(o + 0x60) + 1) * 64) & ~15u);
    return _mm_add_ps(_mm_add_ps(_mm_mul_ps(ldv(m + 32), _mm_shuffle_ps(p, p, 0xAA)), _mm_add_ps(_mm_mul_ps(ldv(m + 16), _mm_shuffle_ps(p, p, 0x55)), _mm_add_ps(_mm_mul_ps(ldv(m), _mm_shuffle_ps(p, p, 0)), z))), ldv(m + 48));
}
/* the squared distance of the object to the view's place (height counts less) */
inline float sc_dist(uint32_t tab, uint32_t O, uint32_t V)
{
    __m128 p = _mm_sub_ps(sc_pos(rd32(O + 4)), ldv(vm_base + ((rd32(V + 0x2E0) + 0x9B0) & ~15u)));
    p = _mm_mul_ps(p, _mm_setr_ps(1.0f, 1.0f, rdf(rd32(tab - 0x7FA0)), 1.0f)); return sc_sum3(_mm_mul_ps(p, p));
}
/* -> 0 not to be drawn, 1 all of it, 2 each part by its own distance */
int sc_seen(ppu_context* c, uint32_t O, uint32_t V, float& d2, float& s, uint32_t& T)
{
    const uint32_t toc = (uint32_t)c->gpr[2], tab = rd32(toc - 0x7E0C); d2 = sc_dist(tab, O, V); T = rd32(tab - 0x7FFC); s = rdf(rd32(V + 0x2E0) + 0x2A8);
    if (dr8(V + 0x2C0) || dr8(O + 0x99)) return 1;
    if (!sc_range(T, dr8(O + 0x2E), dr8(O + 0x2F), s, d2)) return 0;
    const uint32_t m = rd32(O); const float r = sc_half(dr16(m + 0x6E)); int in;
    if (r > 0.0f) {
        const uint8_t* M = vm_base + ((rd32(O + 4) + 0xB0) & ~15u); const __m128 m0 = ldv(M), m1 = ldv(M + 16), m2 = ldv(M + 32), z = _mm_setzero_ps();
        const float l0 = sc_sum3(_mm_mul_ps(m0, m0)), l1 = sc_sum3(_mm_mul_ps(m1, m1)), l2 = sc_sum3(_mm_mul_ps(m2, m2)); float l = l0 > l1 ? l0 : l1; if (l2 > l) l = l2;
        const __m128 at = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m2, _mm_set1_ps(sc_half(dr16(m + 0x6C)))), _mm_add_ps(_mm_mul_ps(m1, _mm_set1_ps(sc_half(dr16(m + 0x6A)))), _mm_add_ps(_mm_mul_ps(m0, _mm_set1_ps(sc_half(dr16(m + 0x68)))), z))), ldv(M + 48));
        const __m128 S = _mm_blend_ps(at, _mm_set1_ps(sc_len(l) * r + 0.0f), 8);
        in = sc_sphere(V + 0x800, S); if (__builtin_expect(in < 0, 0)) in = sc_ask(c, func_00337878, V + 0x800, 0, S);
    } else { in = sc_box(V + 0x800, O + 0x50); if (__builtin_expect(in < 0, 0)) in = sc_ask(c, func_00337030, V + 0x800, O + 0x50, _mm_setzero_ps()); }
    return in ? 2 : 0;
}
/* a view's list P: `val` goes to the group of the four words; false = there is no such group yet */
inline bool sc_add(ppu_context* c, uint32_t P, uint32_t k0, uint32_t k1, uint32_t k2, uint32_t k3, uint32_t val)
{
    const uint32_t nb = rd32(P + 0x24), h = k0 ^ k1 ^ k2 ^ k3; if (!nb) return false;
    GroupHint& H = tr_group(P, h); uint32_t e = rd32(rd32(P + 0x28) + h % nb * 4); const __m128i key = _mm_setr_epi32((int)_byteswap_ulong(k0), (int)_byteswap_ulong(k1), (int)_byteswap_ulong(k2), (int)_byteswap_ulong(k3));
    for (;; e = rd32(e + 0x18)) { if (!e) return false; if (rd32(e) == h && _mm_movemask_epi8(_mm_cmpeq_epi32(_mm_loadu_si128((const __m128i*)(vm_base + e + 4)), key)) == 0xFFFF) break; }
    const uint32_t g = rd32(e + 0x14); if (H.g != g || H.e != e) H = { h, e, g, 0 }; uint32_t b = rd32(g + 0x50), n = rd32(b + 4);
    if ((int32_t)n > 7) {
        { JFrame f(c, 0xF0); c->gpr[3] = 0x40; c->gpr[4] = P + 0x34; func_00362410(c); drain(c); } const uint32_t x = (uint32_t)c->gpr[3];
        vm_write32(x + 0x30, 0); vm_write32(x + 4, 0); vm_write32(x, x + 0x10); vm_write32(rd32(g + 0x50) + 0x30, x); vm_write32(g + 0x50, x); b = x; n = 0;
    }
    vm_write32(b + 4, n + 1); vm_write32(rd32(b) + n * 4, val); return true;
}
struct ScDraw { ppu_context* c; uint32_t V, D; };
inline void sc_emit(ScDraw& d, uint32_t part, uint32_t mat, uint32_t with)
{
    ppu_context* const c = d.c; const uint32_t mesh = rd32(part + 0x10), put = rd32(rd32(rd32(d.V) + 0x54)); void (*slow)(ppu_context*) = nullptr;
    if (put == PGM(0x253A70) || put == PGM(0x332570)) {   /* how this view takes a draw */
        if (put == PGM(0x253A70) && rd32(mat + 0x324) != 0x1C) return;
        if (__builtin_expect(sc_add(c, d.V + 0x380, mesh, 0, mat, with, part), 1)) return;
        slow = func_00332570;   /* the group's first: made by the original */
    }
    JFrame f(c, 0xD0); c->gpr[3] = d.V; c->gpr[4] = mat; c->gpr[5] = with; c->gpr[6] = mesh; c->gpr[7] = 0; c->gpr[8] = part;
    if (slow) { slow(c); drain(c); } else jvcall(c, d.V, 0x54);
}
/* what kind of thing the owner is: number +4 of its class. The class comes from a method that only returns one constant; the constant's place is in the method's own code */
inline int32_t sc_kind(ppu_context* c, uint32_t o)
{
    static uint16_t off[64]; const uint32_t fn = rd32(rd32(rd32(o) + 8)), i = (fn - PGM(0x397730)) / 0x18; uint32_t cls;
    if (i < 64 && i * 0x18 == fn - PGM(0x397730)) {
        if (!off[i] && rd32(fn) == 0xFBC1FFF0 && rd32(fn + 4) == 0x83C28620 && (rd32(fn + 8) >> 16) == 0x807E && rd32(fn + 12) == 0xEBC1FFF0 && rd32(fn + 16) == 0x4E800020) off[i] = (uint16_t)rd32(fn + 8);
        if (off[i]) { cls = rd32(rd32((uint32_t)c->gpr[2] - 0x79E0) + (int32_t)(int16_t)off[i]); return (int32_t)rd32(cls + 4); }
    }
    { JFrame f(c, 0xD0); c->gpr[3] = o; jvcall(c, o, 8); } return (int32_t)rd32((uint32_t)c->gpr[3] + 4);
}
uint32_t sc_look(uint32_t o, int32_t id)   /* 0027F0A8: the strongest entry of the owner's list that is for `id` or for all; from what it belongs to if it has none */
{
    for (;;) {
        int32_t best = INT32_MIN; uint32_t hit = 0;
        for (uint32_t q = rd32(o + 0x25C); q; q = rd32(q + 0x4C)) { const int32_t w = (int32_t)rd32(q + 0x44), v = (int32_t)rd32(q + 0x40); if ((w == -1 || w == id) && best < v) { hit = q; best = v; } }
        if (!dr8(o + 0x264) || hit) return hit;
        o = rd32(o + 0x1C); if (!o) return 0;
    }
}
void sc_part(ScDraw& d, uint32_t part)   /* 0014C6F0 */
{
    ppu_context* const c = d.c; const uint32_t mesh = rd32(part + 0x10), M = rd32(mesh + 0x14), set = rd32(mesh + 0x18) * 20 + rd32(M + 0x78), fl = rd32(d.V + 0x284);
    if (!(fl & 7)) return;
    const uint32_t o = rd32(rd32(part + 4) + 4); int32_t kind = 0; const bool own = o && (kind = sc_kind(c, o)) > 4 && kind <= 0x44;   /* something that moves by itself */
    if (!(fl & 1)) {
        if (own && dr8(o + 0x28C)) return;
        const uint32_t b = dr8(set + 0x10); if (b != 0xFF) sc_emit(d, part, rd32(rd32(M + 0x88) + b * 4), d.D);
        return;
    }
    int i = 0, end = 4;
    if (own) {
        if (const uint32_t e = sc_look(o, (int32_t)rd32(rd32(part + 0xC)))) { end = 7; i = dr8(e + 0x3D) ? 4 : 0; }
        if (dr8(o + 0x28C)) { i = 8; end = 9; }
        else if (rd32(rd32(rd32((uint32_t)c->gpr[2] - 0x7DD4) - 0x7FB4) + 0x1A58) == o) { const uint32_t b = dr8(set + 7); if (b != 0xFF) sc_emit(d, part, rd32(rd32(M + 0x88) + b * 4), d.D); }
    }
    for (; i < end; i++) {
        const uint32_t b = dr8(set + i); if (b == 0xFF) continue;
        const uint32_t mat = rd32(rd32(M + 0x88) + b * 4), fn = rd32(rd32(rd32(mat) + 0xC)); uint32_t with = 0;   /* settings of the material's own, by distance */
        if (fn == PGM(0x3DE00) || (fn == PGM(0x324160) && rd32(mat + 0x328) != 4)) with = 0;
        else { { JFrame f(c, 0xD0); c->gpr[3] = mat; c->gpr[4] = part; jvcall(c, mat, 0xC); } with = (uint32_t)c->gpr[3]; }
        sc_emit(d, part, mat, with ? with : d.D);
    }
}
}
static void n_0B0880(ppu_context* ctx)
{
    const uint32_t a = (uint32_t)ctx->gpr[5], b = (uint32_t)ctx->gpr[4];
    if (!sc_add(ctx, (uint32_t)ctx->gpr[3], rd32(a), rd32(a + 4), rd32(b), rd32(b + 4), rd32((uint32_t)ctx->gpr[6]))) func_000B0880(ctx);
}
static void n_14C6F0(ppu_context* ctx) { ScDraw d = { ctx, (uint32_t)ctx->gpr[4], (uint32_t)ctx->gpr[5] }; sc_part(d, (uint32_t)ctx->gpr[3]); }
static void n_114F60(ppu_context* ctx)
{
    const uint32_t O = (uint32_t)ctx->gpr[3], V = (uint32_t)ctx->gpr[4], D = (uint32_t)ctx->gpr[5]; const int32_t how = (int32_t)ctx->gpr[6];
    if (__builtin_expect(!car_v233_off(), 0)) { func_00114F60(ctx); return; }
    if (!(dr16(O + 0x92) & rd32(V + 0x284) & 7)) { ctx->gpr[3] = 0; return; }
    if (__builtin_expect(!dr8(O + 0x98), 0)) { func_00114F60(ctx); return; }   /* its parts are not worked out yet */
    float d2, s; uint32_t T; const int seen = sc_seen(ctx, O, V, d2, s, T); if (!seen) { ctx->gpr[3] = 0; return; }
    const int32_t n = (int32_t)rd32(O + (dr8(O + 0x96) ? 0xC : 0x24)); uint64_t any = 0; ScDraw d = { ctx, V, D };
    for (int32_t i = 0; i < n; i++) {
        const uint32_t e = rd32(O + 0x20) + (uint32_t)i * 32; if (i + 2 < n) tr_pre(rd32(e + 0x50)); if (i + 1 < n && !(dr8(e + 0x20) & 0x40)) { const uint32_t p = rd32(e + 0x30); tr_pre(rd32(p + 0xC)); tr_pre(rd32(p + 0x10)); }
        if (dr8(e) & 0x40) continue;
        const uint32_t part = rd32(e + 0x10), q = rd32(part + 0xC); if (!(dr16(q + 6) & rd32(V + 0x284) & 7)) continue;
        if (seen == 2 && !dr8(rd32(part + 4) + 0x99) && !sc_range(T, dr8(q + 0xC), dr8(q + 0xD), s, d2)) continue;
        any = 1;
        if (how == 0) sc_part(d, part);
        else if (how == 1 || how == 2) { JFrame f(ctx, 0x160); ctx->gpr[3] = part; ctx->gpr[4] = V; ctx->gpr[5] = D; (how == 1 ? func_0014C340 : func_0014BD70)(ctx); drain(ctx); }
    }
    ctx->gpr[3] = any;
}
