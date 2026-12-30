/* local: the characters' animation command lists, built by helper threads (2026-12-19).
 *
 * func_00287058 runs a frame's task list on the main thread. ~34 of its ~1000 tasks are characters; each spends ~45 us in
 * func_003F6FB8, which turns the already evaluated blend tree into the command list of an SPU job (1.5 ms per frame), and
 * func_00401570, which queues the job. The task then says "not done" and is polled again until the SPU is finished.
 * Here those two calls go to helper threads; a poll says "not done" until the helper has queued the job. Everything with
 * side effects on the game (blend tree evaluation, func_00026970) stays on the main thread, in the old order.
 *
 * What two builds would share (checked offline, ppu_replay.cpp PPU_REPLAY_ITEMS + _HEAVY):
 *   the builder object (*9A2244, node memory behind it, the busy flag 9A2230)    every helper has its own copy
 *   the frame scratch allocator 7D0278: block kinds 2, 3 and B live only during a build   every helper has its own
 *                                       kind 4 is the job's data                          from the arena, under a lock
 *   the job queue (*9A2240)                                                               under a lock
 * The parameter block lies in func_000282C8's stack frame: copied, pointers into the frame moved.
 *
 * ANIM_PAR=<helpers> (0 = off, default 2: as fast as 3); in a LIVE_AB run opt: bit 2048 switches it. ANIM_PAR_STATS=1: numbers every 10 s.
 * Hooks: tools/zone_hooks.py (func_X_par calls in recompiled/). */
#include "ps3emu/region_addr.h"
#include "ppu_recomp.h"
#include "anim_par.h"
#include "../ps3recomp/include/ps3emu/ps3_lab.h"
#include <windows.h>
#include <intrin.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#pragma comment(lib, "synchronization.lib")

typedef void (*Fn)(ppu_context*);
extern "C" { extern uint8_t* vm_base; extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*); extern PPU_THREAD_LOCAL ppu_context* g_active_ctx; void ppu_register_function(uint64_t addr, Fn fn); }
static inline uint32_t g32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
static inline void p32(uint32_t a, uint32_t v) { v = _byteswap_ulong(v); memcpy(vm_base + a, &v, 4); }
static inline void run(Fn f, ppu_context* c) { f(c); while (g_trampoline_fn) { void (*t)(void*) = g_trampoline_fn; g_trampoline_fn = 0; t(c); } }

enum { MAXH = 6, SLOTS = 64, FRAME = 0x140, HID = 0x5AF0 };
enum { ST_FREE, ST_QUEUED, ST_RUN, ST_DONE };
/* guest memory of the helpers: nothing of the game lies here (thread stacks grow up from D0000000) */
static const uint32_t AREA = 0xDE000000u, H_SIZE = 0x100000u, SLOT_MEM = AREA + (MAXH + 1) * H_SIZE;
enum { O_STACK = 0x00000, O_STACK_TOP = 0x3FF00, O_TAB = 0x40000, O_PTR = 0x40040, O_FLAG = 0x40050, O_OBJ = 0x40100, O_NODES = 0x41000, O_K2 = 0x50000, K2_N = 4, K2_SZ = 0x10000, O_K3 = 0x90000, K3_SZ = 0x10000, O_KB = 0xA0000, KB_SZ = 0x40000 };
static const uint32_t OBJ_SZ = 0x140, NODE_SZ = 0xA00;

struct Helper { uint32_t base; unsigned gen, k2used; uint32_t kbused; bool k3used; unsigned jobs; uint64_t ticks; };
struct Slot { volatile LONG st; uint32_t handle; unsigned csr; ppu_context c; };
static Helper s_h[MAXH + 1];   /* the last one is the main thread's, for builds nobody has started yet when it asks */
static Slot s_s[SLOTS];
static uint8_t s_obj[OBJ_SZ], s_nodes[NODE_SZ]; static uint32_t s_obj_at, s_nodes_at, s_tab[8]; static volatile unsigned s_gen; static bool s_fresh;   /* the main thread's idle builder, copied once per frame */
extern "C" int ps3_spin_short(void);   /* rsx_d3d12_backend.c */
static volatile LONG s_wr, s_rd, s_sleep; static int s_q[256];
static volatile LONG s_pending;            /* builds that a helper may still be working on; only the main thread adds */
static int s_live;                         /* slots in use, main thread only */
static bool s_loop; static uint32_t s_kicked; static int s_n = -1;
static volatile LONG s_alock, s_qlock;
static struct { unsigned frames, sent, inl, full; uint64_t wait; } s_st;
PPU_THREAD_LOCAL uint32_t g_anim_tab;      /* a helper's own pointer table for toc - 7960 */
bool (*g_anim_hook)(ppu_context*); uint32_t (*g_anim_k4)(uint32_t handle, unsigned n, uint32_t size);   /* ppu_replay.cpp */
static PPU_THREAD_LOCAL Helper* t_h; static PPU_THREAD_LOCAL uint32_t t_handle; static PPU_THREAD_LOCAL unsigned t_k4;

