/* local: the command-stream walker of the world-cull job (jobmod_50f371dc382d, image 205), written by hand.
 *
 * One call walks a job's command streams (LS 0x4D60..0x502C): nested boxes, distance (LOD) switches, instances and
 * draw items. Draw items go to the item list (16 bytes each), child streams to a last-in first-out queue; when a
 * stream ends the next child is taken from it, with the one after that fetched ahead into the second buffer.
 * Returns the LS address where the lifted code goes on: 0x4E00 when nothing is left (or the stream ended, in check
 * mode), 0x4D70 for a record it leaves to the lifted handler (item list full, misaligned or unknown record).
 *
 *   op size  record                                                          action
 *   0    -   +2 skip16                                                       skip
 *   1   12   +2 skip16  +4 box8                                              box hidden: skip
 *   2   16   +2 size16  +4 box8  +12 ea                                      box visible: queue child
 *   3   12   +1 band  +2 pos s16x3 (*4)  +8 skip16                           too far: skip
 *   4   16   +1 band  +2 pos s16x3  +8 size16  +12 ea                        near: queue child (level = band)
 *   5   24   +1 band  +2 pos s16x3  +8 size16  +12 ea  +16 far ea  +20 far size16        near or far child
 *   6   24   as 5, +22 group                                                 group off: far child
 *   7    8   +1 bucket  +2 flags 3 | index 13  +4 batch                      draw item
 *  10   24   +2 size16  +4 ea  +8 plane f32x4                                camera behind the plane: skip the child
 *  11   72   +4 ea  +8 size32  +12 three ids  +24 rows f32x3 x3  +60 pos     queue child with its own transform
 *  12   20   +1 band  +2 size16  +4 ea  +8 pos f32x3                         as 4
 *  13   28   +1 band  +2 size16  +4 ea  +8 pos f32x3  +20 far ea  +24 far size16        as 5
 *  14   28   as 13, +26 group                                                as 6
 *  8, 9      skipped by the job's length table
 *
 * Registers (r): 1 stack (+0xA0 = the current 3x4 transform, rows X Y Z T), 82 record, 84 end, 87 job header, 89 item
 * list, 90 level, 92..94 the instance's ids, 98 item count, 99 camera, 102 draw mask, 106 group mask, 107 plane tests
 * on, 108 visibility planes; 95 buffer to use next, 105 already fetched. Queue: count at LS 0x8370, 20-byte entries from 0x8374, 64-byte transforms from 0xA180.
 *
 * Bit-identical to the lifted code: each float op is one SPU op in the same order (helpers: d466_loop.h). Values from
 * local store are clamped to finite once when loaded; results then stay finite (the SPU mode rounds toward zero).
 */
#pragma once
#include "../jobmod_d46637430ef9_e5BB8/d466_loop.h"
#include "walk_job.h"
#include "lodx_v231.h"

#define WK_INL static inline __attribute__((always_inline))
#define WK_SPL(v, i) _mm_shuffle_ps((v), (v), (i) * 0x55)
#ifdef WALK_STATS
static long s_wk_op[16], s_wk_box, s_wk_frus, s_wk_steps, s_wk_vis, s_wk_calls, s_wk_jobs, s_wk_nodes, s_wk_near, s_wk_test, s_wk_flag10;
#define WK_COUNT(x) ((x)++)
static void wk_report(void)
{
    fprintf(stderr, "[WALK] streams %ld jobs %ld nodes %ld | boxes %ld frustum-out %ld steps %ld visible %ld | dist tests %ld near %ld | op10 tests %ld | ops", s_wk_calls, s_wk_jobs, s_wk_nodes,
            s_wk_box, s_wk_frus, s_wk_steps, s_wk_vis, s_wk_test, s_wk_near, s_wk_flag10);
    for (int i = 0; i < 15; i++) fprintf(stderr, " %d:%ld", i, s_wk_op[i]);
    fprintf(stderr, "\n");
}
#else
#define WK_COUNT(x) ((void)0)
#endif

typedef struct { __m128 X, Y, Z, T; } wk_xf;

