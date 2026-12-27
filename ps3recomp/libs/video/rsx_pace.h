/* rsx_pace.h (part of rsx_d3d12_backend.c) -- even steps between the pictures while a frame rate limit is set.
 * The limiter (infamous_clock_probe.h) lets the game's frames BEGIN evenly. Until a frame is ready it takes now a little more, now a
 * little less time, so the pictures reached the screen up to a few ms early or late. Here a picture that is early waits for its turn.
 * The turns follow the slowest frames by themselves: a late picture moves all later turns back, and they come forward again by a
 * thousandth of a frame each. So nothing is held longer than the frames really differ, and never more than PACE_HOLD_MS or a fifth of a
 * frame. Not without a limit. With VSync it works
 * for a limit below the screen's rate; at a higher one Present itself waits, every picture is late for its turn here and none is held. FRAME_PACE=0 = off, 2 = on and off in turns of
 * 10 s (tests). */
#define PACE_HOLD_MS 2.5
static double pace_ms(void) { static LARGE_INTEGER f; LARGE_INTEGER t; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return (double)t.QuadPart * 1000.0 / (double)f.QuadPart; }
typedef struct { double last, sum; unsigned n; float d[4096]; } PaceStat;
static void pace_stat(PaceStat* s, double t)
{
    const double d = t - s->last; s->last = t;
    if (d <= 0.0 || d > 100.0 || s->n >= 4096) return;
    s->d[s->n++] = (float)d; s->sum += d;
}
static void pace_stat_print(PaceStat* s, const char* what)
{
    if (s->n < 50) { s->n = 0; s->sum = 0; return; }
    const double m = s->sum / s->n; double a = 0; unsigned o5 = 0, o1 = 0;
    for (unsigned i = 0; i < s->n; i++) { const double e = fabs(s->d[i] - m); a += e; o5 += e > 0.5; o1 += e > 1.0; }
    fprintf(stderr, "[PACE] %s: %u frames of %.3f ms, off by %.3f ms on average, %.1f %% by more than 0.5 ms, %.1f %% by more than 1 ms%c", what, s->n, m, a / s->n, 100.0 * o5 / s->n, 100.0 * o1 / s->n, 10);
    s->n = 0; s->sum = 0;
}
static void pace_present(int vsync)   /* render thread, right before Present */
{
    extern volatile int g_ui_fps_cap; extern void uiov_frame_shown(double ms);
    static int mode = -1, tel = 0; if (mode < 0) { const char* e = getenv("FRAME_PACE"); mode = e && *e ? atoi(e) : 1; e = getenv("PS3_TELEM"); tel = e && *e == '1'; }
    static double turn = 0; double t = pace_ms(); static double block = 0; static int arm = 1; const double ready = t;
    if (mode == 2 && !block) block = t;
    if (g_ui_fps_cap >= 20 && mode && arm) {
        const double p = 1000.0 / g_ui_fps_cap, most = p * 0.2 < PACE_HOLD_MS ? p * 0.2 : PACE_HOLD_MS;
        if (turn < t) turn = t; else if (turn > t + most) turn = t + most;
        while (turn - t > 0.0) { if (turn - t > 1.6) Sleep(1); else if (turn - t > 0.15) SwitchToThread(); else YieldProcessor(); t = pace_ms(); }
        turn += p * 0.999;
    } else turn = 0;
    if (tel) {
        static PaceStat a, b; static double said = 0; pace_stat(&a, ready); pace_stat(&b, t);
        if (!said) said = t;
        if (t - said > 10000.0) { char w[64]; snprintf(w, sizeof w, "ready (limit %d%s)", g_ui_fps_cap, arm && mode ? "" : ", even steps off"); pace_stat_print(&a, w); pace_stat_print(&b, "shown"); said = t; if (mode == 2) arm ^= 1; }
    }
    if (!vsync) uiov_frame_shown(t);
}
