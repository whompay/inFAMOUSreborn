/* local: the item loop's short way for draws of the normal picture (and of depth passes with more than one vertex stream) whose
 * object never moves: the material's commands as always, then the entry's number instead of the draw (ps3emu/ps3_statdraw.h).
 * What 0x9838 / 0xB2C8 would have computed the walker computes, with e8_pd_rows below: same operations, same bits. */
#pragma once
typedef struct { uint32_t on, depth, q_ok, sig, var, end, head, n, sten, last, pull, flags, words, item; uint8_t regs[40]; } e8_pd;   /* end: put position behind the open list, 0 = none; last: entry and pull of the draw before */
static __m128 s_pd_c0, s_pd_c1;          /* the module's constants at 0x121A0 and 0x12200 */

/* ---- in the walker's and the renderer's threads, between sd_fp_job and sd_fp_back ---- */
static __attribute__((noinline)) void e8_pd_fix(PdEnt* e)
{
    __m128 m[3], raw[3], inv[3], k;
    if (!s_h8_ready) h8_init();
    for (int i = 0; i < 3; i++) m[i] = sd_fin(_mm_loadu_ps(e->m + 4 * i));
    e8_inverse(m, raw, inv, &k);
    for (int i = 0; i < 3; i++) _mm_storeu_ps(e->raw + 4 * i, raw[i]);
    _mm_storeu_ps(e->k, k);
}
static __attribute__((noinline)) uint32_t e8_pd_rows(const PdHead* H, const PdEnt* e, const uint8_t* it, uint16_t* reg, uint16_t* rows, float (*out)[4])
{
    uint16_t r[PDR_N]; uint32_t nb = 0; float* o = out[0]; const uint8_t* const h = H->base;
    for (int i = 0; i < PDR_N; i++) r[i] = (uint16_t)(h[PDH_REG + 2 * i] << 8 | h[PDH_REG + 2 * i + 1]);
    const uint8_t* const F = it + 4;
#define PD_BLOCK(K) if (r[K] != 0xFFFFu) for (int once = (reg[nb] = r[K], rows[nb++] = k_pd_rows[K], 1); once; once = 0, o += 4 * k_pd_rows[K])
    const __m128 last = e8_xyz(_mm_sub_ps(_mm_loadu_ps(e->m + 12), e8_fq(h + PDH_EYE)), 1.0f);
    __m128 m[4]; for (int i = 0; i < 3; i++) m[i] = sd_fin(_mm_loadu_ps(e->m + 4 * i));
    m[3] = sd_fin(last);
    PD_BLOCK(PDR_WORLD) { memcpy(o, e->m, 48); _mm_storeu_ps(o + 12, last); }
    PD_BLOCK(PDR_MVP) {
        __m128 p[4], q[4];
        for (int i = 0; i < 4; i++) p[i] = e8_fq(H->proj + 16 * i);
        for (int i = 0; i < 4; i++) q[i] = e8_mix4(p, e8_xyz(m[i], i == 3 ? 1.0f : 0.0f));
        if ((H->flags & PDF_ONE) && (it[0] & 128)) {   /* pulled towards the viewer */
            const __m128 b[4] = { _mm_setr_ps(1, 0, 0, 0), _mm_setr_ps(0, 1, 0, 0), _mm_setr_ps(0, 0, 1, 0), _mm_setr_ps(0, 0, d4_f(0x3AC49BA5u), 1) };
            for (int i = 0; i < 4; i++) q[i] = e8_mix4(b, q[i]);
        }
        for (int i = 0; i < 4; i++) _mm_storeu_ps(o + 4 * i, q[i]);
    }
    if ((r[PDR_INV] & r[PDR_EYE] & r[PDR_LIGHT]) != 0xFFFFu) {
        const __m128 flip = _mm_castsi128_ps(_mm_set1_epi32((int)0x80000000u)), k = _mm_loadu_ps(e->k);
        __m128 raw[3], inv[3]; for (int i = 0; i < 3; i++) { raw[i] = _mm_loadu_ps(e->raw + 4 * i); inv[i] = _mm_mul_ps(raw[i], k); }
        PD_BLOCK(PDR_INV) {
            const __m128 t = _mm_fmadd_ps(e8_mix3(raw, _mm_xor_ps(s_pd_c0, flip)), k, s_pd_c1);
            const __m128 lo = _mm_unpacklo_ps(inv[0], inv[2]), hi = _mm_unpackhi_ps(inv[0], inv[2]), l1 = _mm_unpacklo_ps(inv[1], t), h1 = _mm_unpackhi_ps(inv[1], t);
            _mm_storeu_ps(o, _mm_unpacklo_ps(lo, l1)); _mm_storeu_ps(o + 4, _mm_unpackhi_ps(lo, l1)); _mm_storeu_ps(o + 8, _mm_unpacklo_ps(hi, h1));
        }
        PD_BLOCK(PDR_EYE) {
            const __m128 back = _mm_fmadd_ps(e8_mix3(raw, _mm_xor_ps(m[3], flip)), k, s_pd_c1);
            _mm_storeu_ps(o, _mm_add_ps(e8_mix3(inv, e8_fq(H->eye2)), back));
        }
        PD_BLOCK(PDR_LIGHT) { __m128 l[3]; e8_lights_at(H->light, d4_rf(H->light + 48), inv, l); for (int i = 0; i < 3; i++) _mm_storeu_ps(o + 4 * i, l[i]); }
    }
    PD_BLOCK(PDR_SET) { o[0] = d4_mul(d4_flt(F[3] & 31), d4_opaque(d4_f(0x3D042108u))); o[1] = o[2] = o[3] = 0.0f; }   /* 1..3: leftovers of the stack in the original */
    PD_BLOCK(PDR_TINT) {
        const __m128 k = d4_sp(d4_f(0x3B808080u)), four = d4_sp(4.0f), two = d4_sp(2.0f);
        for (int i = 0; i < 3; i++) {
            const __m128i c = _mm_shuffle_epi8(_mm_cvtsi32_si128((int)d4_r32(it + 8 + 4 * i)), _mm_setr_epi8(3, -1, -1, -1, 2, -1, -1, -1, 1, -1, -1, -1, 1, -1, -1, -1));
            _mm_storeu_ps(o + 4 * i, e8_xyz(_mm_fmsub_ps(_mm_mul_ps(_mm_cvtepi32_ps(c), k), four, two), 0.0f));
        }
    }
    PD_BLOCK(PDR_B2) { o[0] = d4_mul(d4_flt(F[2]), d4_opaque(1.0f / 64.0f)); o[1] = o[2] = o[3] = 0.0f; }
    PD_BLOCK(PDR_B1) _mm_storeu_ps(o, d4_sp(d4_mul(d4_flt(F[1]), d4_opaque(1.0f / 256.0f))));
#undef PD_BLOCK
    return nb;
}

