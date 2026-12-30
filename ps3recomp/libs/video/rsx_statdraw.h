/* local, inFamous: the renderer's half of the shadow lists (ps3emu/ps3_statdraw.h). Included by rsx_drawfast.h.
 *
 *   walker     sd_hint   adds the vertex format the registers hold to a hint and queues it
 *              sd_list   a list -> one draw record; each matrix goes into this frame's matrix buffer, each draw's index
 *                        range next to it. Anything unusual: 0, and the caller writes the list out as normal draws
 *   renderer   sd_frame  once per frame: entries for the queued hints (mesh copied into GPU memory once, vertices through the
 *                        same converter as every other draw), and entries whose guest memory was written thrown out
 *              sd_exec   the draws of one list, one call
 *
 * Writes are noticed with the store flags the texture cache uses (TEX_SF): the lines an entry was made from are flagged, a
 * write to one stamps its page. The bytes are then hashed again, and only a real change ends the entry.
 *
 * The shadow program multiplies the position with constants 256..259. For lists the same program is compiled with these
 * four rows read per instance; the matrix buffer is bound as a second vertex buffer and each draw starts at its own row. */
#include "ps3emu/ps3_statdraw.h"
#define SD_RING  (32768u)                                   /* list draws per frame at the start; sd_parity makes room for more */
#define SD_UP_BYTES (4u << 20)                              /* mesh bytes copied per frame, at most */
#define SD_LINKS (1u << 22)
typedef struct { u32 rec, tri, voff, ix; u8 q7, q13, type, n; u32 stride, vlay; } SdReq;
#define SD_NREQ 8192u
static void wf_ops_set(void);
static u64 sd_source(u32 i, const SdEnt* e, int flag);
static void pd_draw_test(rsx_state* st, u32 first, u32 count);
SdSlot g_sd_slot[SD_SLOTS]; SdEnt g_sd_ent[SD_ENTS];
uint8_t g_sd_blk[SD_ENTS]; volatile int g_sd_on = 0; volatile uint32_t g_sd_tick = 0;
static SRWLOCK s_sd_lk = SRWLOCK_INIT; static SdReq s_sd_req[SD_NREQ]; static u32 s_sd_nreq;
static Arena s_sd_v, s_sd_i; static ID3D12Resource *s_sd_mat[3], *s_sd_arg[3], *s_sd_up[3]; static ID3D12CommandSignature* s_sd_sig;
static float* s_sd_matp[3]; static u32* s_sd_argp[3]; static u8* s_sd_upp[3];
static volatile LONG s_sd_used[3];
static int s_sd_state = -1;                                 /* 0 off, 1 ready, 2.. emptying: renders left */
static int s_sd_from_draws, s_sd_check, s_sd_ab, s_sd_back; static u32 s_sd_rep = 600, s_sd_max = SD_ENTS;
static u32 s_sd_nent = 1, s_sd_ncopy, s_sd_mapgen, s_sd_nfree, s_sd_dqh, s_sd_dqt, s_sd_ring[3];   /* entries ever used; meshes copied; given back; the dead waiting (sd_reap) */
static u32 *s_sd_free, *s_sd_dq, *s_sd_died, *s_sd_msh;     /* free entries, dead ones in order, their frame, an entry's mesh + 1 */
/* which entries stand on a page: lists of links, given back when an entry goes. pos: the page's place in pgs */
#define LS_ENTS (1u << 20)                                  /* numbers of entries; meshes (bit 31) stand behind them */
typedef struct { u32 ent, next; } SdLink;
typedef struct { SdLink* link; u32 *head, *pgs, *pos; u32 nlink, npg, lfree, nfree; u32 *swept, walked; u64* gone; } LinkSet;   /* swept, walked, gone: ls_sweep */
static LinkSet s_sd_l;
static int ls_make(LinkSet* L) { L->link = (SdLink*)malloc(SD_LINKS * sizeof(SdLink)); L->head = (u32*)calloc(1u << 20, 4); L->pgs = (u32*)malloc(4u << 20); L->pos = (u32*)calloc(1u << 20, 4); L->nlink = 1; L->swept = (u32*)calloc(1u << 20, 4); L->gone = (u64*)calloc(LS_ENTS / 32u, 8); return L->link && L->head && L->pgs && L->pos && L->swept && L->gone; }
static int ls_room(const LinkSet* L) { return L->nfree + (SD_LINKS - L->nlink) > 8192u; }   /* the largest mesh covers ~4,000 pages */
static void ls_ref(u32 k, int on) { if (!s_tww_ref) return; if (on) { if (s_tww_ref[k]++ == 0) s_tww_bits[k >> 6] |= 1ull << (k & 63); } else if (--s_tww_ref[k] == 0) { s_tww_bits[k >> 6] &= ~(1ull << (k & 63)); texsf_flag_page(k, 0); } }
static void ls_add(LinkSet* L, u32 ent, u32 k)
{
    const u32 h = L->head[k]; if (h && L->link[h].ent == ent) return;
    u32 x = L->lfree; if (x) { L->lfree = L->link[x].next; L->nfree--; } else if (L->nlink < SD_LINKS) x = L->nlink++; else return;
    if (!h) { L->pos[k] = L->npg; L->pgs[L->npg++] = k; ls_ref(k, 1); }
    L->link[x].ent = ent; L->link[x].next = h; L->head[k] = x;
}
static void ls_del(LinkSet* L, u32 ent, u32 k)
{
    u32* p = &L->head[k]; if (!*p) return;
    while (*p) { const u32 x = *p; if (L->link[x].ent != ent) { p = &L->link[x].next; continue; } *p = L->link[x].next; L->link[x].next = L->lfree; L->lfree = x; L->nfree++; }
    if (!L->head[k]) { const u32 q = L->pos[k], z = L->pgs[--L->npg]; L->pgs[q] = z; L->pos[z] = q; ls_ref(k, 0); }
}
/* Thousands of entries go at once when a city block is unloaded, and many of them stand on the same pages. Looking for each one on each of its
 * pages took 5 ms a frame. Instead an entry is marked when it dies (ls_gone 1), and the first of them that is given back takes the links of all
 * marked ones off the page. swept = the frame of that: whoever died before it has no link there any more. */
