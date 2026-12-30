#include "ps3emu/region_addr.h"
/* Included by main_native.cpp only. The setup of particle systems and small drawn effects, written by hand, same results bit for bit.
 * 002CF5C8: one job for the SPUs: checks its {size, address, flags} list, writes the list of input pieces, the job's commands and its parameter block, and puts it in the queue.
 * 002235C0: the particle job of one block of sparks (the original collects its list in a shared scratch heap behind a lock; here it is on our own stack).
 * 00222D30: all blocks of one particle system: view and placement matrices, new vertex space, one job each; empty blocks go back to the pool.
 * 002601F8: the vertex attributes of a draw, written into the command buffer in one go. */
void func_002CF5C8(ppu_context*); void func_002235C0(ppu_context*); void func_00222D30(ppu_context*); void func_002601F8(ppu_context*); void func_00362480(ppu_context*); void func_0055C74C(ppu_context*);
void func_00387640(ppu_context*); void func_00220308(ppu_context*); void func_003576C8(ppu_context*); void func_0021C6F8(ppu_context*); void func_004AD270(ppu_context*); void func_002208E0(ppu_context*);
extern "C" unsigned char g_v243a_stflag[];
PORT_LOCAL_NS {
/* a run of guest memory from ours: whole lines at once where nobody watches the line, else in the usual steps */
inline void fx_put(uint32_t ea, const void* src, uint32_t n)
{
    const uint8_t* s = (const uint8_t*)src;
    while (n) {
        const uint32_t k = 128 - (ea & 127) < n ? 128 - (ea & 127) : n;
        if (__builtin_expect(g_v243a_stflag[ea >> 7] == 0, 1)) memcpy(vm_base + ea, s, k);
        else for (uint32_t i = 0; i < k; i += 4) { uint32_t w; memcpy(&w, s + i, 4); vm_write32(ea + i, _byteswap_ulong(w)); }
        ea += k; s += k; n -= k;
    }
}
/* takes n bytes from a shared pool (its top at ea), other threads and SPUs doing the same. ppu_stwcx32 only stores for a thread that holds a reservation: it has to be made first, on the context the
 * thread counts as active, or this never ends */
inline uint32_t fx_take(ppu_context* c, uint32_t ea, uint32_t n)
{
    ppu_context* const s = g_active_ctx ? g_active_ctx : c;
    for (;;) { s->reserve_addr = ea; const uint32_t b = rd32(ea); s->reserve_value = b; const bool ok = ppu_stwcx32(ea, b, b + n); s->reserve_addr = 0; if (ok) return b; }
}
struct FxEnt { uint32_t size, at, how; };   /* how: 1 = read by the job, 2 = given to it as an address */
/* the per-frame heap: pieces {start, end, next free} at +C, how many at +10, the one in use at +1C */
uint32_t fx_alloc(ppu_context* c, uint32_t heap, uint32_t size, uint32_t align)
{
    if (!size) return 0;
    const uint32_t vt = rd32(heap);
    if (rd32(rd32(vt)) == PGM(0x361A30) && rd32(rd32(vt + 0xC)) == PGM(0x362680)) {
        const uint32_t i = rd32(heap + 0x1C);
        if ((int32_t)rd32(heap + 0x10) > (int32_t)i) { const uint32_t p = rd32(heap + 0xC) + i * 12, at = (rd32(p + 8) + align - 1) & (0u - align); if (rd32(p + 4) >= at + size) { vm_write32(p + 8, at + size); return at; } }
    }
    JFrame f(c, 0x70); c->gpr[3] = size; c->gpr[4] = align; c->gpr[5] = heap; func_00362480(c); drain(c); return (uint32_t)c->gpr[3];
}
inline uint64_t fx_dma(uint32_t at, uint32_t size, uint32_t how, uint32_t to, uint32_t part) { return (uint64_t)((size >> 4) & 0x3FFF) << 50 | (uint64_t)how << 44 | 2ull << 41 | (uint64_t)(to & 15) << 37 | (uint64_t)(part & 31) << 32 | (at & ~15u); }
/* job kind `kind` of job set D over n entries; after = -1 or the counter it must wait for. out: {u16 number, queue, stamp}; false = no room */
bool fx_job(ppu_context* c, uint32_t out, uint32_t D, uint32_t kind, const FxEnt* E, uint32_t n, int32_t after)
{
    const uint32_t q = D + 0x24, env = rd32((uint32_t)c->gpr[2] - 0x7B98), heap = rd32(env - 0x8000) + 8;
    uint32_t total = 0, pieces = 0, np = 0; alignas(16) uint8_t par[32] = {}; bool ok = rd32(q + 0x28) < rd32(q + 0x24) - 1;
    for (uint32_t i = 0; ok && i < n; i++) {
        const FxEnt& e = E[i];
        if (e.how & 1) { total += e.size; if (total > 0x40000) { ok = false; break; } pieces += (e.size + 0x3FFF) >> 14; }
        if (!(e.how & 2) || !e.at) continue;
        if (np > 2) { ok = false; break; }
        const uint32_t w = _byteswap_ulong(e.at); memcpy(par + 8 + 4 * np, &w, 4); par[4 + np] = e.how & 1 ? 0 : (uint8_t)((int32_t)(((e.size + 15) & ~15u) + 0x3FF) / 1024); np++;
    }
    if (!ok) { vm_write16(out, 0); vm_write32(out + 4, 0); vm_write32(out + 8, 0xFFFFFFFF); return false; }
    { const uint32_t w = _byteswap_ulong(np); memcpy(par, &w, 4); }
    const uint32_t lsize = (pieces * 8 + 15) & ~15u, list = fx_alloc(c, heap, lsize, 0x80);
    { uint64_t L[40]; uint32_t k = 0, at = list; auto add = [&](uint32_t s, uint32_t a) { L[k++] = _byteswap_uint64((uint64_t)s << 32 | a); if (k == 40) { fx_put(at, L, 320); at += 320; k = 0; } };
      uint32_t m = 0; for (uint32_t i = 0; i < n; i++) if ((E[i].how & 1) && (int32_t)E[i].size > 0) { uint32_t s = E[i].size, a = E[i].at; while (s > 0x4000) { add(0x4000, a); s -= 0x4000; a += 0x4000; m++; } add(s, a); m++; }
      for (; m * 8 < lsize; m++) add(0, 0);
      if (k) fx_put(at, L, k * 8); }
    const uint32_t T = rd32(rd32(env - 0x7FE0) + kind * 4), ns = rd32(T), segs = rd32(T + 4), prog = rd32(T + 8); uint32_t sum = 0;
    for (uint32_t i = 0; i < ns; i++) sum += rd32(segs + i * 12 + 4);
    const uint32_t jsize = (((after != -1) + ns + 5 + sum) * 8 & ~15u) + 0x20, J = fx_alloc(c, heap, jsize, 0x80);
    uint64_t C[64]; uint32_t k = 0, at = J; auto cmd = [&](uint64_t v) { C[k++] = _byteswap_uint64(v); if (k == 64) { fx_put(at, C, 512); at += 512; k = 0; } };
    auto room = [&](uint32_t to, uint32_t cnt, uint32_t where, uint32_t kb) { cmd(1ull << 41 | (uint64_t)(to & 15) << 37 | (uint64_t)(where & 255) << 24 | (uint64_t)(kb & 255) << 16 | (cnt & 127) << 8); };
    uint32_t where = (rd32(prog + 0x14) + 0x3FF + rd32(prog + 0x18)) >> 10;
    room(ns, 1, 0x10, where); where += 0x10;
    for (uint32_t i = 0; i < ns; i++) { const uint32_t s = segs + i * 12, kb = rd32(s + 8) >> 10, cnt = rd32(s); room(i, cnt, where, kb); where += kb * cnt; }
    cmd(1ull << 47 | fx_dma(prog, rd32(T + 0xC), 2, ns, 0));
    for (uint32_t i = 0; i < ns; i++) for (uint32_t j = 0, m = rd32(segs + i * 12 + 4); j < m; j++)
        if (total && !(i | j)) cmd(3ull << 46 | fx_dma(list, lsize, 0, 0, 0)); else cmd(fx_dma(0, 0, 0, i, j));
    cmd(3ull << 41 | ((ns + 1) & 32 ? 0xFFFFFFFFu : (1u << ((ns + 1) & 31)) - 1));
    if (after != -1) { const uint32_t w = D + 0x60 + (uint32_t)after * 4; cmd(4ull << 41 | w); ppu_atomic_add16(w, 1); }
    cmd(5ull << 41 | (uint64_t)(ns & 15) << 37);
    if (k) { fx_put(at, C, k * 8); at += k * 8; }
    at = (at + 15) & ~15u; fx_put(at, par, 32); at += 32;
    /* into the queue: {slots, .., how many so far} at +20 */
    std::atomic_thread_fence(std::memory_order_acq_rel);
    const uint32_t num = rd32(q + 0x28); vm_write32(q + 0x28, num + 1); vm_write64(rd32(q + 0x20) + num * 8, (uint64_t)((at - J) & 0xFFF) << 48 | 1ull << 32 | J);
    std::atomic_thread_fence(std::memory_order_acq_rel);
    if (after == -1) { JFrame f(c, 0x70); c->gpr[5] = rd32(D + 0xC); c->gpr[3] = rd32(q + 4); c->gpr[4] = rd32(q + 8); func_0055C74C(c); drain(c); c->gpr[2] = PGM(0x0078BFC0ULL); }
    vm_write16(out, (uint16_t)(num + 1)); vm_write32(out + 4, q); vm_write32(out + 8, rd32(D + 0x5C)); return true;
}
/* the particle job: V the effect's shapes, n the block of sparks, look = extra shape or 0, col = colour table or 0 with ca, cb its two parts, old = chain of lists to read, in / buf: last frame's and the new vertices */
struct FxSpark { uint32_t kind, mid, tail, n, frame, look, col, ca, cb, old, chain, in, buf; };
bool fx_spark(ppu_context* c, uint32_t out, const FxSpark& p)
{
    FxEnt E[128]; uint32_t k = 0; const uint32_t env = rd32((uint32_t)c->gpr[2] - 0x7C88);
    E[k++] = { 0x140, p.kind, 1 }; E[k++] = { 0x90, p.mid, 1 }; E[k++] = { 0xC0, p.tail, 1 }; E[k++] = { 0xA0, p.n, 3 };
    if (p.frame) E[k++] = { 0x2400, p.frame, 1 };
    if (p.look) E[k++] = { 0x90, p.look, 1 };
    if (p.col) { E[k++] = { 0xD0, p.col, 1 }; if (const uint32_t m = (uint16_t)rd16(p.mid + 0x84)) { E[k++] = { m << 4, p.ca, 1 }; E[k++] = { ((uint16_t)rd16(p.mid + 0x86) * 12u + 15) & ~15u, p.cb, 1 }; } }
    for (uint32_t o = p.old; o; o = rd32(o + 0x2C)) E[k++] = { 0x30, o, 1 };
    if (p.in) E[k++] = { rd32(p.n + 0x88) << 5, p.in, 1 };
    E[k++] = { 0, p.buf, 3 }; E[k++] = { 0x3F70, 0, 2 };
    return fx_job(c, out, rd32(env - 0x7FEC), 0, E, k, -1);
}
}
static void n_2CF5C8(ppu_context* c)
{
    const uint32_t n = (uint32_t)c->gpr[6], e = (uint32_t)c->gpr[7]; const uint64_t out = c->gpr[3]; if ((int32_t)n > 128) { func_002CF5C8(c); drain(c); return; }
    FxEnt E[128]; for (uint32_t i = 0; (int32_t)i < (int32_t)n; i++) E[i] = { rd32(e + 12 * i), rd32(e + 12 * i + 4), rd32(e + 12 * i + 8) };
    fx_job(c, (uint32_t)out, (uint32_t)c->gpr[4], (uint32_t)c->gpr[5], E, (int32_t)n > 0 ? n : 0, (int32_t)c->gpr[8]); c->gpr[3] = out;
}
static void n_2235C0(ppu_context* c)
{
    const uint32_t sp = (uint32_t)c->gpr[1]; const uint64_t out = c->gpr[3]; if (rd32(sp + 0x8C) > 110) { func_002235C0(c); drain(c); return; }
    const FxSpark p = { (uint32_t)c->gpr[4], (uint32_t)c->gpr[5], (uint32_t)c->gpr[6], (uint32_t)c->gpr[7], (uint32_t)c->gpr[8], (uint32_t)c->gpr[9], (uint32_t)c->gpr[10], rd32(sp + 0x74), rd32(sp + 0x7C), rd32(sp + 0x84), rd32(sp + 0x8C), rd32(sp + 0x94), rd32(sp + 0x9C) };
    fx_spark(c, (uint32_t)out, p); c->gpr[3] = out;
}
static void n_222D30(ppu_context* c)
{
    const uint32_t W = (uint32_t)c->gpr[3], env = rd32((uint32_t)c->gpr[2] - 0x7C8C), D = rd32(W + 0x14), G = rd32(env - 0x7F3C), kind = rd32(env - 0x7F08), pool = rd32(env - 0x7FB0), top = rd32(env - 0x7F38);
    JFrame f(c, 0x200); const uint32_t s = f.b, vec = s + 0x80, m0 = s + 0xA0, m1 = s + 0xE0, m2 = s + 0x120, job = s + 0x170;
    const uint32_t frame = rd32(G + 0x1D0); uint32_t ca = 0, cb = 0; if (const uint32_t t = rd32(D + 0xC0); t && rd16(D + 0x94)) { cb = rd32(t + 8); ca = rd32(t); }
    stv(vec, _mm_setzero_ps());
    c->gpr[3] = 0; c->gpr[4] = 0x3FFFFFFF; func_00387640(c); drain(c); uint32_t num = (uint32_t)c->gpr[3], look = 0;
    if (const uint32_t t = rd32(W + 0x78)) { c->gpr[3] = t; c->gpr[4] = vec; func_00220308(c); drain(c); look = (uint32_t)c->gpr[3]; }
    const uint32_t P = rd32(W + 0x34), O = rd32(P + 0x180); V M[4], I[4];
    if (O) {
        const uint32_t part = rd32(P + 0x184); c->gpr[3] = O; jvcall(c, O, 8); const int32_t ty = (int32_t)rd32((uint32_t)c->gpr[3] + 4); uint32_t at = m0;
        if (ty > 3 && ty <= 0x68) at = rd32(O + 0xF8) + (part + 1) * 64; else { c->gpr[3] = m0; c->gpr[4] = O; func_003576C8(c); drain(c); }
        for (int i = 0; i < 4; i++) M[i] = ldg(at + 16 * i);
        const KInv v = k_inv(M); I[0] = v.r[0]; I[1] = v.r[1]; I[2] = v.r[2]; I[3] = v.t;
    } else for (int i = 0; i < 4; i++) I[i] = M[i] = _mm_castsi128_ps(_mm_setr_epi32(i == 0 ? 0x3F800000 : 0, i == 1 ? 0x3F800000 : 0, i == 2 ? 0x3F800000 : 0, i == 3 ? 0x3F800000 : 0));
    for (int i = 0; i < 4; i++) stv(m1 + 16 * i, I[i]);
    c->gpr[3] = m2; c->gpr[4] = D; c->gpr[5] = m1; c->fpr[1] = rdf(rd32(env - 0x7FF4) + 8); func_0021C6F8(c); drain(c);
    V R[4]; for (int i = 0; i < 4; i++) R[i] = ldg(m2 + 16 * i);
    _MM_TRANSPOSE4_PS(M[0], M[1], M[2], M[3]); _MM_TRANSPOSE4_PS(R[0], R[1], R[2], R[3]);
    alignas(16) __m128i mat[6]; for (int i = 0; i < 3; i++) { mat[i] = _mm_shuffle_epi8(_mm_castps_si128(M[i]), bsw()); mat[3 + i] = _mm_shuffle_epi8(_mm_castps_si128(R[i]), bsw()); }
    uint8_t at3[12]; memcpy(at3, vm_base + vec, 12); const uint32_t list = W + 0x70, lim = rd32(G + 0x10);
    for (uint32_t n = rd32(list), next; n; n = next) {
        num++; const uint32_t cnt = rd32(n + 0x88) + (uint16_t)rd16(n + 0x8C) + (uint16_t)rd16(n + 0x8E); bool keep = false;
        if (cnt) {
            fx_put(n, mat, 96); vm_write8(n + 0x92, look != 0); fx_put(n + 0x78, at3, 12); vm_write32(n + 0x84, num);
            const uint32_t size = cnt << 5; const uint32_t buf = fx_take(c, top, size);
            if (size && !(lim < buf + size) && buf) {
                FxSpark p = { kind, D + 0x10, D + 0x120, n, frame, look, rd32(n + 0xB4), ca, cb, rd32(n + 0xB0), 0, rd32(n + 0xAC), buf };
                for (uint32_t o = p.old; o; o = rd32(o + 0x2C)) p.chain++;
                vm_write32(n + 0xAC, buf); vm_write16(n + 0x90, (uint16_t)(p.chain * 48)); vm_write32(n + 0xB0, 0); vm_write32(n + 0xB4, 0);
                if (__builtin_expect(p.chain > 110, 0)) {
                    JFrame g(c, 0xC0); const uint32_t b = g.b; vm_write64(b + 0x70, ca); vm_write64(b + 0x78, cb); vm_write64(b + 0x80, p.old); vm_write64(b + 0x88, p.chain); vm_write64(b + 0x90, p.in); vm_write64(b + 0x98, buf);
                    c->gpr[3] = job; c->gpr[4] = kind; c->gpr[5] = p.mid; c->gpr[6] = p.tail; c->gpr[7] = n; c->gpr[8] = frame; c->gpr[9] = look; c->gpr[10] = p.col; func_002235C0(c); drain(c);
                } else fx_spark(c, job, p);
                vm_write64(n + 0xB8, vm_read64(job)); const uint32_t st = rd32(job + 8); vm_write32(n + 0xC0, st); keep = st != 0xFFFFFFFF;
            }
        }
        if (!keep) {   /* nothing in it, or no room: out of the list, wait for its last job, back to the pool */
            c->gpr[3] = list; c->gpr[4] = n; func_004AD270(c); drain(c);
            const uint32_t l = n + 0xA0, nx = rd32(l), pv = rd32(l + 4); vm_write32(pv ? pv + 0xA0 : list, nx); vm_write32(nx ? nx + 0xA4 : list + 4, pv); next = nx;
            vm_write32(l + 4, 0); vm_write32(l, 0); c->gpr[3] = n; func_002208E0(c); drain(c);
            const uint32_t k = rd32(pool + 0x40) - 1, fr = rd32(pool + 0x24); vm_write32(pool + 0x24, n); vm_write32(pool + 0x40, k); vm_write32(n, fr);
        } else next = rd32(n + 0xA0);
    }
    c->gpr[3] = rd32(list) != 0;
}
static void n_2601F8(ppu_context* c)
{
    const uint32_t v = (uint32_t)c->gpr[3], rec = (uint32_t)c->gpr[5], how = (uint32_t)c->gpr[9], env = rd32((uint32_t)c->gpr[2] - 0x7C2C), R = rd32(env - 0x7FDC), g = rd32(rd32(env - 0x7FD8)); const int32_t n = (int32_t)c->gpr[4];
    const uint32_t cur = rd32(g + 8), st = rd32(env - 0x7FF8) + 0x8F8;
    if (n > 16 || (uint64_t)cur + (n > 0 ? n * 16 : 0) + 8 + 128 > rd32(g + 4)) { func_002601F8(c); drain(c); return; }   /* buffer nearly full: the original asks for a new one */
    const uint32_t p = rd32(v), lo = rd32(R), slots = rd32(env - 0x7FFC); uint32_t off = p - lo;
    if (p < lo) { const uint32_t pg = (uint16_t)rd16(rd32(R + 0x34) + ((p >> 20) << 1)); off = pg > 0xFF ? 0xFFFFFFFF : (p & 0xFFFFF) | pg << 20; }
    const uint32_t main = p < lo ? 0x80000000u : 0, lay = ((uint32_t)c->gpr[6] & 0xFF) << 8 | (uint32_t)c->gpr[7] << 16; off += (uint32_t)c->gpr[8];
    uint32_t B[2 * (32 + 1 + 16)], k = 0, mask = 0; auto put = [&](uint32_t h, uint32_t w) { B[k++] = _byteswap_ulong(h | 0x40000); B[k++] = _byteswap_ulong(w); };
    static const uint8_t FMT[4] = { 2, 2, 4, 5 };
    for (int32_t i = 0; i < n; i++) {
        const uint32_t r = rec + 16 * (uint32_t)i; const int ty = (int8_t)vm_base[r + 3], fm = (int8_t)vm_base[r + 7]; const uint32_t reg = rd32(slots + rd32(r + 8) * 4) + vm_base[r + 12];
        if (!(reg & 32)) mask |= 1u << (reg & 31);
        put(reg * 4 + 0x1740, lay | (ty >= 1 && ty <= 4 ? (uint32_t)ty : 0) << 4 | (fm == 5 ? 3 : (unsigned)fm < 4 ? FMT[fm] : 2)); put(reg * 4 + 0x1680, (off + vm_base[r + 13]) | main);
    }
    if (how & 2) put(0x1FC0, mask);
    if (how & 8) vm_write32(st, rd32(st) | mask);
    else { for (uint32_t m = rd32(st) & ~mask & 0xFFFF; m; m &= m - 1) put(0x1740 + 4 * (uint32_t)__builtin_ctz(m), 2); vm_write32(st, mask); }
    if (k) { fx_put(cur, B, k * 4); vm_write32(g + 8, cur + k * 4); }
}
/* ---- one step of a particle system. 0021FB90: emit, follow what it hangs on, end it when it is over. 0021F4B8: how many sparks are due now. 002223C8: make room for so many new sparks.
 * 0021E880 / 0021EB68: where the emitter is, how it moves, and the same for the thing its sparks are drawn relative to. */
