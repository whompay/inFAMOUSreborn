/* local, inFamous: the renderer's half of the numbered draws of the normal picture (ps3emu/ps3_statdraw.h, PIC_LISTS). Included by
 * rsx_drawfast.h behind rsx_statdraw.h, whose helpers it uses.
 *
 *   walker     pd_hint   behind a normal draw: what the registers say about its vertices goes to the renderer
 *              pd_list   numbers -> one ordinary record each: constants from the entry (e8_pd_rows, the draw job's own code), everything
 *                        else from the registers. The registers get their values back, as the job counts on them
 *   renderer   pd_frame  once per frame: entries for the hints, and what was written thrown out
 *
 * A mesh (index run + every vertex array the program reads, in the layout of the pipeline) lies in GPU memory once, however many
 * objects use it. Writes are noticed as for the shadow lists: flagged lines, stamped pages, then the bytes hashed again. */
#define PD_UP_BYTES (6u << 20)                              /* mesh bytes copied per frame, at most */
#define PD_MESHES 131072u
#define PD_ATTS 10u
#define PD_MESH_LINK 0x80000000u
typedef struct { u8 a, mode, type, n; u32 off, stride; float def[4]; } PdAtt;   /* off: the register, bit 31 = location */
typedef struct { u32 key, sig, tri, ix, vlay, natt, bare; u64 plan; u8 q[20]; PdAtt att[PD_ATTS]; } PdReq;
typedef struct { u64 key, hash; u32 vbase, ifirst, n, first, span, ix, ents, natt, dead, chk, va, vb, ia, ib, died; PdAtt att[PD_ATTS]; } PdMesh;   /* va.. ib: its place, vb 0 = none yet */
#define PD_NREQ 4096u
PdSlot g_pd_slot[PD_SLOTS]; PdEnt g_pd_ent[PD_ENTS]; uint8_t g_pd_blk[PD_ENTS]; volatile int g_pd_on = 0;
uint32_t (*volatile g_pd_rows)(const PdHead*, const PdEnt*, const uint8_t*, uint16_t*, uint16_t*, float (*)[4]); void (*volatile g_pd_fix)(PdEnt*);
static SRWLOCK s_pd_lk = SRWLOCK_INIT; static PdReq* s_pd_req; static u32 s_pd_nreq;
static Arena s_pd_v, s_pd_i; static ID3D12Resource *s_pd_up[3]; static u8* s_pd_upp[3]; static u32 s_pd_upn;
static int s_pd_state = -1, s_pd_check, s_pd_ab, s_pd_back;
static u32 s_pd_max = PD_ENTS, s_pd_nent = 1, s_pd_nmesh = 1, s_pd_ncopy, s_pd_mapgen, s_pd_nfree, s_pd_dqh, s_pd_dqt, s_pd_mfree, s_pd_mqh, s_pd_mqt;   /* as in rsx_statdraw.h: given back, the dead waiting; for the meshes too */
static LinkSet s_pd_l; static u32 *s_pd_mtab, *s_pd_born, *s_pd_free, *s_pd_dq, *s_pd_died, *s_pd_mfr, *s_pd_mq; static PdMesh* s_pd_mesh;
#define PD_MTAB 262144u
#define PD_MTOMB 0xFFFFFFFFu
static volatile LONG64 s_pdn[14];
enum { PDN_LISTS, PDN_DRAWS, PDN_OLD, PDN_NEW, PDN_KILL, PDN_SAME, PDN_BYTES, PDN_REFUSED, PDN_CHK, PDN_CHKBAD, PDN_TSC, PDN_HINTS, PDN_LATE, PDN_PLAN };
#define PDN(k, v) InterlockedExchangeAdd64(&s_pdn[k], (LONG64)(v))

