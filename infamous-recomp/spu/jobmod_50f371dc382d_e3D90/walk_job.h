/* local: per-job state of the hand-written walker (walk.h), one slot per SPU context; lodx_v231_apply (the first thing
 * a job does) calls walk_new_job, so the planes are converted once per job. Shared by both TUs, like lodx_v233.h. */
#ifndef WALK_JOB_H
#define WALK_JOB_H
#include <immintrin.h>
#include <stdint.h>
#include "ps3emu/ps3_hide.h"
#define WALK_NODES 256
typedef struct __attribute__((aligned(64))) {
    void* volatile ctx;
    uint32_t ready, count, first;                                   /* first = node after the four frustum planes */
    __m128 fx, fy, fz, fd;                                          /* the four frustum planes, by component */
    __m128 plane[WALK_NODES];                                       /* nx ny nz d, host order */
    uint32_t front[WALK_NODES], back[WALK_NODES];                   /* node index; 0 = none */
    int hide; ps3_hide_view hv;                                     /* behind the last picture = not drawn (ps3_hide.h) */
} walk_job;
#define WALK_JOBS 64
#ifdef LODX233_OWNER
walk_job g_walk_jobs[WALK_JOBS];
#else
extern walk_job g_walk_jobs[WALK_JOBS];
#endif
static inline walk_job* walk_job_of(void* ctx)
{
    const unsigned h = (unsigned)((uintptr_t)ctx >> 12) * 2654435761u >> 26;
    for (unsigned i = 0; i < WALK_JOBS; i++) {
        walk_job* j = &g_walk_jobs[(h + i) & (WALK_JOBS - 1)];
        void* c = __atomic_load_n((void**)&j->ctx, __ATOMIC_ACQUIRE);
        if (c == ctx) return j;
        if (!c) { void* z = NULL; if (__atomic_compare_exchange_n((void**)&j->ctx, &z, ctx, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || z == ctx) return j; }
    }
    return NULL;
}
static inline void walk_new_job(void* ctx) { walk_job* j = walk_job_of(ctx); if (j) j->ready = 0; }
#endif
