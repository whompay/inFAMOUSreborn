/* ps3_lab.h -- local: LIVE_AB, a speed test that switches its settings inside one run.
 *
 *   LIVE_AB=<setting>,<setting>,...     each setting = parts joined by '+':
 *       base            nothing changed
 *       w<N>:<pct>      every job of SPURS workload N takes pct% longer
 *       job<ID>:<pct>   every job with that overlay id (jobmods_manifest.json index + 200) does
 *       main:<pct>      the main guest thread's own work does (its waits do not)
 *       rf:<pct>        the render thread's work does
 *       walk:<pct>      the FIFO walker does
 *       all:<pct>       all of the above; later parts change single ones (all:30+w6:0). Against all:<pct> alone that
 *                       shows what a faster part would gain. job<ID> may be negative: taken off the w<N> percentage
 *       rec             the job recorder runs (ps3_jobrec.h); not a speed setting
 *       pm:<pct>        the SPURS job dispatcher does (the WWS policy module outside its jobs; not part of all:)
 *       opt:<mask>      rsx_d3d12_backend.c rf_opt(): 1 = RF_SPLIT, 2 = REC_MAP, 4 = no PERF clock reads; 32768 = old draw-command code, 65536 = WALK_LIVE checks here; all defaults = 32699
 *       sw:<mask>       relay 14 parts off: 1 = job dispatcher, 2 = its chaining, 4 = sound thread sleep, 8 = ocean, 16 = draw sort copy, 32 = record search, 64 = short spins, 128 = lane sign-off, 1024 = scenery behind the last picture is drawn (ps3_hide.h), 2048 = the same with nothing collected for it either
 *       mc:<mask>       cores of their own (needs PS3_MAINCORE_MIN_CPUS=0): 1 = main guest thread, 2 = FIFO walker, 4 = render thread, 8 = sound
 *       burn:<n>        n extra threads do arithmetic all the time;  pause:<n>: n extra threads wait in a PAUSE loop
 *       off=<text>      natives whose name contains <text> run the original code (as SPU_NATIVE_OFF)
 *   LIVE_AB_MS=<ms>     time per setting, default 500 (the switch comes at the next frame)
 *   LIVE_AB_OUT=<file>  one line per frame; tools/bench/liveab.py turns it into the effect of every setting
 *
 * While the bench route runs (cellPad.c, BENCH_RAIL) the settings take turns in random order, all of them once per
 * round, so each sees the same scenes and the same machine state. Off by default: every knob below stays 0. */
#ifndef PS3_LAB_H
#define PS3_LAB_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define PS3_LAB_ARMS 24
#define PS3_LAB_WIDS 16
/* the setting in force; written by the main guest thread between two frames */
extern volatile int g_lab_on;                    /* the route runs and LIVE_AB is set */
extern volatile int g_lab_arm;                   /* its index, 0 when off */
extern volatile int g_lab_main, g_lab_rf, g_lab_walk;   /* pct */
extern volatile int g_lab_wid[PS3_LAB_WIDS];            /* pct */
extern volatile int g_lab_job, g_lab_job_pct, g_lab_pm;
extern volatile int g_lab_mc;                    /* mc:<mask> + 1, 0 = not given */
extern volatile int g_lab_hot;                   /* hot:<mask> + 1, 0 = not given: replaces SPURS_HOT_WIDS (cellSpurs.c) */
extern volatile int g_lab_sw;                    /* sw:<mask> */
extern volatile int g_lab_opt;                   /* -1 = as the environment says */
extern volatile int g_lab_quiet;                 /* a setting with something changed is in force: no per-job trace spans */
/* measured meanwhile, ticks since the last frame, all lanes together */
enum { PS3_LAB_MAIN = PS3_LAB_WIDS, PS3_LAB_RF, PS3_LAB_WALK, PS3_LAB_NADD };
extern volatile long long g_lab_ticks[PS3_LAB_WIDS];    /* each workload's jobs, the added time included */
extern volatile long long g_lab_run[PS3_LAB_WIDS];      /* its lane runs that did work, dispatcher included */
extern volatile long long g_lab_added[PS3_LAB_NADD];    /* the time the setting added, per workload / main / rf / walk */
extern volatile long g_lab_jobs[PS3_LAB_WIDS][3];       /* whole run: jobs, left open at the next job, at the run's end */

/* Before each DMA / atomic command (before a job can publish anything): the share of the time since the last one.
 * Does nothing outside a job. Called in every setting, so all pay the same for it. */
void ps3_lab_point_slow(void);
#define PS3_LAB_POINT() do { if (__builtin_expect(g_lab_on, 0)) ps3_lab_point_slow(); } while (0)
static inline void ps3_lab_add(int k, unsigned long long ticks) { if (g_lab_on) __atomic_fetch_add(&g_lab_added[k], (long long)ticks, __ATOMIC_RELAXED); }

int  ps3_lab_offmask(const char* name);          /* bit i: setting i turns native `name` off */
int  ps3_lab_uses_main(void);                    /* some setting slows the main thread */
void ps3_lab_start(void);                        /* the route starts */
void ps3_lab_frame(double ms, int key, int point);      /* once per frame of it */
void ps3_lab_threads(void);                      /* PS3_FTRACE kinds 37, 38: CPU time of every thread, per frame */
void ps3_lab_stop(void);
void ps3_lab_live(int i);                       /* local: MEMCMD "arm <i>": put setting i in force now, outside a route */                         /* it ended: write the file */
#ifdef __cplusplus
}
#endif
#endif
