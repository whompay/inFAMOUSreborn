#include "ps3emu/region_addr.h"
/* Included by main_native.cpp only: the simple instructions of the game's script machine, written by hand.
 *
 * func_000DF220(thread) is the original instruction loop. At the top of each round it calls func_000DF220_run, which does as many
 * instructions as it knows and leaves the next other one (calls, fields, waiting) to the original. Same memory bit for bit.
 * thread T: +10 next instruction, +14 stack object (+28 its top, +30 its list of objects to clean up), +48 the running function's
 * globals object (+C the one around it, +2C its data, +18 its clean-up list, +34 bytes in use), +6C state (1 = runs), +7C stop.
 * clean-up list L: +0 base, +4 entries {offset, type} sorted by offset, +8 how many, +10 room.
 * types: 2 and 6 count users at +4 / +0 of the object, 3 = an entry in the object's list of pointers to it; the others go to the original.
 * MAIN_NATIVE=0 off, 2 = check in the game: do a run, note the results, undo it, let the original do it, compare. LIVE_AB opt bit 262144 = off. */
int g_script_off = 0; uint32_t g_script_cnt[256], g_script_trace = 0, g_script_nat = 0;   /* off / counters: script_fuzz.h */
extern "C" int g_spawn_on; static int nat_on();   /* main_native.cpp */
void func_00296250(ppu_context*); void func_00296710(ppu_context*); void func_00292868(ppu_context*);
PORT_LOCAL_NS {
struct ScW { uint32_t ea; uint8_t was, now; };
struct ScChk { std::vector<ScW> w; uint32_t th = 0, pc = 0, sp = 0; int left = 0; };
uint32_t s_sc_th; ScChk s_sc; unsigned s_sc_old = 0;   /* 1: the check as it was in the run of 2026-12-22, for the offline test */
inline uint32_t rd16u(uint32_t a) { uint16_t v; memcpy(&v, vm_base + a, 2); return _byteswap_ushort(v); }
template <bool CHK> struct Script {
    ppu_context* ctx; uint32_t T, pc, sp; bool called = false, stop = false;
    void note(uint32_t ea, uint32_t n) { for (uint32_t i = 0; i < n; i++) s_sc.w.push_back({ ea + i, vm_base[ea + i], 0 }); }
    void w32(uint32_t ea, uint32_t v) { if (CHK) note(ea, 4); vm_write32(ea, v); }
    void w8(uint32_t ea, uint32_t v) { if (CHK) note(ea, 1); vm_write8(ea, (uint8_t)v); }
    void copy(uint32_t d, uint32_t s, uint32_t n)   /* up to 510 bytes; s = 0: zeros */
    {
        if (CHK) note(d, n);
        uint8_t t[512]; if (s) memcpy(t, vm_base + s, n); else memset(t, 0, n);
        for (uint32_t i = 0; i < n;) {
            const uint32_t room = 128 - (d + i & 127), k = room < n - i ? room : n - i;
            if (__builtin_expect(g_v243a_stflag[d + i >> 7] == 0, 1)) memcpy(vm_base + d + i, t + i, k); else for (uint32_t j = 0; j < k; j++) vm_write8(d + i + j, t[i + j]);
            i += k;
        }
    }
    void flush() { vm_write32(T + 0x10, pc); vm_write32(T + 0x28, sp); }
    void call(void (*f)(ppu_context*), uint32_t r3, uint32_t r4, uint32_t r5 = 0)
    {
        if (CHK) { stop = true; return; }
        flush(); ctx->gpr[3] = r3; ctx->gpr[4] = r4; ctx->gpr[5] = r5; ctx->lr = PGM(0x000DF298); f(ctx); drain(ctx); sp = rd32(T + 0x28); called = true;
    }
    uint32_t pool() const { return rd32(rd32((uint32_t)ctx->gpr[2] - 0x7A24) - 0x8000); }   /* +20 free entries, +3C how many are used */
    void take(uint32_t p, uint32_t type)   /* func_00296250: one more user of the object that p points to */
    {
        if (type != 2 && type != 3 && type != 6) { call(func_00296250, p, type); return; }
        const uint32_t v = rd32(p); if (!v) return;
        if (type != 3) { const uint32_t a = type == 2 ? v + 4 : v; w32(a, rd32(a) + 1); return; }
        const uint32_t H = v + 8, n = rd32(H + 4);   /* func_0037CC78 */
        if (!rd32(H)) { w32(H, p); return; }
        if (n) { if (!rd32(n + 4)) { w32(n + 4, p); return; } if (!rd32(n)) { w32(n, p); return; } }
        const uint32_t P = pool(), f = rd32(P + 0x20); if (!f) { call(func_00296250, p, type); return; }
        w32(P + 0x3C, rd32(P + 0x3C) + 1); w32(P + 0x20, rd32(f)); w32(f + 4, 0); w32(f, 0); w32(f + 8, p); w32(f + 0xC, n); w32(H + 4, f);
    }
    void drop(uint32_t p, uint32_t type)   /* func_00296710: one user less */
    {
        if (type != 2 && type != 3 && type != 6) { call(func_00296710, p, type); return; }
        const uint32_t v = rd32(p); if (!v) return;
        if (type != 3) { const uint32_t a = type == 2 ? v + 4 : v, c = rd32(a) - 1; if (!c) call(func_00296710, p, type); else w32(a, c); return; }
        const uint32_t H = v + 8, n = rd32(H + 4); uint32_t mv = 0;   /* func_0037CA98: the newest pointer takes the place of p */
        if (n) for (uint32_t k = 0; k < 12 && !mv; k += 4) { mv = rd32(n + k); w32(n + k, 0); }
        if (rd32(H) == p) w32(H, mv);
        else if (mv != p) for (uint32_t e = n; e; e = rd32(e + 0xC)) { uint32_t k = 0; while (k < 12 && rd32(e + k) != p) k += 4; if (k < 12) { w32(e + k, mv); break; } }
        if (!n || rd32(n + 8)) return;
        const uint32_t P = pool(), next = rd32(n + 0xC); w32(H + 4, next); const uint32_t fr = rd32(P + 0x20); w32(P + 0x20, n); w32(P + 0x3C, rd32(P + 0x3C) - 1); w32(n, fr);
    }
    void erase(uint32_t L, int32_t i)
    {
        const uint32_t e = rd32(L + 4); const int32_t n = (int32_t)rd32(L + 8);
        for (int32_t k = i + 1; k < n; k++) { w32(e + (k - 1) * 8, rd32(e + k * 8)); w32(e + (k - 1) * 8 + 4, rd32(e + k * 8 + 4)); }
        w32(L + 8, (uint32_t)(n - 1));
    }
    void clean(uint32_t L, uint32_t p, uint32_t len)   /* func_00292618: the objects in [p, p + len) go, last first */
    {
        if ((int32_t)len <= 3) return;
        const int32_t lo = (int32_t)(p - rd32(L)), hi = (int32_t)((uint32_t)lo + len);
        for (int32_t i = (int32_t)rd32(L + 8) - 1; i >= 0; i--) {
            const uint32_t e = rd32(L + 4) + i * 8; const int32_t off = (int32_t)rd32(e);
            if (off >= hi) continue; if (off < lo) return;
            drop(rd32(L) + off, rd32(e + 4)); if (stop) return;
            erase(L, i);
        }
    }
    void mark(uint32_t L, uint32_t p, uint32_t type)   /* func_00292868 with a type: p holds an object now */
    {
        if (!type) { call(func_00292868, L, p, type); return; }
        const int32_t off = (int32_t)(p - rd32(L)), n = (int32_t)rd32(L + 8); const uint32_t E = rd32(L + 4); int32_t a = 0, b = n;
        if (n > 0 && (int32_t)rd32(E + (n - 1) * 8) < off) a = n;   /* nearly always the last one */
        while (a < b) { const int32_t m = (a + b) / 2, o = (int32_t)rd32(E + m * 8); if (off > o) a = m + 1; else if (off == o) { w32(E + m * 8 + 4, type); return; } else b = m; }
        if ((int32_t)rd32(L + 0x10) < n + 1) { call(func_00292868, L, p, type); return; }
        for (int32_t k = n; k > b; k--) { w32(E + k * 8, rd32(E + k * 8 - 8)); w32(E + k * 8 + 4, rd32(E + k * 8 - 4)); }
        w32(E + b * 8, (uint32_t)off); w32(E + b * 8 + 4, type); w32(L + 8, (uint32_t)(n + 1));
    }
    void pop(uint32_t n) { sp -= n; clean(T + 0x30, sp, n); }
    uint32_t globals(uint32_t up) const { uint32_t o = rd32(T + 0x48); while (up--) o = rd32(o + 0xC); return o; }
    static uint32_t jump(uint32_t at) { const int d = (int16_t)rd16u(at + 2); return at + 4 + (uint32_t)((int)(int16_t)(d / 4 - 1) * 4); }
    static float rf(uint32_t a) { const uint32_t u = rd32(a); float f; memcpy(&f, &u, 4); return f; }
    void wfl(uint32_t a, float f) { uint32_t u; memcpy(&u, &f, 4); w32(a, u); }
    /* one instruction; false = not one of ours, nothing changed */
    bool step()
    {
        const uint32_t at = pc; const uint8_t* const i = vm_base + at;
        switch (i[0]) {
        case 0x3B: sp += i[1]; pc = at + 4; return true;
        case 0x3A: pc = at + 4; pop(i[1]); return true;
        case 0x1C: { const uint32_t n = i[1]; copy(sp - n, rd32(globals(i[2]) + 0x2C) + rd32(at + 4), n); pc = at + 8; return true; }
        case 0x0C: { const uint32_t n = i[1], o = globals(i[2]), off = rd32(at + 4), end = off + n, used = rd32(o + 0x34); copy(rd32(o + 0x2C) + off, sp - n, n);
                     w32(o + 0x34, (int32_t)end < (int32_t)used ? used : end); pc = at + 8; pop((uint32_t)i[1] + i[3]); return true; }
        case 0x01: { const uint32_t n = i[1], al = i[2]; sp = (sp + al - 1) & (0u - al); copy(sp, at + 4, n); sp += n; pc = at + 4 + n + 3 & ~3u; return true; }
        case 0x02: copy(sp, at + 1, 1); sp++; pc = at + 4; return true;
        case 0x22: { const uint32_t p = sp - ((uint32_t)i[1] + i[2]); pc = at + 4; mark(T + 0x30, p, i[3]); if (!stop) take(p, i[3]); if (!stop) pop(i[1]); return true; }
        case 0x43: pc = vm_base[sp - 1] == 0 ? jump(at) : at + 4; sp--; return true;
        case 0x44: case 0x45: if (vm_base[sp - 1] == (i[0] == 0x45)) pc = jump(at); else { pc = at + 4; sp--; } return true;
        case 0x42: pc = jump(at); return true;
        case 0x46: { const uint32_t a = rd32(sp - 8); pc = a && (int32_t)rd32(sp - 4) < (int32_t)rd32(a + 4) ? at + 4 : jump(at); return true; }
        case 0x20: pc = at + 8; return true;
        case 0x21: { const uint32_t o = rd32(T + 0x48), n = rd16u(at + 2), c = rd32(o + 0x34) - n; pc = at + 4; if ((int32_t)c > 0) { clean(o + 0x18, rd32(o + 0x2C) + n, c); if (!stop) w32(o + 0x34, n); } return true; }
        case 0x3D: copy(sp - i[1], 0, i[1]); pc = at + 4; return true;
        case 0x71: w8(sp - 12, rd32(sp - 8) != rd32(sp - 4)); pc = at + 4; return true;
        case 0x70: w8(sp - 12, rd32(sp - 8) == rd32(sp - 4)); pc = at + 4; return true;
        case 0x6C: w8(sp - 12, (int32_t)rd32(sp - 8) < (int32_t)rd32(sp - 4)); pc = at + 4; return true;
        case 0x88: w8(sp - 1, vm_base[sp - 1] ^ 1); pc = at + 4; return true;
        case 0x4B: w32(sp - 12, rd32(sp - 8) + rd32(sp - 4)); pc = at + 4; return true;
        case 0x48: w32(sp - 4, rd32(sp - 4) + 1); pc = at + 4; return true;
        case 0x8D: wfl(sp - 8, (float)(double)(int32_t)rd32(sp - 4)); pc = at + 4; return true;
        case 0x92: { const float f = rf((sp - 32 & ~15u) + (rd32(sp - 16) & 3) * 4); if (f != f) return false; wfl(sp - 48, f); pc = at + 4; return true; }
        case 0x4C: case 0x52: case 0x5A: case 0x64: {
            const double a = rf(sp - 8), b = rf(sp - 4), r = i[0] == 0x4C ? a + b : i[0] == 0x52 ? a - b : i[0] == 0x5A ? a * b : a / b;
            if (r != r) return false;   /* which NaN: the original's business */
            wfl(sp - 12, (float)r); pc = at + 4; return true; }
        default: return false;
        }
    }
};
void sc_compare()
{
    static unsigned runs, bad; unsigned d = 0; uint32_t first = 0; const uint32_t pc = rd32(s_sc.th + 0x10), sp = rd32(s_sc.th + 0x28);
    for (const ScW& w : s_sc.w) if (vm_base[w.ea] != w.now) { if (!d++) first = w.ea; }
    if (d || pc != s_sc.pc || sp != s_sc.sp) if (++bad <= 20) fprintf(stderr, "[NATIVE] script run %u differs: %u bytes, first %08X; next %08X/%08X top %08X/%08X\n", runs, d, first, pc, s_sc.pc, sp, s_sc.sp);
    if (++runs % 20000 == 0) fprintf(stderr, "[NATIVE] scripts: %u runs compared, %u differ\n", runs, bad);
}
void sc_check(ppu_context* ctx, uint32_t T)   /* MAIN_NATIVE=2, before every instruction */
{
    if (!s_sc_old && rd32(T + 0x6C) != 1) { if (T == s_sc.th) s_sc.left = 0; return; }   /* paused in the middle: other scripts run before it goes on, nothing to compare */
    s_sc_th = T; if (s_sc.left) { if (T != s_sc.th) return; if (--s_sc.left == 0) sc_compare(); else return; }
    if (vm_base[T + 0x7C] || rd32(T + 0x6C) != 1) return;
    s_sc.w.clear(); Script<true> s{ ctx, T, rd32(T + 0x10), rd32(T + 0x28) }; int n = 0;
    for (; n < 40; n++) {
        const uint32_t pc = s.pc, sp = s.sp; const size_t m = s_sc.w.size(); const bool ok = s.step();
        if (ok && !s.stop) continue;
        for (size_t k = s_sc.w.size(); k > m; k--) vm_write8(s_sc.w[k - 1].ea, s_sc.w[k - 1].was);
        s_sc.w.resize(m); s.pc = pc; s.sp = sp; break;
    }
    for (ScW& w : s_sc.w) w.now = vm_base[w.ea];
    for (size_t k = s_sc.w.size(); k > 0; k--) vm_write8(s_sc.w[k - 1].ea, s_sc.w[k - 1].was);
    s_sc.th = T; s_sc.pc = s.pc; s_sc.sp = s.sp; s_sc.left = n;
}
}
void sc_test(int old, uint32_t* th) { s_sc_old = (unsigned)old; if (th) *th = s_sc_th; else s_sc.left = 0; }
/* r26 = the thread. r0 = 1 on return: a clean-up asked the machine to stop (the original looks at that after each instruction) */
void func_000DF220_run(ppu_context* ctx)
{
    const uint32_t T = (uint32_t)ctx->gpr[26]; ctx->gpr[0] = 0; const int on = g_script_off ? 0 : nat_on();
    if (__builtin_expect(on != 1, 0)) { if (on == 2) sc_check(ctx, T); return; }
    if (__builtin_expect(g_lab_on && g_lab_opt >= 0 && (g_lab_opt & 262144), 0)) return;
    if (vm_base[T + 0x7C] || rd32(T + 0x6C) != 1) return;
    Script<false> s{ ctx, T, rd32(T + 0x10), rd32(T + 0x28) }; uint32_t n = 0; const uint32_t most = g_spawn_on ? 32 : ~0u;   /* a marked script may have to pause */
    while (n < most && s.step()) {
        n++; if (__builtin_expect(!s.called, 1)) continue;
        s.called = false; if (vm_base[T + 0x7C]) { s.flush(); g_script_nat += n; ctx->gpr[0] = 1; return; }
        if (rd32(T + 0x6C) != 1) break;
    }
    if (n) s.flush(); g_script_nat += n; ctx->gpr[0] = 0;
}
