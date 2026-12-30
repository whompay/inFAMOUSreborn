/* rsx_reflex.h (part of rsx_d3d12_backend.c) -- less delay between controller and picture, setting LOW_LATENCY: 0 off, 1 our own late start
 * of a frame (rx_jit, any card), 2 with NVIDIA Reflex on top, 3 Reflex with boost.
 * The Reflex functions live in the graphics driver (nvapi64.dll); numbers and structures below are the ones NVIDIA publishes in its NVAPI
 * headers (github.com/NVIDIA/nvapi, MIT licence, Copyright NVIDIA CORPORATION & AFFILIATES). On other cards the menu
 * does not offer 2 and 3.
 * A frame has the same number everywhere: the main thread counts them where the game takes its frame time (rsx_reflex_sim_start, called by
 * infamous_clock_probe.h; the driver may let it sleep there, before the input is read), the flip word in the command stream carries the
 * lowest five bits to the walker, and the walker hands the number to the render thread with the batch that is presented.
 * RX_TEST=1: delay from a stick movement to the first picture in which the camera moves; RX_AB=0,1,..: those settings in turns. */
typedef unsigned char NvB;
typedef struct { u32 version; NvB on, boost; u32 min_us; NvB markers, minq; u8 rsvd[30]; } NvSleepMode;
typedef struct { u32 version; u64 frame; int type; u64 rsvd0; u8 rsvd[56]; } NvMarker;
typedef struct { u64 id, input, sim0, sim1, sub0, sub1, pre0, pre1, drv0, drv1, osq0, osq1, gpu0, gpu1; u32 gpu_us, gpuframe_us; u64 cam; u32 xcopy, ai; u8 rsvd[104]; } NvFrameRep;
typedef struct { u32 version; NvFrameRep f[64]; u8 rsvd[32]; } NvLatency;
#define NV_VER(t) ((u32)sizeof(t) | 1u << 16)
_Static_assert(sizeof(NvSleepMode) == 44 && sizeof(NvMarker) == 88 && sizeof(NvLatency) == 15400, "NVAPI structures");
enum { NVM_SIM0, NVM_SIM1, NVM_SUB0, NVM_SUB1, NVM_PRE0, NVM_PRE1 };
volatile int g_set_reflex = 0;                         /* settings menu */
static int (*s_nv_mode)(void*, void*); static int (*s_nv_sleep)(void*); static int (*s_nv_mark)(void*, void*); static int (*s_nv_lat)(void*, void*);
static volatile LONG s_rx_st = 0;                      /* 0 not tried, 1 there, -1 not */
static volatile u32 s_rx_frame = 0;                    /* the frame the main thread is in */
static volatile u32 s_rx_fifo = 0; static u32 s_rx_batch = 0, s_rx_shown = 0; static int s_rx_live = 0, s_rx_test = -1; static volatile int s_rx_note_ab = -1;   /* RX_AB values + 8: FLIP_NOW on for that turn */

