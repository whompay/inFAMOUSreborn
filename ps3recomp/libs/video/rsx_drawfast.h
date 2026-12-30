/* local relay "walk": the draw path of a chunk helper written by hand (gcm_walkfast.h calls it through g_wf_ops; included at the end of
 * rsx_d3d12_backend.c's draw callbacks).
 *
 * Between two draws of a chunk hardly anything but the vertex offsets, the index run, some constants and a texture changes. So the
 * parts of a draw record that come from the other registers are worked out once (wf_build, with the old functions) and copied from
 * then on, until the decoder sees a register that is not one of those. What stays per draw: index range, vertex cache key and job,
 * changed textures and their samplers, the constants the vertex program reads. Same records, cache keys and constant slots as
 * d3d12_draw_indexed_one / vc_lookup / vp_record_cb; anything unusual goes to those (wf_old). */
typedef struct WfCtx {
    __attribute__((aligned(64))) D3D12DrawRecord t;                /* everything that does not change from draw to draw */
    int ok;                                                        /* cleared by the decoder when another register is written */
    int fpok, sampok, dlq, dlcomp, note, lift;
    u64 pdplan;                                                    /* rsx_picdraw.h: what a vertex consists of, 0 = not worked out */
    u32 map_gen, nrun; int vsi; u32 vsh; const VPVSEntry* ve;
    struct { u16 a, n; } run[260];
    __attribute__((aligned(32))) float epi[8]; float zs, zo, zin[4];
    u32 dl_n, dl_last, dl_zeta;                                    /* scene draws not yet reported to DLSS */
    u64 n_fast, n_old, n_build;
} WfCtx;
static WfCtx* s_wf_all[CP_MAXCTX]; static volatile LONG s_wf_n;
extern volatile u32 g_gcm_map_gen;
extern u32 cellGcmResolveLocated(int local, u32 offset);
extern uint8_t* vm_base;
static __forceinline BackendCtx* wf_tls(void) { return t_bc; }
static void d3d12_bind_texture(void* ud, u32 unit, const rsx_texture_state* tex);

int rsx_walk_fast(void)
{
    static int v = -1;
    if (v < 0) {
        const char* e = getenv("WALK_FAST"); v = !(e && *e == '0') && !fade_on();
        /* looks into single draws live in the old code */
        static const char* const dbg[] = { "VP_MVP", "RSX_DBG_CB", "DBG_ZOOM", "VPC_DUMP_FP", "VPC_DUMP_VS", "VP_FIXPROJ", "VP_NOFIXPROJ", "FADEPROBE", "FADEMESH",
            "FP_DUMP", "FPK_DBG", "VP_NOFREQ", "RSX_MHIST", "RSX_TRACE", "IMM_MTRACE", "STENCIL_LOG", "CUBEDBG", "MOVIE_BIND", "TEXFMTDBG", "TEX_RESOLVE_AUTO",
            "TEX_PROBE", "FRAME_DRAWS", "RSX_LIVE_FEED_DBG", "FLICK", "VTX_CHECK", "SEQ_DBG", "TCONST_DBG", "PS3_MILESTONE_OUT" };
        for (size_t i = 0; i < sizeof dbg / sizeof *dbg; i++) { const char* x = getenv(dbg[i]); if (x && *x && *x != '0') { v = 0; fprintf(stderr, "[WALK_FAST] off: %s is set%c", dbg[i], 10); } }
        { const char* x = getenv("VCB_DEDUP"); if (x && *x == '0') v = 0; }
        { const char* x = getenv("VCB_CMP"); if (x && *x == '1') v = 0; }
        fprintf(stderr, "[WALK_FAST] draw commands by the hand-written path: %s (WALK_FAST=0 off)%c", v ? "ON" : "off", 10);
    }
    return v && !(rf_opt() & 32768) && !s_inst_log && !(g_abx & ~0xFFF) && !g_rsx_live_off;
}
static WfCtx* wf_ctx(BackendCtx* bc)
{
    if (bc->wf) return bc->wf;
    WfCtx* const W = (WfCtx*)_aligned_malloc(sizeof(WfCtx), 64); if (!W) return NULL;
    memset(W, 0, sizeof *W); W->map_gen = g_gcm_map_gen - 1u;
    const LONG k = InterlockedIncrement(&s_wf_n) - 1; if (k < CP_MAXCTX) s_wf_all[k] = W;
    return bc->wf = W;
}

