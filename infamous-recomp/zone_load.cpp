/* local: the game's zone loader without its long single steps (2026-12-18).
 *
 * func_0009D0D8 gives the loader 1.67 ms per frame (a timebase deadline in [loader + 8]; 0 = outside the loader, no
 * limit), but three steps never looked at it. Street bench: ~200 of 281 spikes, +7..11 ms each.
 *   1  func_00217760 (which objects belong to X? walks the lists of 196 classes, 3.8 ms of cache misses): the same
 *      walk with the same result and order, the reading shared by 4 threads.
 *   2  func_000A5C58 (deletes a zone's objects one by one until its list is empty): stops past the deadline. The zone
 *      keeps its state, so the next frame goes on with the rest. Single objects are deleted by ~50 places in play.
 *   4  func_000A6290 (builds a zone's objects, with its own deadline check): does not put the zone into the world
 *      (~7 ms, not divisible) in a frame whose loader time is already partly used. The next call comes back to it.
 *   8  func_000A5F68 (the zone enters the world, 7..12 ms): first every object is switched on, then, from the next frame
 *      on, every object is set up, then the end. See "entry" below.
 * 512  part of 8: an object with a start script is switched on and set up in the same frame. See "start scripts" below.
 *  16, 32, 64  objects that the game makes in play: see "spawns" below.
 * 128, 256  a zone that is deleted in parts: see "deleting" below.
 * ZONE_OPT=<mask> (default 1023); in a LIVE_AB run opt:<n> bits 8, 16, 32, 128, 256, 512, 1024, 8192, 16384 switch them. ZONE_CHECK=<n>: the first n
 * new searches also run the original and compare. ZONE_STATS=1: numbers every 30 s.
 * The hooks are one-line calls in recompiled/ppu_recomp_000.cpp + _002.cpp (tools/zone_hooks.py puts them in). Their
 * names look like lifted functions so that ppu_regcache.py treats them as such; the answer comes back in r0. */
#include "ps3emu/region_addr.h"
#include "ppu_recomp.h"
#include "../ps3recomp/include/ps3emu/ps3_lab.h"
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <vector>
#include <algorithm>
#include <intrin.h>
#include <windows.h>

extern "C" {
extern uint8_t* vm_base;
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
uint64_t ppu_timebase_now(void);
}
#define DRAIN_TRAMPOLINE(ctx) do { while (g_trampoline_fn) { void (*f)(void*) = g_trampoline_fn; g_trampoline_fn = 0; f((void*)(ctx)); } } while (0)
static inline uint32_t g32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }

extern "C" volatile int g_zone_live_opt;   /* local: cellPad.c, MEMCMD "zopt <mask>" (-1 = not set) */
static int zone_opt(void)
{
    if (g_zone_live_opt >= 0) return g_zone_live_opt & 1023;
    static int v = -1;
    if (v < 0) { const char* e = getenv("ZONE_OPT"); v = e && *e ? atoi(e) & 1023 : 1023; }
    const int o = g_lab_opt;
    return g_lab_on && o >= 0 ? (o >> 3 & 7) | (o >> 4 & 0x78) | (o >> 6 & 0x180) | (v & 512) : v;
}
static int env1(const char* n) { const char* e = getenv(n); return e && *e == '1'; }

struct Stat { unsigned n; double sum, max; void add(double v) { n++; sum += v; if (v > max) max = v; } };
static Stat s_find, s_find_old, s_del; static unsigned s_polls, s_noted, s_objs, s_hits, s_cuts, s_waits, s_bad, s_checked;
static double us_per_tick(void)
{
    static double u = 0;
    if (u == 0) { LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); const uint64_t c = __rdtsc();
        do QueryPerformanceCounter(&b); while (b.QuadPart - a.QuadPart < f.QuadPart / 500);
        u = (double)(b.QuadPart - a.QuadPart) * 1e6 / (double)f.QuadPart / (double)(__rdtsc() - c); }
    return u;
}
static void entry_stats(void);
static void spawn_stats(void);
static bool entry_waiting(void);
extern "C" unsigned char g_vm_page_bitmap[65536 / 8]; extern "C" volatile long long g_vmpage_marked; extern "C" volatile LONG g_vmpage_faults;
static unsigned s_sweeps, s_learned; static uint64_t s_unknown;
extern "C" volatile long long g_vmpage_n, g_vmpage_ns, g_vmpage_max, g_vmpage_seeded, g_vmpage_slow;   /* spu_vm_pagemap.c */
/* search trees of zones being deleted. With 16 city blocks in detail all of them can go at once (a save loaded, a respawn, a jump), next to the zones of missions: 16 places were too few (2026-12-29) */
constexpr int GOING_MAX = 128; static uint32_t s_going[GOING_MAX]; static uint64_t s_going_t[GOING_MAX]; static int s_ngoing, s_going_top; static unsigned s_going_full; static unsigned s_kept, s_dturn, s_dframes; static uint64_t s_dt0, s_dlast; static double s_dmax;
static void stats(void)
{
    static int on = -1; static uint64_t next = 0;
    if (on < 0) on = env1("ZONE_STATS") || getenv("ZONE_CHECK");
    if (!on) return;
    const uint64_t t = GetTickCount64(); if (t < next) return;
    if (next) fprintf(stderr, "[ZONE] find new %u x %.0f us (max %.0f), %u objects (%u from notes), %u found, old %u x %.0f us (max %.0f), wrong %u of %u; deletes cut %u; world entry put off %u; waits for the disk left early %u\n",
        s_find.n, s_find.n ? s_find.sum / s_find.n : 0, s_find.max, s_find.n ? s_objs / s_find.n : 0, s_find.n ? s_noted / s_find.n : 0, s_hits,
        s_find_old.n, s_find_old.n ? s_find_old.sum / s_find_old.n : 0, s_find_old.max, s_bad, s_checked, s_cuts, s_waits, s_polls);
    if (next) fprintf(stderr, "[VMPAGE] %lld pages asked for, %.1f ms in all, %lld over 0.3 ms, longest %.2f ms; %lld marked along\n", g_vmpage_n, g_vmpage_ns / 1e6, g_vmpage_slow, g_vmpage_max / 1e6, g_vmpage_seeded);
    if (next) fprintf(stderr, "[VMPAGE] %ld pages committed on first touch, %lld marked at once; searches: Windows asked %u times, %llu objects without an answer, %u pages learned\n", g_vmpage_faults, g_vmpage_marked, s_sweeps, (unsigned long long)s_unknown, s_learned);
    if (next) fprintf(stderr, "[ZONE] deleting: %u frames, longest object %.0f us, %u times a tree left empty, %d being deleted\n", s_dframes, s_dmax, s_kept, s_ngoing);
    entry_stats(); spawn_stats();
    next = t + 30000;
}

/* func_002162E0: is `x` the object `want` or below it (chain of +0x18)? */
static inline bool below(uint32_t x, uint32_t want)
{
    while (x) { if (x == want) return true; x = g32(x + 0x18); }
    return false;
}
/* One answer per node of the parent chain and walk: most objects hang below the same few hundred nodes. */
struct Below {
    struct { uint32_t node, walk, yes; } m[4096]; uint32_t walk = 0;
    bool operator()(uint32_t x, uint32_t want)
    {
        if (!x) return false;
        auto& e = m[(x >> 4 ^ x >> 16) & 4095];
        if (e.node != x || e.walk != walk) { e.yes = below(x, want); e.node = x; e.walk = walk; }
        return e.yes != 0;
    }
};
static bool belongs(Below& under, uint32_t o, uint32_t want)
{
    if (!under(g32(o + 0x18), want)) return false;
    const uint32_t par = g32(o + 0x1C);
    return !(par && under(g32(par + 0x18), want));
}
/* s_last = every object of the last walk in order. Four threads (the caller is one) read those objects and note each
 * one's next pointer and answer; the caller, in here the only thread that changes the lists, then follows the lists
 * through the notes. Where the order has changed since, it reads the objects itself until it meets the notes again.
 * Nothing is taken from the last walk except the order to read in. An object of it may be gone and its memory used
 * for something else: the notes of such a one are never used, but making them must not run away, so the note takers
 * follow a pointer only into memory known to be readable (s_ok, 64 KB steps) and 64 levels deep at most.
 * Beyond that the answer is "don't know" and the caller finds it. */
enum { NO, YES, DONT_KNOW };
static uint8_t s_ok[65537];   /* guest memory that is committed is never given back, so a 1 stays right */
static inline bool sane(uint32_t x) { return !(x & 3) && x < 0xFFFF0000u && s_ok[x >> 16] & s_ok[(x + 0x3B) >> 16]; }
/* New memory shows up in the page map the moment it is committed (spu_vm_pagemap.c): copied from there before every search, 8 KB.
 * Until 2026-12-27 Windows was asked about all 4 GB again whenever more than 500 objects lay in memory not known yet: 3..5 ms in
 * the very frame in which a part of the city came in. */
static void new_pages(void)
{
    static uint64_t seen[1024];
    for (unsigned i = 0; i < 1024; i++) {
        uint64_t w; memcpy(&w, g_vm_page_bitmap + i * 8, 8);
        for (uint64_t d = w & ~seen[i]; d; d &= d - 1) s_ok[i * 64 + (unsigned)_tzcnt_u64(d)] = 1;
        seen[i] = w;
    }
}
/* Offline test: forget some of the known memory, as if it had just come in. */
void zone_find_forget(uint64_t r, unsigned pct) { if (!pct) return; for (unsigned p = 0; p < 65536; p++) { r = r * 6364136223846793005ull + 1442695040888963407ull; if (s_ok[p] && (r >> 33) % 100 < pct) s_ok[p] = 0; } }
/* The caller has just followed this object's pointers itself, so all of them lie in memory that is there. */
static void learn(uint32_t o)
{
    const auto ok = [](uint32_t x) { for (uint32_t p : { x >> 16, (x + 0x3B) >> 16 }) if (!s_ok[p]) { s_ok[p] = 1; s_learned++; } };
    ok(o); for (uint32_t x = g32(o + 0x18); x; x = g32(x + 0x18)) ok(x);
    if (const uint32_t p = g32(o + 0x1C)) { ok(p); for (uint32_t x = g32(p + 0x18); x; x = g32(x + 0x18)) ok(x); }
}
static int note_below(Below& u, uint32_t x, uint32_t want)
{
    if (!x) return NO;
    auto& e = u.m[(x >> 4 ^ x >> 16) & 4095];
    if (e.node == x && e.walk == u.walk) return (int)e.yes;
    int yes = DONT_KNOW; uint32_t y = x;
    for (int k = 0; k < 64; k++) {
        if (!y) { yes = NO; break; }
        if (y == want) { yes = YES; break; }
        if (!sane(y)) break;
        y = g32(y + 0x18);
    }
    e.node = x; e.walk = u.walk; e.yes = (uint32_t)yes;
    return yes;
}
static int note_belongs(Below& u, uint32_t o, uint32_t want)
{
    const int a = note_below(u, g32(o + 0x18), want);
    if (a != YES) return a;
    const uint32_t par = g32(o + 0x1C);
    if (!par) return YES;
    if (!sane(par)) return DONT_KNOW;
    const int b = note_below(u, g32(par + 0x18), want);
    return b == DONT_KNOW ? DONT_KNOW : b == YES ? NO : YES;
}
static std::vector<uint32_t> s_last, s_out;
struct Note { uint32_t next; uint32_t hit; };
static std::vector<Note> s_note;
/* Per part: where the order of the last walk is broken (the object there does not lead to the next one, or nobody knows
 * whether it belongs), and the objects that belong. In between the caller jumps from break to break instead of following 27000
 * pointers one by one. */
