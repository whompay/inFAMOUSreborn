/* ps3_hide.h -- local: scenery that lies behind the last picture is not drawn.
 *
 * The game hides city scenery only behind a handful of hand-placed blocker boxes. Here every finished picture's depth is shrunk to
 * HIDE_W x HIDE_H tiles on the graphics card (rsx_hide.inl), read back two or three frames later together with the camera it was drawn
 * with, and the world-cull job (jobmod_50f371dc382d, walk.h) asks for each box that passed the game's own test whether all of it lies
 * behind what those tiles show.
 *
 * Nothing may be missing for a frame when the camera or something in front of it moves, so
 *   - the test uses the camera of the picture, not today's: what was behind a wall there still is, seen from there;
 *   - a tile covers nothing where the camera's movement can open a gap beside what it shows (rsx_hide_build.h);
 *   - things that move by themselves (cars, people, the train: rsx_objmv.h knows them) never cover anything;
 *   - boxes may reach beyond the picture's edge only where today's view does not reach farther than the picture did.
 * A camera that turns circles around Cole: in the frames until a picture can be used it goes a metre and more, gaps may open beside
 * everything near, and what turns into view was not on that picture at all. But it comes back to the same place with the same view.
 * So pictures of the last seconds are kept (HIDE_HIST), made ready for any movement of up to HIDE_NEAR, and a job may use the two that
 * were taken where its camera stands now. They may be out of date (a car that stood there has left): they only count where the newest
 * picture shows something in front of the box as well, or where the box is not on it.
 * Only the picture's own view is tested, never the sun's shadow maps. Environment: HIDE_LAST=0 off, HIDE_LOG=1 a line every 2 s,
 * HIDE_CHECK=1 checks every hidden box against the picture of its own frame. LIVE_AB sw:1024 = off. */
