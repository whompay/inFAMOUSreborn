/* rsx_hide_build.h (part of rsx_dlss.cpp) -- the tiles of one picture made ready for ps3_hide_box */
/* rows of 3 values max'ed at distance s, both directions */
void hd_grow(const float* a, float* o, int s)
{
    static float t[HIDE_W * HIDE_H];
    for (int y = 0; y < HIDE_H; y++) {
        const float* r = a + y * HIDE_W; float* q = t + y * HIDE_W; int x = 0;
        for (; x < s; x++) q[x] = (std::max)((std::max)(r[0], r[x]), r[x + s]);
        for (; x + 8 <= HIDE_W - s; x += 8) _mm256_storeu_ps(q + x, _mm256_max_ps(_mm256_max_ps(_mm256_loadu_ps(r + x - s), _mm256_loadu_ps(r + x)), _mm256_loadu_ps(r + x + s)));
        for (; x < HIDE_W; x++) q[x] = (std::max)((std::max)(r[x - s], r[x]), r[(std::min)(x + s, HIDE_W - 1)]);
    }
    for (int y = 0; y < HIDE_H; y++) {
        const float *u = t + (std::max)(y - s, 0) * HIDE_W, *c = t + y * HIDE_W, *d = t + (std::min)(y + s, HIDE_H - 1) * HIDE_W; float* q = o + y * HIDE_W;
        for (int x = 0; x < HIDE_W; x += 8) _mm256_storeu_ps(q + x, _mm256_max_ps(_mm256_max_ps(_mm256_loadu_ps(u + x), _mm256_loadu_ps(c + x)), _mm256_loadu_ps(d + x)));
    }
}
void hd_norm(float* v) { const float l = 1.0f / sqrtf(hide_dot(v, v) + 1e-30f); v[0] *= l; v[1] *= l; v[2] *= l; }
void hd_cross(const float* a, const float* b, float* o) { o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0]; hd_norm(o); }
/* the picture's four side planes from its camera matrix; returns how well the job's camera c agrees (1 = the same direction) */
float hd_planes(ps3_hide_pic* p, const float* cam, const ps3_hide_cam& c)
{
    memcpy(p->m, cam, 64); memcpy(p->pos, c.pos, 12);
    const float *X = cam, *Y = cam + 4, *W = cam + 12;
    for (int k = 0; k < 3; k++) { p->n[0][k] = W[k] + X[k]; p->n[1][k] = W[k] - X[k]; p->n[2][k] = W[k] + Y[k]; p->n[3][k] = W[k] - Y[k]; }
    for (int s = 0; s < 4; s++) hd_norm(p->n[s]);
    float worst = 1.0f;                       /* the camera the job saw must be the one the picture was drawn with */
    for (int s = 0; s < 4; s++) { float b = -1.f; for (int k = 0; k < 4; k++) b = (std::max)(b, hide_dot(p->n[s], c.n[k])); worst = (std::min)(worst, b); }
    return worst;
}
/* the two corner directions on each side plane */
void hd_rays(ps3_hide_pic* p)
{
    const float in[3] = { p->m[12], p->m[13], p->m[14] };
    for (int s = 0; s < 4; s++) for (int k = 0; k < 2; k++) { float* r = p->ray[s][k]; hd_cross(p->n[s], p->n[(s < 2 ? 2 : 0) + k], r); if (hide_dot(r, in) < 0) for (int q = 0; q < 3; q++) r[q] = -r[q]; }
}
/* depth -> distance along the view: z = A + B / w */
void hd_dist(const float* cam, const float* t2, float* far_, float* near_)
{
    const float *W = cam + 12, A = hide_dot(cam + 8, W) / hide_dot(W, W), B = cam[11] - A * cam[15];
    const __m256 a8 = _mm256_set1_ps(A), b8 = _mm256_set1_ps(B), inf = _mm256_set1_ps(1e9f), one = _mm256_set1_ps(0.999999f), z0 = _mm256_setzero_ps();
    for (int i = 0; i < HIDE_W * HIDE_H; i += 8) {
        const __m256 l = _mm256_loadu_ps(t2 + i * 2), h = _mm256_loadu_ps(t2 + i * 2 + 8), ev = _mm256_shuffle_ps(l, h, 0x88), od = _mm256_shuffle_ps(l, h, 0xDD);
        const __m256 zf = _mm256_castpd_ps(_mm256_permute4x64_pd(_mm256_castps_pd(ev), 0xD8)), zn = _mm256_castpd_ps(_mm256_permute4x64_pd(_mm256_castps_pd(od), 0xD8));
        const __m256 wf = _mm256_div_ps(b8, _mm256_sub_ps(zf, a8)), wn = _mm256_div_ps(b8, _mm256_sub_ps(zn, a8));
        _mm256_storeu_ps(far_ + i, _mm256_blendv_ps(wf, inf, _mm256_or_ps(_mm256_cmp_ps(zf, one, _CMP_GE_OQ), _mm256_cmp_ps(wf, z0, _CMP_LE_OQ))));
        _mm256_storeu_ps(near_ + i, _mm256_blendv_ps(wn, inf, _mm256_cmp_ps(wn, z0, _CMP_LE_OQ)));
    }
}
/* all levels of a picture of tiles: the largest of four each */
void hd_levels(ps3_hide_pic* p, const float* g, float* const* lv)
{
    memcpy(lv[0], g, HIDE_W * HIDE_H * 4);
    for (int l = 1; l < HIDE_LV; l++) {
        const float* u = lv[l - 1]; const int uw = p->w[l - 1], uh = p->h[l - 1];
        for (int y = 0; y < p->h[l]; y++) for (int x = 0; x < p->w[l]; x++) {
            const int x1 = (std::min)(2 * x + 1, uw - 1), y1 = (std::min)(2 * y + 1, uh - 1);
            lv[l][y * p->w[l] + x] = (std::max)((std::max)(u[2 * y * uw + 2 * x], u[2 * y * uw + x1]), (std::max)(u[y1 * uw + 2 * x], u[y1 * uw + x1]));
        }
    }
}
/* memory of a picture: HIDE_PX numbers per set of levels. b and raw only for the newest ones */
void hd_place(ps3_hide_pic* p, float* a, float* b, float* raw)
{
    int at = 0;
    for (int l = 0; l < HIDE_LV; l++) { p->w[l] = (HIDE_W + (1 << l) - 1) >> l; p->h[l] = (HIDE_H + (1 << l) - 1) >> l; p->lv[l] = a + at; p->fr[l] = b ? b + at : NULL; at += p->w[l] * p->h[l]; }
    p->raw = raw;
}
/* t2: farthest and nearest depth per tile (things that move by themselves count as endlessly far: they never cover anything);
 * most: how far the camera will have moved, at most, when these tiles are used.
 *
 * What a spot s of the picture covered may come into sight when the camera moves by d: the new line of sight to something behind s
 * crosses depth z at s + v / z in the old picture, v = (dx - u dz, dy - w dz) for the spot's direction (u, w, 1). So the surface at s,
 * nearest depth n, still covers it unless it ends between s and s + v / n. Where it does, what lies behind its edge was never seen:
 * where that gap can be wider than HD_T tiles, the tile covers nothing; where it stays narrower, it counts as filled with the farthest
 * thing beside it (a mistake would be a strip of at most HD_T tiles for two frames; offline 1 pixel in 65,000 boxes). Beyond the
 * picture's edge nothing is known either. Otherwise the tile covers what is farther than it and its neighbours. */