WK_INL u128 wk_u4(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { u128 r; r._u32[0] = a; r._u32[1] = b; r._u32[2] = c; r._u32[3] = d; return r; }
WK_INL u128 wk_w(uint32_t v) { return wk_u4(v, v, v, v); }

/* visibility planes -> host order, once per job */
static __attribute__((noinline)) void walk_planes(walk_job* j, const uint8_t* ls, uint32_t a, uint32_t n)
{
    if (n > WALK_NODES) n = WALK_NODES;
    if (n > (SPU_LS_SIZE - a) / 32) n = (SPU_LS_SIZE - a) / 32;
    if (n < 5) n = 5;                                    /* the job reads at least these, whatever the count */
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t* p = ls + a + 32 * i;
        const uint32_t w0 = d4_r32(p + 16), w1 = d4_r32(p + 20);
        j->plane[i] = d4_finq(d4_rq(p));
        j->back[i] = w0 ? i + w0 : 0; j->front[i] = w1 ? i + w1 : 0;
    }
    uint32_t k[4], i = 0, ok = 1;
    for (int q = 0; q < 4; q++) { k[q] = i; if (j->front[i]) i = j->front[i]; if (i >= n) { ok = 0; i = 0; } }
    const __m128 a0 = j->plane[k[0]], a1 = j->plane[k[1]], a2 = j->plane[k[2]], a3 = j->plane[k[3]];
    const __m128 l0 = _mm_unpacklo_ps(a0, a1), h0 = _mm_unpackhi_ps(a0, a1), l1 = _mm_unpacklo_ps(a2, a3), h1 = _mm_unpackhi_ps(a2, a3);
    j->fx = _mm_movelh_ps(l0, l1); j->fy = _mm_movehl_ps(l1, l0); j->fz = _mm_movelh_ps(h0, h1); j->fd = _mm_movehl_ps(h1, h0);
    j->first = i; j->count = ok ? n : 0; j->ready = 1;
#ifdef WALK_STATS
    s_wk_jobs++; s_wk_nodes += n; if (s_wk_jobs % 300 == 0) wk_report();
#endif
}

/* is the box mn..mx inside the four frustum planes, and not hidden behind the occluder tree? 2 = the tree leaves the
 * converted part (the caller asks the lifted-order version) */
WK_INL int walk_visible(const walk_job* j, __m128 mn, __m128 mx)
{
    WK_COUNT(s_wk_box);
    {   /* all four planes: the box corner farthest along the normal must not be behind */
        const __m128 hx = _mm_max_ps(_mm_mul_ps(j->fx, WK_SPL(mx, 0)), _mm_mul_ps(j->fx, WK_SPL(mn, 0)));
        const __m128 hy = _mm_max_ps(_mm_mul_ps(j->fy, WK_SPL(mx, 1)), _mm_mul_ps(j->fy, WK_SPL(mn, 1)));
        const __m128 hz = _mm_max_ps(_mm_mul_ps(j->fz, WK_SPL(mx, 2)), _mm_mul_ps(j->fz, WK_SPL(mn, 2)));
        if (_mm_movemask_ps(_mm_cmpgt_ps(j->fd, _mm_add_ps(_mm_add_ps(hx, hy), hz)))) { WK_COUNT(s_wk_frus); return 0; }
    }
    uint32_t stk[WALK_NODES]; uint32_t sn = 0, n = j->first;
    for (;;) {
        if (__builtin_expect(n >= j->count, 0)) return 2;
        WK_COUNT(s_wk_steps);
        const __m128 p = j->plane[n], a = _mm_mul_ps(p, mx), b = _mm_mul_ps(p, mn);
        const __m128 lo = _mm_min_ps(a, b), hi = _mm_max_ps(a, b);
        /* lanes: lo.x hi.x lo.y hi.y -> sums of both at once */
        const __m128 xy = _mm_unpacklo_ps(lo, hi), zw = _mm_unpackhi_ps(lo, hi);
        const __m128 s = _mm_add_ps(_mm_add_ps(xy, _mm_movehl_ps(xy, xy)), zw);
        const __m128 d = _mm_sub_ps(s, WK_SPL(p, 3));      /* d0 = nearest corner, d1 = farthest corner */
        if (_mm_comigt_ss(_mm_setzero_ps(), _mm_movehdup_ps(d))) {          /* fully behind */
            if (j->back[n]) { n = j->back[n]; continue; }
            if (!sn) return 0;
            n = stk[--sn]; continue;
        }
        if (!_mm_comigt_ss(d, _mm_setzero_ps()) && j->back[n] && sn < WALK_NODES) stk[sn++] = j->back[n];   /* straddling */
        if (!j->front[n]) { WK_COUNT(s_wk_vis); return 1; }
        n = j->front[n];
    }
}

