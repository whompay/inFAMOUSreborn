#include "ps3emu/region_addr.h"
/* Included by main_native.cpp only. The scene walk's inner part, written by hand, same results bit for bit: what is set up for a pass (0025E418), its list of batches (00260C10, 0031E090, 0025CF00)
 * and for every drawn piece the matrices, constants, textures and vertex streams put into the command buffer (00323E40, 00258278, 0025B9C8, 0029B460, 00299AF8, 002995F0 and the small writers 0041xxxx).
 * A command goes into the buffer in one go where nobody watches the memory (g_v243a_stflag), else word by word in the usual way. Pieces of a kind not written here go to the original. LIVE_AB opt bit 524288 = off. */
void func_0025BB08(ppu_context*); void func_0029B460(ppu_context*); void func_0032D528(ppu_context*); void func_00196ED0(ppu_context*); void func_0014BA50(ppu_context*); void func_000B0720(ppu_context*);
void func_0041D510(ppu_context*); void func_004843A0(ppu_context*); void func_0031BBC8(ppu_context*); void func_0014D3A0(ppu_context*);
void func_0041AF30(ppu_context*); void func_0041AE60(ppu_context*); void func_0041AD20(ppu_context*); void func_0041AC80(ppu_context*); void func_0041B180(ppu_context*); void func_0041B030(ppu_context*); void func_0041A950(ppu_context*);
void func_0014D858(ppu_context*); void func_00253028(ppu_context*); void func_000C95C8(ppu_context*); void func_000CB050(ppu_context*); void func_000C7C90(ppu_context*); void func_00261910(ppu_context*); void func_00169F90(ppu_context*); void func_0044A5A8(ppu_context*); void func_00447DAC(ppu_context*);
void func_00337030(ppu_context*); void func_002524D0(ppu_context*); void func_00497250(ppu_context*); void func_00495220(ppu_context*);
void func_0025CD40(ppu_context*); void func_0025BB90(ppu_context*); void func_0025B920(ppu_context*); void func_002995F0(ppu_context*); void func_003D6130(ppu_context*); void func_00299AF8(ppu_context*); void func_0025CF00(ppu_context*);
void func_0025B9C8(ppu_context*); void func_00323E40(ppu_context*); void func_00258278(ppu_context*); void func_0031E090(ppu_context*); void func_00260C10(ppu_context*); void func_0025E418(ppu_context*);
PORT_LOCAL_NS {
/* fixed places of the game (the original reads them from its tables of addresses) */
constexpr uint32_t W_GCM = 0x8E40D4 /* the command buffer {begin, end, next, more} */, W_GCMP = 0x9689A4 /* pointer to the one in use */, W_CUR = 0x7CD088 /* the batch being drawn */, W_VIEW = 0x7CD080,
    W_ST = 0x906490, W_FRAG = 0x968A00, W_PASS = 0x7CD084, W_SCR = PGM(0x7899EC), W_MAT = 0x917900, W_H = 0x8E3880, W_ITER = 0x9B6B8C;
/* the stack as deep as the original has it: 003E0400 lays its job out by where the stack is */
struct WS { ppu_context* c; uint64_t sp; WS(ppu_context* x, uint32_t n) : c(x), sp(x->gpr[1]) { x->gpr[1] = sp - n; } ~WS() { c->gpr[1] = sp; } };
inline bool wk_free(uint32_t a, uint32_t n) { return !(g_v243a_stflag[a >> 7] | g_v243a_stflag[(a + n - 1) >> 7]); }   /* up to 128 bytes */
inline void wk_w32(uint32_t ea, uint32_t v) { if (__builtin_expect(!g_v243a_stflag[ea >> 7], 1)) { v = _byteswap_ulong(v); memcpy(vm_base + ea, &v, 4); } else vm_write32(ea, v); }
inline void wk_w8(uint32_t ea, uint8_t v) { if (__builtin_expect(!g_v243a_stflag[ea >> 7], 1)) vm_base[ea] = v; else vm_write8(ea, v); }
/* room for n bytes in the command buffer b: where they go, 0 = refused. head: this word is there already before anyone asks for more room. again: asks until there is room, else goes on after one time */
__attribute__((noinline)) uint32_t wk_more(ppu_context* c, uint32_t b, uint32_t n, uint32_t head, bool again)
{
    for (;;) {
        const uint32_t p = rd32(b + 8); if (again && p + n <= rd32(b + 4)) return p;
        if (head) vm_write32(p, head);
        { JFrame f(c, 0x70); c->gpr[3] = b; c->gpr[4] = n >> 2; func_003AA4C0(c); drain(c); }
        if (c->gpr[3] & 0xFF) return 0;
        if (!again) return rd32(b + 8);
    }
}
inline uint32_t wk_room(ppu_context* c, uint32_t b, uint32_t n, uint32_t head = 0, bool again = true) { const uint32_t p = rd32(b + 8); return __builtin_expect(p + n <= rd32(b + 4), 1) ? p : wk_more(c, b, n, head, again); }
/* one command of N bytes */
template <uint32_t N> struct Pk {
    uint32_t ea; bool ok; uint8_t* d; alignas(16) uint8_t t[N];
    explicit Pk(uint32_t a) : ea(a), ok(wk_free(a, N)) { d = __builtin_expect(ok, 1) ? vm_base + a : t; }
    void w(uint32_t o, uint32_t v) { v = _byteswap_ulong(v); memcpy(d + o, &v, 4); }
    void raw(uint32_t o, const void* s, uint32_t n) { memcpy(d + o, s, n); }
    void v(uint32_t o, __m128i x) { _mm_storeu_si128((__m128i*)(d + o), x); }
    void done(uint32_t b, uint32_t n = N) { if (__builtin_expect(!ok, 0)) fx_put(ea, t, N); wk_w32(b + 8, ea + n); }
};
inline __m128i wk_raw(uint32_t a) { return _mm_loadu_si128((const __m128i*)(vm_base + a)); }
inline __m128i wk_be(__m128 v) { return _mm_shuffle_epi8(_mm_castps_si128(v), bsw()); }
inline __m128 wk_vl(uint32_t a) { return ldv(vm_base + (a & ~15u)); }
/* vertex constants from place `slot`: one, three or four of them, as they are in memory */
inline void wk_c1(ppu_context* c, uint32_t b, uint32_t slot, __m128i v, uint32_t head = 0, bool again = true)
{
    const uint32_t n = wk_room(c, b, 0x18, head, again); if (!n) return;
    Pk<0x18> p(n); p.w(0, 0x141EFC); p.w(4, slot); p.v(8, v); p.done(b);
}
inline void wk_c3(ppu_context* c, uint32_t b, uint32_t slot, __m128i v0, __m128i v1, __m128i v2)
{
    const uint32_t n = wk_room(c, b, 0x38); if (!n) return;
    Pk<0x38> p(n); p.w(0, 0x341EFC); p.w(4, slot); p.v(8, v0); p.v(0x18, v1); p.v(0x28, v2); p.done(b);
}
inline void wk_c4(ppu_context* c, uint32_t b, uint32_t slot, __m128i v0, __m128i v1, __m128i v2, __m128i v3)
{
    const uint32_t n = wk_room(c, b, 0x48); if (!n) return;
    Pk<0x48> p(n); p.w(0, 0x441EFC); p.w(4, slot); p.v(8, v0); p.v(0x18, v1); p.v(0x28, v2); p.v(0x38, v3); p.done(b);
}
inline void wk_2(ppu_context* c, uint32_t b, uint32_t head, uint32_t v, bool early = false) { const uint32_t n = wk_room(c, b, 8, early ? head : 0); if (!n) return; Pk<8> p(n); p.w(0, head); p.w(4, v); p.done(b); }
inline void wk_alpha(ppu_context* c, uint32_t b, uint32_t v) { const uint32_t n = wk_room(c, b, 16); if (!n) return; Pk<16> p(n); p.w(0, 0x4032C); p.w(4, v); p.w(8, 0x4034C); p.w(12, v); p.done(b); }   /* 00419860 */
inline void wk_sten(ppu_context* c, uint32_t b, uint32_t x, uint32_t y, uint32_t z)   /* 004198F0 */
{
    const uint32_t n = wk_room(c, b, 32); if (!n) return;
    Pk<32> p(n); p.w(0, 0xC0330); p.w(4, x); p.w(8, y); p.w(12, z); p.w(16, 0xC0350); p.w(20, x); p.w(24, y); p.w(28, z); p.done(b);
}
/* 0041B180: texture unit `slot` from its 11 words */
inline void wk_tex(ppu_context* c, uint32_t b, uint32_t slot, uint32_t s, bool again = true)
{
    const uint32_t n = wk_room(c, b, 0x3C, 0, again); if (!n) return;
    Pk<0x3C> p(n); const uint32_t s4 = slot * 4; p.w(0, (slot * 32 + 0x1A00) | 0x200000); p.v(4, wk_raw(s)); p.v(0x14, wk_raw(s + 16));
    p.w(0x24, (s4 + 0x1840) | 0x40000); p.raw(0x28, vm_base + s + 32, 4); p.w(0x2C, (s4 + 0xB00) | 0x40000); p.raw(0x30, vm_base + s + 36, 4); p.w(0x34, (s4 + 0x1D00) | 0x40000); p.raw(0x38, vm_base + s + 40, 4); p.done(b);
}
/* 0041B030: the fragment program */
inline void wk_fp(ppu_context* c, uint32_t b, uint32_t s)
{
    const uint32_t n = wk_room(c, b, 0x3C, 0x408E4); if (!n) return;
    Pk<0x3C> p(n); p.w(0, 0x408E4); p.raw(4, vm_base + s + 12, 4); p.w(8, 0x41D60); p.raw(12, vm_base + s + 8, 4); p.w(16, 0x280B40);
    const uint32_t x = dr16(s + 4), y = dr16(s + 6); for (uint32_t i = 0; i < 10; i++) p.w(20 + i * 4, (x >> i & 1) << 4 | (y >> i & 1));
    p.done(b);
}
/* 0041A950: the vertex program and its own constants */
inline void wk_vp(ppu_context* c, uint32_t b, uint32_t s)
{
    const uint32_t k = dr16(s + 0x16), size = 0x1C + k * 24, n = wk_room(c, b, size, 0x41EA0); if (!n) return;
    { Pk<0x1C> p(n); p.w(0, 0x41EA0); p.w(4, dr16(s + 2)); p.w(8, 0x81FF0); p.raw(12, vm_base + s + 4, 8); p.w(20, 0x41EF8); p.raw(24, vm_base + s + 12, 4); p.done(b); }
    if (!k) return;
    const uint32_t from = s + ((((k << 2) & 0x1FFFC) + 0x27) & ~15u); uint32_t o = n + 0x1C;
    for (uint32_t i = 0; i < k; i++, o += 24) { alignas(16) uint8_t t[24]; const uint32_t h = _byteswap_ulong(0x141EFC); memcpy(t, &h, 4); memcpy(t + 4, vm_base + s + 0x18 + i * 4, 4); memcpy(t + 8, vm_base + from + i * 16, 16); fx_put(o, t, 24); }
    wk_w32(b + 8, o);
}
/* 0025CD40: k constants from number i on, set in the code of the pass's fragment program (halves of a word the other way round), wherever it uses them */
inline void wk_patch(ppu_context* c, uint32_t P, uint32_t i, uint32_t k, const __m128i* v)
{
    if (!dr8(P + 0x28)) { JFrame f(c, 0x70); c->gpr[3] = P; func_0025BB08(c); drain(c); }
    const uint32_t T = rd32(P + 0x1C), base = rd32(P + 0x24);
    for (uint32_t j = 0; j < k; j++) {
        const uint32_t e = T + rd32(T + 0x18 + (i + j) * 4), m = dr16(e); const __m128i x = _mm_or_si128(_mm_slli_epi32(v[j], 16), _mm_srli_epi32(v[j], 16));
        for (uint32_t a = 0; a < m; a++) {
            const uint32_t to = base + ((dr16(e + 2 + a * 2) << 4) & 0xFF0);
            if (__builtin_expect(wk_free(to, 16), 1)) _mm_storeu_si128((__m128i*)(vm_base + to), x); else { alignas(16) uint8_t t[16]; _mm_store_si128((__m128i*)t, x); fx_put(to, t, 16); }
        }
    }
}
/* 0025B920: the changed code is told to the graphics card */
inline void wk_flush(ppu_context* c, uint32_t P)
{
    if (!dr8(P + 0x28)) return;
    const uint32_t a = rd32(P + 0x24), lo = rd32(W_FRAG); uint32_t v;
    if (a >= lo) v = (a - lo) | 1; else { const uint32_t h = dr16(rd32(W_FRAG + 0x34) + (((a << 13) | (a >> 19)) & 0x1FFE)); v = h > 0xFF ? 0xFFFFFFFFu : (h << 20 | (a & 0xFFFFF)) | 2; }
    wk_2(c, rd32(W_GCMP), 0x408E4, v); wk_w8(P + 0x28, 0);
}
/* 003D6130: how each vertex stream is laid out; the ones not named are off */
inline void wk_streams(ppu_context* c, uint32_t s, uint32_t k, uint32_t b)
{
    uint32_t n = rd32(b + 8); if (__builtin_expect(n + 0x80 > rd32(b + 4), 0)) { JFrame f(c, 0x70); c->gpr[3] = b; c->gpr[4] = 0x20; func_003AA4C0(c); drain(c); n = rd32(b + 8); }
    alignas(16) uint32_t t[2 * (256 + 16)]; uint32_t z = 0, m = 0;
    for (uint32_t i = 0; i < k; i++, s += 4) { const uint32_t a = dr16(s); t[z++] = _byteswap_ulong((a * 4 + 0x1740) | 0x40000); t[z++] = _byteswap_ulong(dr16(s + 2)); if (!(a & 0x20)) m |= 1u << (a & 31); }
    for (uint32_t i = 0; i < 16; i++) if (!(m >> i & 1)) { t[z++] = _byteswap_ulong((i * 4 + 0x1740) | 0x40000); t[z++] = _byteswap_ulong(2); }
    fx_put(n, t, z * 4); wk_w32(b + 8, n + z * 4);
}
/* 002995F0: the vertex streams' places of a mesh and its draw, 256 indices at a time */
inline void wk_mesh(ppu_context* c, uint32_t F, uint32_t M, uint32_t b)
{
    uint32_t n = rd32(b + 8); if (__builtin_expect(n + 0x30 > rd32(b + 4), 0)) { JFrame f(c, 0x70); c->gpr[3] = b; c->gpr[4] = 12; func_003AA4C0(c); drain(c); n = rd32(b + 8); }
    { Pk<0x30> p(n); for (uint32_t i = 0; i < 6; i++) { p.w(i * 8, (dr8(F + 1 + i) * 4 + 0x1680) | 0x40000); p.w(i * 8 + 4, dr8(F + 13 + i) + rd32(M + 0x38 + dr8(F + 7 + i) * 8)); } p.done(b, dr8(F) * 8); }
    const uint32_t cnt = dr16(M + 4) * 3; if (!cnt) return;
    const uint32_t ib = rd32(M + 0x50), k = (cnt + 0xFF) >> 8, size = k * 4 + 0x20; n = rd32(b + 8);
    if (__builtin_expect(n + size > rd32(b + 4), 0)) { JFrame f(c, 0x70); c->gpr[3] = b; c->gpr[4] = (k + 8) & 0xFFF; func_003AA4C0(c); drain(c); if (c->gpr[3] & 0xFF) return; n = rd32(b + 8); }
    uint32_t t[768 + 16]; t[0] = _byteswap_ulong(0x8181C); t[1] = _byteswap_ulong(ib & 0x7FFFFFFF); t[2] = _byteswap_ulong(ib >> 31 | 0x10); t[3] = _byteswap_ulong(0x41808); t[4] = _byteswap_ulong(5); t[5] = _byteswap_ulong(k << 18 | 0x40001824);
    const uint32_t full = cnt >> 8, rest = cnt & 255; for (uint32_t i = 0; i < full; i++) t[6 + i] = _byteswap_ulong(0xFF000000u + i * 256);
    if (rest) t[6 + full] = _byteswap_ulong((rest - 1) << 24 | full << 8);
    t[6 + k] = _byteswap_ulong(0x41808); t[7 + k] = 0; fx_put(n, t, size); wk_w32(b + 8, n + size);
}
/* 00299AF8: the constants of a material that differ from those of the one before (0 = none) */
inline void wk_consts(ppu_context* c, uint32_t D, uint32_t now, uint32_t was, uint32_t b)
{
    const uint32_t k = rd32(D + 0x138), at = rd32(D + 0x150) * 0x2C + 4;
    for (uint32_t i = 0; i < k; i++) {
        const uint32_t e = D + 0x54 + i * 12, kind = rd32(e), slot = rd32(e + 4), o = rd32(e + 8) * 4 + at, a = now + o; if (kind > 11) continue;
        static const uint8_t need[12] = { 1, 3, 7, 15, 15, 0, 1, 3, 7, 15, 15, 0 };   /* which of the four are compared */
        if (was && need[kind]) { const __m128 x = ldv(vm_base + a), y = ldv(vm_base + was + o); if ((_mm_movemask_ps(_mm_cmpeq_ps(x, y)) & need[kind]) == need[kind]) continue; }
        if (kind < 4) { wk_c1(c, b, slot, wk_raw(a), 0, false); continue; }
        const uint32_t pass = kind < 6 ? 0 : rd32(W_PASS);
        if (kind >= 6 && kind < 10) { if (pass) { const __m128i v = wk_raw(a); wk_patch(c, rd32(pass), slot, 1, &v); } continue; }
        const uint32_t S = W_SCR + (kind == 4 ? 0 : kind == 5 ? 0x20 : kind == 10 ? 0x50 : 0x70);   /* through a place of its own, whose other words stay as they are */
        if (kind == 4 || kind == 10) { fx_put(S, vm_base + a, 8); fx_put(S + 16, vm_base + a + 8, 8); } else for (uint32_t j = 0; j < 3; j++) fx_put(S + j * 16, vm_base + a + j * 12, 12);
        const uint32_t nv = kind == 4 || kind == 10 ? 2 : 3;
        if (kind >= 10) { if (pass) { const __m128i v[3] = { wk_raw(S), wk_raw(S + 16), nv == 3 ? wk_raw(S + 32) : _mm_setzero_si128() }; wk_patch(c, rd32(pass), slot, nv, v); } continue; }
        const uint32_t n = wk_room(c, b, 8 + nv * 16, 0, false); if (!n) continue;
        alignas(16) uint8_t t[0x38]; const uint32_t h[2] = { _byteswap_ulong(nv << 20 | 0x41EFC), _byteswap_ulong(slot) }; memcpy(t, h, 8); memcpy(t + 8, vm_base + S, nv * 16); fx_put(n, t, 8 + nv * 16); wk_w32(b + 8, n + 8 + nv * 16);
    }
}

/* ---- matrices: four rows, a point times them = x * row 0 + y * row 1 + z * row 2 + w * row 3 */
struct WM { __m128 r[4]; };
inline __m128 wk_mad(__m128 a, __m128 b, __m128 s) { return _mm_add_ps(_mm_mul_ps(a, b), s); }
template <int I> inline __m128 wk_sp(__m128 v) { return _mm_shuffle_ps(v, v, I * 0x55); }
inline __m128 wk_x3(const WM& m, __m128 v) { return wk_mad(m.r[2], wk_sp<2>(v), wk_mad(m.r[1], wk_sp<1>(v), wk_mad(m.r[0], wk_sp<0>(v), _mm_setzero_ps()))); }
inline __m128 wk_x4(const WM& m, __m128 v) { return wk_mad(m.r[3], wk_sp<3>(v), wk_x3(m, v)); }
inline __m128 wk_xyz(__m128 v) { return _mm_blend_ps(v, _mm_setzero_ps(), 8); }
inline WM wk_m4(uint32_t a) { return { { wk_vl(a), wk_vl(a + 16), wk_vl(a + 32), wk_vl(a + 48) } }; }
/* 004B8B58: where a placed piece is: its unpacking (3 rows, each a column) times its placement, moved by its offset; w of the last row 1 */
inline WM wk_world(uint32_t inst)
{
    const uint32_t q = rd32(inst + 0x14), A = rd32(q + 8), o = rd32(inst + 0xC) + 0x28; const WM B = wk_m4(rd32(q + 12));
    __m128 a0 = wk_vl(A), a1 = wk_vl(A + 16), a2 = wk_vl(A + 32), a3 = _mm_setr_ps(0, 0, 0, 1); _MM_TRANSPOSE4_PS(a0, a1, a2, a3);
    WM w = { { wk_x3(B, a0), wk_x3(B, a1), wk_x3(B, a2), _mm_add_ps(wk_x3(B, a3), B.r[3]) } };
    w.r[3] = sc_w1(_mm_add_ps(w.r[3], wk_x3(w, _mm_setr_ps(rdf(o), rdf(o + 4), rdf(o + 8), 0)))); return w;
}
inline __m128 wk_cross(__m128 a, __m128 b)   /* a, b with w = 0; the original's order of steps, w = 0 when all is finite */
{
    const __m128 ay = _mm_shuffle_ps(a, a, 0x49), by = _mm_shuffle_ps(b, b, 0x49), t = _mm_sub_ps(wk_mad(a, by, _mm_setzero_ps()), _mm_mul_ps(ay, b)); return _mm_shuffle_ps(t, t, 0x49);
}
/* the inverse of the 3x3 part: out[i] = its row i turned (each a cross product over the determinant). False: not finite */
inline bool wk_inv(const WM& w, __m128 o[3])
{
    const __m128 a = wk_xyz(w.r[0]), b = wk_xyz(w.r[1]), d = wk_xyz(w.r[2]), P = wk_cross(b, d), Q = wk_cross(d, a), R = wk_cross(a, b), one = _mm_set1_ps(1.0f), z = _mm_setzero_ps();
    const __m128 s = wk_mad(R, d, z), det = wk_sp<0>(_mm_add_ps(_mm_add_ps(s, wk_sp<1>(s)), wk_sp<2>(s))), r = _mm_div_ps(one, det), i = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(one, _mm_mul_ps(r, det)), r), r);
    o[0] = wk_mad(P, i, z); o[1] = wk_mad(Q, i, z); o[2] = wk_mad(R, i, z);
    const __m128 big = _mm_set1_ps(INFINITY), ab = _mm_castsi128_ps(_mm_set1_epi32(0x7FFFFFFF));
    const bool ok = (_mm_movemask_ps(_mm_and_ps(_mm_cmplt_ps(_mm_and_ps(o[0], ab), big), _mm_and_ps(_mm_cmplt_ps(_mm_and_ps(o[1], ab), big), _mm_cmplt_ps(_mm_and_ps(o[2], ab), big)))) & 7) == 7 && _mm_movemask_ps(_mm_cmplt_ps(_mm_and_ps(i, ab), big)) == 15;
    for (int k = 0; k < 3; k++) o[k] = wk_xyz(o[k]);
    return ok;
}
inline void wk_world_c(ppu_context* c, uint32_t slot, const WM& w) { wk_c4(c, rd32(W_GCMP), slot, wk_be(wk_xyz(w.r[0])), wk_be(wk_xyz(w.r[1])), wk_be(wk_xyz(w.r[2])), wk_be(w.r[3])); }   /* 00261360 */
void wk_orig(ppu_context* c, void (*fn)(ppu_context*), uint32_t a, uint32_t b, uint32_t d = 0) { c->gpr[3] = a; c->gpr[4] = b; c->gpr[5] = d; fn(c); drain(c); }
inline void wk_norm_c(ppu_context* c, uint32_t P, uint32_t slot, uint32_t draw, const WM& w)   /* 00261748: for normals */
{
    __m128 o[3]; if (__builtin_expect(!wk_inv(w, o), 0)) { wk_orig(c, func_00261748, P, slot, draw); return; }
    wk_c3(c, rd32(W_GCMP), slot, wk_be(o[0]), wk_be(o[1]), wk_be(o[2]));
}
inline void wk_mvp(__m128i o[4], const WM& m, const WM& w, __m128 last) { for (int i = 0; i < 3; i++) o[i] = wk_be(wk_x4(m, wk_xyz(w.r[i]))); o[3] = wk_be(wk_x4(m, last)); }
/* m with a push along the view: z + w * by */
inline WM wk_push(const WM& m, float by)
{
    const __m128 z = _mm_setzero_ps(), e0 = _mm_setr_ps(1, 0, 0, 0), e1 = _mm_setr_ps(0, 1, 0, 0), e2 = _mm_setr_ps(0, 0, 1, 0), e3 = _mm_setr_ps(0, 0, by, 1); WM o;
    for (int i = 0; i < 4; i++) { const __m128 r = m.r[i]; o.r[i] = wk_mad(e3, wk_sp<3>(r), wk_mad(e2, wk_sp<2>(r), wk_mad(e1, wk_sp<1>(r), wk_mad(e0, wk_sp<0>(r), z)))); }
    return o;
}