#define LS_WALK 6000u                                       /* links looked at per frame, then the rest waits for the next one */
static u32 ls_num(u32 ent) { return (ent & (LS_ENTS - 1u)) | (ent >> 31) * LS_ENTS; }
static void ls_gone(LinkSet* L, u32 ent, int on) { const u32 q = ls_num(ent); if (on) L->gone[q >> 6] |= 1ull << (q & 63); else L->gone[q >> 6] &= ~(1ull << (q & 63)); }
static void ls_sweep(LinkSet* L, u32 k, u32 died, u32 tick)
{
    if (L->swept[k] > died) return;
    L->swept[k] = tick; u32* p = &L->head[k]; if (!*p) return;
    SdLink* const l = L->link; const u64* const g = L->gone; u32 lf = L->lfree, nf = 0, nw = 0;
    while (*p) { nw++; const u32 x = *p, q = ls_num(l[x].ent); if (!(g[q >> 6] >> (q & 63) & 1)) { p = &l[x].next; continue; } *p = l[x].next; l[x].next = lf; lf = x; nf++; }
    L->lfree = lf; L->nfree += nf; L->walked += nw;
    if (!L->head[k]) { const u32 q = L->pos[k], z = L->pgs[--L->npg]; L->pgs[q] = z; L->pos[z] = q; ls_ref(k, 0); }
}
static void ls_clear(LinkSet* L) { for (u32 k = 0; k < L->npg; k++) { L->head[L->pgs[k]] = 0; ls_ref(L->pgs[k], 0); } L->npg = 0; L->nlink = 1; L->lfree = L->nfree = 0; memset(L->gone, 0, LS_ENTS / 4u); }
typedef struct { u64 key; u32 vbase, ifirst, refs, va, vb, ia, ib; } SdMesh;      /* key 0 empty, 2 given back */
#define SD_MESHES 262144u
static SdMesh* s_sd_mesh;
static u8 s_sd_kills[SD_SLOTS]; static u32 s_sd_born[SD_ENTS];
static volatile LONG64 s_sdn[13];
enum { SDN_LISTS, SDN_DRAWS, SDN_OLD, SDN_NEW, SDN_KILL, SDN_SAME, SDN_BYTES, SDN_REFUSED, SDN_CHK, SDN_CHKBAD, SDN_TSC, SDN_HINTS, SDN_LATE };
#define SDN(k, v) InterlockedExchangeAdd64(&s_sdn[k], (LONG64)(v))

/* ---- the program: slot vs with constants 256..259 per instance; its slot, or -1 ---- */
static short s_sd_vs[VP_VS_CACHE]; static u32 s_sd_vsh[VP_VS_CACHE];     /* 0 unknown, -1 cannot, else slot + 1 */
static int sd_vs_text(const char* src, char* h, size_t cap)   /* 1: h = the text for lists */
{
    if (strlen(src) + 1024 >= cap) return 0;
    strcpy(h, src);
    char t[32], q[32];
    for (int k = 0; k < 4; k++) { snprintf(t, sizeof t, "vp_c[%d]", 256 + k); snprintf(q, sizeof q, "rsx_sd%d", k); hlsl_replace_all(h, cap, t, q); }
    hlsl_replace_all(h, cap, "struct VSInput {\n", "static float4 rsx_sd0, rsx_sd1, rsx_sd2, rsx_sd3;\nstruct VSInput {\n    float4 sd0:SDROW0; float4 sd1:SDROW1; float4 sd2:SDROW2; float4 sd3:SDROW3;\n");
    hlsl_replace_all(h, cap, "VSOutput main(VSInput input) {\n", "VSOutput main(VSInput input) {\n    rsx_sd0 = input.sd0; rsx_sd1 = input.sd1; rsx_sd2 = input.sd2; rsx_sd3 = input.sd3;\n");
    return strstr(h, "input.sd3;") && strstr(h, "SDROW3") && !strstr(h, "vp_c[25");
}
static void sd_vs_ahead(const char* src)   /* PSO_PREP: queue it too, under the conditions of sd_vs_make */
{
    static char h[65536];
    for (const char* p = strstr(src, "vp_c["); p; p = strstr(p + 5, "vp_c[")) if (p[5] < '0' || p[5] > '9') return;
    if (strstr(src, "vp_c[256]") && strstr(src, "vp_c[257]") && strstr(src, "vp_c[258]") && strstr(src, "vp_c[259]") && sd_vs_text(src, h, sizeof h)) cc_add(h, strlen(h), "vs_5_0");
}
static __attribute__((noinline)) int sd_vs_make(int vs)
{
    EnterCriticalSection(&s_vs_cs);
    const VPVSEntry* const a = &s_d3d.vp_vs[vs]; int r = -1; ID3DBlob* vb = NULL;
    if (s_sd_vs[vs] && s_sd_vsh[vs] == a->hash) { r = s_sd_vs[vs] < 0 ? -1 : s_sd_vs[vs] - 1; LeaveCriticalSection(&s_vs_cs); return r; }
    const u32 hash = a->hash; const u32 rows = a->cuse[256 >> 5] & 15u;
    static char h[65536];
    if (a->src && a->cvalid && !a->crel && rows == 15u && strlen(a->src) + 1024 < sizeof h && s_d3d.vp_vs_n < VP_VS_CACHE) {
        ID3DBlob* e = NULL;
        const HRESULT hr = sd_vs_text(a->src, h, sizeof h) ? cached_compile(h, strlen(h), "guest_vp_list", NULL, NULL, "main", "vs_5_0", 0, 0, &vb, &e) : E_FAIL;
        if (e) e->lpVtbl->Release(e);
        if (SUCCEEDED(hr) && vb) {
            const int slot = s_d3d.vp_vs_n; VPVSEntry* const n = &s_d3d.vp_vs[slot];
            memset(n, 0, sizeof *n); n->hash = hash ^ 0x5D5D5D5Du; n->vs = vb; n->cvalid = 1; memcpy(n->cuse, a->cuse, sizeof n->cuse); n->cuse[256 >> 5] &= ~15u; n->sd = 1;
            n->src = _strdup(h);
            _ReadWriteBarrier(); s_d3d.vp_vs_n = slot + 1; r = slot;
        }
        fprintf(stderr, "[SHADOW_LISTS] program %08X for lists: %s%c", hash, r >= 0 ? "ready" : "FAILED", 10);
    }
    s_sd_vsh[vs] = hash; _ReadWriteBarrier(); s_sd_vs[vs] = (short)(r < 0 ? -1 : r + 1);
    LeaveCriticalSection(&s_vs_cs);
    return r;
}
static __forceinline int sd_vs(int vs, u32 hash) { const int v = s_sd_vs[vs]; return v && s_sd_vsh[vs] == hash ? (v < 0 ? -1 : v - 1) : sd_vs_make(vs); }