/* the record's box (center and extent: a shift and three bytes each), moved by the transform */
/* the job starts: does it draw the picture, and is there a picture to test against? */
static __attribute__((noinline)) void walk_hide_begin(walk_job* j, __m128 cam, uint32_t planes)
{
    j->hide = 0; (void)planes;
    if (!g_hide_on || !j->count || spu_native_mode() == 2) return;
    ps3_hide_cam c; float x[4], y[4], z[4], p[4]; memset(&c, 0, sizeof c);
    _mm_storeu_ps(x, j->fx); _mm_storeu_ps(y, j->fy); _mm_storeu_ps(z, j->fz); _mm_storeu_ps(p, cam); memcpy(c.pos, p, 12);
    for (int i = 0; i < 4; i++) {
        const float l = 1.0f / sqrtf(x[i] * x[i] + y[i] * y[i] + z[i] * z[i] + 1e-30f);
        c.n[i][0] = x[i] * l; c.n[i][1] = y[i] * l; c.n[i][2] = z[i] * l;
    }
    /* the player's view is the one with an eye: its four sides meet in the camera. The sun's views (shadow maps) are boxes, two and two
     * sides parallel. (More than 8 planes = blockers of the game's own in sight: as a sign of the player's view it failed wherever
     * there were none, over the roofs for instance.) */
    float d[4], away = 0.f, turn = 1.f; _mm_storeu_ps(d, j->fd);
    for (int i = 0; i < 4; i++) {
        const float l = 1.0f / sqrtf(x[i] * x[i] + y[i] * y[i] + z[i] * z[i] + 1e-30f), a = fabsf((x[i] * p[0] + y[i] * p[1] + z[i] * p[2] - d[i]) * l);
        if (a > away) away = a;
        for (int k = 0; k < i; k++) { const float t = hide_dot(c.n[i], c.n[k]); if (t < turn) turn = t; }
    }
    const int eye = away < 20.f && turn > -0.9999f;
    __atomic_fetch_add(&g_hide_kind[(planes > 8) | eye << 1], 1, __ATOMIC_RELAXED);
    if (g_lab_sw & 8192 ? planes <= 8 : !eye) return;      /* sw:8192 = the old sign */
    ps3_hide_cam_now(&c);
    j->hide = ps3_hide_begin(&j->hv, &c);
    __atomic_fetch_add(&g_hide_st[j->hide ? 2 : 3], 1, __ATOMIC_RELAXED);
}
static __attribute__((noinline)) int walk_hidden(walk_job* j, __m128 mn, __m128 mx)
{
    j->hv.tests++;
    if (__builtin_expect(g_hide_check > 1, 0)) { float a[4], b[4]; _mm_storeu_ps(a, mn); _mm_storeu_ps(b, mx); ps3_hide_note(a, b, 0); return 0; }   /* HIDE_CHECK=2: record */
    if (__builtin_expect(g_hide_check, 0)) g_hide_st[6] += ps3_hide_box1(&j->hv.o[0], mn, mx, 0.0f, 1);
    const int by = ps3_hide_box(&j->hv, mn, mx, HIDE_SLACK);
    if (!by) return 0;
    j->hv.hidden++;
    if (__builtin_expect(g_hide_check, 0)) { float a[4], b[4]; _mm_storeu_ps(a, mn); _mm_storeu_ps(b, mx); ps3_hide_note(a, b, by); }
    return 1;
}
static __attribute__((noinline)) void walk_hide_count(walk_job* j)
{
    __atomic_fetch_add(&g_hide_st[0], j->hv.tests, __ATOMIC_RELAXED); __atomic_fetch_add(&g_hide_st[1], j->hv.hidden, __ATOMIC_RELAXED);
    if (j->hv.n > 1) { __atomic_fetch_add(&g_hide_old[0], j->hv.old, __ATOMIC_RELAXED); __atomic_fetch_add(&g_hide_old[1], j->hv.refused, __ATOMIC_RELAXED); __atomic_fetch_add(&g_hide_old[j->hv.n], 1, __ATOMIC_RELAXED); }
    j->hv.tests = j->hv.hidden = j->hv.old = j->hv.refused = 0;
}

WK_INL int walk_box(walk_job* j, spu_context* ctx, const uint8_t* q, const wk_xf* C, uint32_t sp, uint32_t planes)
{
    const __m128i b = _mm_loadl_epi64((const __m128i*)q);
    const __m128i c = _mm_sll_epi32(_mm_cvtepi8_epi32(_mm_srli_epi64(b, 8)), _mm_cvtsi32_si128(q[0] & 63));
    const __m128i e = _mm_sll_epi32(_mm_cvtepu8_epi32(_mm_srli_epi64(b, 40)), _mm_cvtsi32_si128(q[4] & 63));
    const __m128 cf = _mm_cvtepi32_ps(c), ef = _mm_cvtepi32_ps(e);
    const __m128 mn = _mm_sub_ps(cf, ef), mx = _mm_add_ps(cf, ef);
    const __m128 m = _mm_mul_ps(_mm_add_ps(mn, mx), _mm_set1_ps(0.5f)), x = _mm_sub_ps(mx, m);
    const __m128 sg = _mm_set1_ps(-0.0f);
    const __m128 wc = _mm_add_ps(_mm_fmadd_ps(C->Z, WK_SPL(m, 2), _mm_fmadd_ps(C->Y, WK_SPL(m, 1), _mm_mul_ps(C->X, WK_SPL(m, 0)))), C->T);
    const __m128 we = _mm_fmadd_ps(_mm_andnot_ps(sg, C->Z), WK_SPL(x, 2),
                      _mm_fmadd_ps(_mm_andnot_ps(sg, C->X), WK_SPL(x, 0), _mm_mul_ps(_mm_andnot_ps(sg, C->Y), WK_SPL(x, 1))));
    const __m128 wmn = _mm_sub_ps(wc, we), wmx = _mm_add_ps(wc, we);
    int v = walk_visible(j, wmn, wmx);
    if (__builtin_expect(v == 2, 0)) {
        d4_wq(ctx->ls + sp + 0x80, _mm_castps_si128(wmn)); d4_wq(ctx->ls + sp + 0x90, _mm_castps_si128(wmx));
        v = nat_50f3_4778_core(ctx->ls, planes, sp + 0x80);
    }
    if (v && j->hide && walk_hidden(j, wmn, wmx)) return 0;
    return v;
}