/* ---- walker ---- */
#define t_bc bc
/* what a vertex consists of: layout, and for each register the program reads its array's format or its constant value */
static __attribute__((noinline)) u64 pd_plan_make(BackendCtx* bc, WfCtx* W)
{
    const u32 mask = s_vl[bc->vlay].mask; u64 h = vc_mix(0x5D0Dull, (u64)bc->vlay << 32 | bc->vpk);
    for (u32 i = 0; i < bc->vpk; i++) {
        if (!(mask >> i & 1u)) continue;
        const VFAttr* const f = &bc->vfa[i]; u64 d[2]; memcpy(d, f->def, 16);
        h = vc_mix(h, (u64)i << 40 | (u64)f->mode << 32 | (f->mode == 1 ? (u64)f->type << 24 | (u64)f->n << 16 | f->stride : 0u));
        if (f->mode != 1 || f->n < 4) { h = vc_mix(h, d[0]); h = vc_mix(h, d[1]); }
    }
    return W->pdplan = h | 1u;
}
static __forceinline u64 pd_plan(BackendCtx* bc, WfCtx* W) { return W->pdplan ? W->pdplan : pd_plan_make(bc, W); }
/* everything a request needs from the registers; 0 = not this way */
static int pd_req(BackendCtx* bc, WfCtx* W, const rsx_state* st, PdReq* q)
{
    if (!bc->vlay || st->vertex_base_index || s_vl[bc->vlay].stride > 255u) return 0;
    const u32 mask = s_vl[bc->vlay].mask; u32 k = 0;
    for (u32 i = 0; i < bc->vpk; i++) {
        if (!(mask >> i & 1u)) continue;
        const VFAttr* const f = &bc->vfa[i]; if (k == PD_ATTS || f->freq || f->mode > 1) return 0;
        PdAtt* const a = &q->att[k++]; a->a = (u8)i; a->mode = f->mode; a->type = f->type; a->n = f->n; a->stride = f->stride; a->off = f->mode ? st->vertex_attribs[i].offset : 0u; memcpy(a->def, f->def, 16);
        if (f->mode && !f->stride) return 0;
    }
    q->natt = k; q->vlay = bc->vlay; q->plan = pd_plan(bc, W); q->ix = st->index_array_offset | (st->index_array_dma & 1u) << 31;
    return 1;
}
static void pd_push(const PdReq* q)
{
    AcquireSRWLockExclusive(&s_pd_lk);
    if (s_pd_req && s_pd_nreq < PD_NREQ) s_pd_req[s_pd_nreq++] = *q;
    ReleaseSRWLockExclusive(&s_pd_lk);
}
/* p: key, signature, triangles, Q bytes 0..19 */
static void pd_hint(rsx_state* st, const u8* p)
{
    BackendCtx* const bc = wf_tls(); WfCtx* const W = bc->wf; PdReq q; PDN(PDN_HINTS, 1);
    if (s_pd_state != 1 || !W || !W->ok || st->primitive_type != RSX_PRIMITIVE_TRIANGLES || ((st->index_array_dma >> 4) & 0xFu) != 1u) return;
    memset(&q, 0, sizeof q); q.key = sd_be(p); q.sig = sd_be(p + 4); q.tri = sd_be(p + 8); memcpy(q.q, p + 12, 20);
    if (!pd_req(bc, W, st, &q)) return;
    for (u32 i = 0; i < q.natt; i++) if (q.att[i].mode) {   /* every array must be one of the draw's own streams */
        int k = 0; while (k < q.q[0] && q.q[1 + k] != q.att[i].a) k++;
        if (k == q.q[0]) return; }
    pd_push(&q);
}
static void pd_record(BackendCtx* bc, WfCtx* W, rsx_state* st, const PdEnt* e)
{
    const u32 slot = DCNT; D3D12DrawRecord* const dr = &s_d3d.draws[slot];
    memcpy(dr, &W->t, sizeof *dr);
    dr->vertex_count = e->span; dr->textured = s_d3d.tex_bound; dr->begin_epoch = st->begin_epoch; dr->vb_chunk = PD_CHUNK_ID;
    dr->cb_slot = dr->vcb_slot = dr->fcb_slot = slot; dr->ib_off = 0; dr->index_count = 0; dr->ib_stamp = s_frame_no - 2u;
    dr->pso_memo_frame = dr->srv_src_frame = s_frame_no - 2u;
    wf_consts_rec(bc, W, st, dr, slot);
    if (W->sampok) dr->samp_tbl = W->t.samp_tbl; else { dr->samp_tbl = W->t.samp_tbl = samp_table_for_draw(dr); W->sampok = 1; }
    dr->pd_n = e->n; dr->pd_first = e->ifirst; dr->pd_base = e->vbase; dr->pd_stamp = s_frame_no;
    DCNT++; bc->merge_prev_draw = 0;
}
static __forceinline void pd_dirty(rsx_state* st, u32 lo, u32 hi)
{
    if (!st->vertex_constants_dirty) { st->vertex_constants_lo = lo; st->vertex_constants_hi = hi; st->vertex_constants_dirty = 1; }
    else { if (lo < st->vertex_constants_lo) st->vertex_constants_lo = lo; if (hi > st->vertex_constants_hi) st->vertex_constants_hi = hi; }
}
/* p: the words after the first: head, n items. 0 = nothing done */
static int pd_list(rsx_state* st, const u8* p, u32 n)
{
    BackendCtx* const bc = wf_tls(); WfCtx* const W = bc->wf;
    if (__builtin_expect(s_pd_back, 0) && (g_sd_tick >> 10 & 1)) return 0;
    if (!W || !n || s_pd_state < 1 || !g_pd_rows || (!W->ok && !wf_build(bc, W, st))) return 0;
    if (!bc->vlay || st->vertex_base_index || s_d3d.vp_vs[W->vsi].hash != W->vsh || (u64)DCNT + n > DCAP) return 0;
    const u64 plan = pd_plan(bc, W); PdHead H; pd_head(&H, p); const u8* const it = H.items; const u32 step = 4u * H.item;
    for (u32 k = 0; k < n; k++) { const u32 i = sd_be(it + step * k) & ~SD_PULL; if (i - 1u >= PD_ENTS - 1u) return 0; if (g_pd_ent[i].plan != plan) { PDN(PDN_PLAN, 1); return 0; } }
    uint16_t reg[PDR_N], rows[PDR_N]; float o[24][4], keep[24][4]; u32 nr = 0, lo = 511, hi = 0; u16 at[24];
    for (u32 i = 0; i < PDR_N; i++) { const u32 r = (u32)p[PDH_REG + 2u * i] << 8 | p[PDH_REG + 2u * i + 1u]; if (r == 0xFFFFu) continue;
        if (r + k_pd_rows[i] > RSX_MAX_VERTEX_CONSTANTS) return 0;
        for (u32 x = 0; x < k_pd_rows[i]; x++) { at[nr] = (u16)(r + x); memcpy(keep[nr++], st->vertex_constants[r + x], 16); } }
    for (u32 k = 0; k < nr; k++) { if (at[k] < lo) lo = at[k]; if (at[k] > hi) hi = at[k]; }
    for (u32 k = 0; k < n; k++) {
        const u8* const q = it + step * k; const PdEnt* const e = &g_pd_ent[sd_be(q) & ~SD_PULL];
        if (k + 2u < n) { const char* const x = (const char*)&g_pd_ent[sd_be(q + 2u * step) & ~SD_PULL]; _mm_prefetch(x, _MM_HINT_T0); _mm_prefetch(x + 64, _MM_HINT_T0); _mm_prefetch(x + 128, _MM_HINT_T0); }
        const unsigned c = sd_fp_job(); const u32 nb = g_pd_rows(&H, e, q, reg, rows, o); sd_fp_back(c);
        const float* v = o[0]; for (u32 b = 0; b < nb; b++) { memcpy(st->vertex_constants[reg[b]], v, 16u * rows[b]); v += 4u * rows[b]; }
        if (nr) pd_dirty(st, lo, hi);
        pd_record(bc, W, st, e);
    }
    for (u32 k = 0; k < nr; k++) memcpy(st->vertex_constants[at[k]], keep[k], 16);
    if (nr) pd_dirty(st, lo, hi);
    PDN(PDN_LISTS, 1); PDN(PDN_DRAWS, n);
    return 1;
}
static void pd_mranges(SdWalk* w, const PdMesh* m);
static u64 pd_msource(u32 i, const PdMesh* m, int flag);
/* SD_FROM_DRAWS=1 (offline, WALK_REPLAY): normal draws of a recorded frame with their meshes from the entries */
static void pd_draw_test(rsx_state* st, u32 first, u32 count)
{
    BackendCtx* const bc = wf_tls(); WfCtx* const W = bc->wf; PdReq q; memset(&q, 0, sizeof q);
    if (first || !W || s_pd_state < 1 || st->primitive_type != RSX_PRIMITIVE_TRIANGLES || ((st->index_array_dma >> 4) & 0xFu) != 1u || count % 3u || (!W->ok && !wf_build(bc, W, st)) || s_d3d.vp_vs[W->vsi].hash != W->vsh ||
        DCNT >= DCAP || !pd_req(bc, W, st, &q)) { wf_draw(st, first, count); return; }
    u64 h = vc_mix(q.plan, (u64)q.ix << 32 | count); for (u32 i = 0; i < q.natt; i++) h = vc_mix(h, q.att[i].off);
    q.key = (u32)(h >> 20) | 1u; q.tri = count / 3u; q.bare = 1;
    PdSlot* const t = pd_find(q.key, 1); const u32 i = t ? t->idx : 0;
    if (!i || i == SD_NEVER || g_pd_ent[i].plan != q.plan || g_pd_ent[i].n != count || g_pd_ent[i].ix != q.ix || pd_msource(g_pd_ent[i].mesh_id, &s_pd_mesh[g_pd_ent[i].mesh_id], 0) != s_pd_mesh[g_pd_ent[i].mesh_id].hash) {
        if (t && !i && !t->asked) { t->asked = 1; pd_push(&q); }
        PDN(PDN_OLD, 1); wf_draw(st, first, count); return; }
    pd_record(bc, W, st, &g_pd_ent[i]); PDN(PDN_DRAWS, 1);
}
#undef t_bc