/* ---- walker ---- */
static __forceinline u32 sd_fmt(u32 type, u32 n, u32 stride, u32 vlay) { return type | n << 4 | stride << 8 | vlay << 16; }
/* what the array does not bring comes from the register: 0, 0, 0, 1 there? */
static __forceinline int sd_plain_def(const float* d, u32 n) { return (n > 1 || d[1] == 0.0f) && (n > 2 || d[2] == 0.0f) && (n > 3 || d[3] == 1.0f); }
static void sd_push(const SdReq* q)
{
    AcquireSRWLockExclusive(&s_sd_lk);
    if (s_sd_nreq < SD_NREQ) s_sd_req[s_sd_nreq++] = *q;
    ReleaseSRWLockExclusive(&s_sd_lk);
}
static __forceinline u32 sd_be(const u8* p) { u32 v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
/* p: record, Q bytes, triangles, stream address, index address | location << 31 */
static void sd_hint(rsx_state* st, const u8* p)
{
    const rsx_vertex_attrib* const a = &st->vertex_attribs[0]; SDN(SDN_HINTS, 1);
    if (!a->enabled || !a->stride || a->frequency > 1 || st->vertex_base_index || !sd_plain_def(st->vertex_data4f[0], a->size ? a->size : 4) || !vb_compact_on()) return;
    SdReq q; memset(&q, 0, sizeof q);
    q.rec = sd_be(p); q.q7 = p[6]; q.q13 = p[7]; q.tri = sd_be(p + 8); q.voff = sd_be(p + 12); q.ix = sd_be(p + 16);
    q.type = (u8)a->type; q.n = (u8)(a->size ? (a->size > 4 ? 4 : a->size) : 4); q.stride = a->stride; q.vlay = vl_intern((u64)vl_code(q.type, q.n, st->vertex_data4f[0]));
    if (q.vlay) sd_push(&q);
}
#define t_bc bc
/* the record all draws of a list share; mats: where their matrices start in this frame's buffer */
static D3D12DrawRecord* sd_record(BackendCtx* bc, WfCtx* W, rsx_state* st, int vs, u32 at, u32 n, u32 verts)
{
    const u32 slot = DCNT; D3D12DrawRecord* const dr = &s_d3d.draws[slot];
    memcpy(dr, &W->t, sizeof *dr);
    dr->vertex_count = verts; dr->textured = s_d3d.tex_bound; dr->begin_epoch = st->begin_epoch;
    dr->cb_slot = dr->vcb_slot = dr->fcb_slot = slot; dr->ib_off = 0; dr->index_count = 0; dr->ib_stamp = s_frame_no - 2u;
    dr->pso_memo_frame = dr->srv_src_frame = s_frame_no - 2u;
    wf_consts_rec(bc, W, st, dr, slot);
    if (W->sampok) dr->samp_tbl = W->t.samp_tbl; else { dr->samp_tbl = W->t.samp_tbl = samp_table_for_draw(dr); W->sampok = 1; }
    dr->vs_idx = vs; dr->sd_first = at; dr->sd_n = n; dr->sd_stamp = s_frame_no;
    DCNT++; bc->merge_prev_draw = 0;
    SDN(SDN_LISTS, 1); SDN(SDN_DRAWS, n);
    return dr;
}
/* the matrices and draw arguments of a list; in the jobs' float mode */
static __attribute__((noinline)) u32 sd_fill(const u8* p, u32 n, u32 at, float* m, u32* a)
{
    SdView v; const u8* const ids = p + 80; u32 verts = 0; sd_view(&v, p);
    for (u32 k = 0; k < n; k++, m += 16, a += 5) {
        const u32 w = sd_be(ids + 4 * k); const SdEnt* const e = &g_sd_ent[w & ~SD_PULL]; __m128 o[4];
        if (k + 3 < n) { const char* const q = (const char*)&g_sd_ent[sd_be(ids + 4 * k + 12) & ~SD_PULL]; _mm_prefetch(q, _MM_HINT_T0); _mm_prefetch(q + 64, _MM_HINT_T0); }
        sd_mvp(&v, e->m, (w & SD_PULL) != 0, o);
        for (int i = 0; i < 4; i++) _mm_stream_ps(m + 4 * i, o[i]);
        a[0] = e->n; a[1] = 1; a[2] = e->ifirst; a[3] = e->vbase; a[4] = at + k;
        verts += e->span;
    }
    return verts;
}
static __attribute__((noinline)) void sd_place_entry(const u8* mesh, const u8* matrix, const u8* place, float* m) { sd_place(mesh, matrix, place, m); }
/* p: the words after SD_LIST: view, numbers. 0 = nothing done */
static int sd_list(rsx_state* st, const u8* p, u32 n)
{
    BackendCtx* const bc = wf_tls(); WfCtx* const W = bc->wf;
    if (__builtin_expect(s_sd_back, 0) && (g_sd_tick >> 10 & 1)) return 0;
    if (!W || !n || s_sd_state < 1 || (!W->ok && !wf_build(bc, W, st))) return 0;
    if (bc->vpk != 1 || !bc->vlay || bc->vfa[0].mode != 1 || st->vertex_base_index || !sd_plain_def(bc->vfa[0].def, bc->vfa[0].n) || s_d3d.vp_vs[W->vsi].hash != W->vsh || DCNT >= DCAP) return 0;
    const int vs = sd_vs(W->vsi, W->vsh); if (vs < 0) return 0;
    const u32 fmt = sd_fmt(bc->vfa[0].type, bc->vfa[0].n, bc->vfa[0].stride, bc->vlay); const u8* const ids = p + 80;
    for (u32 k = 0; k < n; k++) { const u32 i = sd_be(ids + 4 * k) & ~SD_PULL; if (i - 1u >= SD_ENTS - 1u || g_sd_ent[i].fmt != fmt) return 0; }
    const int par = s_d3d.vp_parity; const u32 at = (u32)InterlockedExchangeAdd(&s_sd_used[par], (LONG)n);
    if (at + n > s_sd_ring[par]) return 0;
    const unsigned c = sd_fp_job(); const u32 verts = sd_fill(p, n, at, s_sd_matp[par] + (size_t)at * 16u, s_sd_argp[par] + (size_t)at * 5u); sd_fp_back(c);
    sd_record(bc, W, st, vs, at, n, verts);
    return 1;
}
/* SD_FROM_DRAWS=1 (offline, WALK_REPLAY): normal shadow draws of a recorded frame go the list way, their constants as the matrices */
static void sd_draw_test(rsx_state* st, u32 first, u32 count)
{
    BackendCtx* const bc = wf_tls(); WfCtx* const W = bc->wf; int vs;
    if (first || !W || s_sd_state < 1 || st->primitive_type != RSX_PRIMITIVE_TRIANGLES || ((st->index_array_dma >> 4) & 0xFu) != 1u || (!W->ok && !wf_build(bc, W, st)) || W->t.zw != 1024 || W->t.zh != 1024 ||
        bc->vpk != 1 || !bc->vlay || bc->vfa[0].mode != 1 || st->vertex_base_index || !sd_plain_def(bc->vfa[0].def, bc->vfa[0].n) || s_d3d.vp_vs[W->vsi].hash != W->vsh || DCNT >= DCAP || (vs = sd_vs(W->vsi, W->vsh)) < 0) { pd_draw_test(st, first, count); return; }
    const VFAttr* const f = &bc->vfa[0]; const u32 voff = st->vertex_attribs[0].offset, ix = st->index_array_offset | ((st->index_array_dma & 1u) << 31);
    u64 k = vc_mix(0x5D5Dull, (u64)voff << 32 | ix); k = vc_mix(k, (u64)count << 32 | sd_fmt(f->type, f->n, f->stride, bc->vlay));
    u32 rec = (u32)(k >> 20) | 1u; const SdSlot* const s = sd_find(rec); const u32 i = s ? s->idx : 0;
    if (!i || i == SD_NEVER || g_sd_ent[i].voff != voff || g_sd_ent[i].n != count) {
        if (!i && sd_ask(rec, NULL)) { SdReq q; memset(&q, 0, sizeof q); q.rec = rec; q.tri = count / 3; q.voff = voff; q.ix = ix; q.type = f->type; q.n = f->n; q.stride = f->stride; q.vlay = bc->vlay; sd_push(&q); }
        SDN(SDN_OLD, 1); wf_draw(st, first, count); return; }
    const SdEnt* const e = &g_sd_ent[i];
    if (sd_source(i, e, 0) != e->hash) { SDN(SDN_OLD, 1); wf_draw(st, first, count); return; }   /* a mesh the two recorded frames hold different */
    const int par = s_d3d.vp_parity; const u32 at = (u32)InterlockedIncrement(&s_sd_used[par]) - 1u;
    if (at >= s_sd_ring[par]) { wf_draw(st, first, count); return; }
    memcpy(s_sd_matp[par] + (size_t)at * 16u, st->vertex_constants[256], 64);
    u32* const a = s_sd_argp[par] + (size_t)at * 5u; a[0] = e->n; a[1] = 1; a[2] = e->ifirst; a[3] = e->vbase; a[4] = at;
    D3D12DrawRecord* const l = DCNT > DLO ? &s_d3d.draws[DCNT - 1] : NULL;
    if (l && bc->sd_open && l->sd_stamp == s_frame_no && l->sd_first + l->sd_n == at) { l->sd_n++; SDN(SDN_DRAWS, 1); return; }
    sd_record(bc, W, st, vs, at, 1, e->span); bc->sd_open = 1;
}
static void sd_begin_test(rsx_state* st, u32 touched) { BackendCtx* const bc = wf_tls(); if (!bc->wf || !bc->wf->ok || touched || st->texture_dirty) bc->sd_open = 0; wf_begin(st, touched); if (!bc->wf || !bc->wf->ok) bc->sd_open = 0; }
#undef t_bc

/* ---- render thread ---- */
static ID3D12Resource* sd_buffer(u64 bytes, int upload, void** map)
{
    ID3D12Resource* r = NULL; D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = upload ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC bd; memset(&bd, 0, sizeof bd);
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = bytes; bd.Height = 1; bd.DepthOrArraySize = 1; bd.MipLevels = 1; bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device, &hp, D3D12_HEAP_FLAG_NONE, &bd, upload ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource, (void**)&r)) || !r) return NULL;
    if (upload) { D3D12_RANGE none = { 0, 0 }; if (FAILED(r->lpVtbl->Map(r, 0, &none, map))) return NULL; }
    return r;
}
static int sd_init(void)
{
    const char* e = getenv("SHADOW_LISTS"); if (e && *e == '0') return 0;
    if (!s_cp_mt) return -1;                                 /* no chunk walked yet */
    e = getenv("SD_FROM_DRAWS"); s_sd_from_draws = e && *e == '1'; if (s_sd_from_draws) s_sd_rep = 20; e = getenv("SD_CHECK"); s_sd_check = e ? atoi(e) : 0; e = getenv("SD_MAX"); if (e && atoi(e) > 0 && atoi(e) < (int)SD_ENTS) s_sd_max = (u32)atoi(e);   /* tests: start over often */
    e = getenv("SD_BACK"); s_sd_back = e && *e == '1';   /* tests: every other 1024 frames all lists are written out as normal draws */
    e = getenv("SD_TRACE"); g_sd_trace = e && *e;
    e = getenv("SD_AB"); s_sd_ab = e && *e == '1';
    if (!rsx_walk_fast() || !vb_compact_on() || !((tww_active() && s_tww_sf) || s_sd_from_draws)) { fprintf(stderr, "[SHADOW_LISTS] off: needs WALK_FAST, VB_COMPACT and TEX_SF%c", 10); return 0; }
    D3D12_INDIRECT_ARGUMENT_DESC ad; memset(&ad, 0, sizeof ad); ad.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
    D3D12_COMMAND_SIGNATURE_DESC sd; memset(&sd, 0, sizeof sd); sd.ByteStride = 20; sd.NumArgumentDescs = 1; sd.pArgumentDescs = &ad;
    int ok = SUCCEEDED(s_d3d.device->lpVtbl->CreateCommandSignature(s_d3d.device, &sd, NULL, &IID_ID3D12CommandSignature, (void**)&s_sd_sig)) && s_sd_sig;
    ok = ok && ar_make(&s_sd_v, "shadow list vertices", 256u << 20, 4u << 20, 256, 8u << 20, 64u << 20) && ar_make(&s_sd_i, "shadow list indices", 64u << 20, 1u << 20, 64, 4u << 20, 32u << 20);
    for (int i = 0; ok && i < 3; i++) s_sd_ring[i] = SD_RING, ok = (s_sd_mat[i] = sd_buffer((u64)SD_RING * 64u, 1, (void**)&s_sd_matp[i])) && (s_sd_arg[i] = sd_buffer((u64)SD_RING * 20u, 1, (void**)&s_sd_argp[i])) && (s_sd_up[i] = sd_buffer(SD_UP_BYTES, 1, (void**)&s_sd_upp[i]));
    ok = ls_make(&s_sd_l) && ok; s_sd_free = (u32*)malloc(SD_ENTS * 4u); s_sd_dq = (u32*)malloc(SD_ENTS * 4u); s_sd_died = (u32*)malloc(SD_ENTS * 4u); s_sd_msh = (u32*)calloc(SD_ENTS, 4);
    s_sd_mesh = (SdMesh*)calloc(SD_MESHES, sizeof(SdMesh));
    if (!ok || !s_sd_free || !s_sd_dq || !s_sd_died || !s_sd_msh || !s_sd_mesh) { fprintf(stderr, "[SHADOW_LISTS] off: allocation failed%c", 10); return 0; }
    s_sd_mapgen = g_gcm_map_gen;
    if (s_sd_from_draws) wf_ops_set();
    fprintf(stderr, "[SHADOW_LISTS] unmoving shadow draws as lists: ON (SHADOW_LISTS=0 off)%c", 10);
    return 1;
}
/* the bytes an entry stands on: fn(address, bytes) for each run that lies together */
typedef struct { u64 h; u32 ent; int flag; } SdWalk;
static void sd_run(SdWalk* w, u32 ea, u32 n)
{
    if (!w->flag) { w->h = vc_hash_bytes(vm_base + ea, n, w->h); return; }
    if (s_sd_from_draws && !s_tww_ref) return;
    for (u32 k = ea >> 12; k <= (ea + n - 1u) >> 12; k++) {
        if (w->flag == 2) { ls_sweep(&s_sd_l, k, s_sd_died[w->ent], g_sd_tick); continue; }
        ls_add(&s_sd_l, w->ent, k);
        const u32 a = ea >> 7 > k << 5 ? ea >> 7 : k << 5, b = (ea + n - 1u) >> 7 < (k << 5 | 31u) ? (ea + n - 1u) >> 7 : k << 5 | 31u;
        texsf_flag_lines(a, b);
    }
}
static void sd_verts(SdWalk* w, u32 voff, u32 o, u32 n)      /* n bytes at offset o of the stream voff, 1 MB pages of the IO map */
{
    const int local = !(voff >> 31); u32 x = (voff & 0x7FFFFFFFu) + o;
    while (n) { const u32 k = 0x100000u - (x & 0xFFFFFu) < n ? 0x100000u - (x & 0xFFFFFu) : n; sd_run(w, cellGcmResolveLocated(local, x & ~0xFFFFFu) + (x & 0xFFFFFu), k); x += k; n -= k; }
}
static u32 sd_esize(u32 fmt) { static const u8 k_es[8] = { 4, 2, 4, 2, 1, 2, 4, 1 }; const u32 t = fmt & 15u, n = fmt >> 4 & 15u; return t == 6 ? 4u : t < 8 ? k_es[t] * n : 4u * n; }
static u32 sd_index_ea(u32 ix) { return cellGcmResolveLocated(!(ix >> 31), ix & 0x7FFFFFFFu); }
/* everything entry i was made from; flag: 1 mark the memory, 2 take the marks' links back, 0 the hash of it */
static u64 sd_source(u32 i, const SdEnt* e, int flag)
{
    SdWalk w = { 0x5D11ull, i, flag };
    if (e->mesh) { sd_run(&w, e->rec + 4, 12); sd_run(&w, e->mesh + 4, 2); sd_run(&w, e->mesh + 0x28, 0x2C); sd_run(&w, e->matrix, 48); sd_run(&w, e->place, 64); }
    sd_run(&w, sd_index_ea(e->ix | (e->ixdma & 1u) << 31), e->n * 2u);
    sd_verts(&w, e->voff, e->first * (e->fmt >> 8 & 0xFFu), (e->span - 1u) * (e->fmt >> 8 & 0xFFu) + sd_esize(e->fmt));
    return w.h;
}
static int sd_ea_ok(u32 ea, u32 n) { extern uint8_t g_vm_page_bitmap[]; return ea >= 0x10000u && ea < 0xE0000000u && (ea >= 0xC0000000u || ((g_vm_page_bitmap[ea >> 19] >> (ea >> 16 & 7) & 1) && (g_vm_page_bitmap[(ea + n - 1u) >> 19] >> ((ea + n - 1u) >> 16 & 7) & 1))); }
static u32 s_sd_upn;                                        /* staging bytes used this frame */
/* an entry that will not be used (any more): its links, its mesh and its number are free again after AR_KEEP frames, when no list
 * and no picture under way names it */
