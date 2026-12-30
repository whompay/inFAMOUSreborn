/* Included by main_native.cpp only, after main_world2.h: what the sound sources do with the sound library every frame, by hand (004FED30: new settings for a playing voice, 004FE4F8: its settings now,
 * 0050D4E8 / 004FD140: which voice a number stands for). The original takes the library's lock up to four times per call, here once, and nothing is written that is already so: the sound thread reads the same memory.
 * A voice: +0 its number (top bit set while it plays), +14 its bit in the lists of changed voices (6 words), +30 its fades {kinds, .., +C next}, +1BC its first part, +1C0 the next part. */
void func_005180D8(ppu_context*); void func_005180B0(ppu_context*); void func_0050CF68(ppu_context*); void func_004FED30(ppu_context*); void func_004FE4F8(ppu_context*); void func_0050D4E8(ppu_context*); void func_004FD140(ppu_context*);
PORT_LOCAL_NS {
inline void so_w32(uint32_t a, uint32_t v) { if (rd32(a) != v) wk_w32(a, v); }
inline uint32_t so_voice(uint32_t R, uint32_t h)   /* 0050D4E8 */
{
    const uint32_t i = h >> 16 & 0xFF, k = h >> 24 & 0x1F; uint32_t v;
    if (k == 5) v = rd32(R - 0x7FE4) + i * 0x1DC; else { const uint32_t p = rd32(rd32(R - 0x7FFC) + k * 4); if (!p || !((int32_t)rd32(p + 8) > (int32_t)i)) return 0; v = i * rd32(p + 0xC) + rd32(p + 0x10); }
    return v && rd32(v) == h ? v : 0;
}
inline void so_copy(uint32_t d, uint32_t s, uint32_t n) { for (uint32_t i = 0; i < n; i += 4) so_w32(d + i, rd32(s + i)); }
inline void so_place(uint32_t d, uint32_t s)   /* 00516340 */
{
    const uint32_t m = rd32(s); so_w32(d, rd32(d) | m); for (uint32_t i = 0; i < 4; i++) if (m & 1u << i) so_copy(d + 4 + 16 * i, s + 4 + 16 * i, 16);
    if (m & 0x10) so_copy(d + 0x44, s + 0x44, 12); if (m & 0x20) so_copy(d + 0x50, s + 0x50, 12); if (m & 0x40) so_copy(d + 0x5C, s + 0x5C, 12); if (m & 0x80) so_copy(d + 0x68, s + 0x68, 4); if (m & 0x100) so_copy(d + 0x6C, s + 0x6C, 16); if (m & 0x200) so_copy(d + 0x7C, s + 0x7C, 4);
}
inline bool so_whole(uint32_t v, int deep = 0) { if (deep > 16 || !((int32_t)rd32(v) < 0)) return false; for (uint32_t k = rd32(v + 0x1BC); k; k = rd32(k + 0x1C0)) if (!so_whole(k, deep + 1)) return false; return true; }
inline void so_set(uint32_t R, uint32_t v, uint32_t p)   /* 0050F1D0 */
{
    for (uint32_t k = rd32(v + 0x1BC); k; k = rd32(k + 0x1C0)) so_set(R, k, p);
    const uint32_t F = rd32(p + 4); const auto range = [](uint32_t a, float x, float lo, float hi) { so_w32(a, jbf(x < lo ? lo : !(x <= hi) ? hi : x)); }; const float hi = rdf(R - 0x7F8C);
    if (F & 0x100000 && !rd32(v + 0x1B8)) so_w32(v + 4, rd32(v + 4) | (rd32(p + 8) & 1) << 17);
    if (F & 0x40) so_w32(v + 8, rd32(p + 0xC));
    for (uint32_t i = 0; i < 4; i++) if (F & 0x10000u << i) { const uint8_t x = rd8(p + 0x24 + i); if (rd8(v + 0x12C + i) != x) wk_w8(v + 0x12C + i, x); }
    range(v + 0xF8, rdf(F & 4 ? p + 0x10 : v + 0xF8), rdf(R - 0x7F7C), hi);
    uint32_t x = rd32(F & 8 ? p + 0x14 : v + 0x100); if ((int32_t)x > 0x167) x = 0x167; so_w32(v + 0x100, x);
    x = rd32(F & 0x10 ? p + 0x18 : v + 0x10C); if (x > 0x168) x = 0x168; so_w32(v + 0x10C, x);
    int32_t y = (int32_t)rd32(F & 1 ? p + 0x1C : v + 0x114); y = y < -7680 ? -7680 : y > 7680 ? 7680 : y; so_w32(v + 0x114, (uint32_t)y);
    range(v + 0x120, rdf(F & 2 ? p + 0x20 : v + 0x120), rdf(R - 0x7F84), hi);
    if (F & 0x20) so_place(v + 0x130, p + 0x28);
}
inline void so_mark(uint32_t list, uint32_t v)   /* 0050D9A8, 0050DA68, 0050DB28, 0050DBE0: these voices have changed */
{
    for (uint32_t k = rd32(v + 0x1BC); k; k = rd32(k + 0x1C0)) so_mark(list, k);
    for (uint32_t i = 0; i < 24; i += 4) if (const uint32_t b = rd32(v + 0x14 + i)) so_w32(list + i, rd32(list + i) | b);
}
inline void so_nofade(ppu_context* c, uint32_t v, uint32_t kind)   /* 0050D090: a fade of this kind ends here */
{
    for (uint32_t e = rd32(v + 0x30); e; e = rd32(e + 0xC)) if (rd32(e) & kind) { c->gpr[3] = v; c->gpr[4] = e; func_0050CF68(c); drain(c); return; }
}
static void n_4FED30(ppu_context* c)
{
    const uint32_t h = (uint32_t)c->gpr[3], p = (uint32_t)c->gpr[4]; if ((int32_t)h >= 0 || !p || rd32(p) != 0xA8) { func_004FED30(c); drain(c); return; }
    const uint32_t R = rd32((uint32_t)c->gpr[2] - 0x7584), Q = rd32((uint32_t)c->gpr[2] - 0x757C); JFrame f(c, 0xB0); func_005180D8(c); drain(c); const uint32_t v = so_voice(R, h);
    if (v && !so_whole(v)) { func_005180B0(c); drain(c); c->gpr[3] = h; c->gpr[4] = p; c->gpr[1] = f.sp; func_004FED30(c); drain(c); return; }
    if (v) {
        so_set(R, v, p); const uint32_t F = rd32(p + 4);
        if (F & 4) { so_nofade(c, v, 2); so_mark(rd32(Q - 0x7FFC), v); if (rd32(v + 4) & 0x10000) so_mark(rd32(Q - 0x7F74), v); }
        if (F & 0x18) { so_nofade(c, v, 4); so_mark(rd32(Q - 0x7F74), v); }
        if (F & 1) { so_nofade(c, v, 8); so_mark(rd32(Q - 0x7F70), v); }
        if (F & 2) { so_nofade(c, v, 0x10); so_mark(rd32(Q - 0x7F70), v); }
        if (F & 0x20) so_mark(rd32(Q - 0x7F6C), v);
    }
    func_005180B0(c); drain(c); c->gpr[3] = v ? h : 0;
}
static void n_4FE4F8(ppu_context* c)
{
    const uint32_t h = (uint32_t)c->gpr[3], p = (uint32_t)c->gpr[4]; if ((int32_t)h >= 0 || !p || rd32(p) != 0xA8) { func_004FE4F8(c); drain(c); return; }
    const uint32_t R = rd32((uint32_t)c->gpr[2] - 0x7584); JFrame f(c, 0xC0); func_005180D8(c); drain(c); const uint32_t v = so_voice(R, h);
    if (!v) for (uint32_t i = 4; i < 0xA8; i += 4) wk_w32(p + i, 0);
    else {
        wk_w32(p + 4, 0xF007F); wk_w32(p + 8, 0); wk_w32(p + 0xC, rd32(v + 8)); wk_w32(p + 0x10, rd32(v + 0xF8)); wk_w32(p + 0x14, rd32(v + 0x100)); wk_w32(p + 0x18, rd32(v + 0x10C)); wk_w32(p + 0x1C, rd32(v + 0x114)); wk_w32(p + 0x20, rd32(v + 0x120)); wk_w32(p + 0x24, rd32(v + 0x12C));
        for (uint32_t i = 0; i < 0x80; i += 4) wk_w32(p + 0x28 + i, rd32(v + 0x130 + i));
    }
    func_005180B0(c); drain(c); c->gpr[3] = v ? h : 0;
}
/* Only reads, and the answer can be out of date as soon as the original has let go of the lock: no lock */
static void n_50D4E8(ppu_context* c) { c->gpr[3] = so_voice(rd32((uint32_t)c->gpr[2] - 0x7584), (uint32_t)c->gpr[3]); }
static void n_4FD140(ppu_context* c) { const uint32_t h = (uint32_t)c->gpr[3]; c->gpr[3] = so_voice(rd32((uint32_t)c->gpr[2] - 0x7584), h) ? h : 0; }
}