/* ---- render thread ---- */
static int pd_init(void)
{
    const char* e = getenv("PIC_LISTS"); if (e && *e == '0') return 0;
    if (!s_cp_mt || s_sd_state < 0) return -1;
    if (!s_sd_state) { fprintf(stderr, "[PIC_LISTS] off: needs SHADOW_LISTS%c", 10); return 0; }
    e = getenv("PD_CHECK"); s_pd_check = e ? atoi(e) : 0; e = getenv("PD_MAX"); if (e && atoi(e) > 0 && atoi(e) < (int)PD_ENTS) s_pd_max = (u32)atoi(e);
    e = getenv("PD_BACK"); s_pd_back = e && *e == '1'; e = getenv("PD_AB"); s_pd_ab = e && *e == '1';
    int ok = ar_make(&s_pd_v, "picture list vertices", 512u << 20, 4u << 20, 256, 16u << 20, 64u << 20) && ar_make(&s_pd_i, "picture list indices", 64u << 20, 1u << 20, 64, 4u << 20, 8u << 20);
    for (int i = 0; ok && i < 3; i++) ok = (s_pd_up[i] = sd_buffer(PD_UP_BYTES, 1, (void**)&s_pd_upp[i])) != NULL;
    ok = ls_make(&s_pd_l) && ok; s_pd_free = (u32*)malloc(PD_ENTS * 4u); s_pd_dq = (u32*)malloc(PD_ENTS * 4u); s_pd_died = (u32*)malloc(PD_ENTS * 4u); s_pd_mfr = (u32*)malloc(PD_MESHES * 4u); s_pd_mq = (u32*)malloc(PD_MESHES * 4u);
    s_pd_mtab = (u32*)calloc(PD_MTAB, 4); s_pd_born = (u32*)calloc(PD_ENTS, 4);
    s_pd_mesh = (PdMesh*)calloc(PD_MESHES, sizeof(PdMesh)); PdReq* const r = (PdReq*)malloc(PD_NREQ * sizeof(PdReq));
    if (!ok || !s_pd_free || !s_pd_dq || !s_pd_died || !s_pd_mfr || !s_pd_mq || !s_pd_mtab || !s_pd_born || !s_pd_mesh || !r) { fprintf(stderr, "[PIC_LISTS] off: allocation failed%c", 10); return 0; }
    AcquireSRWLockExclusive(&s_pd_lk); s_pd_req = r; ReleaseSRWLockExclusive(&s_pd_lk);
    s_pd_mapgen = g_gcm_map_gen;
    fprintf(stderr, "[PIC_LISTS] unmoving objects of the normal picture as numbers: ON (PIC_LISTS=0 off)%c", 10);
    return 1;
}
static void pd_run(SdWalk* w, u32 ea, u32 n)
{
    if (!w->flag) { w->h = vc_hash_bytes(vm_base + ea, n, w->h); return; }
    if (s_sd_from_draws && !s_tww_ref) return;
    for (u32 k = ea >> 12; k <= (ea + n - 1u) >> 12; k++) {
        if (w->flag == 2) { ls_del(&s_pd_l, w->ent, k); continue; }
        if (w->flag == 3) { ls_sweep(&s_pd_l, k, w->ent & PD_MESH_LINK ? s_pd_mesh[w->ent & ~PD_MESH_LINK].died : s_pd_died[w->ent], g_sd_tick); continue; }
        ls_add(&s_pd_l, w->ent, k);
        const u32 a = ea >> 7 > k << 5 ? ea >> 7 : k << 5, b = (ea + n - 1u) >> 7 < (k << 5 | 31u) ? (ea + n - 1u) >> 7 : k << 5 | 31u;
        texsf_flag_lines(a, b);
    }
}
/* the arrays' bytes; arrays that overlap or touch (interleaved vertices) once */
static void pd_mranges(SdWalk* w, const PdMesh* m)
{
    u32 lo[PD_ATTS], hi[PD_ATTS], loc[PD_ATTS], nr = 0;
    for (u32 i = 0; i < m->natt; i++) { const PdAtt* const a = &m->att[i]; if (!a->mode) continue;
        u32 x = (a->off & 0x7FFFFFFFu) + m->first * a->stride, y = x + (m->span - 1u) * a->stride + sd_esize((u32)a->type | (u32)a->n << 4); const u32 l = a->off >> 31;
        for (u32 r = 0; r < nr; ) if (loc[r] == l && x <= hi[r] && y >= lo[r]) { if (lo[r] < x) x = lo[r]; if (hi[r] > y) y = hi[r]; nr--; lo[r] = lo[nr]; hi[r] = hi[nr]; loc[r] = loc[nr]; r = 0; } else r++;
        lo[nr] = x; hi[nr] = y; loc[nr++] = l; }
    for (u32 r = 0; r < nr; r++) { u32 x = lo[r], n = hi[r] - lo[r];
        while (n) { const u32 k = 0x100000u - (x & 0xFFFFFu) < n ? 0x100000u - (x & 0xFFFFFu) : n; pd_run(w, cellGcmResolveLocated(!loc[r], x & ~0xFFFFFu) + (x & 0xFFFFFu), k); x += k; n -= k; } }
}
static u64 pd_msource(u32 i, const PdMesh* m, int flag)
{
    SdWalk w = { 0x5D33ull, i | PD_MESH_LINK, flag };
    pd_run(&w, sd_index_ea(m->ix), m->n * 2u); pd_mranges(&w, m);
    return w.h;
}
/* the object's own blocks: record, mesh header, matrix, place */
static u64 pd_esource(u32 i, const PdEnt* e, int flag)
{
    SdWalk w = { 0x5D44ull, i, flag };
    if (e->mesh) { pd_run(&w, (e->key & ~15u) + 4, 12); pd_run(&w, e->mesh + 4, 2); pd_run(&w, e->mesh + 0x28, 0x2C); pd_run(&w, e->matrix, 48); pd_run(&w, e->place, 64); }
    return w.h;
}
/* gone: the links, the place and the number are free again after AR_KEEP frames (sd_reap); a mesh goes with its last object */
static void pd_drop(u32 i) { g_pd_ent[i].dead = 1; ls_gone(&s_pd_l, i, 1); s_pd_dq[s_pd_dqh++ & (PD_ENTS - 1u)] = i; s_pd_died[i] = g_sd_tick; }
static void pd_mdrop(PdMesh* m) { if (m->dead) return; m->dead = 1; m->died = g_sd_tick; ls_gone(&s_pd_l, (u32)(m - s_pd_mesh) | PD_MESH_LINK, 1); s_pd_mq[s_pd_mqh++ & (PD_MESHES - 1u)] = (u32)(m - s_pd_mesh); }
static void pd_reap(void)
{
    const int all = s_pd_dqh - s_pd_dqt > 32768u; s_pd_l.walked = 0;
    for (u32 n = 0; n < 96u && s_pd_dqt != s_pd_dqh && (s_pd_l.walked < LS_WALK || all); n++) {
        const u32 i = s_pd_dq[s_pd_dqt & (PD_ENTS - 1u)]; PdEnt* const e = &g_pd_ent[i]; if (g_sd_tick - s_pd_died[i] < AR_KEEP) break;
        s_pd_dqt++; pd_esource(i, e, 3); ls_gone(&s_pd_l, i, 0);
        PdMesh* const m = &s_pd_mesh[e->mesh_id]; for (u32* p = &m->ents; *p; p = &g_pd_ent[*p].next) if (*p == i) { *p = e->next; break; }
        if (!m->ents) pd_mdrop(m);
        e->hash = 0; s_pd_free[s_pd_nfree++] = i;
    }
    s_pd_l.walked /= 2u;                                    /* at least half as much for the meshes */
    for (u32 n = 0; n < 48u && s_pd_mqt != s_pd_mqh && (s_pd_l.walked < LS_WALK || all); n++) {
        const u32 id = s_pd_mq[s_pd_mqt & (PD_MESHES - 1u)]; PdMesh* const m = &s_pd_mesh[id]; if (m->ents || g_sd_tick - m->died < AR_KEEP) return;
        s_pd_mqt++; pd_msource(id, m, 3); ls_gone(&s_pd_l, id | PD_MESH_LINK, 0); ar_free(&s_pd_v, m->va, m->vb); ar_free(&s_pd_i, m->ia, m->ib);
        for (u32 h = (u32)(m->key >> 40) & (PD_MTAB - 1u), k = 0; k < 64 && s_pd_mtab[h]; k++, h = (h + 1u) & (PD_MTAB - 1u)) if (s_pd_mtab[h] == id) {
            s_pd_mtab[h] = PD_MTOMB; for (; s_pd_mtab[h] == PD_MTOMB && !s_pd_mtab[(h + 1u) & (PD_MTAB - 1u)]; h = (h - 1u) & (PD_MTAB - 1u)) s_pd_mtab[h] = 0; break; }
        m->key = m->hash = 0; s_pd_mfr[s_pd_mfree++] = id;
    }
}
/* the mesh of a request: its index, 0 = next frame, PD_MESHES = full, PD_MESHES + 1 = cannot */
static u32 pd_mesh_get(const PdReq* q)
{
    const u32 n = q->tri * 3u, iea = sd_index_ea(q->ix); if (!sd_ea_ok(iea, n * 2u)) return PD_MESHES + 1u;
    u64 key = vc_mix(q->plan, (u64)q->ix << 32 | n); for (u32 i = 0; i < q->natt; i++) key = vc_mix(key, q->att[i].off); key |= 1u;
    u32 h = ~0u;
    for (u32 q = (u32)(key >> 40) & (PD_MTAB - 1u), k = 0; k < 64; k++, q = (q + 1u) & (PD_MTAB - 1u)) {
        const u32 x = s_pd_mtab[q]; if (!x || x == PD_MTOMB) { if (h == ~0u) h = q; if (!x) break; continue; }
        if (s_pd_mesh[x].key == key) { if (!s_pd_mesh[x].dead) return x; h = q; break; } }
    if (h == ~0u) return PD_MESHES + 1u;
    if (!s_pd_mfree && s_pd_nmesh >= PD_MESHES) return PD_MESHES;
    const u32 id = s_pd_mfree ? s_pd_mfr[s_pd_mfree - 1u] : s_pd_nmesh; PdMesh* const m = &s_pd_mesh[id]; const VLay* const l = &s_vl[q->vlay]; memset(m, 0, sizeof *m);
    m->key = key; m->dead = 1; m->ix = q->ix; m->n = n; m->natt = q->natt; memcpy(m->att, q->att, sizeof m->att);
#define PD_NOT(r) do { SdWalk x_ = { 0, id | PD_MESH_LINK, 2 }; pd_run(&x_, iea, n * 2u); return (r); } while (0)   /* its indices were marked, nothing else yet */
    { SdWalk w = { 0, id | PD_MESH_LINK, 1 }; pd_run(&w, iea, n * 2u); } __atomic_thread_fence(__ATOMIC_SEQ_CST);
    u32 mn = 0xFFFFu, mx = 0; const u8* const s = vm_base + iea; for (u32 j = 0; j < n; j++) { const u32 v = (u32)s[2 * j] << 8 | s[2 * j + 1]; if (v < mn) mn = v; if (v > mx) mx = v; }
    m->first = mn; m->span = mx - mn + 1u;
    const u32 vb = m->span * l->stride, ib = (n * 2u + 3u) & ~3u, up = (s_pd_upn + 15u) & ~15u;
    if (mx < mn || vb + ib + 64u > PD_UP_BYTES / 2u) PD_NOT(PD_MESHES + 1u);
    for (u32 i = 0; i < m->natt; i++) if (m->att[i].mode) {   /* every byte of it readable? */
        const PdAtt* const d = &m->att[i]; const u32 x0 = (d->off & 0x7FFFFFFFu) + mn * d->stride, x1 = x0 + (m->span - 1u) * d->stride + sd_esize((u32)d->type | (u32)d->n << 4);
        for (u32 x = x0; x < x1; ) { const u32 e = (x | 0xFFFFFu) + 1u < x1 ? (x | 0xFFFFFu) + 1u : x1; if (!sd_ea_ok(cellGcmResolveLocated(!(d->off >> 31), x & ~0xFFFFFu) + (x & 0xFFFFFu), e - x)) PD_NOT(PD_MESHES + 1u); x = e; } }
    if (up + vb + ib + 32u > PD_UP_BYTES) PD_NOT(0);
    const u32 va = ar_alloc(&s_pd_v, vb, l->stride); if (va == ~0u) PD_NOT(PD_MESHES);
    const u32 ia = ar_alloc(&s_pd_i, ib, 4); if (ia == ~0u) { ar_free(&s_pd_v, va, vb); PD_NOT(PD_MESHES); }
#undef PD_NOT
    if (s_pd_mfree) s_pd_mfree--; else s_pd_nmesh++;
    pd_msource(id, m, 1); __atomic_thread_fence(__ATOMIC_SEQ_CST);   /* flag first, then read: a write from here on leaves its mark */
    m->hash = pd_msource(id, m, 0);
    VFAttr f[16]; memset(f, 0, sizeof f);
    for (u32 i = 0; i < q->natt; i++) { const PdAtt* const a = &q->att[i]; VFAttr* const d = &f[a->a]; d->mode = a->mode; d->type = a->type; d->n = a->n; d->local = !(a->off >> 31); d->off0 = a->off & 0x7FFFFFFFu; d->stride = a->stride; memcpy(d->def, a->def, 16); d->cpage = 0xFFFFFFFFu; }
    vfc_range(f, l, NULL, mn, m->span, s_pd_upp[s_rf_parity] + up);
    const u32 uo = (up + vb + 15u) & ~15u; u16* const o = (u16*)(void*)(s_pd_upp[s_rf_parity] + uo);
    for (u32 j = 0; j < n; j++) o[j] = (u16)(((u32)s[2 * j] << 8 | s[2 * j + 1]) - mn);
    ID3D12GraphicsCommandList* const c = s_d3d.cmd_list;
    c->lpVtbl->CopyBufferRegion(c, s_pd_v.b.r, va, s_pd_up[s_rf_parity], up, vb); c->lpVtbl->CopyBufferRegion(c, s_pd_i.b.r, ia, s_pd_up[s_rf_parity], uo, ib);
    s_pd_upn = uo + ib; s_pd_ncopy++; m->va = va; m->vb = vb; m->ia = ia; m->ib = ib; m->dead = 0; m->vbase = va / l->stride; m->ifirst = ia >> 1; PDN(PDN_BYTES, vb + ib);
    s_pd_mtab[h] = id;
    return id;
}
static void pd_never(PdSlot* t) { t->idx = SD_NEVER; PDN(PDN_REFUSED, 1); }
/* 1 = done with this request, 0 = next frame (no room), 2 = the buffers are full */
static int pd_enter(const PdReq* q)
{
    PdSlot* const t = pd_find(q->key, 0); if (!t || t->idx) return 1;
    const u32 n = q->tri * 3u, rec = q->key & ~15u; if (!n || n > 65280u) { pd_never(t); return 1; }
    if ((!s_pd_nfree && s_pd_nent >= s_pd_max) || !ls_room(&s_pd_l)) return 2;
    const u32 id = pd_mesh_get(q); if (!id) return 0; if (id == PD_MESHES) return 2; if (id > PD_MESHES) { pd_never(t); return 1; }
    PdMesh* const ms = &s_pd_mesh[id]; const u32 i = s_pd_nfree ? s_pd_free[s_pd_nfree - 1u] : s_pd_nent; PdEnt* const e = &g_pd_ent[i]; memset(e, 0, sizeof *e); e->dead = 1;   /* until it is complete */
#define PD_GONE() do { if (!ms->ents) pd_mdrop(ms); return 1; } while (0)
    e->key = q->key; e->ix = q->bare ? q->ix : q->ix & 0x7FFFFFFFu; e->ixdma = 16u | q->ix >> 31; e->n = n; e->mesh_id = id; e->vbase = ms->vbase; e->ifirst = ms->ifirst; e->span = ms->span;
    if (!q->bare) {
        if (!sd_ea_ok(rec, 32)) PD_GONE();
        e->mesh = sd_be(vm_base + rec + 4) & ~15u; e->matrix = sd_be(vm_base + rec + 8); e->place = sd_be(vm_base + rec + 12);
        if (!sd_ea_ok(e->mesh, 112) || !sd_ea_ok(e->matrix, 48) || !sd_ea_ok(e->place, 64)) PD_GONE();
        if (s_pd_nfree) s_pd_nfree--; else s_pd_nent++; pd_esource(i, e, 1); __atomic_thread_fence(__ATOMIC_SEQ_CST);
        const u8* const m = vm_base + e->mesh; int same = 3u * ((u32)m[4] << 8 | m[5]) == n && sd_be(m + 0x50) == q->ix;
        for (int k = 0; k < 3; k++) e->voff[k] = sd_be(m + 0x38 + 8 * k);
        for (u32 a = 0; a < q->natt; a++) if (q->att[a].mode) for (int k = 0; k < q->q[0]; k++) if (q->q[1 + k] == q->att[a].a) same &= q->q[7 + k] < 3 && e->voff[q->q[7 + k]] + q->q[13 + k] == q->att[a].off;
        if (!same) { pd_drop(i); if (++t->kills >= 2) pd_never(t); PD_GONE(); }   /* already something else there */
        const unsigned c = sd_fp_job(); sd_place_entry(m, vm_base + e->matrix, vm_base + e->place, e->m); g_pd_fix(e); sd_fp_back(c);
        e->hash = pd_esource(i, e, 0);
    } else if (s_pd_nfree) s_pd_nfree--; else s_pd_nent++;
#undef PD_GONE
    e->next = ms->ents; ms->ents = i; e->plan = q->plan; e->dead = 0;
    g_pd_blk[i] = (u8)((n + 255u) / 256u > 255u ? 255u : (n + 255u) / 256u); s_pd_born[i] = g_sd_tick; t->tri = q->tri; t->sig = q->sig;
    __atomic_store_n(&t->idx, i, __ATOMIC_RELEASE); PDN(PDN_NEW, 1);
    return 1;
}
static void pd_kill(u32 i)
{
    PdEnt* const e = &g_pd_ent[i]; if (e->dead) return;
    pd_drop(i); PDN(PDN_KILL, 1);
    if (__builtin_expect(g_sd_trace, 0)) sd_trace("Q %u %08X %u born %u\n", g_sd_tick, e->key, i, s_pd_born[i]);
    PdSlot* const t = pd_find(e->key, 0); if (!t || t->idx != i) return;
    if (g_sd_tick - s_pd_born[i] < 600u) { if (t->kills < 255) t->kills++; } else t->kills = 0;
    t->asked = 0; t->idx = t->kills >= 2 ? SD_NEVER : 0;
}
static void pd_mkill(PdMesh* m) { if (m->dead) return; pd_mdrop(m); for (u32 i = m->ents; i; i = g_pd_ent[i].next) pd_kill(i); }
static void pd_empty(const char* why)
{
    if (s_pd_state != 1) return;
    fprintf(stderr, "[PIC_LISTS] starting over: %s (%u entries, %u meshes, %u MB vertices, %u MB indices, %u links)%c", why, s_pd_nent - 1u - s_pd_nfree, s_pd_nmesh - 1u - s_pd_mfree, (u32)(s_pd_v.used >> 20), (u32)(s_pd_i.used >> 20), s_pd_l.nlink - s_pd_l.nfree, 10);
    s_pd_state = 12; g_pd_on = 0;
}
/* are any of these addresses on a page stamped this frame? */
static int pd_stamped(const u32* a, int n)
{
    if (!s_tww_ref) return 0;
    const u32 lim = tww_gen() - 1u; _mm_pause(); __atomic_thread_fence(__ATOMIC_SEQ_CST);
    for (int i = 0; i < n; i++) if (s_tww_pg[a[i] >> 12] >= lim) return 1;
    return 0;
}
static __attribute__((noinline)) void pd_frame(void)
{
    if (!s_pd_state) return;
    if (s_pd_state < 0) { s_pd_state = pd_init(); if (s_pd_state < 1) return; }
    const unsigned long long t0 = hz_tsc();
    if (s_pd_state > 1 && --s_pd_state == 1) {
        AcquireSRWLockExclusive(&s_pd_lk); s_pd_nreq = 0; ReleaseSRWLockExclusive(&s_pd_lk);
        ls_clear(&s_pd_l); ar_reset(&s_pd_v); ar_reset(&s_pd_i); s_pd_nfree = s_pd_dqh = s_pd_dqt = s_pd_mfree = s_pd_mqh = s_pd_mqt = 0;
        memset((void*)g_pd_slot, 0, sizeof g_pd_slot); memset(s_pd_mtab, 0, PD_MTAB * 4u);
        s_pd_nent = 1; s_pd_nmesh = 1; s_pd_mapgen = g_gcm_map_gen;
    }
    if (s_pd_state != 1) return;
    if (s_pd_mapgen != g_gcm_map_gen) { pd_empty("the memory map changed"); return; }
    if (s_tww_ref) { const u32 lim = tww_gen() - 1u;
        for (u32 k = 0; k < s_pd_l.npg; k++) if (s_tww_pg[s_pd_l.pgs[k]] >= lim) {
            for (u32 x = s_pd_l.head[s_pd_l.pgs[k]]; x; x = s_pd_l.link[x].next) { const u32 i = s_pd_l.link[x].ent;
                if (i & PD_MESH_LINK) { PdMesh* const m = &s_pd_mesh[i & ~PD_MESH_LINK]; if (m->dead || !m->hash || m->chk == g_sd_tick) continue; m->chk = g_sd_tick;
                    if (pd_msource(i & ~PD_MESH_LINK, m, 0) == m->hash) PDN(PDN_SAME, 1); else pd_mkill(m); }
                else { const PdEnt* const e = &g_pd_ent[i]; if (e->dead || !e->hash) continue; if (pd_esource(i, e, 0) == e->hash) PDN(PDN_SAME, 1); else pd_kill(i); } } } }
    static PdReq loc[128]; u32 got = 0, k = 0; int full = 0; s_pd_upn = 0; const u32 v0 = s_pd_ncopy; pd_reap();
    AcquireSRWLockExclusive(&s_pd_lk);
    got = s_pd_nreq < 128u ? s_pd_nreq : 128u; memcpy(loc, s_pd_req + (s_pd_nreq - got), got * sizeof(PdReq)); s_pd_nreq -= got;
    ReleaseSRWLockExclusive(&s_pd_lk);
    static double tick_us = 3000.0; static u64 c0; static LARGE_INTEGER q0; static u32 nf;
    if (!c0) { c0 = t0; QueryPerformanceCounter(&q0); } else if (++nf == 100u) { LARGE_INTEGER q1, f; QueryPerformanceCounter(&q1); QueryPerformanceFrequency(&f); tick_us = (double)(hz_tsc() - c0) / ((double)(q1.QuadPart - q0.QuadPart) * 1e6 / (double)f.QuadPart); }
    const double lim = (double)hz_tsc() + 300.0 * tick_us;   /* at most ~0.3 ms a frame */
    for (; k < got; k++) { const int r = pd_enter(&loc[k]); if (r == 2) { full = 1; break; } if (!r) break; if (!(k & 3u) && (double)hz_tsc() > lim && !s_sd_from_draws) { k++; break; } }
    if (k < got && !full) { AcquireSRWLockExclusive(&s_pd_lk); for (; k < got && s_pd_nreq < PD_NREQ; k++) s_pd_req[s_pd_nreq++] = loc[k]; ReleaseSRWLockExclusive(&s_pd_lk); }
    if (s_pd_ncopy != v0) {
        D3D12_RESOURCE_BARRIER b[2]; memset(b, 0, sizeof b);
        for (int i = 0; i < 2; i++) { b[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b[i].Transition.pResource = i ? s_pd_i.b.r : s_pd_v.b.r; b[i].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b[i].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST; b[i].Transition.StateAfter = i ? D3D12_RESOURCE_STATE_INDEX_BUFFER : D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER; }
        cl_barrier(__LINE__, 2, b);
    }
    if (full) { static u32 told; if (g_sd_tick - told > 3000u || !told) { told = g_sd_tick; fprintf(stderr, "[PIC_LISTS] full (%u entries, %u MB): new ones are drawn the normal way until others go%c", s_pd_nent - 1u - s_pd_nfree, (u32)(s_pd_v.used >> 20), 10); } }
    static u16 seen[PD_SLOTS];
    for (u32 q = 0; q < 512; q++) {                          /* as in sd_frame */
        const u32 h = (g_sd_tick * 512u + q) & (PD_SLOTS - 1u); PdSlot* const t = &g_pd_slot[h]; if (!t->key) continue;
        if (t->idx == SD_NEVER) { t->kills = 1; t->asked = 0; t->idx = 0; }
        else if (!t->idx && t->key != SD_TOMB && t->asked == seen[h]) { t->kills = 0; t->asked = 0; t->tri = t->sig = 0; __atomic_store_n(&t->key, SD_TOMB, __ATOMIC_SEQ_CST); }
        seen[h] = t->asked;
        if (t->key == SD_TOMB) for (u32 g = h; !g_pd_slot[(g + 1u) & (PD_SLOTS - 1u)].key; g = (g - 1u) & (PD_SLOTS - 1u)) { uint32_t z = SD_TOMB; if (!__atomic_compare_exchange_n(&g_pd_slot[g].key, &z, 0, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) break; } }
    if (s_pd_check > 0) { static u32 at = 1, mt = 1; static Suspects se, sm;         /* PD_CHECK=n: n entries and meshes a frame hashed again, written or not */
        for (int c = 0; c < s_pd_check; c++) {
            if (s_pd_nent > 1) { if (++at >= s_pd_nent) at = 1; const PdEnt* const e = &g_pd_ent[at];
                if (!e->dead && e->hash) { PDN(PDN_CHK, 1); if (pd_esource(at, e, 0) != e->hash) { const u32 r = e->key & ~15u, a[7] = { r, e->mesh, e->mesh + 111u, e->matrix, e->matrix + 47u, e->place, e->place + 63u };
                    if (pd_stamped(a, 7)) { PDN(PDN_LATE, 1); pd_kill(at); } else sus_add(&se, at, s_pd_born[at]); } } }
            if (s_pd_nmesh > 1) { if (++mt >= s_pd_nmesh) mt = 1; PdMesh* const m = &s_pd_mesh[mt];
                if (!m->dead && m->hash) { PDN(PDN_CHK, 1); if (pd_msource(mt, m, 0) != m->hash) { int st = 0; const u32 g = tww_gen() - 1u; for (u32 q = 0; q < s_pd_l.npg && !st; q++) if (s_tww_pg[s_pd_l.pgs[q]] >= g) for (u32 x = s_pd_l.head[s_pd_l.pgs[q]]; x; x = s_pd_l.link[x].next) st |= s_pd_l.link[x].ent == (mt | PD_MESH_LINK);
                    if (st) { PDN(PDN_LATE, 1); pd_mkill(m); } else sus_add(&sm, mt, (u32)m->key); } } } }
        for (u32 id, i; (i = sus_due(&se, &id)) != 0; ) { const PdEnt* const e = &g_pd_ent[i];
            if (e->dead || !e->hash || s_pd_born[i] != id || pd_esource(i, e, 0) == e->hash) { PDN(PDN_LATE, 1); continue; }
            PDN(PDN_CHKBAD, 1); static int w = 0; if (w++ < 20) fprintf(stderr, "[PIC_LISTS] CHECK: entry %u (record %08X) changed without a sign%c", i, e->key & ~15u, 10), sus_say("[PIC_LISTS]", &s_pd_l, i, (const u32[]){ e->key & ~15u, e->mesh, e->matrix, e->place }, 4, s_pd_born[i]); pd_kill(i); }
        for (u32 id, i; (i = sus_due(&sm, &id)) != 0; ) { PdMesh* const m = &s_pd_mesh[i];
            if (m->dead || !m->hash || (u32)m->key != id || pd_msource(i, m, 0) == m->hash) { PDN(PDN_LATE, 1); continue; }
            PDN(PDN_CHKBAD, 1); static int w = 0; if (w++ < 20) fprintf(stderr, "[PIC_LISTS] CHECK: mesh %u (indices %08X) changed without a sign%c", i, m->ix, 10); pd_mkill(m); } }
    g_pd_on = !s_sd_from_draws && !(s_pd_ab && g_lab_on && (g_lab_arm & 1));
    PDN(PDN_TSC, hz_tsc() - t0);
    if (g_sd_tick % s_sd_rep == 0) { LONG64 v[14]; for (int i = 0; i < 14; i++) v[i] = InterlockedExchange64(&s_pdn[i], 0); const double r = s_sd_rep;
        fprintf(stderr, "[PIC_LISTS] %u frames: %.0f lists with %.0f draws a frame, %.1f draws the old way (%lld lists: other vertex format); %.1f hints, %.2f new entries (%.1f KB) a frame, %lld refused; %lld ended by a write, %lld written but the same; %u entries, %u meshes on %u pages, %u + %u MB; %.3f ms a frame; checked %lld, bad %lld (%lld just written)%c",
            s_sd_rep, v[PDN_LISTS] / r, v[PDN_DRAWS] / r, v[PDN_OLD] / r, v[PDN_PLAN], v[PDN_HINTS] / r, v[PDN_NEW] / r, v[PDN_BYTES] / r / 1024.0, v[PDN_REFUSED], v[PDN_KILL], v[PDN_SAME], s_pd_nent - 1u - s_pd_nfree, s_pd_nmesh - 1u - s_pd_mfree, s_pd_l.npg, (u32)(s_pd_v.used >> 20), (u32)(s_pd_i.used >> 20),
            (double)v[PDN_TSC] / (tick_us * 1000.0) / r, v[PDN_CHK], v[PDN_CHKBAD], v[PDN_LATE], 10); }
}
/* vertex and index buffer of a record, when they are not bound already */
static void pd_bind(const D3D12DrawRecord* dr, D3D12_VERTEX_BUFFER_VIEW* cur, ID3D12Resource** ir)
{
    ID3D12GraphicsCommandList* const c = s_d3d.cmd_list; D3D12_VERTEX_BUFFER_VIEW v; memset(&v, 0, sizeof v);
    static D3D12_GPU_VIRTUAL_ADDRESS va, ia; if (!va) { ia = s_pd_i.b.r->lpVtbl->GetGPUVirtualAddress(s_pd_i.b.r); va = s_pd_v.b.r->lpVtbl->GetGPUVirtualAddress(s_pd_v.b.r); }
    v.BufferLocation = va; v.SizeInBytes = (UINT)s_pd_v.b.max; v.StrideInBytes = VB_STRIDE_OF(dr);
    if (memcmp(&v, cur, sizeof v)) { c->lpVtbl->IASetVertexBuffers(c, 0, 1, &v); *cur = v; }
    if (*ir != s_pd_i.b.r) { const D3D12_INDEX_BUFFER_VIEW b = { ia, (UINT)s_pd_i.b.max, DXGI_FORMAT_R16_UINT }; c->lpVtbl->IASetIndexBuffer(c, &b); *ir = s_pd_i.b.r; }
}
void rsx_pd_count_old(u32 n) { PDN(PDN_OLD, n); }