WK_INL __m128 walk_i16pos(const uint8_t* p)      /* three s16, in units of 4 */
{
    const __m128i h = _mm_shuffle_epi8(_mm_loadl_epi64((const __m128i*)p), _mm_setr_epi8(-1,-1,1,0, -1,-1,3,2, -1,-1,5,4, -1,-1,-1,-1));
    return _mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(h, 16)), _mm_set1_ps(4.0f));
}

/* the newest child leaves the queue for buffer `slot` (stack + 0xE0 + 96 * slot: transform, ids, {LS buffer}, size,
 * {tag}, level) and its commands are fetched. n = children left after it */
static __attribute__((noinline)) void walk_fetch(spu_context* ctx, uint32_t sp, uint32_t slot, uint32_t n)
{
    uint8_t* const ls = ctx->ls;
    const uint8_t* q = ls + 0x8374u + 20u * n; const uint8_t* m = ls + 0xA180u + 64u * n;
    uint8_t* s = ls + sp + 0xE0u + 96u * slot;
    _mm_prefetch((const char*)vm_base + d4_r32(q - 8), _MM_HINT_T0);       /* the child after this one */
    _mm256_storeu_si256((__m256i*)s, _mm256_loadu_si256((const __m256i*)m));
    _mm256_storeu_si256((__m256i*)(s + 32), _mm256_loadu_si256((const __m256i*)(m + 32)));
    memcpy(s + 0x40, q, 12);
    s[0x50] = s[0x51] = 0; memcpy(s + 0x52, q + 16, 2); s[0x58] = q[18];
    spu_wrch(ctx, MFC_LSA, wk_w(d4_r32(s + 0x4C)));
    spu_wrch(ctx, MFC_EAL, wk_w(d4_r32(q + 12)));
    spu_wrch(ctx, MFC_Size, wk_w((d4_r16(q + 16) + 15u) & 0x1FFF0u));
    spu_wrch(ctx, MFC_TagID, wk_w(d4_r32(s + 0x54)));
    spu_wrch(ctx, MFC_Cmd, wk_w(0x40u));
}
WK_INL u128 walk_rot(const uint8_t* p, int by)      /* a local store quad, rotated left by bytes */
{
    uint8_t b[16]; for (int i = 0; i < 16; i++) b[i] = p[(i + by) & 15];
    return wk_u4(d4_r32(b), d4_r32(b + 4), d4_r32(b + 8), d4_r32(b + 12));
}

typedef struct {
    spu_context* ctx; uint8_t* ls; const uint8_t* hdr;
    __m128 cam; float zk;
    int lodx;                  /* 0 no LOD hook, 1 only the switch margin, 2 the full hook (lodx233_test) */
    int view; const L233Cx* lx;
} wk_env;

/* distance switch: is the point nearer than the band's distance? z counts by the header's factor */
WK_INL int walk_near(const wk_env* e, const wk_xf* C, __m128 c, uint32_t band, int kind, uint32_t rec)
{
    WK_COUNT(s_wk_test);
    const __m128 p = _mm_add_ps(_mm_fmadd_ps(C->Z, WK_SPL(c, 2), _mm_fmadd_ps(C->Y, WK_SPL(c, 1), _mm_mul_ps(C->X, WK_SPL(c, 0)))), C->T);
    const __m128 d = _mm_mul_ps(_mm_sub_ps(p, e->cam), _mm_setr_ps(1.0f, 1.0f, e->zk, 1.0f));
    const float d2 = d4_dot3(_mm_mul_ps(d, d));
    if (__builtin_expect(e->lodx == 2, 0)) { e->ctx->gpr[82]._u32[0] = rec; lodx233_test(e->ctx, kind); }
    float r = d4_rf(e->hdr + 0x48 + 4 * band);
    if (__builtin_expect(e->lodx == 1, 1) && band < 7) {
        float t[4]; _mm_storeu_ps(t, p);
        r = l253_apply(kind, e->view, (int)band, t, d2, e->lx->base[band]);
    }
    const int near_ = d4_mul(r, r) > d2;
    if (near_) WK_COUNT(s_wk_near);
    return near_;
}

