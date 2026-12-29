/* Included by main_native.cpp only, after main_char.h: the rest of what the main thread does for each character and moving object, written by hand.
 *
 * Moving object o: +14 its shape (+80 middle), +1C / +60 / +64 what it is fixed to, which joint, whether; +90 place, +A8 state (-1 asleep, 0, 1 moving), +F0 stamp of its
 * joints, +F4 body (+4 object, +10 speed, +20 spin), +F8 joint matrices, +11C cloth, +120 attachments {list of C0 bytes}, +160 animation.
 * Attachment: +0 the place in the joint's matrix now, +40 the same after the animation, +80 its sphere, +90 its place in the draw lists, +9C {object}, +A0 {sphere, +64 joint},
 * +A4 / +A8 stamps, +AC off, +AD tells the object. */
void func_00355280(ppu_context*); void func_00355188(ppu_context*); void func_00353A80(ppu_context*); void func_00355B10(ppu_context*); void func_00351AA8(ppu_context*); void func_003582E0(ppu_context*);
void func_003814A0(ppu_context*); void func_00380850(ppu_context*); void func_00202D00(ppu_context*); void func_00202E98(ppu_context*); void func_0027FDF0(ppu_context*); void func_00354D88(ppu_context*);
void func_00114250(ppu_context*); void func_000285A0(ppu_context*); void func_000244A8(ppu_context*); void func_00285418(ppu_context*); void func_004D1288(ppu_context*); void func_004BBFA8(ppu_context*); void func_00497638(ppu_context*);
void func_003F6FB8_par(ppu_context*); void func_00401570_par(ppu_context*); void func_004015D8_par(ppu_context*); extern "C" int infamous_anim_lod_skip(ppu_context*);
void func_00280E28(ppu_context*); void func_003546A0(ppu_context*); void func_00355420(ppu_context*); void func_00219BA8(ppu_context*); void func_003559D0(ppu_context*); void func_0018A058(ppu_context*);
PORT_LOCAL_NS {
/* ---- copies and calls ---- */
inline void c_copy(uint32_t d, uint32_t s)   /* one matrix */
{
    d &= ~15u; s &= ~15u; if (__builtin_expect(wk_free(d, 64), 1)) { _mm256_storeu_si256((__m256i*)(vm_base + d), _mm256_loadu_si256((const __m256i*)(vm_base + s))); _mm256_storeu_si256((__m256i*)(vm_base + d + 32), _mm256_loadu_si256((const __m256i*)(vm_base + s + 32))); return; }
    for (uint32_t k = 0; k < 64; k += 16) ppu_stvx16(d + k, vm_base + s + k);
}
inline void c_stv(uint32_t ea, V v) { ea &= ~15u; if (__builtin_expect(!g_v243a_stflag[ea >> 7], 1)) _mm_storeu_si128((__m128i*)(vm_base + ea), wk_be(v)); else stv(ea, v); }
inline uint32_t c_fn(uint32_t obj, uint32_t slot) { return rd32(rd32(rd32(obj) + slot)); }
inline uint32_t c_vcall(ppu_context* c, uint32_t obj, uint32_t slot) { c->gpr[3] = obj; jvcall(c, obj, slot); return (uint32_t)c->gpr[3]; }
inline uint32_t c_joint(uint32_t j) { return ((uint32_t)((int32_t)rd32(j + 0x64) >> 22) + 1) << 6; }
inline V c_one(V v) { return _mm_blend_ps(v, _mm_set1_ps(1.0f), 8); }

/* ---- attachments ---- */
void c_link(uint32_t n)   /* func_001FFCC8: into the two lists of things to put on the screen, once each */
{
    const uint32_t G = rd32(PGM(0x0078BFC0u) - 0x7CC4), W = rd32(G - 0x8000) + 0x10000;
    if (!rd8(n + 0xB0)) { wk_w8(n + 0xB0, 1); if (const uint32_t h = rd32(W - 0x4334)) { wk_w32(h + 0x90, n); wk_w32(n + 0x94, h); } else wk_w32(W - 0x4338, n); wk_w32(W - 0x4334, n); }
    if (!rd8(n + 0xB1)) {
        const uint32_t cnt = rd32(G - 0x7FFC), k = rd32(cnt) + 1; wk_w8(n + 0xB1, 1); wk_w32(cnt, k); wk_w32(n + 0xB4, k);
        if (const uint32_t h = rd32(W - 0x432C)) { wk_w32(h + 0x98, n); wk_w32(n + 0x9C, h); } else wk_w32(W - 0x4330, n); wk_w32(W - 0x432C, n);
    }
}
template <class F> inline void c_each(uint32_t L, F f)
{
    for (uint32_t i = 0; (int32_t)i < (int32_t)rd32(L + 4); i++) {
        const uint32_t e = rd32(L) + i * 0xC0; _mm_prefetch((const char*)vm_base + e + 0xC0, _MM_HINT_T0); _mm_prefetch((const char*)vm_base + e + 0x140, _MM_HINT_T0); if (!rd8(e + 0xAC)) f(e);
    }
}
void c_after(uint32_t L)   /* func_00202E98: where each one is once the joints have moved */
{
    c_each(L, [](uint32_t e) {
        const uint32_t o = rd32(rd32(e + 0x9C) + 0x14), stamp = rd32(o + 0xF0); if (rd32(e + 0xA4) == stamp) return;
        const uint32_t j = rd32(e + 0xA0), m = rd32(o + 0xF8) + c_joint(j); c_copy(e + 0x40, m); const V s = ldg(j); V M[4]; for (uint32_t i = 0; i < 4; i++) M[i] = ldg(e + 0x40 + 16 * i);
        const float a = jlen2(M[0]), b = jlen2(M[1]), c = jlen2(M[2]), ab = a > b ? a : b, big = jlen(ab > c ? ab : c);   /* the longest row: the radius grows with it */
        const V p = _mm_blend_ps(jpoint(M, s), _mm_add_ps(_mm_mul_ps(_mm_set1_ps(big), s), _mm_setzero_ps()), 8);
        wk_w32(e + 0xA4, stamp); c_stv(e + 0x80, p); if (const uint32_t n = rd32(e + 0x90)) c_link(n);
    });
}
void c_before(ppu_context* c, uint32_t L)   /* func_00202D00 */
{
    c_each(L, [c](uint32_t e) {
        const uint32_t o = rd32(rd32(e + 0x9C) + 0x14), m = rd32(o + 0xF8) + c_joint(rd32(e + 0xA0)); wk_w32(e + 0xA8, rd32(o + 0xF0)); c_copy(e, m);
        if (rd8(e + 0xAD)) { c->gpr[4] = e; c_vcall(c, o, 0xCC); }
    });
}

/* ---- speed of a place on an object ---- */
inline bool c_base(uint32_t o, V* m)   /* func_00355300: the joint it is fixed to; false = none */
{
    const uint32_t k = rd32(o + 0x1C); if (!rd8(o + 0x64) || !k) return false;
    const uint32_t a = rd32(k + 0xF8) + ((rd32(o + 0x60) + 1) << 6); for (uint32_t i = 0; i < 4; i++) m[i] = ldg(a + 16 * i); return true;
}
/* func_00351AA8 with 00355D00 and 00356820: how fast a body's matrix changes. The original turns it into the joint's space and back through an inverse even when it is fixed to nothing,
 * and gets the straight part out of an inverse whose last column is 0 0 0 1 whatever goes in. */
void c_body(uint32_t b, V* out)
{
    const uint32_t o = rd32(b + 4); const V z = _mm_setzero_ps(), v = ldg(b + 0x10), w = ldg(b + 0x20), n = _mm_sub_ps(z, w); V P[4];
    alignas(16) float a[4], g[4]; _mm_store_ps(a, w); _mm_store_ps(g, n); const V s[3] = { _mm_setr_ps(0, a[2], g[1], 0), _mm_setr_ps(g[2], 0, a[0], 0), _mm_setr_ps(a[1], g[0], 0, 0) };
    const V at = _mm_add_ps(ldg(o + 0x90), jxyz(ldg(rd32(o + 0x14) + 0x80)));
    if (!c_base(o, P)) { for (int i = 0; i < 3; i++) out[i] = _mm_add_ps(s[i], z); out[3] = c_one(_mm_add_ps(_mm_add_ps(v, z), jdir(s, _mm_sub_ps(z, at)))); return; }
    Mat m; for (int i = 0; i < 3; i++) m.r[i] = _mm_add_ps(P[i], z); m.r[3] = _mm_add_ps(jdir(P, at), P[3]); const Mat inv = mat_inv(m, _mm_set1_ps(1.0f)); for (int i = 0; i < 3; i++) m.r[i] = jxyz(m.r[i]);
    for (int i = 0; i < 3; i++) out[i] = jxyz(jdir(m.r, jdir(s, jxyz(inv.r[i])))); out[3] = c_one(_mm_add_ps(jdir(P, jxyz(v)), jdir(m.r, jdir(s, inv.r[3]))));
}
void c_vmat(ppu_context* c, uint32_t obj, uint32_t slot, uint32_t j, V* out) { JFrame f(c, 0xC0); c->gpr[3] = f.b + 0x70; c->gpr[4] = obj; c->gpr[5] = (uint64_t)(int64_t)(int32_t)j; jvcall(c, obj, slot); for (uint32_t i = 0; i < 4; i++) out[i] = ldg(f.b + 0x70 + 16 * i); }
void c_rate(ppu_context* c, uint32_t o, V* out);
inline void c_rate_at(ppu_context* c, uint32_t o, uint32_t j, V* out) { const uint32_t f = c_fn(o, 0x50); if (f == PGM(0x355B10) || (f == PGM(0x286658) && j == ~0u)) c_rate(c, o, out); else c_vmat(c, o, 0x50, j, out); }
void c_rate(ppu_context* c, uint32_t o, V* out)   /* func_00355B10 */
{
    if (const uint32_t b = rd32(o + 0xF4)) { if (c_fn(b, 0x10) == PGM(0x351AA8)) c_body(b, out); else c_vmat(c, b, 0x10, 0, out); } else out[0] = out[1] = out[2] = out[3] = _mm_setzero_ps();
    if (const uint32_t k = rd32(o + 0x1C)) { V x[4]; c_rate_at(c, k, rd32(o + 0x60), x); for (int i = 0; i < 3; i++) out[i] = jxyz(_mm_add_ps(out[i], x[i])); out[3] = c_one(_mm_add_ps(out[3], x[3])); }
}
inline V c_speed(ppu_context* c, uint32_t o, V p, uint32_t j) { V m[4]; c_rate_at(c, o, j, m); return c_one(jpoint(m, p)); }   /* func_00353A80 */
inline V c_unit(V v) { return _mm_add_ps(_mm_mul_ps(v, _mm_set1_ps(inv_len(jlen2(v), 1.0f, 0.5f))), _mm_setzero_ps()); }
inline V c_spin(ppu_context* c, uint32_t o)   /* func_003582E0 */
{
    V m[4], P[4]; c_rate_at(c, o, ~0u, m); const V z = _mm_setzero_ps(); for (int i = 0; i < 3; i++) m[i] = jxyz(m[i]);
    if (c_base(o, P)) {
        Mat p; for (int i = 0; i < 3; i++) p.r[i] = jxyz(P[i]); p.r[3] = _mm_setr_ps(0, 0, 0, 1); const Mat v = mat_inv(p, _mm_set1_ps(1.0f)); V q[3];
        q[0] = c_unit(p.r[0]); q[2] = c_unit(jcross(q[0], p.r[1])); q[1] = c_unit(jcross(q[2], q[0])); for (int i = 0; i < 3; i++) q[i] = jxyz(q[i]);   /* func_003810D0 */
        for (int i = 0; i < 3; i++) m[i] = jdir(q, jdir(v.r, m[i]));
    } else for (int i = 0; i < 3; i++) m[i] = _mm_add_ps(m[i], z);
    alignas(16) float a[4], b[4], d[4]; _mm_store_ps(a, m[0]); _mm_store_ps(b, m[1]); _mm_store_ps(d, m[2]); return _mm_setr_ps(b[2], d[0], a[1], a[1]);
}

/* ---- where an object is ---- */
inline void c_turn(uint32_t o, V* m)   /* func_003559D0: matrix of a turn (+80), a size (+70) and a place (+90), around the shape's middle */
{
    const V z = _mm_setzero_ps(), one = _mm_set1_ps(1.0f), q = ldg(o + 0x80), s = ldg(o + 0x70), d = _mm_add_ps(q, q), a = _mm_shuffle_ps(q, q, _MM_SHUFFLE(1, 0, 2, 1)), b = _mm_shuffle_ps(q, q, _MM_SHUFFLE(2, 1, 0, 2)), da = _mm_add_ps(a, a), db = _mm_add_ps(b, b), w = jspl(d, 3);
    const uint32_t T = rd32(o + 0x14); const V lo = _mm_sub_ps(jmad(a, d, z), _mm_mul_ps(b, w)), mid = _mm_sub_ps(_mm_sub_ps(one, _mm_mul_ps(a, da)), _mm_mul_ps(b, db)), hi = jmad(b, d, jmad(a, w, z)), n = _mm_sub_ps(z, ldg(T + 0x70));
    const V r0 = jmad(jspl(s, 0), jxyz(_mm_blend_ps(_mm_blend_ps(hi, mid, 1), lo, 4)), z), r1 = jmad(jspl(s, 1), jxyz(_mm_blend_ps(_mm_blend_ps(mid, lo, 1), hi, 4)), z), r2 = jmad(jspl(s, 2), jxyz(_mm_blend_ps(_mm_blend_ps(lo, hi, 1), mid, 4)), z);
    m[0] = jxyz(r0); m[1] = jxyz(r1); m[2] = jxyz(r2); m[3] = c_one(_mm_add_ps(_mm_add_ps(_mm_add_ps(_mm_add_ps(jmad(r0, jspl(n, 0), z), jmad(r1, jspl(n, 1), z)), jmad(r2, jspl(n, 2), z)), ldg(T + 0x80)), ldg(o + 0x90)));
}
void c_place(ppu_context* c, uint32_t o)   /* func_00355420: its matrix in the world (+B0), under a new stamp */
{
    V m[4], P[4]; if (c_fn(o, 0x40) == PGM(0x3559D0)) c_turn(o, m); else c_vmat(c, o, 0x40, 0, m);
    if (c_base(o, P)) { for (int i = 0; i < 3; i++) m[i] = jdir(P, m[i]); m[3] = jpoint(P, m[3]); } for (uint32_t i = 0; i < 4; i++) c_stv(o + 0xB0 + 16 * i, m[i]);
    const uint32_t W = rd32(rd32(PGM(0x0078BFC0u) - 0x7AF0) - 0x7FF0) + 0x10000 - 0x4460, n = rd32(W) + 1; wk_w32(W, n); wk_w32(o + 0xF0, n);
}
inline void c_place2(ppu_context* c, uint32_t o)   /* func_00219BA8: and its light */
{
    c_place(c, o); if (!rd8(o + 0x1B1) || ((int32_t)rd32(o + 0x118) < 0 && (int32_t)rd32(o + 0x114) < 0)) return;
    c->gpr[3] = rd32(rd32(PGM(0x0078BFC0u) - 0x7C90) - 0x7FE4) + 0x30; c->gpr[4] = o + 0x110; func_0018A058(c); drain(c);
}
void c_step(ppu_context* c, uint32_t o)   /* func_003546A0: the body's new place, then the matrix */
{
    if (const uint32_t b = rd32(o + 0xF4)) if (rd32(o + 0xA8) == 1) c_vcall(c, b, 0xC);
    const uint32_t f = c_fn(o, 0x90); if (f == PGM(0x355420)) c_place(c, o); else if (f == PGM(0x219BA8)) c_place2(c, o); else c_vcall(c, o, 0x90);
}
void c_carry(ppu_context* c, uint32_t o)   /* func_00280E28: one that carries things (+148, told how fast it goes) */
{
    if (const uint32_t a = rd32(o + 0x148)) { c_before(c, o + 0x138); if (rd32(a + 0xA8) == o) { c_stv(a + 0x30, c_speed(c, o, bod_mid(o), ~0u)); c_stv(a + 0x40, c_spin(c, o)); } }
    c_step(c, o);
}
inline void c_do(ppu_context* c, uint32_t o) { const uint32_t f = c_fn(o, 0x8C); if (f == PGM(0x3546A0)) c_step(c, o); else if (f == PGM(0x280E28)) c_carry(c, o); else { c_vcall(c, o, 0x8C); return; } c->gpr[3] = 1; }

#include "ps3emu/region_addr.h"
#include "main_far.h"
/* ---- one object's step ---- */
inline uint32_t c_type(ppu_context* c, uint32_t o)   /* its class: a row of small functions 18 apart that each give the address of one record */
{
    const uint32_t f = c_fn(o, 8);
    if (f - 0x397000u < 0x1800u) { static uint32_t at[0x600]; uint32_t& r = at[(f - 0x397000u) >> 2];
        if (!r) r = rd32(f) == 0xFBC1FFF0u && rd32(f + 4) == 0x83C28620u && rd32(f + 8) >> 16 == 0x807Eu && rd32(f + 12) == 0xEBC1FFF0u && rd32(f + 16) == 0x4E800020u ? rd32(rd32(PGM(0x0078BFC0u) - 0x79E0) + (uint32_t)(int16_t)rd32(f + 8)) : ~0u;
        if (r != ~0u) return rd32(r + 4); }
    return rd32(c_vcall(c, o, 8) + 4);
}
inline bool c_still(ppu_context* c, uint32_t b)   /* func_00351360: the body does not move */
{
    if (c_fn(b, 8) != PGM(0x351360)) return c_vcall(c, b, 8) & 0xFF; if (rd8(b + 8)) return false;
    const uint32_t G = rd32(PGM(0x0078BFC0u) - 0x7AF4); return jlen2(ldg(b + 0x10)) < rdf(G - 0x7FC4) && jlen2(ldg(b + 0x20)) < rdf(G - 0x7FBC);
}
inline uint32_t c_under(ppu_context* c, uint32_t o)   /* what it rides on, unless that sleeps */
{
    const uint32_t f = c_fn(o, 0x70); if (f != PGM(0x354780) && f != PGM(0x2ACC78)) return c_vcall(c, o, 0x70);
    if (f == PGM(0x2ACC78)) if (const uint32_t k = rd32(o + 0xE40)) if (rd32(k + 0xA8) != ~0u) return k + 0xA0;
    const uint32_t k = rd32(o + 0x1C); return k && rd32(k + 0xA8) != ~0u ? k + 0xA0 : 0;
}
inline bool c_animates(uint32_t M) { return !rd32(M + 0x618) || !rd32(M + 0x628) ? true : rd32(M + 0x610) == 0; }   /* func_00024018 */
void c_state(ppu_context* c, uint32_t o)   /* func_00354D88: asleep or not, told to the object when it changes */
{
    int32_t want = 1; const uint32_t b = rd32(o + 0xF4);
    for (;;) {
        if (b && !c_still(c, b)) break;
        if (const uint32_t q = c_under(c, o)) if ((int32_t)rd32(q + 8) >= (rd32(o + 0x60) == ~0u ? 1 : 0)) break;
        const int32_t k = (int32_t)c_type(c, o); const uint32_t M = k > 4 && k <= 0x44 ? rd32(o + 0x160) : 0; want = M && !c_animates(M) ? 0 : -1; break;
    }
    if ((int32_t)rd32(o + 0xA8) != want) { c->gpr[4] = (uint64_t)(int64_t)want; c_vcall(c, o, 0x80); }
}
inline bool c_shown(uint32_t o) { for (uint32_t p = o; p; p = rd32(p + 0x1C)) if (rd8(p + 0x58)) return false; return true; }   /* func_0016DDD8 */
inline uint32_t c_slot(uint32_t tab, int32_t id) { const int32_t pg = id / 128; return rd32(rd32(tab) + (uint32_t)pg * 4) + (uint32_t)(id - pg * 128) * 72; }   /* func_0024FFA0 */
void c_cloth(uint32_t p)   /* func_00114250 with 002527A8: the matrix its two halves hang from */
{
    if (rd8(p + 0x9B)) return; const uint32_t how = rd8(p + 0x96); if (!how) { wk_w8(p + 0x98, 0); return; }
    if ((rd8(p + 0x97) & 1) && how == 2) {
        const uint32_t m = rd32(rd32(p + 4) + 0xF8) + (((uint32_t)rd16(p + 0x94) + 1) << 6), T = rd32(rd32(PGM(0x0078BFC0u) - 0x7E0C) - 0x7FB8); const int32_t id = (int32_t)rd32(p + 0x44);
        for (uint32_t k = 0xC; k <= 0x44; k += 0x38) { const uint32_t e = c_slot(T + k, id); if (rd8(e) == 0xB) for (uint32_t i = 0; i < 4; i++) for (uint32_t j = 0; j < 3; j++) wk_w32(e + 0x18 + 12 * i + 4 * j, rd32((m & ~15u) + 16 * i + 4 * j)); }
    }
    if (rd8(p + 0x9A)) wk_w8(p + 0x98, 0);
}
void c_animate(ppu_context* c, uint32_t M)   /* func_000282C8: the tree and the job that turns it into joints */
{
    JFrame f(c, 0x140); const uint32_t o = rd32(M + 0x614), two = rd32(M + 0x628); uint32_t tree = 0;
    if (two == 2) { c->gpr[3] = M; n_026970(c); tree = (uint32_t)c->gpr[3]; }
    if (!tree) { c->gpr[3] = rd32(M + 0x614); c->gpr[4] = 0; func_00285418(c); drain(c); c_vcall(c, rd32(M + 0x614), 0xEC); return; }
    if (rd8(M + 0x670)) { c->gpr[3] = M; func_000244A8(c); drain(c); }
    const uint32_t clk = rd32(rd32(rd32(PGM(0x0078BFC0u) - 0x7F98) - 0x8000) + 4), k = 1 - rd32(o + 0x188), P = o + 0x190 + k * 0x60, at = f.b + 0xB0, B = f.b + 0x70, stamp = rd32(o + 0xF0);
    c_copy(at, o + 0xB0); wk_w32(o + 0x188, k); c_copy(P, at); wk_w32(P + 0x44, clk); c_copy(rd32(o + 0xF8), at); wk_w32(P + 0x40, stamp); wk_w32(o + 0x250, stamp);
    const uint32_t pose = rd32(P + 0x48), n = rd32(P + 0x4C), w[16] = { tree, rd32(M + 0x630), rd32(M + 0x640), two, B + 0x1C, rd32(M + 0x664), rd32(M + 0x660), 0, at, rd32(rd32(M + 0x614) + 0xF8) + 0x40, n & 0xFFFF, 1, at, pose, n & 0xFFFF, 0 };
    for (uint32_t i = 0; i < 15; i++) cw32(B + 4 * i, w[i]);
    c->gpr[3] = M + 0x684; c->gpr[4] = B; c->gpr[5] = rd32(rd32(M + 0x610)); c->gpr[6] = 0; c->lr = PGM(0x00028544); func_003F6FB8_par(c); drain(c); c->gpr[3] = M + 0x684; c->gpr[4] = 1; c->lr = PGM(0x00028554); func_00401570_par(c); drain(c); wk_w8(M + 0x694, 1);
}
inline void c_awake(uint32_t M)   /* func_00023B00: for how many frames more its joints are worked out */
{
    if (const int32_t n = (int32_t)rd32(M + 0x628); n > 0) wk_w32(M + 0x628, (uint32_t)(n - 1)); const uint32_t s = rd32(M + 0x610), K = rd32(rd32(PGM(0x0078BFC0u) - 0x7F98) - 0x8000); const int32_t now = (int32_t)rd32(K + (s && rd8(s + 0x1C) ? 0x24 : 4));
    for (uint32_t p = rd32(M + 0x618); p; p = rd32(p + 8)) if ((!(rd8(p + 0x10) & 0x20) && rdf(p + 0x38) != 0.0f) || (int32_t)rd32(p + 0x1C) >= now) { wk_w32(M + 0x628, 2); return; }
}
}
static void n_202D00(ppu_context* c) { JFrame f(c, 0x90); c_before(c, (uint32_t)c->gpr[3] + 0x18); }
static void n_202E98(ppu_context* c) { c_after((uint32_t)c->gpr[3] + 0x18); }
static void n_355188(ppu_context* c) { stvr(c, 2, bod_mid((uint32_t)c->gpr[3])); }
static void n_353A80(ppu_context* c) { JFrame f(c, 0xE0); stvr(c, 2, c_speed(c, (uint32_t)c->gpr[3], ldv(&c->vr[2]), (uint32_t)c->gpr[4])); }
static void n_355280(ppu_context* c) { JFrame f(c, 0x90); const uint32_t o = (uint32_t)c->gpr[3]; stvr(c, 2, c_speed(c, o, bod_mid(o), ~0u)); }
static void n_3582E0(ppu_context* c) { JFrame f(c, 0x230); stvr(c, 2, c_spin(c, (uint32_t)c->gpr[3])); }
static void n_355B10(ppu_context* c) { const uint32_t r = (uint32_t)c->gpr[3]; V m[4]; { JFrame f(c, 0x150); c_rate(c, (uint32_t)c->gpr[4], m); } for (uint32_t i = 0; i < 4; i++) c_stv(r + 16 * i, m[i]); }
static void n_3814A0(ppu_context* c)   /* a matrix without its size (r5), its move (r4), its size (r6) */
{
    const uint32_t m = (uint32_t)c->gpr[3], mv = (uint32_t)c->gpr[4], o = (uint32_t)c->gpr[5], sz = (uint32_t)c->gpr[6]; if (mv) c_stv(mv, ldg(m + 48)); if (!o && !sz) return;
    const V z = _mm_setzero_ps(), one = _mm_set1_ps(1.0f); V r[3]; float l[3]; for (uint32_t i = 0; i < 3; i++) { r[i] = ldg(m + 16 * i); l[i] = jlen(jlen2(r[i])); }
    if (o) {
        for (int i = 0; i < 3; i++) { const float q = 1.0f / l[i]; r[i] = jxyz(jmad(_mm_set1_ps((1.0f - q * l[i]) * q + q), r[i], z)); } const V w = _mm_setr_ps(0, 0, 0, 1); V t[4] = { r[0], r[1], r[2], w }; _MM_TRANSPOSE4_PS(t[0], t[1], t[2], t[3]);
        const V eps = _mm_set1_ps(rdf(rd32(PGM(0x0078BFC0u) - 0x7A08) - 0x7FC8)), sg = _mm_set1_ps(-0.0f), I[3] = { _mm_setr_ps(1, 0, 0, 0), _mm_setr_ps(0, 1, 0, 0), _mm_setr_ps(0, 0, 1, 0) }; int ok = 15;
        for (int i = 0; i < 3; i++) ok &= _mm_movemask_ps(_mm_cmpgt_ps(eps, _mm_andnot_ps(sg, _mm_sub_ps(jdir(t, r[i]), I[i]))));   /* at right angles? */
        for (uint32_t i = 0; i < 3; i++) c_stv(o + 16 * i, r[i]); c_stv(o + 48, w);
        if (ok != 15) { JFrame f(c, 0x190); c->gpr[3] = f.b + 0xB0; stvr(c, 2, r[0]); stvr(c, 3, r[1]); func_00380850(c); drain(c); c_copy(o, f.b + 0xB0); }
    }
    if (sz) c_stv(sz, _mm_setr_ps(l[0], l[1], l[2], l[2]));
}
static void n_284BC8(ppu_context* c) { c_joints((uint32_t)c->gpr[3]); }
static void n_354D88(ppu_context* c) { JFrame f(c, 0x90); c_state(c, (uint32_t)c->gpr[3]); }
static void n_114250(ppu_context* c) { c_cloth((uint32_t)c->gpr[3]); }
static void n_0285A0(ppu_context* c)
{
    if (infamous_anim_lod_skip(c)) { c->gpr[3] = 1; return; }
    JFrame f(c, 0x90); const uint32_t M = (uint32_t)c->gpr[3];
    if (rd8(M + 0x694)) { c->gpr[3] = M + 0x684; c->lr = PGM(0x000285D4); func_004015D8_par(c); drain(c); if (c->gpr[3] & 0xFF) { wk_w8(M + 0x694, 0); c->gpr[3] = 1; return; } }
    else {
        const uint32_t o = rd32(M + 0x614); c_do(c, o); const bool wait = !rd8(M + 0x670) && far_wait(o); s_fst.pose[0]++;
        if (wait) { s_fst.pose[1]++; c_follow(c, o); c->gpr[3] = 1; return; }   /* out of view: this pose for one more frame */
        c_animate(c, M); c_awake(M);
    }
    c->gpr[3] = rd8(M + 0x694) ^ 1;
}
static void n_27FDF0(ppu_context* c)
{
    const uint32_t o = (uint32_t)c->gpr[3], M = rd32(o + 0x160);
    JFrame f(c, 0xA0);
    if (rd32(o + 0x258)) c_vcall(c, o, 0x9C); else if (M) { c->gpr[3] = M; n_0285A0(c); } else c_do(c, o);
    const uint64_t r = c->gpr[3]; if ((uint32_t)r == 1) { c_state(c, o); if (c_shown(o)) { c_cloth(rd32(o + 0x11C)); c_after(o + 0x138); } } c->gpr[3] = r;
}
static void n_4BBFA8(ppu_context* c) { c->gpr[3] -= 0xA0; n_27FDF0(c); }
static void n_4D1288(ppu_context* c) { const uint32_t o = (uint32_t)c->gpr[3] - 0xA0; JFrame f(c, 0x90); c_do(c, o); const uint64_t r = c->gpr[3]; c_state(c, o); c->gpr[3] = r; }
inline void c_w16(uint32_t ea, uint32_t v) { if (__builtin_expect(!g_v243a_stflag[ea >> 7], 1)) { const uint16_t h = _byteswap_ushort((uint16_t)v); memcpy(vm_base + ea, &h, 2); } else vm_write16(ea, v); }
inline void c_wf(uint32_t ea, float f) { uint32_t u; memcpy(&u, &f, 4); wk_w32(ea, u); }
inline __m128i c_half(V f)   /* func_00389BB0, func_00387790: 16 bit floats, the smallest and largest held at the ends */
{
    const __m128i v = _mm_castps_si128(f), r = _mm_or_si128(_mm_slli_epi32(v, 19), _mm_srli_epi32(v, 13)), e = _mm_and_si128(r, _mm_set1_epi32(0x3FC00));
    const __m128i x = _mm_and_si128(_mm_min_epi32(_mm_max_epi32(_mm_add_epi32(e, _mm_set1_epi32(-0x1C000)), _mm_set1_epi32(0x400)), _mm_set1_epi32(0x7C00)), _mm_cmpgt_epi32(e, _mm_setzero_si128()));
    return _mm_or_si128(x, _mm_or_si128(_mm_and_si128(r, _mm_set1_epi32(0x3FF)), _mm_and_si128(_mm_srli_epi32(v, 16), _mm_set1_epi32(0x8000))));
}
inline void c_half3(uint32_t ea, V f) { alignas(16) uint32_t h[4]; _mm_store_si128((__m128i*)h, c_half(f)); c_w16(ea, h[0]); c_w16(ea + 2, h[1]); c_w16(ea + 4, h[2]); }
inline void c_pack(uint32_t o, uint32_t d)   /* func_000C1620: turn, size and shape of an object for the picture */
{
    c_half3(d + 2, ldg(o + 0x1D0)); const float l = jlen(jlen2(ldg(o + 0xD0))); c_w16(d + 8, (uint32_t)_mm_cvtsi128_si32(c_half(_mm_set_ss(l))));
    const uint32_t T = rd32(o + 0x14); switch (rd32(T + 0xC4)) {
    case 2: { const float y = rdf(T + 0xB4), w = y - rdf(T + 0xB0), r = 1.0f / w; c_wf(d + 0x14, (1.0f - r * w) * r + r); c_wf(d + 0x18, y); c_wf(d + 0x1C, rdf(T + 0xC0) * l + 0.0f); }   /* and on into the next */
    [[fallthrough]];
    case 1: { const uint32_t x = rd32(T + 0x90), y = rd32(T + 0x94); wk_w32(d + 0xC, x); wk_w32(d + 0x10, y); break; }
    case 3: wk_w32(d + 0x14, rd32(T + 0x150)); c_half3(d + 0xC, ldg(T + 0x140)); break; }
}
static void n_0C1620(ppu_context* c) { c_pack((uint32_t)c->gpr[3], (uint32_t)c->gpr[4]); }
static void n_497638(ppu_context* c)   /* 00166708 with 00166660 */
{
    const uint32_t o = (uint32_t)c->gpr[3] - 0xA0; JFrame f(c, 0x120); c_do(c, o); c_state(c, o); const uint32_t p = rd32(o + 0x1E0); c_cloth(p); if (c_fn(o, 0x60) == PGM(0xC1620)) c_pack(o, p + 0x70); else { c->gpr[4] = p + 0x70; c_vcall(c, o, 0x60); } c->gpr[3] = 1;
}
static void n_280E28(ppu_context* c) { JFrame f(c, 0x90); c_carry(c, (uint32_t)c->gpr[3]); c->gpr[3] = 1; }
static void n_3546A0(ppu_context* c) { JFrame f(c, 0x90); c_step(c, (uint32_t)c->gpr[3]); c->gpr[3] = 1; }
static void n_355420(ppu_context* c) { JFrame f(c, 0xD0); c_place(c, (uint32_t)c->gpr[3]); }
static void n_219BA8(ppu_context* c) { JFrame f(c, 0x90); c_place2(c, (uint32_t)c->gpr[3]); }
static void n_3559D0(ppu_context* c) { const uint32_t r = (uint32_t)c->gpr[3]; V m[4]; c_turn((uint32_t)c->gpr[4], m); for (uint32_t i = 0; i < 4; i++) c_stv(r + 16 * i, m[i]); }
