/* The limiter on its own: no sample over full scale, quiet sound unchanged, no steps in the volume.
 * clang-cl /O2 libs/audio/tests/test_audio_limiter.c && test_audio_limiter.exe */
#include "../audio_limiter.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#define N 480000
static float in[N * 2], out[N * 2];
static int bad;
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("FAILED: " __VA_ARGS__); printf("\n"); } } while (0)
static float run(void)
{
    static AudioLimiter L; L.ready = 0; memcpy(out, in, sizeof in); float low = 1.0f;
    for (unsigned i = 0; i < N; i += 256) { const float g = audio_limiter_run(&L, out + i * 2, N - i < 256 ? N - i : 256); if (g < low) low = g; }
    return low;
}
static float peak(const float* x) { float p = 0; for (unsigned i = 0; i < N * 2; i++) if (fabsf(x[i]) > p) p = fabsf(x[i]); return p; }
int main(void)
{
    const unsigned D = AUDIO_LIM_N - 1;
    srand(1);
    for (unsigned i = 0; i < N * 2; i++) in[i] = 0.98f * (rand() / (RAND_MAX * 0.5f) - 1.0f);          /* below full scale */
    CHECK(run() == 1.0f, "quiet noise changed the volume");
    CHECK(!memcmp(out + D * 2, in, (N - D) * 2 * sizeof(float)), "quiet noise is not the same samples");
    for (unsigned i = 0; i < N * 2; i++) in[i] = 3.0f * (rand() / (RAND_MAX * 0.5f) - 1.0f);           /* far too loud */
    run(); CHECK(peak(out) <= AUDIO_LIM_CEIL + 1e-4f, "loud noise: peak %.4f", peak(out));
    memset(in, 0, sizeof in); in[100000] = -2.0f; in[100255 * 2 + 1] = 5.0f; in[0] = 4.0f;                  /* single peaks */
    run(); CHECK(peak(out) <= AUDIO_LIM_CEIL + 1e-4f, "single peaks: peak %.4f", peak(out));
    /* an explosion over a tone, 1.64 at its loudest like in a player's log: volume = out / in has no steps */
    for (unsigned i = 0; i < N; i++) { const float e = i % 96000 < 1000 ? 0 : expf(-(float)(i % 96000 - 1000) / 12000.0f);
        in[i * 2] = in[i * 2 + 1] = (0.44f + 1.2f * e) * sinf(i * 0.03f); }
    const float low = run(); float step = 0, before = 1; unsigned cut = 0;
    for (unsigned i = 0; i + D < N; i++) { if (fabsf(in[i * 2]) > 1.0f) cut++;
        if (fabsf(in[i * 2]) < 0.2f) { before = -1; continue; }
        const float v = out[(i + D) * 2] / in[i * 2]; if (before > 0 && fabsf(v - before) > step) step = fabsf(v - before); before = v; }
    CHECK(peak(out) <= AUDIO_LIM_CEIL + 1e-4f, "explosion: peak %.4f", peak(out));
    CHECK(step < 0.02f, "explosion: the volume jumps by %.4f", step);
    printf("explosion: %u samples were cut before, peak now %.3f, lowest volume %.2f, largest step %.4f\n", cut, peak(out), low, step);
    in[2000] = NAN; run(); CHECK(out[N * 2 - 2] == out[N * 2 - 2], "one bad sample spoils the rest");
    for (unsigned i = 0; i < N * 2; i++) in[i] = 3.0f * (rand() / (RAND_MAX * 0.5f) - 1.0f);
    const clock_t t = clock(); run(); printf("cost at worst: %.2f ms for 1 s of sound\n", (clock() - t) * 1000.0 / CLOCKS_PER_SEC / (N / 48000.0));
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
