/*
 * ps3recomp - PPU HLE bridge (NID -> host function dispatch)
 *
 * Connects the recompiled game's firmware imports to our HLE C libraries.
 * The game calls an imported function through its import stub; the lifter
 * emits `ps3_hle_call(<NID>, ctx)` for those addresses (see ppu_lifter.py
 * --imports). This resolves the NID to a registered HLE handler and marshals
 * the PPC calling convention into a native C call.
 *
 * PPC64 ELFv1 integer/pointer ABI: arguments in r3..r10 (gpr[3..10]), return
 * value in r3. The generic adapter casts the handler to a uint64-in/uint64-out
 * function and passes the 8 GPR argument slots; this covers the large majority
 * of cellXxx APIs (integer args/handles, s32 return). Functions that take or
 * return *pointers* need host<->guest address translation and so require a
 * per-function wrapper -- the generic path passes the raw value through.
 *
 * Compiled as C++ (matches the lifted output). Game-agnostic.
 */
#include "ppu_recomp.h"   /* ppu_context */
#include "ps3emu/nid.h"   /* ps3_nid_table, ps3_nid_entry */
#include "ps3emu/ps3_ftrace.h"   /* PS3_FTRACE */
#include "ps3emu/milestone.h" /* ps3_msf -- boot milestone log */
#include <stdlib.h>       /* getenv */
#include <stdint.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>   /* v213 HLESTAT: QueryPerformanceCounter */
#include <intrin.h>
#endif
#include <time.h>
#include <stdio.h>
#include <stdlib.h>       /* getenv, atoi (boot trace) */

/* Single flat NID -> handler table (all modules share it; resolution is by
 * NID which is globally unique). Sized for the firmware import surface. */
#define HLE_NID_CAP 4096
static ps3_nid_entry  g_hle_storage[HLE_NID_CAP];
static ps3_nid_table  g_hle_nids;
static int            g_hle_inited = 0;

extern "C" void ps3_hle_register(uint32_t nid, const char* name, void* handler)
{
    if (!g_hle_inited) { ps3_nid_table_init(&g_hle_nids, g_hle_storage, HLE_NID_CAP); g_hle_inited = 1; }
    ps3_nid_table_add(&g_hle_nids, nid, name, handler);
}

extern "C" uint32_t ps3_hle_count(void) { return g_hle_inited ? g_hle_nids.count : 0; }

/* Context-aware handlers: functions that need the full ppu_context (to read
 * args beyond the generic ABI, set registers like r13, touch memory, etc.).
 * Registered separately and dispatched before the generic table. */
typedef void (*hle_ctx_fn)(ppu_context*);
#define HLE_CTX_CAP 256
static struct { uint32_t nid; hle_ctx_fn fn; const char* name; } g_ctx[HLE_CTX_CAP];
static uint32_t g_ctx_count = 0;
/* v98b FREEZE watchdog: nid -> registered ctx-handler name (watchdog thread only, not hot). */
extern "C" const char* ps3_hle_ctx_name(uint32_t nid)
{ for (uint32_t i = 0; i < g_ctx_count; i++) if (g_ctx[i].nid == nid) return g_ctx[i].name; return nullptr; }
extern "C" void ps3_fz_enter(ppu_context* ctx, uint32_t kind, uint32_t num, void* save);
extern "C" void ps3_fz_exit(ppu_context* ctx, const void* save);

extern "C" void ps3_hle_register_ctx(uint32_t nid, const char* name, hle_ctx_fn fn)
{
    if (g_ctx_count < HLE_CTX_CAP) {
        g_ctx[g_ctx_count].nid = nid; g_ctx[g_ctx_count].fn = fn;
        g_ctx[g_ctx_count].name = name ? name : "?";   /* named in the milestone log */
        g_ctx_count++;
    }
}

/* Is this NID implemented here? Lets a host boot harness that owns its own
 * import table decide, per import, whether to dispatch into these libraries or
 * fall back to its own stub -- without calling ps3_hle_call and getting an
 * "unresolved NID" error it cannot distinguish from a real failure. */
extern "C" int ps3_hle_has(uint32_t nid)
{
    for (uint32_t i = 0; i < g_ctx_count; i++)
        if (g_ctx[i].nid == nid) return 1;
    if (!g_hle_inited) return 0;
    ps3_nid_entry* e = ps3_nid_table_find(&g_hle_nids, nid);
    return (e && e->handler) ? 1 : 0;
}

/* Generic PPC integer/pointer ABI adapter. */
typedef uint64_t (*hle_generic)(uint64_t, uint64_t, uint64_t, uint64_t,
                                uint64_t, uint64_t, uint64_t, uint64_t);

/* Host VM store (defined in ppu_loader.cpp) — used for the TOC save below. */
void vm_write64(uint64_t addr, uint64_t val);

/* Breadcrumb for the crash reporter: the last firmware import dispatched, so a
 * host AV inside an HLE handler names the culprit NID/function. */
extern "C" uint32_t    g_last_hle_nid  = 0;
extern "C" const char* g_last_hle_name = "";

/* Which HLE each guest thread is currently INSIDE, indexed by ctx->thread_id.
 *
 * g_last_hle_name is a single global, so with several threads calling it names
 * whoever called most recently -- useless for "what is thread N wedged in".
 * A thread blocked in a host wait also leaves a stale CTR behind (Tokyo
 * Jungle's main thread reports CTR=sys_lwmutex_unlock long after that call
 * returned), so the CTR the watchdog prints is not the answer either. This is:
 * set on entry, cleared on every exit path by the guard below. */
#define PS3_HLE_INFLIGHT_MAX 64
extern "C" __declspec(align(64)) const char* g_hle_inflight[PS3_HLE_INFLIGHT_MAX * 8] = { nullptr };   /* every 8th: a cache line for each thread, they all write here at every call (2026-12-29) */

/* Real-PRX bridge: a loaded system PRX (libsre = cellSpurs/cellSync) may export
 * this NID. If so, dispatch into the REAL recompiled Sony code (its OPD -> our
 * indirect dispatcher -> the registered lifted libsre function) instead of the
 * HLE stub. prx_resolve_export returns 0 when no PRX exports the NID, so this is
 * a no-op when no PRX is loaded. */
extern "C" uint32_t prx_resolve_export(uint32_t nid);
extern "C" void     ps3_indirect_call(ppu_context* ctx);
extern "C" uint32_t vm_read32(uint64_t a);
extern "C" void     vm_write32(uint64_t a, uint32_t v);
extern "C" uint64_t ppu_guest_call(uint32_t opd,
                                    uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3,
                                    uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7);
/* Weak: builds that don't link cellGcmSys.c (test harnesses) get a null and skip. */
extern "C" __attribute__((weak)) void ppu_gcm_pump(void);
/* the only place with the weak reference: ThinLTO copied its users into the lifted modules, and lld-link then saw ppu_gcm_pump defined twice */
static __attribute__((noinline)) void gcm_pump_if(void) { if (ppu_gcm_pump) ppu_gcm_pump(); }
/* The SPURS SPU kernel spawn hook, whose real definition is per-port
 * (flow_spurs_kernel.c). This used to be a weak extern DECLARATION written at
 * block scope inside ps3_hle_call, guarded by a test of its own address -- so
 * it read exactly like an optional hook and was not one. A weak attribute on a
 * block-scope declaration does not make the symbol weak, and a weak reference
 * with no definition anywhere is an undefined symbol on Mach-O regardless. Any
 * build without that per-port file failed to link, which is every build except
 * one, and it went unnoticed because nothing else had ever linked this
 * scaffold. A weak DEFINITION is the shape that works, and it is the one
 * ppu_hle_register_all at the bottom of this file already uses: the port's
 * strong definition overrides it, and everyone else gets the no-op. */
extern "C" void flow_spurs_kernel_spawn_postinit(void) __attribute__((weak));
extern "C" void flow_spurs_kernel_spawn_postinit(void) {}
#include "../platform/win32_backtrace.h"   /* RtlCaptureStackBackTrace / GetModuleHandleA on POSIX */

/* An unresolved NID is a firmware import we never registered. Returning
 * CELL_OK "so the game keeps going" is the single biggest source of
 * days-long debugging in this project: the title reads back untouched
 * out-params and proceeds on fabricated state, then deadlocks or crashes
 * far from the actual gap. The unregistered mouse (a phantom device polled
 * forever) and six whole modules whose names never matched a source file
 * all reached the game this way.
 *
 * So: report every DISTINCT unresolved NID exactly once (not a global
 * first-40 cap that hides everything after the 40th unique import), count
 * how often each is hit, and make the fabricated return an explicit CHOICE
 * rather than the silent default.
 *
 * The default stays CELL_OK, because faking is currently LOAD-BEARING: LBP
 * calls cellFsSdataOpen (0xB1840B53, its encrypted data file) and cellHttpsInit
 * (0x522180BC) during early boot and shuts down cleanly if either fails, so
 * PS3_HLE_UNRESOLVED=fail dies at 144 log lines vs ~148,000. The days-long
 * debugging was never caused by the fake per se -- it was caused by the fake
 * being SILENT (a global first-40-line cap hid every import past the 40th). So
 * the fix is visibility: report each DISTINCT unresolved NID once, with a hit
 * count, always. `fail` remains available to A/B which missing import is
 * load-bearing -- run it and read the two or three NIDs it reports.
 *
 *   PS3_HLE_UNRESOLVED = ok   (default): r3 = CELL_OK, reported once per NID.
 *                        = fail: r3 = CELL_ERROR_ERROR, to find load-bearing
 *                                imports (expect an early, clean shutdown).
 */