struct Part { std::vector<uint32_t> brk, hit; };
static std::vector<Part> s_run;
enum { PART = 512, HELPERS = 3 };
static volatile LONG s_part, s_parts, s_left, s_round, s_gate = -1000000; static uint32_t s_want;
static uint32_t s_where[1 << 17];   /* address -> place in s_last; may be wrong or overwritten, so checked against s_last */
static inline uint32_t slot(uint32_t o) { return (o >> 4 ^ o >> 19) & 0x1FFFF; }
static void parts(Below& under)
{
    under.walk++;
    for (;;) {
        const LONG k = InterlockedIncrement(&s_part) - 1;
        if (k >= s_parts) return;
        const size_t n = s_last.size(), lo = (size_t)k * PART, hi = lo + PART < n ? lo + PART : n;
        const uint32_t* const L = s_last.data(); Note* const N = s_note.data();
        Part& P = s_run[(size_t)k]; P.brk.clear(); P.hit.clear();
        for (size_t i = lo; i < hi; i++) {
            if (i + 16 < n) { const char* q = (const char*)vm_base + L[i + 16]; _mm_prefetch(q + 0x18, _MM_HINT_T0); _mm_prefetch(q + 0x3B, _MM_HINT_T0); }
            const uint32_t o = L[i];
            uint32_t& w = s_where[slot(o)]; if (w != (uint32_t)i) w = (uint32_t)i;
            if (!sane(o)) { N[i].next = 0; N[i].hit = DONT_KNOW; P.brk.push_back((uint32_t)i); continue; }
            const uint32_t nx = g32(o + 0x38), h = (uint32_t)note_belongs(under, o, s_want); N[i].next = nx; N[i].hit = h;
            if (h == YES) P.hit.push_back((uint32_t)i);
            if (h == DONT_KNOW || i + 1 >= n || nx != L[i + 1]) P.brk.push_back((uint32_t)i);
        }
        InterlockedDecrement(&s_left);
    }
}
static DWORD WINAPI helper(void*)
{
    Below* const under = new Below(); LONG seen = 0;
    SetThreadDescription(GetCurrentThread(), L"zone search");
    for (;;) {
        while (s_round == seen) WaitOnAddress(&s_round, &seen, sizeof seen, INFINITE);
        seen = s_round;
        if (InterlockedIncrement(&s_gate) > 0) parts(*under);   /* woke too late: the search is over, nothing to do */
        InterlockedDecrement(&s_gate);
    }
}
static void find_readable(void)
{
    for (uint64_t at = 0; at < 1ull << 32; ) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(vm_base + at, &mi, sizeof mi) || !mi.RegionSize) break;
        const uint64_t end = (uint64_t)((const uint8_t*)mi.BaseAddress + mi.RegionSize - vm_base);
        if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
            for (uint64_t k = (at + 0xFFFF) >> 16; (k + 1) << 16 <= end && k < 65536; k++) s_ok[k] = 1;
        at = end;
    }
}
/* What was in memory before the page map took over: asked once, on a thread of its own at the loader's first turn (loading screen); it was
 * part of the first search, 8 ms in the middle of play. */
static volatile LONG s_known;   /* 1 = being asked, 2 = known */
static DWORD WINAPI survey(void*) { find_readable(); s_sweeps++; s_known = 2; return 0; }
static void zone_survey(void)
{
    if (s_known || InterlockedCompareExchange(&s_known, 1, 0)) return;
    if (HANDLE h = CreateThread(nullptr, 0, survey, nullptr, 0, nullptr)) CloseHandle(h); else survey(nullptr);
}
double g_find_walk;   /* us of the caller alone, all searches */
void zone_find_stats(char* b, size_t n) { snprintf(b, n, "%u searches x %.0f us (max %.0f), own walk %.0f us, %u objects, %u found, wrong %u of %u, Windows asked %u times, %llu without an answer, %u pages learned", s_find.n, s_find.n ? s_find.sum / s_find.n : 0, s_find.max, s_find.n ? g_find_walk / s_find.n : 0, s_find.n ? s_objs / s_find.n : 0, s_hits, s_bad, s_checked, s_sweeps, (unsigned long long)s_unknown, s_learned); }
static void find_all(uint32_t base, uint32_t want)
{
    static std::vector<uint32_t> now; static Below *under = nullptr, *notes; static int started = 0; size_t unknown = 0;   /* two: a note may say "don't know" */
    if (!under) { under = new Below(); notes = new Below(); }
    under->walk++;
    if (!started) { started = 1; for (int i = 0; i < HELPERS; i++) if (HANDLE h = CreateThread(nullptr, 0, helper, nullptr, 0, nullptr)) CloseHandle(h); }
    static const bool old_sweep = getenv("ZONE_SWEEP") != nullptr;   /* test: as before */
    static size_t before = ~(size_t)0; if (old_sweep && before > 500) { find_readable(); s_sweeps++; }
    if (!old_sweep) { zone_survey(); while (s_known != 2) _mm_pause(); }
    if (!old_sweep) new_pages();
    const size_t nl = s_last.size();
    s_note.resize(nl); if (s_run.size() < nl / PART + 1) s_run.resize(nl / PART + 1);
    if (nl) {
        s_want = want; s_parts = (LONG)((nl + PART - 1) / PART); s_left = s_parts; s_part = 0;
        InterlockedExchangeAdd(&s_gate, 1000000);
        InterlockedIncrement(&s_round); WakeByAddressAll((void*)&s_round);
        parts(*notes);
        InterlockedExchangeAdd(&s_gate, -1000000);              /* no more helpers in; those inside finish their part */
        while (s_left > 0 || s_gate != -1000000) _mm_pause();
    }
    const uint64_t tw = __rdtsc(); struct W { uint64_t t; ~W() { g_find_walk += (double)(__rdtsc() - t) * us_per_tick(); } } wt{ tw };
    const uint32_t* const L = s_last.data(); const Note* const N = s_note.data(); size_t at = 0;
    s_out.clear();
    /* the new walk is s_last[0 .. pre) followed by `now`; as long as nothing has changed only pre moves */
    now.clear(); size_t pre = 0; bool same = true; size_t kp = ~(size_t)0, ib = 0, ih = 0;
    const auto take = [&](size_t from, size_t to) { if (same && from == pre) pre = to; else { same = false; now.insert(now.end(), L + from, L + to); } };
    for (uint32_t cls = 2; cls <= 0xC5; cls++)
        for (uint32_t o = g32(base + cls * 8 + 0x10000 - 24468); o; ) {
            if (at >= nl || L[at] != o) {   /* objects gone or new since the last walk */
                const uint32_t j = s_where[slot(o)];
                if (j < nl && L[j] == o) { at = j; kp = ~(size_t)0; }
            }
            if (at >= nl || L[at] != o) { same = false; now.push_back(o); if (belongs(*under, o, want)) s_out.push_back(o); o = g32(o + 0x38); continue; }
            const size_t k = at / PART; const Part& P = s_run[k];
            if (k != kp) { kp = k; ib = (size_t)(std::lower_bound(P.brk.begin(), P.brk.end(), (uint32_t)at) - P.brk.begin()); ih = (size_t)(std::lower_bound(P.hit.begin(), P.hit.end(), (uint32_t)at) - P.hit.begin()); }
            while (ib < P.brk.size() && P.brk[ib] < at) ib++;
            const size_t pe = (k + 1) * PART < nl ? (k + 1) * PART : nl, br = ib < P.brk.size() ? P.brk[ib] : pe;   /* the first broken one from here on */
            if (br == at && N[at].hit == DONT_KNOW) { unknown++; take(at, at + 1); at++; if (belongs(*under, o, want)) s_out.push_back(o); if (!old_sweep) learn(o); o = g32(o + 0x38); continue; }
            size_t e = br < pe ? br + 1 : pe; if (br < pe && N[br].hit == DONT_KNOW) e = br;   /* a broken one still counts itself, an unknown one does not */
            while (ih < P.hit.size() && P.hit[ih] < at) ih++;
            while (ih < P.hit.size() && P.hit[ih] < e) s_out.push_back(L[P.hit[ih++]]);
            s_noted += (unsigned)(e - at); take(at, e); at = e; o = N[e - 1].next;
        }
    before = unknown; s_unknown += unknown;
    if (pre < nl || !now.empty()) { s_last.resize(pre); s_last.insert(s_last.end(), now.begin(), now.end()); }
}
static struct { unsigned n, nodes, most; double sum, max; } FL;
static int spawn_log(void) { static int v = -1; if (v < 0) v = env1("SPAWN_LOG"); return v; }
/* The other kind of search: the list [owner + 0x54] of nodes {?, object, ?, next}. */
static void find_list(uint32_t owner, uint32_t want)
{
    static Below* under = nullptr; if (!under) under = new Below();
    under->walk++; s_out.clear();
    const uint64_t t = __rdtsc(); unsigned n = 0; uint32_t d0 = 0, same = 0;
    for (uint32_t at = g32(owner + 0x54); at; at = g32(at + 0xC)) {
        const uint32_t o = g32(at + 4);
        if (o - at == d0) same++; else d0 = o - at;
        n++; if (belongs(*under, o, want)) s_out.push_back(o);
    }
    const double u = (double)(__rdtsc() - t) * us_per_tick();
    FL.n++; FL.nodes += n; FL.sum += u; if (n > FL.most) FL.most = n; if (u > FL.max) FL.max = u;
    if (spawn_log() && (u > 300 || FL.n <= 20)) fprintf(stderr, "[SPAWN] list search: owner %08X kind %d, %u nodes, %u found, %.0f us; object - node %d for %u\n", owner, (int8_t)vm_base[owner + 0xAB], n, (unsigned)s_out.size(), u, (int)d0, same);
}
/* Top of func_00217760(this r3, list r4 {data, count, ?, capacity}). r0 = 1: done. */
void func_00217760_fast(ppu_context* ctx)
{
    static int check = -1, inside = 0; static std::vector<uint32_t> keep;
    if (check < 0) { const char* e = getenv("ZONE_CHECK"); check = e ? atoi(e) : 0; }
    const uint32_t self = (uint32_t)ctx->gpr[3], list = (uint32_t)ctx->gpr[4], owner = g32(g32(self + 0x14) + 4);
    ctx->gpr[0] = 0;
    if (inside) return;
    stats();
    const bool all = vm_base[owner + 0xAB] == 2;   /* else only the objects made for `owner`, in a list of their own */
    if (!(zone_opt() & (all ? 1 : 64))) {
        if (!all) return;
        inside = 1; const uint64_t t = __rdtsc(); const uint64_t lr = ctx->lr;
        func_00217760(ctx); DRAIN_TRAMPOLINE(ctx);
        s_find_old.add((double)(__rdtsc() - t) * us_per_tick()); inside = 0;
        ctx->lr = lr; ctx->gpr[0] = 1; return;
    }
    const uint32_t base = g32(g32((uint32_t)ctx->gpr[2] - 0x7C98) - 0x7FD8);
    const uint64_t t = __rdtsc();
    if (all) { find_all(base, self); s_find.add((double)(__rdtsc() - t) * us_per_tick()); s_objs += (unsigned)s_last.size(); s_hits += (unsigned)s_out.size(); }
    else find_list(owner, self);
    const uint64_t lr = ctx->lr;
    static int check2 = -1; if (check2 < 0) { const char* e = getenv("LIST_CHECK"); check2 = e ? atoi(e) : 0; }
    int& left_to_check = all ? check : check2;
    if (left_to_check > 0) {
        left_to_check--;
        const uint32_t n0 = g32(list + 4); keep = s_out;
        inside = 1; func_00217760(ctx); DRAIN_TRAMPOLINE(ctx); inside = 0; s_checked++;
        const uint32_t n = g32(list + 4) - n0, d = g32(list); bool ok = n == keep.size();
        for (uint32_t i = 0; ok && i < n; i++) ok = g32(d + (n0 + i) * 4) == keep[i];
        if (!ok && ++s_bad <= 20) fprintf(stderr, "[ZONE] find differs: original %u objects, new %u\n", n, (unsigned)keep.size());
    } else {
        ctx->gpr[1] -= 0xD0;   /* the frame the original would have */
        for (uint32_t o : s_out) {
            const uint32_t n = g32(list + 4);
            if ((int32_t)g32(list + 0xC) < (int32_t)(n + 1)) {   /* grows exactly as the original's */
                ctx->gpr[3] = list; ctx->gpr[4] = (uint64_t)(int64_t)(int32_t)(n + 1);
                ctx->lr = PGM(0x0021796C); func_004822A0(ctx); DRAIN_TRAMPOLINE(ctx);
            }
            vm_write32(list + 4, n + 1); vm_write32(g32(list) + n * 4, o);
        }
        ctx->gpr[1] += 0xD0;
    }
    ctx->lr = lr; ctx->gpr[0] = 1;
}