static void sd_drop(u32 i) { g_sd_ent[i].dead = 1; ls_gone(&s_sd_l, i, 1); s_sd_dq[s_sd_dqh++ & (SD_ENTS - 1u)] = i; s_sd_died[i] = g_sd_tick; }
static void sd_reap(void)
{
    const int all = s_sd_dqh - s_sd_dqt > 32768u; s_sd_l.walked = 0;
    for (u32 n = 0; n < 96u && s_sd_dqt != s_sd_dqh && (s_sd_l.walked < LS_WALK || all); n++) {
        const u32 i = s_sd_dq[s_sd_dqt & (SD_ENTS - 1u)]; if (g_sd_tick - s_sd_died[i] < AR_KEEP) return;
        s_sd_dqt++; sd_source(i, &g_sd_ent[i], 2); ls_gone(&s_sd_l, i, 0);
        const u32 q = s_sd_msh[i]; s_sd_msh[i] = 0;
        if (q) { SdMesh* const m = &s_sd_mesh[q - 1u];
            if (--m->refs == 0) { ar_free(&s_sd_v, m->va, m->vb); ar_free(&s_sd_i, m->ia, m->ib); m->key = 2;
                for (u32 h = q - 1u; s_sd_mesh[h].key == 2 && !s_sd_mesh[(h + 1u) & (SD_MESHES - 1u)].key; h = (h - 1u) & (SD_MESHES - 1u)) s_sd_mesh[h].key = 0; } }
        g_sd_ent[i].hash = 0; s_sd_free[s_sd_nfree++] = i;
    }
}
/* 1 = done with this request, 0 = next frame (no room) , 2 = the buffers are full */
static int sd_enter(const SdReq* q)
{
    SdSlot* const t = sd_find(q->rec); if (!t || t->idx) return 1;
    const u32 n = q->tri * 3u; if (!n || n > 65280u || q->stride > 255u) { t->idx = SD_NEVER; SDN(SDN_REFUSED, 1); return 1; }
    if ((!s_sd_nfree && s_sd_nent >= s_sd_max) || !ls_room(&s_sd_l)) return 2;
    const u32 i = s_sd_nfree ? s_sd_free[s_sd_nfree - 1u] : s_sd_nent; SdEnt* const e = &g_sd_ent[i]; memset(e, 0, sizeof *e); e->dead = 1;   /* until it is complete */
    e->rec = q->rec; e->voff = q->voff; e->ix = q->ix & 0x7FFFFFFFu; e->ixdma = 16u | q->ix >> 31; e->n = n; e->fmt = sd_fmt(q->type, q->n, q->stride, q->vlay);
    const int bare = q->rec & 1u;                            /* offline: a mesh without a record */
    if (!bare) { if (!sd_ea_ok(q->rec, 32)) return 1; e->mesh = sd_be(vm_base + q->rec + 4) & ~15u; e->matrix = sd_be(vm_base + q->rec + 8); e->place = sd_be(vm_base + q->rec + 12);
        if (!sd_ea_ok(e->mesh, 112) || !sd_ea_ok(e->matrix, 48) || !sd_ea_ok(e->place, 64)) return 1; }
    const u32 iea = sd_index_ea(q->ix); if (!sd_ea_ok(iea, n * 2u)) return 1;
    u32 mn = 0xFFFFu, mx = 0; { const u8* const s = vm_base + iea; for (u32 k = 0; k < n; k++) { const u32 v = (u32)s[2 * k] << 8 | s[2 * k + 1]; if (v < mn) mn = v; if (v > mx) mx = v; } }
    if (mx < mn) return 1;
    e->first = mn; e->span = mx - mn + 1u;
    if (s_sd_nfree) s_sd_nfree--; else s_sd_nent++; sd_source(i, e, 1);                         /* flag first, then read: a write from here on leaves its mark */
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (!bare) { const u8* const m = vm_base + e->mesh;
        if (3u * ((u32)m[4] << 8 | m[5]) != n || sd_be(m + 0x50) != q->ix || sd_be(m + 0x38 + 8u * q->q7) + q->q13 != q->voff) { SDN(SDN_REFUSED, 1); if (++s_sd_kills[t - g_sd_slot] >= 2) t->idx = SD_NEVER; sd_drop(i); return 1; }
        const unsigned c = sd_fp_job(); sd_place_entry(m, vm_base + e->matrix, vm_base + e->place, e->m); sd_fp_back(c); }
    e->hash = sd_source(i, e, 0);
    const VLay* const l = &s_vl[q->vlay]; const u32 vb = e->span * l->stride, ib = (n * 2u + 3u) & ~3u;
    if (vb + ib + 64u > SD_UP_BYTES / 2u) { t->idx = SD_NEVER; SDN(SDN_REFUSED, 1); sd_drop(i); return 1; }
    /* the mesh: another record may have brought the same one */
    u64 key; { SdWalk w = { 0x5D22ull + e->fmt, i, 0 }; sd_run(&w, iea, n * 2u); sd_verts(&w, e->voff, mn * q->stride, (e->span - 1u) * q->stride + sd_esize(e->fmt)); key = w.h | 1u; }
    SdMesh* ms = NULL; for (u32 h = (u32)(key >> 40) & (SD_MESHES - 1u), k = 0; k < 64; k++, h = (h + 1u) & (SD_MESHES - 1u)) {
        const u64 q = s_sd_mesh[h].key; if (q == key) { ms = &s_sd_mesh[h]; break; } if ((q == 0 || q == 2) && !ms) ms = &s_sd_mesh[h]; if (!q) break; }
    if (!ms) { sd_drop(i); return 1; }
    if (ms->key != key) {
        const u32 up = (s_sd_upn + 15u) & ~15u; if (up + vb + ib + 32u > SD_UP_BYTES) { sd_drop(i); return 0; }
        const u32 va = ar_alloc(&s_sd_v, vb, l->stride); if (va == ~0u) { sd_drop(i); return 2; }
        const u32 ia = ar_alloc(&s_sd_i, ib, 4); if (ia == ~0u) { ar_free(&s_sd_v, va, vb); sd_drop(i); return 2; }
        u8* const u = s_sd_upp[s_rf_parity] + up;
        VFAttr f[16]; memset(f, 0, sizeof f); f[0].mode = 1; f[0].type = q->type; f[0].n = q->n; f[0].local = !(q->voff >> 31); f[0].off0 = q->voff & 0x7FFFFFFFu; f[0].stride = q->stride; f[0].def[3] = 1.0f; f[0].cpage = 0xFFFFFFFFu;
        vfc_range(f, l, NULL, mn, e->span, u);
        const u32 uo = (up + vb + 15u) & ~15u; u16* const o = (u16*)(void*)(s_sd_upp[s_rf_parity] + uo); const u8* const s = vm_base + iea;
        for (u32 k = 0; k < n; k++) o[k] = (u16)(((u32)s[2 * k] << 8 | s[2 * k + 1]) - mn);
        ID3D12GraphicsCommandList* const c = s_d3d.cmd_list;
        c->lpVtbl->CopyBufferRegion(c, s_sd_v.b.r, va, s_sd_up[s_rf_parity], up, vb); c->lpVtbl->CopyBufferRegion(c, s_sd_i.b.r, ia, s_sd_up[s_rf_parity], uo, ib);
        s_sd_upn = uo + ib; s_sd_ncopy++; ms->key = key; ms->refs = 0; ms->va = va; ms->vb = vb; ms->ia = ia; ms->ib = ib; ms->vbase = va / l->stride; ms->ifirst = ia >> 1; SDN(SDN_BYTES, vb + ib);
    }
    ms->refs++; s_sd_msh[i] = (u32)(ms - s_sd_mesh) + 1u; e->vbase = ms->vbase; e->ifirst = ms->ifirst; e->dead = 0;
    g_sd_blk[i] = (u8)((n + 255u) / 256u > 255u ? 255u : (n + 255u) / 256u); s_sd_born[i] = g_sd_tick; t->tri = q->tri; t->q7 = q->q7; t->q13 = q->q13;
    __atomic_store_n(&t->idx, i, __ATOMIC_RELEASE); SDN(SDN_NEW, 1);
    return 1;
}
/* the checks: something changed and no page says so. A file read marks what it wrote when it is through, a moment after the bytes
 * are there: looked at again after 6 frames. Still there and still different = a write nobody marked */