#ifndef HD_T
#define HD_T 2.0f                           /* tiles; HIDE_MODE=1: 100 */
#endif
void hd_tiles(ps3_hide_pic* p, const float* t2, const float* most)
{
    const float *cam = p->m, *X = cam, *Y = cam + 4, *W = cam + 12;
    hd_rays(p);
    memcpy(p->most, most, 12);
    /* the movement in tiles at distance 1: across the picture's middle, and towards it */
    const float mx = hide_dot(X, most) * 0.5f * HIDE_W, my = -hide_dot(Y, most) * 0.5f * HIDE_H, mz = hide_dot(W, most);
    p->out[0] = -(mx + mz * 0.5f * HIDE_W); p->out[1] = mx - mz * 0.5f * HIDE_W; p->out[2] = my - mz * 0.5f * HIDE_H; p->out[3] = -(my + mz * 0.5f * HIDE_H);
    static float far_[HIDE_W * HIDE_H], near_[HIDE_W * HIDE_H], g[HIDE_W * HIDE_H], op[HIDE_W * HIDE_H];
    const __m256 inf = _mm256_set1_ps(1e9f), z0 = _mm256_setzero_ps();
    hd_dist(cam, t2, far_, near_);
    hd_levels(p, near_, p->fr);
    if (g_hide_check) memcpy(p->raw, far_, sizeof far_);
    const __m256 T8 = _mm256_set1_ps(g_hide_mode & 1 ? 100.f : g_hide_mode & 2 ? 0.f : HD_T);
    const __m256 all = _mm256_castsi256_ps(_mm256_set1_epi32(-1)), h = _mm256_set1_ps(0.5f); const __m256i one_ = _mm256_set1_epi32(1);
    const __m256 mx8 = _mm256_set1_ps(mx), my8 = _mm256_set1_ps(my), mz8 = _mm256_set1_ps(mz), W8 = _mm256_set1_ps((float)HIDE_W), H8 = _mm256_set1_ps((float)HIDE_H);
    for (int y = 0; y < HIDE_H; y++) for (int x = 0; x < HIDE_W; x += 8) {
        const int i = y * HIDE_W + x; const __m256 n = _mm256_loadu_ps(near_ + i), f = _mm256_loadu_ps(far_ + i);
        const __m256 cx = _mm256_add_ps(_mm256_set1_ps((float)x + 0.5f), _mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7)), cy = _mm256_set1_ps((float)y + 0.5f);
        const __m256 vx = _mm256_div_ps(_mm256_sub_ps(mx8, _mm256_mul_ps(_mm256_sub_ps(cx, _mm256_set1_ps(0.5f * HIDE_W)), mz8)), n);
        const __m256 vy = _mm256_div_ps(_mm256_sub_ps(my8, _mm256_mul_ps(_mm256_sub_ps(cy, _mm256_set1_ps(0.5f * HIDE_H)), mz8)), n);
        const __m256 l = _mm256_sqrt_ps(_mm256_add_ps(_mm256_mul_ps(vx, vx), _mm256_mul_ps(vy, vy)));
        /* nothing right in front of the camera; no more than 40 tiles; less than a pixel at 1080p needs no look */
        const __m256 close = _mm256_cmp_ps(n, _mm256_set1_ps(100.f), _CMP_LT_OQ), sky = _mm256_cmp_ps(f, _mm256_set1_ps(1e8f), _CMP_GT_OQ), lng = _mm256_cmp_ps(l, _mm256_set1_ps(40.f), _CMP_GT_OQ), few = _mm256_cmp_ps(l, _mm256_set1_ps(0.1f), _CMP_LT_OQ), strict = _mm256_cmp_ps(l, T8, _CMP_GT_OQ);
        __m256 open = _mm256_or_ps(close, _mm256_andnot_ps(few, _mm256_or_ps(lng, _mm256_and_ps(strict, _mm256_cmp_ps(f, _mm256_add_ps(_mm256_mul_ps(n, _mm256_set1_ps(1.3f)), _mm256_set1_ps(200.f)), _CMP_GT_OQ)))));      /* the last: its edge is in this very tile */
        __m256 far8 = f;
        const __m256 look = _mm256_andnot_ps(_mm256_or_ps(few, sky), all);
        if (_mm256_movemask_ps(_mm256_andnot_ps(open, look))) {
            const __m256 lim = _mm256_add_ps(_mm256_mul_ps(f, _mm256_set1_ps(1.15f)), _mm256_set1_ps(100.f)), l5 = _mm256_add_ps(_mm256_min_ps(l, _mm256_set1_ps(40.f)), h);
            const __m256i c = _mm256_add_epi32(_mm256_cvttps_epi32(l5), one_); const __m256 st = _mm256_div_ps(l5, _mm256_mul_ps(_mm256_max_ps(l, _mm256_set1_ps(0.1f)), _mm256_cvtepi32_ps(c)));
            const __m256 sx = _mm256_mul_ps(vx, st), sy = _mm256_mul_ps(vy, st);      /* c steps of about a tile */
            __m256i left = c;
            for (int q = 1; q <= 41; q++) {
                const __m256 go = _mm256_andnot_ps(open, _mm256_and_ps(look, _mm256_castsi256_ps(_mm256_cmpgt_epi32(left, _mm256_setzero_si256())))); if (!_mm256_movemask_ps(go)) break;
                left = _mm256_sub_epi32(left, one_);
                const __m256 px = _mm256_add_ps(cx, _mm256_mul_ps(sx, _mm256_set1_ps((float)q))), py = _mm256_add_ps(cy, _mm256_mul_ps(sy, _mm256_set1_ps((float)q)));
                const __m256 in_ = _mm256_and_ps(_mm256_and_ps(_mm256_cmp_ps(px, z0, _CMP_GE_OQ), _mm256_cmp_ps(px, W8, _CMP_LT_OQ)), _mm256_and_ps(_mm256_cmp_ps(py, z0, _CMP_GE_OQ), _mm256_cmp_ps(py, H8, _CMP_LT_OQ))), ask = _mm256_and_ps(go, in_);
                const __m256i at = _mm256_add_epi32(_mm256_mullo_epi32(_mm256_cvttps_epi32(py), _mm256_set1_epi32(HIDE_W)), _mm256_cvttps_epi32(px));
                const __m256 g8 = _mm256_mask_i32gather_ps(z0, far_, _mm256_and_si256(at, _mm256_castps_si256(ask)), ask, 4);
                far8 = _mm256_max_ps(far8, g8);
                open = _mm256_or_ps(open, _mm256_or_ps(_mm256_andnot_ps(in_, go), _mm256_and_ps(_mm256_and_ps(ask, strict), _mm256_cmp_ps(g8, lim, _CMP_GT_OQ))));
            }
        }
        _mm256_storeu_ps(g + i, far8); _mm256_storeu_ps(op + i, _mm256_and_ps(open, inf));
    }
    hd_grow(g, far_, 1);                                      /* and its neighbours */
    for (int i = 0; i < HIDE_W * HIDE_H; i += 8) _mm256_storeu_ps(g + i, _mm256_max_ps(_mm256_loadu_ps(far_ + i), _mm256_loadu_ps(op + i)));
    hd_levels(p, g, p->lv);
}
/* the same for a picture that is kept: ready for a camera that stands up to HIDE_NEAR away from it, in whatever direction. A spot moves
 * by at most HIDE_NEAR / n of the lengths below (across, and to or fro at the picture's corner); looked at is the whole square around it */