/* timebase ticks of loader time left in this frame; INT64_MAX = no limit in force */
static int64_t left(ppu_context* ctx)
{
    const uint32_t ld = g32(g32((uint32_t)ctx->gpr[2] - 0x7EC4) - 0x7FE8);
    const int64_t end = (int64_t)((uint64_t)g32(ld + 8) << 32 | g32(ld + 12));
    return end ? end - (int64_t)ppu_timebase_now() : INT64_MAX;
}
/* func_0009D0D8 (the loader's turn of the frame), before each 3 us sleep while something is still being read: r0 = 1: stop
 * here, go on next frame. The original checks ~800 times until the frame's time is over; 4 of 5 of these waits see
 * nothing arrive and the rest end within 0.2 ms (trace of 2026-12-19: 368 frames of the plaza, 2.5 ms each). So: leave
 * after ZONE_POLL_US (80; 250 until 2026-12-21, that was ~0.9 ms of waiting per loading frame) without progress, 0 = original. cr3 "not equal" = no limit in force (loading screens): never. */
extern int g_load_ab;   /* main_heap.h */
void func_0009D0D8_pause(ppu_context* ctx)
{
    static int lim = -1; static int64_t call = 0, since = 0; static uint32_t seen[3];
    ctx->gpr[0] = 0;
    if (lim < 0) { const char* e = getenv("ZONE_POLL_US"); lim = e && *e ? atoi(e) : 80; }
    if (!lim || !(ctx->cr >> 12 & 2)) return;
    const uint32_t ld = (uint32_t)ctx->gpr[31], now3[3] = { g32(ld + 0x300), g32(ld + 0x308), g32(ld + 0x310) };
    const int64_t end = (int64_t)((uint64_t)g32(ld + 8) << 32 | g32(ld + 12)), now = (int64_t)ppu_timebase_now();
    static int64_t last = 0;   /* a check that took long did work: progress as well */
    if (end != call || memcmp(seen, now3, 12) || now - last > 2394) { call = end; since = now; memcpy(seen, now3, 12); }   /* 30 us at 79.8 MHz */
    last = now;
    if (now - since < (int64_t)(g_load_ab == 1 && g_lab_on && g_lab_arm == 1 ? 250 : lim) * 798 / 10) return;
    s_polls++; ctx->gpr[0] = 1;
}
/* The loader's turns, one per frame (top of func_0009D0D8). */
static unsigned s_turn;
static void zone_watchdog(ppu_context* ctx); static void block_log(void); static void tree_test(void); static void tree_watch(void);
/* ZONE_TIMES=<file>: every request in the loader's six lists ([loader + 0x300 + 8 i], next at +0x14), from the turn that
 * first sees it to the turn it is gone: "Q start_ms life_ms ms-in-each-list(6) ms-in-setting-1 kind"; and "T ms counts(6) setting" per turn. */
static void zone_times(ppu_context* ctx)
{
    static FILE* f = [] { const char* e = getenv("ZONE_TIMES"); return e && *e ? fopen(e, "w") : nullptr; }(); if (!f) return;
    struct Q { uint32_t a, kind; double t0, in[6], old; bool seen; }; static std::vector<Q> q; static double last = 0; static const uint64_t c0 = __rdtsc();
    const double t = (double)(__rdtsc() - c0) * us_per_tick() * 1e-3, dt = t - last; last = t; const bool old = g_lab_on && g_lab_arm == 1; const uint32_t ld = (uint32_t)ctx->gpr[3]; int n[6] = {};
    for (Q& x : q) x.seen = false;
    for (int i = 0; i < 6; i++) for (uint32_t a = g32(ld + 0x300 + i * 8); a && n[i] < 500; a = g32(a + 0x14)) {
        n[i]++; Q* h = nullptr; for (Q& x : q) if (x.a == a) h = &x;
        if (!h) { q.push_back({ a, g32(a), t, {}, 0, true }); continue; }
        if (h->seen) continue; h->seen = true; h->in[i] += dt; if (old) h->old += dt; }
    for (size_t k = 0; k < q.size(); ) { const Q& x = q[k]; if (x.seen) { k++; continue; }
        fprintf(f, "Q %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %X\n", x.t0, t - x.t0, x.in[0], x.in[1], x.in[2], x.in[3], x.in[4], x.in[5], x.old, x.kind); q[k] = q.back(); q.pop_back(); }
    if (n[0] | n[1] | n[2] | n[3] | n[4] | n[5]) fprintf(f, "T %.1f %.1f %d %d %d %d %d %d %d %d\n", t, dt, n[0], n[1], n[2], n[3], n[4], n[5], (int)old, (int)g_lab_on);
    static int k = 0; if (++k % 200 == 0) fflush(f);
}
/* LOAD_SCALE (default 1; 0 = the original 3.33 ms at any frame rate). The loader works until a deadline of 0.1 x 1/30 s; [toc - 0x7EDC] - 0x7FC8 holds
 * the 0.1 and only func_0009D0D8 reads it. That is 10 % of the console's frame but 30 % of one at 90 fps, and a frame that builds a zone's objects
 * always fills it (2026-12-21: 107 of 136 took 3-4 ms, 35 % of them > 2 ms over their neighbours). Here: 10 % of the frames as they are now, so the
 * loader gets the console's share of time at any and at a changing frame rate. Middle one of the last 9 frames: a hitch does not count, a lasting
 * change does within 5 frames. Never more than the original, never less than 0.5 ms (200 fps). LOAD_AB=2 with LIVE_AB: setting 1 = original. */
static double s_share = 1;   /* of the original limit, this turn */
/* Deleting, a zone's entry and the scripts that make characters each had a fixed time of their own on top of the loader's, so one frame
 * could hold all of them. Now they share what the loader may use: each gets what is left of it, but never less than a part that
 * still gets the work done. LOAD_AB=3 with LIVE_AB: setting 1 = fixed times, the original tree builder. */
static bool own_times(void) { return g_load_ab == 3 && g_lab_on && g_lab_arm == 1; }
static uint64_t s_turn_t0; static double s_turn_us; static bool s_in_turn;
static double share_us(void) { return s_share * 3333.3; }
static double turn_used(void) { return s_in_turn ? (double)(__rdtsc() - s_turn_t0) * us_per_tick() : s_turn_us; }
static double rest_us(double least) { const double f = share_us(), r = f - turn_used(); return r > f * least ? r : f * least; }
static void scale_limit(ppu_context* ctx)
{
    static const bool on = [] { const char* e = getenv("LOAD_SCALE"); return !(e && *e == '0'); }(); if (!on) return;
    static uint64_t last = 0; static double d[9]; static unsigned n = 0; const uint64_t c = __rdtsc();
    if (last) d[n++ % 9] = (double)(c - last) * us_per_tick() * 1e-3; last = c;
    double v = 33.333; if (n >= 9) { double t[9]; memcpy(t, d, sizeof t); std::nth_element(t, t + 4, t + 9); v = t[4]; }
    if (g_load_ab == 2 && g_lab_on && g_lab_arm == 1) v = 33.333;
    s_share = v >= 33.333 ? 1 : v <= 5 ? 0.15 : v / 33.333;
    const float f = 0.1f * (float)s_share; uint32_t u; memcpy(&u, &f, 4); const uint32_t at = g32((uint32_t)ctx->gpr[2] - 0x7EDC) - 0x7FC8; if (g32(at) != u) vm_write32(at, u);
    static double lo = 9, hi = 0, sum = 0; static unsigned k = 0; const double l = s_share * 3.3333; lo = l < lo ? l : lo; hi = l > hi ? l : hi; sum += l;
    if (++k % 3000 == 0) { fprintf(stderr, "[ZONE] loader's limit over the last 3000 frames: %.2f ms (%.2f to %.2f)\n", sum / 3000, lo, hi); lo = 9; hi = sum = 0; }
}
void func_0009D0D8_fast(ppu_context* ctx) { if (s_in_turn) { ctx->gpr[0] = 0; return; } s_turn++; zone_survey(); block_log(); tree_watch(); tree_test(); zone_times(ctx); scale_limit(ctx); ctx->gpr[0] = 0; zone_watchdog(ctx);
    const uint64_t lr = ctx->lr; s_in_turn = true; s_turn_t0 = __rdtsc(); func_0009D0D8(ctx); DRAIN_TRAMPOLINE(ctx); s_turn_us = (double)(__rdtsc() - s_turn_t0) * us_per_tick(); s_in_turn = false; ctx->lr = lr; ctx->gpr[0] = 1; }