static void ps3_hle_unresolved(uint32_t nid, ppu_context* ctx)
{
    enum { CELL_ERROR_ERROR = (int)0x8001003Fu };  /* generic CELL failure */
    static int s_fake = -1;
    if (s_fake < 0) {
        const char* m = getenv("PS3_HLE_UNRESOLVED");
        s_fake = (m && (m[0]=='f' || m[0]=='F')) ? 0 : 1;   /* "fail" -> error, else fake */
    }
    /* First-seen set: report each NID once, then count silently. Linear scan
     * over a small array -- the count of DISTINCT unresolved NIDs a title hits
     * is tens, not thousands (the log-flooders are all the SAME NID). */
    static uint32_t seen[512];
    static uint32_t hits[512];
    static uint32_t n_seen = 0;
    uint32_t i = 0;
    for (; i < n_seen; i++) if (seen[i] == nid) break;
    if (i == n_seen && n_seen < 512) { seen[n_seen] = nid; hits[n_seen] = 0; n_seen++; }
    uint32_t count = (i < 512) ? ++hits[i] : 0;
    (void)count;
    if (count == 1)
        fprintf(stderr, "[hle] UNRESOLVED NID 0x%08X -> faking %s "
                        "(unregistered import%s)\n",
                nid, s_fake ? "CELL_OK" : "CELL_ERROR_ERROR",
                s_fake ? "; PS3_HLE_UNRESOLVED=fail to find load-bearing ones"
                       : "");

    ctx->gpr[3] = s_fake ? 0u : (uint64_t)(uint32_t)CELL_ERROR_ERROR;
}

extern "C" void ppu_prof_stamp(void* ctx, unsigned lr);
extern "C" uint32_t ppu_prof_resolve_host(void* ra);
/* v96b (FPS): two per-call linear/binary searches of ps3_hle_call, cached.
 * 1) host return address -> guest function (a binary search over every lifted
 *    function, ~15 dependent probes, on EVERY HLE call just for the profiler
 *    breadcrumb): the table is fixed once built, so the answer per address is too.
 *    Key = low 32 bits of the address (unique inside the exe image).
 * 2) nid -> first matching g_ctx[] index. g_ctx is append-only and the dispatch
 *    takes the FIRST match, so a found index never changes; a miss is remembered
 *    together with g_ctx_count and re-scanned when that grows.
 * Entries are single 64-bit words (atomic on x64); a torn/raced slot only costs a
 * re-scan. PS3_HLE_CACHE=0 = always scan. */
static int hle_cache_on(void)
{
    static int v = -1;
    if (v < 0) { const char* e = getenv("PS3_HLE_CACHE"); v = (e && *e == '0') ? 0 : 1; }
    return v;
}
static uint32_t hle_resolve_host_cached(void* ra)
{
    static volatile uint64_t c[1024];
    if (!hle_cache_on()) return ppu_prof_resolve_host(ra);
    const uint32_t k = (uint32_t)(uintptr_t)ra;
    const uint32_t h = (k * 2654435761u) >> 22;
    const uint64_t e = c[h];
    if (e && (uint32_t)(e >> 32) == k) return (uint32_t)e;
    const uint32_t g = ppu_prof_resolve_host(ra);
    c[h] = ((uint64_t)k << 32) | g;
    return g;
}
static uint32_t hle_ctx_first(uint32_t nid)   /* start index for the g_ctx scan */
{
    static volatile uint64_t c[1024];   /* nid:32 | count_at_miss:16 | index+1:16 */
    const uint32_t n = g_ctx_count;
    if (!hle_cache_on()) return 0;
    const uint32_t h = (nid * 2654435761u) >> 22;
    const uint64_t e = c[h];
    if (e && (uint32_t)(e >> 32) == nid) {
        const uint32_t i1 = (uint32_t)e & 0xFFFFu;
        if (i1) return i1 - 1;
        if (((uint32_t)e >> 16) == n) return n;            /* known miss at this count */
    }
    for (uint32_t i = 0; i < n; i++)
        if (g_ctx[i].nid == nid) { c[h] = ((uint64_t)nid << 32) | (i + 1); return i; }
    c[h] = ((uint64_t)nid << 32) | ((uint64_t)(n & 0xFFFFu) << 16);
    return n;
}
extern "C" volatile int g_abx;   /* ppu_loader.cpp (in-run A/B bits) */
/* v221B HLE_NID_CACHE: the generic NID table (g_hle_nids, ~2k entries) was searched LINEARLY on every generic
 * HLE call -- b027 city: the scan loop was the main thread's hottest non-wait instruction (~1.5-2 % of the
 * thread; cellSpursGetWorkloadInfo / cellSpursReadyCountStore ~20k calls/s sit deep in the table). Same scheme
 * as hle_ctx_first: the table is append-only and ps3_nid_table_find returns the FIRST match, so a found index
 * never changes; a miss is remembered with the entry count at that time and re-scanned when the count grows.
 * One 64-bit word per slot (atomic on x64): nid:32 | count_at_miss:16 | index+1:16. Exact (same entry
 * returned). ABX 0x100 = old linear scan (in-run A/B); PS3_HLE_CACHE=0 disables it too. */
static int hle_nid_verify(void)
{
    static int v = -1;
    if (v < 0) { const char* e = getenv("PS3_HLE_CACHE_VERIFY"); v = (e && *e == '1') ? 1 : 0;
                 fprintf(stderr, "[HLE] v221B NID lookup cache: %s%s (ABX 0x100 / PS3_HLE_CACHE=0 = linear scan)\n",
                         hle_cache_on() ? "ON" : "off", v ? " + VERIFY" : ""); }
    return v;
}
static ps3_nid_entry* hle_nid_cached(uint32_t nid)
{
    if (!g_hle_inited) return nullptr;
    if ((g_abx & 0x100) || !hle_cache_on()) return ps3_nid_table_find(&g_hle_nids, nid);
    static volatile uint64_t c[2048];
    const uint32_t n = g_hle_nids.count;
    const uint32_t h = (nid * 2654435761u) >> 21;
    const uint64_t e = c[h];
    if (e && (uint32_t)(e >> 32) == nid) {
        const uint32_t i1 = (uint32_t)e & 0xFFFFu;
        ps3_nid_entry* const hit = i1 && i1 <= n ? &g_hle_nids.entries[i1 - 1]
                                 : (!i1 && (((uint32_t)e >> 16) & 0xFFFFu) == (n & 0xFFFFu)) ? nullptr   /* known miss at this count */
                                 : (ps3_nid_entry*)(uintptr_t)1;                                        /* stale: re-scan */
        if (hit != (ps3_nid_entry*)(uintptr_t)1) {
            if (__builtin_expect(hle_nid_verify(), 0)) {   /* PS3_HLE_CACHE_VERIFY=1: compare every hit with the scan */
                static volatile long n_chk = 0, n_bad = 0; const long c2 = _InterlockedIncrement(&n_chk);
                if (ps3_nid_table_find(&g_hle_nids, nid) != hit) { const long b = _InterlockedIncrement(&n_bad);
                    if (b <= 16) fprintf(stderr, "[HLE] v221B NID cache VERIFY MISMATCH nid 0x%08X (%ld of %ld)\n", nid, b, c2); }
                if ((c2 & 0xFFFFF) == 0) fprintf(stderr, "[HLE] v221B NID cache verify: %ld checks, %ld mismatches\n", c2, (long)n_bad);
            }
            return hit;
        }
    }
    ps3_nid_entry* r = ps3_nid_table_find(&g_hle_nids, nid);
    c[h] = ((uint64_t)nid << 32) | (r ? (uint64_t)((uint32_t)(r - g_hle_nids.entries) + 1u)
                                      : ((uint64_t)(n & 0xFFFFu) << 16));
    return r;
}
/* v221B HLE_TRIM: two per-call cross-TU calls that are provably no-ops in a normal run are skipped:
 * ps3_fz_enter/exit when FREEZE_DUMP=0 (sys_ppu_thread.c fz_on() reads only that env, once, and both calls
 * return at once when it is off), and ps3_msf when PS3_MILESTONE_OUT is unset/empty (milestone.c ms_enabled()
 * is 0 forever then). Exact. ABX 0x100 = old (call them anyway). */
static int hle_fz_needed(void)
{
    static int off = -1;
    if (off < 0) { const char* e = getenv("FREEZE_DUMP"); off = (e && *e == '0') ? 1 : 0; }
    return !off || (g_abx & 0x100);
}
static inline int hle_msf_needed(void)
{
    static int off = -1;
    if (off < 0) { const char* e = getenv("PS3_MILESTONE_OUT"); off = (e && *e) ? 0 : 1; }
    return !off || (g_abx & 0x100);
}
#define HLE_MSF(...) do { if (hle_msf_needed()) ps3_msf(__VA_ARGS__); } while (0)
/* 2026-12-29: once every diagnostic of the general dispatch is known to be off (s_hle_quick, see hle_quick_decide), a function from the table is remembered here and
 * called directly the next time: pump, the caller's TOC and its slot, the in-flight name and the result as ps3_hle_call_impl leaves them. An entry is filled once and never changed;
 * a PRX that is loaded later may export the same function, so an entry only counts while the number of exports is the same. */
