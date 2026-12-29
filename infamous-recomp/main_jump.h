#include "ps3emu/region_addr.h"
/* Included by main_native.cpp only. The jump assist, written by hand, same results bit for bit. While Cole is in the air the game looks for the edge he will land on:
 * for every edge near his path 00389200 looks for the best place along that edge, and each place tried is scored by 001C0C00 -> 001B7070.
 * Here: 001C1D18 (where a place on an edge is at a time), 001C1EF8 (how fast it moves), 001C46C8 (a place some way further along the edge),
 * 001C66B8 (the frame of a place: forward, side, up, position).
 * An edge {object, edge list, number}; a place {along, ?, ?, angle}. Edge kinds: 0 a point, 1 a line of points, 2 a curve (its points by the original). */
void func_001C1D18(ppu_context*); void func_001C1EF8(ppu_context*); void func_001C46C8(ppu_context*); void func_001C66B8(ppu_context*); void func_00284008(ppu_context*); void func_00286658(ppu_context*);
void func_00353A80(ppu_context*); void func_00389200(ppu_context*); void func_001C0C00(ppu_context*); void func_001B7070(ppu_context*); void func_001C1990(ppu_context*); void func_0037CA98(ppu_context*); void func_00388588(ppu_context*);
PORT_LOCAL_NS {
using V = __m128;
inline V jspl(V v, int i) { return i == 0 ? _mm_shuffle_ps(v, v, 0) : i == 1 ? _mm_shuffle_ps(v, v, 0x55) : i == 2 ? _mm_shuffle_ps(v, v, 0xAA) : _mm_shuffle_ps(v, v, 0xFF); }
inline V jmad(V a, V b, V c) { return _mm_add_ps(_mm_mul_ps(a, b), c); }
inline V jxyz(V v) { return _mm_and_ps(v, _mm_castsi128_ps(_mm_setr_epi32(-1, -1, -1, 0))); }
inline V jw1(V v) { return _mm_blend_ps(v, _mm_set1_ps(1.0f), 8); }
inline V jrot(V v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(1, 0, 2, 1)); }   /* y z x y */
inline V jcross(V a, V b) { return jrot(_mm_sub_ps(jmad(a, jrot(b), _mm_setzero_ps()), _mm_mul_ps(jrot(a), b))); }
inline V jdir(const V* m, V p) { return jmad(m[2], jspl(p, 2), jmad(m[1], jspl(p, 1), jmad(m[0], jspl(p, 0), _mm_setzero_ps()))); }
inline V jpoint(const V* m, V p) { return _mm_add_ps(jdir(m, p), m[3]); }
inline float j0(V v) { return _mm_cvtss_f32(v); }
inline float j1(V v) { return _mm_cvtss_f32(_mm_shuffle_ps(v, v, 0x55)); }
inline float j2(V v) { return _mm_cvtss_f32(_mm_shuffle_ps(v, v, 0xAA)); }
inline float jfb(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
inline uint32_t jbf(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
inline float jlen2(V d) { const V q = _mm_add_ps(_mm_mul_ps(d, d), _mm_setzero_ps()); return (j0(q) + j1(q)) + j2(q); }
inline float jrsq(float l) { const float r = 1.0f / sqrtf(l), y = 1.0f - l * (r * r + 0.0f); return y * (r * 0.5f + 0.0f) + r; }   /* estimate and one step, as the original */
inline float jrec(float l) { const float r = 1.0f / l; return (1.0f - r * l) * r + r; }
inline float jlen(float l) { const float x = jrsq(l) * l + 0.0f; return l > 1.17549435e-38f ? x : 0.0f; }
inline int32_t jtrunc(float f) { return f != f ? INT32_MIN : f >= 2147483647.0f ? INT32_MAX : f <= -2147483648.0f ? INT32_MIN : (int32_t)f; }
struct JFrame { ppu_context* c; uint64_t sp; uint32_t b; JFrame(ppu_context* x, uint32_t n) : c(x), sp(x->gpr[1]) { b = (uint32_t)sp - n; vm_write64(b, sp); c->gpr[1] = sp - n; } ~JFrame() { c->gpr[1] = sp; } };
inline void jvcall(ppu_context* c, uint32_t obj, uint32_t slot) { const uint32_t d = rd32(rd32(obj) + slot); c->ctr = rd32(d); c->gpr[2] = rd32(d + 4); ps3_indirect_call(c); drain(c); c->gpr[2] = PGM(0x0078BFC0ULL); }
struct JP { uint32_t w[4]; float f(int i) const { return jfb(w[i]); } };   /* a place on an edge */
inline JP jp_rd(uint32_t a) { return { { rd32(a), rd32(a + 4), rd32(a + 8), rd32(a + 12) } }; }
inline void jp_wr(uint32_t a, const JP& p) { for (int i = 0; i < 4; i++) vm_write32(a + 4 * i, p.w[i]); }
struct JE { uint32_t obj, def, kind, k; bool on; uint32_t at; };   /* on: the edge has a number; k: which part of the object it moves with */
inline JE je_rd(uint32_t e, bool force = false)
{
    JE r; r.at = e; r.obj = rd32(e); const uint32_t n = rd32(e + 8); r.on = n != 0; if (!n && !force) { r.def = 0; r.kind = 0; r.k = 0xFFFFFFFF; return r; }
    const uint32_t l = rd32(e + 4), d = rd32(rd32(l + 4)) + (n - rd32(l + 0x10)) * 40; r.def = rd32(d + 0xC); r.kind = rd32(d + 8); r.k = rd32(d + 4); return r;
}
/* the placement of an object (or one of its parts) at a time. During one search nothing moves and only a few times come up, so each is worked out once */
struct JM { uint32_t obj, t, k, what; V m[4]; };
struct JMemo { int depth, n, last; JM e[32]; };
thread_local JMemo t_jm; thread_local int t_jhd;
struct JScope { JScope() { if (!t_jm.depth++) { t_jm.n = 0; t_jhd = 0; } } ~JScope() { t_jm.depth--; } };
const V* jplace(ppu_context* c, uint32_t obj, float t, uint32_t k, V* tmp, uint32_t what = 0x44)   /* 44: placement, 50: how it moves */
{
    JMemo& J = t_jm; const uint32_t tb = jbf(t);
    if (J.depth) for (int i = J.n - 1; i >= 0; i--) { const JM& e = J.e[i]; if (e.t == tb && e.obj == obj && e.k == k && e.what == what) return e.m; }
    V* const m = J.depth && J.n < 32 ? J.e[J.n].m : tmp;
    { JFrame f(c, 0xC0); c->gpr[3] = f.b + 0x70; c->gpr[4] = obj; if (what == 0x44) { c->fpr[1] = t; c->gpr[6] = (uint64_t)(int64_t)(int32_t)k; } else c->gpr[5] = (uint64_t)(int64_t)(int32_t)k; jvcall(c, obj, what); for (int i = 0; i < 4; i++) m[i] = ldg(f.b + 0x70 + 16 * i); }
    if (m != tmp) { JM& e = J.e[J.n++]; e.obj = obj; e.t = tb; e.k = k; e.what = what; }
    return m;
}
inline V jline(uint32_t def, float at)   /* 001BFDE0: the point of a line of points */
{
    int32_t i = jtrunc(at); const int32_t n2 = (int32_t)rd32(def + 0x60) - 2; if (i > n2) i = n2; const uint32_t p = rd32(def + 0x5C); const float f = (float)((double)at - (double)(float)i), g = 1.0f - f;
    return jmad(ldg(p + (uint32_t)i * 16), _mm_set1_ps(g), jmad(ldg(p + (uint32_t)(i + 1) * 16), _mm_set1_ps(f), _mm_setzero_ps()));
}
inline bool jplain(const JE& e) { return !e.on || e.kind <= 2; }
void jcurve(ppu_context* c, const JE& e, float at, V& v) { JFrame f(c, 0x90); c->gpr[3] = c->gpr[5] = e.def; c->gpr[6] = f.b + 0x70; c->gpr[7] = 0; c->fpr[1] = at; func_001C1990(c); drain(c); v = ldg(f.b + 0x70); }   /* a curve point: the original */
V jpos(ppu_context* c, const JE& e, const JP& p, float t)   /* 001C1D18; only for jplain edges */
{
    V v;
    if (!e.on) v = _mm_setr_ps(p.f(0), p.f(1), p.f(2), p.f(2));
    else if (e.kind == 0) v = ldg(e.def + 0x30); else if (e.kind == 2) jcurve(c, e, p.f(0), v);
    else { const V m[4] = { ldg(e.def), ldg(e.def + 0x10), ldg(e.def + 0x20), ldg(e.def + 0x30) }; v = jpoint(m, jline(e.def, p.f(0))); }
    if (!e.obj) return v;
    V tmp[4]; return jpoint(jplace(c, e.obj, t, e.k, tmp), v);
}
V jvel(ppu_context* c, const JE& e, const JP& p)   /* 001C1EF8 */
{
    if (!e.obj) return _mm_setzero_ps();
    V tmp[4]; const V q = jpos(c, e, p, 0.0f); return jw1(jpoint(jplace(c, e.obj, 0.0f, e.k, tmp, 0x50), q));
}
JP jstep(ppu_context* c, const JE& e, JP p, float dist)   /* 001C46C8; curves by the original */
{
    if (e.kind == 2) { JFrame f(c, 0xA0); jp_wr(f.b + 0x70, p); c->gpr[3] = f.b + 0x80; c->gpr[4] = e.at; c->gpr[5] = f.b + 0x70; c->fpr[1] = dist; func_001C46C8(c); drain(c); return jp_rd(f.b + 0x80); }
    if (e.kind != 1 || dist == 0.0f) return p;
    V o[4], l[4]; { const uint32_t a = rd32(e.obj + 0xF8) + (e.k + 1) * 64; for (int i = 0; i < 4; i++) o[i] = ldg(a + 16 * i); }
    for (int i = 0; i < 4; i++) l[i] = jdir(o, ldg(e.def + 16 * i)); l[3] = _mm_add_ps(l[3], o[3]);
    const uint32_t pts = rd32(e.def + 0x5C); const int32_t n = (int32_t)rd32(e.def + 0x60); const bool loop = vm_base[e.def + 0x50] != 0;
    const float at = p.f(0); int32_t i = jtrunc(at); if (i > n - 2) i = n - 2; float fr = at - (float)i;
    auto pt = [&](int32_t j) { return jpoint(l, ldg(pts + (uint32_t)j * 16)); };
    if (dist > 0.0f) {
        V prev = pt(i);
        for (;;) {
            int32_t j = i + 1; if (n - 1 <= i) { if (!loop) { p.w[0] = jbf((float)i); return p; } i = 0; j = 1; }
            const V q = pt(j); const float len = jlen(jlen2(_mm_sub_ps(q, prev))); prev = q;
            const float left = (1.0f - fr) * len + 0.0f, go = jrec(len) * dist + 0.0f;
            if (fr + go < 1.0f) { p.w[0] = jbf(((float)i + fr) + go); return p; }
            dist = (float)(dist - left); fr = 0.0f; i = j;
        }
    }
    V prev = pt(i + 1);
    for (;;) {
        if (i < 0) { if (!loop) { p.w[0] = 0; return p; } i = n - 2; }
        const V q = pt(i); const float len = jlen(jlen2(_mm_sub_ps(q, prev))); prev = q;
        const float left = fr * len + 0.0f, go = jrec(len) * dist + 0.0f;
        if (!(fr + go < 0.0f)) { p.w[0] = jbf(((float)i + fr) + go); return p; }
        dist = (float)(dist + left); fr = 1.0f; i--;
    }
}
inline void jsincos(float a, float& s, float& c)
{
    const float q = a * 0.636619747f + 0.0f, k0 = q + copysignf(0.5f, q); const int32_t k = k0 != k0 ? 0 : jtrunc(k0); const float fk = (float)k;
    float r = a - fk * jfb(0x3FC90FDA); r = r - fk * jfb(0x33A22169); const float z = r * r + 0.0f;
    const float co = ((z * jfb(0xBAB24993) + jfb(0x3D2AA036)) * z + jfb(0xBEFFFFDF)) * z + 1.0f, si = ((z * jfb(0xB94C8C6E) + jfb(0x3C088342)) * z + jfb(0xBE2AAAA1)) * (z * r + 0.0f) + r;
    s = k & 1 ? co : si; if (k & 2) s = -s; const int32_t k1 = (k & 3) + 1; c = k1 & 1 ? co : si; if (k1 & 2) c = -c;
}
V jturn(V up, V d, float ang)   /* d turned about up */
{
    float s, co; jsincos(ang, s, co); const V z = _mm_setzero_ps(), a = jmad(up, _mm_set1_ps(s), z), b = _mm_sub_ps(z, a); alignas(16) float p[4], q[4]; _mm_store_ps(p, a); _mm_store_ps(q, b);
    const V k = _mm_set1_ps(1.0f - co);
    const V r0 = jmad(jmad(up, jspl(up, 0), z), k, _mm_setr_ps(co, p[2], q[1], 0)), r1 = jmad(jmad(up, jspl(up, 1), z), k, _mm_setr_ps(q[2], co, p[0], 0)), r2 = jmad(jmad(up, jspl(up, 2), z), k, _mm_setr_ps(p[1], q[0], co, 0));
    return jmad(r2, jspl(d, 2), jmad(r1, jspl(d, 1), jmad(r0, jspl(d, 0), z)));
}
inline V jflat(V d)   /* level direction, or x when it has no length */
{
    d = _mm_blend_ps(d, _mm_setzero_ps(), 4); const float l = jlen2(d); if (!(l > 1e-30f)) return _mm_setr_ps(1, 0, 0, 0);
    return jmad(d, _mm_set1_ps(jrsq(l)), _mm_setzero_ps());
}
inline int jframe_how(uint32_t kind)   /* 0 plain, 1 along the edge, 2 across it, 3 the original, 4 a rail */
{
    switch (kind) { case 0x80: case 0x100: case 0x200: case 0x400: case 0x800: case 0x1000: case 0x4000: return 2; case 2: case 4: case 8: case 0x10: case 0x20: case 0x40: return 1; case 0x2000: return 4; case 1: case 0x8000: case 0x40000: return 3; } return 0;
}
inline bool jframe_ok(const JE& e, const JE& f, int how) { return how != 3 && jplain(e) && (how == 0 || f.kind <= 2); }
uint32_t jflag(ppu_context* c, uint32_t ed, const JE& f, uint32_t pl, uint32_t kind);
void jframe(ppu_context* c, V* out, const JE& e, const JE& f, uint32_t pl, uint32_t kind, float t)   /* 001C66B8. f: the edge read even without a number */
{
    const JP p = jp_rd(pl); V up = _mm_setr_ps(0, 0, 1, 0); const V pos = jpos(c, e, p, t), z = _mm_setzero_ps(); V x = _mm_setr_ps(1, 0, 0, 0); const int how = jframe_how(kind);
    if (how == 2 && f.kind == 0) {
        V tmp[4] = { x, _mm_setr_ps(0, 1, 0, 0), up, z }; const V* m = tmp; if (e.obj) m = jplace(c, e.obj, t, f.k, tmp);
        x = jturn(up, jxyz(jflat(jdir(m, jxyz(ldg(f.def))))), p.f(3));
    } else if (how) {
        const uint32_t K = rd32(rd32(PGM(0x0078BFC0) - 0x7D00) - 0x8000); const JP a = jstep(c, f, p, rdf(K + 0x78)), b = jstep(c, f, p, rdf(K + 0x7C)); const V pa = jpos(c, e, a, t), pb = jpos(c, e, b, t); V d = _mm_sub_ps(pb, pa);
        if (how == 4) {   /* up is along the rail, forward the side the rail allows */
            const uint32_t h = jflag(c, e.at, f, pl, kind); float l = jlen2(d); if (l > 1e-30f) up = jxyz(jmad(d, _mm_set1_ps(jrsq(l)), z));
            V tmp[4] = { x, _mm_setr_ps(0, 1, 0, 0), _mm_setr_ps(0, 0, 1, 0), z }; const V* m = tmp; if (e.obj) m = jplace(c, e.obj, t, f.k, tmp);
            d = jcross(jcross(up, jdir(m, jxyz(ldv(vm_base + h + 0x20)))), up); l = jlen2(d); d = l > 1e-30f ? jmad(d, _mm_set1_ps(jrsq(l)), z) : x;
        } else d = jflat(d);
        if (how == 2) d = jcross(up, d); x = jturn(up, jxyz(d), p.f(3));
    }
    out[0] = jxyz(x); out[1] = jxyz(jcross(up, x)); out[2] = up; out[3] = jw1(pos);
}
}
static void n_1C1D18(ppu_context* c) { const JE e = je_rd((uint32_t)c->gpr[3]); if (!jplain(e)) { func_001C1D18(c); drain(c); return; } stvr(c, 2, jpos(c, e, jp_rd((uint32_t)c->gpr[4]), (float)c->fpr[1])); }
static void n_1C1EF8(ppu_context* c) { const JE e = je_rd((uint32_t)c->gpr[3]); if (!jplain(e)) { func_001C1EF8(c); drain(c); return; } stvr(c, 2, jvel(c, e, jp_rd((uint32_t)c->gpr[4]))); }
static void n_1C46C8(ppu_context* c) { const JE e = je_rd((uint32_t)c->gpr[4], true); if (e.kind == 2) { func_001C46C8(c); drain(c); return; } jp_wr((uint32_t)c->gpr[3], jstep(c, e, jp_rd((uint32_t)c->gpr[5]), (float)c->fpr[1])); }
static void n_1C66B8(ppu_context* c)
{
    const JE e = je_rd((uint32_t)c->gpr[4]), f = e.on ? e : je_rd((uint32_t)c->gpr[4], true); const uint32_t kind = (uint32_t)c->gpr[6]; if (!jframe_ok(e, f, jframe_how(kind))) { func_001C66B8(c); drain(c); return; }
    const uint64_t out = c->gpr[3]; V m[4]; jframe(c, m, e, f, (uint32_t)c->gpr[5], kind, (float)c->fpr[1]); for (int i = 0; i < 4; i++) stg((uint32_t)out + 16 * i, m[i]); c->gpr[3] = out;
}
/* ---- the search along one edge */
PORT_LOCAL_NS {
inline uint32_t jslot0(uint32_t obj) { return rd32(rd32(rd32(obj))); }
inline int jcmp(int n, uint32_t a, uint32_t b) { for (int i = 0; i < n; i++) { const float x = rdf(a + 4 * i), y = rdf(b + 4 * i); if (x < y) return -1; if (x > y) return 1; } return 0; }   /* 00387AD0 */
}
/* ---- 001B7070: the score of one place. Cole's flight to it is worked out for one or two hand points, then what is missing to reach it:
 * score[0] too low, [1] side speed, [2] too far, [3] too late, [4] the rest, [5] the edge does not allow it here. */
void func_001BFA78(ppu_context*); void func_001C39D8(ppu_context*); void func_001C31E8(ppu_context*); void func_001C3CC0(ppu_context*); void func_001B5D80(ppu_context*);
void func_003840B0(ppu_context*); void func_003885C0(ppu_context*); void func_00444650(ppu_context*); void func_004454A8(ppu_context*); void func_00445D90(ppu_context*); void func_00444270(ppu_context*);
PORT_LOCAL_NS {
inline float jcallf(ppu_context* c, void (*fn)(ppu_context*), float a, float b) { JFrame f(c, 0x80); c->fpr[1] = a; c->fpr[2] = b; fn(c); drain(c); return (float)c->fpr[1]; }
inline bool jfin(float x) { return (jbf(x) & 0x7F800000) != 0x7F800000; }
inline bool jexp1(float x, int add, float& out)   /* 00445838: e^x * 2^add; false: the rare cases */
{
    if (!(x >= -229.0f && x <= 229.0f)) return false;
    float q = x * jfb(0x3FB8AA3B); q = (q < 0.0f ? -0.5f : 0.5f) + q; const int n = (int16_t)jtrunc(q); const float f = (float)n, r = madd1(f, jfb(0xB3FBE8E8), madd1(f, jfb(0xBF317216), x)); float v = 1.0f;
    if (!(-jfb(0x33000000) < r && r < jfb(0x33000000))) {
        const float z = r * r, p = r * madd1(z, jfb(0x3C085413), 0.5f), k = z * jfb(0x3DCCBF9E); const double lo = ((double)k - (double)p) + 1.0, hi = ((double)k + (double)p) + 1.0; v = (float)(hi / lo);
    }
    const uint32_t u = jbf(v); const int e = (int)(u >> 23 & 255), ne = e + n + add; if (e < 1 || e > 254 || ne < 1 || ne > 254) return false;
    out = jfb((u & 0x807FFFFF) | (uint32_t)ne << 23); return true;
}
struct JEx { float e, s, c; };   /* e^-x, sinh x, cosh x */
JEx jex(ppu_context* c, float x)
{
    JEx r; if (x == 0.0f) { r.e = 1.0f; r.c = 1.0f; r.s = x; return r; }
    if (!jexp1(-x, 0, r.e)) r.e = jcallf(c, func_00444650, -x, 0);
    const float a = fabsf(x); float h; const bool ok = a < 8.0f && jexp1(a, -1, h);
    if (ok) r.c = h + 0.25f / h; else r.c = jcallf(c, func_004454A8, x, 1.0f);
    if (jfb(0x39800000) > a) r.s = a;
    else if (a < jfb(0x3F0C9F54)) { const float z = a * a, k = a * z, d = madd1(z, (float)((double)z * jfb(0x3AF12B62) - (double)jfb(0x3D7A00DC)), 1.0f); r.s = (float)((double)madd1(k, jfb(0x3DD854EC), a) / (double)d); }
    else if (ok) r.s = h + -0.25f / h;
    else { r.s = jcallf(c, func_00445D90, x, 1.0f); return r; }
    if (x < 0.0f) r.s = -r.s; return r;
}
float jatan2(ppu_context* c, float y, float x)   /* 00444270 */
{
    if (!jfin(x) || !jfin(y)) return jcallf(c, func_00444270, y, x);
    unsigned m = 0; if (std::signbit(y)) { m = 8; y = -y; } if (std::signbit(x)) { m ^= 6; x = -x; }
    float q; if (x < y) { m ^= 2; q = x / y; } else q = x == 0.0f ? 0.0f : y / x;
    if (q > jfb(0x3E8930A3)) { const float w = jfb(0x3FDDB3D7), d = q + w; m |= 1; q = (float)((double)q * w - 1.0) / d; }
    const float eps = jfb(0x39800000);
    if (-eps > q || q > eps) { const float z = q * q, k = q * z, d = madd1(z, madd1(z, jfb(0x3DA9942B), jfb(0x3F592AB8)), 1.0f); q = madd1(k, jfb(0x3F03D56A), q) / d; }
    static const uint32_t T[8] = { 0, 0x3F060A92, 0x3FC90FDB, 0x3F860A92, 0x3FC90FDB, 0x40060A92, 0x40490FDB, 0x40278D36 };
    if (m & 2) q = -q; q = q + jfb(T[m & 7]); return m & 8 ? -q : q;
}
inline float jwrap(ppu_context* c, float a) { return a < -3.14159274f || a > 3.14159274f ? jcallf(c, func_003885C0, a, 0) : a; }
inline V jzz(V v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 2, 1, 0)); }
inline V jld3(uint32_t a) { const float z = rdf(a + 8); return _mm_setr_ps(rdf(a), rdf(a + 4), z, z); }
inline float jsum(V v) { return (j0(v) + j1(v)) + j2(v); }
inline float jmaxf(float a, float b) { return a != a ? a + a : b != b ? b + b : a > b ? a : b > a ? b : std::signbit(a) ? b : a; }
inline float jminf(float a, float b) { return a != a ? a + a : b != b ? b + b : a < b ? a : b < a ? b : std::signbit(a) ? a : b; }
int jquad(float a, float b, float d, float* o)   /* 003886A0: a t^2 + b t + d = 0, smaller one first */
{
    const float a2 = a + a, k = a * -4.0f, disc = madd1(b, b, d * k); if (disc < 0.0f) return 0;
    const float m = b / a2, r = sqrtf(disc) / a2, lo = -m - r, hi = r - m; if (fabsf(r) < jfb(0x38D1B717)) { o[0] = -m; return 1; }
    o[0] = hi; o[1] = lo; if (lo < hi) { o[0] = lo; o[1] = hi; } return 2;
}
bool jcross2(ppu_context* c, V A, V B, float ra, float rb, V P0, V P1, float* o)   /* 003840B0: from where to where, on the way from A to B, the circles ra..rb hold the points P0..P1 */
{
    const V z = _mm_setzero_ps(), d = _mm_sub_ps(B, A); const float l = jlen2(d);
    if (l < jfb(0x38D1B717)) {
        JFrame f(c, 0x100); const uint32_t at = f.b + 0xC0; vm_write64(f.b + 0x90, at); stvr(c, 2, A); stvr(c, 3, B); stvr(c, 4, _mm_set1_ps(ra)); stvr(c, 5, _mm_set1_ps(rb)); stvr(c, 6, P0); stvr(c, 7, P1); vm_write32(at, 0); vm_write32(at + 4, 0);
        func_003840B0(c); drain(c); o[0] = rdf(at); o[1] = rdf(at + 4); return (c->gpr[3] & 0xFF) != 0;
    }
    const float i = jrec(l), s0 = i * jsum(jmad(_mm_sub_ps(P0, A), d, z)) + 0.0f, s1 = i * jsum(jmad(_mm_sub_ps(P1, A), d, z)) + 0.0f, dr = rb - ra, r0 = s0 * dr + ra, r1 = s1 * dr + ra, d1 = r1 - r0;
    const V u = _mm_sub_ps(P0, jmad(_mm_set1_ps(s0), d, A)), w = _mm_sub_ps(_mm_sub_ps(P1, jmad(_mm_set1_ps(s1), d, A)), u);
    const float C = jsum(jmad(u, u, z)) - (r0 * r0 + 0.0f), b = (jsum(jmad(u, w, z)) * 2.0f + 0.0f) - ((r0 * 2.0f + 0.0f) * d1 + 0.0f), a = jsum(jmad(w, w, z)) - (d1 * d1 + 0.0f);
    const int n = jquad(a, b, C, o);
    if (n <= 1) { if (a > 0.0f) return false; o[0] = 0.0f; o[1] = 1.0f; return true; }
    if (a > 0.0f) { if (o[0] > 1.0f || o[1] < 0.0f) return false; o[0] = o[0] >= 0.0f ? o[0] : 0.0f; o[1] = o[1] - 1.0f >= 0.0f ? 1.0f : o[1]; return true; }
    if ((o[0] + o[1]) * 0.5f < 0.5f) { if (o[1] > 1.0f) return false; o[0] = o[1] >= 0.0f ? o[1] : 0.0f; o[1] = 1.0f; return true; }
    if (o[0] < 0.0f) return false; o[1] = o[0] - 1.0f >= 0.0f ? 1.0f : o[0]; o[0] = 0.0f; return true;
}
/* the flags {kinds, ?, angle, angle, limits..} of an edge at a place: 001BF930 */
inline uint32_t jflags(const JE& f, float at, int32_t& n)
{
    if (f.kind == 0) { n = (int32_t)rd32(f.def + 0x44); return rd32(f.def + 0x40); }
    const int32_t i = jtrunc(at), m = (int32_t)rd32(f.def + 0x58); const uint32_t t = rd32(f.def + 0x54); int32_t k = 0; while (k < m - 1 && (int32_t)rd32(t + 12 * (uint32_t)(k + 1)) <= i) k++; if (k >= m - 1) k = m - 2;
    const uint32_t s = t + 12 * (uint32_t)k, a = rd32(s + 4); n = (int32_t)(rd32(s + 0x10) - a); return rd32(f.def + 0x40) + a * 0x2C;
}
uint32_t jflag(ppu_context* c, uint32_t ed, const JE& f, uint32_t pl, uint32_t kind)   /* 001C3CC0 */
{
    if (kind & 1) return rd32(rd32(PGM(0x0078BFC0) - 0x7D04) - 0x7F34);
    int32_t n; const uint32_t p = jflags(f, rdf(pl), n); for (int32_t i = 0; i < n; i++) if (rd32(p + (uint32_t)i * 0x2C) & kind) return p + (uint32_t)i * 0x2C;
    JFrame g(c, 0x80); c->gpr[3] = ed; c->gpr[4] = pl; c->gpr[5] = kind; func_001C3CC0(c); drain(c); return (uint32_t)c->gpr[3];
}
int jranges(ppu_context* c, uint32_t ed, const JE& f, uint32_t pl, uint32_t kind, float R[2][2])   /* 001C3FD0: which angles the place allows, {middle, half width} */
{
    const uint32_t h = jflag(c, ed, f, pl, kind); float w = 0.0f; if (h) { w = rdf(h + 8); if (w < 0.0f) w = kind == 0x400 || kind == 0x1000 || kind == 0x40 ? 10.0f : 0.0f; }
    const float q = 1.57079637f; R[0][1] = R[1][1] = w; R[0][0] = 0.0f;
    if (kind == 2 || kind == 4 || kind == 8) { R[0][0] = q; return 1; } if (kind == 16 || kind == 32 || kind == 64) { R[0][0] = -q; R[1][0] = q; return 2; } if (kind == 1) R[0][1] = 3.14159274f; return 1;
}
float jaim(ppu_context* c, float a, float base, const float R[2][2], int n)   /* 001C0288: the allowed angle nearest to a */
{
    const float t = jwrap(c, a - base); float best = jfb(0x7F7FFFFF), v = 0.0f;
    for (int i = 0; i < n; i++) {
        const float x = jwrap(c, t - R[i][0]), w = R[i][1], lo = -w, y = x > w ? w : (x - lo >= 0.0f ? x : lo), g = R[i][0] + y, d = fabsf(jwrap(c, g - t)); if (best > d) { best = d; v = g; }
    }
    return v;
}
float jspring(ppu_context* c, uint32_t s, float t)   /* 001B5040: where the turn is at a time */
{
    const float z = rdf(s), w = rdf(s + 4), v = rdf(s + 0xC), off = rdf(s + 0x10), a = jwrap(c, rdf(s + 8) - off), nw = -w; auto ex = [&](float x) { float r; if (x == 0.0f) return 1.0f; return jexp1(x, 0, r) ? r : jcallf(c, func_00444650, x, 0); };
    if (z < jfb(0x3F800347)) return ex(t * nw) * madd1(t, madd1(a, w, v), a) + off;
    const float q = sqrtf((float)((double)z * z - 1.0)), k1 = w * (q - z), k2 = w * (-z - q), e1 = ex(k1 * t), e2 = ex(k2 * t); return madd1(a, e1, ((a * k1 - v) / (k2 - k1)) * (e1 - e2)) + off;
}
struct JPt { V p; float w, t; V a; float la; V b; float lb; V at; uint32_t pl[3]; float ang; };   /* a hand point: where on Cole, when; the two reach centres with their limits; where Cole must be */
struct JHands { uint32_t a, kind; int n; V p[2]; }; thread_local JHands t_jh;
bool jhands(ppu_context* c, uint32_t a, uint32_t kind, JPt* P)   /* 001B5D80; the pose does not change during one search */
{
    JHands& H = t_jh;
    if (!(t_jhd && H.a == a && H.kind == kind)) {
        JFrame f(c, 0x700); const uint32_t l = f.b + 0x80; vm_write32(l, l + 0x10); vm_write32(l + 4, 0); c->gpr[3] = a; c->gpr[4] = kind; c->gpr[7] = l; stvr(c, 2, ldg(a + 0x10)); func_001B5D80(c); drain(c);
        H.a = a; H.kind = kind; H.n = (int)rd32(l + 4); const uint32_t q = rd32(l); for (int i = 0; i < 2 && i < H.n; i++) H.p[i] = jld3(q + 0x60 * (uint32_t)i);
        t_jhd = t_jm.depth ? 1 : 0;
    }
    for (int i = 0; i < 2 && i < H.n; i++) { P[i].p = H.p[i]; P[i].w = (float)i; } return H.n == 1 || H.n == 2;
}
V jmid(uint32_t kind)   /* 001CB630 */
{
    uint32_t o; switch (kind) { case 0x80: case 0x4000: case 0x10: case 2: o = 0xA8; break; case 0x100: o = 0x98; break; case 4: o = 0x88; break; case 0x2000: o = 0xB8; break; case 0x8000: o = 0xC8; break; default: return _mm_setzero_ps(); }
    return jld3(rd32(rd32(PGM(0x0078BFC0) - 0x7D00) - 0x8000) + o);
}
inline float jmaxd(V a, V b) { const V d = _mm_and_ps(_mm_sub_ps(a, b), _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF))); return jmaxf(jmaxf(j0(d), j1(d)), j2(d)); }
bool jscore(ppu_context* c, uint32_t a, uint32_t ed, uint32_t pl, uint32_t kind, uint32_t sel, uint32_t score, uint32_t res)   /* false: not done, for the original */
{
    const JE e = je_rd(ed), f = e.on ? e : je_rd(ed, true); if (!jframe_ok(e, f, jframe_how(kind)) || f.kind > 2 || sel > 1) return false;
    JPt P[3]; if (!jhands(c, a, kind, P)) return false; int n = t_jh.n;
    const V z = _mm_setzero_ps(), pos = ldg(a + 0x30), vel = ldg(a + 0x40), size = ldg(a + 0x10), grav = ldg(a + 0x50); JFrame fr(c, 0x100); const uint32_t gp = fr.b + 0x80; memcpy(vm_base + gp, vm_base + pl, 16);
    if (e.on) {
        int32_t m; uint32_t all = 0; const uint32_t q = jflags(f, rdf(pl), m); for (int32_t i = 0; i < m; i++) all |= rd32(q + (uint32_t)i * 0x2C);
        if (!(all & 0xFFFE & kind)) { c->gpr[3] = ed; c->gpr[4] = pl; c->gpr[5] = kind; c->gpr[6] = gp; func_001C39D8(c); drain(c); const float s5 = rdf(score + 0x14); c->gpr[3] = ed; c->gpr[4] = gp; c->gpr[5] = pl; func_001C31E8(c); drain(c); wf(score + 0x14, s5 + fabsf((float)c->fpr[1])); }
    }
    if (res) {
        const uint32_t o = rd32(ed), old = rd32(res);
        if (o != old) { if (old) { c->gpr[3] = old + 8; c->gpr[4] = res; func_0037CA98(c); drain(c); } vm_write32(res, o); if (o) { c->gpr[3] = o + 8; c->gpr[4] = res; func_0037CC78(c); drain(c); } }
        vm_write32(res + 8, rd32(ed + 8)); vm_write32(res + 4, rd32(ed + 4)); vm_write32(res + 0x10, rd32(a + 0xC0)); memcpy(vm_base + res + 0x18, vm_base + gp, 16); vm_write32(res + 0xC, kind);
    }
    auto same = [&](uint32_t x, uint32_t k) { return rd32(ed) == rd32(x) && rd32(ed + 8) == rd32(x + 8) && rd32(k) == kind; };
    int32_t until = (int32_t)rd32(a + 0x88); float slack = 0.0f; if (same(a + 0xA4, a + 0xB0)) { slack = 25.0f; until = (int32_t)rd32(a + 0xB4); } if (same(a + 0x90, a + 0x9C)) { const int32_t u = (int32_t)rd32(a + 0xA0); if (until < u) until = u; }
    vm_write32(gp + 0xC, 0); const JP p = jp_rd(gp);
    const V rp = _mm_sub_ps(pos, jpos(c, e, p, 0.0f)), rv = _mm_sub_ps(vel, jvel(c, e, p)); const float gz = j2(grav), vz = j2(rv), top = jmaxf(jrec(gz) * (0.0f - vz) + 0.0f, 0.0f);   /* top of the flight */
    const V up = jmad(_mm_set1_ps(top * 0.5f + 0.0f), rv, rp); V off = z;
    {
        V p0 = P[0].p, p1 = n > 1 ? P[1].p : p0, q0 = _mm_add_ps(up, p0), q1 = _mm_add_ps(up, p1); const float hi = jmaxf(j2(q0), j2(q1)), lo = jminf(j2(q0), j2(q1));
        if (0.0f > hi) { if (!(-slack < hi)) { wf(score, 1.0f - hi); return true; } const float d = 0.0f - hi; off = _mm_setr_ps(0, 0, d, d); if (j2(p0) > j2(p1)) { p0 = _mm_add_ps(p0, off); q0 = _mm_add_ps(q0, off); } else { p1 = _mm_add_ps(p1, off); q1 = _mm_add_ps(q1, off); } }
        if (0.0f > lo) { const float h = j2(q0), k = jrec(h - j2(q1)) * h + 0.0f; JPt& w = P[0.0f > h ? 0 : 1]; w.p = jzz(jmad(_mm_sub_ps(p1, p0), _mm_set1_ps(k), p0)); w.w = k; }
    }
    float R[2][2]; const int nr = jranges(c, ed, f, gp, kind, R); bool two = n == 2; const uint32_t K = rd32(rd32(PGM(0x0078BFC0) - 0x7D0C) - 0x7F80);
    const uint32_t lim = rd32(jflag(c, ed, f, pl, kind) + 0x10) & 0x600; const float L0 = lim == 0x200 ? rdf(K + 0x30) : lim == 0x400 ? rdf(K + 0x20) : 100.0f, L1 = lim == 0x200 ? rdf(K + 0x34) : lim == 0x400 ? rdf(K + 0x24) : 100.0f, L2 = lim == 0x200 ? rdf(K + 0x38) : lim == 0x400 ? rdf(K + 0x28) : 0.0f;
    const float drag = rdf(a + 0x80), run = rdf(a + 0x84); const V endA = ldg(a + 0x60), endB = ldg(a + 0x70), axis = _mm_setr_ps(0, 0, 1, 0);
    V M[4]; float base = 0, last = 0; bool have = false; JEx x = {}; float turn = 0;
    for (int i = 0; i < n; i++) {
        JPt& h = P[i]; float o[2]; const float t = jquad(gz * 0.5f + 0.0f, vz, j2(rp) + j2(h.p), o) == 2 ? o[sel] : top; h.t = t;
        if (!have || jbf(last) != jbf(t)) {
            jframe(c, M, e, f, gp, kind, t); base = jatan2(c, j1(M[0]), j0(M[0])); x = jex(c, drag * t); last = t; have = true;
            const V d = _mm_sub_ps(M[3], pos); const float dx = j0(d), dy = j1(d);
            turn = !(kind & 0x1249) && !(jlen((dx * dx + 0.0f) + (dy * dy + 0.0f)) < 15.0f) ? jatan2(c, dy, dx) : jspring(c, a + 0xD0, t);
        }
        const float g0 = (x.e * x.s) / drag, g1 = x.e * (x.c + x.s); const V vt = _mm_set1_ps(t), rise = jmad(jmad(_mm_set1_ps(t * 0.5f), grav, vel), vt, pos);
        auto path = [&](V end) { const V q = jmad(end, vt, jmad(pos, _mm_set1_ps(g1), jmad(_mm_sub_ps(vel, end), _mm_set1_ps(g0), z))); return _mm_shuffle_ps(q, rise, _MM_SHUFFLE(2, 2, 1, 0)); };
        h.a = path(endA); h.la = ((1.0f * L0 + 0.0f) + (t * L1 + 0.0f)) + ((t * t) * L2 + 0.0f); h.b = path(endB); h.lb = (t - g0) * run;
        h.ang = jaim(c, turn, base, R, nr); for (int k = 0; k < 3; k++) h.pl[k] = p.w[k];
        h.at = _mm_sub_ps(M[3], jturn(axis, jxyz(jdir(M, jxyz(h.p))), h.ang));
        if (i != n - 1 || !two) continue;
        float u[2] = { 0.0f, 1.0f }, v[2] = { 0.0f, 1.0f }; two = false; const JPt &A = P[0], &B = P[1];
        if (!(0.00999999978f > jmaxd(A.a, B.a)) && !jcross2(c, A.a, B.a, slack + A.la, slack + B.la, A.at, B.at, u)) continue;
        if (!(0.00999999978f > jmaxd(A.b, B.b)) && !jcross2(c, A.b, B.b, slack + A.lb, slack + B.lb, A.at, B.at, v)) continue;
        float lo = u[0] - v[0] >= 0.0f ? u[0] : v[0]; const float hi = u[1] - v[1] >= 0.0f ? v[1] : u[1]; if (lo > hi) continue;
        const V d = _mm_sub_ps(B.p, A.p), m = _mm_sub_ps(jmad(size, jmid(kind), z), A.p); const float s = jrec(jsum(jmad(d, d, z))) * jsum(jmad(m, d, z)) + 0.0f;
        if (!(lo > s)) lo = hi - s >= 0.0f ? s : hi;
        P[2].p = jzz(jmad(d, _mm_set1_ps(lo), A.p)); P[2].w = lo; n = 3;
    }
    const JPt& l = P[n - 1]; auto miss = [&](V q, float r) { const V d = _mm_sub_ps(q, l.at); const float g = jlen((j0(d) * j0(d) + 0.0f) + (j1(d) * j1(d) + 0.0f)); return (g - r) - slack; };
    float v = miss(l.b, l.lb); if (v > 0.0f) { wf(score + 4, v + 1.0f); return true; }
    v = miss(l.a, l.la); if (v > 0.0f) { wf(score + 8, v + 1.0f); return true; }
    const uint32_t when = (uint32_t)jtrunc(madd1(l.t, 1440.0f, 0.5f)) + rd32(rd32(rd32(PGM(0x0078BFC0) - 0x7D0C) - 0x7F90) + 4); const float late = (float)(int32_t)((uint32_t)until - when) * jfb(0x3A360B61);
    if (late > 0.0f) { wf(score + 0xC, late + 1.0f); return true; }
    if (kind == 0x2000) v = madd1(fabsf((float)(int32_t)(when - rd32(a + 0xBC)) * jfb(0x3A360B61)), 500.0f, v);
    wf(score + 0x10, v); if (!res) return true;
    for (int k = 0; k < 3; k++) vm_write32(res + 0x18 + 4 * k, l.pl[k]); wf(res + 0x24, l.ang); vm_write32(res + 0x14, when);
    const V i = _mm_div_ps(_mm_set1_ps(1.0f), size), r = jmad(_mm_sub_ps(_mm_set1_ps(1.0f), _mm_mul_ps(i, size)), i, i); stg(res + 0x30, jmad(r, _mm_sub_ps(l.p, off), z)); return true;
}
}
void func_001B7070(ppu_context*);
static void n_1B7070(ppu_context* c) { if (!jscore(c, (uint32_t)c->gpr[3], (uint32_t)c->gpr[4], (uint32_t)c->gpr[5], (uint32_t)c->gpr[6], (uint32_t)c->gpr[7] & 0xFF, (uint32_t)c->gpr[8], (uint32_t)c->gpr[9])) { func_001B7070(c); drain(c); } }
static void jtry(ppu_context* c, uint32_t s, float at, uint32_t score, uint32_t res)   /* 001C0C00: scorer s, place, six numbers out, details out (0: not wanted) */
{
    const JScope scope; for (int i = 0; i < 6; i++) vm_write32(score + 4 * i, 0);
    if (res) {
        if (const uint32_t o = rd32(res)) { JFrame f(c, 0x80); c->gpr[3] = o + 8; c->gpr[4] = res; func_0037CA98(c); drain(c); }
        memset(vm_base + res, 0, 0x50); vm_write32(res + 0x10, 0xFFFFFFFF);
    }
    float x = at;
    if (vm_base[s + 0x41]) { JFrame f(c, 0x80); c->fpr[1] = at; c->fpr[2] = rdf(s + 0x30); func_00388588(c); drain(c); x = (float)c->fpr[1]; }
    else { const float lo = rdf(s + 0x20), hi = rdf(s + 0x30); if (at < lo) x = lo; else if (at > hi) x = hi; if (at < lo || at > hi) wf(score + 0x14, fabsf(at - x) + 1.0f); }
    wf(s + 0x10, x); vm_write32(s + 0x1C, 0);
    if (jscore(c, rd32(s + 8), rd32(s + 4), s + 0x10, rd32(s + 0xC), vm_base[s + 0x40], score, res)) return;
    JFrame f(c, 0x80); c->gpr[3] = rd32(s + 8); c->gpr[4] = rd32(s + 4); c->gpr[5] = s + 0x10; c->gpr[6] = rd32(s + 0xC); c->gpr[7] = vm_base[s + 0x40]; c->gpr[8] = score; c->gpr[9] = res; func_001B7070(c); drain(c);
}
static void n_1C0C00(ppu_context* c) { jtry(c, (uint32_t)c->gpr[3], (float)c->fpr[1], (uint32_t)c->gpr[5], (uint32_t)c->gpr[6]); }
static void n_389200(ppu_context* c)   /* three places first, outwards while it gets better, then closing in by the golden section */
{
    const uint32_t s = (uint32_t)c->gpr[3], out = (uint32_t)c->gpr[7], outs = (uint32_t)c->gpr[8]; const int n = (int)c->gpr[4];
    if (jslot0(s) != PGM(0x1C0DA8) || n != 6) { func_00389200(c); drain(c); return; }
    const JScope scope; JFrame fr(c, 0x100); uint32_t lo = fr.b + 0x70, mid = fr.b + 0x90, hi = fr.b + 0xB0, t = fr.b + 0xD0; const float G = 1.61803401f, S = 0.381969988f;
    auto go = [&](float x, uint32_t to) { jtry(c, s, x, to, 0); };
    const float step = (float)c->fpr[2]; float x = (float)c->fpr[1], a = step, b = step;   /* a, b: how far the neighbours are */
    go(x - step, lo); go(x, mid); go(x + step, hi);
    while (jcmp(n, lo, mid) < 0) { const uint32_t w = hi; hi = mid; mid = lo; lo = w; x = x - a; b = a; a = b * G; go(x - a, lo); }
    while (jcmp(n, hi, mid) < 0) { const uint32_t w = lo; lo = mid; mid = hi; hi = w; x = x + b; a = b; b = a * G; go(x + b, hi); }
    for (;;) {
        const float m = fabsf(x), d = (float)(m - 1.0f) >= 0.0f ? m : 1.0f; if ((a + b) / d < 9.99999975e-05f) break;
        if (a > b) { const float k = a * S; go(x - k, t); const bool y = jcmp(n, t, mid) < 0; if (y) { std::swap(hi, mid); std::swap(mid, t); x = x - k; b = k; a = a - k; } else { std::swap(lo, t); a = k; } }
        else { const float k = b * S; go(x + k, t); const bool y = jcmp(n, t, mid) < 0; if (y) { std::swap(lo, mid); std::swap(mid, t); x = x + k; a = k; b = b - k; } else { std::swap(hi, t); b = k; } }
    }
    if (out) wf(out, x); if (outs) memcpy(vm_base + outs, vm_base + mid, 24);
}
/* ---- 001C5E30: all edges near a box. r3 the list of objects with edges, r4 the box, v2 a time (an object may move that long), r7 the result {array, count, ?, room}: {object, edges, taken flag} each.
 * An object's edges are split in parts {place, end, low corner, high corner}, 0x20 bytes each, every part and every edge with its own box. */