/* ---- deleting -----------------------------------------------------------------------------------------------------
 * Bit 2 spread a zone's deletion over 3..5 frames, and those were still the slow frames of a walk through the city
 * (2026-12-19: 20 of 45, 16..28 ms where the others take 10):
 * 256  The loader's time was made for frames of 33 ms: 3.3 ms, a third of a frame here. Deleting gets DEL_US of a frame
 *      and ends the loader's turn. A zone then takes ~10 frames = 0.1 s, as long as on the console.
 * 128  Every zone has a search tree of its objects ([zone + 0xF0]). An object that goes marks it, and the next search
 *      (several per frame, func_002524D0) built it again from those left, 1..5 ms, in each of these frames. The original
 *      deleted the zone in one go and never saw it half empty. Here a tree whose zone is being deleted is emptied and
 *      stays empty until func_002507A0 takes it out of the list at the end. */
static double del_us(void) { const double u = share_us() * 0.72; return own_times() || u > 800 ? 800 : u; }
static uint32_t s_tree_hold;
static bool tlog(void) { static const bool on = env1("BLOCK_LOG"); return on; }
static double tnow(void) { static uint64_t t0 = __rdtsc(); return (double)(__rdtsc() - t0) * us_per_tick() * 1e-6; }
static int going(uint32_t c) { for (int i = 0; i < s_ngoing; i++) if (s_going[i] == c) return i; return -1; }
static void drop_going(int i) { --s_ngoing; s_going[i] = s_going[s_ngoing]; s_going_t[i] = s_going_t[s_ngoing]; }
static unsigned s_zlog;   /* rare zone events logged (first 300) */
#define ZLOG(...) do { if (s_zlog < 300) { s_zlog++; fprintf(stderr, __VA_ARGS__); } } while (0)
/* func_000A5C58(zone r28), after each deleted object while more are left. r0 = 1: leave, go on next frame. */
void func_000A5C58_pause(ppu_context* ctx)
{
    const int opt = zone_opt(); ctx->gpr[0] = 0;
    const int64_t l = left(ctx);
    if (!(opt & 2) || l == INT64_MAX) return;
    const uint64_t t = __rdtsc();
    if (s_dturn != s_turn) { s_dturn = s_turn; s_dt0 = s_dlast = t; s_dframes++; }   /* the first object is not counted */
    const double one = (double)(t - s_dlast) * us_per_tick(); s_dlast = t; if (one > s_dmax) s_dmax = one;
    if (l > 0 && !((opt & 256) && (double)(t - s_dt0) * us_per_tick() > del_us())) return;
    if (opt & 256) {   /* the turn is over for the rest of the loader too */
        const uint32_t ld = g32(g32((uint32_t)ctx->gpr[2] - 0x7EC4) - 0x7FE8); const uint64_t now = ppu_timebase_now();
        vm_write32(ld + 8, (uint32_t)(now >> 32)); vm_write32(ld + 12, (uint32_t)now);
    }
    const uint32_t c = g32((uint32_t)ctx->gpr[28] + 0xF0);
    static const int room = [] { const char* e = getenv("GOING_ROOM"); const int n = e && *e ? atoi(e) : GOING_MAX; return n < 0 ? 0 : n > GOING_MAX ? GOING_MAX : n; }();   /* test: 16 = as before */
    if ((opt & 128) && c && going(c) < 0 && s_ngoing >= room) { if (s_going_full++ < 20) fprintf(stderr, "[TREE] no place left to remember tree %08X (%d being deleted)\n", c, s_ngoing); }
    else if ((opt & 128) && c && going(c) < 0) { s_going_t[s_ngoing] = __rdtsc(); s_going[s_ngoing++] = c; if (s_ngoing > s_going_top) { s_going_top = s_ngoing; if (tlog()) fprintf(stderr, "[TREE] most at once: %d\n", s_ngoing); } if (tlog()) fprintf(stderr, "[TREE] %.2f held: tree %08X, zone %08X state %02X, %u objects left\n", tnow(), c, (uint32_t)ctx->gpr[28], vm_base[(uint32_t)ctx->gpr[28] + 0xA8], g32(c + 0x78)); }
    s_cuts++; ctx->gpr[0] = 1;
}
/* func_002520E0(tree r23), its mark and content cleared, before it is built again. r0 = 1: leave it empty. */
void func_002520E0_pause(ppu_context* ctx)
{
    ctx->gpr[0] = 0;
    if (s_tree_hold && (uint32_t)ctx->gpr[23] == s_tree_hold) { ctx->gpr[0] = 1; return; }   /* test */
    if (!s_ngoing) return;
    const int i = going((uint32_t)ctx->gpr[23]); if (i < 0) return;
    /* 2026-12-20 sewer: a tree whose zone never reached func_002507A0 (freed another way) stayed on the list, and a new
     * zone whose tree got the same memory was kept empty for good: its objects were never found, never drawn. A zone's
     * deletion takes ~0.1 s; past 1.5 s the tree is no longer kept. Live: bit 128 off = never kept. */
    const double age = (double)(__rdtsc() - s_going_t[i]) * us_per_tick();
    if (!(zone_opt() & 128) || age > 1.5e6) {
        if (zone_opt() & 128) ZLOG("[ZONE] search tree %08X kept empty for %.1f s: its zone never finished deleting; released\n", s_going[i], age * 1e-6);
        drop_going(i); return; }
    if (tlog()) { static uint32_t lt; if (lt != s_going[i] || age > 5e5) fprintf(stderr, "[TREE] %.2f left empty: tree %08X, %u objects, %.2f s\n", tnow(), s_going[i], g32(s_going[i] + 0x78), age * 1e-6); lt = s_going[i]; }
    s_kept++; ctx->gpr[0] = 1;
}
/* Top of func_002507A0(manager, tree r4): the tree leaves the list. */
void func_002507A0_fast(ppu_context* ctx)
{
    ctx->gpr[0] = 0;
    const int i = s_ngoing ? going((uint32_t)ctx->gpr[4]) : -1;
    if (tlog() && i >= 0) fprintf(stderr, "[TREE] %.2f let go: tree %08X, %u objects, from %08X\n", tnow(), s_going[i], g32(s_going[i] + 0x78), (uint32_t)ctx->lr);
    if (i >= 0) drop_going(i);
}
/* func_000A6290, every object built, before the zone enters the world. r0 = 1: next frame. */
void func_000A6290_pause(ppu_context* ctx)
{
    static int row = 0;
    ctx->gpr[0] = 0;
    /* 79.8 MHz: 1.3 of the 3.33 ms, scaled along with the limit. Not more than 8 times in a row, whatever else the loader is doing. */
    if (!(zone_opt() & 4) || (left(ctx) > (int64_t)(103740 * s_share) && !entry_waiting()) || left(ctx) == INT64_MAX || row >= (entry_waiting() ? 400 : 8)) { row = 0; return; }
    row++; s_waits++; ctx->gpr[0] = 1;
}

/* ---- entry: func_000A5F68 in parts ------------------------------------------------------------------------------
 * The original, in one go: (a) every object of the zone into two lookup lists, (b) every object's "switch on" (virtual
 * 0x10: class lists, active), (c) every object's messages and "set up" (virtual 0x1C), (d) links between objects, zone
 * state 0x13, then the work that the objects queued meanwhile. Here the same calls in the same order, with the rest of
 * the frame in between, in parts of PART_US: a + b.. | c.. | links of d | rest of d. Waiting, the zone stays in state 0x11, for which the loader
 * (func_000A84F8) has nothing to do; our call there goes on with it.
 *   - The queue belongs to a scope (func_0006C040 .. func_0006D280) that lived on the stack. Ours is in guest memory of
 *     its own and is taken out of force between the parts, so that the rest of the game queues as if it were not there.
 *   - An object deleted while it waits for (c) is left out (func_0016EFF0: every object leaves its lists there).
 *   - An object that waits for (c) is not updated yet (zone_vwatch): in the original none
 *     is updated between (b) and (c).
 *   - Anything else that moves the zone to another state first gets the rest done.
 *   - Start scripts (ZONE_OPT bit 512). (c) runs the script of an object that has one ([[o + 0x14] + 0x28]): it puts the
 *     object into its starting state, above all it hides what is not to be seen yet. In the original nothing runs between
 *     (b) and (c). Here the frames in between did: explosions that are only to wait hidden in the world (class 728568, all
 *     1374 of a big zone have such a script) went off as soon as they were on, and one of them took a gas station's shop
 *     with it before the collapsed shop had been put away, so both were gone (2026-12-24, "building behind the wall drawn
 *     wrong"). So a tree of objects (an object without parent and all below it) with any script in it is switched on and set
 *     up as a whole, tree after tree, never with a frame in between; only trees without scripts still wait between the two.
 *   - No limit in force (loading screens) or a first zone (type 1, 3): the original.
 * ZONE_STRESS=1: one object per frame in (c), to make trouble from waiting objects show. */
enum { SCOPE = 0xDFFFF000u };   /* the last page of the guest stack region; stacks are taken from its other end */
static double s_part_us = 1000;   /* a frame on the street has ~2 ms to spare; 2500 gave as many slow frames as one go */
static struct { uint32_t zone; int at; int64_t frame; std::vector<uint32_t> obj; size_t on, i; bool busy; unsigned frames; uint64_t last;
                size_t plain; std::vector<size_t> ends; size_t tree; } E;   /* obj: 0 = done or gone; on, i: how far b, c are; first the plain ones, then the trees with scripts, each up to ends[] */