typedef struct { struct { u32 i, id, at; } q[512]; u32 h, t; } Suspects;
static void sus_add(Suspects* s, u32 i, u32 id) { if (s->h - s->t < 512u) { const u32 k = s->h++ & 511u; s->q[k].i = i; s->q[k].id = id; s->q[k].at = g_sd_tick; } }
static u32 sus_due(Suspects* s, u32* id) { if (s->h == s->t || g_sd_tick - s->q[s->t & 511u].at < 6u) return 0; const u32 k = s->t++ & 511u; *id = s->q[k].id; return s->q[k].i; }
/* why: were its lines still flagged (2), who holds the page, when was the page last stamped, is the entry still linked there */
static void sus_say(const char* who, const LinkSet* L, u32 ent, const u32* a, int n, u32 born)
{
    extern unsigned char g_v243a_stflag[]; fprintf(stderr, "%s   born %u, now %u, generation %u:", who, born, g_sd_tick, tww_gen());
    for (int i = 0; i < n; i++) { const u32 k = a[i] >> 12; int on = 0; for (u32 x = L->head[k]; x; x = L->link[x].next) on |= L->link[x].ent == ent;
        fprintf(stderr, " %08X flag %u refs %u stamp %u %s;", a[i], g_v243a_stflag[a[i] >> 7], s_tww_ref ? s_tww_ref[k] : 0u, s_tww_ref ? s_tww_pg[k] : 0u, on ? "linked" : "NOT linked"); }
    fputc(10, stderr);
}
volatile int g_sd_trace;
__attribute__((cold, noinline)) void sd_trace(const char* fmt, ...)
{
    static FILE* f; static SRWLOCK lk = SRWLOCK_INIT; va_list a;
    AcquireSRWLockExclusive(&lk);
    if (!f) { const char* n = getenv("SD_TRACE"); f = n && *n ? fopen(n, "w") : NULL; if (!f) g_sd_trace = 0; }
    if (f) { va_start(a, fmt); vfprintf(f, fmt, a); va_end(a); fflush(f); }
    ReleaseSRWLockExclusive(&lk);
}
static int sd_stamped(const SdEnt* e)                         /* does one of its blocks carry a stamp of this frame? */
{
    if (!s_tww_ref || !e->mesh) return 0;
    const u32 lim = tww_gen() - 1u, a[7] = { e->rec, e->mesh, e->mesh + 111u, e->matrix, e->matrix + 47u, e->place, e->place + 63u };
    _mm_pause(); __atomic_thread_fence(__ATOMIC_SEQ_CST);
    for (int i = 0; i < 7; i++) if (s_tww_pg[a[i] >> 12] >= lim) return 1;
    return 0;
}
static void sd_kill(u32 i)
{
    SdEnt* const e = &g_sd_ent[i]; if (e->dead) return;
    sd_drop(i); SDN(SDN_KILL, 1);
    if (__builtin_expect(g_sd_trace, 0)) sd_trace("K %u %08X %u born %u\n", g_sd_tick, e->rec, i, s_sd_born[i]);
    SdSlot* const t = sd_find(e->rec); if (!t || t->idx != i) return;
    u8* const k = &s_sd_kills[t - g_sd_slot]; if (g_sd_tick - s_sd_born[i] < 600u) ++*k; else *k = 0;
    t->asked = 0; t->idx = *k >= 2 ? SD_NEVER : 0;            /* it moves after all: the normal way (one frame late, once) */
}
static void sd_empty(const char* why)                        /* everything out: first stop making lists, then wait until none is on its way */
{
    if (s_sd_state != 1) return;
    fprintf(stderr, "[SHADOW_LISTS] starting over: %s (%u entries, %u MB vertices, %u MB indices)%c", why, s_sd_nent - 1u - s_sd_nfree, (u32)(s_sd_v.used >> 20), (u32)(s_sd_i.used >> 20), 10);
    s_sd_state = 12; g_sd_on = 0;
}
static __attribute__((noinline)) void sd_frame(void)
{
    if (!s_sd_state) return;
    if (s_sd_state < 0) { s_sd_state = sd_init(); if (s_sd_state < 1) return; }
    const unsigned long long t0 = hz_tsc();
    g_sd_tick++;
    if (s_sd_state > 1 && --s_sd_state == 1) {
        AcquireSRWLockExclusive(&s_sd_lk); s_sd_nreq = 0; ReleaseSRWLockExclusive(&s_sd_lk);
        ls_clear(&s_sd_l); ar_reset(&s_sd_v); ar_reset(&s_sd_i); memset(s_sd_msh, 0, SD_ENTS * 4u); s_sd_nfree = s_sd_dqh = s_sd_dqt = 0;
        memset(g_sd_slot, 0, sizeof g_sd_slot); memset(s_sd_mesh, 0, SD_MESHES * sizeof(SdMesh)); memset(s_sd_kills, 0, sizeof s_sd_kills);
        s_sd_nent = 1; s_sd_mapgen = g_gcm_map_gen;
    }
    if (s_sd_state != 1) return;
    if (s_sd_mapgen != g_gcm_map_gen) { sd_empty("the memory map changed"); return; }
    /* pages written since the last look (one frame of slack, as the textures) */
    if (s_tww_ref) { const u32 lim = tww_gen() - 1u;
        for (u32 k = 0; k < s_sd_l.npg; k++) if (s_tww_pg[s_sd_l.pgs[k]] >= lim) {
            for (u32 x = s_sd_l.head[s_sd_l.pgs[k]]; x; x = s_sd_l.link[x].next) { const u32 i = s_sd_l.link[x].ent; const SdEnt* const e = &g_sd_ent[i]; if (e->dead || !e->hash) continue;
                if (sd_source(i, e, 0) == e->hash) SDN(SDN_SAME, 1); else sd_kill(i); } } }
    /* new ones, at most ~0.4 ms of them */
    static SdReq loc[256]; u32 got = 0; int full = 0; s_sd_upn = 0; const u32 v0 = s_sd_ncopy; sd_reap();
    AcquireSRWLockExclusive(&s_sd_lk);
    got = s_sd_nreq < 256u ? s_sd_nreq : 256u; memcpy(loc, s_sd_req + (s_sd_nreq - got), got * sizeof(SdReq)); s_sd_nreq -= got;
    ReleaseSRWLockExclusive(&s_sd_lk);
    u32 k = 0; static double tick_us = 3000.0; static u64 c0; static LARGE_INTEGER q0;
    if (!c0) { c0 = t0; QueryPerformanceCounter(&q0); } else if (g_sd_tick == 100u) { LARGE_INTEGER q1, f; QueryPerformanceCounter(&q1); QueryPerformanceFrequency(&f); tick_us = (double)(hz_tsc() - c0) / ((double)(q1.QuadPart - q0.QuadPart) * 1e6 / (double)f.QuadPart); }
    for (; k < got; k++) { const int r = sd_enter(&loc[k]); if (r == 2) { full = 1; break; } if (!r) break; if (!(k & 7u) && (double)(hz_tsc() - t0) > 400.0 * tick_us && !s_sd_from_draws) { k++; break; } }
    if (k < got && !full) { AcquireSRWLockExclusive(&s_sd_lk); for (; k < got && s_sd_nreq < SD_NREQ; k++) s_sd_req[s_sd_nreq++] = loc[k]; ReleaseSRWLockExclusive(&s_sd_lk); }
    if (s_sd_ncopy != v0) {                                   /* copies made: back from the state the copy put them in */
        D3D12_RESOURCE_BARRIER b[2]; memset(b, 0, sizeof b);
        for (int i = 0; i < 2; i++) { b[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b[i].Transition.pResource = i ? s_sd_i.b.r : s_sd_v.b.r; b[i].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b[i].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST; b[i].Transition.StateAfter = i ? D3D12_RESOURCE_STATE_INDEX_BUFFER : D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER; }
        cl_barrier(__LINE__, 2, b);
    }
    if (full) { static u32 told; if (g_sd_tick - told > 3000u || !told) { told = g_sd_tick; fprintf(stderr, "[SHADOW_LISTS] full (%u entries, %u MB): new ones are drawn the normal way until others go%c", s_sd_nent - 1u - s_sd_nfree, (u32)(s_sd_v.used >> 20), 10); } }
    static u16 seen[SD_SLOTS];
    for (u32 q = 0; q < 512; q++) {                          /* every slot once in 1024 frames */
        const u32 h = (g_sd_tick * 512u + q) & (SD_SLOTS - 1u); SdSlot* const t = &g_sd_slot[h]; if (!t->rec) continue;
        if (t->idx == SD_NEVER) { s_sd_kills[h] = 1; t->asked = 0; t->idx = 0; }                       /* given up on: another try, the address may hold something else by then */
        else if (!t->idx && t->rec != SD_TOMB && t->asked == seen[h]) { s_sd_kills[h] = 0; t->asked = 0; t->tri = 0; __atomic_store_n(&t->rec, SD_TOMB, __ATOMIC_SEQ_CST); }   /* nobody asked since: given back */
        seen[h] = t->asked;
        if (t->rec == SD_TOMB) for (u32 g = h; !g_sd_slot[(g + 1u) & (SD_SLOTS - 1u)].rec; g = (g - 1u) & (SD_SLOTS - 1u)) { uint32_t z = SD_TOMB; if (!__atomic_compare_exchange_n(&g_sd_slot[g].rec, &z, 0, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) break; } }
    if (s_sd_check > 0) { static u32 at = 1; static Suspects sus;                 /* SD_CHECK=n: n entries a frame hashed again, written or not */
        for (int c = 0; c < s_sd_check && s_sd_nent > 1; c++) { if (++at >= s_sd_nent) at = 1; const SdEnt* const e = &g_sd_ent[at]; if (e->dead || !e->hash) continue;
            SDN(SDN_CHK, 1);
            if (sd_source(at, e, 0) != e->hash) { if (sd_stamped(e)) { SDN(SDN_LATE, 1); sd_kill(at); continue; }   /* written since the scan above, on another thread */
                sus_add(&sus, at, s_sd_born[at]); } }
        for (u32 id, i; (i = sus_due(&sus, &id)) != 0; ) { const SdEnt* const e = &g_sd_ent[i];
            if (e->dead || !e->hash || s_sd_born[i] != id || sd_source(i, e, 0) == e->hash) { SDN(SDN_LATE, 1); continue; }
            SDN(SDN_CHKBAD, 1); static int w = 0; if (w++ < 20) fprintf(stderr, "[SHADOW_LISTS] CHECK: entry %u (record %08X) changed without a sign%c", i, e->rec, 10), sus_say("[SHADOW_LISTS]", &s_sd_l, i, (const u32[]){ e->rec, e->mesh, e->matrix, e->place }, 4, s_sd_born[i]); sd_kill(i); } }
    g_sd_on = !s_sd_from_draws && !(s_sd_ab && g_lab_on && (g_lab_arm & 1));
    SDN(SDN_TSC, hz_tsc() - t0);
    if (g_sd_tick % s_sd_rep == 0) { LONG64 v[13]; for (int i = 0; i < 13; i++) v[i] = InterlockedExchange64(&s_sdn[i], 0);
        fprintf(stderr, "[SHADOW_LISTS] %u frames: %.0f lists with %.0f draws a frame, %.1f draws the old way; %.1f hints, %.2f new entries (%.1f KB) a frame, %lld refused; %lld ended by a write, %lld written but the same; %u entries on %u pages, %u + %u MB; %.3f ms a frame; checked %lld, bad %lld (%lld just written)%c",
            s_sd_rep, v[SDN_LISTS] / (double)s_sd_rep, v[SDN_DRAWS] / (double)s_sd_rep, v[SDN_OLD] / (double)s_sd_rep, v[SDN_HINTS] / (double)s_sd_rep, v[SDN_NEW] / (double)s_sd_rep, v[SDN_BYTES] / (double)s_sd_rep / 1024.0, v[SDN_REFUSED], v[SDN_KILL], v[SDN_SAME], s_sd_nent - 1u - s_sd_nfree, s_sd_l.npg, (u32)(s_sd_v.used >> 20), (u32)(s_sd_i.used >> 20), v[SDN_TSC] / tick_us / (s_sd_rep * 1e3), v[SDN_CHK], v[SDN_CHKBAD], v[SDN_LATE], 10); }
}
static __attribute__((noinline)) void sd_exec(const D3D12DrawRecord* dr)
{
    ID3D12GraphicsCommandList* const c = s_d3d.cmd_list; const int par = s_rf_parity;
    const D3D12_VERTEX_BUFFER_VIEW v[2] = { { s_sd_v.b.r->lpVtbl->GetGPUVirtualAddress(s_sd_v.b.r), (UINT)s_sd_v.b.max, s_vl[dr->vlay].stride }, { s_sd_mat[par]->lpVtbl->GetGPUVirtualAddress(s_sd_mat[par]), s_sd_ring[par] * 64u, 64 } };
    const D3D12_INDEX_BUFFER_VIEW ib = { s_sd_i.b.r->lpVtbl->GetGPUVirtualAddress(s_sd_i.b.r), (UINT)s_sd_i.b.max, DXGI_FORMAT_R16_UINT };
    c->lpVtbl->IASetVertexBuffers(c, 0, 2, v); c->lpVtbl->IASetIndexBuffer(c, &ib);
    c->lpVtbl->ExecuteIndirect(c, s_sd_sig, dr->sd_n, s_sd_arg[par], (u64)dr->sd_first * 20u, NULL, 0);
}
void rsx_sd_count_old(u32 n) { SDN(SDN_OLD, n); }
/* walker: this parity is recorded next, the GPU is done with it. More than 70 % used lately: room for twice as many */
static void sd_parity(int par)
{
    static u32 peak; static ID3D12Resource* old[3][2]; const u32 u = (u32)s_sd_used[par]; s_sd_used[par] = 0; if (u > peak) peak = u;
    for (int i = 0; i < 2; i++) if (old[par][i]) { old[par][i]->lpVtbl->Release(old[par][i]); old[par][i] = NULL; }
    if (s_sd_state < 1 || !s_sd_ring[par] || peak * 10u <= s_sd_ring[par] * 7u || s_sd_ring[par] >= (1u << 20) || !grow_on()) return;
    const u32 n = s_sd_ring[par] * 2u; float* m; u32* a; ID3D12Resource *r = sd_buffer((u64)n * 64u, 1, (void**)&m), *q = r ? sd_buffer((u64)n * 20u, 1, (void**)&a) : NULL;
    if (!q) { if (r) r->lpVtbl->Release(r); return; }
    old[par][0] = s_sd_mat[par]; old[par][1] = s_sd_arg[par]; s_sd_mat[par] = r; s_sd_arg[par] = q; s_sd_matp[par] = m; s_sd_argp[par] = a; s_sd_ring[par] = n;
    fprintf(stderr, "[GROW] shadow lists: room for %u draws in a frame%c", n, 10);
}