static inline void lock(volatile LONG* l) { while (_InterlockedCompareExchange(l, 1, 0)) while (*l) _mm_pause(); }
static inline bool trylock(volatile LONG* l) { return !*l && !_InterlockedCompareExchange(l, 1, 0); }
static inline void unlock(volatile LONG* l) { _InterlockedExchange(l, 0); }

/* ---- the allocator's methods, called through its vtable ---- */
static void arena(Fn f, ppu_context* c)
{
    const bool l = t_h || s_pending; if (l) lock(&s_alock);
    run(f, c);
    if (l) unlock(&s_alock);
}
static void oops(const char* w, uint32_t a, uint32_t b) { static volatile LONG n; if (_InterlockedIncrement(&n) <= 20) fprintf(stderr, "[ANIMPAR] %s %X %X\n", w, a, b); }
static void al_alloc(ppu_context* c)       /* r4 size, r5 align, r6 kind */
{
    Helper* h = t_h; if (!h) { arena(func_003FF4E8, c); return; }
    const uint32_t n = (uint32_t)c->gpr[4], k = (uint32_t)c->gpr[6]; uint32_t r = 0;
    if (k == 2) { unsigned i = 0; while (i < K2_N && h->k2used >> i & 1) i++; if (i < K2_N && n <= K2_SZ) { h->k2used |= 1u << i; r = h->base + O_K2 + i * K2_SZ; } else oops("no block of kind 2:", n, h->k2used); }
    else if (k == 3) { if (!h->k3used && n <= K3_SZ) { h->k3used = true; r = h->base + O_K3; } else oops("no block of kind 3:", n, h->k3used); }
    else if (k == 0xB) { if (h->kbused + n <= KB_SZ) { r = h->base + O_KB + h->kbused; h->kbused += n; } else oops("no block of kind B:", n, h->kbused); }
    else if (k == 4 && g_anim_k4 && (r = g_anim_k4(t_handle, t_k4++, n)) != 0) { }
    else { if (k != 4) oops("a helper asks for kind", k, n); arena(func_003FF4E8, c); return; }
    c->gpr[3] = r;
}
static void al_resize(ppu_context* c)      /* r4 block, r5 size, r6 align, r7 kind */
{
    Helper* h = t_h; if (!h) { arena(func_003FFC10, c); return; }
    const uint32_t a = (uint32_t)c->gpr[4], n = (uint32_t)c->gpr[5], k = (uint32_t)c->gpr[7];
    if (k == 2 && a - (h->base + O_K2) < K2_N * K2_SZ && n <= K2_SZ) { c->gpr[3] = a; return; }
    if (k == 3 && a == h->base + O_K3 && n <= K3_SZ) { c->gpr[3] = a; return; }
    oops("a helper resizes kind", k, n); if (k == 2 || k == 3 || k == 0xB) { c->gpr[3] = 0; return; }
    arena(func_003FFC10, c);
}
static void al_free(ppu_context* c)        /* r4 block, r5 kind */
{
    Helper* h = t_h; if (!h) { arena(func_003FED18, c); return; }
    const uint32_t a = (uint32_t)c->gpr[4], k = (uint32_t)c->gpr[5];
    if (k == 2) { const uint32_t i = (a - (h->base + O_K2)) / K2_SZ; if (i < K2_N) h->k2used &= ~(1u << i); else if (a) oops("a helper frees kind 2", a, 0); }
    else if (k == 3) h->k3used = false;
    else if (k == 0xB) h->kbused = 0;
    else { oops("a helper frees kind", k, a); arena(func_003FED18, c); }
}
static void al_size(ppu_context* c) { arena(func_004FCC00, c); }        /* first size for a kind */
static void al_grow(ppu_context* c) { arena(func_004FCC08, c); }        /* next size for a kind; may raise the first one */

/* for main_char.h: the same memory, main thread only */
bool anim_arena_in(void) { if (!s_pending) return false; lock(&s_alock); return true; } void anim_arena_out(void) { unlock(&s_alock); }