void hd_tiles_round(ps3_hide_pic* p, const float* t2)
{
    const float *cam = p->m, *X = cam, *Y = cam + 4, *W = cam + 12;
    hd_rays(p); p->most[0] = p->most[1] = p->most[2] = 0.f;
    const float ax = sqrtf(hide_dot(X, X)) * 0.5f * HIDE_W, ay = sqrtf(hide_dot(Y, Y)) * 0.5f * HIDE_H, c2 = 0.25f * (HIDE_W * HIDE_W + HIDE_H * HIDE_H);
    const float R = HIDE_NEAR * sqrtf((std::max)(ax, ay) * (std::max)(ax, ay) + c2 * hide_dot(W, W));
    p->out[0] = p->out[1] = p->out[2] = p->out[3] = R;
    static float far_[HIDE_W * HIDE_H], near_[HIDE_W * HIDE_H], r[5][HIDE_W * HIDE_H], g[HIDE_W * HIDE_H];
    hd_dist(cam, t2, far_, near_);
    hd_grow(far_, r[0], 1); hd_grow(r[0], r[1], 1); hd_grow(r[1], r[2], 2); hd_grow(r[2], r[3], 4); hd_grow(r[3], r[4], 8);      /* 1, 2, 4, 8, 16 tiles around */
    const __m256 R8 = _mm256_set1_ps(R), inf = _mm256_set1_ps(1e9f), T8 = _mm256_set1_ps(HD_T);
    for (int i = 0; i < HIDE_W * HIDE_H; i += 8) {
        const __m256 n = _mm256_loadu_ps(near_ + i), f = _mm256_loadu_ps(far_ + i), l = _mm256_div_ps(R8, n);
        __m256 q = f;                                         /* the farthest thing it may pass */
        const float at[5] = { 0.1f, 1.f, 2.f, 4.f, 8.f };
        for (int k = 0; k < 5; k++) q = _mm256_blendv_ps(q, _mm256_loadu_ps(r[k] + i), _mm256_cmp_ps(l, _mm256_set1_ps(at[k]), _CMP_GT_OQ));
        const __m256 edge = _mm256_or_ps(_mm256_cmp_ps(q, _mm256_add_ps(_mm256_mul_ps(f, _mm256_set1_ps(1.15f)), _mm256_set1_ps(100.f)), _CMP_GT_OQ),
                                         _mm256_cmp_ps(f, _mm256_add_ps(_mm256_mul_ps(n, _mm256_set1_ps(1.3f)), _mm256_set1_ps(200.f)), _CMP_GT_OQ));
        const __m256 open = _mm256_or_ps(_mm256_or_ps(_mm256_cmp_ps(n, _mm256_set1_ps(100.f), _CMP_LT_OQ), _mm256_cmp_ps(l, _mm256_set1_ps(16.f), _CMP_GT_OQ)), _mm256_and_ps(_mm256_cmp_ps(l, T8, _CMP_GT_OQ), edge));
        _mm256_storeu_ps(g + i, _mm256_max_ps(q, _mm256_and_ps(open, inf)));
    }
    /* near the picture's edge the square reaches over it: nothing known there */
    for (int y = 0; y < HIDE_H; y++) for (int x = 0; x < HIDE_W; x++) {
        const int e = (std::min)((std::min)(x, HIDE_W - 1 - x), (std::min)(y, HIDE_H - 1 - y)); if (e > 16) { x = HIDE_W - 18; continue; }
        const float l = R / near_[y * HIDE_W + x]; if (l > 0.1f && l > (float)e) g[y * HIDE_W + x] = 1e9f;
    }
    /* its neighbours, but what covers nothing for itself stays one tile */
    for (int i = 0; i < HIDE_W * HIDE_H; i += 8) { const __m256 v = _mm256_loadu_ps(g + i), o = _mm256_cmp_ps(v, _mm256_set1_ps(9.9e8f), _CMP_GE_OQ); _mm256_storeu_ps(near_ + i, _mm256_and_ps(o, inf)); _mm256_storeu_ps(g + i, _mm256_blendv_ps(v, _mm256_loadu_ps(far_ + i), o)); }
    hd_grow(g, far_, 1);
    for (int i = 0; i < HIDE_W * HIDE_H; i += 8) _mm256_storeu_ps(g + i, _mm256_max_ps(_mm256_loadu_ps(far_ + i), _mm256_loadu_ps(near_ + i)));
    hd_levels(p, g, p->lv);
}
/* the most the camera can have moved when a picture that is ready now is used: today's distance from it and two more frames' steps */
void hd_most(const float* pos, const float* now, const float* before, float* most) { for (int k = 0; k < 3; k++) most[k] = now[k] - pos[k] + 2.0f * (now[k] - before[k]); }
/* may a job with its camera at c use tiles made for `most`? */
int hd_fits(const ps3_hide_pic* p, const float* c)
{
    const float d[3] = { c[0] - p->pos[0], c[1] - p->pos[1], c[2] - p->pos[2] }, mm = hide_dot(p->most, p->most); float a = mm > 1e-6f ? hide_dot(d, p->most) / mm : 0.f; a = a < 0.f ? 0.f : a > 1.f ? 1.f : a;
    const float e[3] = { d[0] - a * p->most[0], d[1] - a * p->most[1], d[2] - a * p->most[2] };
    return hide_dot(e, e) <= 2.5f * 2.5f;
}
