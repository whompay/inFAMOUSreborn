#include "ps3emu/region_addr.h"
/* Included by main_native.cpp only: what the main thread does for each character and other moving object once per frame, written by hand.
 *
 * func_00026970(M): the blend tree of an animated object. M +618 = its running clips, a list (+8 next, +C previous); a clip slot: +0 owner,
 * +4 instance, +10 flags (80 = stays when faded out, 40 = the object's own joint table), +14 id, +18 / +1C fade from / to (ticks), +20 / +24 weight
 * then, +28 time, +2C length. The clip (instance +14): +40 {parts of 30 bytes: data, length}, +44 how many, +48 {timed tracks}, +4C, +69 kind.
 * The tree is a stack of nodes in the animation memory (kind 9): 1 = a clip at a time, 2002 = two blended, 1004 = an event, 1003 = a joint table.
 * Anything unusual (no room, a new block) goes to the original node functions. */
bool anim_arena_in(void); void anim_arena_out(void);   /* anim_par.cpp: its helper threads use the same animation memory */
void func_004013C0(ppu_context*); void func_00400DB0(ppu_context*); void func_00400EE8(ppu_context*); void func_004011A8(ppu_context*); void func_00401050(ppu_context*); void func_004012C8(ppu_context*);
void func_000257F0(ppu_context*); void func_0001DCD8(ppu_context*); void func_00388588(ppu_context*);
PORT_LOCAL_NS {
inline uint32_t rd8(uint32_t a) { return vm_base[a]; }
inline void cw32(uint32_t a, uint32_t v) { v = _byteswap_ulong(v); memcpy(vm_base + a, &v, 4); }   /* animation memory: nothing watches it */
inline void cwf(uint32_t a, float f) { uint32_t u; memcpy(&u, &f, 4); cw32(a, u); }
inline float fma1(float a, float b, float c) { return (float)((double)a * b + c); }
inline int32_t ftoi(float f) { return f != f ? INT32_MIN : f >= 2147483648.0f ? INT32_MAX : f <= -2147483648.0f ? INT32_MIN : (int32_t)f; }
struct CharK { bool ok = false; uint32_t clock, iters, big; float zero, eps, one, tick, per, half, lim, full, thr; } s_ck;
inline float ch_weight(uint32_t s, int32_t t)   /* func_00024F98 */
{
    const int32_t a = (int32_t)rd32(s + 0x18); if (a > t) return rdf(s + 0x20);
    const int32_t b = (int32_t)rd32(s + 0x1C); if (b <= t) return rdf(s + 0x24);
    const float f = rdf(s + 0x20), d = (float)(int32_t)((uint32_t)b - (uint32_t)a) * s_ck.tick, n = (float)(int32_t)((uint32_t)t - (uint32_t)a) * s_ck.tick;
    return fma1(n / d, rdf(s + 0x24) - f, f);
}
struct Tree {
    ppu_context* ctx; uint32_t sp, toc, L, A, b, arr, cap, ev1, ev2; int32_t n; bool slow; uint32_t st[256]; uint16_t dep[256];
    void go(void (*f)(ppu_context*)) { cw32(b, (uint32_t)n); ctx->gpr[1] = sp; ctx->gpr[2] = toc; ctx->gpr[3] = b; f(ctx); drain(ctx); ctx->gpr[1] = sp; n = (int32_t)rd32(b); slow = true; }
    uint32_t node(uint32_t len)   /* func_003FF4E8, kind 9 */
    {
        const bool l = anim_arena_in(); const uint32_t s = rd32(A + 0x10), room = rd32(A + 0x14), h = rd32(A + 0x5C); uint32_t r = 0;
        if (h) { const uint32_t at = rd32(h + 4), sz = rd32(h + 8), e = at + sz; if (s == e && room >= len) { cw32(A + 0x14, room - len); cw32(A + 0x10, s + len); cw32(h + 8, sz + len); cw32(A + 0x60, e); r = e; } }
        else {
            const uint32_t pad = (0u - (s + 0x10)) & 3, need = pad + len + 0x10, hd = s + ((0u - s) & 3), first = rd32(A + 0x64), last = rd32(A + 0x68), d = s + pad + 0x10;
            if (room >= need && first && rd32(last + 0xC) < d) { cw32(hd + 8, need); cw32(hd + 0xC, d); cw32(hd + 4, s); cw32(hd, 0); cw32(A + 0x14, room - need); cw32(A + 0x10, s + need); cw32(A + 0x5C, hd); cw32(last, hd); cw32(A + 0x68, hd); cw32(A + 0x60, d); r = d; }
        }
        if (l) anim_arena_out(); return r;
    }
    bool begin()   /* func_004013C0 */
    {
        const uint32_t a0 = rd32(rd32(L - 0x7FFC)), vt = rd32(a0), S = rd32(rd32(L - 0x8000)); A = a0; n = -1; slow = false;
        if (rd32(rd32(vt + 8)) == PGM(0x3FF4E8) && rd32(rd32(vt + 0x10)) == PGM(0x3FED18) && rd32(rd32(rd32(S) + 8)) == PGM(0x4FCC00)) {
            const bool l = anim_arena_in(); const uint32_t F = rd32(A + 0x20), h7 = rd32(A + 0x48), h8 = rd32(A + 0x4C), sz = rd32(S - 4 + 0x50); bool ok = (F & 0x18) == 0x18 && h7 && h8 && S - 4 == A && sz < rd32(h8 + 8);
            if (ok) { cw32(A + 0x20, F & ~0x18u); cw32(A + 0x60, 0); cw32(A + 0x5C, 0); b = rd32(h7 + 0xC); arr = rd32(h8 + 0xC); cap = sz >> 2; }
            if (l) anim_arena_out(); if (ok) { cw32(b + 8, arr); cw32(b + 4, cap); return true; }
        }
        ctx->gpr[1] = sp; ctx->gpr[2] = toc; func_004013C0(ctx); drain(ctx); ctx->gpr[1] = sp; b = (uint32_t)ctx->gpr[3]; slow = true; return false;
    }
    void leaf(float t, uint32_t clip, uint32_t x)   /* func_00400DB0 */
    {
        if (!slow && (uint32_t)(n + 1) < cap && n < 250) if (const uint32_t e = node(0x10)) { cw32(e, 0x10001); cwf(e + 4, t); cw32(e + 8, clip); cw32(e + 0xC, x); n++; st[n] = e; dep[n] = 1; cw32(arr + 4 * n, e); return; }
        ctx->gpr[4] = clip; ctx->gpr[6] = (uint64_t)(int64_t)(int32_t)x; ctx->fpr[1] = t; go(func_00400DB0);
    }
    void blend(float w, uint32_t kind)   /* func_00400EE8 */
    {
        if (!slow) { if (n <= 0) return;
            if (const uint32_t e = node(0x1C)) {
                const uint32_t p = dep[n - 1], q = dep[n]; uint32_t d = 0, h = 0; if (p && q) { if (p < q) { d = q; h = 0x8000; } else d = p > q + 1 ? p : q + 1; if (d > 255) d = 0; h |= d; }
                cw32(e, 0x20020000 | h); cw32(e + 4, st[n - 1]); cw32(e + 8, st[n]); cw32(e + 0xC, kind); cwf(e + 0x10, w); cw32(e + 0x14, 0); cw32(e + 0x18, 0); n--; st[n] = e; dep[n] = (uint16_t)d; cw32(arr + 4 * n, e); return; } }
        ctx->gpr[4] = kind; ctx->gpr[6] = ctx->gpr[7] = ctx->gpr[8] = 0; ctx->fpr[1] = w; go(func_00400EE8);
    }
    void one(uint32_t type, uint32_t a, uint32_t c, uint32_t d)   /* 1004 func_004011A8, 1003 func_00401050 */
    {
        if (!slow) { if (n < 0) return; if (const uint32_t e = node(0x14)) { cw32(e, type << 16 | dep[n]); cw32(e + 4, st[n]); cw32(e + 8, a); cw32(e + 0xC, c); cw32(e + 0x10, d); st[n] = e; cw32(arr + 4 * n, e); return; } }
        if (type == 0x1004) { ctx->gpr[4] = c; ctx->gpr[5] = d; ctx->gpr[6] = a; go(func_004011A8); } else { ctx->gpr[5] = a; ctx->gpr[6] = c; ctx->gpr[7] = d; go(func_00401050); }
    }
    static bool listed(int32_t a, int32_t c, int32_t d, uint32_t e)   /* func_00028F98: is {clip, instance, part} in the entry's sorted list; -1 = any */
    {
        const int32_t k = (int32_t)rd32(e + 0x1C); uint32_t p = rd32(e + 0x18);
        for (int32_t i = 0; i < k; i++, p += 12) {
            const int32_t x = (int32_t)rd32(p); if (x < a) continue; if (x > a) return false;
            const int32_t y = (int32_t)rd32(p + 4); if (y != -1) { if (y < c) continue; if (y > c) return false; }
            const int32_t z = (int32_t)rd32(p + 8); if (z == -1) return true; if (d == -1) return false; if (z >= d) return z == d;
        }
        return false;
    }
    void events(uint32_t ev, uint32_t owner, uint32_t inst, int32_t part)   /* func_000295D0; part: byte offset into the owner's list of part numbers, -1 = its first, if any */
    {
        const int32_t k = (int32_t)rd32(ev + 4); if (k <= 0) return; const uint32_t o = rd32(owner + 0x14), l = rd32(ev);
        const int32_t a = (int32_t)rd32(o + 0xC), c = (int32_t)rd32(rd32(inst + 0x14) + 0xC), d = part >= 0 ? (int32_t)rd32(rd32(o + 0x5C) + part) : rd32(o + 0x60) ? (int32_t)rd32(rd32(o + 0x5C)) : -1;
        for (int32_t i = 0; i < k; i++) { const uint32_t e = rd32(l + 4 * i); if (listed(a, c, d, e) && (int32_t)rd32(e + 0x14) > 0) one(0x1004, e, ev1, ev2); }
    }
    void joints(uint32_t M)   /* func_00025030 */
    {
        const uint32_t x = rd32(M + 0x610), t = rd32(x + 0x14); if (!t) return; const uint32_t j = rd32(x + 0x18); one(0x1003, t, j, j + 4 * rd8(rd32(x) + 0x15));
    }
    uint32_t end()   /* func_004012C8, func_00409450: the top node, if exactly one is left; numbers how deep each is */
    {
        const uint32_t h7 = rd32(A + 0x48), h8 = rd32(A + 0x4C); cw32(b, (uint32_t)n);
        if (!slow) {
            const bool l = anim_arena_in(); const uint32_t F = rd32(A + 0x20); const bool ok = !(F & 0x180000) && rd32(h7 + 0xC) == b && rd32(h8 + 0xC) == arr; if (ok) cw32(A + 0x20, F | 0x18);
            if (l) anim_arena_out(); if (ok) return n ? 0 : st[0];
        }
        go(func_004012C8); return (uint32_t)ctx->gpr[3];
    }
};
inline float ch_mod(ppu_context* ctx, float x, float m)   /* func_00388588: x mod m, never below 0 */
{
    const float ax = fabsf(x); float r;
    if (__builtin_expect(m > 1e-30f && m < 1e30f && ax < 1e30f, 1)) { r = ax < m ? x : ax < 2 * m ? (x < 0 ? -(ax - m) : ax - m) : fmodf(x, m); return r >= 0 ? r : r + m; }
    ctx->fpr[1] = x; ctx->fpr[2] = m; func_00388588(ctx); drain(ctx); return (float)ctx->fpr[1];
}
/* the parts with weight, first the positive ones, then the negative ones (only if there are any) */
template <class W, class B> inline void ch_parts(int32_t cnt, float eps, W w, B body)
{
    float best = rdf(s_ck.big + 0x28), sg = s_ck.one;
    for (int pass = 0;;) { for (int32_t i = 0; i < cnt; i++) { const float x = w(i); if (sg * x >= eps) body(i, x); else if (!(best < x)) best = x; } if (best > s_ck.lim || ++pass > 1) return; sg = -sg; }
}
}
static void n_026970(ppu_context* ctx)
{
    const uint64_t r1 = ctx->gpr[1]; const uint32_t M = (uint32_t)ctx->gpr[3], toc = (uint32_t)ctx->gpr[2], K = rd32(toc - 0x7F98); CharK& k = s_ck;
    if (!k.ok) { k.clock = rd32(K - 0x8000); k.iters = rd32(K - 0x7FF0); k.big = rd32(K - 0x7FB0); k.zero = rdf(K - 0x7FFC); k.eps = rdf(K - 0x7F88); k.one = rdf(K - 0x7FCC); k.tick = rdf(K - 0x7FC4); k.per = rdf(K - 0x7F98); k.half = rdf(K - 0x7F90); k.lim = rdf(K - 0x7F80); k.full = rdf(K - 0x7F70); k.thr = rdf(K - 0x7F68); k.ok = true; }
    Tree T; T.ctx = ctx; T.sp = (uint32_t)r1 - 0x220; T.toc = toc; T.L = rd32(toc - 0x7954); { const uint32_t E = rd32(toc - 0x7F90); T.ev1 = rd32(E - 0x7FDC); T.ev2 = rd32(E - 0x7FD8); }
    const uint32_t X = rd32(M + 0x610); const int32_t now = (int32_t)rd32(k.clock + (X && rd8(X + 0x1C) ? 0x24 : 4)); T.begin();
    uint32_t tags = rd32(M + 0x698); if (tags) vm_write32(M + 0x698, 0);
    const uint32_t ev = M + 0x674; int32_t last = INT32_MIN; const float eps = k.eps, zero = k.zero, one = k.one; float left = zero; bool any = false;
    uint32_t cur = M + 0x618, s;
    /* a call that may take clips off the list: the place in it is known to the game meanwhile */
    auto shared = [&](void (*f)(ppu_context*), uint32_t at) { const uint32_t was = rd32(k.iters); cw32(T.sp + 0x70, at); cw32(T.sp + 0x74, was); vm_write32(k.iters, T.sp + 0x70); ctx->gpr[1] = T.sp; ctx->gpr[2] = toc; f(ctx); drain(ctx); ctx->gpr[1] = T.sp; vm_write32(k.iters, was); return rd32(T.sp + 0x70); };
    auto gone = [&]() { ctx->gpr[3] = M; ctx->gpr[4] = s; cur = shared(func_000257F0, s + 8); };
    auto unit = [&](float x) { const float y = x - one >= 0 ? one : x; return y >= 0 ? y : zero; };
    while ((s = rd32(cur)) != 0) {
        cur = s + 8; const uint32_t inst = rd32(s + 4), clip = rd32(inst + 0x14); const int32_t id = (int32_t)rd32(s + 0x14); const uint32_t kind = rd8(clip + 0x69);
        const uint32_t bit = 1u << ((id > 15 ? 15 : id < -16 ? -16 : id) + 16);
        if (tags & bit) {
            tags &= ~bit; const float a = rdf(s + 0x20), b = rdf(s + 0x24);
            if (!(a >= b)) {   /* fades in: the older clips of the same id fade out one after the other, not all at once */
                const uint32_t t0 = rd32(s + 0x18); uint32_t p = rd32(s + 8); const float per = (float)(int32_t)(rd32(s + 0x1C) - t0) * k.tick / (b - a);
                if (p && (int32_t)rd32(p + 0x14) == id) {
                    for (uint32_t q; (q = rd32(p + 8)) != 0 && (int32_t)rd32(q + 0x14) == id;) p = q;
                    if (!(rdf(p + 0x24) >= rdf(p + 0x20))) { const float f = per * k.per; uint32_t t = t0;
                        for (;;) { const float w = ch_weight(p, (int32_t)t0); if (!(w < zero)) { vm_write32(p + 0x18, t); wf(p + 0x20, w); t += (uint32_t)ftoi(fma1(w, f, k.half)); vm_write32(p + 0x1C, t); }
                            p = rd32(p + 0xC); if (!p || rdf(p + 0x24) >= rdf(p + 0x20)) break; } }
                }
                if (rd8(rd32(rd32(s + 4) + 0x14) + 0x69) == 4) wf(s + 0x20, rdf(rd32(inst + 0x1C) + 0x80));
            }
        }
        const float w = ch_weight(s, now);
        if (!(fabsf(w) >= eps)) { if (!(rd8(s + 0x10) & 0x80)) gone(); continue; }
        if (last != id) {   /* what the older clips of this id leave */
            float sum = w;
            for (uint32_t p = rd32(s + 8); p && (int32_t)rd32(p + 0x14) == id; p = rd32(p + 8)) {
                const uint32_t c = rd32(rd32(p + 4) + 0x14); if (rd8(c + 0x69) & 0xB) continue; const uint32_t m = rd32(c + 0x44); if (!m || (m == 1 && !rd32(rd32(c + 0x40)))) continue; sum = sum + ch_weight(p, now); }
            left = one - sum; if (!(left >= 0)) left = zero;
        }
        uint32_t kn = kind, ka = kind & 0xB; float share = w;
        if (kind == 4) {   /* the same clip before or after this one makes up for it */
            const uint32_t p = rd32(s + 8), q = rd32(s + 0xC), me = rd32(s + 4);
            if (p && rd32(p + 4) == me && !(fabsf(w + ch_weight(p, now)) >= eps)) { last = id; continue; }
            if (q && rd32(q + 4) == me && !(fabsf(w + ch_weight(q, now)) >= eps)) { last = id; continue; }
            ka = 0;
        }
        if (!ka) {
            const float t = left + w, u = t - one >= 0 ? one : t; share = (u - left) / u; left = u;
            if (!(fabsf(share) >= eps)) { last = id; if (!(rd8(s + 0x10) & 0x80)) gone(); continue; }
        }
        const uint32_t owner = rd32(s), info = clip + 0x40, parts = rd32(info); const int32_t cnt = (int32_t)rd32(info + 4), tracks = (int32_t)rd32(clip + 0x4C); last = id;
        if (!cnt) continue;
        auto frames = [](uint32_t d) { return (float)((int32_t)rd16u(d + 0x22) - 1); };
        bool pushed = false;
        if (cnt == 1) {
            const uint32_t d = rd32(parts); if (!d) continue;
            T.leaf(unit(rdf(s + 0x28) / rdf(s + 0x2C)) * frames(d), d, 0); T.events(ev, owner, inst, -1);
        } else {
            const uint32_t tab = rd32(rd32(inst + 0x1C) + 0x98); auto weight = [&](int32_t i) { return rdf(tab + 4 * i); };
            if (!tracks) {
                const float t = unit(rdf(s + 0x28) / rdf(s + 0x2C)); float sum = zero;
                ch_parts(cnt, eps, weight, [&](int32_t i, float x) { const uint32_t d = rd32(parts + i * 0x30); if (!d) return; sum = sum + x; T.leaf(t * frames(d), d, 0); T.events(ev, owner, inst, i * 4); if (pushed) T.blend(x / sum, 0); pushed = true; });
            } else {
                float at = zero; { const float a = rdf(s + 0x28), b = rdf(s + 0x2C); if (!(a < zero)) at = a - b >= 0 ? b : a; }
                bool more = false; const int32_t nt = (int32_t)rd32(clip + 0x4C); uint32_t trk = rd32(clip + 0x48);
                for (int32_t j = 0; j < nt || (j == 0 && nt > 0); j++, trk += 0x14) {
                    const uint32_t row = rd32(trk + 4), tm = rd32(trk + 8); float f0 = k.full;
                    if (cnt > 0) {   /* where in the round the parts are, on average */
                        float rest = zero, sum = zero, ref = zero; bool have = false;
                        for (int32_t i = 0; i < cnt; i++) { const float x = weight(i); if (!(x > zero)) continue; float f = rdf(tm + i * row * 4) / rdf(parts + i * 0x30 + 4);
                            if (!have) ref = f; else { f = f - ref; if (f < k.thr || f > k.half) f = ch_mod(ctx, f + k.half, one) - k.half; rest = fma1(f, x, rest); } sum = sum + x; have = true; }
                        f0 = fma1(ref, sum, rest) / sum;
                    }
                    const float len = rdf(s + 0x2C); float t = ch_mod(ctx, -(float)((double)len * f0 - at), len), f1, in; int32_t seg = 0;
                    for (;;) {   /* the stretch between two marks that this is in */
                        if (cnt > 0) { float a = zero, b = zero; const int32_t nx = row ? (seg + 1) - (int32_t)((seg + 1) / (int32_t)row) * (int32_t)row : seg + 1;
                            for (int32_t i = 0; i < cnt; i++) { const float x = weight(i); if (!(x > zero)) continue; b = b + x; const uint32_t r = tm + i * row * 4; float d = rdf(r + nx * 4) - rdf(r + seg * 4); if (d < zero) d = d + rdf(parts + i * 0x30 + 4); a = fma1(d, x, a); }
                            f1 = a / b; if (!(t > f1)) { in = t / f1; break; } } else f1 = k.full;
                        if ((int32_t)row <= ++seg) { seg--; in = one; break; } t = t - f1;
                    }
                    if (const uint32_t p = rd32(inst + 0x38) + j * 4; (int32_t)rd32(p) != seg) {   /* func_0001DE70: tells the game */
                        vm_write32(p, (uint32_t)seg); ctx->gpr[3] = rd32(inst + 0x1C); ctx->gpr[4] = s; ctx->gpr[5] = (uint64_t)(int64_t)(int32_t)rd32(rd32(clip + 0x48) + j * 0x14); ctx->gpr[6] = (uint64_t)(int64_t)seg; cur = shared(func_0001DCD8, cur); }
                    pushed = false; float sum = zero; const int32_t nx = row ? (seg + 1) - (int32_t)((seg + 1) / (int32_t)row) * (int32_t)row : seg + 1;
                    ch_parts(cnt, eps, weight, [&](int32_t i, float x) { const uint32_t pt = parts + i * 0x30, d = rd32(pt); if (!d) return; sum = sum + x; const uint32_t r = tm + i * row * 4; const float a = rdf(r + seg * 4), l = rdf(pt + 4);
                        T.leaf(ch_mod(ctx, fma1(in, ch_mod(ctx, rdf(r + nx * 4) - a, l), a), l) / l * frames(d), d, rd32(trk + 0x10)); T.events(ev, owner, inst, i * 4); if (pushed) T.blend(x / sum, 0); pushed = true; });
                    if (more) T.blend(k.half, 0); more = true;
                }
                pushed = nt > 0;
                if (const uint32_t x3 = rd32(clip + 0x3C)) {
                    const float t = unit(rdf(s + 0x28) / rdf(s + 0x2C)); float sum = zero;
                    ch_parts(cnt, eps, weight, [&](int32_t i, float x) { const uint32_t d = rd32(parts + i * 0x30); if (!d) return; sum = sum + x; T.leaf(frames(d) * t, d, x3); T.events(ev, owner, inst, i * 4); if (pushed) T.blend(x / sum, 0); pushed = true; });
                }
            }
        }
        if (rd8(s + 0x10) & 0x40) T.joints(M);
        if (!any) { any = true; continue; }
        if (!ka || (cnt != 1 && !(kn & 2) && tracks)) { T.blend(share, 0); continue; }
        /* an additive clip: its difference to its rest position */
        T.blend(share / (share + one), 1); pushed = false;
        if (cnt == 1 || kn & 2) {
            const uint32_t d = rd32(parts); T.leaf((kn & 9 ? rdf(clip + 0x6C) : unit(rdf(s + 0x28) / rdf(s + 0x2C))) * frames(d), d, 0); T.events(ev, owner, inst, -1);
        } else {
            const float rest = rdf(clip + 0x6C), t = kn & 8 ? unit(rdf(s + 0x28) / rdf(s + 0x2C)) : zero; const uint32_t tab = rd32(rd32(inst + 0x1C) + 0x98); float sum = zero;
            ch_parts(cnt, eps, [&](int32_t i) { const float x = rdf(tab + 4 * i); return t == zero ? x : fma1(t, (i ? 0.0f : 1.0f) - x, x); },
                [&](int32_t i, float x) { const uint32_t d = rd32(parts + i * 0x30); if (!d) return; sum = sum + x; T.leaf(rest * frames(d), d, 0); T.events(ev, owner, inst, i * 4); if (pushed) T.blend(x / sum, 0); pushed = true; });
        }
        if (rd8(s + 0x10) & 0x40) T.joints(M);
        T.blend(-share, 1);
    }
    ctx->gpr[3] = T.end(); ctx->gpr[1] = r1; ctx->gpr[2] = toc;
}