static struct { unsigned n, whole, gone, forced, skip, frames, fmax; double ab, c, d, one, one_on, abmax, dmax, part; unsigned objs, trees, treeobjs, treebig, events; double t, tmax; } ES;
extern "C" void ps3_indirect_call(ppu_context* ctx);
extern "C" { int g_zone_watch = 0; bool zone_vwatch(ppu_context* ctx); }
static bool entry_waiting(void) { return E.zone != 0; }
static inline int64_t frame_id(ppu_context* ctx)
{
    return left(ctx) == INT64_MAX ? 0 : (int64_t)s_turn;
}
static inline double us_since(uint64_t t) { return (double)(__rdtsc() - t) * us_per_tick(); }
#define G(fn, ret) do { ctx->lr = (ret); fn(ctx); DRAIN_TRAMPOLINE(ctx); } while (0)
static void vcall(ppu_context* ctx, uint32_t o, uint32_t slot, uint32_t lr)
{
    const uint32_t opd = g32(g32(o) + slot); const uint64_t toc = ctx->gpr[2];
    ctx->gpr[3] = o; ctx->lr = lr; ctx->ctr = g32(opd); ctx->gpr[2] = g32(opd + 4);
    ps3_indirect_call(ctx); DRAIN_TRAMPOLINE(ctx); ctx->gpr[2] = toc;
}
/* the list of open queue scopes: [[toc - 0x7F1C] - 0x8000] + 4 */
static inline uint32_t scope_top(ppu_context* ctx) { return g32(g32((uint32_t)ctx->gpr[2] - 0x7F1C) - 0x8000) + 4; }
static void scope_in(ppu_context* ctx) { const uint32_t t = scope_top(ctx); vm_write32(SCOPE + 0x10 + 8, g32(t)); vm_write32(t, SCOPE + 0x10); }
static void scope_out(ppu_context* ctx) { const uint32_t t = scope_top(ctx); if (g32(t) == SCOPE + 0x10) vm_write32(t, g32(SCOPE + 0x10 + 8)); }

static bool stress(void) { static int v = -1; if (v < 0) v = env1("ZONE_STRESS"); return v != 0; }
static bool has_script(uint32_t o) { const uint32_t p = g32(o + 0x14), s = p ? g32(p + 0x28) : 0; return s && g32(s + 4); }
static uint32_t tree_of(uint32_t o) { for (int i = 0; i < 64; i++) { const uint32_t up = g32(o + 0x1C); if (!up) break; o = up; } return o; }
/* The objects of trees with a script go to the end of the list, tree by tree; else the order stays. */
static void entry_trees(void)
{
    const size_t n = E.obj.size(); std::vector<uint32_t> top(n), with;
    for (size_t i = 0; i < n; i++) { const uint32_t o = E.obj[i]; top[i] = o ? tree_of(o) : 0; if (o && has_script(o)) with.push_back(top[i]); }
    std::sort(with.begin(), with.end()); with.erase(std::unique(with.begin(), with.end()), with.end());
    if (with.empty()) return;
    std::vector<int> num(with.size(), -1); std::vector<std::vector<uint32_t>> t; std::vector<uint32_t> out; out.reserve(n);
    for (size_t i = 0; i < n; i++) {
        const auto w = std::lower_bound(with.begin(), with.end(), top[i]);
        if (!top[i] || w == with.end() || *w != top[i]) { out.push_back(E.obj[i]); continue; }
        int& k = num[w - with.begin()]; if (k < 0) { k = (int)t.size(); t.emplace_back(); }
        t[k].push_back(E.obj[i]);
    }
    E.plain = out.size();
    for (auto& v : t) { out.insert(out.end(), v.begin(), v.end()); E.ends.push_back(out.size()); if (v.size() > ES.treebig) ES.treebig = (unsigned)v.size(); }
    ES.trees += (unsigned)t.size(); ES.treeobjs += (unsigned)(n - E.plain);
    E.obj.swap(out);
}
/* (a), and the list of objects for (b) and (c) */
static void entry_lists(ppu_context* ctx, uint32_t z)
{
    const uint32_t sp = (uint32_t)ctx->gpr[1], g = g32((uint32_t)ctx->gpr[2] - 0x7EC4), it = sp + 0xA0;
    vm_write32(sp + 0x74, g32(g - 0x8000));
    ctx->gpr[3] = it; ctx->gpr[4] = z; ctx->gpr[5] = sp + 0x74; ctx->gpr[6] = 0; G(func_00197E60, PGM(0x000A5FF4));
    for (;;) {
        ctx->gpr[3] = it; ctx->gpr[4] = sp + 0x70; G(func_00197E98, PGM(0x000A6004));
        if (!(ctx->gpr[3] & 0xFF)) break;
        const uint32_t o = g32(sp + 0x70); if (!o) continue;
        const uint32_t t = g32(o); if (t <= 0x164 || t > 0x227) continue;
        ctx->gpr[3] = o; G(func_0016E320, PGM(0x000A603C));
    }
    const uint32_t list = z + 0x78; const int32_t n = (int32_t)g32(list + 4);
    if (n > 0x13) vm_write8(g32(g - 0x7FB0) + 0x38, 1);
    E.obj.clear(); E.on = E.i = E.tree = 0; E.ends.clear();
    for (int32_t i = 0; i < n; i++) E.obj.push_back(g32(g32(list) + i * 4));
    E.plain = E.obj.size();
    if (zone_opt() & 512 && !(g_load_ab == 4 && g_lab_on && g_lab_arm == 1)) entry_trees();   /* LOAD_AB=4 with LIVE_AB: setting 1 = without */
}
/* (b) up to object "to", true = all done */
static bool entry_on(ppu_context* ctx, uint64_t t0, bool all, size_t to)
{
    while (E.on < to) {
        const uint32_t o = E.obj[E.on++];
        if (!o || vm_base[o + 0x5A]) continue;
        const uint64_t t = __rdtsc();
        vcall(ctx, o, 0x10, PGM(0x000A6004));
        const double u = us_since(t); if (u > ES.one_on) ES.one_on = u;
        if (!all && E.on < to && (stress() || us_since(t0) > s_part_us)) return false;
    }
    return true;
}
/* (c) up to object "to", true = all done */
static bool entry_setup(ppu_context* ctx, uint64_t t0, bool all, size_t to)
{
    while (E.i < to) {
        const uint32_t o = E.obj[E.i];
        if (!o || vm_base[o + 0x5A]) { E.i++; ES.gone++; continue; }
        const uint64_t t = __rdtsc();
        ctx->gpr[3] = o; G(func_0016E628, PGM(0x000A6100));
        if (E.obj[E.i] == o) vcall(ctx, o, 0x1C, PGM(0x000A6100));
        E.obj[E.i++] = 0;
        const double u = us_since(t); if (u > ES.one) ES.one = u;
        if (!all && E.i < to && (stress() || us_since(t0) > s_part_us)) return false;
    }
    return true;
}
/* (b) and (c) of the trees with scripts, true = all done. Between (b) and (c) of the plain ones: a script finds those switched on,
 * and their own set-up finds everything switched on, as in the original. */
static bool entry_scripted(ppu_context* ctx, uint64_t t0, bool all)
{
    while (E.tree < E.ends.size()) {
        const uint64_t t = __rdtsc(); const size_t to = E.ends[E.tree++];
        const size_t from = E.on, plain = E.i;
        static const bool log = env1("ZONE_STATS") != 0; const std::vector<uint32_t> objs = log ? std::vector<uint32_t>(E.obj.begin() + from, E.obj.begin() + to) : std::vector<uint32_t>(); const uint32_t top = log && E.obj[from] ? tree_of(E.obj[from]) : 0;
        entry_on(ctx, t0, true, to); const double a = us_since(t); E.i = from; entry_setup(ctx, t0, true, to); E.i = plain;
        const double u = us_since(t); ES.t += u; if (u > ES.tmax) ES.tmax = u;
        if (top && u > 700) {
            std::vector<uint32_t> c; unsigned scr = 0;   /* c: which child of the top each object is below */
            for (uint32_t o : objs) { if (!o) continue; scr += has_script(o); uint32_t k = o; while (g32(k + 0x1C) && g32(k + 0x1C) != top) k = g32(k + 0x1C); c.push_back(k); }
            std::sort(c.begin(), c.end()); unsigned kids = 0, big = 0, run = 0; for (size_t q = 0; q < c.size(); q++) { run = q && c[q] == c[q - 1] ? run + 1 : 1; kids += run == 1; if (run > big) big = run; }
            ZLOG("[ZONE] tree %08X (class %X, proto %X, own script %d) of zone %08X: %zu objects, %u with scripts, %u children, largest %u; on %.0f us, set up %.0f us\n",
                top, g32(top), g32(g32(top + 0x14) + 0xC), has_script(top), E.zone, to - from, scr, kids, big, a, u - a);
        }
        if (!all && E.tree < E.ends.size() && (stress() || us_since(t0) > s_part_us)) return false;
    }
    return true;
}
/* (d) */
static void entry_links(ppu_context* ctx, uint32_t z)
{
    const uint32_t links = z + 0x88;
    ctx->gpr[3] = z + 0x78; G(func_00482150, PGM(0x000A6140));
    for (uint32_t i = 0; (int32_t)i < (int32_t)g32(links + 4); i++) {
        const uint32_t e = g32(links) + i * 8, a = g32(e + 4), b = g32(e);
        if (!a || !b) continue;
        ctx->gpr[3] = a; ctx->gpr[4] = b; G(func_002180E8, PGM(0x000A6190));
    }
    ctx->gpr[3] = links; G(func_004828E8, PGM(0x000A61AC));
}
extern "C" { volatile int g_tree_fix = 1; }
static unsigned s_joined_late;   /* zones whose tree would have stayed unbuilt */
static void entry_end(ppu_context* ctx, uint32_t z)
{
    const uint32_t g = g32((uint32_t)ctx->gpr[2] - 0x7EC4);
    ctx->gpr[4] = g32(z + 0xF0); ctx->gpr[3] = g32(g - 0x7F98); G(func_002501D0, PGM(0x000A61BC));
    /* The zone's search tree joins the list of trees. Its objects marked it "build me" in (b), and set the list's own mark
     * [manager + 8]; in the original nothing happens in between. Here a search between the parts has already cleared the
     * list's mark, with this tree not in the list yet: it stayed unbuilt, the whole block loaded but invisible, until any
     * object anywhere came or went (2026-12-22, cars in mid-air). So the list is marked again. MEMCMD treefix 0 = as before. */
    { const uint32_t tree = g32(z + 0xF0), M = g32(g - 0x7F98); if (tree && vm_base[tree + 0x94] && !vm_base[M + 8]) { s_joined_late++; static const bool off = [] { const char* e = getenv("TREE_FIX"); return e && *e == '0'; }(); if (g_tree_fix && !off) vm_base[M + 8] = 1; } }
    ctx->gpr[3] = z; ctx->gpr[4] = 0x13; G(func_000A5520, PGM(0x000A61CC));
    for (uint32_t e = g32(SCOPE + 0x10), k = 0; e && k < 4096; e = g32(e + 0x18), k++) ES.events++;
    ctx->gpr[3] = SCOPE; G(func_0006C988, PGM(0x000A61D4));
    ctx->gpr[3] = SCOPE; G(func_0006D280, PGM(0x000A61E0));
}
/* Which objects may be waiting: one bit per address, 0 = surely not. zone_vwatch is asked for every object that the game
 * updates; looking through the ~300 waiting ones each time cost 2.7 ms in every frame with a waiting zone (2026-12-19).
 * Set when a wait begins; objects only ever leave the list, so a bit too many is the worst that happens. */
