/* local relay "walk": WALK_LIVE=<n>: in the running game every n-th chunk is decoded twice by its helper, by hand (these draws are
 * shown) and by the old code (into spare records that are dropped), and the two are compared: every field of every record, the
 * constants in upload memory, and every vertex job (range, indices, hash of the vertex bytes). [WALK_LIVE] lines every 10 s. */
static volatile LONG64 s_wlv_chunks, s_wlv_recs, s_wlv_jobs, s_wlv_bad, s_wlv_jobdiff, s_wlv_skip; static volatile LONG s_wlv_said;
void rsx_cp_chunk_edge(void);
static __thread u32 t_wlv_sub0, t_wlv_sub1, t_wlv_n1; static __thread u64 t_wlv_ib0, t_wlv_ib1; static volatile LONG64 s_wlv_split, s_wlv_splitdiff;
static int wlv_env(void) { static int v = -1; if (v < 0) { const char* e = getenv("WALK_LIVE"); v = e ? atoi(e) : 0; { const char* b = getenv("WALK_IBBLK"); if (b && atoi(b) >= 1024) s_ib_blk = (u32)atoi(b); } if (v) fprintf(stderr, "[WALK_LIVE] every %d. chunk decoded by the old code too and compared%c", v, 10); } return v; }
/* LIVE_AB: only in settings with opt bit 65536, so that one run can both time and check */
int rsx_walk_live(void) { const int v = wlv_env(); return v && g_lab_on && !(rf_opt() & 65536) ? 0 : v; }
void rsx_wlv_first(u32 base, u32 bound) { rsx_cp_range_begin(base, bound);
    { static int ps = -1; if (ps < 0) ps = getenv("WALK_POISON") ? 1 : 0;   /* tests: leftovers of earlier frames in the records, as in the running game */
      if (ps) for (u32 i = 0; i < 2u * bound; i++) { D3D12DrawRecord* const d = &s_d3d.draws[base + i]; d->index_count = 3u + (base + i) * 2654435761u % 5000u; d->ib_stamp = s_frame_no - 3u; } }
    BackendCtx* const c = t_bc; t_wlv_sub0 = c->vcw ? (u32)c->vcw->sub : 0; t_wlv_ib0 = c->ib_end; }
void rsx_wlv_second(u32 base, u32 bound)
{
    BackendCtx* const c = t_bc; t_wlv_n1 = c->rec_cur - base; t_wlv_sub1 = c->vcw ? (u32)c->vcw->sub : 0; t_wlv_ib1 = c->ib_end;
    rsx_cp_range_begin(base + bound, bound); rsx_cp_chunk_edge(); c->mute = 1;
}
static void wlv_bad(const char* what, u32 i, const D3D12DrawRecord* a, const D3D12DrawRecord* b)
{
    InterlockedIncrement64(&s_wlv_bad);
    if (InterlockedIncrement(&s_wlv_said) <= 40) fprintf(stderr, "[WALK_LIVE] DIFFERENT %s: draw %u, fp %X / %X, vs %d / %d, %u / %u indices, %u / %u vertices, frame %u%c", what, i, a ? a->fp_addr : 0, b ? b->fp_addr : 0,
        a ? a->vs_idx : 0, b ? b->vs_idx : 0, a ? a->index_count : 0, b ? b->index_count : 0, a ? a->vertex_count : 0, b ? b->vertex_count : 0, (unsigned)s_frame_no, 10);
}
/* a chunk in which a pass moved on to a new index block: that pass cut a draw in two (or trimmed a triangle and read it again), so the records are
 * joined again by begin/end and compared as one: state, constants, number of indices and every guest index, looked up in the vertex jobs by the
 * place each record draws from. Records without an index list count their vertices; clears count nothing. */