/* ---- the job ---- */
/* the registers this job's draws set (Q) */
static __attribute__((noinline)) void e8_pd_regs(e8_pd* s, const uint8_t* ls, uint32_t G)
{
    static const uint8_t at[PDR_N] = { 0x18, 0x1C, 0x20, 0x2C, 0x30, 0x28, 0x34, 0x38, 0x4C };
    const uint8_t* const q = ls + G + 1152; uint8_t* const r = s->regs; uint8_t was[40]; memcpy(was, r, 40);
    int ok = q[0] >= 1 && q[0] <= 6 && (s->depth ? d4_r32(q + 0x1C) < 512 : (int32_t)d4_r32(q + 0x3C) < 0);
    for (int i = 0; i < PDR_N; i++) {
        uint32_t v = d4_r32(q + at[i]);
        if ((int32_t)v < 0 || (s->depth && i != PDR_MVP && i != PDR_LIGHT)) v = 0xFFFFu; else if (v + k_pd_rows[i] > 512) ok = 0;
        r[2 * i] = (uint8_t)(v >> 8); r[2 * i + 1] = (uint8_t)v;
    }
    const uint8_t none = 0xFF; const uint32_t f = (s->depth ? PDF_ONE : 0) | (r[2 * PDR_MVP] == none ? 0 : PDF_PROJ) | (r[2 * PDR_LIGHT] == none ? 0 : PDF_LIGHT) | (r[2 * PDR_EYE] == none ? 0 : PDF_EYE2);
    s->flags = f; s->words = pd_head_words(f); s->item = s->depth ? 4 : 4 * PD_ITEM_WORDS; s->pull = s->depth ? q[0x17] & 32 : 0;
    r[18] = (uint8_t)(f >> 8); r[19] = (uint8_t)f; memcpy(r + 20, q, 19); r[39] = 0;
    if (memcmp(was, r, 40)) s->end = 0;   /* an open list has the registers of the material before */
    for (int k = 0; k < q[0] && k < 6; k++) if (q[7 + k] > 2 || q[1 + k] > 15) ok = 0;
    uint64_t a, b; uint32_t c; memcpy(&a, q, 8); memcpy(&b, q + 8, 8); memcpy(&c, q + 15, 4);
    a = (a ^ (b * 0x9E3779B97F4A7C15ull)) * 0xC2B2AE3D27D4EB4Full; a = (a ^ a >> 32 ^ c) * 0x9E3779B97F4A7C15ull;
    s->sig = (uint32_t)(a >> 32); s->var = (uint32_t)(a >> 28) & 15; s->q_ok = ok;
    s->sten = !s->depth && (d4_r32(q + 0x14) & 7) != 0;
}
static __attribute__((noinline)) void e8_pd_start(e8_pd* s, const uint8_t* ls, uint32_t G, int step, int fast, int direct)
{
    memset(s, 0, sizeof *s);
    if (!g_pd_on || (s_sd_test <= 0 || s_sd_test == 3 ? (step || !fast || !direct) : step)) return;
    s->depth = ls[G + 772] != 0;
    if (!s->depth && (ls[G + 773] != 0 || ls[G + 775] != 0)) return;
    if (__builtin_expect(!g_pd_rows, 0)) { if (!s_h8_ready) h8_init(); s_pd_c0 = e8_fq(ls + 0x121A0); s_pd_c1 = e8_fq(ls + 0x12200); g_pd_fix = e8_pd_fix; _ReadWriteBarrier(); g_pd_rows = e8_pd_rows; }
    s->on = 1;
    e8_pd_regs(s, ls, G);
}
D4_INL uint32_t e8_pd_entry(const e8_pd* s, uint32_t rec)
{
    if (!SD_IN_AREA(rec) || (rec & 15)) return 0;
    const PdSlot* const t = pd_find(rec | s->var, 0);
    if (!t) return 0;
    const uint32_t i = __atomic_load_n(&t->idx, __ATOMIC_ACQUIRE);
    return i - 1u < PD_ENTS - 1u && t->sig == s->sig ? i : 0;
}
/* will the next item go this way? (its material may still change the answer: then its blocks are read without a prefetch) */
D4_INL int e8_pd_soon(const e8_pd* s, uint32_t rec) { const uint32_t i = s->q_ok ? e8_pd_entry(s, rec) : 0; if (i) { const char* q = (const char*)&g_pd_ent[i]; for (int k = 0; k < 4; k++) _mm_prefetch(q + 64 * k, _MM_HINT_T0); } return i != 0; }
/* behind a normal draw: ask for an entry */
static __attribute__((noinline)) void e8_pd_hint(spu_context* ctx, const e8_pd* s, u128 vsp, u128 vB, uint32_t rec, uint32_t tri)
{
    if (rec & 15) return;
    PdSlot* const t = pd_find(rec | s->var, 1); const uint16_t now = (uint16_t)(g_sd_tick | 1u);
    if (!t || t->idx || (t->asked && (uint16_t)(now - t->asked) < 200u)) return;
    t->asked = now;
    e8_out out = { ctx, vB, spu_ai(vsp, -352), 400, { 0, 0, vB._u32[0] } };
    e8_load(&out);
    uint8_t* const p = e8_open(&out, 4 + 4 * PD_HINT_WORDS, 0xBD98);
    if (p) { e8_w32(p, PD_HINT_WORDS << 18 | 0x40000100u); e8_w32(p + 4, PD_HINT); e8_w32(p + 8, rec | s->var); e8_w32(p + 12, s->sig); e8_w32(p + 16, tri); memcpy(p + 20, s->regs + 20, 20); }
    e8_sync(&out);
}
D4_INL void e8_pd_head(uint8_t* p, const uint8_t* ls, uint32_t G, const e8_pd* s)   /* the words behind the first */
{
    memcpy(p, s->regs, 40); memcpy(p + PDH_EYE, ls + G + 0xB0, 16); p += PDH_VAR;
    if (s->flags & PDF_PROJ) { memcpy(p, ls + G + 112, 64); p += 64; }
    if (s->flags & PDF_LIGHT) { memcpy(p, ls + G + 0xC0, 48); memcpy(p + 48, ls + G + 1152 + 0xB8, 4); p += 52; }
    if (s->flags & PDF_EYE2) memcpy(p, ls + G + 0x100, 16);
}
static void sd_test_pd_put(const uint8_t* head, const uint8_t* item);
D4_INL void e8_pd_put(spu_context* ctx, e8_pd* s, u128 vsp, u128 vB, uint32_t G, uint32_t D, uint32_t S, uint32_t C, uint32_t i)
{
    uint8_t* ls = ctx->ls; const uint32_t B = vB._u32[0], tri = g_pd_ent[i].n / 3;
    if (__builtin_expect(s->sten, 0)) {   /* the stencil reference, as 0x9838 */
        const uint32_t f = ls[D] & 7u;
        if (d4_r32(ls + S + 21692) != f) {
            e8_out out = { ctx, vB, spu_ai(vsp, -848), 848, { 0, 0, B } }; uint8_t* p;
            e8_load(&out);
            if ((p = e8_open(&out, 32, 0xB1F0)) != 0) { e8_w64(p, 0x000C0330u, 519); e8_w64(p + 8, f, 255); e8_w64(p + 16, 0x000C0350u, 519); e8_w64(p + 24, f, 255); }
            e8_sync(&out); ls = ctx->ls;
            e8_w32(ls + S + 21692, f);
        }
    }
    const uint32_t P = d4_r32(ls + B + 8);
    if (P == s->end && P && !e8_list_open(ls + s->head, (s->words + (s->item >> 2) * s->n) << 18 | 0x40000100u, PD_LIST | s->n)) s->end = 0;
    if (P != s->end || !P || P + s->item > d4_r32(ls + B + 4) || s->n >= PD_LIST_MAX) {
        e8_out out = { ctx, vB, spu_ai(vsp, -352), 400, { 0, 0, B } };
        e8_load(&out);
        uint8_t* const p = e8_open(&out, 4 + 4 * s->words + s->item, 0xBD98);
        e8_sync(&out); s->end = 0;
        if (!p) return;   /* as a draw whose block finds no room */
        ls = ctx->ls;
        e8_pd_head(p + 8, ls, G, s);
        s->head = (uint32_t)(p - ls); s->n = 0; s->end = out.b.P - s->item;
    }
    uint8_t* const q = ls + s->end;
    if (s->depth) {
        uint32_t v = i | ((ls[D] & s->pull) ? SD_PULL : 0);
        if (s->last && ((v ^ s->last) & SD_PULL) && !memcmp(g_pd_ent[s->last & ~SD_PULL].m, g_pd_ent[i].m, 64)) v ^= SD_PULL;   /* 0xB2C8 sends no matrix when the draw before had the same one, so the pull of that draw stays */
        s->last = v; e8_w32(q, v);
    } else { e8_w32(q, i); memcpy(q + 4, ls + D, 4); memcpy(q + 8, ls + D + 0x14, 12); }
    s->n++; s->end += s->item;
    if (__builtin_expect(s_sd_test == 2, 0)) sd_test_pd_put(ls + s->head + 8, q);
    e8_w64(ls + s->head, (s->words + (s->item >> 2) * s->n) << 18 | 0x40000100u, PD_LIST | s->n);
    e8_w32(ls + B + 8, s->end);
    e8_w32(ls + C + 8, d4_r32(ls + C + 8) + 1);
    e8_w32(ls + C + 20, d4_r32(ls + C + 20) + tri);
}