extern "C" uint32_t prx_export_registry_count(void);
struct HleQuick { volatile long busy; volatile uint32_t nid; hle_generic fn; const char* name; uint32_t prx; };
static HleQuick s_hq[128]; static int s_hle_quick = -1;
static inline HleQuick& hq_slot(uint32_t nid) { return s_hq[(nid * 2654435761u) >> 25]; }
static __attribute__((noinline)) void hq_learn(uint32_t nid, hle_generic fn, const char* name)
{
    switch (nid) { case 0xE0998DBFu: case 0xE6F2C1E7u: case 0xD0B1D189u: case 0xDC09357Eu: case 0xCDC6AEFDu: case 0x27CB8BC2u: return; }   /* the general way does something of its own for these */
    static const bool off = [] { const char* e = getenv("HLE_QUICK_TABLE"); return (e && *e == '0') || getenv("PS3_HLE_PTRCHECK"); }(); HleQuick& q = hq_slot(nid);
    if (off || q.busy || _InterlockedCompareExchange(&q.busy, 1, 0) != 0) return;
    q.fn = fn; q.name = name; q.prx = prx_export_registry_count(); __atomic_store_n(&q.nid, nid, __ATOMIC_RELEASE); fprintf(stderr, "[HLE] called directly from now on: %s\n", name ? name : "?");
}
extern "C" void ps3_hle_call_impl(uint32_t nid, ppu_context* ctx)   /* v213: wrapped by ps3_hle_call (HLESTAT); C linkage kept for the block-scope externs inside */
{
    /* HLE_BT_EVERY=<n>: dump the calling thread's guest stack every nth HLE
     * call it makes. WAITBT_EVERY only samples threads that are blocking on an
     * event queue, which misses a thread that stops looping while it is BUSY --
     * and "the title ran for a while and then quietly stopped advancing" is
     * exactly that shape. Every guest frame goes through HLE calls, so the last
     * dump in the log names the frame the loop was in when it stopped. */
    { static int every = -1;
      if (every < 0) { const char* e = getenv("HLE_BT_EVERY"); every = e ? atoi(e) : 0; }
      if (every > 0 && ctx) {
          static unsigned n[8] = {0};
          unsigned t = (unsigned)ctx->thread_id & 7;
          if ((n[t]++ % (unsigned)every) == 0) {
              extern void ppu_dump_guest_stack(ppu_context*, const char*);
              char tag[64];
              /* Print the REAL thread id, not the ring index: tid&7 collides
               * (1, 9 and 17 all land on slot 1) and a stack from a CRI worker
               * reads exactly like one from the main thread. That collision
               * cost a round. */
              snprintf(tag, sizeof tag, "hle#%u tid=%llu nid=0x%08X", n[t] - 1u,
                       (unsigned long long)ctx->thread_id, nid);
              ppu_dump_guest_stack(ctx, tag);
              { extern void ppu_dump_bctrl_ring(uint32_t, const char*);
                ppu_dump_bctrl_ring((uint32_t)ctx->thread_id, tag); }
          }
      } }

    /* Preserve the caller TOC (r2) across the HLE call. ELFv1 makes r2 caller-saved
     * across a cross-module call: the glink stub does `std r2,40(r1)` before jumping and
     * the caller does `ld r2,40(r1)` after. Our HLE import stubs (`ps3_hle_call(nid);
     * return;`) skip that, AND some handlers (cellSpurs* -> 0xAA6269A8 etc.) dispatch
     * into lifted libsre_ns code that returns with r2 = libsre's TOC (0x30039AB0) AND
     * clobbers the caller's reserved TOC slot at 0x28(r1) to 0. The caller's post-call
     * `ld r2,0x28(r1)` then loads 0 -> r2=0 -> every later TOC-relative load reads a null
     * base (e.g. func_002B03AC's `*(r2-0x4B34)` FMOD list head -> null -> infinite walk
     * -> no draws). Snapshot the caller r2+sp now and restore BOTH the live r2 and the
     * ABI slot on every exit path (offset 40 = 0x28 is the reserved TOC doubleword). */
    struct _TocGuard { ppu_context* c; uint64_t toc, sp;
        ~_TocGuard(){ c->gpr[2] = toc; vm_write64(sp + 0x28, toc);
                      unsigned t = (unsigned)c->thread_id;
                      if (t < PS3_HLE_INFLIGHT_MAX) g_hle_inflight[t * 8] = nullptr; }
    } _tg{ ctx, ctx->gpr[2], ctx->gpr[1] };
    /* v98b FREEZE watchdog: which import this thread is inside, since when, with which args. */
    struct _FzGuard { ppu_context* c; uint64_t sv[6]; int on; ~_FzGuard() { if (on) ps3_fz_exit(c, sv); } } _fzg{ ctx, {0}, hle_fz_needed() };   /* v221B: on */
    if (_fzg.on) ps3_fz_enter(ctx, 2, nid, _fzg.sv);
    /* Deliver any pending vblank/flip tick on THIS (guest) thread, serialized with
     * guest execution -- the vblank ticker only marks ticks pending; the handlers
     * run here so guest code never executes concurrently on the ticker thread. */
    if ((ctx->thread_id & ~0xFull) != 0x5AF0u) gcm_pump_if();   /* local: not on anim_par.cpp's helpers */

    /* YDKJ_TUNERFIX (at the top so it wins over any registered handler): the
     * profiler-presence query sysPrxForUser 0xE0998DBF, called by libsre
     * _cellSpursIsLaunchedFromTuner (0x3000D318), must return 0x8001112E ("profiler not
     * loaded") on a normal run. Anything else trips the usertrace.c:123 assert AND makes
     * the fn report "launched from tuner", so the caller runs tuner/trace setup that fails
     * with CELL_SPURS_CORE_ERROR_STAT -> the SPURS task workload never attaches. */
    if (nid == 0xE0998DBFu && getenv("YDKJ_TUNERFIX")) {
        ctx->gpr[3] = (uint64_t)(int64_t)(int32_t)0x8001112E;
        static int _tn = 0; if ((_tn < 3 && _tn++ < 3))
            fprintf(stderr, "[TUNERFIX] sysPrxForUser 0xE0998DBF -> 0x8001112E (profiler not loaded)\n");
        return;
    }
    /* Guest-PC breadcrumb for the sampling profiler (see lv2_syscall). */
    ppu_prof_stamp(ctx, hle_resolve_host_cached(__builtin_return_address(0)));
    g_last_hle_nid = nid;
    /* Stamp the NAME here too, not only where a handler is found below.
     *
     * These are read as a pair -- the watchdog prints "last HLE call = <nid>
     * (<name>)" -- but they were written at different points: the nid on every
     * dispatch, the name only when a handler resolved. So an UNIMPLEMENTED nid
     * advanced the number and left the previous implemented call's name behind,
     * and the pair printed as one confident fact.
     *
     * Guitar Hero III wedges on sys_spinlock_unlock (0x5267CB35) and the
     * watchdog reported it as "cellPadInit" -- which for a game that needs a
     * guitar controller is an extremely convincing wrong answer. Placeholder
     * now, overwritten with the real name once the handler is known. */
    g_last_hle_name = "(unimplemented)";

    /* Boot trace: log the first N HLE calls (PS3_HLE_TRACE=N). Invaluable for
     * new-SDK bring-up (e.g. PSL1GHT) where the failure is "nothing happens". */
    static int s_trace = -2;
    if (s_trace == -2) { const char* e = getenv("PS3_HLE_TRACE"); s_trace = e ? atoi(e) : 0; }
    /* PS3_HLE_TRACE_AT=<sec>: start that trace only <sec> seconds after the
     * first HLE call (what does the title do once it is idle on a loading
     * screen?). PS3_HLE_TRACE_TID=<tid>: only that guest thread. */
    static long long s_trace_at = -2, s_trace_tid = -2; static time_t s_trace_t0;
    if (s_trace_at == -2) { const char* e = getenv("PS3_HLE_TRACE_AT"); s_trace_at = e ? atoll(e) : 0;
                            e = getenv("PS3_HLE_TRACE_TID"); s_trace_tid = e ? atoll(e) : -1;
                            s_trace_t0 = time(NULL); }
    if (s_trace > 0 && (!s_trace_at || time(NULL) - s_trace_t0 >= s_trace_at) &&
        (s_trace_tid < 0 || (long long)ctx->thread_id == s_trace_tid)) {
        s_trace--;
        fprintf(stderr, "[HLETRACE] tid=%llu nid=0x%08X r3=0x%08X r4=0x%08X r5=0x%08X lr=0x%08X\n",
                (unsigned long long)ctx->thread_id, nid,
                (uint32_t)ctx->gpr[3], (uint32_t)ctx->gpr[4],
                (uint32_t)ctx->gpr[5], (uint32_t)ctx->lr);
    }
    /* PS3_HLE_ARGS=<nid-hex>: dump the full PPC64 argument register set (r3-r10)
     * for one import. PS3_HLE_TRACE only shows r3-r5, which is not enough to tell
     * a MISDECLARED HLE prototype from a guest passing bad values -- the two look
     * identical from the callee side, and getting it wrong silently shifts every
     * argument after the mistake. */
    { static long s_ha = -1;
      if (s_ha < 0) { const char* e = getenv("PS3_HLE_ARGS");
                      s_ha = e ? (long)strtoul(e, 0, 16) : 0; }
      if (s_ha && nid == (uint32_t)s_ha) {
        static int _n = 0;
        if ((_n < 6 && _n++ < 6))
          fprintf(stderr, "[hle-args] nid=0x%08X r3=0x%08X r4=0x%08X r5=0x%08X r6=0x%08X "
                          "r7=0x%08X r8=0x%08X r9=0x%08X r10=0x%08X lr=0x%08X\n",
                  nid, (uint32_t)ctx->gpr[3], (uint32_t)ctx->gpr[4], (uint32_t)ctx->gpr[5],
                  (uint32_t)ctx->gpr[6], (uint32_t)ctx->gpr[7], (uint32_t)ctx->gpr[8],
                  (uint32_t)ctx->gpr[9], (uint32_t)ctx->gpr[10], (uint32_t)ctx->lr);
      } }

    /* sys_process_exit (abort path): dump the guest back-chain so we see WHO aborted.
     * Always-on for a NONZERO exit code (error/abort) -- the rare loader-thread
     * abort is usually a race that will not reproduce on demand, so capture it
     * whenever it fires. Clean code=0 exits (normal shutdown) stay quiet;
     * PS3_EXIT_CHAIN=1 dumps those too. */
    if (nid == 0xE6F2C1E7u && ((uint32_t)ctx->gpr[3] != 0 || getenv("PS3_EXIT_CHAIN"))) {
        uint32_t sp = (uint32_t)ctx->gpr[1];
        fprintf(stderr, "[exit-chain] code=0x%X lr=0x%08X sp=0x%08X\n", (uint32_t)ctx->gpr[3], (uint32_t)ctx->lr, sp);
        /* Scan the guest stack for words in the lifted code range — saved return
         * addresses; a lifted func name IS its guest addr. (back-chain LR slots are
         * 0 under the DRAIN/fragment model, so scan instead of walk.) */
        { uint32_t prev=0; int found=0; char b[1600]; int p=snprintf(b,sizeof b,"[exit-chain] codeptrs:");
          for(uint32_t a=sp; a<sp+0x3000 && a<0x0FF00000u && found<60; a+=4){ uint32_t v=vm_read32(a);
            if(((v>=0x00010000u&&v<0x00900000u)||(v>=0x30000000u&&v<0x30100000u)) && v!=0x008969A8u){
              if(v!=prev){ p+=snprintf(b+p,sizeof(b)-p," %08X",v); prev=v; found++; } } }
          fprintf(stderr,"%s\n",b); }
#ifdef _WIN32
        { void* bt[40]; unsigned short fr=RtlCaptureStackBackTrace(0,40,bt,0);
          char* mb=(char*)GetModuleHandleA(0); char line[1100]; int p=snprintf(line,sizeof line,"[exit-chain] HOST-bt rva:");
          for(int i=0;i<fr;i++) p+=snprintf(line+p,sizeof(line)-p," %llX",(unsigned long long)((char*)bt[i]-mb));
          fprintf(stderr,"%s\n",line); }
#endif
    }
    /* PPC64 ELFv1 cross-module ABI: the caller restores its TOC right after the
     * call with `ld r2, 0x28(r1)`, expecting the import stub to have saved the
     * caller's r2 into that slot. The real .lib.stub trampoline did this; the
     * lifted --hle-stubs body (ps3_hle_call) doesn't, so without this every
     * import call leaves the caller with a garbage r2 -> all later TOC-relative
     * loads (the C++ ctor list, globals, ...) read garbage -> boot corruption. */
    /* FLOW_NOSPILL: with the lifted code using a constant main TOC (--main-toc/TOCFIX),
     * the caller no longer reads [r1+0x28] to restore r2, so this ABI TOC-spill is
     * unnecessary — and in the frameless-cascade it can clobber a caller frame slot
     * (e.g. the deserializer's this-pointer). Skip it to test that theory. */
    { static int _ns=-1; if(_ns<0)_ns=getenv("FLOW_NOSPILL")?1:0;
      if(!_ns) vm_write64(ctx->gpr[1] + 0x28, ctx->gpr[2]); }

    /* Real libsre (loaded PRX) takes priority over the HLE stub -- EXCEPT for NIDs
     * listed in YDKJ_FORCE_HLE (comma-separated hex). Some LLE entry points fail
     * against our partially-modelled SPURS state and the CALLER ASSERTS on it:
     * YDKJ's CRI calls _cellSpursEventFlagInitialize (0x5EF96465), libsre returns
     * 0x80410910 (CELL_SPURS_TASK_ERROR_STAT), and CRI's own
     * "CellSpursTaskset.cc:423: ret == CELL_OK -- assertion failed" kills its
     * taskset init => the movie decode task is never created. Forcing the HLE
     * (which succeeds) lets the caller proceed. */
    {
        uint32_t opd = prx_resolve_export(nid);
        if (opd) {
            static const char* s_force = (const char*)1;
            if (s_force == (const char*)1) s_force = getenv("YDKJ_FORCE_HLE");
            if (s_force && *s_force) {
                char want[16]; snprintf(want, sizeof want, "%08X", nid);
                /* case-insensitive substring match on the 8-hex-digit NID */
                for (const char* p2 = s_force; *p2; p2++) {
                    int k = 0;
                    while (k < 8 && p2[k] &&
                           (p2[k] == want[k] ||
                            (p2[k] >= 'a' && p2[k] - 32 == want[k]))) k++;
                    if (k == 8) {
                        /* CRI exception: cellSpursEventFlagInitialize (0x5EF96465) is
                         * force-HLE'd because libsre's version STAT'd and tripped CRI's
                         * CellSpursTaskset.cc:423 assertion -- but that was before the
                         * taskset/attr fixes. The HLE stub does NOT stamp the eventFlag's
                         * +0xC=0xFF magic that the create-task pre-check (0x300158C4) then
                         * requires, so the CRI create STATs. Route ONLY the cri event flag
                         * (r4 == YDKJ_CRI_EVFLAG, default 0x006B4600) to real libsre so it
                         * stamps +0xC=0xFF and the create passes; keep the audio flags on
                         * the HLE stub (their create STAT is tolerated -- routing them makes
                         * the game wait for the audio SPU task we don't dispatch -> hang). */
                        if (nid == 0x5EF96465u) {
                            const char* ce = getenv("YDKJ_CRI_EVFLAG");
                            uint32_t crif = ce ? (uint32_t)strtoul(ce, 0, 16) : 0x006B4600u;
                            static int _cd=0; if(getenv("SPURS_TRACE") && (_cd < 4 && _cd++ < 4)) fprintf(stderr,
                                "[EVFLAG] 0x5EF96465 r3=0x%08X r4=0x%08X r5=0x%08X r6=0x%08X\n",
                                (uint32_t)ctx->gpr[3],(uint32_t)ctx->gpr[4],(uint32_t)ctx->gpr[5],(uint32_t)ctx->gpr[6]);
                            /* the eventFlag EA can be r3/r4/r5 depending on the (public vs _internal)
                             * variant behind this NID; the cri flag is a unique address so match any. */
                            if ((uint32_t)ctx->gpr[3] == crif || (uint32_t)ctx->gpr[4] == crif ||
                                (uint32_t)ctx->gpr[5] == crif) {
                                static int _c=0; if((_c < 2 && _c++ < 2)) fprintf(stderr,
                                    "[FORCE-HLE] cri eventflag 0x%08X -> REAL libsre (stamps +0xC=0xFF)\n", crif);
                                break;   /* keep opd (libsre); do NOT force HLE */
                            }
                        }
                        static int _n = 0;
                        if ((_n < 8 && _n++ < 8))
                            fprintf(stderr, "[FORCE-HLE] nid=0x%08X: bypassing libsre, using HLE\n", nid);
                        opd = 0;   /* fall through to the HLE handler below */
                        break;
                    }
                }
            }
        }
        if (opd) {
            uint32_t code = vm_read32(opd);
            uint32_t toc  = vm_read32(opd + 4);
            { static int64_t st=-2; if(st==-2){const char*e=getenv("SPURS_TRACE"); st=e?1:0;}
              if (st) fprintf(stderr, "[SPURSTRACE] nid=0x%08X -> libsre code=0x%08X  r3=0x%08X r4=0x%08X r5=0x%08X r6=0x%08X lr=0x%08X\n",
                  nid, code, (uint32_t)ctx->gpr[3],(uint32_t)ctx->gpr[4],(uint32_t)ctx->gpr[5],(uint32_t)ctx->gpr[6],(uint32_t)ctx->lr);
              /* CRI task-arg trace: _cellSpursTaskAttributeInitialize (0xB8474EFF) carries the
               * CellSpursTaskArgument (16B). Dump all 8 arg regs + the r9/r10 targets so we can
               * find which game value becomes the task's r3 (wrong vs the RPCS3 dump). */
              if (st && nid==0xB8474EFFu) { extern uint8_t* vm_base;
                  fprintf(stderr,"[TASKARG] 0xB8474EFF r3..r10= %08X %08X %08X %08X %08X %08X %08X %08X (lr=0x%08X)\n",
                      (uint32_t)ctx->gpr[3],(uint32_t)ctx->gpr[4],(uint32_t)ctx->gpr[5],(uint32_t)ctx->gpr[6],
                      (uint32_t)ctx->gpr[7],(uint32_t)ctx->gpr[8],(uint32_t)ctx->gpr[9],(uint32_t)ctx->gpr[10],(uint32_t)ctx->lr);
                  for (int rr=9; rr<=10; rr++){ uint32_t p=(uint32_t)ctx->gpr[rr];
                      if (p>=0x10000 && p<0x0F000000u){ fprintf(stderr,"[TASKARG]   r%d@0x%08X:",rr,p);
                          for(int k=0;k<0x20;k+=4) fprintf(stderr," %08X",
                              (vm_base[p+k]<<24)|(vm_base[p+k+1]<<16)|(vm_base[p+k+2]<<8)|vm_base[p+k+3]);
                          fprintf(stderr,"\n"); } } }
              /* Dump the struct state at the failing task-attach calls: libsre 0x300158C4
               * (nid 0x87630976) STATs unless struct+0xC==0xFF & +0xE in{1,3}; 0x30015AA4
               * (0x22AAB31D) validates the same struct. Show what our recomp left there. */
              if (st && (nid==0x87630976u || nid==0x22AAB31Du)) {
                  extern void ppu_guest_callstack(const char*);
                  ppu_guest_callstack(nid==0x87630976u?"CREATE-nid":"INIT-nid");
                  extern uint8_t* vm_base; uint32_t s3=(uint32_t)ctx->gpr[3];
                  #define _RW(o) ((vm_base[s3+(o)]<<24)|(vm_base[s3+(o)+1]<<16)|(vm_base[s3+(o)+2]<<8)|vm_base[s3+(o)+3])
                  /* Full task-descriptor dump: +0xC state(need FF), +0xE type, +0x74/+0x7C
                   * handles (the helper 0x3000b140 does an atomic on *(+0x74)+0xda8 -> if 0,
                   * garbage), +0x4/+0x7 stamp preconds. */
                  fprintf(stderr, "  [state] struct@0x%08X:", s3);
                  for (uint32_t o=0; o<0x80; o+=16) {
                      fprintf(stderr, " |+%02X:", o);
                      for (uint32_t k=0;k<16;k+=4) fprintf(stderr, "%08X ", _RW(o+k));
                  }
                  fprintf(stderr, "\n    +0C=%02X(need FF) +0E=%02X +74=%08X +7C=%08X\n",
                      vm_base[s3+0xC], vm_base[s3+0xE], _RW(0x74), _RW(0x7C));
                  /* The helper 0x3000b140 does a bitmap atomic on taskset(+0x74)+0xda8 --
                   * the task-slot free bitmap CreateTaskset should have initialized. Dump it. */
                  uint32_t ts = _RW(0x74);
                  if (ts >= 0x40000000u && ts < 0x50000000u) {
                      #define _RT(o) ((vm_base[ts+(o)]<<24)|(vm_base[ts+(o)+1]<<16)|(vm_base[ts+(o)+2]<<8)|vm_base[ts+(o)+3])
                      fprintf(stderr, "    taskset@0x%08X +0xda8 slot-bitmap: %08X %08X %08X %08X | +0x00:%08X +0x08:%08X\n",
                          ts, _RT(0xda8), _RT(0xdac), _RT(0xdb0), _RT(0xdb4), _RT(0x00), _RT(0x08));
                      #undef _RT
                  }
                  #undef _RW
              }
            }
            /* YDKJ_FORCEATTR (test): the create-task nid 0x87630976 (libsre 0x300158C4)
             * STATs because the task-attr struct(r3)+0xC != 0xFF -- the game runs create
             * before the attr-init (0x22AAB31D) that stamps it (a game-side vtable ordering
             * mis-lift). Force +0xC=0xFF here to test whether the task then creates + the
             * workload attaches + the cri decode runs (papering the ordering to probe the
             * NEXT gate). */
            if (nid==0x87630976u && getenv("YDKJ_FORCEATTR")) {
                extern uint8_t* vm_base; uint32_t s3=(uint32_t)ctx->gpr[3];
                if (vm_base[s3+0xC]!=0xFF) { vm_base[s3+0xC]=0xFF;
                    static int _f=0; if((_f < 4 && _f++ < 4)) fprintf(stderr,"[FORCEATTR] forced struct 0x%08X +0xC=0xFF before create-task\n",s3); }
            }
            /* YDKJ_GUESTINIT: the create-task (0x87630976) runs BEFORE the game's own
             * init of its task descriptor (r3), so descriptor+0xC != 0xFF -> STAT. Eagerly
             * invoke the REAL init (0x22AAB31D) on the descriptor first via the guest-caller
             * (ppu_guest_call runs it in a scratch ctx, so the create's args survive). This
             * does the FULL init incl. the task-slot alloc syscall -- unlike the raw +0xC
             * force (FORCEATTR) that hung -- then create proceeds against a valid descriptor. */
            if (nid==0x87630976u && getenv("YDKJ_GUESTINIT")) {
                extern uint8_t* vm_base; uint32_t desc=(uint32_t)ctx->gpr[3];
                /* YDKJ_GUESTINIT_CRI: scope the eager-init to the CRI/movie create only
                 * (taskset r4=0x40131000); leave the audio create (r4=0x4000C900) to its
                 * tolerated STAT so the legal screen still renders while we test the movie. */
                uint32_t _ts=(uint32_t)ctx->gpr[4];
                if (getenv("YDKJ_GUESTINIT_CRI") && _ts!=0x40131000u) { /* skip audio */ }
                else if (vm_base[desc+0xC]!=0xFF) {
                    uint32_t iopd = prx_resolve_export(0x22AAB31Du);
                    static int _g=0; if((_g < 6 && _g++ < 6)) fprintf(stderr,"[GUESTINIT] pre-init descriptor 0x%08X via 0x22AAB31D (opd=0x%08X) before create-task\n", desc, iopd);
                    if (iopd) { ppu_guest_call(iopd, desc, 1, 8, 0x398, 0, 0, 0, 0);
                        if(_g<=6) fprintf(stderr,"[GUESTINIT] after pre-init: descriptor 0x%08X +0xC=0x%02X\n", desc, vm_base[desc+0xC]); }
                }
            }
            /* CRI_ATTR: the real task-add libsre_func_30012310 (nid 0x1D46FEDF) STATs
             * 0x80410902 unless *(u32*)(r5+0)==1 -- r5 is the task-attribute struct the
             * game builds on the stack. Dump it to see how the game left it. */
            if (nid==0x1D46FEDFu && getenv("SPURS_TRACE")) {
                extern uint8_t* vm_base; uint32_t a5=(uint32_t)ctx->gpr[5], a4=(uint32_t)ctx->gpr[4];
                #define _RD(b,o) ((vm_base[(b)+(o)]<<24)|(vm_base[(b)+(o)+1]<<16)|(vm_base[(b)+(o)+2]<<8)|vm_base[(b)+(o)+3])
                static int _a=0; if((_a < 2 && _a++ < 2)) fprintf(stderr,
                    "[CRI_ATTR] task-add r3(taskset)=0x%08X r4=0x%08X r5(attr)=0x%08X r6(elf)=0x%08X\n"
                    "           attr[0..0x1C]= %08X %08X %08X %08X %08X %08X %08X %08X  (attr[0] must be 1)\n",
                    (uint32_t)ctx->gpr[3],a4,a5,(uint32_t)ctx->gpr[6],
                    _RD(a5,0),_RD(a5,4),_RD(a5,8),_RD(a5,0xC),_RD(a5,0x10),_RD(a5,0x14),_RD(a5,0x18),_RD(a5,0x1C));
                #undef _RD
            }
            /* cellSpursEventFlagAttachLv2EventQueue (0x22AAB31D) validates the
             * event flag at r3 and returns CELL_SPURS_CORE_ERROR_PERM (0x80410909)
             * unless the direction byte at +0xE is 1 (SPU2PPU) or 3 (ANY2ANY) --
             * the check is plainly visible in lifted libsre at 0x30015AB4.
             *
             * YDKJ attaches a flag that _cellSpursEventFlagInitialize (0x5EF96465)
             * never ran on: the title imports that NID but never calls it, so +0xE
             * holds whatever the allocation left. Those four PERMs are why the
             * title shuts the taskset down without ever creating a task, which is
             * why no workload is ever READY and the SPU kernel has nothing to run.
             *
             * Logged whenever SPURS_TRACE is on. YDKJ_EVFLAG_DIR=<1|3> stamps a
             * valid direction to find the NEXT gate -- a probe, not a fix: the real
             * answer is to make the title's own event-flag init run. */
            if (nid == 0x22AAB31Du) {
                extern uint8_t* vm_base;
                uint32_t ef = (uint32_t)ctx->gpr[3];
                if (vm_base && ef) {
                    uint8_t dir = vm_base[ef + 0xE];
                    static int _el = 0;
                    if (getenv("SPURS_TRACE") && _el < 8) { _el++;
                        fprintf(stderr, "[EVFLAG] attach flag=0x%08X +0C=%02X +0D=%02X "
                                        "+0E=%02X (needs 1 or 3)\n",
                                ef, vm_base[ef+0xC], vm_base[ef+0xD], dir);
                        fflush(stderr); }
                    const char* _ed = getenv("YDKJ_EVFLAG_DIR");
                    /* YDKJ_EVFLAG_INIT=1: run Sony's OWN initializer on the flag
                     * rather than stamping bytes. Stamping +0xE only walks to the
                     * next zero field -- it turned PERM (0x80410909) into
                     * NULL_POINTER (0x80410911) -- because these flags are wholly
                     * uninitialised, not one byte short.
                     *
                     * _cellSpursEventFlagInitialize (0x5EF96465, libsre 0x30015758)
                     * is imported by the title and exported by libsre, but never
                     * called: r3=spurs, r4=taskset, r5=eventFlag, r6=clearMode,
                     * r7=direction (five args: r3..r7, confirmed from libsre 0x30015760). Same eager-init trick as
                     * YDKJ_GUESTINIT above. Direction from YDKJ_EVFLAG_DIR (3 =
                     * ANY2ANY by default; 1 = SPU2PPU).
                     *
                     * MEASURED: this does write the struct (+0C=FF +0D=00 +0E=03),
                     * but it makes things WORSE, and the reason is informative.
                     * 0x22AAB31D is itself the claim step: it lwarx's the byte at
                     * +0xC, returns STAT if it is already 0xFF, and otherwise
                     * stamps 0xFF to claim the flag. Pre-running 0x5EF96465 sets
                     * +0xC=0xFF first, so the claim then sees its own stamp.
                     *
                     * Error walk, direction-stamp only vs eager-init:
                     *   nothing      -> 0x80410909 PERM          (+0xE == 0)
                     *   DIR only     -> 0x80410911 NULL_POINTER  (a later field is 0)
                     *   eager init   -> 0x8041090F STAT          (self-inflicted)
                     * So DIR-only is the furthest, and the real gap is that the
                     * title never fills +0xD/+0xE and the pointer field the claim
                     * dereferences. That code is title-side, not libsre. */
                    if (getenv("YDKJ_EVFLAG_INIT") && dir != 1 && dir != 3) {
                        extern uint32_t g_ydkj_real_spurs_ea, g_ydkj_real_taskset_ea;
                        uint32_t iopd = prx_resolve_export(0x5EF96465u);
                        uint32_t want = (_ed && _ed[0] == (char)49) ? 1u : 3u;
                        static int _ei = 0;
                        if (iopd) {
                            if ((_ei < 6 && _ei++ < 6)) {
                                fprintf(stderr, "[EVFLAG] eager _cellSpursEventFlagInitialize"
                                                " flag=0x%08X spurs=0x%08X taskset=0x%08X dir=%u\n",
                                        ef, g_ydkj_real_spurs_ea, g_ydkj_real_taskset_ea, want);
                                fflush(stderr); }
                            ppu_guest_call(iopd, g_ydkj_real_spurs_ea, g_ydkj_real_taskset_ea,
                                           ef, 0, want, 0, 0, 0);
                            if (_ei <= 6) {
                                fprintf(stderr, "[EVFLAG] after init: +0C=%02X +0D=%02X +0E=%02X\n",
                                        vm_base[ef+0xC], vm_base[ef+0xD], vm_base[ef+0xE]);
                                fflush(stderr); }
                        } else if ((_ei < 2 && _ei++ < 2)) {
                            fprintf(stderr, "[EVFLAG] 0x5EF96465 not resolvable via the PRX registry\n");
                        }
                    }
                    if (_ed && dir != 1 && dir != 3) {
                        vm_base[ef + 0xE] = (uint8_t)((_ed[0] == (char)49) ? 1 : 3);
                        static int _es = 0;
                        if ((_es < 4 && _es++ < 4)) {
                            fprintf(stderr, "[EVFLAG] stamped +0E=%u on 0x%08X\n",
                                    vm_base[ef+0xE], ef);
                            fflush(stderr); }
                    }
                }
            }
            uint32_t _cap_ts = (nid==0x87630976u) ? (uint32_t)ctx->gpr[4] : 0; /* taskset EA before the call clobbers r4 */
            ctx->gpr[2] = toc;            /* libsre's own TOC */
            ctx->ctr    = code;
            /* FLOW_REENTRY_ISO: the libsre fn re-enters lifted guest code at the PPU
             * caller's r1; if it (or a frameless mid-entry inside it) runs at an
             * overlapping frame, its stores clobber the caller's live frame (the
             * deserializer this-ptr corruption). Drop r1 to a fresh guard slice so the
             * re-entered frame can never overlap the caller. Args are in regs (ABI);
             * results go via r3 / guest pointers, so isolating the frame is safe. */
            /* Default ON: without isolation the libsre fn runs at the caller's r1 and
             * its prologue `std r2,40(r1)` clobbers the caller's reserved TOC slot at
             * 0x28(r1) -> caller reloads r2=0 -> null TOC -> func_002B03AC spin -> no
             * draws. Isolating r1 to a fresh slice keeps the caller frame intact.
             * Opt out with YDKJ_NO_REENTRY_ISO=1. */
            { static int _ri=-1; if(_ri<0){ const char* e=getenv("YDKJ_NO_REENTRY_ISO"); _ri = (e && e[0]=='1') ? 0 : 1; }
              if(_ri){ uint64_t _sr1=ctx->gpr[1]; ctx->gpr[1]=(ctx->gpr[1]-0x1000)&~0xFull;
                ps3_indirect_call(ctx); ctx->gpr[1]=_sr1; }
              else ps3_indirect_call(ctx); }       /* -> registered lifted libsre fn; r3=ret */
            /* A real PRX serving this import is a different implementation of it,
             * so it gets its own prefix rather than reading as the HLE stub. */
            HLE_MSF("prx:0x%08X", nid);   /* v221B */
            { static int64_t st=-2; if(st==-2){const char*e=getenv("SPURS_TRACE"); st=e?1:0;}
              if (st) fprintf(stderr, "[SPURSTRACE] nid=0x%08X RETURNED r3=0x%08X\n",
                  nid, (uint32_t)ctx->gpr[3]);
              /* After a create-task (0x87630976), scan the taskset TaskInfo array to see
               * WHICH taskId the real libsre create actually populated (elf!=0). Our
               * CRI_INTERP dispatch hardcodes task 0; if create used a different slot we'd
               * read task 0's empty elf=0. _cap_ts was the r4 taskset before the call. */
              /* YDKJ_CRI_CREATE_OK: the cri caller func_00331DA4 checks create's return
               * and BAILS on the STAT (0x8041090F) -> it never calls the ELF-carrying init
               * (0x22AAB31D, r6=0x004F5F80 = movie image 22) that actually sets up the task.
               * Force ONLY create's return value to success -- leave the descriptor pristine
               * (unlike FORCEATTR/GUESTINIT, which mutate +0xC and make the real ELF-init
               * STAT as already-init) -- so the game proceeds to the ELF-init on a clean
               * descriptor. Scoped to the cri taskset (0x40131000). */
              if (nid==0x87630976u && _cap_ts==0x40131000u && (uint32_t)ctx->gpr[3]==0x8041090Fu
                  && getenv("YDKJ_CRI_CREATE_OK")) {
                  ctx->gpr[3]=0; static int _co=0;
                  if((_co < 2 && _co++ < 2)) fprintf(stderr,"[CRI_CREATE_OK] forced cri create return 0 (descriptor pristine) so ELF-init can run\n");
              }
              extern uint64_t vm_read64(uint64_t a);
              if (st && nid==0x87630976u && _cap_ts) {
                  fprintf(stderr,"[TSDUMP] taskset 0x%08X after create (r3=0x%08X): ready=%08X.%08X run=%08X.%08X\n",
                      _cap_ts,(uint32_t)ctx->gpr[3],
                      vm_read32(_cap_ts+0x10),vm_read32(_cap_ts+0x14),
                      vm_read32(_cap_ts+0x00),vm_read32(_cap_ts+0x04));
                  for (uint32_t t=0;t<16;t++){ uint32_t ti=_cap_ts+0x80+t*48;
                      uint64_t elf=vm_read64(ti+0x10);
                      if (elf) fprintf(stderr,"[TSDUMP]   task %u: elf=0x%llX args=%08X %08X %08X %08X ctx=0x%llX\n",
                          t,(unsigned long long)elf,vm_read32(ti+0),vm_read32(ti+4),vm_read32(ti+8),vm_read32(ti+12),
                          (unsigned long long)vm_read64(ti+0x18)); }
              } }
            /* cellSpursInitialize (0xACFC8DBC) just returned -> the CellSpurs
             * instance is now populated; spawn the lifted SPURS SPU kernel against
             * it (flОw libsre never calls group_start; spawning during init reads
             * an empty context and recurses to a stack overflow). Defined weak
             * at the top of this file, so a build without flow_spurs_kernel.c
             * links and this call is a no-op. */
            if (nid == 0xACFC8DBCu) {
                if (getenv("FLOW_SPURSKERNEL"))
                    flow_spurs_kernel_spawn_postinit();
            }
            return;
        }
    }

    for (uint32_t i = hle_ctx_first(nid); i < g_ctx_count; i++)
        if (g_ctx[i].nid == nid) {
            HLE_MSF("hle:%s", g_ctx[i].name);   /* v221B */
            /* Record the name here too. This loop dispatches every
             * ps3_hle_register_ctx handler -- which is the whole sysPrxForUser
             * and CRT surface: spinlocks, lwmutex, thread and fs ops -- and it
             * returned without touching g_last_hle_name or the in-flight slot.
             * So for a title wedged anywhere in that surface the watchdog named
             * whichever TABLE handler ran last instead, with total confidence.
             *
             * Guitar Hero III wedges in sys_spinlock_unlock and was reported as
             * "cellPadInit", which for a game that needs a guitar controller is
             * a very convincing wrong answer to chase. */
            g_last_hle_name = g_ctx[i].name;
            { unsigned t = (unsigned)ctx->thread_id;
              if (t < PS3_HLE_INFLIGHT_MAX) g_hle_inflight[t * 8] = g_ctx[i].name; }
            g_ctx[i].fn(ctx);
            { unsigned t = (unsigned)ctx->thread_id;
              if (t < PS3_HLE_INFLIGHT_MAX) g_hle_inflight[t * 8] = nullptr; }
            return;
        }

    ps3_nid_entry* e = hle_nid_cached(nid);   /* v221B (was: g_hle_inited ? ps3_nid_table_find(&g_hle_nids, nid) : nullptr) */
    if (!e || !e->handler) {
        /* Recorded before the diagnostic paths below, several of which return
         * early. An import moving between resolved and unresolved is exactly the
         * kind of change the gate exists to catch. */
        HLE_MSF("hle:unresolved:0x%08X", nid);   /* v221B */
        /* YDKJ_TUNERFIX: sysPrxForUser 0xE0998DBF is the profiler-presence query called
         * by libsre _cellSpursIsLaunchedFromTuner (0x3000D318). On a normal (non-tuner)
         * run it must return 0x8001112E ("profiler not loaded"); an unresolved-NID error
         * instead trips the usertrace.c:123 assert AND makes the fn return "launched=1",
         * so the caller does tuner/trace setup that fails with CELL_SPURS_CORE_ERROR_STAT
         * -> the SPURS task workload never attaches -> no movie decode. Return not-loaded. */
        if (nid == 0xE0998DBFu && getenv("YDKJ_TUNERFIX")) {
            ctx->gpr[3] = (uint64_t)(int64_t)(int32_t)0x8001112E;
            static int _tn = 0; if ((_tn < 3 && _tn++ < 3))
                fprintf(stderr, "[TUNERFIX] sysPrxForUser 0xE0998DBF -> 0x8001112E (profiler not loaded)\n");
            return;
        }
        static int logged = 0;
        if (logged < 40) { fprintf(stderr, "[hle] unresolved NID 0x%08X\n", nid); logged++; }
        /* cellSaveData call-shape capture: dump r3-r10 + resolve r7/r8 as OPD
         * callbacks (statCallback/fileCallback) to learn the cellSaveDataAutoLoad2
         * protocol so it can be implemented. */
        /* YDKJ_SAVEDATA: minimal cellSaveDataAutoLoad2 (NID 0xCDC6AEFD). The game
         * auto-loads its "BLUS30569-AUTO-" save; unimplemented = null completion =
         * state never transitions. Implement the no-save/new-user path: invoke the
         * game's statCallback (r8 OPD) with a CellSaveDataStatGet{isNewData=1}, honor
         * its result, return CELL_SAVEDATA_RET_OK(0). Legit HLE (real first-run behavior). */
        if (nid==0xCDC6AEFDu) { static int _sdi=-1; if(_sdi<0)_sdi=getenv("YDKJ_SAVEDATA")?1:0;
          if(_sdi){ static int _once=0; if((_once < 2 && _once++ < 2)){
            uint32_t statCb=(uint32_t)ctx->gpr[8];               /* statCallback OPD */
            uint32_t SC=0x02000000u, SG=0x02000100u, SS=0x02000900u; /* scratch structs */
            for(uint32_t a=0x02000000u;a<0x02001000u;a+=4) vm_write32(a,0);
            /* CellSaveDataStatGet: hddFreeSizeKB@0, isNewData@4, dir@8(dirStat), getParam@0x40 */
            vm_write32(SG+0x00, 0x100000);   /* hddFreeSizeKB */
            vm_write32(SG+0x04, 1);          /* isNewData = 1 (no existing save) */
            /* copy dirName ("BLUS30569-AUTO-") into dir.dirName @ 0x08+0x18=0x20 */
            { uint32_t src=(uint32_t)ctx->gpr[5]; for(int i=0;i<31;i++){ uint32_t w=vm_read32((src+i)&~3u); uint8_t b=(w>>((3-((src+i)&3))*8))&0xFF; vm_write32((SG+0x20+i)&~3u, (vm_read32((SG+0x20+i)&~3u) & ~(0xFFu<<((3-((SG+0x20+i)&3))*8))) | ((uint32_t)b<<((3-((SG+0x20+i)&3))*8))); if(!b)break; } }
            fprintf(stderr,"[SAVEDATA-HLE] cellSaveDataAutoLoad2: calling game statCallback OPD=0x%08X (isNewData=1)\n",statCb);
            uint64_t r=ppu_guest_call(statCb, SC, SG, SS, 0, 0, 0, 0, 0);
            int32_t cbres=(int32_t)vm_read32(SC+0x00);
            fprintf(stderr,"[SAVEDATA-HLE] statCallback returned r3=0x%llX cbResult->result=%d -> returning OK\n",(unsigned long long)r,cbres);
            ctx->gpr[3]=0; /* CELL_SAVEDATA_RET_OK */
            return;
          } } }
        if (nid==0xCDC6AEFDu || nid==0x27CB8BC2u) { static int _sd=0; if((_sd < 3 && _sd++ < 3)){
            extern uint32_t vm_read32(uint64_t);
            uint32_t r7=(uint32_t)ctx->gpr[7], r8=(uint32_t)ctx->gpr[8];
            uint32_t r7c=r7?vm_read32(r7):0, r8c=r8?vm_read32(r8):0;
            fprintf(stderr,"[SAVEDATA] nid=0x%08X r3=0x%08X r4=0x%08X r5=0x%08X r6=0x%08X r7(statCb OPD)=0x%08X->code=func_%08X r8(fileCb OPD)=0x%08X->code=func_%08X r9=0x%08X r10=0x%08X\n",
                nid,(uint32_t)ctx->gpr[3],(uint32_t)ctx->gpr[4],(uint32_t)ctx->gpr[5],(uint32_t)ctx->gpr[6],r7,r7c,r8,r8c,(uint32_t)ctx->gpr[9],(uint32_t)ctx->gpr[10]);
            /* if r4 is a dirName string, dump it */
            uint32_t r4=(uint32_t)ctx->gpr[4]; if(r4>0x10000&&r4<0x10000000){ char nm[32]; for(int i=0;i<31;i++){uint32_t b=vm_read32((r4+i)&~3u); nm[i]=(char)((b>>((3-((r4+i)&3))*8))&0xFF); if(!nm[i])break;} nm[31]=0; fprintf(stderr,"[SAVEDATA]   r4 dirName='%s'\n",nm); } }
        }
        /* YDKJ_NETOFFLINE: unresolved network NIDs (sys_net/cellHttp/cellSysutil)
         * default r3=0 (fake success) -> the game stores a NULL handle as an object
         * and later virtual-calls it -> the 0xC708C708 null-vtable crash. Return a
         * negative error instead so the game's online-content check takes its
         * graceful OFFLINE-FAILURE path and proceeds with the local Persistent.zip. */
        { static int _no=-1; if(_no<0)_no=getenv("YDKJ_NETOFFLINE")?1:0;
          if(_no){ switch(nid){
            case 0x139A9E9Bu: case 0x9FB6228Eu: case 0x05893E7Cu:
            case 0x52AAC4FAu: case 0x9638F766u: case 0x522180BCu:
              ctx->gpr[3] = 0x80010002u; /* generic failure (net unavailable) */
              return;
          } } }
        ctx->gpr[3] = 0;   /* CELL_OK-ish so the game keeps going */
        return;
    }
    g_last_hle_name = e->name;
    HLE_MSF("hle:%s", e->name);   /* v221B */
    { unsigned t = (unsigned)ctx->thread_id;
      if (t < PS3_HLE_INFLIGHT_MAX) g_hle_inflight[t * 8] = e->name; }
    if (nid == 0xD0B1D189u /*cellGcmSetTile*/ || nid == 0xDC09357Eu /*SetDisplayBuffer*/) {
        static int _g=0; if ((_g < 8 && _g++ < 8))
            fprintf(stderr, "[hle-trace] %s lr=0x%08X cia=0x%08X r3..r8=%08X %08X %08X %08X %08X %08X\n",
                    e->name, (uint32_t)ctx->lr, (uint32_t)ctx->cia,
                    (uint32_t)ctx->gpr[3],(uint32_t)ctx->gpr[4],(uint32_t)ctx->gpr[5],
                    (uint32_t)ctx->gpr[6],(uint32_t)ctx->gpr[7],(uint32_t)ctx->gpr[8]);
    }
    hle_generic fn = (hle_generic)e->handler;
    uint64_t r = fn(ctx->gpr[3], ctx->gpr[4], ctx->gpr[5], ctx->gpr[6],
                    ctx->gpr[7], ctx->gpr[8], ctx->gpr[9], ctx->gpr[10]);
    ctx->gpr[3] = r;   /* PPC return value */
    if (s_hle_quick > 0) hq_learn(nid, fn, e->name);
    /* PS3_HLE_PTRCHECK: the guest stores HLE return values as guest pointers, so
     * an HLE returning a value outside guest RAM (>= 0x10000000) that is not a
     * CELL_ERROR code (0x8001xxxx / 0x8002xxxx) is leaking a truncated HOST
     * pointer. It surfaces much later as an unresolved indirect call with no hint
     * of where it came from, which is why it is worth checking for directly. */
    { static int _pl=-1; if(_pl<0)_pl=getenv("PS3_HLE_PTRCHECK")?1:0;
      if(_pl){ uint32_t rv=(uint32_t)r;
        if(rv>=0x10000000u && (rv & 0xFFFF0000u)!=0x80010000u && (rv & 0xFFFF0000u)!=0x80020000u){
          static int _n=0; if((_n < 40 && _n++ < 40)) fprintf(stderr,"[PTRLEAK] NID 0x%08X %s returned 0x%08X (out-of-guest-RAM host ptr?)\n",
            nid, e->name?e->name:"?", rv); } } }
}