static uint64_t s_wbits[512];
static inline uint32_t wbit(uint32_t o) { return (o * 2654435761u) >> 17; }
static void wait_bits(void)
{
    memset(s_wbits, 0, sizeof s_wbits);
    for (size_t i = 0; i < E.obj.size(); i++) if (E.obj[i]) { const uint32_t b = wbit(E.obj[i]); s_wbits[b >> 6] |= 1ull << (b & 63); }
}
/* One frame's part of it, or (all) the rest. */
static void entry_go(ppu_context* ctx, bool all)
{
    const uint64_t t0 = __rdtsc(), lr = ctx->lr; const uint32_t z = E.zone;
    s_part_us = own_times() ? 1000 : rest_us(0.4);
    E.busy = true; g_zone_watch = 0; E.frame = frame_id(ctx); E.frames++;
    ctx->gpr[1] -= 0x110; vm_write64(ctx->gpr[1], ctx->gpr[1] + 0x110);
    scope_in(ctx);
    bool done = false, more = true; double t = 0;
    /* the next piece starts in the same frame only if this one left most of the part unused */
    while (more && !done) {
        const int at = E.at; bool end = true;
        if (at == 0)      entry_lists(ctx, z);
        else if (at == 1) end = entry_on(ctx, t0, all, E.plain);
        else if (at == 2) end = entry_scripted(ctx, t0, all);
        else if (at == 3) end = entry_setup(ctx, t0, all, E.plain);
        else if (at == 4) entry_links(ctx, z);
        else { entry_end(ctx, z); done = true; }
        const double u = us_since(t0), d = u - t; t = u;
        if (at != 2) (at < 2 ? ES.ab : at == 3 ? ES.c : ES.d) += d;
        if (at < 2) { if (d > ES.abmax) ES.abmax = d; } else if (at > 3 && d > ES.dmax) ES.dmax = d;
        if (end) E.at = at + 1;
        more = all || (end && t < s_part_us * 0.4 && !stress());
    }
    if (t > ES.part && !all) ES.part = t;
    if (!done) scope_out(ctx);
    ctx->gpr[1] += 0x110; ctx->lr = lr; E.busy = false; E.last = __rdtsc();
    if (done) {
        ES.n++; ES.whole += E.frames == 1; ES.frames += E.frames; if (E.frames > ES.fmax) ES.fmax = E.frames; ES.objs += (unsigned)E.obj.size();
        if (E.frames > 30) ZLOG("[ZONE] entry of zone %08X took %u frames\n", z, E.frames);
        E.zone = 0; E.obj.clear();
    } else { wait_bits(); g_zone_watch = 1; }
}
/* Top of func_000A5F68(zone). r0 = 1: done or begun. */
void func_000A5F68_fast(ppu_context* ctx)
{
    const uint32_t z = (uint32_t)ctx->gpr[3]; const int type = (int8_t)vm_base[z + 0xAB];
    ctx->gpr[0] = 0;
    if (E.zone || !(zone_opt() & 8) || type == 1 || type == 3 || left(ctx) == INT64_MAX || g32(scope_top(ctx))) return;
    vm_write32(SCOPE, SCOPE + 0x10); vm_write32(SCOPE + 4, 1); vm_write32(SCOPE + 0x10, 0); vm_write32(SCOPE + 0x14, 0);
    E.zone = z; E.at = 0; E.frames = 0; E.obj.clear(); E.on = E.i = E.tree = E.plain = 0; E.ends.clear();
    entry_go(ctx, false);
    ctx->gpr[0] = 1;
}
/* func_000A84F8, the loader's turn for a zone in a state without work. Keeps every register. */
void func_000A84F8_pause(ppu_context* ctx)
{
    if (!E.zone || E.busy) return;
    const uint32_t z = (uint32_t)ctx->gpr[29];
    if (z != E.zone || vm_base[z + 0xA8] != 0x11) return;
    bool all = left(ctx) == INT64_MAX;
    if (!all && E.frame == frame_id(ctx)) {   /* the first load of a session draws no frames: do not wait for one */
        if (us_since(E.last) < 60000) return;
        all = true;
    }
    const ppu_context keep = *ctx; entry_go(ctx, all);
    for (int i = 0; i < 13; i++) ctx->gpr[i] = keep.gpr[i];
    ctx->cr = keep.cr; ctx->lr = keep.lr; ctx->ctr = keep.ctr; ctx->xer = keep.xer;
}
/* Top of func_000A5520(zone, state): somebody else moves the waiting zone. */
void func_000A5520_fast(ppu_context* ctx)
{
    if (E.zone && !E.busy && (uint32_t)ctx->gpr[3] == E.zone && (uint32_t)ctx->gpr[4] != 0x11) {
        const uint64_t a = ctx->gpr[3], b = ctx->gpr[4]; ES.forced++;
        fprintf(stderr, "[ZONE] entry: state %u asked for while waiting, finishing\n", (unsigned)b);
        entry_go(ctx, true); ctx->gpr[3] = a; ctx->gpr[4] = b;
    }
    ctx->gpr[0] = 0;
}
/* creations that func_00248BF0 put off (see "spawns") */
struct Later { uint32_t who; uint8_t pos[16]; };
static std::vector<Later> Q;
/* Top of func_0016EFF0(object): it leaves its lists, it is being deleted. */
void func_0016EFF0_fast(ppu_context* ctx)
{
    if (E.zone) { const uint32_t o = (uint32_t)ctx->gpr[3]; for (size_t i = 0; i < E.obj.size(); i++) if (E.obj[i] == o) E.obj[i] = 0; }
    if (!Q.empty()) { const uint32_t o = (uint32_t)ctx->gpr[3]; for (auto& q : Q) if (q.who == o) q.who = 0; }
    ctx->gpr[0] = 0;
}
/* From ps3_indirect_call, only while a zone waits. The update of all objects (func_00287058) calls small items that call
 * their object's virtual 0x8C, still with the loop's lr: for a waiting object answer 1 (updated) at once, true = do not call.
 * ZONE_WATCH=1 logs which other virtual functions of waiting objects the rest of the frame calls. */
static struct { uint32_t fn, lr; unsigned n; } W[512]; static int WN;
bool zone_vwatch(ppu_context* ctx)
{
    static const bool log = env1("ZONE_WATCH") != 0;
    const uint32_t lr = (uint32_t)ctx->lr, fn = (uint32_t)ctx->ctr; const bool upd = lr == PGM(0x00287530u);
    if ((!upd && !log) || ctx->thread_id != 1 || !E.zone || E.busy) return false;
    const uint32_t o = (uint32_t)ctx->gpr[3], wb = wbit(o); bool in = false;
    if (!(s_wbits[wb >> 6] >> (wb & 63) & 1)) return false;
    for (size_t i = 0; i < E.obj.size() && !in; i++) in = E.obj[i] == o;
    if (!in || !o) return false;
    if (upd && g32(g32(g32(o) + 0x8C)) == fn) { ES.skip++; ctx->gpr[3] = 1; return true; }
    if (!log) return false;
    for (int i = 0; i < WN; i++) if (W[i].fn == fn && W[i].lr == lr) { W[i].n++; return false; }
    if (WN < 512) { W[WN].fn = fn; W[WN].lr = lr; W[WN++].n = 1;
        fprintf(stderr, "[ZONE] waiting object %08X (vtable %08X): call of %08X from %08X\n", o, g32(o), fn, lr); }
    return false;
}
static void entry_stats(void)
{
    if (ES.n) fprintf(stderr, "[ZONE] entry: %u zones in parts (%u in one frame), %.1f frames each (max %u), %.0f objects; us per zone: on %.0f (max %.0f), set up %.0f (one object max %.0f), end %.0f (max %.0f), longest part %.0f, one switch-on %.0f; gone %u, forced %u, updates left out %u, watched calls %d\n",
        ES.n, ES.whole, (double)ES.frames / ES.n, ES.fmax, (double)ES.objs / ES.n, ES.ab / ES.n, ES.abmax, ES.c / ES.n, ES.one, ES.d / ES.n, ES.dmax, ES.part, ES.one_on, ES.gone, ES.forced, ES.skip, WN);
    if (ES.trees) fprintf(stderr, "[ZONE] entry, trees with start scripts: %.0f per zone, %.0f objects (largest tree %u); %.0f us per zone, longest tree %.0f us; %u events queued until the end\n",
        (double)ES.trees / ES.n, (double)ES.treeobjs / ES.n, ES.treebig, ES.t / ES.n, ES.tmax, ES.events);
}

/* ---- spawns: objects that the game makes in play ------------------------------------------------------------------
 * Street bench after the entry split: 21 of the 36 spikes left, +5..12 ms each.
 *  16  func_00098090 starts the game script 0x2A9, which makes a group of characters: 7..12 ms in one go. A script runs
 *      on a thread of the game's own script machine (func_000DF220 is its instruction loop) and may wait anywhere; one
 *      that wants to go on next frame sets its state to 2 (func_000E2958(thread, 2)) and the scheduler (func_000E3718,
 *      once per frame) resumes it. Here the same is done to such a thread between two of its instructions as soon as it
 *      has used SPAWN_US of this frame. The code around counts with waiting scripts: a group whose script lives is kept.
 *  32  func_00248BF0 (every 216 ticks: looks for places, 1.7 ms, then makes up to a handful of characters there, 1..2 ms
 *      each): the places are kept and the characters made one per frame, from the next frame on. The only arguments are
 *      the spawner and the place, the result is not used; a deleted spawner takes its waiting places with it.
 *  64  func_00217760's second half (find_list above). */
