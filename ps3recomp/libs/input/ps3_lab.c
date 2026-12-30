/* local: LIVE_AB (include/ps3emu/ps3_lab.h). Lives next to cellPad.c, whose bench route drives it. */
#include "../../runtime/platform/win32_compat.h"
#include "../../include/ps3emu/ps3_lab.h"
#include "../../include/ps3emu/ps3_jobrec.h"
#include "../../include/ps3emu/ps3_ftrace.h"
#include <tlhelp32.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

volatile int g_lab_on, g_lab_arm, g_lab_main, g_lab_rf, g_lab_walk, g_lab_wid[PS3_LAB_WIDS], g_lab_job, g_lab_job_pct, g_lab_pm, g_lab_opt = -1, g_lab_chr, g_lab_far;   /* g_lab_chr: chr:<pct>, the characters' tasks (anim_par.cpp) */
volatile int g_lab_sw, g_lab_mc, g_lab_hot; static volatile int s_burn; static int s_burn_max;
volatile long long g_lab_ticks[PS3_LAB_WIDS], g_lab_run[PS3_LAB_WIDS], g_lab_added[PS3_LAB_NADD];
volatile long g_lab_jobs[PS3_LAB_WIDS][3];
volatile long long g_lab_mod[PS3_LAB_ARMS][64][2];   /* per setting and job module (overlay id - 200): ticks, jobs */

typedef struct { char name[96]; char off[4][40]; int noff, main, rf, walk, wid[PS3_LAB_WIDS], job, job_pct, rec, pm, opt, chr, far_, sw, burn, mc, hot; } lab_arm;   /* opt: mask + 1, 0 = not given */
typedef struct { float ms; int arm, key, point; float job[PS3_LAB_WIDS], run[PS3_LAB_WIDS], add[PS3_LAB_NADD], cpu, mainc; } lab_rec;   /* cpu, mainc: CPU time of the process / the main thread since the last frame */
enum { LAB_MAXREC = 120000 };
static lab_arm s_arm[PS3_LAB_ARMS]; static int s_narm;
static volatile long s_init;
static lab_rec* s_rec; static int s_nrec;
static int s_order[PS3_LAB_ARMS], s_pos, s_block_ms = 500;
static unsigned long long s_next, s_rng;
static double s_ms_per_tick;

