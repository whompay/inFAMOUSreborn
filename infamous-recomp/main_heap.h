/* local: the game's memory allocator (dlmalloc 2.8 at 004541D0 / 00453480, the heap at [toc-6734]), written by hand 2026-12-21. Leaves exactly the
 * same heap behind. Not done here, left to the original before anything is touched: growing the heap, giving memory back, requests of
 * almost 4 GB, chunks mapped on their own, the recorder of all calls ([toc-6748]), a lock that is taken.
 * heap: +0 which small bins are in use, +4 which trees, +8 size and +14 place of the rest piece, +C size and +18 place of the top, +10 lowest address,
 * +1C give back above this size, +24 small bins (8 each), +12C trees, +1B8 lock. chunk: +0 size of the free one before, +4 size | 1 the one before is
 * in use | 2 in use, +8 next, +C previous, in trees +10/+14 children, +18 parent, +1C tree number. */
extern "C" { int ps3_lwm_quick(ppu_context* ctx, int lock); extern int g_hle_nolock; }
void func_003727C8(ppu_context* ctx);
unsigned g_heap_n[8];   /* offline test: allocs, frees, handed back */
PORT_LOCAL_NS {
struct HeapLog { uint32_t a, was, now; };
struct Heap {
    const uint32_t M; HeapLog* log = nullptr; int nlog = 0; bool broken = false;
    explicit Heap(uint32_t m) : M(m) {}
    static uint32_t L(uint32_t a) { return rd32(a); }
    void S(uint32_t a, uint32_t v) { if (__builtin_expect(log != nullptr, 0)) log[nlog++] = { a, rd32(a), v }; vm_write32(a, v); }
    bool low(uint32_t p) { if (__builtin_expect(p < L(M + 0x10), 0)) { broken = true; return true; } return false; }
    static uint32_t tree_of(uint32_t s) { const uint32_t x = s >> 8; if (!x) return 0; if (x > 0xFFFF) return 31; const uint32_t k = 31u - (uint32_t)__builtin_clz(x); return k * 2 + (s >> (k + 7) & 1); }
    static uint32_t path_of(uint32_t s, uint32_t i) { return i == 31 ? s : s << (25 - (i >> 1)); }
    void cut_small(uint32_t p, uint32_t i)
    {
        const uint32_t F = L(p + 8), B = L(p + 0xC); if (F == p || B == p) { broken = true; return; }
        if (F == B) { S(M, L(M) & ~(1u << i)); return; }
        const uint32_t b = M + 0x24 + i * 8; if ((F != b && low(F)) || (B != b && low(B))) return; S(B + 8, F); S(F + 0xC, B);
    }
    void cut_large(uint32_t p)
    {
        const uint32_t up = L(p + 0x18); uint32_t R = L(p + 0xC);
        if (R != p) { const uint32_t F = L(p + 8); if (low(F)) return; S(F + 0xC, R); S(R + 8, F); }
        else { uint32_t at = p + 0x14; R = L(at); if (!R) { at = p + 0x10; R = L(at); }
            if (R) { for (;;) { uint32_t c = R + 0x14, n = L(c); if (!n) { c = R + 0x10; n = L(c); } if (!n) break; at = c; R = n; } if (low(at)) return; S(at, 0); } }
        if (!up) return;
        const uint32_t i = L(p + 0x1C), h = M + 0x12C + i * 4;
        if (L(h) == p) { S(h, R); if (!R) { S(M + 4, L(M + 4) & ~(1u << (i & 31))); return; } }
        else { if (low(up)) return; if (L(up + 0x10) == p) S(up + 0x10, R); else S(up + 0x14, R); if (!R) return; }
        if (low(R)) return; S(R + 0x18, up); const uint32_t a = L(p + 0x10); if (a) { if (low(a)) return; S(R + 0x10, a); S(a + 0x18, R); }
        const uint32_t b = L(p + 0x14); if (b) { if (low(b)) return; S(R + 0x14, b); S(b + 0x18, R); }
    }
    void cut(uint32_t p, uint32_t s) { if (s >> 3 <= 31) cut_small(p, s >> 3); else cut_large(p); }
    void put(uint32_t p, uint32_t s)
    {
        const uint32_t i = s >> 3;
        if (i <= 31) { const uint32_t b = M + 0x24 + i * 8, m = L(M); uint32_t F = b; if (!(m >> i & 1)) S(M, m | 1u << i); else { F = L(b + 8); if (low(F)) return; } S(b + 8, p); S(F + 0xC, p); S(p + 8, F); S(p + 0xC, b); return; }
        const uint32_t t = tree_of(s), h = M + 0x12C + t * 4, m = L(M + 4); S(p + 0x1C, t); S(p + 0x10, 0); S(p + 0x14, 0);
        if (!(m >> t & 1)) { S(M + 4, m | 1u << t); S(h, p); S(p + 0x18, h); S(p + 8, p); S(p + 0xC, p); return; }
        uint32_t T = L(h);
        for (uint32_t k = path_of(s, t); ; k <<= 1) {
            if ((L(T + 4) & ~7u) == s) { const uint32_t F = L(T + 8); if (low(T) || low(F)) return; S(T + 8, p); S(F + 0xC, p); S(p + 8, F); S(p + 0xC, T); S(p + 0x18, 0); return; }
            const uint32_t c = T + 0x10 + (k >> 31) * 4, n = L(c); if (n) { T = n; continue; }
            if (low(c)) return; S(c, p); S(p + 0x18, T); S(p + 8, p); S(p + 0xC, p); return;
        }
    }
    void take(uint32_t p, uint32_t s) { S(p + 4, s | 3); S(p + s + 4, L(p + s + 4) | 1); }   /* all of it */
    uint32_t split(uint32_t p, uint32_t n, uint32_t rest) { const uint32_t r = p + n; S(p + 4, n | 3); S(r + 4, rest | 1); S(r + rest, rest); return r; }
    void new_rest(uint32_t r, uint32_t rest) { const uint32_t d = L(M + 8); if (d) put(L(M + 0x14), d); S(M + 0x14, r); S(M + 8, rest); }
    static uint32_t down(uint32_t t) { const uint32_t a = L(t + 0x10); return a ? a : L(t + 0x14); }
    /* 0: nothing found and nothing touched, the original has to grow the heap */
    uint32_t alloc(uint32_t bytes)
    {
        uint32_t n;
        if (bytes <= 0xEC) {
            n = bytes <= 0xA ? 0x10 : (bytes + 0x13) & ~15u; uint32_t i = n >> 3; const uint32_t bits = L(M) >> i;
            if (bits & 3) { i += ~bits & 1; const uint32_t p = L(M + 0x24 + i * 8 + 8); unlink_first(p, i); if (!broken) take(p, i * 8); return p + 8; }
            if (n > L(M + 8)) {
                if (bits) { i = (uint32_t)__builtin_ctz((bits << i) & ~((uint32_t)(2ull << i) - 1)); const uint32_t p = L(M + 0x24 + i * 8 + 8), rest = i * 8 - n; unlink_first(p, i); if (broken) return p + 8; new_rest(split(p, n, rest), rest); return p + 8; }
                const uint32_t tm = L(M + 4);
                if (tm) { uint32_t v = L(M + 0x12C + (uint32_t)__builtin_ctz(tm) * 4), rest = (L(v + 4) & ~7u) - n; for (uint32_t t = down(v); t; t = down(t)) { const uint32_t r = (L(t + 4) & ~7u) - n; if (r < rest) { v = t; rest = r; } }
                    if (low(v)) return 8; cut_large(v); if (broken) return 8; if (rest < 16) take(v, rest + n); else new_rest(split(v, n, rest), rest); return v + 8; }
            }
        } else {
            if (bytes > 0xFFFFFFBFu) return 0;
            n = (bytes + 0x13) & ~15u; const uint32_t tm = L(M + 4);
            if (tm) {
                const uint32_t i = tree_of(n); uint32_t rest = 0u - n, v = 0, t = L(M + 0x12C + i * 4);
                if (t) { uint32_t alt = 0; for (uint32_t k = path_of(n, i); ; k <<= 1) { const uint32_t r = (L(t + 4) & ~7u) - n; if (r < rest) { v = t; rest = r; if (!r) break; }
                        const uint32_t rt = L(t + 0x14); t = L(t + 0x10 + (k >> 31) * 4); if (rt && rt != t) alt = rt; if (!t) { t = alt; break; } } }
                if (!t && !v) { const uint32_t up = i == 31 ? 0u : tm & ~((2u << i) - 1); if (up) t = L(M + 0x12C + (uint32_t)__builtin_ctz(up) * 4); }
                for (; t; t = down(t)) { const uint32_t r = (L(t + 4) & ~7u) - n; if (r < rest) { v = t; rest = r; } }
                if (v && rest < L(M + 8) - n) { if (low(v)) return 8; cut_large(v); if (broken) return 8; if (rest < 16) take(v, rest + n); else put(split(v, n, rest), rest); return v + 8; }
            }
        }
        const uint32_t d = L(M + 8);
        if (n <= d) { const uint32_t p = L(M + 0x14), rest = d - n; if (rest > 15) { S(M + 8, rest); S(M + 0x14, p + n); split(p, n, rest); } else { S(M + 8, 0); S(M + 0x14, 0); take(p, d); } return p + 8; }
        const uint32_t top = L(M + 0xC); if (top <= n) return 0;
        const uint32_t p = L(M + 0x18); S(M + 0xC, top - n); S(M + 0x18, p + n); S(p + n + 4, (top - n) | 1); S(p + 4, n | 3); return p + 8;
    }
    void unlink_first(uint32_t p, uint32_t i)
    {
        const uint32_t b = M + 0x24 + i * 8, F = L(p + 8); if (b == p || p == F || (L(p + 4) & ~7u) != i * 8) { broken = true; return; }
        if (F == b) S(M, L(M) & ~(1u << i)); else { if (low(F)) return; S(b + 8, F); S(F + 0xC, b); }
    }
    bool release(uint32_t mem)   /* false: untouched, the original's turn */
    {
        uint32_t p = mem - 8; const uint32_t least = L(M + 0x10), head = L(p + 4); if (p < least || !(head & 2)) return false;
        uint32_t size = head & ~7u; const uint32_t next = p + size, before = head & 1 ? 0 : L(p); if (before & 1) return false;
        if (next <= p - before || p - before < least) return false; const uint32_t nh = L(next + 4); if (!(nh & 1)) return false; const uint32_t top = L(M + 0x18);
        if (next == top && !(nh & 2) && L(M + 0xC) + size + before > L(M + 0x1C)) return false;   /* it would give memory back */
        if (before) { p -= before; size += before; if (p != L(M + 0x14)) { cut(p, before); if (broken) return true; }
            else if ((nh & 3) == 3) { S(M + 8, size); S(next + 4, nh & ~1u); S(p + 4, size | 1); S(p + size, size); return true; } }
        if (!(nh & 2)) {
            if (next == top) { const uint32_t t = L(M + 0xC) + size; S(M + 0xC, t); S(M + 0x18, p); S(p + 4, t | 1); if (p == L(M + 0x14)) { S(M + 8, 0); S(M + 0x14, 0); } return true; }
            if (next == L(M + 0x14)) { const uint32_t t = L(M + 8) + size; S(M + 0x14, p); S(M + 8, t); S(p + 4, t | 1); S(p + t, t); return true; }
            const uint32_t ns = nh & ~7u; cut(next, ns); if (broken) return true; size += ns; S(p + 4, size | 1); S(p + size, size); if (p == L(M + 0x14)) { S(M + 8, size); return true; }
        } else { S(next + 4, nh & ~1u); S(p + 4, size | 1); S(p + size, size); }
        put(p, size); return true;
    }
};
}
static bool heap_plain(uint32_t toc) { const uint32_t r = rd32(rd32(toc - 0x6748)); return !r || !rd32(rd32(toc - 0x6744)) || !(rd32(r + 0x10) | rd32(r + 0x14)); }
int g_heap_new = -1;   /* 1 new, 0 original, 2 both compared */
static int heap_both(ppu_context* ctx, int what, void (*orig)(ppu_context*))   /* the lock is ours: the new one, undone, then the original over it */
{
    static HeapLog log[4096]; static unsigned n, bad, left; const uint32_t M = (uint32_t)ctx->gpr[3], arg = (uint32_t)ctx->gpr[4]; Heap h(M); h.log = log; const uint32_t r = what ? h.release(arg) : h.alloc(arg); const int k = h.nlog;
    for (int i = k; i-- > 0; ) vm_write32(log[i].a, log[i].was);
    g_heap_new = 0; orig(ctx); drain(ctx); g_heap_new = 2; if (!r) { left++; return 1; }
    bool ok = !h.broken && (what || (uint32_t)ctx->gpr[3] == r); for (int i = k; ok && i-- > 0; ) { bool later = false; for (int j = i + 1; j < k && !later; j++) later = log[j].a == log[i].a; if (!later && rd32(log[i].a) != log[i].now) ok = false; }
    if (!ok && ++bad <= 20) fprintf(stderr, "[NATIVE] heap %s %X differs: %X / %X\n", what ? "free" : "alloc", arg, (uint32_t)ctx->gpr[3], r);
    if (g_hle_nolock) { g_heap_n[4]++; g_heap_n[5] = bad; g_heap_n[6] = left; }
    if (++n % 100000 == 0) fprintf(stderr, "[NATIVE] heap: %u calls compared, %u differ, %u left to the original\n", n, bad, left); return 1;
}
void func_004541D0(ppu_context* ctx); void func_00453480(ppu_context* ctx);
/* LOAD_AB=1 with LIVE_AB=base,base: in setting 1 the loading steps (allocator, spawn search, pointer fixing, ZONE_POLL_US) run as before 2026-12-21 */
int g_load_ab = [] { const char* e = getenv("LOAD_AB"); return e ? atoi(e) : 0; }();
static inline bool tree_old() { return __builtin_expect(g_load_ab == 3, 0) && g_lab_on && g_lab_arm == 1; }
static inline bool load_old() { return __builtin_expect(g_load_ab == 1, 0) && g_lab_on && g_lab_arm == 1; }
extern "C" int heap_nat(ppu_context* ctx, int what)   /* called first thing by 004541D0 (what 0) and 00453480 (what 1); 0: the original goes on */
{
    if (load_old()) return 0;
    int on = g_heap_new; if (__builtin_expect(on <= 0, 0)) { if (!on) return 0; const char* e = getenv("HEAP_NATIVE"); const char* m = getenv("MAIN_NATIVE"); g_heap_new = on = e ? atoi(e) : m ? atoi(m) : 1; if (!on) return 0; }
    const uint32_t M = (uint32_t)ctx->gpr[3], arg = (uint32_t)ctx->gpr[4]; if (what && !arg) return 0;
    const uint64_t r3 = ctx->gpr[3]; ctx->gpr[3] = M + 0x1B8; if (!g_hle_nolock && !ps3_lwm_quick(ctx, 1)) { ctx->gpr[3] = r3; return 0; }
    uint32_t r = 0; bool brk = false; static thread_local bool in; ctx->gpr[3] = r3;
    if (heap_plain((uint32_t)ctx->gpr[2])) {
        if (__builtin_expect(on == 2, 0)) { if (!in) { in = true; heap_both(ctx, what, what ? func_00453480 : func_004541D0); in = false; const uint64_t a = ctx->gpr[3]; ctx->gpr[3] = M + 0x1B8; if (!g_hle_nolock) ps3_lwm_quick(ctx, 0); ctx->gpr[3] = a; return 1; } }
        else { Heap h(M); r = what ? h.release(arg) : h.alloc(arg); brk = h.broken; }
    }
    ctx->gpr[3] = M + 0x1B8; if (!g_hle_nolock) ps3_lwm_quick(ctx, 0); ctx->gpr[3] = r3;
    if (__builtin_expect(brk, 0)) { fprintf(stderr, "[HEAP] the heap is damaged (%s %X)\n", what ? "free" : "alloc", arg); func_003727C8(ctx); return 1; }
    if (__builtin_expect(g_hle_nolock, 0)) { g_heap_n[what]++; if (!r) g_heap_n[2]++; }
    if (!r) return 0; if (!what) ctx->gpr[3] = r; return 1;
}
