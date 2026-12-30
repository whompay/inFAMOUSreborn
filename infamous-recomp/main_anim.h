/* Included by main_native.cpp only (inside its namespace-less part). The 16 animation slots of a character.
 *
 * list M: slots M+0x10 .. +0x610, 0x60 each; busy list M+0x618 (newest first), free list M+0x620, next = slot+8.
 * slot: +0 layer, +4 state, +0x10 top bit = protected (the layer still shows it: layer+0x8C = slot), +0x14 animation, +0x18/+0x1C fade begin/end.
 * func_00025F30(M, state) starts a state's animation, func_000259A0(M, state) ends it (unprotects, lets it fade out),
 * func_00025C88(M, state) hands out a slot: a free one, else the least visible unprotected one. With all 16 protected the
 * original goes on with slot 0 and wrecks the list (seen once, 2026-12-22, street run: null writes, then the main loop stuck).
 * Only then this code steps in: it gives back a protected slot no layer shows any more, else the oldest one. */
void func_00025C88(ppu_context*); void func_00025F30(ppu_context*); void func_000259A0(ppu_context*); void func_000257F0(ppu_context*); void func_00023F38(ppu_context*);
#include "ps3emu/region_addr.h"
#include <chrono>
static unsigned long long an_ms() { return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
struct AnimEv { uint32_t kind, list, state, layer, slot, busy, prot; uint64_t t; };
static AnimEv s_aev[256]; static unsigned s_aevn; unsigned g_anim_saved, g_anim_off;   /* off: offline control test only */
inline bool an_slot(uint32_t M, uint32_t e) { return e - M - 0x10u < 0x600u && (e - M - 0x10u) % 0x60u == 0; }
static uint32_t an_count(uint32_t M, uint32_t& prot, uint32_t& lost, uint32_t& oldest, uint32_t& oldlost)
{
    uint32_t n = 0; prot = lost = oldest = oldlost = 0;
    for (uint32_t e = rd32(M + 0x618); an_slot(M, e) && n < 16; e = rd32(e + 8)) { n++; oldest = e; if (rd32(e + 0x10) >> 31) { prot++; const uint32_t l = rd32(e); if (l && rd32(l + 0x8C) != e) { lost++; oldlost = e; } } }
    return n;
}
static void an_note(uint32_t kind, uint32_t M, uint32_t st, uint32_t busy, uint32_t prot) { const uint32_t l = rd32(st + 0x1C); s_aev[s_aevn++ & 255] = { kind, M, st, l, l ? rd32(l + 0x8C) : 0, busy, prot, an_ms() }; }
static void an_dump(const char* why, uint32_t M)
{
    static int left = 6; if (left-- <= 0) return;
    fprintf(stderr, "[ANIMSLOT] %s: list %08X, thread time %llu\n", why, M, an_ms()); int n = 0;
    for (uint32_t e = rd32(M + 0x618); an_slot(M, e) && n < 16; e = rd32(e + 8), n++) { const uint32_t l = rd32(e); fprintf(stderr, "[ANIMSLOT]   slot %2u layer %08X (shows %08X) state %08X flags %08X anim %X fade %u..%u weight %.3f..%.3f\n", (e - M - 0x10) / 0x60, l, l ? rd32(l + 0x8C) : 0, rd32(e + 4), rd32(e + 0x10), rd32(e + 0x14), rd32(e + 0x18), rd32(e + 0x1C), rdf(e + 0x20), rdf(e + 0x24)); }
    n = 0; for (unsigned i = 0; i < 256 && i < s_aevn && n < 60; i++) { const AnimEv& v = s_aev[(s_aevn - 1 - i) & 255]; if (v.list != M) continue; n++; fprintf(stderr, "[ANIMSLOT]   -%u: %s state %08X layer %08X (showed %08X) busy %u protected %u at %llu\n", i, v.kind == 0 ? "start" : "end  ", v.state, v.layer, v.slot, v.busy, v.prot, (unsigned long long)v.t); }
}
void func_00025F30_nat(ppu_context* ctx)
{
    const uint32_t M = (uint32_t)ctx->gpr[3], st = (uint32_t)ctx->gpr[4]; uint32_t p, lost, o, ol; const uint32_t n = an_count(M, p, lost, o, ol); an_note(0, M, st, n, p);
    static uint32_t top = 11; if (p > top) { top = p; fprintf(stderr, "[ANIMSLOT] list %08X: %u busy, %u protected, %u of them shown by no layer\n", M, n, p, lost); }
    if (__builtin_expect(lost != 0, 0)) { static bool once; if (!once) { once = true; an_dump("a protected slot no layer shows", M); } }
    func_00025F30(ctx);
}
void func_000259A0_nat(ppu_context* ctx)
{
    const uint32_t M = (uint32_t)ctx->gpr[3], st = (uint32_t)ctx->gpr[4], l = rd32(st + 0x1C); uint32_t p, lost, o, ol; const uint32_t n = an_count(M, p, lost, o, ol); an_note(1, M, st, n, p);
    if (__builtin_expect(g_anim_saved != 0 && l && !rd32(l + 0x8C), 0)) return;   /* its slot was given away below: nothing left to end */
    func_000259A0(ctx);
}
void func_00025C88_nat(ppu_context* ctx)
{
    const uint32_t M = (uint32_t)ctx->gpr[3];
    if (__builtin_expect(!rd32(M + 0x620), 0) && !g_anim_off) {
        uint32_t p, lost, o, ol; const uint32_t n = an_count(M, p, lost, o, ol);
        if (n && p == n) {
            const uint32_t e = ol ? ol : o, l = rd32(e); if (g_anim_saved++ < 4) an_dump(ol ? "all slots protected, one no layer shows is given back" : "all slots protected, the oldest is given back", M);
            if (l && rd32(l + 0x8C) == e) { const uint32_t z = 0; memcpy(vm_base + l + 0x8C, &z, 4); }
            const uint64_t r3 = ctx->gpr[3], r4 = ctx->gpr[4], lr = ctx->lr; ctx->gpr[4] = e; ctx->lr = PGM(0x00025EC4); func_000257F0(ctx); drain(ctx);
            const uint32_t q = rd32(rd32(rd32((uint32_t)ctx->gpr[2] - 0x7F98) - 0x7FF4)); if (q) { ctx->gpr[3] = q; ctx->gpr[4] = e; ctx->lr = PGM(0x00025EE0); func_00023F38(ctx); drain(ctx); }
            ctx->gpr[3] = r3; ctx->gpr[4] = r4; ctx->lr = lr;
        }
    }
    func_00025C88(ctx);
}