/* Populated by the generated registration unit (gen_hle_nids.py). A build without it
 * still links (no HLE registered -> imports log + return 0). With MSVC linking this is
 * not a weak definition: older clang-cl (15) makes lld-link report it as a duplicate. */
#ifdef _MSC_VER
extern "C" void ppu_hle_register_all(void);
extern "C" __attribute__((used)) void ppu_hle_register_none(void) {}
#pragma comment(linker, "/alternatename:ppu_hle_register_all=ppu_hle_register_none")
#else
extern "C" void ppu_hle_register_all(void) __attribute__((weak));
extern "C" void ppu_hle_register_all(void) {}
#endif

extern "C" void ppu_hle_init(void)
{
    ppu_hle_register_all();

    /* The generated registration unit is per-game and easy to leave out: the
     * weak stub above means a build without it links and starts, then fails
     * later and somewhere else. Say so here, once, at the point where it is
     * still obvious what to do about it. */
    if (ps3_hle_count() == 0) {
        fprintf(stderr,
            "\n[ps3] WARNING: no HLE handlers are registered.\n"
            "  ppu_hle_register_all() is the weak do-nothing stub, so every firmware\n"
            "  import will return 0 and the first indirect call through one lands on\n"
            "  the import stub's own instruction word (a bare address like 0x39800000\n"
            "  is `li r12,0`, not a function).\n"
            "  Generate the table and add it to the build:\n"
            "      python tools/gen_hle_nids.py --all --out src/gen/ppu_hle_nids.cpp\n"
            "  See docs/GETTING_STARTED.md.\n\n");
        fflush(stderr);
    }
}