/* op 10: the camera against the record's plane, brought to the world by the inverse transpose of the transform */
static __attribute__((noinline)) int walk_behind(const wk_xf* C, const uint8_t* q, __m128 cam)
{
    const __m128 one = _mm_set1_ps(1.0f);
#define WK_YZX(v) _mm_shuffle_ps((v), (v), 0xC9)
    const __m128 X = C->X, Y = C->Y, Z = C->Z, Xs = WK_YZX(X), Ys = WK_YZX(Y), Zs = WK_YZX(Z);
    const __m128 c2 = WK_YZX(_mm_fnmadd_ps(Y, Xs, _mm_mul_ps(X, Ys)));   /* X x Y */
    const __m128 c1 = WK_YZX(_mm_fnmadd_ps(X, Zs, _mm_mul_ps(Z, Xs)));   /* Z x X */
    const __m128 c0 = WK_YZX(_mm_fnmadd_ps(Z, Ys, _mm_mul_ps(Y, Zs)));   /* Y x Z */
#undef WK_YZX
    const float det = d4_dot3(_mm_mul_ps(c2, Z));
    const __m128 z0 = _mm_setzero_ps();
    const __m128 lo = _mm_unpacklo_ps(c0, c2), lz = _mm_unpacklo_ps(c1, z0);
    const __m128 a0 = _mm_unpacklo_ps(lo, lz), a1 = _mm_unpackhi_ps(lo, lz), a2 = _mm_unpacklo_ps(_mm_unpackhi_ps(c0, c2), _mm_unpackhi_ps(c1, z0));
    const __m128 nt = _mm_xor_ps(C->T, _mm_set1_ps(-0.0f));
    const __m128 at = _mm_fmadd_ps(a2, WK_SPL(nt, 2), _mm_fmadd_ps(a1, WK_SPL(nt, 1), _mm_mul_ps(a0, WK_SPL(nt, 0))));
    const __m128 rd = _mm_blend_ps(d4_sp(d4_rcp(det)), z0, 8);
    const __m128 i0 = _mm_mul_ps(a0, rd), i1 = _mm_mul_ps(a1, rd), i2 = _mm_mul_ps(a2, rd);    /* w = 0 */
    const __m128 i3 = _mm_blend_ps(_mm_fmadd_ps(at, rd, _mm_setr_ps(0, 0, 0, 1.0f)), one, 8);
    /* columns of the inverse */
    const __m128 l02 = _mm_unpacklo_ps(i0, i2), l13 = _mm_unpacklo_ps(i1, i3), h02 = _mm_unpackhi_ps(i0, i2), h13 = _mm_unpackhi_ps(i1, i3);
    const __m128 k0 = _mm_unpacklo_ps(l02, l13), k1 = _mm_unpackhi_ps(l02, l13), k2 = _mm_unpacklo_ps(h02, h13);
    const __m128 pl = d4_finq(d4_rq(q));
    const __m128 n = _mm_fmadd_ps(k2, WK_SPL(pl, 2), _mm_fmadd_ps(k1, WK_SPL(pl, 1), _mm_mul_ps(k0, WK_SPL(pl, 0))));
    const float off = d4_add(d4_lane(WK_SPL(pl, 3), 0), d4_dot3(_mm_mul_ps(C->T, n)));
    const __m128 v = _mm_insert_ps(n, _mm_set_ss(off), 0x30);
    const float len2 = d4_dot3(_mm_mul_ps(v, v));
    const __m128 u = d4_f(0x38D1B717u) > d4_abs(len2) ? v : _mm_mul_ps(v, d4_sp(d4_rsqrt(len2)));
    return 0.0f > d4_sub(d4_dot3(_mm_mul_ps(u, cam)), d4_lane(WK_SPL(u, 3), 0));
}