#define t_bc bc   /* every function below has its context in bc */
/* ---- textures ---- */
static void wf_bind(BackendCtx* bc, WfCtx* W, u32 unit, const rsx_texture_state* tex)
{
    const u32 width = tex->image_rect >> 16, height = tex->image_rect & 0xFFFFu, format = (tex->format >> 8) & 0xFFu, base = format & 0x9Fu;
    if (!width || !height) return;
    const int depth = base >= 0x90 && base <= 0x93;
    if (unit >= RSX_D3D_TEX_UNITS || !(base == 0x85 || base == 0x8B || base == 0x95 || (base >= 0x86 && base <= 0x88) || base == 0x9A ||
                                       (depth && (shadow_lit_on() || shadows_on())))) {
        d3d12_bind_texture(NULL, unit, tex); W->ok = 0; return;      /* 8-bit and unknown formats */
    }
    CurTex* const c = &bc->cur_texs[unit];
    if (unit < 4 && ((c->fmt | format) & 0x40u)) W->fpok = 0;        /* texel coordinates: the size is a fragment constant */
    c->samp = samp_key_from_regs(tex->filter, tex->address, tex->control0) | samp_border_bits(tex->border_color);
    c->off = cellGcmResolveLocated((tex->format & 3u) == 1u, tex->offset);
    c->raw = tex->offset; c->w = width; c->h = height; c->fmt = format; c->ctrl1 = tex->control1;
    const u32 m = depth ? 0u : (((tex->address >> 12) & 0xFu) == 1u ? 1u : 0u) | (((tex->address >> 20) & 0xFu) ? 2u : 0u);
    c->zf = ((tex->address >> 28) & 0xFu) | m << 8;
    c->cube = (tex->format & 4u) ? 1 : 0; c->mips = tex->format >> 16; c->set = 1;
    W->sampok = 0;
    if (W->ok) {
        W->t.tex[unit].off = c->off; W->t.tex[unit].raw = c->raw; W->t.tex[unit].w = width; W->t.tex[unit].h = height; W->t.tex[unit].fmt = format;
        W->t.tex[unit].ctrl1 = c->ctrl1; W->t.tex[unit].mips = c->mips; W->t.tex[unit].zf = c->zf; W->t.tex[unit].cube = c->cube; W->t.tex[unit].set = 1;
    }
}
static void wf_note_flush(WfCtx* W)
{
#ifdef PS3RECOMP_DLSS
    if (W->dl_n) { rsx_dlss_note_many(W->dl_n, W->dl_last, W->dl_zeta); W->dl_n = 0; }
#endif
}
static int* wf_chunk_begin(const rsx_state* st)
{
    static int none;
    BackendCtx* const bc = wf_tls(); WfCtx* const W = wf_ctx(bc); if (!W) return &none;
    W->ok = 0; bc->current_rsx_state = st;
    if (W->map_gen != g_gcm_map_gen) {                               /* a texture's address may have moved without its registers changing */
        W->map_gen = g_gcm_map_gen; rsx_state* const s = (rsx_state*)st;
        for (u32 i = 0; i < RSX_MAX_TEXTURES; i++) s->textures[i].dirty = 1;
        s->texture_dirty = 1;
    }
    return &W->ok;
}
static void wf_chunk_end(void) { WfCtx* const W = wf_tls()->wf; if (W) { wf_note_flush(W); W->ok = 0; } }
static void wf_begin(rsx_state* st, u32 touched)
{
    BackendCtx* const bc = wf_tls(); WfCtx* const W = bc->wf;
    bc->current_rsx_state = st;
    if (st->vertex_dirty) s_vsattr_chg = 1;
    if (st->texture_dirty)
        for (u32 i = 0; i < RSX_MAX_TEXTURES; i++) if (st->textures[i].dirty) {
            if (W) wf_bind(bc, W, i, &st->textures[i]); else d3d12_bind_texture(NULL, i, &st->textures[i]);
            st->textures[i].dirty = 0; touched |= 1u << i;
        }
    /* tex_bound: the unit bound last holds an 8-bit texture (all threads share it: write only a change) */
    while (touched) {
        const u32 u = 31u - (u32)__builtin_clz(touched); const u32 r = st->textures[u].image_rect;
        if (!(r >> 16) || !(r & 0xFFFFu)) { touched &= ~(1u << u); continue; }
        const int b8 = ((st->textures[u].format >> 8) & 0x9Fu) == 0x81u;
        if (s_d3d.tex_bound != b8) s_d3d.tex_bound = b8;
        break;
    }
}