#ifndef PS3_HIDE_H
#define PS3_HIDE_H
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <immintrin.h>
#ifdef __cplusplus
extern "C" {
#endif
#define HIDE_W 320
#define HIDE_H 180
#define HIDE_LV 7                       /* 320x180 160x90 80x45 40x23 20x12 10x6 5x3 */
#define HIDE_SLACK 5.0f                 /* cm around each box */
#define HIDE_PICS 8
#define HIDE_HIST 256                   /* kept pictures; 0.3 MB each, of memory only used as far as the camera turns */
#define HIDE_DEAD 8                     /* the oldest ones are given up that many pictures before their memory is used again */
#define HIDE_NEAR 15.0f                 /* cm: a kept picture serves cameras up to this far from where it was taken */
#define HIDE_OLD 3000                   /* ms */
#define HIDE_PX 76848                   /* all levels */
typedef struct { float pos[3]; float n[4][4]; uint32_t serial; } ps3_hide_cam;     /* camera, its four side planes (normals inwards) */
typedef struct {
    float m[16];                        /* camera-relative world -> clip, rows */
    float pos[3];                       /* the camera in the world */
    float n[4][3], ray[4][2][3];        /* its left, right, bottom, top plane, and the two corner directions on each */
    float most[3];                      /* camera movement the tiles allow for */
    float out[4];                       /* how fast unseen things come in on each side, tiles at distance 1 */
    uint32_t frame; int64_t t;          /* rdtsc when it was ready */
    int w[HIDE_LV], h[HIDE_LV];
    float* lv[HIDE_LV];                 /* farthest distance per tile, grown (see above) */
    float* fr[HIDE_LV];                 /* the newest only: distance of the nearest thing per tile, the largest of them per level */
    float* raw;                         /* the newest only: farthest as drawn (HIDE_CHECK) */
} ps3_hide_pic;
extern ps3_hide_pic* volatile g_hide_pic;           /* the newest, NULL = none */
extern ps3_hide_pic g_hide_hist[HIDE_HIST];         /* the kept ones */
typedef struct { float pos[3]; volatile uint32_t ms; } ps3_hide_key;
extern ps3_hide_key g_hide_key[HIDE_HIST];          /* where and when each was taken, close together for the search; ms = 0: not in use */
extern volatile int g_hide_hist_on;                 /* HIDE_KEEP */
extern volatile long g_hide_old[4];                 /* boxes hidden by a kept picture, refused by the newest, jobs with one, with two */
uint32_t ps3_hide_ms(void);                         /* never 0 */
extern volatile int g_lab_sw;                       /* LIVE_AB sw:16384 = without the kept ones (test) */
extern volatile int g_hide_on;                      /* HIDE_LAST */
extern int g_hide_check;
extern volatile int g_hide_mode;                    /* HIDE_MODE, tests: 1 = gaps behind edges not expected */
extern volatile long g_hide_kind[4];                /* jobs: bit 0 blockers in sight, bit 1 a view with an eye */
extern volatile long g_hide_st[8];                  /* boxes tested, hidden, jobs with a picture, jobs without, checked, found visible */
void ps3_hide_cam_now(const ps3_hide_cam* c);       /* a job of the picture's view starts */
void ps3_hide_flip(uint32_t frame);                 /* main thread: the frame's commands are complete */
int  ps3_hide_usable(const ps3_hide_pic* p, const float* pos);      /* fresh, near enough, right frame */
void ps3_hide_note(const float* mn, const float* mx, int by);          /* HIDE_CHECK: this box was left out */
/* per job */
typedef struct { const ps3_hide_pic* p; float tx, ty, tw; uint32_t closed; } ps3_hide_one;
typedef struct { ps3_hide_one o[3]; int n, fits; long tests, hidden, old, refused; } ps3_hide_view;      /* o[0] = the newest (fits = 0: only to check the others), then kept ones */
static inline float hide_dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
/* picture p for camera c: 0 = turned too far, else how well the two views agree (1 = the same) */
static inline float ps3_hide_open(ps3_hide_one* v, const ps3_hide_pic* p, const ps3_hide_cam* c)
{
    float w = 1.f;
    v->p = NULL; v->closed = 0;
    for (int s = 0; s < 4; s++) {       /* does today's view reach beyond the picture on this side? */
        int b = 0; float bd = -2.f;
        for (int k = 0; k < 4; k++) { const float d = hide_dot(p->n[s], c->n[k]); if (d > bd) { bd = d; b = k; } }
        if (bd < 0.9f) return 0.f;      /* turned by more than ~25 degrees */
        if (bd < w) w = bd;
        if (hide_dot(c->n[b], p->ray[s][0]) <= 0.003f && hide_dot(c->n[b], p->ray[s][1]) <= 0.003f) v->closed |= 1u << s;
    }
    v->tx = p->m[3] - hide_dot(p->m, p->pos); v->ty = p->m[7] - hide_dot(p->m + 4, p->pos); v->tw = p->m[15] - hide_dot(p->m + 12, p->pos);
    v->p = p;
    return w;
}
/* c: the job's camera. 0 = no test in this job */
static inline int ps3_hide_begin(ps3_hide_view* v, const ps3_hide_cam* c)
{
    const ps3_hide_pic* p = g_hide_pic;
    memset(v, 0, sizeof *v);
    if (!p || !ps3_hide_usable(p, NULL)) return 0;                  /* off, or nothing recent */
    if (!(ps3_hide_open(&v->o[0], p, c) > 0.f)) return 0;
    v->n = 1; v->fits = ps3_hide_usable(p, c->pos);
    if (g_hide_hist_on && !(g_lab_sw & 16384)) {               /* the kept one with the closest view, and the closest of those that reach farther than it somewhere */
        const uint32_t now = ps3_hide_ms(); ps3_hide_one a[12]; float w[12]; int n = 0, b = -1, e = -1;
        for (int i = 0; i < HIDE_HIST && n < 12; i++) {
            const ps3_hide_key* h = &g_hide_key[i]; const uint32_t t = h->ms; if (!t || now - t > HIDE_OLD) continue;
            const float d[3] = { h->pos[0] - c->pos[0], h->pos[1] - c->pos[1], h->pos[2] - c->pos[2] }; if (hide_dot(d, d) > HIDE_NEAR * HIDE_NEAR) continue;
            if ((w[n] = ps3_hide_open(&a[n], &g_hide_hist[i], c)) > 0.f) { if (b < 0 || w[n] > w[b]) b = n; n++; }
        }
        if (b >= 0) {
            v->o[v->n++] = a[b];
            if (a[b].closed != 15u) for (int i = 0; i < n; i++) if ((a[i].closed & ~a[b].closed) && (e < 0 || w[i] > w[e])) e = i;
            if (e >= 0) v->o[v->n++] = a[e];
        }
    }
    return v->fits || v->n > 1;
}
/* is the box behind everything the picture shows there? grow = added on all sides. raw: 1 = against the picture as drawn;
 * 2 = is something in front of it everywhere (as far as it is on the picture)? */
static inline int ps3_hide_box1(const ps3_hide_one* v, __m128 mn, __m128 mx, float grow, int raw)
{
    const ps3_hide_pic* p = v->p;
    const __m128 half = _mm_set1_ps(0.5f), c4 = _mm_mul_ps(_mm_add_ps(mn, mx), half), e4 = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(mx, mn), half), _mm_set1_ps(grow));
    float c[4], e[4]; _mm_storeu_ps(c, c4); _mm_storeu_ps(e, e4);
    const __m256 sx = _mm256_castsi256_ps(_mm256_setr_epi32(0, (int)0x80000000, 0, (int)0x80000000, 0, (int)0x80000000, 0, (int)0x80000000));
    const __m256 sy = _mm256_castsi256_ps(_mm256_setr_epi32(0, 0, (int)0x80000000, (int)0x80000000, 0, 0, (int)0x80000000, (int)0x80000000));
    const __m256 sz = _mm256_castsi256_ps(_mm256_setr_epi32(0, 0, 0, 0, (int)0x80000000, (int)0x80000000, (int)0x80000000, (int)0x80000000));
