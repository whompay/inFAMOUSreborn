/* Look-ahead limiter for the final stereo mix. Loud scenes add up to 1.6 times full scale; cutting that off
 * crackles. The volume goes down smoothly over the 64 samples before a peak instead, and comes back in about 0.15 s.
 * Below full scale the samples pass through unchanged, AUDIO_LIM_N - 1 samples (1.3 ms) later. */
#ifndef AUDIO_LIMITER_H
#define AUDIO_LIMITER_H
#include <math.h>
#include <string.h>

#define AUDIO_LIM_N     64          /* a power of two */
#define AUDIO_LIM_CEIL  0.985f
#define AUDIO_LIM_REL   0.00014f    /* per sample: 1 - exp(-1 / (0.15 s * 48000)) */

typedef struct {
    float d[AUDIO_LIM_N][2];        /* the last N samples */
    float g[AUDIO_LIM_N];           /* wanted volume of each */
    float m[AUDIO_LIM_N];           /* lowest wanted volume of the N samples up to each */
    float rel;
    unsigned pos, idle;             /* idle: samples since the volume was last below 1 */
    int ready;
} AudioLimiter;

/* Works on `frames` stereo samples in place. Returns the lowest volume used (1 = nothing to do). */
static float audio_limiter_run(AudioLimiter* L, float* x, unsigned frames)
{
    const unsigned M = AUDIO_LIM_N - 1;
    float low = 1.0f;
    if (!L->ready) {
        memset(L, 0, sizeof *L);
        for (unsigned i = 0; i < AUDIO_LIM_N; i++) L->g[i] = L->m[i] = 1.0f;
        L->rel = 1.0f; L->idle = 2 * AUDIO_LIM_N; L->ready = 1;
    }
    for (unsigned s = 0; s < frames; s++) {
        const unsigned p = L->pos++ & M;
        const float a = fabsf(x[s * 2]), b = fabsf(x[s * 2 + 1]), pk = a > b ? a : b;
        L->rel += (1.0f - L->rel) * AUDIO_LIM_REL;
        if (L->rel > 0.9999f) L->rel = 1.0f;
        if (pk * L->rel > AUDIO_LIM_CEIL) L->rel = AUDIO_LIM_CEIL / pk;
        L->g[p] = L->rel;
        L->d[p][0] = x[s * 2]; L->d[p][1] = x[s * 2 + 1];
        if (L->rel < 1.0f) L->idle = 0; else if (L->idle < 2 * AUDIO_LIM_N) L->idle++;
        float vol = 1.0f;
        if (L->idle < 2 * AUDIO_LIM_N) {
            float mn = 1.0f, sum = 0.0f;
            for (unsigned i = 0; i < AUDIO_LIM_N; i++) if (L->g[i] < mn) mn = L->g[i];
            L->m[p] = mn;
            for (unsigned i = 0; i < AUDIO_LIM_N; i++) sum += L->m[i];
            vol = sum * (1.0f / AUDIO_LIM_N);
            if (vol < low) low = vol;
        } else L->m[p] = 1.0f;
        const unsigned o = (p + 1) & M;     /* the oldest */
        x[s * 2] = L->d[o][0] * vol; x[s * 2 + 1] = L->d[o][1] * vol;
    }
    return low;
}
#endif
