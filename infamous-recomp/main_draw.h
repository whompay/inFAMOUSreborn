#include "ps3emu/region_addr.h"
/* Included by main_native.cpp only. 003E0400, one drawn piece handed to the SPUs, written by hand, same results bit for bit:
 * the places in the command buffer the SPU job fills in later (each a header and a "wait here" jump per 128 bytes), the texture offsets, and the job itself:
 * parameters, command list (made from the material's template) and the list of what it reads, laid out one after the other in the per-frame heap.
 * r3 the piece A, r4 a skin or 0 (with one: the original), r5 the draw B, r6 the frame's settings C, r7 further command buffers. Calls that do not fit the usual case go to the original before anything is written. */
void func_003E0400(ppu_context*); void func_003AA4C0(ppu_context*); void func_0041F4D0(ppu_context*); void func_0041F640(ppu_context*);
void func_0041B840(ppu_context*); void func_0041B700(ppu_context*); void func_0041BEF0(ppu_context*);
PORT_LOCAL_NS {
inline uint32_t dr16(uint32_t a) { uint16_t v; memcpy(&v, vm_base + a, 2); return _byteswap_ushort(v); }
inline uint32_t dr8(uint32_t a) { return vm_base[a]; }
/* the job's command list and what is brought in before it runs: pieces land one after the other from 0x100, each at the same place within 128 bytes as in memory */
struct DrJob {
    uint64_t at = 0x100; uint32_t nc = 1, nd = 1; uint16_t c[1024 + 64]; uint32_t d[512 + 16][2];
    DrJob() { c[0] = _byteswap_ushort(0x100); d[0][0] = 0x100; d[0][1] = 0; }
    void w(uint64_t v) { c[nc++] = _byteswap_ushort((uint16_t)v); }
    void piece(uint64_t size, uint32_t ea) { d[nd][0] = (uint32_t)size; d[nd++][1] = ea; }
    uint32_t lead(uint32_t ea)   /* writes where it will be; how much in front of it comes along */
    {
        const uint32_t to = (ea - (uint32_t)at) & 127, m = ea & 127; at += to; w(at);
        if (m >= to) return to;
        d[nd - 1][0] += to - m; return m;
    }
    void raw(uint32_t ea, uint64_t size) { const uint32_t l = lead(ea); piece(l + size, ea - l); at += size; }
    void in(uint32_t ea, uint64_t size) { if (ea) raw(ea, size); else w(0); }
    uint32_t big(uint32_t ea, uint64_t size)   /* a piece may be 3F00 bytes and what is in front of it: longer ones in two. The place goes in first, `at` is moved by the caller */
    {
        const uint32_t l = lead(ea);
        if (size > 0x3F00) { piece(l + 0x3F00, ea - l); piece(size - 0x3F00, ea + 0x3F00); } else piece(l + size, ea - l);
        at += size; return l;
    }
};
inline uint32_t dr_words(uint32_t n) { return (n + 15) & ~15u; }
/* command buffer b {.., end +4, next +8}: room for that many words? The original's own refill if not */
inline bool dr_room(ppu_context* c, uint32_t b, uint32_t words)
{
    if (__builtin_expect(words * 4 + rd32(b + 8) <= rd32(b + 4), 1)) return true;
    JFrame f(c, 0x70); c->gpr[3] = b; c->gpr[4] = words; func_003AA4C0(c); drain(c); return !(c->gpr[3] & 0xFF);
}
inline uint32_t dr_align(ppu_context* c, uint32_t b)   /* next at a multiple of 16 */
{
    const uint32_t p = rd32(b + 8), n = (0u - p) & 15; if (!n) return p;
    if (__builtin_expect(p + n > rd32(b + 4), 0)) { JFrame f(c, 0x70); c->gpr[3] = b; c->gpr[4] = 16; func_0041BEF0(c); drain(c); return rd32(b + 8); }
    vm_write32(b + 8, p + n); for (uint32_t i = 0; i < n; i += 4) vm_write32(p + i, 0); return p + n;
}
/* the place at `at` for the SPUs to fill in: a header that skips `skip` bytes behind a jump to itself, one such jump per 128 bytes of `len`; io = what the RSX adds. Next is set by the caller */
inline void dr_hole(ppu_context* c, uint32_t b, uint32_t at, uint32_t skip, uint32_t len, uint32_t io, uint32_t tab)
{
    const uint32_t x = at + io * 4, e = dr16(rd32(tab + 0x34) + ((x >> 19) & 0x1FFE)), off = e <= 0xFF ? e << 20 | (x & 0xFFFFF) : 0xFFFFFFFFu, end = rd32(b + 4);
    if (__builtin_expect(at + 8 + skip > end || at + len > end, 0)) {
        vm_write32(b + 8, at + 4); { JFrame f(c, 0x70); c->gpr[3] = b; c->gpr[4] = skip; func_0041B840(c); drain(c); }
        vm_write32(b + 8, at); { JFrame f(c, 0x70); c->gpr[3] = b; c->gpr[4] = (uint32_t)((int32_t)len >> 2); c->gpr[5] = off; func_0041B700(c); drain(c); } return;
    }
    const uint32_t s = skip | 0x4000; vm_write32(at + 4, ((s << 16 | s >> 16) & 0xFFFF8000) | 0x100);
    const uint32_t v = off | 0x20000000, stop = v + len; uint32_t k = 0;
    for (uint32_t j = v; j < stop; j = (v + (k += 0x80)) & ~127u) vm_write32(at + (j - v), j);
}
inline bool dr_more(ppu_context* c, uint32_t heap, uint32_t n)   /* the per-frame heap: a new piece of at least n */
{
    JFrame f(c, 0x70); const uint32_t d = rd32(rd32(heap + 8)); c->gpr[3] = heap; c->gpr[4] = heap + 4; c->gpr[5] = n; c->ctr = rd32(d); c->gpr[2] = rd32(d + 4); ps3_indirect_call(c); drain(c); c->gpr[2] = PGM(0x0078BFC0ULL); return (c->gpr[3] & 0xFF) != 0;
}
}
static void n_3E0400(ppu_context* ctx)
{
    const uint32_t A = (uint32_t)ctx->gpr[3], skin = (uint32_t)ctx->gpr[4], B = (uint32_t)ctx->gpr[5], C = (uint32_t)ctx->gpr[6], more = (uint32_t)ctx->gpr[7];
    const uint32_t env = rd32((uint32_t)ctx->gpr[2] - 0x79A0), tmpl = rd32(B + 0x10), idx = rd32(B + 0x38), e16 = rd32(A + 4) + idx * 16, n0 = dr16(e16), n1 = dr16(e16 + 2), P = rd32(B + 8), ex1 = rd32(B + 0x28), ex2 = rd32(B + 0x2C);
    const uint64_t flags = vm_read64(B); const int64_t tri = ((int64_t)n0 - n1) * 3; const bool list = (flags & 0x71) || dr8(P) != 0, small = (flags & 0x40) != 0, two = rd32(C + 0x14) == 1;
    if (__builtin_expect(!tmpl || skin || (!list && (uint64_t)tri > 0x2F00) || ex1 > 4 || ex2 > 4 || ex1 + ex2 > 4, 0)) { func_003E0400(ctx); return; }
    uint32_t gcm = rd32(C + 0x10); if (!gcm) gcm = rd32(rd32(env - 0x7FFC));
    const uint32_t A0 = rd32(A), e8 = rd32(A + 0x24) + idx * 8, e48 = rd32(A + 0xC) + idx * 48, verts = dr16(e8) + dr16(e8 + 2), look = rd32(B + 0xC), io = rd32(C + 0x20), tab = rd32(env - 0x7FF0);

    /* what goes into the command buffer as it is: texture offsets that live in the vertex streams, and the draw itself where nothing is left out */
    uint32_t t[160]; uint32_t nt = 0; auto put = [&](uint32_t v) { t[nt++] = _byteswap_ulong(v); }; uint64_t want = two ? 8 : 0;
    for (uint32_t i = 0; i < 16; i++) { const uint32_t b = dr8(look + i); if (!b) continue; if (b <= 0xEF) { want += 8; continue; } put(0x41680 + i * 4); put(dr8(look + 16 + i) + rd32(A0 + (b & 7) * 8 + 4)); }
    if (list) { const uint64_t k = small ? ((uint64_t)tri + 0x7F) >> 6 : ((uint64_t)tri + 0xFF) >> 8; want += (((k - 1) >> 5) + k + 1) * 4 + 0x37; }
    else {
        want += 0xF;
        if (tri) { const uint32_t n = (uint32_t)tri, at = rd32(e16 + 0xC), full = n >> 8, rest = n & 255, k = full + (rest != 0); put(0x8181C); put(at & 0x7FFFFFFF); put(0x10 | at >> 31); put(0x41808); put(5); put(k << 18 | 0x40001824);
            for (uint32_t i = 0; i < full; i++) put(0xFF000000 | i << 8); if (rest) put((rest - 1) << 24 | full << 8); put(0x41808); put(0); }
        if (two) for (int i = 0; i < 4; i++) put(0);
    }
    while (nt & 3) put(0);
    const uint32_t nb = nt * 4; const uint64_t hole = (want & ~15ull) + (two && list ? 16 : 0); const uint32_t all = (uint32_t)((hole + nb) >> 2);
    if (!dr_room(ctx, gcm, all + 3)) return;
    const uint32_t buf = dr_align(ctx, gcm); if (!buf) return;
    const uint32_t heap = rd32(C + 0xC); uint32_t par = rd32(heap);
    if (par + 0xA0 > rd32(heap + 4)) { if (!dr_more(ctx, heap, 0xA0)) return; par = rd32(heap); }
    if (!par) return;
    /* sizes of the places for vertices left over per further buffer */
    const uint32_t v3 = (3 * n0 + 0xFF) >> 8, v12 = (12 * n0 + 0xFF) >> 8; auto span = [](uint32_t v, uint32_t add) { return (uint32_t)((((((uint64_t)v - 1) >> 5) + v + 1) * 4 + add) & ~15ull); }; const uint32_t sa = span(v12, 0x4F), sb = span(v3, 0x47);

    DrJob J; alignas(16) uint8_t p[0x140]; uint32_t np = 0; auto pw = [&](uint32_t o, uint32_t v) { v = _byteswap_ulong(v); memcpy(p + np + o, &v, 4); };
    bool second = false;
    for (uint32_t T = tmpl;;) {
        const uint32_t w = dr16(T); if (!w) break;
        T += 2; if (__builtin_expect(J.nc > 960 || J.nd > 440, 0)) { fprintf(stderr, "[DRAW] a list too long: %08X\n", tmpl); return; }
        switch (w >> 8) {
        case 0x04: {   /* parameters: matrix places, the way the indices go, further buffers */
            const uint32_t at = np; pw(0x10, rd32(C + 0x18)); pw(0x14, rd32(C + 0x1C)); pw(0x1C, 0); memcpy(p + np, vm_base + look, 16); pw(0x20, io + (list ? buf + nb : buf));
            pw(0x24, (uint32_t)hole - (list && two ? 16 : 0)); pw(0x28, two ? buf + nb + io + (uint32_t)hole - 16 : 0); pw(0x18, rd32(B + 0x4C));
            if (!(flags & 4)) { pw(0x2C, 0); np += 0x30; J.w(w); J.raw(par + at, 0x30); break; }
            pw(0x2C, ex1 + ex2); memset(p + np + 0x30, 0, 0x60); uint32_t L = rd32(B + 0x30), q = 0x30;
            for (uint32_t j = 0; j < ex1; j++, L += 16, q += 24) {
                const uint32_t m = more + j * 4, b = rd32(m); if (!dr_room(ctx, b, sa / 4 + 3)) return;
                const uint32_t a = dr_align(ctx, b); if (!a) return;
                pw(q, io + a); pw(q + 4, sa); dr_hole(ctx, b, a, sa - 8, sa, io, tab); vm_write32(b + 8, a + sa); if (!dr8(L + 0xD)) continue;
                uint32_t g[2], ga[2]; for (int k = 0; k < 2; k++) { g[k] = rd32(m + 16 + 16 * k); ga[k] = dr_room(ctx, g[k], sb / 4 + 3) ? dr_align(ctx, g[k]) : 0; }
                if (!ga[0] || !ga[1]) return;
                pw(q + 8, io + ga[0]); pw(q + 0xC, sb); pw(q + 0x10, io + ga[1]); pw(q + 0x14, sb);
                for (int k = 0; k < 2; k++) { const uint32_t h = rd32(m + 16 + 16 * k), o = rd32(h + 8); dr_hole(ctx, h, o, sb - 8, sb, io, tab); vm_write32(h + 8, o + sb); }
            }
            for (uint32_t j = 0; j < ex2; j++, L += 16, q += 24) {
                const uint32_t m = more + (ex1 + j) * 4, b = rd32(m); if (!dr_room(ctx, b, sa / 4 + 3)) return;
                const uint32_t a = dr_align(ctx, b); if (!a) return;
                pw(q + 4, sa); pw(q, io + a); dr_hole(ctx, b, a, sa - 8, sa, io, tab); vm_write32(b + 8, a + sa); if (!dr8(L + 0xD)) continue;
                const uint32_t h = rd32(m + 16); if (!dr_room(ctx, h, sb / 4 + 3)) return;
                const uint32_t o = dr_align(ctx, h); if (!o) return;
                pw(q + 0xC, sb); pw(q + 8, io + o); dr_hole(ctx, h, o, sb - 8, sb, io, tab); vm_write32(h + 8, o + sb);
            }
            np += 0x90; J.w(w); J.raw(par + at, 0x90); break; }
        case 0x05: J.w(w); J.w(J.at); J.piece(0x10, rd32(env - 0x7FF8) + (flags & 8 ? 0x10 : 0)); J.at += 0x10; break;
        case 0x06: J.w(w); J.w(verts); J.w(dr16(e8 + 4)); J.w(small ? dr16(rd32(A + 0x10)) : 0); break;
        case 0x07: { const uint32_t a = rd32(A + 0x24); J.w(w); J.in(a, a ? dr_words(dr16(a + 6) * 8) : 0); J.w(idx); J.w(small ? dr16(rd32(A + 0x10)) : 0); break; }
        case 0x08: { const uint32_t a = rd32(P + 8), b = rd32(A + 0x28); J.w(w); J.in(a, a ? dr_words(dr16(a)) : 0); J.in(b, b ? dr_words(dr16(b)) : 0); break; }
        case 0x09: {   /* a vertex stream with its layout, and a block of the template's own */
            const uint32_t k = (w >> 4) & 15, L = rd32(P + 8), a = rd32(A0 + k * 8), n = dr16(T), r = dr16(T + 2); J.w(w);
            if (a) J.big(a, ((uint64_t)verts * dr16(L + dr16(L + k * 2 + 2) + 2) + 15) & ~15ull); else J.w(0);
            J.w(n); if (r) J.in(rd32(tmpl + r + 4), rd32(tmpl + r)); else J.w(0);
            T += 4; break; }
        case 0x0A: { const uint32_t k = (w >> 4) & 15, a = rd32(A0 + (k + dr8(A + 0x21)) * 8), s = rd32(A + 0x28) + k * 8 + 12; J.w(w);
            if (a) { const uint32_t bits = (dr8(s) + dr8(s + 1) + dr8(s + 2) + dr8(s + 3)) * verts; J.big(a, dr_words((bits >> 3) + ((bits & 7) != 0))); } else J.w(0); break; }
        case 0x0B: { const uint32_t r = tmpl + dr16(T), n = rd32(r); T += 2; J.w(w); J.in(rd32(r + 4), n); J.w(n); break; }
        case 0x0C: case 0x15: {   /* indices: this piece's, or the next one's to blend towards */
            const bool next = w >> 8 == 0x15; if (next && rdf(B + 0x3C) == rdf(env - 0x7FC8)) break;
            const uint32_t e = next ? e16 + 16 : e16, a = rd32(e + 8), n = next ? dr16(e) : n0, how = dr8(P); uint64_t size = 0; const uint32_t tail = (2 * n + 15) >> 3;
            if (how == 0) size = (6 * n + 15) & ~15u;
            else if (how == 1 || how == 2) { int32_t s = (int32_t)(dr16(a + 2) * dr16(a) + 15) >> 3; s += 8 + tail; if (how == 2) s += (dr16(a + 4) + 15) >> 3; size = ((uint64_t)(uint32_t)s + 15) & ~15ull; }
            J.w(w); if (a || how == 1 || how == 2) J.raw(a, size); else J.w(0);
            J.w(n); J.w(dr16(e + 2)); break; }
        case 0x0E: J.w(w); J.in(rd32(B + 0x18), 0x70); break;
        case 0x0F: J.w(w); J.in(rd32(B + 0x1C), 0x40); break;
        case 0x12: J.w(w); J.in(rd32(B + 0x24), (rd32(B + 0x40) * 8 + 0x27) & ~15u); second = true; break;
        case 0x13: { const uint32_t a = par + np; const float f = (float)((double)rdf(env - 0x7FD0) - (double)rdf(B + 0x3C)); uint32_t u; memcpy(&u, &f, 4); pw(0, u); pw(4, 0); pw(8, 0); pw(12, 0); np += 0x10; J.w(w); J.in(a, 0x10); break; }
        case 0x14: {   /* triangle lists: of this part, or of every part up to the last one that has any */
            if (!second) { const uint32_t n = dr16(e8 + 2); J.w(w); J.in(rd32(rd32(A + 8) + idx * 4), dr_words(n * 2)); J.w(n); break; }
            const uint32_t last = rd32(B + 0x40), E = rd32(A + 0x24), L = rd32(A + 8);
            for (uint64_t m = idx; m <= last && J.nc < 1000 && J.nd < 500; m++) { const uint32_t n = dr16(E + (uint32_t)m * 8 + 2); if (!n) continue; J.w(w | (uint32_t)m << 4); J.in(rd32(L + (uint32_t)m * 4), dr_words(n * 2)); J.w(n); }
            break; }
        case 0x18: { J.w(w); uint32_t n[4]; for (int k = 0; k < 4; k++) n[k] = dr16(e48 + k * 2);
            for (int k = 0; k < 4; k++) { J.in(rd32(e48 + 0xC + k * 4), dr_words(n[k])); if (k < 3) J.w(n[k]); }
            J.in(rd32(e48 + 0x1C), dr_words(n[3])); J.w(n[3]); break; }
        case 0x19: {   /* the matrices of the bones it uses, stretch by stretch */
            const uint32_t z = (w & 15) != 1 ? 0x40 : 0x30, n = dr16(e48 + 8), from = rd32(B + 0x14); uint32_t l = rd32(e48 + 0x20); uint64_t sum = 0; J.w(w); J.w(J.at);
            for (uint32_t i = 0; i < n && J.nd < 500; i++, l += 4) { const uint32_t k = dr16(l + 2); J.piece(z * k, from + z * dr16(l)); sum += k; }
            J.w(sum); J.at += z * sum; break; }
        case 0x1A: break;   /* the skin: only with r4 */
        case 0x28: J.w(w); J.w(dr16(T)); T += 2; break;
        case 0x2B: { const uint32_t a = rd32(B + 0x54); J.w(w); J.in(a, a ? rd32(a) * 64 + 0x10 : 0); break; }
        case 0x1F: case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: case 0x29: case 0x2A: case 0x2C: J.w(w); break;
        default: break;
        }
    }
    J.w(0); if (J.nd & 1) J.piece(0, 0);
    while (J.nc & 7) J.w(0);

    /* the command buffer: the place for what the SPUs leave of the indices, and what is there already before or behind it */
    { const uint32_t len = (uint32_t)(hole >> 2) * 4; if (list) dr_hole(ctx, gcm, buf + nb, (uint32_t)(hole - 8) & ~7u, len, io, tab); else dr_hole(ctx, gcm, buf, (uint32_t)hole + nb - 8, len, io, tab);
      if (nb) fx_put(list ? buf : buf + len, t, nb); vm_write32(gcm + 8, buf + all * 4); }
    /* the job: parameters, commands (filled up so that both end at a multiple of 64, counted from where the original has them on its stack), then what it reads and its head */
    if (np) fx_put(rd32(heap), p, np);
    vm_write32(heap, rd32(heap) + np);
    { const uint32_t s0 = (uint32_t)ctx->gpr[1] - 0x2C0, there = s0 - ((0x40 - ((s0 + 0x70) & 63) + 0x1E) & ~15u) - 0x190 - 0x310 - 0x150 + 0x70; while ((np + there + J.nc * 2) & 63) { memset(J.c + J.nc, 0, 16); J.nc += 8; } }
    const uint32_t H = rd32(C + 0xC), nc = J.nc * 2; uint32_t at = rd32(H);
    if (nc + at > rd32(H + 4)) { if (!dr_more(ctx, H, nc)) return; at = rd32(H); }
    if (!at) return;
    fx_put(at, J.c, nc); J.d[0][1] = at; vm_write32(H, at + nc);
    const uint32_t ds = J.nd * 8, tot = (ds + 0x6F) & ~63u; at = rd32(H);
    if (tot + at > rd32(H + 4)) { if (!dr_more(ctx, H, tot)) return; at = rd32(H); }
    if (!at) return;
    { const uint32_t D = rd32(C), prog = rd32(D), stack = (rd32(prog + 0x14) + 0x3FF + rd32(prog + 0x18)) >> 10; alignas(16) uint8_t o[528 * 8 + 128];
      for (uint32_t i = 0; i < J.nd * 2; i++) { const uint32_t v = _byteswap_ulong(J.d[0][i]); memcpy(o + i * 4, &v, 4); }
      const uint64_t h[6] = { 1ull << 41 | 0x10ull << 24 | (uint64_t)(stack & 0xFF) << 16 | 1u << 8, 1ull << 41 | 1ull << 37 | 0x5Cull << 24 | 0x20u << 16 | 1u << 8,
          (uint64_t)((rd32(D + 4) >> 4) & 0x3FFF) << 50 | 1ull << 47 | 1ull << 45 | 2ull << 41 | (prog & ~15u), (uint64_t)(((ds + 15) >> 4) & 0x3FFF) << 50 | 3ull << 46 | 2ull << 41 | 1ull << 37 | (at & ~15u), 3ull << 41 | 3, 5ull << 41 };
      for (int i = 0; i < 6; i++) { const uint64_t v = _byteswap_uint64(h[i]); memcpy(o + ds + i * 8, &v, 8); }
      memset(o + ds + 48, 0, tot - ds - 48); fx_put(at, o, tot); vm_write32(H, at + tot); }
    if (J.at > 0x8000) return;
    /* and into the queue */
    const uint64_t job = 0x30ull << 48 | 1ull << 32 | (uint32_t)(at + ds);
    if (const uint32_t q = rd32(C + 4)) { JFrame f(ctx, 0x90); ctx->gpr[3] = f.b + 0x80; ctx->gpr[4] = q; ctx->gpr[5] = job; func_0041F4D0(ctx); drain(ctx); return; }
    const uint32_t slot = rd32(B + 0x50);
    if (slot == 0xFFFFFFFF) { JFrame f(ctx, 0x90); ctx->gpr[3] = f.b + 0x80; ctx->gpr[4] = rd32(C + 8); ctx->gpr[5] = job; func_0041F640(ctx); drain(ctx); return; }
    std::atomic_thread_fence(std::memory_order_acq_rel); const uint32_t ea = rd32(rd32(rd32(C + 8)) + 0x3C) + slot * 8; ppu_context* const s = g_active_ctx ? g_active_ctx : ctx;
    for (;;) { s->reserve_addr = ea; const uint64_t v = vm_read64(ea); s->reserve_value = v; const bool ok = !v && ppu_stdcx64(ea, v, job); s->reserve_addr = 0; if (v || ok) return; }
}