static const double SPAWN_US = 1000;
extern "C" { int g_spawn_on = 0; } double g_script_us = -1; unsigned g_script_pauses;   /* offline test (script_fuzz.h): pause after this long */
static struct Mark { uint32_t th, id, tick, held; uint64_t t0; unsigned frames; double us; } M[16]; static unsigned s_tick; static uint64_t s_mset;   /* bit (thread >> 4) & 63 of every marked one */
static struct { unsigned started, pauses, done, fmax, nofree, later, dropped, run, held; double part, one, ran; } PS;
static struct { uint32_t th; unsigned n; double us, max; } MK;   /* SPAWN_LOG: objects made by the marked script that runs */
static void unmark(Mark& m) { PS.done++; if (m.frames > PS.fmax) PS.fmax = m.frames; m.th = 0; g_spawn_on--; s_mset = 0; for (Mark& x : M) if (x.th) s_mset |= 1ull << (x.th >> 4 & 63); }
/* Once per frame, top of func_000E3718 (resumes the scripts that wait). */
void func_000E3718_fast(ppu_context* ctx)
{
    s_tick++; ctx->gpr[0] = 0;
    if (!g_spawn_on) return;
    for (Mark& m : M) if (m.th) { const uint32_t st = g32(m.th + 0x6C); if (g32(m.th + 0x78) != m.id || st == 0 || st == 5) unmark(m); }
}
/* func_000E3718, right before it resumes thread r3. A thread that stops during its walk goes to the end of the list it
 * walks and would go on in the same frame: r0 = 1 leaves a script that paused in this frame for the next one. */
void func_000E3718_pause(ppu_context* ctx)
{
    ctx->gpr[0] = 0;
    if (!g_spawn_on) return;
    const uint32_t th = (uint32_t)ctx->gpr[3];
    for (const Mark& m : M) if (m.th == th && m.held == s_tick && g32(th + 0x78) == m.id && g32(th + 0x6C) == 2) { PS.held++; ctx->gpr[0] = 1; return; }
}
/* func_00098090, right before it starts the script thread r3 (func_000E2F10). Keeps every register. */
void func_00098090_pause(ppu_context* ctx)
{
    if (!(zone_opt() & 16)) return;
    const uint32_t th = (uint32_t)ctx->gpr[3];
    for (Mark& m : M) if (m.th == th) unmark(m);
    for (Mark& m : M) if (!m.th) { m.th = th; s_mset |= 1ull << (th >> 4 & 63); m.id = g32(th + 0x78); m.tick = s_tick; m.held = ~0u; m.t0 = __rdtsc(); m.frames = 1; m.us = 0; g_spawn_on++; PS.started++; return; }
    PS.nofree++;
}
/* Top of func_000DF220(thread): a script goes on. Most of these scripts live for minutes and sleep in between; only the
 * time from here on is its own. */
void func_000DF220_fast(ppu_context* ctx)
{
    ctx->gpr[0] = 0;
    if (!g_spawn_on) return;
    const uint32_t th = (uint32_t)ctx->gpr[3];
    for (Mark& m : M) if (m.th == th) { m.t0 = __rdtsc(); if (m.tick != s_tick) { m.tick = s_tick; m.frames++; } return; }
}
/* func_000DF220, before each instruction of thread r26 (r24 the same), only while a script is marked. */
void func_000DF220_pause(ppu_context* ctx)
{
    { extern uint32_t g_script_trace, g_script_cnt[256]; if (g_script_trace) { g_script_cnt[vm_base[g32((uint32_t)ctx->gpr[26] + 0x10)]]++; return; } }
    const uint32_t th = (uint32_t)ctx->gpr[26]; if (!(s_mset >> (th >> 4 & 63) & 1)) return;
    for (Mark& m : M) {
        if (m.th != th) continue;
        if (g32(th + 0x78) != m.id || g32(th + 0x6C) != 1) return;
        const double u = us_since(m.t0);
        if (u < (g_script_us >= 0 ? g_script_us : own_times() ? SPAWN_US : rest_us(0.6))) return;
        g_script_pauses++;
        if (u > PS.part) PS.part = u;
        PS.pauses++; m.us += u; m.held = s_tick;
        if (spawn_log()) fprintf(stderr, "[SPAWN] script %08X pauses, frame %u, %.0f us; %u objects made so far, longest %.0f us\n", th, m.frames, u, MK.n, MK.max);
        ctx->gpr[3] = th; ctx->gpr[4] = 2; G(func_000E2958, PGM(0x000DF2A0));
        return;
    }
}
/* Top of func_00218F30(template), only to log. */
void func_00218F30_fast(ppu_context* ctx)
{
    static int inside = 0;
    ctx->gpr[0] = 0;
    if (!spawn_log() || inside || !g_spawn_on) return;
    const uint64_t t = __rdtsc(), lr = ctx->lr; const uint32_t tp = (uint32_t)ctx->gpr[3]; inside = 1;
    func_00218F30(ctx); DRAIN_TRAMPOLINE(ctx); inside = 0;
    const double u = us_since(t); MK.n++; MK.us += u; if (u > MK.max) MK.max = u;
    fprintf(stderr, "[SPAWN] tick %u: template %08X made in %.0f us, from %08X\n", s_tick, tp, u, (uint32_t)lr);
    ctx->lr = lr; ctx->gpr[0] = 1;
}
/* func_00248BF0 instead of func_00247668(spawner r3, place v2). */
void func_00248BF0_pause(ppu_context* ctx)
{
    if ((zone_opt() & 32) && Q.size() < 64) {
        Later q; q.who = (uint32_t)ctx->gpr[3]; memcpy(q.pos, &ctx->vr[2], 16); Q.push_back(q); PS.later++; ctx->gpr[3] = 0;
        return;
    }
    func_00247668(ctx); DRAIN_TRAMPOLINE(ctx);
}
/* Top of func_00248BF0(spawner), its turn in every frame: one waiting creation. r0 = 1: that was it for this frame. */
void func_00248BF0_fast(ppu_context* ctx)
{
    static unsigned tick = 0;
    ctx->gpr[0] = 0;
    if (Q.empty()) return;
    const uint32_t who = (uint32_t)ctx->gpr[3];
    for (size_t i = 0; i < Q.size(); ) {
        if (!Q[i].who) { PS.dropped++; Q.erase(Q.begin() + i); continue; }
        if (Q[i].who != who) { i++; continue; }
        if (tick == s_tick) { ctx->gpr[0] = 1; return; }   /* another spawner has had this frame */
        static int waited = 0;   /* a frame that already loaded its share: the character waits, 3 frames at most */
        if (!own_times() && turn_used() > share_us() * 0.8 && waited < 3) { waited++; ctx->gpr[0] = 1; return; }
        waited = 0; tick = s_tick;
        const Later q = Q[i]; Q.erase(Q.begin() + i);
        const uint64_t t = __rdtsc(), lr = ctx->lr;
        ctx->gpr[1] -= 0x110; vm_write64(ctx->gpr[1], ctx->gpr[1] + 0x110);
        ctx->gpr[3] = who; memcpy(&ctx->vr[2], q.pos, 16); G(func_00247668, PGM(0x00249074));
        ctx->gpr[1] += 0x110; ctx->lr = lr;
        const double u = us_since(t); PS.run++; PS.ran += u; if (u > PS.one) PS.one = u;
        if (spawn_log()) fprintf(stderr, "[SPAWN] tick %u: put-off creation by %08X, %.0f us, %u left\n", s_tick, who, u, (unsigned)Q.size());
        ctx->gpr[0] = 1; return;
    }
}
/* func_00249A30 (the spawner of parked cars and the like, a turn every 0.25 s), right after each try to make one (r3 = made): it went
 * on until it had all it wanted, 1..3 ms in one frame (9 of the 80 stutters of the train track profile of 2026-12-27). Now, once one is
 * made and 0.3 ms are used, r25 (how many it wants) is set to what it has, and its next turn is due in the next frame.
 * Not in a turn that fills everything anew (r18, after loading or a jump): there it may use places in view. */
extern "C" uint64_t g_car_turn_t0;   /* car_v233.h */
static struct { unsigned turns, made, cut; double us, max; uint64_t t0; } CP;
void func_00249A30_pause(ppu_context* ctx)
{
    static const bool on = !(getenv("CAR_SPREAD") && *getenv("CAR_SPREAD") == '0');
    const double u = us_since(g_car_turn_t0);
    if (CP.t0 != g_car_turn_t0) { CP.t0 = g_car_turn_t0; CP.turns++; }
    if (!(ctx->gpr[3] & 0xFF)) return;
    CP.made++; CP.us += u; if (u > CP.max) CP.max = u;
    const int32_t have = (int32_t)ctx->gpr[24] + 1, want = (int32_t)ctx->gpr[25];
    if (!on || u < 300 || (ctx->gpr[18] & 0xFF) || have >= want || (int32_t)ctx->gpr[29] >= (int32_t)g32((uint32_t)ctx->gpr[1] + 0x74)) return;
    vm_write32((uint32_t)ctx->gpr[23] + 0xA8, g32(g32((uint32_t)ctx->gpr[30] - 0x7FA0) + 4));   /* due now = next frame */
    ctx->gpr[25] = (uint64_t)(int64_t)have; CP.cut++;
}
static void spawn_stats(void)
{
    if (CP.turns) fprintf(stderr, "[ZONE] parked cars: %u turns, %u made, %.0f us into the turn on average (max %.0f), %u turns continued in the next frame\n", CP.turns, CP.made, CP.made ? CP.us / CP.made : 0, CP.max, CP.cut);
    fprintf(stderr, "[ZONE] spawns: %u scripts (%u over, %u not followed), %u pauses (%u held back), at most %u frames, longest part %.0f us; put off %u, made %u x %.0f us (max %.0f), dropped %u; list search %u x %.0f us (max %.0f), %u nodes (max %u)\n",
        PS.started, PS.done, PS.nofree, PS.pauses, PS.held, PS.fmax, PS.part, PS.later, PS.run, PS.run ? PS.ran / PS.run : 0, PS.one, PS.dropped,
        FL.n, FL.n ? FL.sum / FL.n : 0, FL.max, FL.n ? FL.nodes / FL.n : 0, FL.most);
}

/* Use count of a movie object (tools/zone_hooks.py puts these in). The game changes it with a plain read, add, write on the main
 * thread (a menu that lets go of its movie) and on the movie loader thread (which holds every movie it works on). Right after the
 * main thread marks a movie as closed and lets go of the lock, the loader takes the lock and adds its own hold while the main thread
 * takes its one away: if the add is lost, the count runs out early, the movie is freed while it is still in a list, and the loader
 * walks into freed memory (a player's crash on buying the first bolt upgrade, 2026-12-20). One indivisible add fixes it.
 * Test: MOV_REF=0 = the game's plain way, MOV_REF_DELAY=<us> = wait a random time up to this between the read and
 * the write (with 1: before the add); MOV_REF_SIDE=-1 / 1 = only when taking away / only when adding. */