/* ---- the part of a record that lasts ---- */
static int wf_build(BackendCtx* bc, WfCtx* W, const rsx_state* st)
{
    const int par = s_d3d.vp_parity;
    if (!s_cp_mt || bc == &s_bc0 || !s_d3d.pipeline_ready || !s_d3d.vp_vb_mapped || !s_d3d.vp_root_sig || !s_d3d.vp_cb_mapped || !s_d3d.vp_fpcb_mapped) return 0;
    if (st->imm_active || !st->vertex_attribs[0].enabled || !st->shader_program || !vtx_indexed_on() || !vc_on() || !vc_pf_on() || !vib_ready(par) || !vcw_active() || drw_active() ||
        fpw_active() || !samp_pack_on() || s_geom_arm || g_geom_arm_req || shadow_skip_draw(st)) return 0;
    if (!vcw_ring_get(bc)) return 0;
    vp_pack_begin(st); vf_plan(st, st->vertex_base_index);
    if (!bc->vf_ok) return 0;
    for (u32 i = 0; i < bc->vpk; i++) if (bc->vfa[i].mode == 2 || bc->vfa[i].freq) return 0;
    D3D12DrawRecord* const dr = &W->t;
    wf_note_flush(W);
    memset(dr, 0, sizeof *dr);
    dr->vb_chunk = VC_CHUNK_ID; dr->vb_stride = bc->vstr; dr->vlay = bc->vlay; dr->topology = RSX_TOPOLOGY_TRIANGLES; dr->is_vp = 1;
    dr->fp_addr = st->shader_program; dr->fp_exp32 = fp_ctrl_bits(st->shader_control);
    dr->cull = rsx_cull_key(st); dr->sref = st->stencil_ref & 0xFFu; rec_zrange(dr);
    { const u32 m = st->color_mask; dr->cmask = ((m & 0x00010000u) ? 1u : 0u) | ((m & 0x00000100u) ? 2u : 0u) | ((m & 0x00000001u) ? 4u : 0u) | ((m & 0x01000000u) ? 8u : 0u); }
    dr->mrtk = rsx_mrt_key(st);
    dr->alpha_ctl = ((st->alpha_test_enable ? 1u : 0u) << 16) | ((st->alpha_func & 0xFFu) << 8) | (st->alpha_ref & 0xFFu);
    for (u32 u = 0; u < RSX_D3D_TEX_UNITS; u++) {
        const CurTex* const c = &bc->cur_texs[u];
        dr->tex[u].off = c->off; dr->tex[u].raw = c->raw; dr->tex[u].w = c->w; dr->tex[u].h = c->h; dr->tex[u].fmt = c->fmt; dr->tex[u].ctrl1 = c->ctrl1;
        dr->tex[u].mips = c->mips; dr->tex[u].zf = c->zf; dr->tex[u].cube = c->cube; dr->tex[u].set = c->set; dr->tex_rt[u] = -1;
    }
    dr->tex_slot = -1;
    W->vsi = dr->vs_idx = vp_get_vs(st);
    if (W->vsi < 0 || W->vsi >= s_d3d.vp_vs_n) return 0;
    dr->blend = st->blend_enable; dr->blend_key = rsx_blend_key(st, dr->blend); if (dr->mrtk & (1u << 20)) dr->blend_key = rsx_blend_key(st, 1);
    dr->rt_off = current_rt_off(&dr->rt_w, &dr->rt_h, dr->rt_mrt); rec_zeta(dr);
    dr->rt_fmt = st->surface_format;
    dr->vp_x = st->viewport_x; dr->vp_y = st->viewport_y; dr->vp_w = st->viewport_w; dr->vp_h = st->viewport_h;
    dr->fade_z = 1.0f;
    /* constants: the runs the program reads, and the viewport words behind them */
    const VPVSEntry* const ve = W->ve = &s_d3d.vp_vs[W->vsi]; W->vsh = ve->hash; W->nrun = 0;
    if (!ve->cvalid || ve->crel) { W->run[0].a = 0; W->run[0].n = 512; W->nrun = 1; }
    else for (u32 i = 0; i < 512u; ) {
        const u32 w = ve->cuse[i >> 5] >> (i & 31u); if (!w) { i = (i | 31u) + 1u; continue; }
        i += (u32)__builtin_ctz(w); u32 j = i + 1u;
        while (j < 512u) { const u32 z = ~ve->cuse[j >> 5] >> (j & 31u); if (z) { j += (u32)__builtin_ctz(z); break; } j = (j | 31u) + 1u; }
        if (j > 512u) j = 512u;
        W->run[W->nrun].a = (u16)i; W->run[W->nrun++].n = (u16)(j - i); i = j;
    }
    if (s_vsattr_chg || W->vsi != s_vsattr_last) {                   /* for the frame capture */
        s_vsattr_chg = 0; s_vsattr_last = W->vsi;
        for (int a = 0; a < 16; a++) { const rsx_vertex_attrib* va = &st->vertex_attribs[a]; VsAttrInfo* o = &s_vs_attr[W->vsi][a];
            o->en = (u8)(va->enabled ? 1 : 0); o->type = (u8)va->type; o->size = (u8)va->size; o->freq = (u8)va->frequency; o->stride = (u16)va->stride; o->loc = (u8)(va->offset >> 31); }
    }
    const float* const vs = st->viewport_scale; const float* const vo = st->viewport_offset; float* const e = W->epi;
    e[0] = e[1] = e[3] = 1.0f; e[4] = e[5] = e[7] = 0.0f;
    if (vs[2] != 0.0f) { e[2] = vs[2]; e[6] = vo[2]; }
    else if (zflat_on() && (vo[2] != 0.0f || st->clip_min == st->clip_max)) {
        float zo = vo[2] != 0.0f ? vo[2] : st->clip_min; if (!(zo >= 0.0f)) zo = 0.0f; if (zo > 1.0f) zo = 1.0f;
        e[2] = 0.0f; e[6] = zo;
    } else { e[2] = 1.0f; e[6] = 0.0f; }
    W->zs = e[2]; W->zo = e[6];
    W->zin[0] = vs[2]; W->zin[1] = vo[2]; W->zin[2] = st->clip_min; W->zin[3] = st->clip_max;
    W->dlq = W->dlcomp = W->note = 0;
#ifdef PS3RECOMP_DLSS
    if (dlss_hooks_on()) {
        if (rsx_dlss_probe_on()) return 0;
        W->dlq = rsx_dlss_draw_qualifies(st->depth_test_enable, dr->zeta_off, dr->zw, dr->zh, dr->rt_off, dr->rt_w, dr->rt_h, dr->vp_w, dr->vp_h, s_d3d.width, s_d3d.height);
        W->dlcomp = !W->dlq && dr->rt_off == 0 && !dr->blend && !st->depth_test_enable && dr->vp_w == s_d3d.width && dr->vp_h == s_d3d.height;
        W->note = W->dlq && ve->cvalid && !ve->crel; W->dl_zeta = dr->zeta_off;
        if (W->dlq) rsx_dlss_jitter_ndc(&e[4], &e[5]);
    }
#endif
    W->lift = lift_of(dr); lift_apply(e, W->lift, vs[2], vo[2]);
    W->fpok = 0; W->sampok = 0; W->pdplan = 0; W->ok = 1; W->n_build++;
    return 1;
}