static int lab_parse_part(lab_arm* a, const char* p)
{
    int id, pct;
    if (!strcmp(p, "base")) return 1;
    if (!strcmp(p, "rec")) { a->rec = 1; return 1; }
    if (sscanf(p, "all:%d", &pct) == 1 && pct >= 0) { for (int w = 0; w < PS3_LAB_WIDS; w++) a->wid[w] = pct; a->main = a->rf = a->walk = pct; return 1; }
    if (!strncmp(p, "off=", 4) && p[4] && strlen(p + 4) < sizeof a->off[0] && a->noff < 4) { strcpy(a->off[a->noff++], p + 4); return 1; }
    if (sscanf(p, "w%d:%d", &id, &pct) == 2 && id >= 0 && id < PS3_LAB_WIDS && pct >= 0) { a->wid[id] = pct; return 1; }
    if (sscanf(p, "job%d:%d", &id, &pct) == 2 && id > 0) { a->job = id; a->job_pct = pct; return 1; }
    if (sscanf(p, "opt:%d", &pct) == 1 && pct >= 0) { a->opt = pct + 1; return 1; }
    if (sscanf(p, "chr:%d", &pct) == 1 && pct >= 0) { a->chr = pct; return 1; }
    if (sscanf(p, "far:%d", &pct) == 1 && pct >= 0) { a->far_ = pct; return 1; }   /* infamous-recomp/main_far.h */
    if (sscanf(p, "sw:%d", &pct) == 1 && pct >= 0) { a->sw = pct; return 1; }
    if (sscanf(p, "hot:%d", &pct) == 1 && pct >= 0 && pct < 65536) { a->hot = pct + 1; return 1; }   /* workloads whose idle lanes stay in the round */
    if (sscanf(p, "mc:%d", &pct) == 1 && pct >= 0) { a->mc = pct + 1; return 1; }
    if (sscanf(p, "burn:%d", &pct) == 1 && pct >= 0 && pct <= 16) { a->burn = pct; if (pct > s_burn_max) s_burn_max = pct; return 1; }
    if (sscanf(p, "pause:%d", &pct) == 1 && pct >= 0 && pct <= 16) { a->burn = -pct; if (pct > s_burn_max) s_burn_max = pct; return 1; }
    if (sscanf(p, "pm:%d", &pct) == 1 && pct >= 0) { a->pm = pct; return 1; }
    if (sscanf(p, "main:%d", &pct) == 1 && pct >= 0) { a->main = pct; return 1; }
    if (sscanf(p, "rf:%d", &pct) == 1 && pct >= 0) { a->rf = pct; return 1; }
    if (sscanf(p, "walk:%d", &pct) == 1 && pct >= 0) { a->walk = pct; return 1; }
    return 0;
}
static void lab_parse(void)
{
    const char* e = getenv("LIVE_AB");
    while (e && *e && s_narm < PS3_LAB_ARMS) {
        lab_arm* a = &s_arm[s_narm]; memset(a, 0, sizeof *a);
        size_t n = strcspn(e, ","); if (n >= sizeof a->name) n = sizeof a->name - 1;
        memcpy(a->name, e, n); a->name[n] = 0;
        e += strcspn(e, ","); if (*e) e++;
        char t[96]; strcpy(t, a->name); int ok = t[0] != 0;
        for (char* p = t; p && *p; ) { char* q = strchr(p, '+'); if (q) *q++ = 0; if (!lab_parse_part(a, p)) { ok = 0; fprintf(stderr, "[LAB] cannot read '%s' in setting '%s'\n", p, a->name); } p = q; }
        if (ok) { fprintf(stderr, "[LAB] setting %d: %s\n", s_narm, a->name); s_narm++; }
    }
    if (s_narm < 2) { if (s_narm) fprintf(stderr, "[LAB] LIVE_AB needs two settings or more: off\n"); s_narm = 0; }
    { const char* m = getenv("LIVE_AB_MS"); if (m && atoi(m) >= 50) s_block_ms = atoi(m); }
}
static void lab_init(void)   /* any thread may come first */
{
    if (__atomic_load_n(&s_init, __ATOMIC_ACQUIRE) == 2) return;
    long z = 0;
    if (__atomic_compare_exchange_n(&s_init, &z, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { lab_parse(); g_lab_quiet = s_narm > 0; __atomic_store_n(&s_init, 2, __ATOMIC_RELEASE); }
    else while (__atomic_load_n(&s_init, __ATOMIC_ACQUIRE) != 2) Sleep(0);
}
int ps3_lab_offmask(const char* name)
{
    lab_init();
    int m = 0;
    for (int i = 0; i < s_narm; i++) for (int k = 0; k < s_arm[i].noff; k++) if (strstr(name, s_arm[i].off[k])) m |= 1 << i;
    if (m) fprintf(stderr, "[LAB] %s switches (mask 0x%X)\n", name, m);
    return m;
}
int ps3_lab_uses_main(void)
{
    lab_init();
    for (int i = 0; i < s_narm; i++) if (s_arm[i].main) return 1;
    return 0;
}
volatile int g_lab_quiet;
static void lab_apply(int i)
{
    static const lab_arm none = {0};
    const lab_arm* a = i >= 0 ? &s_arm[i] : &none;
    for (int w = 0; w < PS3_LAB_WIDS; w++) g_lab_wid[w] = a->wid[w];
    g_lab_job = a->job; g_lab_job_pct = a->job_pct; g_lab_pm = a->pm; g_lab_chr = a->chr; g_lab_far = a->far_; g_lab_sw = a->sw; g_lab_mc = a->mc; g_lab_hot = a->hot; s_burn = a->burn; g_lab_opt = a->opt - 1;
    g_lab_main = a->main; g_lab_rf = a->rf; g_lab_walk = a->walk;
    g_lab_arm = i >= 0 ? i : 0;
    ps3_jobrec_arm(a->rec);
    int q = i < 0 || a->noff || a->main || a->rf || a->walk || a->job || a->rec || a->pm;
    for (int w = 0; w < PS3_LAB_WIDS; w++) q |= a->wid[w] != 0;
    g_lab_quiet = q;
}
/* burn: / pause: threads: each looks every ~20 us whether it is wanted */
static DWORD WINAPI lab_burn_main(LPVOID p)
{
    const int me = (int)(size_t)p; volatile double keep = 1.0;
    for (;;) {
        const int b = s_burn;
        if (me < b) { double x = keep; for (int i = 0; i < 20000; i++) x = x * 0.999999 + 1e-6; keep = x; }
        else if (me < -b) { for (int i = 0; i < 400; i++) YieldProcessor(); }
        else Sleep(1);
    }
}
static void lab_next(void)
{
    if (s_pos >= s_narm) {   /* a new round, shuffled */
        for (int i = s_narm - 1; i > 0; i--) {
            s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17;
            const int j = (int)((s_rng >> 20) % (unsigned)(i + 1)), t = s_order[i]; s_order[i] = s_order[j]; s_order[j] = t; }
        s_pos = 0;
    }
    lab_apply(s_order[s_pos++]);
}
/* local: live check while a person plays (MEMCMD "arm <i>"): setting i of LIVE_AB stays in force until the next call;
 * nothing is timed or written. Native off switches, opt: and rec take effect; speed parts are ignored (g_lab_on 0). */
void ps3_lab_live(int i)
{
    lab_init();
    if (i < 0 || i >= s_narm) { fprintf(stderr, "[LAB] live: no setting %d (%d settings)\n", i, s_narm); return; }
    lab_apply(i);
    fprintf(stderr, "[LAB] live: setting %d in force: %s\n", i, s_arm[i].name);
    printf("[memcmd] arm %d = %s\n", i, s_arm[i].name); fflush(stdout);
}
void ps3_lab_start(void)
{
    lab_init();
    if (!s_narm || g_lab_on) return;
    if (!s_rec) s_rec = (lab_rec*)malloc(sizeof(lab_rec) * LAB_MAXREC);
    if (!s_rec) return;
    LARGE_INTEGER f, q0, q1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&q0); const unsigned long long c0 = __rdtsc();
    do QueryPerformanceCounter(&q1); while (q1.QuadPart - q0.QuadPart < f.QuadPart / 100);
    s_ms_per_tick = (double)(q1.QuadPart - q0.QuadPart) * 1000.0 / (double)f.QuadPart / (double)(__rdtsc() - c0);
    s_nrec = 0; s_rng = c0 | 1; s_pos = s_narm; for (int i = 0; i < s_narm; i++) s_order[i] = i;
    for (int w = 0; w < PS3_LAB_WIDS; w++) g_lab_ticks[w] = g_lab_run[w] = 0;
    for (int k = 0; k < PS3_LAB_NADD; k++) g_lab_added[k] = 0;
    static int s_burning; if (!s_burning) for (; s_burning < s_burn_max; s_burning++) CreateThread(NULL, 0, lab_burn_main, (LPVOID)(size_t)s_burning, 0, NULL);
    s_next = GetTickCount64() + (unsigned)s_block_ms;
    lab_next(); g_lab_on = 1;
    fprintf(stderr, "[LAB] on: %d settings, %d ms each\n", s_narm, s_block_ms);
}
void (*volatile g_lab_frame_hook)(double sec);   /* ppu_rec.cpp */
volatile int g_lab_point;   /* route point of the bench (gcm_walkrec.h) */
void ps3_lab_frame(double ms, int key, int point)
{
    g_lab_point = point;
    if (g_lab_frame_hook) { static unsigned long long t0; if (!t0) t0 = GetTickCount64(); g_lab_frame_hook((double)(GetTickCount64() - t0) / 1000.0); }
    if (!g_lab_on || !s_rec) return;   /* no LIVE_AB running (SPU_JOBRING sets g_lab_on by itself) */
    if (s_nrec < LAB_MAXREC) {
        lab_rec* r = &s_rec[s_nrec++];
        r->ms = (float)ms; r->arm = g_lab_arm; r->key = key; r->point = point;
        #define LAB_TAKE(x) (float)((double)__atomic_exchange_n(&(x), 0, __ATOMIC_RELAXED) * s_ms_per_tick)
        for (int w = 0; w < PS3_LAB_WIDS; w++) { r->job[w] = LAB_TAKE(g_lab_ticks[w]); r->run[w] = LAB_TAKE(g_lab_run[w]); }
        for (int k = 0; k < PS3_LAB_NADD; k++) r->add[k] = LAB_TAKE(g_lab_added[k]);
        { static ULONG64 p0, m0; ULONG64 p1 = 0, m1 = 0; QueryProcessCycleTime(GetCurrentProcess(), &p1); QueryThreadCycleTime(GetCurrentThread(), &m1);
          r->cpu = (float)((double)(p1 - p0) * s_ms_per_tick); r->mainc = (float)((double)(m1 - m0) * s_ms_per_tick); p0 = p1; m0 = m1; }
    }
    const unsigned long long now = GetTickCount64();
    if (now >= s_next) { s_next = now + (unsigned)s_block_ms; lab_next(); }
}
void ps3_lab_stop(void)
{
    if (!g_lab_on) return;
    g_lab_on = 0; lab_apply(-1);
    const char* fn = getenv("LIVE_AB_OUT");
    FILE* f = fn && *fn ? fopen(fn, "w") : NULL;
    if (!f) { fprintf(stderr, "[LAB] cannot write LIVE_AB_OUT\n"); return; }
    for (int i = 0; i < s_narm; i++) fprintf(f, "# %d %s\n", i, s_arm[i].name);
    for (int w = 0; w < PS3_LAB_WIDS; w++) if (g_lab_jobs[w][0]) fprintf(f, "#jobs w%d: %ld, %ld closed by the next job, %ld by the end of the run\n", w,
                                                                         g_lab_jobs[w][0], g_lab_jobs[w][1], g_lab_jobs[w][2]);
    for (int i = 0; i < s_narm; i++) {   /* #mod <setting> <frames> then id:jobs:ms per module */
        int n = 0; for (int k = 0; k < s_nrec; k++) n += s_rec[k].arm == i;
        fprintf(f, "#mod %d %d", i, n);
        for (int m = 0; m < 64; m++) if (g_lab_mod[i][m][1]) fprintf(f, " %d:%lld:%.2f", 200 + m, g_lab_mod[i][m][1], (double)g_lab_mod[i][m][0] * s_ms_per_tick);
        fputc('\n', f);
    }
    for (int i = 0; i < s_nrec; i++) {
        const lab_rec* r = &s_rec[i];
        fprintf(f, "%d %.3f %d %d", r->arm, r->ms, r->key, r->point);
        for (int w = 0; w < PS3_LAB_WIDS; w++) fprintf(f, " %.3f", r->job[w]);   /* columns 4.. */
        for (int k = 0; k < PS3_LAB_NADD; k++) fprintf(f, " %.3f", r->add[k]);   /* 20.. */
        for (int w = 0; w < PS3_LAB_WIDS; w++) fprintf(f, " %.3f", r->run[w]);   /* 39.. */
        fprintf(f, " %.3f %.3f", r->cpu, r->mainc);   /* 55, 56 */
        fputc('\n', f);
    }
    fclose(f);
    fprintf(stderr, "[LAB] %d frames written to %s\n", s_nrec, fn);
}

/* Every host thread's CPU time per frame, read by a helper thread of its own so that the main guest thread only sets
 * an event. New threads are looked for once a second. */
enum { THR_MAX = 512 };
static struct { HANDLE h; DWORD id; ULONG64 cyc; } s_thr[THR_MAX]; static int s_nthr; static HANDLE s_thr_ev;
static void thr_scan(void)
{
    typedef LONG (WINAPI *nqit)(HANDLE, int, void*, ULONG, ULONG*);
    static nqit q; if (!q) q = (nqit)(void*)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationThread");
    HANDLE sn = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); if (sn == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te; te.dwSize = sizeof te;
    for (BOOL ok = Thread32First(sn, &te); ok; ok = Thread32Next(sn, &te)) {
        if (te.th32OwnerProcessID != GetCurrentProcessId()) continue;
        int k = 0; while (k < s_nthr && s_thr[k].id != te.th32ThreadID) k++;
        if (k < s_nthr || s_nthr >= THR_MAX) continue;
        HANDLE h = OpenThread(THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID); if (!h) continue;
        s_thr[k].h = h; s_thr[k].id = te.th32ThreadID; QueryThreadCycleTime(h, &s_thr[k].cyc); s_nthr++;
        void* sa = NULL; if (q) q(h, 9, &sa, sizeof sa, NULL);
        fprintf(stderr, "[THR] %d tid %lu prio %d start rva 0x%llX\n", k, te.th32ThreadID, GetThreadPriority(h), (unsigned long long)((char*)sa - (char*)GetModuleHandleA(NULL)));
    }
    CloseHandle(sn);
}
static DWORD WINAPI thr_main(LPVOID p)
{
    (void)p; SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    LARGE_INTEGER f, q0, q1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&q0); const unsigned long long c0 = __rdtsc();
    Sleep(50); QueryPerformanceCounter(&q1);
    const double us = (double)(q1.QuadPart - q0.QuadPart) * 1e6 / (double)f.QuadPart / (double)(__rdtsc() - c0);
    unsigned long long scan = 0, sys0 = 0, own0 = 0; DWORD pf0 = 0;
    for (;;) {
        if (GetTickCount64() - scan > 1000) { thr_scan(); scan = GetTickCount64(); }
        WaitForSingleObject(s_thr_ev, INFINITE);
        const uint64_t t = ps3_ft_now();
        for (int k = 0; k < s_nthr; k++) {
            ULONG64 c = 0; if (!QueryThreadCycleTime(s_thr[k].h, &c)) continue;
            const double d = (double)(c - s_thr[k].cyc) * us; s_thr[k].cyc = c;
            if (d >= 20.0) ps3_ft_span(PS3_FT_THR, (uint32_t)k, (uint32_t)d, 0, t, t);
        }
        PROCESS_MEMORY_COUNTERS m; m.cb = sizeof m; FILETIME a, b, k, u; unsigned long long sys = 0, own = 0;
        #define FT64(x) ((unsigned long long)(x).dwHighDateTime << 32 | (x).dwLowDateTime)
        if (GetSystemTimes(&a, &k, &u)) sys = FT64(k) + FT64(u) - FT64(a);
        if (GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u)) own = FT64(k) + FT64(u);
        if (K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m)) {
            const unsigned long long ds = sys - sys0, dn = own - own0;
            if (pf0) ps3_ft_span(PS3_FT_MEM, 0, m.PageFaultCount - pf0, (uint32_t)((ds > dn ? ds - dn : 0) / 10000u), t, t);
            pf0 = m.PageFaultCount; sys0 = sys; own0 = own; }
    }
}
void ps3_lab_threads(void)
{
    if (!(g_ps3_ft.kinds >> PS3_FT_THR & 1u)) return;
    if (!s_thr_ev) { s_thr_ev = CreateEventA(NULL, FALSE, FALSE, NULL); CreateThread(NULL, 0, thr_main, NULL, 0, NULL); }
    SetEvent(s_thr_ev);
}