/* ---- one build ---- */
static void area_init(void)
{
    static bool done; if (done) return; done = true;
    VirtualAlloc(vm_base + AREA, (MAXH + 1) * H_SIZE + SLOTS * 0x200, MEM_COMMIT, PAGE_READWRITE);
    for (int i = 0; i <= MAXH; i++) s_h[i].base = AREA + i * H_SIZE;
}
static void snapshot(void)                 /* main thread, no build in flight */
{
    const uint32_t t = g32(PGM(0x78BFC0u) - 0x7960u); for (int i = 0; i < 8; i++) s_tab[i] = g32(t - 0x8000u + 4 * i);
    s_obj_at = g32(s_tab[0]); s_nodes_at = g32(s_obj_at) & ~0xFFu;
    memcpy(s_obj, vm_base + s_obj_at, OBJ_SZ); memcpy(s_nodes, vm_base + s_nodes_at, NODE_SZ);
    s_gen++; s_fresh = true;
}
static void helper_ready(Helper* h)
{
    if (h->gen == s_gen) return; h->gen = s_gen;
    const uint32_t b = h->base; uint8_t* o = vm_base + b + O_OBJ; memcpy(o, s_obj, OBJ_SZ);
    const uint32_t last = s_nodes_at + 0x910;   /* 64 nodes of 0x20 at +10, 64 pointers at +810 */
    for (uint32_t i = 0; i < OBJ_SZ; i += 4) { const uint32_t v = g32(b + O_OBJ + i); if (v >= s_nodes_at && v < last) p32(b + O_OBJ + i, v - s_nodes_at + b + O_NODES); else if (v - s_obj_at < OBJ_SZ) p32(b + O_OBJ + i, v - s_obj_at + b + O_OBJ); }
    memcpy(vm_base + b + O_NODES, s_nodes, NODE_SZ);
    for (uint32_t i = 0; i < 0x910; i += 4) { const uint32_t v = g32(b + O_NODES + i); if (v >= s_nodes_at && v < last) p32(b + O_NODES + i, v - s_nodes_at + b + O_NODES); }
    for (int i = 0; i < 8; i++) p32(b + O_TAB + 4 * i, s_tab[i]);
    p32(b + O_TAB, b + O_PTR); p32(b + O_TAB + 4, b + O_FLAG); p32(b + O_PTR, b + O_OBJ); p32(b + O_FLAG, 0); p32(b + O_FLAG + 4, 0);
    h->k2used = 0; h->k3used = false; h->kbused = 0;
}
static void frame_copy(int i, const ppu_context* c)   /* func_000282C8's frame, for the time after it has returned */
{
    const uint32_t from = (uint32_t)c->gpr[1], to = SLOT_MEM + i * 0x200; memcpy(vm_base + to, vm_base + from, FRAME);
    for (uint32_t o = 0x70; o < 0xB0; o += 4) { const uint32_t v = g32(to + o); if (v - from < FRAME) p32(to + o, v - from + to); }
    ppu_context& d = s_s[i].c; d = *c; d.gpr[4] = (uint32_t)c->gpr[4] - from + to;
}
static void build(Helper* h, Slot* s)
{
    const uint64_t t0 = __rdtsc(); alignas(16) ppu_context c = s->c; helper_ready(h); const uint32_t b = h->base;
    c.gpr[1] = b + O_STACK_TOP; c.thread_id = HID + (uint32_t)(h - s_h); t_handle = s->handle; t_k4 = 0;
    const unsigned csr = _mm_getcsr(); _mm_setcsr(s->csr); ppu_context* act = g_active_ctx; g_active_ctx = &c; t_h = h; const uint32_t tab = g_anim_tab; g_anim_tab = b + O_TAB + 0x8000u;
    run(func_003F6FB8, &c);
    g_anim_tab = tab; if (h->k2used || h->k3used || h->kbused) { oops("scratch left after a build:", h->k2used, h->kbused); h->k2used = 0; h->k3used = false; h->kbused = 0; }
    lock(&s_qlock); c.gpr[3] = s->handle; c.gpr[4] = 1; c.lr = PGM(0x28554); run(func_00401570, &c); unlock(&s_qlock);
    t_h = nullptr; g_active_ctx = act; _mm_setcsr(csr); h->jobs++; h->ticks += __rdtsc() - t0;
}