/* ---- index list, vertex cache job ---- */
/* guest indices -> host, with the range of each 256 */
static void wf_indices(const u8* q, int is16, u32 n, u32* dst, u32* bmn, u32* bmx)
{
    for (u32 b = 0; b * 256u < n; b++) {
        const u32 k = n - b * 256u < 256u ? n - b * 256u : 256u; u32* const o = dst + b * 256u; u32 mn = 0xFFFFFFFFu, mx = 0, j = 0;
#if defined(__AVX2__)
        __m256i vn = _mm256_set1_epi32(-1), vx = _mm256_setzero_si256();
        if (is16) {
            const u8* const s = q + (size_t)b * 512u; const __m128i sw = _mm_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);
            for (; j + 8u <= k; j += 8u) { const __m256i v = _mm256_cvtepu16_epi32(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(s + (size_t)j * 2u)), sw));
                _mm256_storeu_si256((__m256i*)(o + j), v); vn = _mm256_min_epu32(vn, v); vx = _mm256_max_epu32(vx, v); }
        } else {
            const u8* const s = q + (size_t)b * 1024u; const __m256i sw = _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
            for (; j + 8u <= k; j += 8u) { const __m256i v = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(s + (size_t)j * 4u)), sw);
                _mm256_storeu_si256((__m256i*)(o + j), v); vn = _mm256_min_epu32(vn, v); vx = _mm256_max_epu32(vx, v); }
        }
        { __m128i a = _mm_min_epu32(_mm256_castsi256_si128(vn), _mm256_extracti128_si256(vn, 1)), c = _mm_max_epu32(_mm256_castsi256_si128(vx), _mm256_extracti128_si256(vx, 1));
          a = _mm_min_epu32(a, _mm_shuffle_epi32(a, 0x4E)); a = _mm_min_epu32(a, _mm_shuffle_epi32(a, 0xB1)); mn = (u32)_mm_cvtsi128_si32(a);
          c = _mm_max_epu32(c, _mm_shuffle_epi32(c, 0x4E)); c = _mm_max_epu32(c, _mm_shuffle_epi32(c, 0xB1)); mx = (u32)_mm_cvtsi128_si32(c); }