void func_0021FB90(ppu_context*); void func_0021F4B8(ppu_context*); void func_002223C8(ppu_context*); void func_0021EB68(ppu_context*); void func_0021E880(ppu_context*); void func_0021AE98(ppu_context*); void func_002881D0(ppu_context*);
void func_0018A058(ppu_context*); void func_00219C78(ppu_context*); void func_00219D48(ppu_context*); void func_00219568(ppu_context*); void func_0021C110(ppu_context*); void func_003876A8(ppu_context*); void func_00444AF8(ppu_context*);
void func_00220838(ppu_context*); void func_0037DC80(ppu_context*); void func_00452AB0(ppu_context*);
PORT_LOCAL_NS {
inline float fmad(float a, float b, float c) { return (float)((double)a * b + c); }
inline void fx_unit(V* m) { for (int i = 0; i < 4; i++) m[i] = _mm_castsi128_ps(_mm_setr_epi32(i == 0 ? 0x3F800000 : 0, i == 1 ? 0x3F800000 : 0, i == 2 ? 0x3F800000 : 0, i == 3 ? 0x3F800000 : 0)); }
void fx_part(ppu_context* c, uint32_t obj, uint32_t part, V* m)   /* placement of a part of an object */
{
    JFrame f(c, 0xC0); uint32_t at = f.b + 0x70; c->gpr[3] = obj; jvcall(c, obj, 8); const int32_t ty = (int32_t)rd32((uint32_t)c->gpr[3] + 4);
    if (ty > 3 && ty <= 0x68) at = rd32(obj + 0xF8) + (part + 1) * 64; else { c->gpr[3] = at; c->gpr[4] = obj; func_003576C8(c); drain(c); }
    for (int i = 0; i < 4; i++) m[i] = ldg(at + 16 * i);
}
void fx_moves(ppu_context* c, uint32_t obj, uint32_t part, V* m)   /* how it moves */
{
    JFrame f(c, 0xC0); const uint32_t at = f.b + 0x70; c->gpr[3] = at; c->gpr[4] = obj; c->gpr[5] = part; jvcall(c, obj, 0x50); for (int i = 0; i < 4; i++) m[i] = ldg(at + 16 * i);
}
/* false: the emitter's own placement is all there is */
bool fx_base(ppu_context* c, uint32_t P, V* m)
{
    if (vm_base[P + 0x1AC]) return false;
    if (const uint32_t o = rd32(P + 0x178)) { fx_part(c, o, rd32(P + 0x17C), m); return true; }
    if (!vm_base[P + 0x1AE]) return false;
    for (int i = 0; i < 4; i++) m[i] = ldg(P + 0xB0 + 16 * i);
    return true;
}
void fx_place(ppu_context* c, uint32_t P, V* out)
{
    V m[4], l[4]; for (int i = 0; i < 4; i++) l[i] = ldg(P + 0x120 + 16 * i);
    if (!fx_base(c, P, m)) { for (int i = 0; i < 4; i++) out[i] = l[i]; return; }
    for (int i = 0; i < 3; i++) out[i] = jdir(m, l[i]);
    out[3] = jpoint(m, l[3]);
}
void fx_speed(ppu_context* c, uint32_t P, V* out)
{
    const uint32_t o = rd32(P + 0x178);
    if (o || vm_base[P + 0x1AE]) fx_moves(c, o ? o : P, rd32(P + 0x17C), out); else for (int i = 0; i < 4; i++) out[i] = _mm_setzero_ps();
    if (vm_base[P + 0x1AC]) { fx_unit(out); out[3] = jw1(_mm_sub_ps(ldg(P + 0x160), ldg(P + 0x150))); }
}
void fx_other(ppu_context* c, uint32_t P, V* out) { if (const uint32_t o = rd32(P + 0x180)) fx_part(c, o, rd32(P + 0x184), out); else fx_unit(out); }
void fx_otherspeed(ppu_context* c, uint32_t P, V* out) { if (const uint32_t o = rd32(P + 0x180)) fx_moves(c, o, rd32(P + 0x184), out); else for (int i = 0; i < 4; i++) out[i] = _mm_setzero_ps(); }
inline void fx_mat(uint32_t ea, const V* m) { alignas(16) __m128i t[4]; for (int i = 0; i < 4; i++) t[i] = _mm_shuffle_epi8(_mm_castps_si128(m[i]), bsw()); fx_put(ea, t, 64); }
}
static void n_21E880(ppu_context* c) { const uint64_t out = c->gpr[3]; V m[4]; { JFrame f(c, 0x70); fx_place(c, (uint32_t)c->gpr[4], m); } fx_mat((uint32_t)out, m); c->gpr[3] = out; }
static void n_21EB68(ppu_context* c)
{
    const uint32_t P = (uint32_t)c->gpr[3], a = (uint32_t)c->gpr[4], b = (uint32_t)c->gpr[5], o = (uint32_t)c->gpr[6], d = (uint32_t)c->gpr[7]; JFrame f(c, 0x70); V m[4];
    if (a) { fx_place(c, P, m); fx_mat(a, m); } if (b) { fx_speed(c, P, m); fx_mat(b, m); } if (o) { fx_other(c, P, m); fx_mat(o, m); } if (d) { fx_otherspeed(c, P, m); fx_mat(d, m); }
}
static void n_2223C8(ppu_context* c)
{
    const uint32_t W = (uint32_t)c->gpr[3], want = (uint32_t)c->gpr[4]; if (!want) return;
    const uint32_t env = rd32((uint32_t)c->gpr[2] - 0x7C8C), P = rd32(W + 0x34), D = rd32(W + 0x14), pool = rd32(env - 0x7FB0), list = W + 0x70, G = rd32(env - 0x7F3C), top = rd32(env - 0x7F38);
    JFrame f(c, 0x80); const float turn = rdf(env - 0x7F2C), step = turn / (float)(int32_t)want; c->fpr[1] = rdf(env - 0x7F7C); c->fpr[2] = turn; func_003876A8(c); drain(c); const float first = (float)c->fpr[1];
    c->gpr[3] = W; func_00219568(c); drain(c); const uint8_t still = (uint8_t)c->gpr[3];
    V m[12]; fx_place(c, P, m); fx_speed(c, P, m + 4); fx_otherspeed(c, P, m + 8); alignas(16) __m128i raw[12]; for (int i = 0; i < 12; i++) raw[i] = _mm_shuffle_epi8(_mm_castps_si128(m[i]), bsw());
    uint32_t left = want, n = rd32(list);
    while (left) {
        if (!n) {   /* a new block of sparks */
            uint32_t h = rd32(pool + 0x24); if (!h && rd32(pool + 0x10)) { c->gpr[3] = pool + 4; func_0037DC80(c); drain(c); h = rd32(pool + 0x24); }
            if (h) { vm_write32(pool + 0x40, rd32(pool + 0x40) + 1); vm_write32(pool + 0x24, rd32(h)); }
            n = h; c->gpr[3] = n; func_00220838(c); drain(c);
            if (const uint32_t t = rd32(list + 4)) { vm_write32(t + 0xA0, n); vm_write32(n + 0xA4, t); } else vm_write32(list, n);
            vm_write32(list + 4, n); vm_write32(n + 0xA8, W); vm_write8(P + 0x1B0, 1);
        }
        const int32_t room = (int32_t)(0x1FB - rd32(n + 0x88) - (uint16_t)rd16(n + 0x8C) - (uint16_t)rd16(n + 0x8E)); const uint32_t k = (int32_t)left < room ? left : (uint32_t)room;
        if (!k) { n = rd32(n + 0xA0); continue; }
        uint32_t b = rd32(n + 0xB4);
        if (!b) {
            const uint32_t lim = rd32(G + 0x10); b = fx_take(c, top, 0xD0);
            if (b + 0xD0 > lim || !b) return;
            static const uint8_t none[0xD0] = {}; fx_put(b, none, 0xD0); vm_write32(n + 0xB4, b);
        }
        fx_put(b, raw, 0xC0); vm_write8(b + 0xC8, still); wf(b + 0xC4, step); wf(b + 0xC0, fmad(step, (float)(int32_t)(want - left), first));
        if (vm_base[D + 0x1E9]) { c->gpr[3] = W; func_00219D48(c); drain(c); const uint32_t s = (uint32_t)c->gpr[3]; for (uint32_t i = 0; i < 4; i++) vm_write8(b + 0xC9 + i, vm_base[s + i]); }
        else { const float q = rdf(env - 0x7F24) / (float)vm_base[D + 0x1BC], r = rdf(env - 0x7F34); for (int i = 0; i < 4; i++) { const int32_t x = jtrunc(fmad(q, (float)(i + 1), r)); vm_write8(b + 0xC9 + i, (uint8_t)(x > 255 ? 255 : x)); } }
        vm_write16(n + 0x8C, (uint16_t)((uint16_t)rd16(n + 0x8C) + k)); left -= k; n = rd32(n + 0xA0);
    }
}
static void n_21F4B8(ppu_context* c)
{
    const uint64_t w = c->gpr[3]; const uint32_t W = (uint32_t)w, D = rd32(W + 0x14), P = rd32(W + 0x34), env = rd32((uint32_t)c->gpr[2] - 0x7C90); float dt = rdf(P + 0x1A0);
    if (rd32(D + 0x7C) != 2 || !vm_base[D + 0x104]) {
        for (int turns = 0;; turns++) {   /* the emitter's stages: {kind, from, to, how long} */
            const uint32_t k = rd32(W + 0x40); if (!((int32_t)rd32(D + 0xA4) > (int32_t)k)) { c->gpr[3] = 0; return; }
            const uint32_t e = rd32(D + 0xA0) + k * 16, kind = rd32(e); if (kind != 1 && kind != 2) break;   /* the rare kinds: the original goes on from here */
            JFrame f(c, 0x80);
            if (!turns) { c->gpr[3] = W; c->gpr[4] = (uint64_t)-1; func_00219C78(c); drain(c); if (!(c->gpr[3] & 0xFF)) dt = rdf(env - 0x7FC8); }
            const float t = (float)(int32_t)(rd32(rd32(env - 0x7FA8) + 4) - rd32(W + 0x3C)) * rdf(env - 0x7EE4);
            if (kind == 1) {
                const float due = fmad(dt, rdf(W + 0x48) * rdf(rd32(env - 0x7FA8) + 8), rdf(W + 0x44));   /* +8 of the clock, not of the effect */ const int32_t n = jtrunc(due); wf(W + 0x44, due - (float)n);
                c->gpr[3] = W; c->gpr[4] = (uint64_t)(int64_t)n; jvcall(c, W, 0x1C);
                const float len = rdf(e + 0xC); if (len < rdf(env - 0x7FC8) || t < len) { if (rd32(W + 0x40) == k) { c->gpr[3] = 1; return; } continue; }
            } else if (rdf(W + 0x44) > t) { c->gpr[3] = 1; return; }
            c->gpr[3] = W; func_0021C110(c); drain(c); if (rd32(W + 0x40) == k) { c->gpr[3] = 1; return; }
        }
    }
    c->gpr[3] = w; func_0021F4B8(c); drain(c);
}
static void n_21FB90(ppu_context* c)
{
    const uint32_t W = (uint32_t)c->gpr[3], how = (uint32_t)c->gpr[4], o1 = (uint32_t)c->gpr[5], o2 = (uint32_t)c->gpr[6], env = rd32((uint32_t)c->gpr[2] - 0x7C90); JFrame f(c, 0x80); bool busy = false;
    if (how & 1) { c->gpr[3] = W; n_21F4B8(c); busy = (uint8_t)c->gpr[3] != 0; }
    if (rd32(W + 0x30)) { V m[4]; const uint32_t P = rd32(W + 0x34); const V l = ldg(P + 0x150); stv(W + 0x20, fx_base(c, P, m) ? jpoint(m, l) : l); }
    const uint32_t T0 = rd32(W + 0x30); c->gpr[3] = W; jvcall(c, W, 0x24); const uint8_t alive = (uint8_t)c->gpr[3];
    if (T0) {   /* a light or sound that goes with it */
        const uint32_t T = rd32(W + 0x30); const V at = ldg(W + 0x20); const uint32_t s = rd32(T + 0xB0);
        if ((s & 15) != 1) { vm_write32(T + 0xB0, (s & ~15u) | 1); c->gpr[3] = T; func_002881D0(c); drain(c); }
        const V d = _mm_andnot_ps(_mm_set1_ps(-0.0f), _mm_sub_ps(ldv(vm_base + T + 0x28), at)), eps = _mm_set1_ps(rdf(rd32(env - 0x7EC8)));
        if ((_mm_movemask_ps(_mm_cmpgt_ps(eps, d)) & 7) != 7) {
            alignas(16) float p[4]; _mm_store_ps(p, at); wf(T + 0x28, p[0]); wf(T + 0x2C, p[1]); wf(T + 0x30, p[2]);
            if ((int32_t)rd32(T + 0x18) > 0) { c->gpr[3] = rd32(env - 0x7EC4); c->gpr[4] = T + 0x14; func_0018A058(c); drain(c); }
        }
    }
    if (busy) { vm_write8(o1, alive); vm_write8(o2, vm_base[W + 0x65] == 0); return; }
    if (!alive && (how & 2)) { c->gpr[3] = W; func_0021AE98(c); drain(c); }
    vm_write8(o1, alive); vm_write8(o2, 0);
}
/* ---- bolts and ribbons. 0022CED8: an end of one {point, direction, scale, thing, spot, part}: where it is and where it points. 0022E680: the job of one. 0022D2D0: all of one effect. */
void func_0022CED8(ppu_context*); void func_0022E680(ppu_context*); void func_0022D2D0(ppu_context*); void func_0008AFF8(ppu_context*); void func_003814A0(ppu_context*); void func_0022C0D8(ppu_context*);
PORT_LOCAL_NS {
inline void fx_xyz(uint32_t ea, V v) { alignas(16) __m128i t; _mm_store_si128(&t, _mm_shuffle_epi8(_mm_castps_si128(v), bsw())); fx_put(ea, &t, 12); }
void fx_end(ppu_context* c, uint32_t L, V& at, V& way)
{
    const uint32_t o = rd32(L + 0x30); if (!o) { at = ldg(L); way = ldg(L + 0x10); return; }
    JFrame f(c, 0x130); const uint32_t a = f.b + 0x80, b = f.b + 0xD0; const uint32_t spot = rd32(L + 0x34);
    if (spot != 0xFFFFFFFF) { c->gpr[3] = o + 0x164; c->gpr[4] = spot; c->gpr[5] = a; c->gpr[6] = a + 16; func_0008AFF8(c); drain(c); at = ldg(a); way = jmad(ldg(a + 16), ldg(L + 0x20), _mm_setzero_ps()); return; }
    V m[4]; fx_part(c, o, rd32(L + 0x38), m); at = jpoint(m, ldg(L)); fx_mat(a, m); c->gpr[3] = a; c->gpr[5] = b; c->gpr[4] = 0; c->gpr[6] = 0; func_003814A0(c); drain(c);
    for (int i = 0; i < 3; i++) m[i] = ldg(b + 16 * i); way = jdir(m, ldg(L + 0x10));
}
bool fx_bolt(ppu_context* c, uint32_t out, uint32_t kind, uint32_t mid, uint32_t tail, uint32_t n, uint32_t frame, uint32_t look, uint32_t ca, uint32_t cb)
{
    FxEnt E[12]; uint32_t k = 0; const uint32_t env = rd32((uint32_t)c->gpr[2] - 0x7C78);
    E[k++] = { 0x140, kind, 1 }; E[k++] = { 0x90, mid, 1 }; E[k++] = { 0xE0, tail, 1 }; E[k++] = { 0xC0, n, 3 };
    if (vm_base[kind + 0x7C]) E[k++] = { 0x2400, frame, 1 };
    if (look) { E[k++] = { 0x10, look, 1 }; if (const uint32_t m = (uint16_t)rd16(mid + 0x84)) { E[k++] = { m << 4, ca, 1 }; E[k++] = { ((uint16_t)rd16(mid + 0x88) * 4u + 15) & ~15u, cb, 1 }; } }
    if (const uint32_t v = rd32(n + 0xAC)) E[k++] = { vm_base[n + 0xB6] * 0x70u, v, 1 };
    E[k++] = { 0x9A00, 0, 2 };
    return fx_job(c, out, rd32(env - 0x7FF4), 4, E, k, -1);
}
}
static void n_22CED8(ppu_context* c) { const uint32_t a = (uint32_t)c->gpr[4], b = (uint32_t)c->gpr[5]; V p, q; fx_end(c, (uint32_t)c->gpr[3], p, q); fx_xyz(a, p); fx_xyz(b, q); }
static void n_22E680(ppu_context* c)
{
    const uint64_t out = c->gpr[3]; fx_bolt(c, (uint32_t)out, (uint32_t)c->gpr[4], (uint32_t)c->gpr[5], (uint32_t)c->gpr[6], (uint32_t)c->gpr[7], (uint32_t)c->gpr[8], (uint32_t)c->gpr[9], (uint32_t)c->gpr[10], rd32((uint32_t)c->gpr[1] + 0x74)); c->gpr[3] = out;
}
static void n_22D2D0(ppu_context* c)
{
    const uint32_t W = (uint32_t)c->gpr[3], env = rd32((uint32_t)c->gpr[2] - 0x7C7C), D = rd32(W + 0x14), frame = rd32(rd32(env - 0x7F60) + 0x1D0), kind = rd32(env - 0x7F50), list = W + 0x130; JFrame f(c, 0x90); const uint32_t job = f.b + 0x70;
    c->gpr[3] = 0; c->gpr[4] = 0x3FFFFFFF; func_00387640(c); drain(c); uint32_t num = (uint32_t)c->gpr[3], ca = 0, cb = 0; if (const uint32_t t = rd32(D + 0xC0); t && rd16(D + 0x94)) { cb = rd32(t + 0x10); ca = rd32(t); }
    V m[4], a[2], w[2]; fx_place(c, rd32(W + 0x34), m); const bool own = vm_base[D + 0x218] != 0; fx_end(c, W + 0x70, a[0], w[0]); fx_end(c, W + 0xC0, a[1], w[1]);
    _MM_TRANSPOSE4_PS(m[0], m[1], m[2], m[3]); alignas(16) __m128i raw[3]; for (int i = 0; i < 3; i++) raw[i] = _mm_shuffle_epi8(_mm_castps_si128(m[i]), bsw());
    alignas(16) uint8_t ends[64]; for (int i = 0; i < 2; i++) { _mm_storeu_si128((__m128i*)(ends + 12 * i), _mm_shuffle_epi8(_mm_castps_si128(a[i]), bsw())); } for (int i = 0; i < 2; i++) _mm_storeu_si128((__m128i*)(ends + 24 + 12 * i), _mm_shuffle_epi8(_mm_castps_si128(w[i]), bsw()));
    for (uint32_t n = rd32(list), next; n; n = next) {
        next = rd32(n + 0x170); num++; bool keep = false;
        if (vm_base[n + 0xB7] + vm_base[n + 0xB9]) {
            vm_write32(n + 0xA8, num); fx_put(n, raw, 48);
            if (own && (rd32(n + 0x10C) != rd32(W + 0xAC) || rd32(n + 0x15C) != rd32(W + 0xFC))) for (uint32_t i = 0; i < 2; i++) { V p, q; fx_end(c, n + 0xD0 + 0x50 * i, p, q); fx_xyz(n + 0x30 + 12 * i, p); fx_xyz(n + 0x48 + 12 * i, q); }
            else fx_put(n + 0x30, ends, 48);
            const uint32_t look = rd32(n + 0xC0); vm_write32(n + 0xC0, 0); fx_bolt(c, job, kind, D + 0x10, D + 0x120, n, frame, look, ca, cb);
            vm_write64(n + 0x178, vm_read64(job)); const uint32_t st = rd32(job + 8); vm_write32(n + 0x180, st); keep = st != 0xFFFFFFFF;
        }
        if (!keep) { c->gpr[3] = W; c->gpr[4] = n; func_0022C0D8(c); drain(c); }
    }
    stv(W + 0x20, jmad(_mm_add_ps(jw1(a[0]), jw1(a[1])), _mm_set1_ps(rdf(rd32(env - 0x7F4C))), _mm_setzero_ps())); c->gpr[3] = rd32(list) != 0;
}