static volatile LONG64 s_wlv_jidx, s_wlv_jnone, s_wlv_jgrp, s_wlv_parts, s_wlv_oldtri, s_wlv_false, s_wlv_novp;
typedef struct { u32 r, end, pos, j, j0, j1; } WlvCur;
static u32 wlv_n(const D3D12DrawRecord* d) { return d->is_clear ? 0u : d->ib_stamp == s_frame_no ? d->index_count : d->vertex_count; }
static int wlv_next(const VcwRing* R, WlvCur* q, u32* out)   /* 1 = index, 0 = end, -1 = not in a job */
{
    while (q->r < q->end && q->pos >= wlv_n(&s_d3d.draws[q->r])) { q->r++; q->pos = 0; }
    if (q->r >= q->end) return 0;
    const D3D12DrawRecord* const d = &s_d3d.draws[q->r]; const u32 pos = q->pos++;
    if (d->ib_stamp != s_frame_no || !R) return -1;
    const u32* const at = (const u32*)(s_ib_map[s_d3d.vp_parity] + d->ib_off) + pos;
    for (u32 t = 0, m = q->j1 - q->j0; t < m; t++) {
        const u32 k = q->j0 + (q->j - q->j0 + t) % m; const VcwJob* const j = &R->job[k & (R->njobs - 1u)];
        if (at >= (const u32*)j->ib && at < (const u32*)j->ib + j->n) { q->j = k; *out = R->arena[j->larena + (u32)(at - (const u32*)j->ib)]; return 1; }
    }
    return -1;
}
static void wlv_list(u32 a0, u32 na, u32 b0, u32 nb, u32 i, u32 k)
{
    static volatile LONG q; if (InterlockedIncrement(&q) > 5) return; char t[4096]; int n = 0; const u32 g0 = i < k ? i : k;
    for (u32 g = g0 > 3 ? g0 - 3 : 0; g < g0 + 4; g++) { const D3D12DrawRecord* const v[2] = { g < na ? &s_d3d.draws[a0 + g] : NULL, g < nb ? &s_d3d.draws[b0 + g] : NULL };
        for (int o = 0; o < 2; o++) n += v[o] ? snprintf(t + n, sizeof t - n, "%s%u: begin %u fp %X clear %d vp %d vertices %u indexed %d (%u) chunk %X", o ? "   | old " : "[WALK_LIVE]   hand ", g, v[o]->begin_epoch, v[o]->fp_addr, v[o]->is_clear, v[o]->is_vp, v[o]->vertex_count, v[o]->ib_stamp == s_frame_no, v[o]->index_count, v[o]->vb_chunk) : snprintf(t + n, sizeof t - n, "   --");
        n += snprintf(t + n, sizeof t - n, "%c", 10); }
    fprintf(stderr, "[WALK_LIVE] %u records by hand, %u old%c%s", na, nb, 10, t);
}
static void wlv_joined(BackendCtx* c, u32 a0, u32 na, u32 b0, u32 nb)
{
    const VcwRing* R = c->vcw; const int par = s_d3d.vp_parity;
    WlvCur A = { 0 }, B = { 0 }; A.j = A.j0 = t_wlv_sub0; A.j1 = B.j = B.j0 = t_wlv_sub1; B.j1 = R ? (u32)R->sub : 0;
    if (R && B.j1 - A.j0 >= R->njobs - 2u) R = NULL;
    u32 i = 0, k = 0;
    while (i < na || k < nb) {
        const D3D12DrawRecord* const x = i < na ? &s_d3d.draws[a0 + i] : NULL; const D3D12DrawRecord* const y = k < nb ? &s_d3d.draws[b0 + k] : NULL;
        if (!x || !y || x->is_clear != y->is_clear || x->is_vp != y->is_vp || (!x->is_clear && x->is_vp && x->begin_epoch != y->begin_epoch)) { wlv_bad("joined draws out of step", i, x, y); wlv_list(a0, na, b0, nb, i, k); return; }
        u32 e = i + 1, f = k + 1; u64 ta = wlv_n(x), tb = wlv_n(y);
        if (!x->is_clear) { while (e < na && !s_d3d.draws[a0 + e].is_clear && s_d3d.draws[a0 + e].is_vp && s_d3d.draws[a0 + e].begin_epoch == x->begin_epoch) ta += wlv_n(&s_d3d.draws[a0 + e++]);
                            while (f < nb && !s_d3d.draws[b0 + f].is_clear && s_d3d.draws[b0 + f].is_vp && s_d3d.draws[b0 + f].begin_epoch == x->begin_epoch) tb += wlv_n(&s_d3d.draws[b0 + f++]); }
        InterlockedIncrement64(&s_wlv_jgrp);
        if (!x->is_vp) {   /* fixed-function draw: only these fields are ever set, the rest is left over from earlier frames (old code too) */
            InterlockedIncrement64(&s_wlv_novp);
            if (x->vertex_count != y->vertex_count || x->topology != y->topology || x->rt_off != y->rt_off) wlv_bad("joined fixed-function draw", i, x, y);
            i++; k++; continue; }
        if (!x->is_clear) { int ha = 0, hb = 0;   /* joining hides a cut inside a triangle: every part but the last must hold whole ones */
            for (u32 g = i; g + 1 < e; g++) ha += wlv_n(&s_d3d.draws[a0 + g]) % 3u != 0; for (u32 g = k; g + 1 < f; g++) hb += wlv_n(&s_d3d.draws[b0 + g]) % 3u != 0;
            if (e - i > 1) InterlockedIncrement64(&s_wlv_parts); if (hb) InterlockedIncrement64(&s_wlv_oldtri); if (ha > hb) wlv_bad("cut inside a triangle", i, x, y); }
        if (ta != tb) { wlv_bad("joined number of indices", i, x, y);
            static volatile LONG q; if (InterlockedIncrement(&q) <= 8) for (u32 g = 0; g < (e - i > f - k ? e - i : f - k) && g < 8; g++) {
                const D3D12DrawRecord* const u = i + g < e ? x + g : NULL; const D3D12DrawRecord* const v = k + g < f ? y + g : NULL;
                fprintf(stderr, "[WALK_LIVE]   part %u: by hand %u indices at %u (vertices %u, chunk %X, indexed %d) | old %u at %u (%u, %X, %d)%c", g, u ? wlv_n(u) : 0, u ? u->ib_off : 0, u ? u->vertex_count : 0, u ? u->vb_chunk : 0, u ? u->ib_stamp == s_frame_no : 0,
                        v ? wlv_n(v) : 0, v ? v->ib_off : 0, v ? v->vertex_count : 0, v ? v->vb_chunk : 0, v ? v->ib_stamp == s_frame_no : 0, 10); } }
        else if (!x->is_clear) {
            A.r = a0 + i; A.end = a0 + e; A.pos = 0; B.r = b0 + k; B.end = b0 + f; B.pos = 0;
            for (u64 n = 0; n < ta; n++) { u32 u = 0, v = 0; const int p = wlv_next(R, &A, &u), q = wlv_next(R, &B, &v);
                if (p != 1 || q != 1) { InterlockedIncrement64(&s_wlv_jnone); continue; }
                InterlockedIncrement64(&s_wlv_jidx); if (u != v) { wlv_bad("joined index", i, x, y); break; } }
        }
        for (u32 g = 0; g < (e - i) + (f - k); g++) {   /* every part against the first one */
            const D3D12DrawRecord* const a = x; const D3D12DrawRecord* const b = g < e - i ? x + g : y + (g - (e - i)); if (a == b) continue;
#define F(z) if (memcmp(&a->z, &b->z, sizeof a->z)) { wlv_bad("joined " #z, i, a, b); break; }
            F(topology) F(is_vp) F(fp_addr) F(fp_exp32) F(alpha_ctl) F(sref) F(zmin) F(zmax) F(dbmin) F(dbmax) F(cull) F(mrtk) F(cmask) F(tex) F(tex_rt) F(tex_slot) F(samp_tbl) F(vs_idx)
            F(blend) F(blend_key) F(rt_off) F(vb_stride) F(vlay) F(zeta_off) F(zw) F(zh) F(rt_mrt) F(rt_w) F(rt_h) F(rt_fmt) F(vp_x) F(vp_y) F(vp_w) F(vp_h) F(is_clear) F(fp_meta_valid)
            if (a->fp_meta_valid) { F(fp_code_hash) F(fp_const_count) F(fp_tex_mask) }
#undef F
            if (a->is_clear || a->vs_idx < 0 || a->vs_idx >= s_d3d.vp_vs_n) continue;
            const VPVSEntry* const ve = &s_d3d.vp_vs[a->vs_idx];
            const char* const va = vcb_cpu(par, a->vcb_slot); const char* const vb = vcb_cpu(par, b->vcb_slot); int d = 0;
            for (u32 h = 0; h < RSX_MAX_VERTEX_CONSTANTS && !d; h++) if (!ve->cvalid || ve->crel || ((ve->cuse[h >> 5] >> (h & 31u)) & 1u)) d = memcmp(va + h * 16u, vb + h * 16u, 16);
            if (d || memcmp(va + RSX_MAX_VERTEX_CONSTANTS * 16u, vb + RSX_MAX_VERTEX_CONSTANTS * 16u, 32)) { wlv_bad("joined vertex constants", i, a, b); break; }
            const char* const fa = fcb_cpu(par, a->fcb_slot); const char* const fb = fcb_cpu(par, b->fcb_slot); const u32 nk = a->fp_meta_valid ? (a->fp_const_count < FP_K_SLOTS ? a->fp_const_count : FP_K_SLOTS) : 0;
            if (memcmp(fa, fb, 80u + nk * 16u) || memcmp(fa + 1120, fb + 1120, 16)) { wlv_bad("joined fragment constants", i, a, b); break; }
        }
        i = e; k = f;
    }
}
void rsx_wlv_report(void)
{
    if (wlv_env() <= 0) return;
    fprintf(stderr, "[WALK_LIVE] %lld chunks, %lld draws, %lld vertex jobs compared (%lld chunks too long for the job list, %lld with a new index block, %lld of them cut differently; joined: %lld draws, %lld indices, %lld without a job, %lld in parts by hand, %lld cut inside a triangle by the old code; first check's total off in %lld; %lld fixed-function): %lld DIFFERENT%c", (long long)s_wlv_chunks, (long long)s_wlv_recs, (long long)s_wlv_jobs, (long long)s_wlv_skip, (long long)s_wlv_split, (long long)s_wlv_splitdiff, (long long)s_wlv_jgrp, (long long)s_wlv_jidx, (long long)s_wlv_jnone, (long long)s_wlv_parts, (long long)s_wlv_oldtri, (long long)s_wlv_false, (long long)s_wlv_novp, (long long)s_wlv_bad, 10);
}
void rsx_wlv_compare(u32 base, u32 bound, const void* st_shown)
{
    BackendCtx* const c = t_bc; const u32 n1 = t_wlv_n1, n2 = c->rec_cur - (base + bound); const int par = s_d3d.vp_parity;
    c->mute = 0;
    /* a pass that went on to a new block of the index buffer on the way starts a new record there (one draw in two halves): not comparable by
     * number, so the triangles are compared as a whole below */
    const int split = t_wlv_ib0 != t_wlv_ib1 || t_wlv_ib1 != (u64)c->ib_end;
    if (split) InterlockedIncrement64(&s_wlv_split);
    if (split) { if (n1 != n2) { InterlockedIncrement64(&s_wlv_splitdiff);
            u64 t1 = 0, t2 = 0; for (u32 q = 0; q < n1; q++) t1 += s_d3d.draws[base + q].index_count; for (u32 q = 0; q < n2; q++) t2 += s_d3d.draws[base + bound + q].index_count;
            if (t1 != t2) InterlockedIncrement64(&s_wlv_false); }   /* what the first in-game check called different: index_count of records that have none */
        wlv_joined(c, base, n1, base + bound, n2); }
    else if (n1 != n2) wlv_bad("number of draws", n1, n1 ? &s_d3d.draws[base] : NULL, n2 ? &s_d3d.draws[base + bound] : NULL);
    else for (u32 i = 0; i < n1; i++) {
        const D3D12DrawRecord* const a = &s_d3d.draws[base + i]; const D3D12DrawRecord* const b = &s_d3d.draws[base + bound + i];
#define F(x) if (memcmp(&a->x, &b->x, sizeof a->x)) { wlv_bad(#x, i, a, b); continue; }
        F(vertex_count) F(topology) F(is_vp) F(is_clear) F(rt_off)
        if (!a->is_vp) { InterlockedIncrement64(&s_wlv_novp); continue; }
        F(fp_addr) F(fp_exp32) F(alpha_ctl) F(sref) F(zmin) F(zmax) F(dbmin) F(dbmax) F(cull) F(mrtk) F(cmask) F(tex) F(tex_rt) F(tex_slot) F(samp_tbl) F(vs_idx)
        F(blend) F(blend_key) F(rt_off) F(vb_stride) F(vlay) F(zeta_off) F(zw) F(zh) F(rt_mrt) F(rt_w) F(rt_h) F(rt_fmt) F(vp_x) F(vp_y) F(vp_w) F(vp_h) F(is_clear) F(fp_meta_valid)
        if (a->fp_meta_valid) { F(fp_code_hash) F(fp_const_count) F(fp_tex_mask) }
        if ((a->ib_stamp == s_frame_no) != (b->ib_stamp == s_frame_no) || (a->ib_stamp == s_frame_no && a->index_count != b->index_count)) { wlv_bad("index count", i, a, b); continue; }
#undef F
        if (a->vs_idx < 0 || a->vs_idx >= s_d3d.vp_vs_n) continue;
        const VPVSEntry* const ve = &s_d3d.vp_vs[a->vs_idx];
        const char* const va = vcb_cpu(par, a->vcb_slot); const char* const vb = vcb_cpu(par, b->vcb_slot); int d = 0;
        for (u32 k = 0; k < RSX_MAX_VERTEX_CONSTANTS && !d; k++) if (!ve->cvalid || ve->crel || ((ve->cuse[k >> 5] >> (k & 31u)) & 1u)) d = memcmp(va + k * 16u, vb + k * 16u, 16);
        if (d) { wlv_bad("vertex constants", i, a, b); continue; }
        if (memcmp(va + RSX_MAX_VERTEX_CONSTANTS * 16u, vb + RSX_MAX_VERTEX_CONSTANTS * 16u, 32)) { wlv_bad("viewport constants", i, a, b); continue; }
        const char* const fa = fcb_cpu(par, a->fcb_slot); const char* const fb = fcb_cpu(par, b->fcb_slot); const u32 nk = a->fp_meta_valid ? (a->fp_const_count < FP_K_SLOTS ? a->fp_const_count : FP_K_SLOTS) : 0;
        if (memcmp(fa, fb, 80u + nk * 16u) || memcmp(fa + 1120, fb + 1120, 16)) wlv_bad("fragment constants", i, a, b);
    }
    /* the vertex jobs of both passes, still in the ring */
    VcwRing* const R = c->vcw;
    if (R && !split) {
        const u32 j0 = t_wlv_sub0, j1 = t_wlv_sub1, j2 = (u32)R->sub;
        if (j2 - j0 >= R->njobs - 2u) InterlockedIncrement64(&s_wlv_skip);
        else if (j1 - j0 != j2 - j1) { InterlockedIncrement64(&s_wlv_jobdiff); wlv_bad("number of vertex jobs", j1 - j0, n1 ? &s_d3d.draws[base] : NULL, n2 ? &s_d3d.draws[base + bound] : NULL); }
        else for (u32 k = 0; k < j1 - j0; k++) {
            const VcwJob* const a = &R->job[(j0 + k) & (R->njobs - 1u)]; const VcwJob* const b = &R->job[(j1 + k) & (R->njobs - 1u)]; u64 ka = a->key0, kb = b->key0;
            if (a->keyed == 1) for (u32 r = 0; r < a->nr; r++) ka = vc_hash_bytes(a->lo[r], a->len[r], ka);
            if (b->keyed == 1) for (u32 r = 0; r < b->nr; r++) kb = vc_hash_bytes(b->lo[r], b->len[r], kb);
            InterlockedIncrement64(&s_wlv_jobs);
            if (a->n != b->n || a->mn != b->mn || a->span != b->span || a->c != b->c || a->stride != b->stride || !a->keyed != !b->keyed || (a->keyed && ka != kb) || memcmp(R->arena + a->larena, R->arena + b->larena, (size_t)a->n * 4u)) { wlv_bad("vertex job", k, n1 ? &s_d3d.draws[base] : NULL, NULL); break; }
        }
    }
    InterlockedAdd64(&s_wlv_recs, n1); InterlockedIncrement64(&s_wlv_chunks);
    c->rec_lo = base; c->rec_cur = base + n1; c->rec_end = base + 2u * bound; c->current_rsx_state = (const rsx_state*)st_shown; if (c->wf) c->wf->ok = 0;
    { static volatile LONG rep; const LONG t = (LONG)(GetTickCount() / 10000u); if (t != rep && InterlockedExchange(&rep, t) != t)
        rsx_wlv_report(); }
}