static __attribute__((noinline, hot)) uint32_t walk_stream(spu_context* ctx, int step)
{
    static const void* const op_at[16] = { &&op0, &&op1, &&op2, &&op3, &&op4, &&op5, &&op6, &&op7, &&op8, &&op8, &&op10, &&op11, &&op12, &&op13, &&op14, &&other };
    uint8_t* const ls = ctx->ls;
#define R0(r) (ctx->gpr[r]._u32[0])
#define RQ(r) _mm_loadu_si128((const __m128i*)&ctx->gpr[r])
    const uint32_t sp = R0(1), planes = R0(108), items0 = R0(89), drawmask = R0(102), planetests = R0(107);
    uint32_t level = R0(90) & 255u;                /* the level byte as stored with each child */
    uint32_t rec = R0(82), end = R0(84), item = items0, n = d4_r32(ls + 0x8370), drawn = R0(98);
    uint32_t buf = R0(95), ahead = R0(105) & 255u, moved = 0;      /* moved: another stream than at the entry */
    if ((rec | end) & 3u || end > 0x3FF00u || n > 380u || buf > 1u || (sp | planes | item | R0(87)) & 15u) return 0x4D70u;
    if (ctx->gpr[127]._u32[0] || l252_on > 0 || l252_ops > 0) return 0x4D70u;     /* LOD fade: the lifted way */
    for (int i = 0; i < 4; i++) if (__builtin_expect(g_wk_grp_off[i] | g_wk_grp_on[i], 0)) ctx->gpr[106]._u32[3 - i] = (ctx->gpr[106]._u32[3 - i] & ~g_wk_grp_off[i]) | g_wk_grp_on[i];
    wk_env e; e.ctx = ctx; e.ls = ls; e.hdr = ls + R0(87); e.cam = d4_finq(RQ(99)); e.zk = d4_rf(e.hdr + 0x64);
    e.lodx = 0; e.view = 0; e.lx = NULL;
    if (s_l233_init == 2) {
        static int s_probe = -1;
        if (__builtin_expect(s_probe < 0, 0)) { const char* q = getenv("FADEPROBE"); s_probe = q && *q == '1'; if (l252_on < 0) l252_init(); if (l252_on) return 0x4D70u; }
        e.lx = l233_cx(ctx, 0);
        if (s_l233_stats || s_l233_nsets || g_l233_view[0] != 1.f || g_l233_view[1] != 1.f || s_probe || spu_native_mode() == 2) e.lodx = 2;
        else e.lodx = e.lx && e.lx->params == R0(87) && g_l253_tab && g_l253_hyst > 0.f && !g_lodx_f5_off ? 1 : 2;
        e.view = d4_r32(e.hdr + 0x20) > 8 ? 0 : 1;
    }
    walk_job* j = walk_job_of(ctx);
    if (!j) return 0x4D70u;
    if (!j->ready) { walk_planes(j, ls, planes, d4_r32(e.hdr + 0x20)); walk_hide_begin(j, e.cam, d4_r32(e.hdr + 0x20)); }
    WK_COUNT(s_wk_calls);

    uint8_t* const xf = ls + sp + 0xA0;
    const uint32_t batchsize = d4_r16(e.hdr + 0x44);
    __m256i xfa, xfb;                                                /* the transform as stored */
    wk_xf C;
    /* the ids a child inherits, as stored: 3 words, then room for its address */
    __m128i ids = _mm_shuffle_epi8(_mm_setr_epi32((int)R0(92), (int)R0(93), (int)R0(94), 0), D4_BSWAP);
    uint32_t ids1;
#define LOAD_XF() do { xfa = _mm256_loadu_si256((const __m256i*)xf); xfb = _mm256_loadu_si256((const __m256i*)(xf + 32));    \
        C.X = d4_finq(d4_rq(xf)); C.Y = d4_finq(d4_rq(xf + 16)); C.Z = d4_finq(d4_rq(xf + 32)); C.T = d4_finq(d4_rq(xf + 48));  \
        ids1 = __builtin_bswap32((uint32_t)_mm_extract_epi32(ids, 1)); } while (0)
    LOAD_XF();
    uint32_t pc = 0x4E00u, op;
    const uint8_t* r;

#define PUSH_AT(ID4, SIZE, LEVEL, XA, XB) do {                                                                    \
        uint8_t* q_ = ls + 0x8374u + 20u * n; uint8_t* m_ = ls + 0xA180u + 64u * n;                                 \
        _mm_storeu_si128((__m128i*)q_, (ID4)); d4_w16(q_ + 16, (SIZE)); q_[18] = (uint8_t)(LEVEL);                   \
        _mm256_storeu_si256((__m256i*)m_, (XA)); _mm256_storeu_si256((__m256i*)(m_ + 32), (XB)); n++; } while (0)
#define PUSH(EA4, SIZE, LEVEL) PUSH_AT(_mm_insert_epi32(ids, *(const int*)(EA4), 3), SIZE, LEVEL, xfa, xfb)
#define GROUP_ON(G) ((ctx->gpr[106]._u32[3 - ((G) >> 5 & 3)] >> ((G) & 31)) & 1u)
#define NEXT(len) do { rec += (len); if (step) { pc = 0x4DF8u; goto done; } if (rec >= end) goto next; goto fetch; } while (0)