/* ---- helper threads ---- */
static DWORD WINAPI helper_main(LPVOID p)
{
    Helper* h = (Helper*)p; uint64_t idle = __rdtsc(); const uint64_t look = ps3_spin_short() ? 12000 : 400000;   /* ~3 us or ~0.1 ms */
    for (;;) {
        const LONG r = s_rd, w = s_wr;
        if (r != w) { const int i = s_q[r & 255]; if (_InterlockedCompareExchange(&s_rd, r + 1, r) != r) continue;
            if (_InterlockedCompareExchange(&s_s[i].st, ST_RUN, ST_QUEUED) != ST_QUEUED) continue;   /* the main thread took it */
            build(h, &s_s[i]); _InterlockedDecrement(&s_pending); _InterlockedExchange(&s_s[i].st, ST_DONE); idle = __rdtsc(); continue; }
        if (__rdtsc() - idle < ((g_lab_sw & 64) ? 400000 : look)) { _mm_pause(); continue; }
        _InterlockedIncrement(&s_sleep); LONG seen = w; if (s_wr == w) WaitOnAddress(&s_wr, &seen, sizeof seen, INFINITE); _InterlockedDecrement(&s_sleep); idle = __rdtsc();
    }
}
static void methods(void)
{
    ppu_register_function(PGM(0x3FF4E8), al_alloc); ppu_register_function(PGM(0x3FFC10), al_resize); ppu_register_function(PGM(0x3FED18), al_free);
    ppu_register_function(PGM(0x4FCC00), al_size); ppu_register_function(PGM(0x4FCC08), al_grow);
}
static void start(int n)
{
    area_init(); methods();
    for (int i = 0; i < n; i++) { HANDLE t = CreateThread(NULL, 1 << 20, helper_main, &s_h[i], 0, NULL); if (!t) continue; SetThreadPriority(t, GetThreadPriority(GetCurrentThread())); SetThreadDescription(t, L"anim helper"); CloseHandle(t); }
    if (n) fprintf(stderr, "[ANIMPAR] %d helper threads\n", n);
}
void anim_par_test_start(int n) { methods(); if (s_n <= 0) { start(n); s_n = n; } }
static bool enabled(void)
{
    if (s_n < 0) { const char* e = getenv("ANIM_PAR"); int n = e && *e ? atoi(e) : 2; s_n = n < 0 ? 0 : n > MAXH ? MAXH : n; if (s_n) start(s_n); }
    if (!s_n) return false;
    if (g_lab_on && g_lab_opt >= 0) return (g_lab_opt & 2048) != 0;
    return true;
}

/* ---- the main thread's side ---- */
static int find(uint32_t handle) { for (int i = 0; i < SLOTS; i++) if (s_s[i].st != ST_FREE && s_s[i].handle == handle) return i; return -1; }
static void inline_build(int i) { s_st.inl++; build(&s_h[MAXH], &s_s[i]); _InterlockedDecrement(&s_pending); s_s[i].st = ST_FREE; s_live--; }   /* not started yet: do it here */
static bool poll(uint32_t handle)   /* true: no build outstanding for it */
{
    const int i = find(handle); if (i < 0) return true;
    if (s_s[i].st == ST_DONE) { s_s[i].st = ST_FREE; s_live--; return true; }
    if (s_s[i].st == ST_QUEUED && _InterlockedCompareExchange(&s_s[i].st, ST_RUN, ST_QUEUED) == ST_QUEUED) { inline_build(i); return true; }
    return false;
}
static void drain(void) { for (int i = 0; s_live && i < SLOTS; i++) while (s_s[i].st != ST_FREE && !poll(s_s[i].handle)) _mm_pause(); }