#endif
        for (; j < k; j++) { u32 v;
            if (is16) { const u8* const s = q + ((size_t)b * 256u + j) * 2u; v = (u32)s[0] << 8 | s[1]; } else { memcpy(&v, q + ((size_t)b * 256u + j) * 4u, 4); v = __builtin_bswap32(v); }
            o[j] = v; mn = v < mn ? v : mn; mx = v > mx ? v : mx; }
        bmn[b] = mn; bmx[b] = mx;
    }
}
static __forceinline void wf_wc_copy(char* d, const char* s, size_t n)     /* n: a multiple of 16; d: 16-byte aligned upload memory */
{
#if defined(__AVX2__)
    for (; n >= 32; n -= 32, d += 32, s += 32) _mm256_storeu_si256((__m256i*)d, _mm256_loadu_si256((const __m256i*)s));
#endif
    for (; n; n -= 16, d += 16, s += 16) _mm_store_si128((__m128i*)d, _mm_loadu_si128((const __m128i*)s));
}
/* the draw's constants (vp_record_cb) */
static void wf_consts_rec(BackendCtx* bc, WfCtx* W, const rsx_state* st, D3D12DrawRecord* dr, u32 slot)
{
    const VPVSEntry* const ve = W->ve; const u32 vc = dr->vertex_count;
    if (W->fpok && s_fl_frame == s_frame_no && s_fl_par == s_d3d.vp_parity && slot > s_fl_slot) {
        dr->fcb_slot = s_fl_slot;                                    /* same program, same bytes: the slot of the draw before */
        lod_sky_apply(dr, dr->fp_uc); glass_apply(dr, vc);
    } else {
        dr->fp_meta_valid = 0;
        vp_record_fp(slot, dr, vc);
        W->t.fp_uc = dr->fp_uc; W->t.fp_uh = dr->fp_uh; W->t.fp_code_hash = dr->fp_code_hash; W->t.fp_const_count = dr->fp_const_count;
        W->t.fp_tex_mask = dr->fp_tex_mask; W->t.fp_meta_valid = dr->fp_meta_valid;
        /* the draw after a memo miss gets the program's other hash (fp_memo_match, not fp_scan): keep only what a hit gave */
        const FpMemo* const m = &s_fpm[((dr->fp_addr >> 2) * 2654435761u) >> 23];
        W->fpok = dr->fp_uc && m->addr == dr->fp_addr && m->sp == dr->fp_uc;
    }
#ifdef PS3RECOMP_DLSS
    if (W->dlq) { W->dl_n++; W->dl_last = slot; }
    else if (W->dlcomp && vc >= 3 && vc <= 6) rsx_dlss_note_index(slot, 0, dr->zeta_off, 1);
#endif
    rsx_state* const sw = (rsx_state*)st; const int chg = sw->vertex_constants_dirty; if (chg) sw->vertex_constants_dirty = 0;
    if (!chg && s_vcb_ve == (const void*)ve && s_vcb_hash == W->vsh && s_vcb_vs == W->vsi && slot > s_vcb_slot && s_vcb_frame == s_frame_no && s_vcb_par == s_d3d.vp_parity &&
        s_vcb_dq == (W->dlq | W->lift) && !memcmp(W->zin, s_vcb_z, sizeof W->zin)) { dr->vcb_slot = s_vcb_slot; s_vcb_hit++; return; }
    s_vcb_full++;
    s_vcb_slot = slot; s_vcb_frame = s_frame_no; s_vcb_par = s_d3d.vp_parity; s_vcb_vs = W->vsi; s_vcb_ve = ve; s_vcb_hash = W->vsh; memcpy(s_vcb_z, W->zin, sizeof W->zin);
    s_vcb_dq = W->dlq | W->lift; s_vcb_sh_ok = 0;
    char* const dst = vcb_cpu(s_d3d.vp_parity, slot);
    for (u32 k = 0; k < W->nrun; k++) wf_wc_copy(dst + (size_t)W->run[k].a * 16u, (const char*)st->vertex_constants[W->run[k].a], (size_t)W->run[k].n * 16u);
    wf_wc_copy(dst + RSX_MAX_VERTEX_CONSTANTS * 16, (const char*)W->epi, 32);
#ifdef PS3RECOMP_DLSS
    if (W->vsh == WATER_VS) water_jitter(st, dr, dst, W->dlq);
    if (W->note) { rsx_dlss_note_scene_draw(ve->cuse, (const float*)st->vertex_constants, W->vsh, dr->fp_addr, vc, W->zs, W->zo);
        if (dr->vb_chunk != PD_CHUNK_ID) om_note(ve, (const float (*)[4])st->vertex_constants, dr, slot); }
#endif
}
/* indices [first, first + n) = L; 0 = nothing done, the old code takes it */
static int wf_piece(BackendCtx* bc, WfCtx* W, const rsx_state* st, VcwRing* R, const u32* L, u32 first, u32 n, u32 mn, u32 mx)
{
    const u32 span = mx - mn + 1u, stride = bc->vstr;
    if (mx < mn || span > n || span > 4096u) return 0;
    const u32 need = span * stride + stride, c = need <= 1024u ? 0u : 22u - (u32)__builtin_clz(need - 1u);
    if (c >= VC_CLASSES || !cp_ib_room((u64)n * 4u)) return 0;
    D3D12DrawRecord* pq = NULL;
    if (bc->merge_prev_draw && DCNT > DLO && bc->merge_first_end == first) {   /* goes on where the last one ended: into its record */
        pq = &s_d3d.draws[DCNT - 1];
        if (!(pq->is_vp && pq->topology == RSX_TOPOLOGY_TRIANGLES && pq->fp_addr == st->shader_program && pq->begin_epoch == st->begin_epoch && pq->vb_chunk == VC_CHUNK_ID &&
              pq->vb_stride == stride && pq->vlay == bc->vlay && pq->ib_stamp == s_frame_no && pq->ib_off + pq->index_count * 4u == s_ib_off)) return 0;
    } else if (DCNT >= DCAP) return 0;
    /* key and source ranges: vc_lookup's, value for value */
    u64 key = vc_mix(0xC0FFEEull, ((u64)mn << 32) | mx); key = vc_mix(key, (u64)bc->vlay << 32 | bc->vpk);
    const u8* lo[VCW_MAXR + 1]; u32 len[VCW_MAXR + 1]; u32 nr = 0;
    for (u32 i = 0; i < bc->vpk; i++) {
        VFAttr* const f = &bc->vfa[i]; u64 d[2]; memcpy(d, f->def, 16); d[0] = d[0] << 32 | d[0] >> 32; d[1] = d[1] << 32 | d[1] >> 32;
        key = vc_mix(key, ((u64)f->mode << 56) | ((u64)f->type << 48) | ((u64)f->n << 40) | ((u64)f->local << 32) | i);
        if (f->mode != 1) { key = vc_mix(key, d[0]); key = vc_mix(key, d[1]); continue; }
        if (f->n < 4) { key = vc_mix(key, d[0]); key = vc_mix(key, d[1]); }
        key = vc_mix(key, ((u64)f->off0 << 32) | f->stride);
        static const u8 k_es[8] = { 16, 2, 16, 2, 1, 2, 4, 1 };     /* bytes per component; 16 = four a component, 6 = four in all */
        const u32 es = f->type == 6 ? 4u : f->type < 8 && k_es[f->type] != 16 ? (u32)k_es[f->type] * f->n : 4u * f->n;
        const u64 o0 = (u64)f->off0 + (u64)mn * f->stride, o1 = (u64)f->off0 + (u64)mx * f->stride + es;
        if (o1 > 0xFFFFFFFFull || (!f->local && ((o0 >> 20) != ((o1 - 1) >> 20)))) return 0;
        const u8* const p0 = vf_ptr(f, (u32)o0); const u32 l = (u32)(o1 - o0); u32 r = 0;
        for (; r < nr; r++) if (p0 <= lo[r] + len[r] && p0 + l >= lo[r]) {
            const u8* const na = p0 < lo[r] ? p0 : lo[r]; const u8* const nb = p0 + l > lo[r] + len[r] ? p0 + l : lo[r] + len[r];
            lo[r] = na; len[r] = (u32)(nb - na); break; }
        if (r == nr) { if (nr == VCW_MAXR) return 0; lo[nr] = p0; len[nr++] = l; }
    }
    /* the cache thread's job */
    const LONG sub = R->sub;
    if ((u32)(sub - R->done_seen) >= R->njobs - 2u) {
        R->done_seen = R->done;
        while ((u32)(sub - R->done_seen) >= R->njobs - 2u) { s_vcw_full++; vcw_kick(); YieldProcessor(); R->done_seen = R->done; }
    }
    const u32 plan = vcw_plan(bc, R); const int par = s_d3d.vp_parity;
    VcwJob* const j = &R->job[(u32)sub & (R->njobs - 1u)];
    /* the bytes are hashed here, by several helpers at once: the one cache thread was busy longer than the whole walk with it */
    for (u32 r = 0; r < nr; r++) key = vc_hash_bytes(lo[r], len[r], key);
    j->nr = 0; j->key0 = key; j->keyed = 2; j->ib = (u32*)(s_ib_map[par] + s_ib_off); j->n = n; j->mn = mn; j->span = span; j->c = c; j->stride = stride; j->plan = plan;
    j->larena = (u32)(L - R->arena); j->par = (u8)par;
    _ReadWriteBarrier(); R->sub = sub + 1; s_vcw_jobs++;
    vcw_kick();
    const u32 ib = s_ib_off; s_ib_off = ib + n * 4u; bc->merge_first_end = first + n;
    if (pq) { pq->vertex_count += span; pq->index_count += n; return 1; }
    const u32 slot = DCNT; D3D12DrawRecord* const dr = &s_d3d.draws[slot];
    memcpy(dr, &W->t, sizeof *dr);
    dr->vertex_count = span; dr->textured = s_d3d.tex_bound; dr->begin_epoch = st->begin_epoch;
    dr->cb_slot = dr->vcb_slot = dr->fcb_slot = slot; dr->ib_off = ib; dr->index_count = n; dr->ib_stamp = s_frame_no;
    dr->pso_memo_frame = dr->srv_src_frame = s_frame_no - 2u;
    wf_consts_rec(bc, W, st, dr, slot);
    if (W->sampok) dr->samp_tbl = W->t.samp_tbl;
    else { dr->samp_tbl = W->t.samp_tbl = samp_table_for_draw(dr); W->sampok = 1; }
    DCNT++; bc->merge_prev_draw = 1;
    return 1;
}
static void wf_draw(rsx_state* st, u32 first, u32 count)
{
    BackendCtx* const bc = wf_tls(); WfCtx* const W = bc->wf;
    if (st->primitive_type != RSX_PRIMITIVE_TRIANGLES || !W) goto old;
    if (!W->ok) { if (!wf_build(bc, W, st)) goto old; }
    else {                                                            /* only the offsets can have moved */
        u32 vb = st->vertex_base_index; if (vb & 0x80000u) vb |= 0xFFF00000u;
        for (u32 i = 0; i < bc->vpk; i++) { VFAttr* const f = &bc->vfa[i]; if (f->mode != 1) continue;
            const u32 o = (st->vertex_attribs[i].offset & 0x7FFFFFFFu) + vb * f->stride; if (o != f->off0) f->off0 = o; }
    }
    if (s_d3d.vp_vs[W->vsi].hash != W->vsh) goto old;
    VcwRing* const R = bc->vcw; const u32 nb = (count + 255u) >> 8;
    if (nb > DC_MAXBLK || vcw_room(R, count) != 1) goto old;
    u32* const L = R->arena + R->arena_used; const int is16 = ((st->index_array_dma >> 4) & 0xFu) == 1u;
    wf_indices(vm_base + cellGcmResolveLocated((st->index_array_dma & 0xFu) == 0, st->index_array_offset) + (u64)first * (is16 ? 2u : 4u), is16, count, L, bc->dc_bmn, bc->dc_bmx);
    R->arena_used += count;
    if (count <= 256u) {
        if (!wf_piece(bc, W, st, R, L, first, count, bc->dc_bmn[0], bc->dc_bmx[0])) { W->ok = 0; W->n_old++; wf_note_flush(W); d3d12_draw_indexed_one(NULL, st->primitive_type, first, count); }
        else W->n_fast++;
        return;
    }
    /* a longer run, cut as d3d12_draw_indexed cuts it */
    const u32 stride = bc->vstr, cmax = 1024u << (VC_CLASSES - 1), maxb = (u32)dc_maxb(); u32 cap = stride ? (cmax - stride) / stride : 0; if (cap > 4096u) cap = 4096u;
    for (u32 b = 0; b < nb; ) {
        u32 mn = 0xFFFFFFFFu, mx = 0, tot = 0, eb = b, bn = bc->dc_bmn[b], bx = bc->dc_bmx[b];
        for (u32 e = b; e < nb && e < b + maxb; e++) {
            mn = bc->dc_bmn[e] < mn ? bc->dc_bmn[e] : mn; mx = bc->dc_bmx[e] > mx ? bc->dc_bmx[e] : mx;
            tot += (count - (e << 8)) < 256u ? (count - (e << 8)) : 256u;
            const u32 span = mx - mn + 1u;
            if (mx < mn || span > cap) break;
            if (span <= tot) { eb = e; bn = mn; bx = mx; }
        }
        const u32 o = b << 8, end = ((eb + 1u) << 8) < count ? ((eb + 1u) << 8) : count;
        if ((!W->ok && !wf_build(bc, W, st)) || !wf_piece(bc, W, st, R, L + o, first + o, end - o, bn, bx)) {
            const u32 at = R->arena_used;
            W->ok = 0; W->n_old++; wf_note_flush(W); d3d12_draw_indexed_one(NULL, st->primitive_type, first + o, end - o);
            if (R->arena_used < at || !R->arena_used) {               /* the index arena started over: this run's list may be gone */
                if (end < count) d3d12_draw_indexed(NULL, st->primitive_type, first + end, count - end);
                return;
            }
        } else W->n_fast++;
        b = eb + 1u;
    }
    return;
old:
    if (W) { W->ok = 0; W->n_old++; wf_note_flush(W); }
    d3d12_draw_indexed(NULL, st->primitive_type, first, count);
}
#undef t_bc
#include "rsx_statdraw.h"
#include "rsx_picdraw.h"
static void wf_ops_set(void)
{
    typedef struct { int* (*chunk)(const rsx_state*); void (*begin)(rsx_state*, u32); void (*draw)(rsx_state*, u32, u32); void (*end)(void); int (*list)(rsx_state*, const u8*, u32); void (*hint)(rsx_state*, const u8*); int (*plist)(rsx_state*, const u8*, u32); void (*phint)(rsx_state*, const u8*); } Ops;
    extern Ops g_wf_ops;
    g_wf_ops.chunk = wf_chunk_begin; g_wf_ops.begin = wf_begin; g_wf_ops.draw = wf_draw; g_wf_ops.end = wf_chunk_end;
    g_wf_ops.list = sd_list; g_wf_ops.hint = sd_hint; g_wf_ops.plist = pd_list; g_wf_ops.phint = pd_hint;
    if (s_sd_from_draws) { g_wf_ops.draw = sd_draw_test; g_wf_ops.begin = sd_begin_test; }
}
void rsx_wf_report(void)
{
    u64 f = 0, o = 0, b = 0; const LONG n = s_wf_n;
    for (LONG i = 0; i < n && i < CP_MAXCTX; i++) { f += s_wf_all[i]->n_fast; o += s_wf_all[i]->n_old; b += s_wf_all[i]->n_build; s_wf_all[i]->n_fast = s_wf_all[i]->n_old = s_wf_all[i]->n_build = 0; }
    fprintf(stderr, "[WALK_FAST] %llu index runs by hand, %llu by the old path, %llu record bases%c", (unsigned long long)f, (unsigned long long)o, (unsigned long long)b, 10);
    { extern void rsx_wlv_report(void); rsx_wlv_report(); }
}