inline int32_t wk_i32(float v) { return v != v ? INT32_MIN : v >= 2147483647.0f ? INT32_MAX : v <= -2147483648.0f ? INT32_MIN : (int32_t)v; }
inline float wk_fdiv(float a, float b) { const float r = a / b; return __builtin_expect(r != r, 0) && a == a && b == b ? __builtin_nanf("") : r; }   /* 0 / 0 has no sign there */
inline int32_t wk_div(int32_t a, int32_t b) { return b == 0 || (a == INT32_MIN && b == -1) ? 0 : a / b; }
/* 0029B460: what a material changes per drawn piece. The kinds that come up all the time; the rest by the original */
unsigned s_wkind[12], s_wother[64]; uint32_t s_wofn[64];
inline void wk_note(uint32_t fn) { if (!g_nat_replay) return; for (int i = 0; i < 64; i++) { if (!s_wofn[i]) s_wofn[i] = fn; if (s_wofn[i] == fn) { s_wother[i]++; return; } } }
inline bool wk_anim(ppu_context* c, uint32_t D, uint32_t mat, uint32_t frame, uint32_t bits, uint32_t own, uint32_t V, uint32_t b)
{
    const int32_t k = (int32_t)rd32(D + 0x168); if (k <= 0) return true;
    for (int32_t i = 0; i < k; i++) { const uint32_t t = rd32(D + 0x16C + i * 4); if (t != 4 && t != 7 && t != 8 && t != 10 && t <= 10) { if (g_nat_replay) s_wkind[t]++; return false; } if (g_nat_replay && t <= 10) s_wkind[t]++; }
    uint32_t d = mat + rd32(D + 0x15C) * 0x2C + 4 + rd32(D + 0x160) * 4;
    for (int32_t i = 0; i < k; i++) {
        const uint32_t t = rd32(D + 0x16C + i * 4); if (t > 10) continue;
        if (t == 7) {   /* one picture of a sheet of x2 by x3, by time */
            const float a0 = rdf(d), a1 = rdf(d + 4), nx = rdf(d + 8), ny = rdf(d + 12), at = (float)(int32_t)(frame & 255) * 0.003921568859368563f; d += 16;
            const int32_t s = (int32_t)rd32(D + 0x148); if (s < 0) continue; const uint32_t to = wk_room(c, b, 0x18, 0, false); if (!to) continue;
            const float sp = (float)fma((double)at, (double)(a1 - a0), (double)a0) * rdf(V + 0x120), v = (float)fma((double)at, (double)(nx * ny), (double)sp);
            const int32_t ix = wk_i32(nx), iy = wk_i32(ny), n = (int32_t)((uint32_t)ix * (uint32_t)iy); int32_t k = wk_i32(v); k = (int32_t)((uint32_t)k - (uint32_t)wk_div(k, n) * (uint32_t)n);
            const int32_t row = wk_div(k, iy); k = (int32_t)((uint32_t)k - (uint32_t)wk_div(k, ix) * (uint32_t)ix);
            Pk<0x18> p(to); p.w(0, 0x141EFC); p.w(4, s); p.v(8, wk_be(_mm_setr_ps(wk_fdiv((float)k, nx), wk_fdiv((float)row, ny), 0, 0))); p.done(b); continue;
        }
        uint32_t x = rd32(d); d += 4;
        if (t == 8) {   /* a colour */
            const int32_t s = (int32_t)rd32(D + 0x158); if (s < 0) continue;
            uint8_t q[4]; memcpy(q, vm_base + (x == 2 ? V + 0x124 : 0x908B90 + 8), 4); if (x == 1) q[0] = q[1] = q[2] = (uint8_t)wk_i32((float)fma((double)rdf(V + 0x128), 255.0, 0.5));
            const uint32_t to = wk_room(c, b, 0x18, 0, false); if (!to) continue;
            Pk<0x18> p(to); p.w(0, 0x141EFC); p.w(4, s); p.v(8, wk_be(_mm_mul_ps(_mm_setr_ps(q[0], q[1], q[2], q[3]), _mm_set1_ps(0.003921568859368563f)))); p.done(b); continue;
        }
        if (t == 4) { const int32_t s = (int32_t)rd32(D + 0x14C); if (s >= 0) wk_tex(c, b, s, V + 0x1DC + x * 0x2C, false); continue; }
        int32_t s = (int32_t)rd32(D + 0x148); if (s < 0) continue;
        x += bits == 8 ? 6 : bits == 4 ? 3 : 0;
        wk_tex(c, b, s, mat + 4 + x * 0x2C, false); wk_tex(c, b, rd32(D + 0x14C), mat + 4 + (x + 1) * 0x2C, false); wk_tex(c, b, rd32(D + 0x158), mat + 4 + (x + 2) * 0x2C, false);
    }
    return true;
}
void wk_virt(ppu_context* c, uint32_t obj, uint32_t slot, uint32_t a, uint32_t b) { c->gpr[3] = a; c->gpr[4] = b; jvcall(c, obj, slot); }
/* 0014D858: a piece the SPUs make the mesh of */
void wk_spu(ppu_context* c, uint32_t inst)
{
    WS f(c, 0xC0); const uint32_t M = rd32(inst + 12), S = 0x8E7250;
    if (dr16(M + 6) & 0x100) { const uint32_t o = rd32(rd32(inst + 4) + 4); wk_w32(S + 0x1C, S + 0x160); wk_w32(S + 0x14, rd32(o + rd32(o + 0x188) * 96 + 0x1D8)); }
    else {   /* where it is, and the same turned on its side, in memory the job can read */
        c->gpr[3] = W_H; c->gpr[4] = c->gpr[1] + 0x70; func_00495220(c); drain(c); const uint32_t to = rd32((uint32_t)c->gpr[1] + 0x70); const WM w = wk_world(inst);
        __m128 a = wk_xyz(w.r[0]), b = wk_xyz(w.r[1]), d = wk_xyz(w.r[2]), e = w.r[3]; _MM_TRANSPOSE4_PS(a, b, d, e);
        alignas(16) __m128i t[8] = { wk_be(w.r[0]), wk_be(w.r[1]), wk_be(w.r[2]), wk_be(w.r[3]), wk_be(a), wk_be(b), wk_be(d), wk_be(e) }; fx_put(to, t, 128); wk_w32(S + 0x14, to); wk_w32(S + 0x1C, to + 0x40);
    }
    const uint32_t L = M + 0x34, G = rd32(W_H + 0x914), n = rd32(L + 4); if (rd32(G + 0x28) >= rd32(G + 0x24) - 1 - n || (int32_t)n <= 0) return;
    for (uint32_t i = 0; (int32_t)i < (int32_t)rd32(L + 4); i++) { c->gpr[3] = rd32(L) + i * 0x30; c->gpr[4] = 0; c->gpr[5] = S; c->gpr[6] = 0x8E4190; c->gpr[7] = 0; n_3E0400(c); drain(c); }
}
/* a drawn piece's own part: a mesh, or the SPUs' */
inline void wk_piece(ppu_context* c, uint32_t inst)
{
    const uint32_t fn = rd32(rd32(rd32(inst) + 8));
    if (fn == PGM(0x14BCB0) || fn == PGM(0x14D768)) {
        const uint32_t M = rd32(inst + 12), m = rd32(rd32(W_PASS)); if (!dr16(M + 4)) return;
        if (fn == PGM(0x14D768) && (dr8(rd32(inst + 0x14)) & 0x18)) { wk_virt(c, inst, 8, inst, 0); return; }
        wk_mesh(c, m + 0x200, M, W_GCM); return;
    }
    if (fn == PGM(0x14D858)) { wk_spu(c, inst); return; }
    wk_note(fn); wk_virt(c, inst, 8, inst, 0);
}
/* 0025B9C8: the end of every draw */
inline void wk_draw(ppu_context* c, uint32_t P, uint32_t draw)
{
    WS f(c, 0xB0); const uint32_t inst = rd32(draw), t = rd32(inst + 0x14); const int32_t s = (int32_t)rd32(P + 0x300);
    if (s >= 0) wk_c1(c, rd32(W_GCMP), s, wk_be(_mm_setr_ps((float)(dr8(t + 3) & 31) * 0.032258063554763794f, 0, 0, 1)), 0x141EFC);
    if ((int32_t)rd32(P + 0x1E8) > 0) {
        const uint32_t mat = rd32(rd32(rd32(W_CUR)) + 0x1C), own = rd32(inst + 4) + 0x70, V = rd32(W_VIEW) + 0x400;
        if (!wk_anim(c, P + 0x80, mat, dr8(t + 1), dr8(t + 7) & 15, own, V, W_GCM)) {
            c->gpr[3] = P + 0x80; c->gpr[4] = mat; c->gpr[5] = dr8(t + 1); c->gpr[6] = dr8(t + 7) & 15; c->gpr[7] = own; c->gpr[8] = V; c->gpr[9] = 0; c->gpr[10] = W_GCM; func_0029B460(c); drain(c);
        }
    }
    wk_flush(c, P); wk_piece(c, inst);
}
/* 0031BBC8: how much of an object of this kind shows */
inline float wk_fade(uint32_t o, uint32_t key)
{
    const float f = dr8(o + 0x2B8) ? rdf(PGM(0x569280) + rd32(0x7D5F80 + 0x10C) * 4) : 1.0f; const uint32_t l = rd32(o + 0x14) + 0x1F0, n = rd32(l + 4), e = rd32(l);
    for (uint32_t i = 0; (int32_t)i < (int32_t)n; i++) if (rd32(e + i * 8) == key) return f * rdf(rd32(rd32(o + 0x160) + 0x640) + rd32(e + i * 8 + 4) * 4);
    return f;
}
/* 00323E40: a piece with the usual matrices */
inline void wk_323E40(ppu_context* c, uint32_t P, uint32_t draw)
{
    WS f(c, 0xF0); const int32_t a = (int32_t)rd32(P + 0x330), n = (int32_t)rd32(P + 0x334), m = (int32_t)rd32(P + 0x338), l = (int32_t)rd32(P + 0x33C); const uint32_t inst = rd32(draw);
    if ((a & n & m) >= 0) {
        const WM w = wk_world(inst); if (a >= 0) wk_world_c(c, a, w); if (n >= 0) wk_norm_c(c, P, n, draw, w);
        if (m >= 0) { __m128i o[4]; wk_mvp(o, wk_m4(W_MAT + 16), w, w.r[3]); wk_c4(c, rd32(W_GCMP), m, o[0], o[1], o[2], o[3]); }
    }
    if (l >= 0) if (const uint32_t o = rd32(rd32(inst + 4) + 4)) {
        const float v = wk_fade(o, (dr16(rd32(inst + 8)) & 0x7FF) - 1); wk_c1(c, rd32(W_GCMP), l, wk_be(_mm_setr_ps(v, 0, 0, 1)), 0x141EFC);
    }
    wk_draw(c, P, draw);
}
/* 00258278: the same seen from the camera's own place, and with matrices for normals of length 1 */
inline __m128 wk_unit(__m128 v)
{
    const __m128 z = _mm_setzero_ps(), one = _mm_set1_ps(1.0f), q = wk_mad(v, v, z), s = wk_sp<0>(_mm_add_ps(_mm_add_ps(q, wk_sp<1>(q)), wk_sp<2>(q))), r = _mm_div_ps(one, _mm_sqrt_ps(s));
    const __m128 k = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(one, _mm_mul_ps(s, wk_mad(r, r, z))), wk_mad(r, _mm_set1_ps(0.5f), z)), r); return wk_xyz(_mm_and_ps(wk_mad(v, k, z), _mm_cmpgt_ps(s, _mm_set1_ps(1.0000000031710769e-30f))));
}
inline void wk_258278(ppu_context* c, uint32_t P, uint32_t draw)
{
    WS f(c, 0x290); const int32_t m = (int32_t)rd32(P + 0x330), n = (int32_t)rd32(P + 0x334);
    if ((m & n) >= 0) {
        const uint32_t inst = rd32(draw), V = rd32(W_VIEW); const WM w = wk_world(inst); __m128 q[3]; if (n >= 0 && __builtin_expect(!wk_inv(w, q), 0)) { c->gpr[1] = f.sp; wk_orig(c, func_00258278, P, draw); return; }
        if (m >= 0) {
            const __m128 at = sc_w1(_mm_sub_ps(w.r[3], wk_vl(V + 0x170))); __m128i o[4]; const WM v = wk_m4(V + 0x180);
            if (dr8(rd32(inst + 0x14)) & 0x20) { WM r; for (int i = 0; i < 3; i++) r.r[i] = wk_x4(v, wk_xyz(w.r[i])); r.r[3] = wk_x4(v, at); r = wk_push(r, 0.001500000013038516f); for (int i = 0; i < 4; i++) o[i] = wk_be(r.r[i]); }
            else wk_mvp(o, v, w, at);
            wk_c4(c, rd32(W_GCMP), m, o[0], o[1], o[2], o[3]);
        }
        if (n >= 0) {
            const WM v = wk_m4(V + 0x70); __m128 x[3] = { q[0], q[1], q[2] }, z = _mm_setzero_ps(), t3 = z; _MM_TRANSPOSE4_PS(x[0], x[1], x[2], t3); const WM u = { { x[0], x[1], x[2], z } };
            __m128 a = wk_x3(u, v.r[0]), b = wk_x3(u, v.r[1]), d = wk_x3(u, v.r[2]); if (!dr8(V + 0xA70)) { a = _mm_sub_ps(z, a); b = _mm_sub_ps(z, b); }
            wk_c3(c, rd32(W_GCMP), n, wk_be(wk_unit(a)), wk_be(wk_unit(b)), wk_be(wk_unit(d)));
        }
    }
    wk_draw(c, P, draw);
}
/* 00355188: where an object is (what it hangs on counted in) */
inline __m128 wk_pos(uint32_t o)
{
    const __m128 v = _mm_add_ps(wk_vl(o + 0x90), wk_xyz(wk_vl(rd32(o + 0x14) + 0x80))); uint32_t p;
    if (!dr8(o + 0x64) || !(p = rd32(o + 0x1C))) return v;
    const WM m = wk_m4(rd32(p + 0xF8) + ((rd32(o + 0x60) + 1) << 6)); return _mm_add_ps(wk_x3(m, v), m.r[3]);
}
inline __m128 wk_sum(__m128 q) { return wk_sp<0>(_mm_add_ps(_mm_add_ps(q, wk_sp<1>(q)), wk_sp<2>(q))); }
inline float wk_f0(__m128 v) { return _mm_cvtss_f32(v); }
inline float wk_vmin(float a, float b) { return a < b ? a : b < a ? b : a != a || b != b ? a + b : signbit(a) ? a : b; }
inline float wk_vmax(float a, float b) { return a > b ? a : b > a ? b : a != a || b != b ? a + b : signbit(a) ? b : a; }
/* length of v, 0 when it is next to nothing */
inline float wk_len(__m128 v)
{
    const float s = wk_f0(wk_sum(wk_mad(v, v, _mm_setzero_ps()))), r = 1.0f / sqrtf(s), k = (1.0f - s * (r * r + 0.0f)) * (r * 0.5f + 0.0f) + r; return s > 1.17549435e-38f ? k * s + 0.0f : 0.0f;
}
inline float wk_mix(float t, float a, float b) { return (float)fma((double)t, (double)(b - a), (double)a); }
/* 00169F90: the haze between the camera and an object: colour and thickness */
inline __m128 wk_haze(ppu_context* c, uint32_t cam, uint32_t o, float& thick)
{
    const uint32_t E = 0x922C50, K = 0x8E9290, A = rd32(E + 0x30), B = rd32(E + 0x34); const float t = rdf(E + 0x38), dist = wk_len(_mm_sub_ps(wk_vl(cam + 0x9B0), wk_pos(o)));
    const __m128 z = _mm_setzero_ps(), T = _mm_set1_ps(t), r = wk_mad(_mm_sub_ps(wk_vl(B + 0x1A0), wk_vl(A + 0x1A0)), T, wk_vl(A + 0x1A0)); const float n = wk_f0(r), w = wk_f0(wk_sp<1>(r)) - n; float x;
    if (_mm_movemask_ps(_mm_cmpgt_ps(wk_vl(K + 0xD0), _mm_set1_ps(w))) == 15) x = n >= dist ? rdf(K + 0xC0) : rdf(K + 0x40); else { const float i = 1.0f / w; x = ((1.0f - i * w) * i + i) * (dist - n) + 0.0f; }
    x = wk_vmax(wk_vmin(x, rdf(K + 0xF4)), rdf(K + 0xF0)); const __m128 X = _mm_set1_ps(x);
    if (o) { jvcall(c, (c->gpr[3] = o, o), 8); const uint32_t k = rd32((uint32_t)c->gpr[3] + 4); if ((int32_t)k > 6 && (int32_t)k <= 12 && dr8(o + 0xADC)) { thick = wk_mix(x, rdf(o + 0xAF0), rdf(o + 0xB10)); return wk_mad(_mm_sub_ps(wk_vl(o + 0xB00), wk_vl(o + 0xAE0)), X, wk_vl(o + 0xAE0)); } }
    const __m128 a = wk_mad(_mm_sub_ps(wk_vl(B + 0x1B0), wk_vl(A + 0x1B0)), T, wk_vl(A + 0x1B0)), b = wk_mad(_mm_sub_ps(wk_vl(B + 0x1C0), wk_vl(A + 0x1C0)), T, wk_vl(A + 0x1C0)); (void)z;
    thick = wk_mix(x, wk_mix(t, rdf(A + 0x1D0), rdf(B + 0x1D0)), wk_mix(t, rdf(A + 0x1D4), rdf(B + 0x1D4))); return wk_mad(_mm_sub_ps(b, a), X, a);
}
/* 00261910: a piece with all the matrices there are */
void wk_261910(ppu_context* c, uint32_t P, uint32_t draw)
{
    if ((int32_t)rd32(P + 0x344) >= 0) { wk_orig(c, func_00261910, P, draw); return; }
    const uint32_t inst = rd32(draw), V = rd32(W_VIEW); const WM w = wk_world(inst); const int32_t a = (int32_t)rd32(P + 0x33C), m = (int32_t)rd32(P + 0x330), n = (int32_t)rd32(P + 0x340), q = (int32_t)rd32(P + 0x350), e = (int32_t)rd32(P + 0x338), g = (int32_t)rd32(P + 0x34C);
    __m128 inv[3]; if (n >= 0 && __builtin_expect(!wk_inv(w, inv), 0)) { wk_orig(c, func_00261910, P, draw); return; }
    WS f(c, 0x270); const __m128 at = sc_w1(_mm_sub_ps(w.r[3], wk_vl(V + 0x170)));
    if (a >= 0) { WM x = w; if (dr8(P + 0x2B4)) x.r[3] = at; wk_world_c(c, a, x); }
    if ((m & q) >= 0) {
        __m128i o[4]; wk_mvp(o, wk_m4(V + 0x180), w, at);
        if (m >= 0) wk_c4(c, rd32(W_GCMP), m, o[0], o[1], o[2], o[3]);
        if (n >= 0) wk_c3(c, rd32(W_GCMP), n, wk_be(inv[0]), wk_be(inv[1]), wk_be(inv[2]));
        if (q >= 0) wk_patch(c, P, q, 4, o);
    } else if (n >= 0) wk_c3(c, rd32(W_GCMP), n, wk_be(inv[0]), wk_be(inv[1]), wk_be(inv[2]));
    if ((e & g) >= 0) {   /* where the camera is, seen from the piece */
        const __m128 z = _mm_setzero_ps(), one = _mm_set1_ps(1.0f), A = wk_xyz(w.r[0]), B = wk_xyz(w.r[1]), D = wk_xyz(w.r[2]); __m128 x = wk_cross(B, D), y = wk_cross(D, A), r = wk_cross(A, B), l = z;
        const __m128 det = wk_sum(wk_mad(r, D, z)), i = _mm_div_ps(one, det), k = wk_xyz(_mm_add_ps(_mm_mul_ps(_mm_sub_ps(one, _mm_mul_ps(i, det)), i), i)); _MM_TRANSPOSE4_PS(x, y, r, l);
        const WM u = { { wk_xyz(x), wk_xyz(y), wk_xyz(r), z } }; const __m128i v = wk_be(wk_mad(wk_x3(u, _mm_sub_ps(z, at)), k, _mm_setr_ps(0, 0, 0, 1)));
        if (e >= 0) wk_c1(c, rd32(W_GCMP), e, v); if (g >= 0) wk_patch(c, P, g, 1, &v);
    }
    wk_draw(c, P, draw);
}
/* 000C7C90 */
inline void wk_0C7C90(ppu_context* c, uint32_t P, uint32_t draw)
{
    WS f(c, 0xA0);
    if (dr8(P + 0x29)) { const uint32_t k = dr8(rd32(rd32(draw) + 0x14)) & 7; if (k != dr8(W_ST + 0x8FC)) { wk_sten(c, rd32(W_GCMP), 0x207, k, 0xFF); wk_w8(W_ST + 0x8FC, (uint8_t)k); } }
    wk_261910(c, P, draw);
}
/* 000C95C8: with haze */
inline void wk_0C95C8(ppu_context* c, uint32_t P, uint32_t draw)
{
    WS f(c, 0xC0); float t; const __m128i v = wk_be(wk_haze(c, rd32(W_VIEW), rd32(rd32(rd32(draw) + 4) + 4), t)), k = wk_be(_mm_setr_ps(t, 0, 0, 1)); int32_t s;
    if ((s = (int32_t)rd32(P + 0x36C)) >= 0) wk_patch(c, P, s, 1, &v);
    if ((s = (int32_t)rd32(P + 0x37C)) >= 0) wk_c1(c, rd32(W_GCMP), s, v);
    if ((s = (int32_t)rd32(P + 0x370)) >= 0) wk_patch(c, P, s, 1, &k);
    if ((s = (int32_t)rd32(P + 0x380)) >= 0) wk_c1(c, rd32(W_GCMP), s, k, 0x141EFC);
    if ((s = (int32_t)rd32(P + 0x360)) >= 0) { const __m128i z = _mm_setzero_si128(); wk_patch(c, P, s, 1, &z); }
    wk_0C7C90(c, P, draw);
}
/* 000CB050: with the light baked for the object */
inline void wk_0CB050(ppu_context* c, uint32_t P, uint32_t draw)
{
    WS f(c, 0xD0);
    if (const uint32_t l = rd32(rd32(rd32(rd32(draw) + 4) + 4) + 0x254)) {
        const uint32_t key = rd32(rd32(rd32(W_CUR)) + 12), n = rd32(l + 4), e = rd32(l);
        for (uint32_t i = 0; (int32_t)i < (int32_t)n; i++) if (const uint32_t x = e + i * 0x50; rd32(x) == key) {
            const __m128i v[3] = { wk_raw(x + 16), wk_raw(x + 32), wk_raw(x + 48) }; int32_t s;
            if ((s = (int32_t)rd32(P + 0x39C)) >= 0) wk_c3(c, rd32(W_GCMP), s, v[0], v[1], v[2]); if ((s = (int32_t)rd32(P + 0x3A0)) >= 0) wk_patch(c, P, s, 3, v); break;
        }
    }
    wk_0C95C8(c, P, draw);
}
/* 0025CF00: a batch: the material's textures and constants, then its pieces */
inline void wk_batch(ppu_context* c, uint32_t P)
{
    WS f(c, 0xB0); const uint32_t cur = rd32(W_CUR), m = rd32(cur);
    if (m) {
        const uint32_t mat = rd32(m + 0x1C); for (uint32_t i = 0; i < rd32(P + 0xDC); i++) wk_tex(c, rd32(W_GCMP), rd32(P + 0x8C + i * 8), rd32(P + 0x90 + i * 8) * 0x2C + mat + 4);
        wk_consts(c, P + 0x8C, mat, rd32(W_ST + 0x7D8), W_GCM); wk_w32(W_ST + 0x7D8, rd32(m + 0x1C));
    } else wk_w32(W_ST + 0x7D8, 0);
    const uint32_t fn = rd32(rd32(rd32(P) + 0x1C));
    for (uint32_t n = cur + 0x10; n; n = rd32(n + 0x30)) for (uint32_t i = 0; (int32_t)i < (int32_t)rd32(n + 4); i++) {
        const uint32_t d = rd32(n) + i * 4;
        if ((int32_t)(i + 1) < (int32_t)rd32(n + 4)) {   /* the next piece, on its way while this one is drawn */
            const uint32_t x = rd32(d + 4); _mm_prefetch((const char*)vm_base + rd32(x + 0x14), _MM_HINT_T0); _mm_prefetch((const char*)vm_base + rd32(x + 12), _MM_HINT_T0); _mm_prefetch((const char*)vm_base + rd32(x + 12) + 64, _MM_HINT_T0);
            if ((int32_t)(i + 3) < (int32_t)rd32(n + 4)) _mm_prefetch((const char*)vm_base + rd32(d + 12), _MM_HINT_T0);
        }
        if (fn == PGM(0x323E40)) wk_323E40(c, P, d); else if (fn == PGM(0x258278)) wk_258278(c, P, d); else if (fn == PGM(0xCB050)) wk_0CB050(c, P, d); else if (fn == PGM(0xC95C8)) wk_0C95C8(c, P, d); else if (fn == PGM(0xC7C90)) wk_0C7C90(c, P, d); else if (fn == PGM(0x261910)) wk_261910(c, P, d);
        else { wk_note(fn); wk_virt(c, P, 0x1C, P, d); }
    }
}
/* 0031E090: how it is mixed with what is there, the view, the batch */
inline void wk_31E090(ppu_context* c, uint32_t P)
{
    WS f(c, 0x90); const uint32_t k = PGM(0x569280) + rd32(rd32(rd32(W_CUR)) + 0x28) * 8, b = rd32(W_GCMP), x = rd32(k + 12), y = rd32(k + 16);
    if (const uint32_t n = wk_room(c, b, 12)) { Pk<12> p(n); p.w(0, 0x80314); p.w(4, x << 16 | (x & 0xFFFF)); p.w(8, y << 16 | (y & 0xFFFF)); p.done(b); }
    const int32_t s = (int32_t)rd32(P + 0x304); if (s >= 0) wk_c4(c, rd32(W_GCMP), s, wk_raw(W_MAT + 16), wk_raw(W_MAT + 32), wk_raw(W_MAT + 48), wk_raw(W_MAT + 64));
    wk_batch(c, P);
}
/* 00260C10: a pass: its state, then its batches one after the other. The list may change meanwhile: the place in it is kept where the game looks for it */
void wk_pass(ppu_context* c, uint32_t P)
{
    JFrame f(c, 0x150); { const uint32_t L = rd32(P + 8); const int32_t k = (int32_t)rd32(L + 0x50); if (k > 0) wk_streams(c, rd32(L + 0x4C), k & 255, W_GCM); if (rd32(W_ST + 0x7D4)) { wk_2(c, rd32(W_GCMP), 0x41FC0, 0); wk_w32(W_ST + 0x7D4, 0); } }   /* 0025AA18 */
    if (rd32(rd32(P + 8) + 0x40)) wk_orig(c, func_0014BA50, P, 0);
    const uint32_t one = rd32(rd32(P + 8) + 4) & 1; if (one) wk_2(c, rd32(W_GCMP), 0x4183C, 0, true);
    wk_alpha(c, rd32(W_GCMP), dr8(P + 0x29)); wk_w32(W_ST + 0x7D8, 0);
    if (const int32_t s = (int32_t)rd32(P + 0x304); s >= 0) {
        const uint32_t v = rd32(W_VIEW) + (dr8(P + 0x2B4) ? 0x180 : 0x130); const __m128 off = wk_vl(P + 0x30);
        if (_mm_movemask_ps(_mm_cmpeq_ps(off, _mm_setzero_ps())) == 15) wk_c4(c, rd32(W_GCMP), s, wk_raw(v), wk_raw(v + 16), wk_raw(v + 32), wk_raw(v + 48));
        else { const WM m = wk_push(wk_m4(v), _mm_cvtss_f32(wk_sp<2>(off))); wk_c4(c, rd32(W_GCMP), s, wk_be(m.r[0]), wk_be(m.r[1]), wk_be(m.r[2]), wk_be(m.r[3])); }
    }
    const uint32_t it = f.b + 0x70; const uint32_t fn = rd32(rd32(rd32(P) + 0x18)); wk_w32(it + 4, rd32(W_ITER)); wk_w32(it, rd32(W_PASS) + 8); wk_w32(W_ITER, it);
    for (;;) {
        const uint32_t n = rd32(rd32(it)); wk_w32(it, n + 8); if (!n) break;
        if (const uint32_t nx = rd32(n + 8)) {   /* the next batch and the one after it: the next one's material and its first piece as well */
            _mm_prefetch((const char*)vm_base + nx, _MM_HINT_T0); _mm_prefetch((const char*)vm_base + nx + 64, _MM_HINT_T0); if (const uint32_t n2 = rd32(nx + 8)) { tr_pre(n2); tr_pre(n2 + 64); }
            if (rd32(nx + 0x14)) { const uint32_t m2 = rd32(nx); if ((int32_t)m2 > 0) tr_pre(rd32(m2 + 0x1C)); tr_pre(rd32(rd32(nx + 0x10))); }
        }
        if (!rd32(n + 0x14)) { c->gpr[3] = rd32(W_VIEW) + 0x380; c->gpr[4] = rd32(W_PASS); c->gpr[5] = n; func_000B0720(c); drain(c); continue; }
        const uint32_t m = rd32(n);
        if ((int32_t)m >= 0) { wk_w32(W_CUR, n); if (fn == PGM(0x31E090)) wk_31E090(c, P); else if (fn == PGM(0x25CF00)) wk_batch(c, P); else { wk_note(fn); wk_virt(c, P, 0x18, P, 0); } }
        else {   /* counts what of it can be seen */
            wk_flush(c, P); uint32_t at = rd32(W_GCM + 8); if (at + 4 > rd32(W_GCM + 4)) { c->gpr[3] = W_GCM; c->gpr[4] = 1; func_003AA4C0(c); drain(c); at = rd32(W_GCM + 8); }
            vm_write32(rd32(rd32(W_VIEW) + 0x700) + ~m * 80 + 0x38, at); at = rd32(W_GCM + 8); wk_w32(W_GCM + 8, at + 4); wk_w32(at, 0); if (dr8(P + 0x29)) { wk_sten(c, rd32(W_GCMP), 0x207, 0, 0xFF); wk_w8(W_ST + 0x8FC, 0); }
        }
        wk_w32(n + 0x14, 0); wk_w32(n + 0x50, n + 0x10); wk_w32(n + 0x40, 0);
    }
    wk_alpha(c, rd32(W_GCMP), 0); if (one) wk_2(c, rd32(W_GCMP), 0x4183C, 1, true);
    if (rd32(W_H + 0x40)) { c->gpr[3] = W_H + 0x18; c->gpr[4] = 5; func_0041D510(c); drain(c); }
    if (rd32(W_ITER) == it) wk_w32(W_ITER, rd32(it + 4)); else { c->gpr[3] = it; func_004843A0(c); drain(c); }
}
/* 0025E418: the start of a pass: its programs, and the constants for the part of the picture it covers */
inline void wk_start(ppu_context* c, uint32_t O)
{
    WS f(c, 0x110); { const uint32_t a = rd32(O + 0x24), lo = rd32(0x918120 + 0x2020); if (a >= lo && lo + 0x690000 > a) { wk_orig(c, func_0032D528, O + 0x24, 0); wk_w8(O + 0x28, 0); } }
    const uint32_t v = rd32(O + 0x14), vo = rd32(v + 0x10), vp = vo ? v + vo : 0, b = rd32(W_GCMP);
    c->gpr[3] = b; c->gpr[4] = vp; n_41AA70(c); drain(c); wk_vp(c, b, vp);
    const int32_t k = (int32_t)(rd32(O + 0x40) + rd32(O + 0x44)); const uint32_t F = rd32(O + 0x1C); wk_w32(F + 8, (rd32(F + 8) & 0xFFFFFF) | (k > 0x2F ? 0x30000000 : (uint32_t)k << 24)); wk_fp(c, rd32(W_GCMP), F); wk_w8(O + 0x28, 0);
    const int32_t s0 = (int32_t)rd32(O + 0x308), s1 = (int32_t)rd32(O + 0x30C); if ((s0 & s1) < 0) return;
    float r[4]; { const uint32_t at = (uint32_t)c->gpr[1] + 0x90; c->gpr[3] = at; func_00196ED0(c); drain(c); for (int i = 0; i < 4; i++) r[i] = rdf(at + i * 4); }
    const float w = (r[2] - r[0]) * 0.5f, h = (r[3] - r[1]) * -0.5f, x = (r[2] + r[0]) * 0.5f, y = (float)((double)(r[3] + r[1]) * -0.5 + 1.0);
    if (s0 >= 0) wk_c1(c, rd32(W_GCMP), s0, wk_be(_mm_setr_ps(w, h, x, y)));
    if (s1 >= 0) { wk_c1(c, rd32(W_GCMP), s1, wk_be(_mm_setr_ps(w, h, 0.5f, 0.5f))); wk_c1(c, rd32(W_GCMP), rd32(O + 0x310), wk_be(_mm_setr_ps(x, y, 0.5f, 0.5f))); }
}
/* 00253028: walks the lists of what stands where, and collects what the box sees */
struct WL { uint32_t cur, end; };
void wk_lists(ppu_context* c, uint32_t head, uint32_t box, uint32_t out)
{
    JFrame f(c, 0x100); if (dr8(head + 8)) { c->gpr[3] = head; func_002524D0(c); drain(c); }
    const __m128 z = _mm_setzero_ps(), half = _mm_set1_ps(0.5f), sign = _mm_set1_ps(-0.0f), far_ = wk_vl(0x9060E0 + 0x130), lo = wk_vl(box), hi = wk_vl(box + 16); static thread_local WM M[1024]; static thread_local WL S[1024];
    for (uint32_t node = rd32(head); node; node = rd32(node + 0x98)) {
        const uint32_t root = rd32(node + 0x70); if (!root) continue;
        uint32_t n = 0, cur = 0, end = 0; WM m = { { _mm_setr_ps(1, 0, 0, 0), _mm_setr_ps(0, 1, 0, 0), _mm_setr_ps(0, 0, 1, 0), _mm_setr_ps(0, 0, 0, 1) } };
        const auto push = [&](uint32_t at, uint32_t len, const WM& w) { if (len && n < 1024) { S[n] = { at, at + (len & 0xFFFF) }; M[n++] = w; } };
        const auto sees = [&](uint32_t p) {   /* a small box, as a shift and three bytes for the middle and for the size */
            const uint8_t* q = vm_base + p; const auto sh = [](int32_t v, uint32_t k) { return k & 32 ? 0 : (int32_t)((uint32_t)v << (k & 31)); };
            const __m128 a = _mm_cvtepi32_ps(_mm_setr_epi32(sh((int8_t)q[1], q[0]), sh((int8_t)q[2], q[0]), sh((int8_t)q[3], q[0]), 0)), h = _mm_cvtepi32_ps(_mm_setr_epi32(sh(q[5], q[4]), sh(q[6], q[4]), sh(q[7], q[4]), 0));
            const __m128 l = _mm_sub_ps(a, h), g = _mm_add_ps(a, h), mid = wk_mad(_mm_add_ps(l, g), half, z), e = _mm_sub_ps(g, mid), o = _mm_add_ps(wk_x3(m, mid), m.r[3]);
            const __m128 x = _mm_add_ps(_mm_add_ps(wk_mad(wk_sp<0>(e), _mm_andnot_ps(sign, m.r[0]), z), wk_mad(wk_sp<1>(e), _mm_andnot_ps(sign, m.r[1]), z)), wk_mad(wk_sp<2>(e), _mm_andnot_ps(sign, m.r[2]), z));
            return (_mm_movemask_ps(_mm_and_ps(_mm_cmpgt_ps(hi, _mm_sub_ps(o, x)), _mm_cmpgt_ps(_mm_add_ps(o, x), lo))) & 7) == 7;
        };
        push(rd32(root + 0x24), rd32(root + 0x20) ? (rd32(root + 0x20) & 0xFFFF) | 0x10000 : 0, m);
        for (;;) {
            if (cur >= end) { if (!n) break; n--; m = M[n]; cur = S[n].cur; end = S[n].end; continue; }
            switch (const uint32_t p = cur; dr8(p)) {
            case 0: cur += dr16(p + 2); break;
            case 1: cur += sees(p + 4) ? 12 : 12 + dr16(p + 2); break;
            case 2: if (sees(p + 4)) push(rd32(p + 12), dr16(p + 2), m); cur += 16; break;
            case 3: cur += 12; break;
            case 4: push(rd32(p + 12), dr16(p + 8), m); cur += 16; break;
            case 5: case 6: push(rd32(p + 12), dr16(p + 8), m); cur += 24; break;
            case 10: push(rd32(p + 4), dr16(p + 2), m); cur += 24; break;
            case 11: {
                if (const uint32_t len = rd32(p + 8)) {
                    WM w; for (int i = 0; i < 4; i++) w.r[i] = wk_x3(m, _mm_setr_ps(rdf(p + 0x18 + i * 12), rdf(p + 0x1C + i * 12), rdf(p + 0x20 + i * 12), 0)); w.r[3] = _mm_add_ps(w.r[3], m.r[3]); push(rd32(p + 4), (len & 0xFFFF) | 0x10000, w);
                }
                cur += 0x48; break; }
            case 12: push(rd32(p + 4), dr16(p + 2), m); cur += 20; break;
            case 13: case 14: push(rd32(p + 4), dr16(p + 2), m); cur += 28; break;
            case 9: {
                const uint32_t o = rd32(p + 4); cur += 8; if (_mm_movemask_ps(_mm_cmpge_ps(wk_sp<2>(wk_vl(o + 0x1C0)), far_)) != 15) break;
                uint32_t q = o; while (q && !dr8(q + 0x58)) q = rd32(q + 0x1C); if (q) break;
                const uint32_t k = rd32(out + 4); if ((int32_t)rd32(out + 12) < (int32_t)(k + 1)) { c->gpr[3] = out; c->gpr[4] = (int64_t)(int32_t)(k + 1); func_00497250(c); drain(c); }
                wk_w32(out + 4, k + 1); wk_w32(rd32(out) + k * 4, o); break; }
            default: return;   /* never: the original would not end either */
            }
        }
    }
}
/* 00337030: does the box touch what the tree of planes stands for */
inline bool wk_tree(uint32_t tree, uint32_t box)
{
    const __m128 z = _mm_setzero_ps(), a = sc_w1(wk_vl(box)), b = sc_w1(wk_vl(box + 16)); uint32_t st[256], k = 0, n = rd32(tree + 4);
    for (;;) {
        const __m128 p = wk_vl(n), x = wk_mad(p, a, z), y = wk_mad(p, b, z), w = wk_sp<3>(p); const float hi = wk_f0(_mm_sub_ps(wk_sum(_mm_max_ps(x, y)), w)), lo = wk_f0(_mm_sub_ps(wk_sum(_mm_min_ps(x, y)), w)); uint32_t in = 0;
        if (!(lo > 0.0f)) {
            const uint32_t o = rd32(n + 16); if (hi < 0.0f) { if (o) { n = o; continue; } if (!k) return false; n = st[--k]; continue; }
            if (o && k < 256) st[k++] = o;
        }
        in = rd32(n + 20); if (!in) return true; n = in;
    }
}
/* 0044A5A8 with 000B0608: the passes in the order they are drawn in. The same steps as the original, so passes that are equal end up in the same places */
struct WQ { uint32_t ea; int32_t k[4]; };
inline int32_t wq(const WQ& a, const WQ& b) { for (int i = 0; i < 4; i++) if (const int32_t d = (int32_t)((uint32_t)a.k[i] - (uint32_t)b.k[i])) return d; return 0; }
inline void wq_mid(WQ& a, WQ& b, WQ& d) { if (wq(b, a) < 0) std::swap(a, b); if (wq(d, b) < 0) std::swap(b, d); if (wq(b, a) < 0) std::swap(a, b); }
inline void wq_turn(WQ& a, WQ& b, WQ& d) { const WQ t = a; a = d; d = b; b = t; }
bool wk_sort(WQ* a, uint32_t n, uint32_t limit)
{
    if (!limit) return false;
    while (n > 32) {
        WQ *end = a + n, *last = end - 1, *mid = a + (n >> 1);
        if (last - a > 40) { const uint32_t s = ((uint32_t)(last - a) >> 3) + 1; wq_mid(a[0], a[s], a[2 * s]); wq_mid(mid[-(ptrdiff_t)s], mid[0], mid[s]); wq_mid(last[-(ptrdiff_t)(2 * s)], last[-(ptrdiff_t)s], last[0]); wq_mid(a[s], mid[0], last[-(ptrdiff_t)s]); } else wq_mid(a[0], mid[0], last[0]);
        WQ *p = mid, *q = mid + 1; while (p > a && !wq(p[-1], p[0])) p--; while (q < end && !wq(*q, *p)) q++;
        WQ *u = q, *l = p;
        for (;;) {
            bool down = u >= end;
            while (!down) { const int32_t r = wq(*p, *u); if (r > 0) { down = true; break; } if (!r) { std::swap(*q, *u); q++; } u++; down = u >= end; }
            while (l > a) { const int32_t r = wq(l[-1], *p); if (r > 0) break; if (!r) { p--; std::swap(*p, l[-1]); } l--; }
            if (l == a) { if (u == end) break; if (q == u) std::swap(*q, *p); else wq_turn(*u, *p, *q); u++; p++; q++; l = a; }
            else if (u == end) { l--; p--; q--; if (l == p) std::swap(*p, *q); else wq_turn(*l, *q, *p); }
            else { l--; std::swap(*u, *l); u++; }
        }
        const uint32_t nl = (uint32_t)(p - a), nr = (uint32_t)(end - q); limit = (limit >> 1) + (limit >> 2);
        if (nl > nr) { if (!wk_sort(q, nr, limit)) return false; n = nl; } else { if (!wk_sort(a, nl, limit)) return false; a = q; n = nr; }
        if (!limit) return false;
    }
    for (uint32_t i = 1; i < n; i++) { const WQ t = a[i]; uint32_t j = i; if (wq(t, a[0]) < 0) j = 0; else while (wq(t, a[j - 1]) < 0) j--; if (j != i) { memmove(a + j + 1, a + j, (i - j) * sizeof(WQ)); a[j] = t; } }
    return true;
}
inline uint32_t wa(ppu_context* c, int i) { return (uint32_t)c->gpr[i]; }
}
static void n_41AF30(ppu_context* c) { const uint32_t s = wa(c, 5); wk_c4(c, wa(c, 3), wa(c, 4), wk_raw(s), wk_raw(s + 16), wk_raw(s + 32), wk_raw(s + 48)); }
static void n_41AE60(ppu_context* c) { const uint32_t s = wa(c, 5); wk_c3(c, wa(c, 3), wa(c, 4), wk_raw(s), wk_raw(s + 16), wk_raw(s + 32)); }
static void n_41AD20(ppu_context* c) { wk_c1(c, wa(c, 3), wa(c, 4), wk_raw(wa(c, 5))); }
static void n_41AC80(ppu_context* c) { wk_c1(c, wa(c, 3), wa(c, 4), wk_be(_mm_setr_ps((float)c->fpr[1], (float)c->fpr[2], (float)c->fpr[3], (float)c->fpr[4])), 0x141EFC); }
static void n_41B180(ppu_context* c) { wk_tex(c, wa(c, 3), wa(c, 4), wa(c, 5)); }
static void n_41B030(ppu_context* c) { wk_fp(c, wa(c, 3), wa(c, 4)); }
static void n_41A950(ppu_context* c) { wk_vp(c, wa(c, 3), wa(c, 4)); }
static void n_25CD40(ppu_context* c) { const uint32_t s = wa(c, 6), k = wa(c, 5); if ((int32_t)k > 16) { func_0025CD40(c); drain(c); return; } __m128i v[16]; for (int32_t i = 0; i < (int32_t)k; i++) v[i] = wk_raw(s + i * 16); wk_patch(c, wa(c, 3), wa(c, 4), (int32_t)k > 0 ? k : 0, v); }
static void n_25BB90(ppu_context* c) { const __m128i v = wk_be(_mm_setr_ps((float)c->fpr[1], (float)c->fpr[2], (float)c->fpr[3], (float)c->fpr[4])); wk_patch(c, wa(c, 3), wa(c, 4), 1, &v); }
static void n_25B920(ppu_context* c) { wk_flush(c, wa(c, 3)); }
static void n_25CF00(ppu_context* c) { wk_batch(c, wa(c, 3)); }
static void n_25B9C8(ppu_context* c) { wk_draw(c, wa(c, 3), wa(c, 4)); }
static void n_323E40(ppu_context* c) { wk_323E40(c, wa(c, 3), wa(c, 4)); }
static void n_258278(ppu_context* c) { wk_258278(c, wa(c, 3), wa(c, 4)); }
static void n_31E090(ppu_context* c) { wk_31E090(c, wa(c, 3)); }
static void n_260C10(ppu_context* c) { wk_pass(c, wa(c, 3)); }
static void n_25E418(ppu_context* c) { wk_start(c, wa(c, 3)); }
static void n_14D858(ppu_context* c) { wk_spu(c, wa(c, 3)); }
static void n_253028(ppu_context* c) { wk_lists(c, wa(c, 3), wa(c, 4), wa(c, 5)); }
static void n_0C95C8(ppu_context* c) { wk_0C95C8(c, wa(c, 3), wa(c, 4)); }
static void n_0CB050(ppu_context* c) { wk_0CB050(c, wa(c, 3), wa(c, 4)); }
static void n_0C7C90(ppu_context* c) { wk_0C7C90(c, wa(c, 3), wa(c, 4)); }
static void n_261910(ppu_context* c) { wk_261910(c, wa(c, 3), wa(c, 4)); }
static void n_169F90(ppu_context* c)
{
    const uint32_t o = wa(c, 5), t = wa(c, 6); JFrame f(c, 0xF0); float k; const __m128i v = wk_be(wk_haze(c, wa(c, 3), wa(c, 4), k)); fx_put(o & ~15u, &v, 16); uint32_t u; memcpy(&u, &k, 4); vm_write32(t, u);
}
static void n_337030(ppu_context* c) { c->gpr[3] = wk_tree(wa(c, 3), wa(c, 4)); }
static void n_44A5A8(ppu_context* c)
{
    const uint32_t a = wa(c, 3), n = wa(c, 4); static WQ q[2048]; if (n - 2 > 2046 || wa(c, 5) != 4 || rd32(wa(c, 6)) != 0xB0608) { if (n == 1 && wa(c, 5) == 4 && rd32(wa(c, 6)) == 0xB0608) return; func_0044A5A8(c); drain(c); return; }
    for (uint32_t i = 0; i < n; i++) { const uint32_t e = rd32(a + i * 4), m = rd32(e); q[i] = { e, { (int32_t)rd32(m + 0x324), (int32_t)rd32(e + 4), (int32_t)rd32(m + 0x328), (int32_t)rd32(m + 0x32C) } }; }
    if (!wk_sort(q, n, n)) { func_0044A5A8(c); drain(c); return; }
    uint32_t t[256]; for (uint32_t i = 0; i < n;) { const uint32_t k = n - i < 256 ? n - i : 256; for (uint32_t j = 0; j < k; j++) t[j] = _byteswap_ulong(q[i + j].ea); fx_put(a + i * 4, t, k * 4); i += k; }
}
/* 00447DAC, the game's memcpy: in one go where nobody watches the memory and the two do not overlap */
static bool wk_copy(ppu_context* c)
{
    const uint64_t n = c->gpr[5]; const uint32_t d = wa(c, 3), s = wa(c, 4); if (n > 0x4000 || (uint64_t)d + n > s && (uint64_t)s + n > d) return false; if (!n) { c->gpr[3] = d; return true; }
    for (uint32_t l = d >> 7; l <= (d + (uint32_t)n - 1) >> 7; l++) if (g_v243a_stflag[l]) return false;
    memcpy(vm_base + d, vm_base + s, n); c->gpr[3] = d; return true;
}
/* only for the offline test: these three are parts of the ones above, or reached another way */
static void n_299AF8(ppu_context* c) { wk_consts(c, wa(c, 3), wa(c, 4), wa(c, 5), wa(c, 6)); }
static void n_29B460(ppu_context* c) { const uint32_t D = wa(c, 3), m = wa(c, 4), t = wa(c, 5), b = wa(c, 6), o = wa(c, 7), V = wa(c, 8), g = wa(c, 10); if (!wk_anim(c, D, m, t & 255, b, o, V, g)) { func_0029B460(c); drain(c); } }
static void n_447DAC(ppu_context* c) { if (!wk_copy(c)) { func_00447DAC(c); drain(c); } }
void wk_census() { fprintf(stderr, "[WALK] kinds:"); for (int i = 0; i < 12; i++) if (s_wkind[i]) fprintf(stderr, " %d:%u", i, s_wkind[i]); fprintf(stderr, " other:"); for (int i = 0; i < 64 && s_wofn[i]; i++) fprintf(stderr, " %X:%u", s_wofn[i], s_wother[i]); fprintf(stderr, "\n"); }