void func_001C5E30(ppu_context*); void func_00355280(ppu_context*); void func_0037CC78(ppu_context*);
PORT_LOCAL_NS {
inline bool jown(uint32_t body) { return rd32(rd32(rd32(body) + 0x50)) == PGM(0x286658); }
inline bool jstill(uint32_t on, uint32_t part)   /* 00286658 gives nothing for this part: the whole object without a mover, or a joint without two poses at different times */
{
    if (!jown(on)) return false; if (part == 0xFFFFFFFFu) return !rd32(on + 0xF4) && !rd32(on + 0x1C);
    const uint32_t n = rd32(on + 0x188), was = on + 0x190 + (1 - n) * 96, now = on + 0x190 + n * 96, K = rd32(PGM(0x0078BFC0) - 0x7C0C); if (rd32(was + 0x40) == 0xFFFFFFFFu) return true;
    return (float)(int32_t)(rd32(now + 0x44) - rd32(was + 0x44)) * rdf(K - 0x7F40) < rdf(K - 0x7F38);
}
V jmove(ppu_context* c, uint32_t body)   /* 00355280: how fast the object moves; nothing that moves it and nothing it hangs on = 0 */
{
    if (!rd32(body + 0xF4) && jown(body)) { const uint32_t on = rd32(body + 0x1C); if (!on || jstill(on, rd32(body + 0x60))) return _mm_setr_ps(0, 0, 0, 1); }
    JFrame f(c, 0x80); c->gpr[3] = body; func_00355280(c); drain(c); return ldv(&c->vr[2]);
}
struct JBox { V lo, hi; };
inline bool jover(V alo, V ahi, V blo, V bhi) { return (_mm_movemask_ps(_mm_and_ps(_mm_cmpgt_ps(ahi, blo), _mm_cmpgt_ps(bhi, alo))) & 7) == 7; }
inline JBox jlocal(const JBox& b, uint32_t m, V one)   /* the box as seen from a part: inverse placement, then 00385700 */
{
    const V z = _mm_setzero_ps(), a0 = ldg(m), a1 = ldg(m + 0x10), a2 = ldg(m + 0x20), a3 = _mm_sub_ps(z, ldg(m + 0x30));
    const V c01 = jcross(a0, a1), c20 = jcross(a2, a0), c12 = jcross(a1, a2); const V q = jmad(c01, a2, z); const V det = _mm_set1_ps((j0(q) + j1(q)) + j2(q));
    const V h = _mm_unpacklo_ps(c12, c01), l = _mm_unpackhi_ps(c12, c01), g = _mm_unpacklo_ps(c20, z), k = _mm_unpackhi_ps(c20, z); V r0 = _mm_unpacklo_ps(h, g), r1 = _mm_unpackhi_ps(h, g), r2 = _mm_unpacklo_ps(l, k);
    const V t = jmad(r2, jspl(a3, 2), jmad(r1, jspl(a3, 1), jmad(r0, jspl(a3, 0), z))), e = _mm_div_ps(_mm_set1_ps(1.0f), det), i = jxyz(jmad(_mm_sub_ps(one, _mm_mul_ps(e, det)), e, e));
    const V r3 = jmad(t, i, _mm_setr_ps(0, 0, 0, 1)); r0 = jmad(r0, i, z); r1 = jmad(r1, i, z); r2 = jmad(r2, i, z);
    const V cen = jmad(_mm_add_ps(b.lo, b.hi), _mm_set1_ps(0.5f), z), ex = _mm_sub_ps(b.hi, cen), ab = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
    const V p = _mm_add_ps(jmad(r2, jspl(cen, 2), jmad(r1, jspl(cen, 1), jmad(r0, jspl(cen, 0), z))), r3);
    const V w = _mm_add_ps(_mm_add_ps(jmad(jspl(ex, 0), _mm_and_ps(r0, ab), z), jmad(jspl(ex, 1), _mm_and_ps(r1, ab), z)), jmad(jspl(ex, 2), _mm_and_ps(r2, ab), z));
    return { _mm_sub_ps(p, w), _mm_add_ps(p, w) };
}
}
static void n_1C5E30(ppu_context* c)
{
    const uint32_t head = (uint32_t)c->gpr[3], box = (uint32_t)c->gpr[4], out = (uint32_t)c->gpr[7], T = rd32(PGM(0x0078BFC0) - 0x7D04); const V z = _mm_setzero_ps(), back = _mm_sub_ps(z, ldv(&c->vr[2])), one = ldg(rd32(T - 0x7EE4)); JFrame f(c, 0x100);
    vm_write32(out + 0xC, 0x100); { const uint32_t heap = rd32(T - 0x7F00); vm_write32(f.b + 0x70, 0xC00); vm_write32(f.b + 0x74, 0x10); c->gpr[3] = heap; c->gpr[4] = f.b + 0x70; jvcall(c, heap, 0); vm_write32(out, (uint32_t)c->gpr[3]); }
    const V blo = ldg(box), bhi = ldg(box + 0x10);
    for (uint32_t nd = rd32(head); nd; nd = rd32(nd + 0x14)) {
        if (!vm_base[nd + 8]) continue;
        const uint32_t body = rd32(nd); if ((int32_t)rd32(body + 0x150) > 1 && rd32(body + 0xA8) != 0xFFFFFFFFu) continue;
        const V d = jmad(back, jmove(c, body), z); const JBox b = { _mm_add_ps(blo, _mm_min_ps(d, z)), _mm_add_ps(bhi, _mm_max_ps(d, z)) };
        const uint32_t sh = rd32(nd + 4), parts = rd32(sh + 0x10); const int32_t np = (int32_t)rd32(sh + 0x14);
        for (int32_t i = 0; i < np; i++) {
            const uint32_t q = parts + (uint32_t)i * 32; const JBox w = jlocal(b, rd32(body + 0xF8) + (rd32(q) + 1) * 64, one);
            if (!jover(w.lo, w.hi, ldv(vm_base + q + 8), ldv(vm_base + q + 0x14))) continue;
            int32_t k = i ? (int32_t)rd32(q - 0x1C) : 0; const int32_t end = (int32_t)rd32(q + 4);
            for (; k < end; k++) {
                const uint32_t taken = rd32(nd + 0x10) + (uint32_t)k, ed = rd32(sh) + (uint32_t)k * 40;
                if (vm_base[taken] || !jover(w.lo, w.hi, ldv(vm_base + ed + 0x10), ldv(vm_base + ed + 0x1C))) continue;
                const uint32_t n = rd32(out + 4), e = rd32(out) + n * 12; vm_write32(out + 4, n + 1); vm_write32(e + 8, 0); vm_write32(e, 0); vm_write32(e + 4, 0);
                if (body) { vm_write32(e, body); JFrame g(c, 0x80); c->gpr[3] = body + 8; c->gpr[4] = e; func_0037CC78(c); drain(c); }
                vm_write32(e + 4, nd); vm_write32(e + 8, taken);
            }
        }
    }
}
static thread_local bool t_jref;   /* the in-game check runs the original: what it calls is the original too */