static void rx_open(void)   /* once, when the device is there */
{
    s_rx_st = -1;
    HMODULE h = LoadLibraryExA("nvapi64.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    void* (*q)(unsigned) = h ? (void* (*)(unsigned))(void*)GetProcAddress(h, "nvapi_QueryInterface") : NULL;
    int (*ini)(void) = q ? (int (*)(void))q(0x0150e828u) : NULL;
    if (ini && ini() == 0) {
        s_nv_mode = (int (*)(void*, void*))q(0xac1ca9e0u); s_nv_sleep = (int (*)(void*))q(0x852cd1d2u);
        s_nv_mark = (int (*)(void*, void*))q(0xd9984c05u); s_nv_lat = (int (*)(void*, void*))q(0x1a587f9cu);
        NvSleepMode m; memset(&m, 0, sizeof m); m.version = NV_VER(NvSleepMode);
        if (s_nv_mode && s_nv_sleep && s_nv_mark && s_nv_mode(s_d3d.device, &m) == 0) s_rx_st = 1;
    }
    fprintf(stderr, "[REFLEX] %s%c", s_rx_st > 0 ? "available" : "not available (needs an NVIDIA card and a driver with Reflex)", 10);
}
int rsx_reflex_available(void) { return s_rx_st > 0; }
static int rx_marks(void) { return s_rx_st > 0 && (g_set_reflex > 0 || s_rx_test > 0); }
static void rx_mark(int type, u32 frame)
{
    NvMarker m; memset(&m, 0, sizeof m); m.version = NV_VER(NvMarker); m.frame = frame; m.type = type;
    s_nv_mark(s_d3d.device, &m);
}
/* ---- the same idea for the waiting inside this program ----
 * The main thread runs ahead: its frame then waits for the render thread, for the GPU, for VSync -- with input that gets old. Every
 * presented frame notes how long it waited (rx_wait). The main thread starts a new frame where the last known one started, plus the
 * frames in between, plus that waiting less a reserve: the waiting goes, the limiting part keeps its work. Nothing waits = no sleep.
 * Only waiting for the frame before counts. A busy frame is drawn in several batches, and the later ones wait for the earlier ones of
 * the same frame: a later start does not shorten that, it would only make every frame longer than the last. RX_LOG=1: a line per second. */
#define RX_RESERVE_MS 1.0
#define RX_PN 25u
#define RX_WN 8u
static double s_rx_t0[64]; static double s_rx_waits = 0, s_rx_w3[3]; static volatile double s_rx_slept, s_rx_drv; static volatile u32 s_rx_nin; static volatile LONG s_rx_seq = 0;
static struct { u32 frame; double wait, period; } s_rx_done;
static int s_rx_first = 1, s_rx_rfirst = 1; static double s_rx_own = 0; static u32 s_rx_nb = 0;   /* the batch being handed over / drawn is the first of its frame */
static void rx_wait(int what, double ms)   /* walker while the render thread is idle, or the render thread */
{
    s_rx_w3[what] += ms;
    if (what == 0 ? s_rx_first : what == 1 ? s_rx_rfirst : 1) s_rx_waits += ms; else s_rx_own += ms;
}
static void rx_batch(int presented) { s_rx_rfirst = s_rx_first; s_rx_first = presented; s_rx_nb++; }   /* walker, render thread idle: this batch goes over */
static void rx_done(double t)   /* render thread: presented */
{
    static double last = 0, pd[RX_PN], wd[RX_WN]; static u32 lf = 0, i = 0; const u32 f = s_rx_batch;
    if (f == lf) return;
    const u32 df = f - lf;   /* the game can count several frames for one picture (loading, story pictures): the step is that of one frame */
    pd[i % RX_PN] = (t - last) / (df > 0 && df < 9 ? df : 1); wd[i % RX_WN] = s_rx_waits; i++;
    last = t; lf = f; if (i < RX_PN) { s_rx_waits = 0; return; }
    /* the usual step between two pictures (the middle one of the last RX_PN), and the shortest waiting of the last RX_WN frames: with the
     * last frame's or an average the whole chain could settle at a slower beat, some frames waiting, others late */
    double so[RX_PN], w = wd[0]; for (u32 a = 0; a < RX_PN; a++) { u32 b = a; for (; b && so[b - 1] > pd[a]; b--) so[b] = so[b - 1]; so[b] = pd[a]; }
    for (u32 a = 1; a < RX_WN; a++) if (wd[a] < w) w = wd[a];
    { static int on = -1; if (on < 0) { const char* e = getenv("RX_LOG"); on = e && *e == '1'; }
      if (on) { static double t0, lw, sl; static u32 n, f0; lw += w; n++; if (!t0) t0 = t;
        if (t - t0 > 1000.0) { fprintf(stderr, "[RXLOG] %.1f fps, usual step %.2f ms, waits for the frame before %.2f, inside the frame %.2f, slept %.2f ms, %.2f batches, %.2f frames per picture%c",
            n * 1000.0 / (t - t0), so[RX_PN / 2], lw / n, s_rx_own / n, (s_rx_slept - sl) / n, (double)s_rx_nb / n, (double)(f - f0) / n, 10); f0 = f; t0 = t; lw = 0; n = 0; s_rx_own = 0; s_rx_nb = 0; sl = s_rx_slept; } } }
    InterlockedIncrement(&s_rx_seq); s_rx_done.frame = f; s_rx_done.wait = w; s_rx_done.period = so[RX_PN / 2]; InterlockedIncrement(&s_rx_seq); s_rx_waits = 0;
}
static void rx_jit(void)   /* main thread */
{
    u32 k; double w, per; LONG a; int tries = 0;
    do { a = s_rx_seq; k = s_rx_done.frame; w = s_rx_done.wait; per = s_rx_done.period; } while (((a & 1) || a != s_rx_seq) && ++tries < 100);
    const u32 n = s_rx_frame + 1u - k; if (!k || !per || !n || n > 8u) return;
    /* Two frames are under way, so counting from frame k alone times the even and the odd frames apart from each other: their steps drift into
     * long, short, long, and the usual step then takes the long ones and grows without anything waiting (seen: 150 ms). So never later than one
     * step after the frame right before this one. Nothing waited at all: the delay is too long, back faster when frames are long */
    const double back = w < 0.2 && per * 0.1 > RX_RESERVE_MS ? per * 0.1 : RX_RESERVE_MS, a1 = s_rx_t0[k & 63u] + n * per, a2 = s_rx_t0[s_rx_frame & 63u] + per;
    double to = (a1 < a2 ? a1 : a2) + w - back, t = pace_ms(); const double t1 = t; s_rx_nin = s_rx_nin + n;
    if (to > t + per * 1.5) to = t + per * 1.5;
    while (to - t > 0.0) { if (to - t > 1.6) Sleep(1); else if (to - t > 0.1) SwitchToThread(); else YieldProcessor(); t = pace_ms(); }
    s_rx_slept = s_rx_slept + (t - t1);
}
/* main thread, start of a frame, before the frame rate limit waits */
void rsx_reflex_sleep(void)
{
    if (g_set_reflex >= 4) rx_jit();
    if (!s_rx_st || s_rx_st < 0) return;
    static int cur = 0; const int v = g_set_reflex, want = v >= 4 ? v - 4 : v;   /* 0 off, 4 ours, 5 ours + Reflex, 6 ours + Reflex with boost; tests: 1, 2 Reflex alone */
    if (want != cur) {
        NvSleepMode m; memset(&m, 0, sizeof m); m.version = NV_VER(NvSleepMode); m.on = want > 0; m.boost = want == 2; m.markers = want > 0;
        const int r = s_nv_mode(s_d3d.device, &m); cur = want;
        fprintf(stderr, "[REFLEX] %s (%d)%c", want > 1 ? "on + boost" : want ? "on" : "off", r, 10);
    }
    if (cur > 0) { const double t = pace_ms(); s_nv_sleep(s_d3d.device); s_rx_drv = s_rx_drv + (pace_ms() - t); }
}
/* main thread, after the limit: from here on the game reads its input */
void rsx_reflex_sim_start(void) { const u32 f = s_rx_frame + 1u; s_rx_t0[f & 63u] = pace_ms(); s_rx_frame = f; if (rx_marks()) rx_mark(NVM_SIM0, f); }
/* main thread: the game asks for the flip. Returns the frame's lowest five bits for the flip word */
unsigned rsx_reflex_frame_now(void) { return s_rx_frame; }
unsigned rsx_reflex_sim_end(void) { const u32 f = s_rx_frame; static u32 last; if (f != last && rx_marks()) rx_mark(NVM_SIM1, f); last = f; return f & 31u; }
void rsx_reflex_fifo_flip(unsigned lo) { const u32 c = s_rx_frame; s_rx_fifo = c - ((c - lo) & 31u); }   /* walker */
static void rx_handoff(void) { s_rx_batch = s_rx_fifo; }                                               /* walker, render thread idle */
static void rx_submit_begin(void)   /* render thread: a batch that is presented starts */
{
    if (!s_rx_st && s_d3d.device) rx_open();
    s_rx_live = rx_marks() && (LONG)(s_rx_batch - s_rx_shown) > 0;
    if (s_rx_live) rx_mark(NVM_SUB0, s_rx_batch);
}
/* ---- RX_TEST ---- */
static volatile double s_rxt_t = 0, s_rxt_poll = 0; static volatile int s_rxt_dir = 0; static unsigned s_rxt_seed = 12345;
int rsx_reflex_test_stick(void)   /* main thread, each pad read: right stick, left/right; -1 = no test */
{
    if (s_rx_test < 0) { const char* e = getenv("RX_TEST"); s_rx_test = e && *e == '1'; }
    if (!s_rx_test) return -1;
    static double next = 0, stop = 0; static int d = 1; const double t = pace_ms();
    if (!next) next = t + 1500.0;
    if (!s_rxt_dir && t >= next) { d = -d; s_rxt_poll = t; s_rxt_t = next; MemoryBarrier(); s_rxt_dir = d; stop = next + 180.0; }   /* moved at "next"; the game sees it at this read */
    if (s_rxt_dir && t >= stop) { s_rxt_seed = s_rxt_seed * 1103515245u + 12345u; next = t + 650.0 + (double)((s_rxt_seed >> 16) % 3000u) * 0.1; s_rxt_dir = 0; }
    return s_rxt_dir > 0 ? 255 : s_rxt_dir < 0 ? 0 : 128;
}
static struct { double sum, sq, poll; unsigned n, frames; double ms, x[6]; double p[8]; unsigned pn; } s_rxs[8];
static int s_rx_ab[8], s_rx_abn = 0, s_rx_abi = 0;
static void rxt_frame(double t)   /* render thread, right after Present returned */
{
    static float prev[3]; static int have = 0; static double taken = 0, last = 0, turn = 0, said = 0; float m[16];
    if (rsx_dlss_exec_cam(m)) have++; if (have < 600) { have = have > 0 ? have : 0; turn = said = 0; last = 0; return; }   /* the world is there and settled */
    if (!turn) { turn = said = t; const char* e = getenv("RX_AB"); while (e && *e && s_rx_abn < 8) { s_rx_ab[s_rx_abn++] = atoi(e); e = strchr(e, ','); if (e) e++; } if (s_rx_abn) { g_set_reflex = s_rx_ab[0] & 7; s_rx_note_ab = s_rx_ab[0] >> 3; } }
    const int k = s_rx_abn ? s_rx_abi : 0; const int settled = t - turn > 1500.0;
    if (last && settled) { s_rxs[k].frames++; s_rxs[k].ms += t - last; } last = t;
    if (rsx_dlss_exec_cam(m)) {
        float d = 0; const float l = sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]) + 1e-9f, c[3] = { m[0] / l, m[1] / l, m[2] / l };
        for (int i = 0; i < 3; i++) { d += fabsf(c[i] - prev[i]); prev[i] = c[i]; }
        const double t0 = s_rxt_t;
        if (have && s_rxt_dir && t0 != taken && d > 0.0004f) {
            taken = t0; const double v = t - t0;
            if (settled && t0 > turn + 1500.0 && v < 300.0) { s_rxs[k].sum += v; s_rxs[k].sq += v * v; s_rxs[k].poll += s_rxt_poll - t0; s_rxs[k].n++; }
        }
    }
    { static double b[6]; const double c[6] = { s_rx_w3[0], s_rx_w3[1], s_rx_w3[2], s_rx_slept, s_rx_drv, s_rx_nin }; for (int i = 0; i < 6; i++) { if (settled) s_rxs[k].x[i] += c[i] - b[i]; b[i] = c[i]; } }
    if (t - turn > 8000.0) {
        static NvLatency L; memset(&L, 0, sizeof L); L.version = NV_VER(NvLatency);
        if (s_nv_lat && s_rx_st > 0 && s_nv_lat(s_d3d.device, &L) == 0)
            for (int i = 0; i < 64; i++) { const NvFrameRep* f = &L.f[i]; if (!f->id || !f->sim0 || f->gpu1 <= f->sim0 || f->gpu1 - f->sim0 > 200000) continue;
                const u64 a[8] = { f->sim1, f->sub0, f->sub1, f->pre0, f->pre1, f->gpu0, f->gpu1, f->sim0 + f->gpu_us }; for (int j = 0; j < 8; j++) s_rxs[k].p[j] += ((double)a[j] - (double)f->sim0) / 1000.0; s_rxs[k].pn++; }
        turn = t; if (s_rx_abn) { s_rx_abi = (s_rx_abi + 1) % s_rx_abn; g_set_reflex = s_rx_ab[s_rx_abi] & 7; s_rx_note_ab = s_rx_ab[s_rx_abi] >> 3; }
    }
    if (t - said > 8100.0 * (s_rx_abn ? s_rx_abn : 1)) {
        said = t;
        for (int i = 0; i < (s_rx_abn ? s_rx_abn : 1); i++) if (s_rxs[i].n) {
            const double a = s_rxs[i].sum / s_rxs[i].n, pn = s_rxs[i].pn ? s_rxs[i].pn : 1;
            fprintf(stderr, "[RXTEST] setting %d: stick to picture %.2f ms (+-%.2f, %u times; read after %.2f), %.1f fps | from the frame's start: flip asked %.1f, drawing starts %.1f, ends %.1f, present %.1f-%.1f, GPU %.1f-%.1f (busy %.1f) | per frame: waits render thread %.2f, GPU %.2f, VSync %.2f, our sleep %.2f, driver sleep %.2f, frames under way %.1f%c",
                    s_rx_abn ? s_rx_ab[i] : g_set_reflex, a, sqrt(fmax(0.0, s_rxs[i].sq / s_rxs[i].n - a * a) / s_rxs[i].n), s_rxs[i].n, s_rxs[i].poll / s_rxs[i].n, 1000.0 * s_rxs[i].frames / s_rxs[i].ms,
                    s_rxs[i].p[0] / pn, s_rxs[i].p[1] / pn, s_rxs[i].p[2] / pn, s_rxs[i].p[3] / pn, s_rxs[i].p[4] / pn, s_rxs[i].p[5] / pn, s_rxs[i].p[6] / pn, s_rxs[i].p[7] / pn, s_rxs[i].x[0] / s_rxs[i].frames, s_rxs[i].x[1] / s_rxs[i].frames, s_rxs[i].x[2] / s_rxs[i].frames, s_rxs[i].x[3] / s_rxs[i].frames, s_rxs[i].x[4] / s_rxs[i].frames, s_rxs[i].x[5] / s_rxs[i].frames, 10); }
    }
}
static double s_rx_tp;
static void rx_present_begin(void) { s_rx_tp = pace_ms(); if (s_rx_live) { rx_mark(NVM_SUB1, s_rx_batch); rx_mark(NVM_PRE0, s_rx_batch); } }
static void rx_present_end(void) { rx_done(pace_ms()); if (s_rx_live) { rx_mark(NVM_PRE1, s_rx_batch); s_rx_shown = s_rx_batch; s_rx_live = 0; } if (s_rx_test > 0) rxt_frame(pace_ms()); }
