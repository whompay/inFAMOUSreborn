/* rsx_pace.h (part of rsx_d3d12_backend.c) -- even steps between the pictures while a frame rate limit is set.
 * The limiter (infamous_clock_probe.h) lets the game's frames BEGIN evenly. Until a frame is ready it takes now a little more, now a
 * little less time, so the pictures reached the screen up to a few ms early or late. Here a picture that is early waits for its turn.
 * The turns follow the slowest frames by themselves: a late picture moves all later turns back, and they come forward again by a
 * thousandth of a frame each (1 ms a second). So nothing is held longer than the frames really differ. A picture is held at most until
 * PACE_DUE steps after the moment this frame was ready to be drawn: the next one is ready a step after it, so its drawing may begin up to
 * 0.4 of a step late (the render thread has that room under a limit), and nothing adds up. After a late frame the next one can be ready
 * sooner than a step: once it has waited those 0.4 of a step the hold ends. Until 2026-12-28 it was 2.5 ms or a fifth of a frame at most, too little when the camera turns towards the plaza and back (the
 * drawing swings by 8 ms). Not without a limit. With VSync it works
 * for a limit below the screen's rate; at a higher one Present itself waits, every picture is late for its turn here and none is held. FRAME_PACE=0 = off, 3 = the
 * short hold as before, 2 = short and long in turns of 10 s (tests). */
#define PACE_HOLD_MS 2.5
#define PACE_DUE 1.4
#define PACE_BACK 0.001
static double s_pace_rd;   /* when the frame now being drawn was ready for it (walker, written while the render thread is idle) */
static volatile double s_pace_next;   /* since when the frame after it waits for the render thread (walker), 0 = it does not */
static double s_pace_held; /* ms the last picture was held back here: no sign that the main thread runs ahead (rsx_reflex.h) */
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
    static double zmax = 0; static unsigned zover = 0;   /* sleeps that took long */
    static double turn = 0; double t = pace_ms(); static int lng_turn = 0; const double ready = t;
    static double due = PACE_DUE, back = PACE_BACK; static int env = 0;   /* tests: FRAME_PACE_DUE, FRAME_PACE_BACK */
    if (!env) { const char* e = getenv("FRAME_PACE_DUE"); env = 1; if (e && *e) due = atof(e); e = getenv("FRAME_PACE_BACK"); if (e && *e) back = atof(e); }
    if (g_ui_fps_cap >= 20 && mode) {
        const int lng = mode == 1 || (mode == 2 && lng_turn); const double p = 1000.0 / g_ui_fps_cap; double most = p * 0.2 < PACE_HOLD_MS ? p * 0.2 : PACE_HOLD_MS;
        if (lng && s_pace_rd > 0.0) { most = s_pace_rd + p * due - t; if (most < 0.0) most = 0.0; else if (most > p) most = p; }
        if (turn < t) turn = t; else if (turn > t + most) turn = t + most;
        /* asleep for longer: with every processor busy Windows woke this thread up to 15 ms late, behind others of the same rank. So the highest
         * one while it sleeps here, back to its own for the last 1.6 ms (FRAME_PACE_PRIO=0 = not) */
        static int up = -1; if (up < 0) { const char* e = getenv("FRAME_PACE_PRIO"); up = !(e && *e == '0'); }
        const HANDLE me = GetCurrentThread(); int raise = lng && up && turn - t > 1.6; const int was = raise ? GetThreadPriority(me) : 0;
        if (raise) SetThreadPriority(me, THREAD_PRIORITY_TIME_CRITICAL);
        while (turn - t > 0.0) {
            const double nx = lng ? s_pace_next : 0.0; if (nx > 0.0 && t > nx + p * (due - 1.0)) { turn = t; break; }
            if (turn - t > 1.6) { const double z = t; Sleep(1); t = pace_ms(); if (t - z > zmax) zmax = t - z; zover += t - z > 3.0; continue; }
            if (raise) { SetThreadPriority(me, was); raise = 0; }
            if (turn - t > 0.15) SwitchToThread(); else YieldProcessor(); t = pace_ms(); }
        if (raise) SetThreadPriority(me, was);
        turn += p * (lng ? 1.0 - back : 0.999); s_pace_held = lng ? t - ready : 0.0;
    } else turn = s_pace_held = 0;
    if (tel) {
        static PaceStat a, b; static double said = 0; pace_stat(&a, ready); pace_stat(&b, t);
        if (!said) said = t;
        if (t - said > 10000.0) { char w[64]; snprintf(w, sizeof w, "ready (limit %d%s)", g_ui_fps_cap, !mode ? ", even steps off" : mode == 3 || (mode == 2 && !lng_turn) ? ", short hold" : ", long hold"); pace_stat_print(&a, w); snprintf(w, sizeof w, "shown (longest sleep %.1f ms, %u over 3)", zmax, zover); zmax = 0; zover = 0; pace_stat_print(&b, w); said = t; if (mode == 2) lng_turn ^= 1; }
    }
    if (!vsync) uiov_frame_shown(t);
}