extern "C" uint32_t ps3_movref(uint32_t ea, int d)
{
    static const int mode = getenv("MOV_REF") ? atoi(getenv("MOV_REF")) : 1;
    static const int us = getenv("MOV_REF_DELAY") ? atoi(getenv("MOV_REF_DELAY")) : 0;
    static const int side = getenv("MOV_REF_SIDE") ? atoi(getenv("MOV_REF_SIDE")) : 0;
    volatile long* p = (volatile long*)(vm_base + ea);
    const long o = *p;
    const int w = (us && (!side || side == d)) ? (int)(__rdtsc() / 64 % (unsigned)us) : 0;
    if (w) { LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); do { _mm_pause(); QueryPerformanceCounter(&b); } while ((b.QuadPart - a.QuadPart) * 1000000 < f.QuadPart * w); }
    if (!mode) {
        static volatile long nlog = 0;
        if (*p != o && InterlockedIncrement(&nlog) <= 400) fprintf(stderr, "[MOVREF] lost change: movie %08X count %u -> %u meanwhile, this thread writes %u\n", ea - 4, _byteswap_ulong(o), _byteswap_ulong(*p), _byteswap_ulong(o) + d);
        const uint32_t n = _byteswap_ulong((uint32_t)o) + d; *p = (long)_byteswap_ulong(n); return n;
    }
    for (long cur = o;;) {
        const uint32_t n = _byteswap_ulong((uint32_t)cur) + d;
        const long was = InterlockedCompareExchange(p, (long)_byteswap_ulong(n), cur);
        if (was == cur) return n;
        cur = was;
    }
}

/* ---- 2026-12-20 sewer: safety for a waiting entry the loader no longer visits ------------------------------------
 * Top of every loader turn (func_0009D0D8). A split entry normally goes on within a frame or two (func_000A84F8). If
 * nothing came back to it for 0.5 s: a zone still waiting (state 0x11) is finished here in one go, as the original
 * would have; one that has left that state (deleted, moved) is dropped. Keeps every register. Logged. */
static void zone_watchdog(ppu_context* ctx)
{
    if (!E.zone || E.busy || us_since(E.last) < 500000) return;
    const uint32_t z = E.zone; const unsigned st = vm_base[z + 0xA8];
    if (st == 0x11) {
        ZLOG("[ZONE] entry of zone %08X waited %.1f s without the loader: finishing it (part %d, %u frames)\n", z, us_since(E.last) * 1e-6, E.at, E.frames);
        const ppu_context keep = *ctx; entry_go(ctx, true);
        for (int i = 0; i < 13; i++) ctx->gpr[i] = keep.gpr[i];
        ctx->cr = keep.cr; ctx->lr = keep.lr; ctx->ctr = keep.ctr; ctx->xer = keep.xer;
    } else {
        ZLOG("[ZONE] entry of zone %08X dropped: the zone is in state %02X now (part %d)\n", z, st, E.at);
        E.zone = 0; E.obj.clear(); g_zone_watch = 0;
    }
}
/* MEMCMD "zstate" (cellPad.c): what the split loading holds right now */
static void zone_dump(void)
{
    fprintf(stderr, "[ZONE] state: opt %d, entry zone %08X (state %02X, part %d, %u frames, %.1f s since its last part), %d trees kept empty:",
        zone_opt(), E.zone, E.zone ? vm_base[E.zone + 0xA8] : 0, E.at, E.frames, E.zone ? us_since(E.last) * 1e-6 : 0.0, s_ngoing);
    for (int i = 0; i < s_ngoing; i++) fprintf(stderr, " %08X (%.1f s)", s_going[i], (double)(__rdtsc() - s_going_t[i]) * us_per_tick() * 1e-6);
    fprintf(stderr, "\n");
}
/* BLOCK_LOG=1 (test only): the 8 slots for city blocks in detail. Manager 0x8E4B60: mask of shown blocks (bit = block, 0 = lowest), +0x38 list of slots
 * {+0x18 state: 0 empty, 1 ?, 2 in the world, 3 loading, 4 loaded, +0x20 request, +0x24 distance, +0x28 block}, +0x100 blocks of 0x40 {x, y, ..}.
 * A line for every change, and one when a block among the 7 nearest to Cole comes into view after it was missing. */
static void block_log(void)
{
    static const bool on = env1("BLOCK_LOG"); if (!on) return;
    static uint64_t t0 = __rdtsc(); const double now = us_since(t0) * 1e-6;
    const uint32_t G = 0x8E4B60, B = g32(G + 0x100), n = g32(G + 0x104), L = g32(G + 0x38), ns = g32(G + 0x3C);
    if (!B || !L || n > 128 || ns < 8 || ns > 24) return;
    auto gf = [](uint32_t a) { uint32_t v = g32(a); float f; memcpy(&f, &v, 4); return f; };
    auto shown = [&](uint32_t b) { return g32(G + 12 - b / 32 * 4) >> (b & 31) & 1; };
    const float cx = gf(0x915430), cy = gf(0x915434), cz = gf(0x915438);
    static uint32_t was[24][2]; static double since[128]; static float sx, sy; static unsigned char miss[128];
    bool ch = false;
    for (int i = 0; i < (int)ns; i++) { const uint32_t s = g32(L + 4 * i), b = g32(s + 0x28), st = g32(s + 0x18) << 1 | (b < 128 && shown(b)); if (was[i][0] != b || was[i][1] != st) { was[i][0] = b; was[i][1] = st; ch = true; } }
    float d[128]; int ord[128]; for (uint32_t b = 0; b < n; b++) { d[b] = hypotf(gf(B + 64 * b) - cx, gf(B + 64 * b + 4) - cy); ord[b] = (int)b; }
    std::sort(ord, ord + n, [&](int a, int b) { return d[a] < d[b]; });
    if (ch) {
        fprintf(stderr, "[BLOCK] %.2f at %.0f %.0f %.0f:", now, cx, cy, cz);
        for (int i = 0; i < (int)ns; i++) { const uint32_t s = g32(L + 4 * i), b = g32(s + 0x28); fprintf(stderr, " %d%s%s/%.0f", (int)b, was[i][1] >> 1 == 2 ? "" : was[i][1] >> 1 == 3 ? "~" : was[i][1] >> 1 == 4 ? "+" : "?", was[i][1] & 1 ? "" : "!", b < n ? d[b] : -1.f); }
        fprintf(stderr, " | nearest"); for (int i = 0; i < (int)ns + 1 && i < (int)n; i++) fprintf(stderr, " %d", ord[i]); fprintf(stderr, "\n");
    }
    for (int i = 0; i < (int)n; i++) { const int b = ord[i]; const bool m = i < (int)ns - 1 && !shown(b);
        if (m && !miss[b]) { miss[b] = 1; since[b] = now; sx = cx; sy = cy; }
        else if (!m && miss[b]) { miss[b] = 0; fprintf(stderr, "[BLOCK] %.2f block %d %s after %.2f s (now %.0f away, rank %d)\n", now, b, shown(b) ? "shown" : "no longer near", now - since[b], d[b], i + 1); } }
}
/* MEMCMD "tree <n>" (test): -2 lists the search trees, n >= 0 keeps the n-th empty, -1 lets go. A tree: 3 parts of 0x1C, +0x70 ptr, +0x74 objects {ptr, count}, +0x94 "build me again", +0x98 next, +0x9C prev. */
extern "C" { volatile int g_tree_test = -1; }
static uint32_t tree_manager(void) { return g32(g32(PGM(0x78BFC0) - 0x7EC4) - 0x7F98); }
static void tree_test(void)
{
    static int was = -1; const int v = g_tree_test; const uint32_t M = tree_manager(); if (!M) return;
    if (v != was) {
        was = v; if (s_tree_hold) { vm_base[s_tree_hold + 0x94] = 1; vm_base[M + 8] = 1; s_tree_hold = 0; }
        int i = 0; for (uint32_t t = g32(M); t && i < 400; t = g32(t + 0x98), i++) {
            if (v == -2 || v == i) { fprintf(stderr, "[TREE] %d %08X objects %u, mark %d:", i, t, g32(t + 0x78), vm_base[t + 0x94]); for (int k = 0; k < 0x98; k += 4) fprintf(stderr, " %X", g32(t + k)); fprintf(stderr, "\n"); }
            if (v == i) { s_tree_hold = t; vm_base[t + 0x94] = 1; vm_base[M + 8] = 1; } }
    }
}
/* BLOCK_LOG: a tree with objects, without content and without the mark to build it again = objects that are never drawn */
static void tree_watch(void)
{
    static const bool on = env1("BLOCK_LOG"); if (!on) return;
    static struct { uint32_t t; uint64_t since; bool said; } H[32]; static uint64_t t0 = __rdtsc();
    const uint32_t M = tree_manager(); if (!M) return;
    bool seen[32] = {}; int g = 0;
    for (uint32_t t = g32(M); t && g < 1000; t = g32(t + 0x98), g++) {
        if (!g32(t + 0x78) || (vm_base[t + 0x94] && vm_base[M + 8]) || g32(t) || g32(t + 0x1C) || g32(t + 0x38) || g32(t + 0x54) || g32(t + 0x70)) continue;
        int f = -1, e = -1; for (int i = 0; i < 32; i++) { if (H[i].t == t) f = i; else if (!H[i].t && e < 0) e = i; }
        if (f < 0) { if (e < 0) continue; f = e; H[f].t = t; H[f].since = __rdtsc(); H[f].said = false; }
        seen[f] = true;
        if (!H[f].said && us_since(H[f].since) > 5e4) { H[f].said = true; fprintf(stderr, "[TREE] %.2f HOLE: tree %08X has %u objects and nothing to find them by, kept %d, own mark %d, list mark %d; joined late %u\n", tnow(), t, g32(t + 0x78), going(t), vm_base[t + 0x94], vm_base[M + 8], s_joined_late); }
    }
    for (int i = 0; i < 32; i++) if (H[i].t && !seen[i]) { if (H[i].said) fprintf(stderr, "[TREE] %.2f tree %08X all right again after %.2f s\n", tnow(), H[i].t, us_since(H[i].since) * 1e-6); H[i].t = 0; }
}
extern "C" void (*g_zone_dump)(void);
static struct ZoneDumpReg { ZoneDumpReg() { g_zone_dump = zone_dump; } } s_zone_dump_reg;