/* v213 HLESTAT=1 (research): main-thread (tid 1) HLE calls per NID -- count and inclusive time -- every 10 s as
 * [HLESTAT], plus the main thread's indirect-call count (ppu_loader.cpp g_icall_main). Off = one load + branch. */
extern "C" volatile unsigned long long g_icall_main;
volatile unsigned long long g_icall_main = 0;
extern "C" int g_hlestat_on;
int g_hlestat_on = -1;
static struct { uint32_t nid; const char* name; unsigned long long n, cyc; } s_hs[512];
/* 2026-12-19: sys_lwmutex_lock / unlock are most of the main thread's HLE calls, and the general dispatch (guards, trace
 * switches, two table lookups) cost more than the handlers. When every diagnostic this path would serve is off, take an
 * uncontended lock / unlock directly: pump, caller's TOC slot and result as ps3_hle_call_impl leaves them.
 * HLE_QUICK=0 = old. Decided after the first 20000 calls: by then the PRXs are loaded. */
extern "C" int ps3_lwm_quick(ppu_context* ctx, int lock);
extern "C" int ps3_lwm_quick_ok(void);
static void hle_quick_decide(void)
{
    static volatile long n = 0;
    if (_InterlockedIncrement(&n) != 20000) return;
    static const char* const diag[] = { "HLE_BT_EVERY", "PS3_HLE_TRACE", "PS3_HLE_TRACE_AT", "PS3_HLE_ARGS", "PS3_MILESTONE_OUT", "FLOW_NOSPILL", "DEP_TRACE" };
    const char* e = getenv("HLE_QUICK");
    int ok = !(e && *e == '0') && !hle_fz_needed() && ps3_lwm_quick_ok() &&
             !prx_resolve_export(0x1573DC3Fu) && !prx_resolve_export(0x1BC200F4u);
    for (const char* d : diag) { const char* v = getenv(d); if (v && *v && *v != '0') ok = 0; }
    fprintf(stderr, "[HLE] short way for free lwmutexes: %s (HLE_QUICK=0 = off)\n", ok ? "ON" : "off");
    s_hle_quick = ok;
}
extern "C" int g_hle_nolock; int g_hle_nolock = 0;
extern "C" void ps3_hle_call(uint32_t nid, ppu_context* ctx)
{
    if (__builtin_expect(g_hle_nolock, 0) && (nid == 0x1573DC3Fu || nid == 0x1BC200F4u)) { ctx->gpr[3] = 0; return; }   /* offline replay: one thread, locks as another thread left them */
    if ((nid == 0x1573DC3Fu || nid == 0x1BC200F4u) && ctx && s_hle_quick) {
        if (s_hle_quick < 0) hle_quick_decide();
        else {
            gcm_pump_if();
            if (ps3_lwm_quick(ctx, nid == 0x1573DC3Fu)) { vm_write64(ctx->gpr[1] + 0x28, ctx->gpr[2]); return; }
        }
    }
    if (__builtin_expect(PS3_FT_ON(), 0) && ctx) {   /* PS3_FTRACE: HLE calls that block (lwcond/lwmutex/...) */
        const uint64_t t0 = ps3_ft_now();
        ps3_hle_call_impl(nid, ctx);
        ps3_ft_span_min(PS3_FT_SYSCALL, (uint32_t)ctx->thread_id, nid, 1, t0, ps3_ft_now());
        return;
    }
    if (__builtin_expect(g_hlestat_on < 0, 0)) { const char* e = getenv("HLESTAT"); g_hlestat_on = (e && *e == '1'); }
    if (!g_hlestat_on || !ctx || ctx->thread_id != 1) {
        if (HleQuick& q = hq_slot(nid); __atomic_load_n(&q.nid, __ATOMIC_ACQUIRE) == nid && nid && ctx && q.prx == prx_export_registry_count()) {
            const uint64_t toc = ctx->gpr[2], sp = ctx->gpr[1]; const unsigned t = (unsigned)ctx->thread_id;
            if ((ctx->thread_id & ~0xFull) != 0x5AF0u) gcm_pump_if();
            if (t < PS3_HLE_INFLIGHT_MAX) g_hle_inflight[t * 8] = q.name;
            ctx->gpr[3] = q.fn(ctx->gpr[3], ctx->gpr[4], ctx->gpr[5], ctx->gpr[6], ctx->gpr[7], ctx->gpr[8], ctx->gpr[9], ctx->gpr[10]);
            ctx->gpr[2] = toc; vm_write64(sp + 0x28, toc); if (t < PS3_HLE_INFLIGHT_MAX) g_hle_inflight[t * 8] = nullptr;
            return;
        }
        ps3_hle_call_impl(nid, ctx); return;
    }
    const unsigned long long t0 = __rdtsc();
    ps3_hle_call_impl(nid, ctx);
    const unsigned long long dt = __rdtsc() - t0;
    unsigned h = (nid * 2654435761u) >> 23;
    for (unsigned k = 0; k < 512; k++, h = (h + 1) & 511) {
        if (s_hs[h].nid == nid || s_hs[h].nid == 0) {
            if (!s_hs[h].nid) { s_hs[h].nid = nid; }
            if (!s_hs[h].name && g_last_hle_name) s_hs[h].name = g_last_hle_name;
            s_hs[h].n++; s_hs[h].cyc += dt; break; }
    }
    static unsigned long long s_last = 0, s_hz = 0;
    const unsigned long long now = __rdtsc();
    if (!s_hz) { LARGE_INTEGER f, q0, q1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&q0);
        const unsigned long long c0 = __rdtsc(); do QueryPerformanceCounter(&q1); while (q1.QuadPart - q0.QuadPart < f.QuadPart / 50);
        s_hz = (__rdtsc() - c0) * (unsigned long long)f.QuadPart / (unsigned long long)(q1.QuadPart - q0.QuadPart); s_last = now; }
    if (now - s_last > 10 * s_hz) {
        const double win = (double)(now - s_last) / (double)s_hz; s_last = now;
        unsigned long long tn = 0, tc = 0; int idx[512]; int m = 0;
        for (int i = 0; i < 512; i++) if (s_hs[i].n) { tn += s_hs[i].n; tc += s_hs[i].cyc; idx[m++] = i; }
        for (int a = 0; a < m; a++) for (int b = a + 1; b < m; b++) if (s_hs[idx[b]].cyc > s_hs[idx[a]].cyc) { int t = idx[a]; idx[a] = idx[b]; idx[b] = t; }
        fprintf(stderr, "[HLESTAT] main thread, %.1f s: %llu HLE calls (%.0f/s), %.1f%% of wall inside them; %llu indirect calls (%.0f/s)\n",
                win, tn, tn / win, 100.0 * (double)tc / (double)s_hz / win, g_icall_main, g_icall_main / win);
        for (int a = 0; a < m && a < 18; a++) { const int i = idx[a];
            fprintf(stderr, "[HLESTAT]   0x%08X %-28s %8.0f/s  avg %6.2f us  %5.2f%% of wall\n", s_hs[i].nid, s_hs[i].name ? s_hs[i].name : "?",
                    s_hs[i].n / win, 1e6 * (double)s_hs[i].cyc / (double)s_hz / (double)s_hs[i].n, 100.0 * (double)s_hs[i].cyc / (double)s_hz / win); }
        for (int i = 0; i < 512; i++) { s_hs[i].n = 0; s_hs[i].cyc = 0; }
        g_icall_main = 0;
    }
}