fetch:
    r = ls + rec; op = r[0];
    if (__builtin_expect(op > 14, 0)) goto other;
#ifdef WALK_STATS
    s_wk_op[op]++;
#endif
    goto *op_at[op];

op0: NEXT(d4_r16(r + 2));
op1: {
        if (walk_box(j, ctx, r + 4, &C, sp, planes)) NEXT(12);
        NEXT(12 + d4_r16(r + 2));
    }
op2: {
        const uint32_t size = d4_r16(r + 2);
        if (size && walk_box(j, ctx, r + 4, &C, sp, planes)) PUSH(r + 12, size, level);
        NEXT(16);
    }
op3: {
        if (level <= r[1] || walk_near(&e, &C, walk_i16pos(r + 2), r[1], 0, rec)) NEXT(12);
        NEXT(12 + d4_r16(r + 8));
    }
op4: {
        const uint32_t size = d4_r16(r + 8), band = r[1];
        if (level <= band) { if (size) PUSH(r + 12, size, level); }
        else if (walk_near(&e, &C, walk_i16pos(r + 2), band, 1, rec) && size) PUSH(r + 12, size, band);
        NEXT(16);
    }
op6: if (!GROUP_ON(r[22])) { const uint32_t size = d4_r16(r + 20); if (size) PUSH(r + 16, size, level); NEXT(24); }
op5: {
        const uint32_t size = d4_r16(r + 8), band = r[1];
        if (level <= band) { if (size) PUSH(r + 12, size, level); }
        else if (walk_near(&e, &C, walk_i16pos(r + 2), band, 2, rec)) { if (size) PUSH(r + 12, size, band); }
        else { const uint32_t fs = d4_r16(r + 20); if (fs) PUSH(r + 16, fs, level); }
        NEXT(24);
    }
op7: {
        if ((uint32_t)(r[2] >> 5) & drawmask) {
            if (__builtin_expect(drawn >= 1792u, 0)) goto other;          /* list full: the lifted code sends it first */
            drawn++;
            uint8_t* it = ls + item; item += 16;
            it[0] = r[1];
            const uint32_t w2 = __builtin_bswap32(ids1 + (d4_r16(r + 2) & 8191u) * batchsize);
            memcpy(it + 4, r + 4, 4); memcpy(it + 8, &w2, 4);
            const int w3 = _mm_extract_epi32(ids, 2); memcpy(it + 12, &w3, 4);
        }
        NEXT(8);
    }
op8: NEXT(d4_r32(ls + 0x8030 + 4 * op));
op10: {
        const uint32_t size = d4_r16(r + 2);
        if (size) {
            if (planetests) WK_COUNT(s_wk_flag10);
            if (!planetests || !walk_behind(&C, r + 8, e.cam)) PUSH(r + 4, size, level);
        }
        NEXT(24);
    }
op11: {
        const uint32_t size = d4_r32(r + 8);
        if (size) {
            /* child transform = the record's rows and position through the current one */
            const __m128 w0 = _mm_castsi128_ps(_mm_setr_epi32(-1, -1, -1, 0));
            const __m128 a = _mm_and_ps(d4_finq(d4_rq(r + 24)), w0), b = _mm_and_ps(d4_finq(d4_rq(r + 36)), w0), c = _mm_and_ps(d4_finq(d4_rq(r + 48)), w0);
            const __m128 t = d4_finq(_mm_alignr_epi8(_mm_setzero_si128(), d4_rq(r + 56), 4));
#define WK_XF(v) _mm_fmadd_ps(C.Z, WK_SPL(v, 2), _mm_fmadd_ps(C.Y, WK_SPL(v, 1), _mm_mul_ps(C.X, WK_SPL(v, 0))))
            const __m128 na = WK_XF(a), nb = WK_XF(b), nc = WK_XF(c), nt = _mm_add_ps(WK_XF(t), C.T);
#undef WK_XF
            const __m256i sw = _mm256_broadcastsi128_si256(D4_BSWAP);
            const __m256i ma = _mm256_shuffle_epi8(_mm256_castps_si256(_mm256_set_m128(nb, na)), sw);
            const __m256i mb = _mm256_shuffle_epi8(_mm256_castps_si256(_mm256_set_m128(nt, nc)), sw);
            const __m128i id4 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(r + 4)), _mm_setr_epi8(8,9,10,11, 12,13,14,15, -1,-1,-1,-1, 0,1,2,3));
            PUSH_AT(_mm_insert_epi32(id4, *(const int*)(r + 20), 2), size, level, ma, mb);
        }
        NEXT(72);
    }