void func_003F6FB8_par(ppu_context* ctx)
{
    if (g_anim_hook && !s_loop && g_anim_hook(ctx)) return;
    if (!s_loop || !enabled() || ctx->thread_id != 1) { func_003F6FB8(ctx); return; }
    const uint32_t handle = (uint32_t)ctx->gpr[3]; int i = -1;
    if (s_live) { const int o = find(handle); if (o >= 0) while (!poll(handle)) _mm_pause(); }
    if (s_live < SLOTS) for (int k = 0; k < SLOTS; k++) if (s_s[k].st == ST_FREE) { i = k; break; }
    if (i < 0) { s_st.full++; func_003F6FB8(ctx); return; }
    if (!s_fresh) { if (s_pending) { func_003F6FB8(ctx); return; } snapshot(); }
    Slot& s = s_s[i]; s.handle = handle; s.csr = _mm_getcsr(); frame_copy(i, ctx);
    s_live++; s_st.sent++; _InterlockedIncrement(&s_pending); _InterlockedExchange(&s.st, ST_QUEUED);
    s_q[s_wr & 255] = i; _InterlockedIncrement(&s_wr); if (s_sleep) WakeByAddressAll((void*)&s_wr);
    s_kicked = handle; ctx->gpr[3] = 0;
}
void func_00401570_par(ppu_context* ctx)
{
    if (s_kicked && ctx->thread_id == 1) { s_kicked = 0; return; }   /* the helper does it */
    if (s_pending) lock(&s_qlock); else { func_00401570(ctx); return; }
    run(func_00401570, ctx); unlock(&s_qlock);
}
void func_004015D8_par(ppu_context* ctx)
{
    if (!s_live) { func_004015D8(ctx); return; }
    if (!poll((uint32_t)ctx->gpr[3])) { ctx->gpr[3] = 0; return; }
    if (!s_pending) { func_004015D8(ctx); return; }
    if (!trylock(&s_qlock)) { ctx->gpr[3] = 0; return; }
    run(func_004015D8, ctx); unlock(&s_qlock);
}
/* LIVE_AB chr:<pct>: every task of 004BBFA8 (characters and the like) that does real work (over 3 us) takes pct% longer; CHR_STATS=1 prints what they cost */
extern "C" { extern volatile int g_lab_on, g_lab_chr; extern volatile long long g_lab_added[]; } void func_004BBFA8(ppu_context*);
static struct { unsigned frames, nb, ns; uint64_t tb, ts; } s_ct;
static void chr_task(ppu_context* ctx)
{
    const uint64_t a = __rdtsc(); run(func_004BBFA8, ctx); const uint64_t d = __rdtsc() - a;
    if (d > 9000) { s_ct.nb++; s_ct.tb += d; const int p = g_lab_on ? g_lab_chr : 0; if (p) { const uint64_t e = __rdtsc() + d * (unsigned)p / 100u; while (__rdtsc() < e) _mm_pause(); g_lab_added[16] += (long long)(d * (unsigned)p / 100u); } } else { s_ct.ns++; s_ct.ts += d; }
}
static void chr_frame()
{
    static int on = -1; if (on < 0) { on = getenv("CHR_STATS") != nullptr; if (on) ppu_register_function(PGM(0x4BBFA8), chr_task); } if (!on) return;
    s_ct.frames++; static ULONGLONG t; const ULONGLONG now = GetTickCount64(); if (now - t < 10000) return; t = now;
    fprintf(stderr, "[CHR] per frame: %.1f tasks over 3 us = %.0f kcycles, %.1f shorter ones = %.0f kcycles\n", (double)s_ct.nb / s_ct.frames, (double)s_ct.tb / s_ct.frames / 1e3, (double)s_ct.ns / s_ct.frames, (double)s_ct.ts / s_ct.frames / 1e3); memset(&s_ct, 0, sizeof s_ct);
}
void func_00401698_par(ppu_context* ctx)   /* func_00287058 begins */
{
    drain(); run(func_00401698, ctx); if (ctx->thread_id == 1) chr_frame(); s_fresh = false; s_loop = ctx->thread_id == 1;
    if (s_loop && s_sleep && enabled()) { WakeByAddressAll((void*)&s_wr); }
}
void func_00401660_par(ppu_context* ctx)   /* its tasks are done */
{
    drain(); s_loop = false; func_00401660(ctx); s_st.frames++;
    static int st = -1; if (st < 0) { const char* e = getenv("ANIM_PAR_STATS"); st = e && *e == '1'; }
    if (st) { static ULONGLONG t; const ULONGLONG now = GetTickCount64(); if (now - t > 10000) { t = now; fprintf(stderr, "[ANIMPAR] per frame: %.1f sent, %.1f built here; helpers", (double)s_st.sent / s_st.frames, (double)s_st.inl / s_st.frames);
        for (int i = 0; i < s_n; i++) { fprintf(stderr, " %u jobs %.0f kcycles each", s_h[i].jobs, s_h[i].jobs ? (double)s_h[i].ticks / s_h[i].jobs / 1000 : 0.0); s_h[i].jobs = 0; s_h[i].ticks = 0; } fprintf(stderr, "; %u without a slot\n", s_st.full); memset(&s_st, 0, sizeof s_st); } }
}

/* ---- for ppu_replay.cpp ---- */
void anim_par_begin(void) { s_fresh = false; s_loop = true; } void anim_par_end(void) { drain(); s_loop = false; }
void anim_par_here(ppu_context* ctx)       /* a build the way a helper does it, on this thread */
{
    area_init(); snapshot(); frame_copy(0, ctx); Slot& s = s_s[0]; s.handle = (uint32_t)ctx->gpr[3]; s.csr = _mm_getcsr(); build(&s_h[0], &s); s_kicked = s.handle; ctx->gpr[3] = 0;
}