#define HIDE_C8(r, t) _mm256_add_ps(_mm256_add_ps(_mm256_set1_ps(hide_dot((r), c) + (t)), _mm256_xor_ps(_mm256_set1_ps((r)[0] * e[0]), sx)), \
                                    _mm256_add_ps(_mm256_xor_ps(_mm256_set1_ps((r)[1] * e[1]), sy), _mm256_xor_ps(_mm256_set1_ps((r)[2] * e[2]), sz)))
    const __m256 w8 = HIDE_C8(p->m + 12, v->tw);
#define HIDE_LO(x) ({ __m128 q_ = _mm_min_ps(_mm256_castps256_ps128(x), _mm256_extractf128_ps(x, 1)); q_ = _mm_min_ps(q_, _mm_movehl_ps(q_, q_)); _mm_cvtss_f32(_mm_min_ss(q_, _mm_movehdup_ps(q_))); })
#define HIDE_HI(x) ({ __m128 q_ = _mm_max_ps(_mm256_castps256_ps128(x), _mm256_extractf128_ps(x, 1)); q_ = _mm_max_ps(q_, _mm_movehl_ps(q_, q_)); _mm_cvtss_f32(_mm_max_ss(q_, _mm_movehdup_ps(q_))); })
    const float near_ = HIDE_LO(w8);
    if (!(near_ > 50.f)) return raw == 2 && HIDE_HI(w8) < 50.f;      /* 2: behind the camera then = not on the picture */
    const __m256 iw = _mm256_div_ps(_mm256_set1_ps(0.5f), w8), h8 = _mm256_set1_ps(0.5f);
    const __m256 x8 = _mm256_mul_ps(_mm256_add_ps(_mm256_mul_ps(HIDE_C8(p->m, v->tx), iw), h8), _mm256_set1_ps(HIDE_W));
    const __m256 y8 = _mm256_mul_ps(_mm256_sub_ps(h8, _mm256_mul_ps(HIDE_C8(p->m + 4, v->ty), iw)), _mm256_set1_ps(HIDE_H));
    float x0 = HIDE_LO(x8), x1 = HIDE_HI(x8), y0 = HIDE_LO(y8), y1 = HIDE_HI(y8);
    if (!(x1 >= 0.f && x0 < HIDE_W && y1 >= 0.f && y0 < HIDE_H)) return raw == 2;      /* not on the picture: unknown */
    const uint32_t cl = raw ? 15u : v->closed;
    const float in = raw ? 1e9f : 0.15f * near_;
    if (x0 < 0.f)     { if (!(cl & 1u) || p->out[0] > in) return 0; x0 = 0.f; }
    if (x1 >= HIDE_W) { if (!(cl & 2u) || p->out[1] > in) return 0; x1 = HIDE_W - 1.f; }
    if (y1 >= HIDE_H) { if (!(cl & 4u) || p->out[2] > in) return 0; y1 = HIDE_H - 1.f; }
    if (y0 < 0.f)     { if (!(cl & 8u) || p->out[3] > in) return 0; y0 = 0.f; }
    int i0 = (int)x0, i1 = (int)x1, j0 = (int)y0, j1 = (int)y1;
    if (raw == 1) {
        for (int j = j0; j <= j1; j++) for (int i = i0; i <= i1; i++) if (p->raw[j * HIDE_W + i] >= near_) return 0;
        return 1;
    }
    const float z = near_ * 0.995f; float* const* const L = raw ? p->fr : p->lv;
    if (L[0][((j0 + j1) >> 1) * HIDE_W + ((i0 + i1) >> 1)] >= z) return 0;       /* most visible things end here */
    int l = 0; { int s = i1 - i0 > j1 - j0 ? i1 - i0 : j1 - j0; while (s > 3 && l < HIDE_LV - 1) { s >>= 1; l++; } }
    const float* q = L[l]; const int w = p->w[l]; i0 >>= l; i1 >>= l; j0 >>= l; j1 >>= l;
    for (int j = j0; j <= j1; j++) for (int i = i0; i <= i1; i++) if (q[j * w + i] >= z) return 0;
    return 1;
}
/* 0 = draw it; 1 = behind the newest picture, 2 and 3 = behind a kept one */
static inline int ps3_hide_box(ps3_hide_view* v, __m128 mn, __m128 mx, float grow)
{
    if (v->fits && ps3_hide_box1(&v->o[0], mn, mx, grow, 0)) return 1;
    for (int i = 1; i < v->n; i++) if (ps3_hide_box1(&v->o[i], mn, mx, grow, 0)) {
        if (!ps3_hide_box1(&v->o[0], mn, mx, 0.f, 2)) { v->refused++; return 0; }
        v->old++; return 1 + i;
    }
    return 0;
}
#ifdef __cplusplus
}
#endif
#endif