op12: {
        const uint32_t size = d4_r16(r + 2), band = r[1];
        if (level <= band) { if (size) PUSH(r + 4, size, level); }
        else if (walk_near(&e, &C, d4_finq(d4_rq(r + 8)), band, 3, rec) && size) PUSH(r + 4, size, band);
        NEXT(20);
    }
op14: if (!GROUP_ON(r[26])) { const uint32_t size = d4_r16(r + 24); if (size) PUSH(r + 20, size, level); NEXT(28); }
op13: {
        const uint32_t size = d4_r16(r + 2), band = r[1];
        if (level <= band) { if (size) PUSH(r + 4, size, level); }
        else if (walk_near(&e, &C, d4_finq(d4_rq(r + 8)), band, 4, rec)) { if (size) PUSH(r + 4, size, band); }
        else { const uint32_t fs = d4_r16(r + 24); if (fs) PUSH(r + 20, fs, level); }
        NEXT(28);
    }
next: {   /* this stream is done: the one fetched ahead, or the newest child */
        if (!ahead) { if (!n) goto done; walk_fetch(ctx, sp, buf, --n); }
        ahead = 0;
        if (n) { walk_fetch(ctx, sp, buf ^ 1u, --n); ahead = 1; }
        const uint8_t* s = ls + sp + 0xE0u + 96u * buf;
        const uint32_t tag = 1u << (d4_r32(s + 0x54) & 31u);
        do { spu_wrch(ctx, MFC_WrTagMask, wk_w(tag)); spu_wrch(ctx, MFC_WrTagUpdate, wk_w(1)); }
        while (spu_rdch(ctx, MFC_RdTagStat)._u32[0] != tag);
        ctx->int_enable = 1;
        _mm256_storeu_si256((__m256i*)xf, _mm256_loadu_si256((const __m256i*)s));
        _mm256_storeu_si256((__m256i*)(xf + 32), _mm256_loadu_si256((const __m256i*)(s + 32)));
        ids = _mm_loadu_si128((const __m128i*)(s + 0x40));
        rec = d4_r32(s + 0x4C); end = rec + d4_r32(s + 0x50); level = s[0x58];
        LOAD_XF();
        moved = 1; buf ^= 1u;
        if (rec >= end) goto next;
        if (!((rec | end) & 3u || end > 0x3FF00u)) goto fetch;
    }
other:
    pc = 0x4D70u;
done:
    if (j->hide) walk_hide_count(j);
    if (moved) {   /* the registers of the stream it stopped in */
        const uint8_t* s = ls + sp + 0xE0u + 96u * (buf ^ 1u);
        ctx->gpr[92] = walk_rot(s + 0x40, 0); ctx->gpr[93] = walk_rot(s + 0x40, 4); ctx->gpr[94] = walk_rot(s + 0x40, 8);
        ctx->gpr[90] = walk_rot(s + 0x50, 5); ctx->gpr[82] = walk_rot(s + 0x40, 12);
        ctx->gpr[84] = spu_a(ctx->gpr[82], walk_rot(s + 0x50, 0));
        ctx->gpr[95] = ctx->gpr[80] = spu_il((int)buf); ctx->gpr[105] = spu_il((int)ahead);
    }
    { const uint32_t bn = __builtin_bswap32(n); memcpy(ls + 0x8370, &bn, 4); }
    R0(82) = rec;
    ctx->gpr[89] = spu_a(ctx->gpr[89], spu_il((int)(item - items0)));
    ctx->gpr[98] = spu_a(ctx->gpr[98], spu_il((int)(drawn - R0(98))));
    if (step) {   /* check mode: registers this code leaves alone (the lifted one uses them as scratch), and stack scratch */
        s_spu_nat_loose.dead = 1ull << 0 | 1ull << 1 | 1ull << 3 | 1ull << 5 | 1ull << 6 | 1ull << 17;    /* r80 81 83 85 86 97 */
        s_spu_nat_loose.word0 = 1ull << 2;                                                               /* r82 */
        s_spu_nat_loose.ls_lo = (sp + 0x40u) & SPU_LS_MASK; s_spu_nat_loose.ls_n = 0x60u;
    }
    return pc;
#undef R0
#undef RQ
#undef LOAD_XF
}

/* the hook: this walker, or the generated loop it replaces (SPU_NATIVE_OFF / LIVE_AB off=hand_50f3) */
static __attribute__((noinline)) uint32_t nat_hand_50f3(spu_context* ctx, int step)
{
    static int off = -1;
    if (__builtin_expect(off < 0, 0)) off = spu_native_offmask("hand_50f3");
    return SPU_NATIVE_OFF_NOW(off) ? nat_50f3_loop(ctx, step) : walk_stream(ctx, step);
}
