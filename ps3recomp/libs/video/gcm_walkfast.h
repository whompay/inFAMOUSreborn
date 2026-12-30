/* local relay "walk": the chunk path of cellGcmSys.c written by hand (included after cp_decode).
 *
 *  wf_take   = cp_scan + cp_record in ONE pass over the chunk's words. A constant upload (more than half of all words) is only
 *              noted; at the end the notes are read from the last to the first and a lane that is already known is not read
 *              again, so the walker never touches the many uploads later ones overwrite. A chunk it cannot take leaves the
 *              tracker as it was (first touches keep the old value).
 *  wf_decode = cp_decode with its own handling of the packets chunks are made of (begin/end, index draws, vertex offsets, texture
 *              units, constants); the rest goes to rsx_process_method. A texture unit re-sent with the same words is not bound
 *              again. Draws go to the back end's rsx_drawfast.h through g_wf_ops.
 * Old code: LIVE_AB opt bit 32768, or WALK_FAST=0. Offline comparison: WALK_FUZZ (gcm_walkrec.h). */
typedef struct {
    int* (*chunk)(const rsx_state* st);                          /* chunk starts; returns the flag to clear when other state changes */
    void (*begin)(rsx_state* st, u32 touched);                   /* BEGIN: dirty units are bound; touched = units with any word sent */
    void (*draw)(rsx_state* st, u32 first, u32 count);           /* one index run (count may exceed 256) */
    void (*end)(void);
    int (*list)(rsx_state* st, const u8* p, u32 n);              /* shadow list (ps3_statdraw.h): view + n numbers; 0 = not taken */
    void (*hint)(rsx_state* st, const u8* p);
    int (*plist)(rsx_state* st, const u8* p, u32 n);             /* the same for the normal picture (rsx_picdraw.h) */
    void (*phint)(rsx_state* st, const u8* p);
} WfOps;
#include "ps3emu/ps3_statdraw.h"
WfOps g_wf_ops;
extern void rsx_cp_spill(void);
extern void rsx_sd_expand(rsx_state* st, const unsigned char* p, u32 n);
extern void rsx_pd_expand(rsx_state* st, const unsigned char* p, u32 n);
volatile u32 g_gcm_map_gen;                                      /* counts changes of the IO table */
extern int rsx_walk_fast(void);

enum { WF_BAD = 1, WF_BE = 2, WF_DRAW = 4, WF_IA = 8, WF_IMM = 16, WF_TC = 32, WF_SD = 64 };
enum { WO_GEN = 0, WO_BE, WO_DIA, WO_VOFF, WO_TEX, WO_TEX3, WO_IXA, WO_IXD, WO_SD };
static u8 s_wf_cls[CP_NREG + 1], s_wf_op[CP_NREG + 1]; static u16 s_wf_next[CP_NREG + 1]; static int s_wf_init;
#define WF_NPEND 32768u
typedef struct { u32 lane, n; const u8* p; } WfPend;
static WfPend s_wf_pend[WF_NPEND]; static u32 s_wf_np;
static u32 s_wf_old[CP_NIDX];
#define WF_SIDE (1u << 18)
static u8 s_wf_side[WF_SIDE]; static u32 s_wf_nside;            /* arguments that cross a 1 MB page, copied together */

static void wf_init(void)
{
    for (u32 i = 0; i < CP_NREG; i++) {
        const u32 m = i << 2; u8 c = 0;
        if (m == 0x0050u || (m >= 0x0064u && m <= 0x006Cu) || (m >= 0x0180u && m <= 0x023Cu) || (m >= 0x0280u && m <= 0x028Cu) ||
            (m >= 0x0B80u && m <= 0x0BFCu) || m == 0x1800u || (m >= 0x1D6Cu && m <= 0x1D74u) || m == 0x1D94u || m == 0x1E9Cu) c |= WF_BAD;
        if (m == 0x1808u) c |= WF_BE;
        if (m == 0x1814u || m == 0x1824u) c |= WF_DRAW;
        if (m == 0x1818u) c |= WF_IA;
        if (m >= 0x1880u && m <= 0x1C3Cu) c |= WF_IMM;
        if (m >= 0x1F00u && m != 0x1FC0u && m != 0x1FF4u) c |= WF_TC;
        if (m == 0x0100u) c |= WF_SD;
        s_wf_cls[i] = c;
        s_wf_op[i] = m == 0x1808u ? WO_BE : m == 0x1824u ? WO_DIA : m >= 0x1680u && m <= 0x16BCu ? WO_VOFF :
                     m >= 0x1A00u && m < 0x1C00u ? WO_TEX : m >= 0x1840u && m <= 0x187Cu ? WO_TEX3 :
                     m == NV4097_SET_INDEX_ARRAY_ADDRESS ? WO_IXA : m == NV4097_SET_INDEX_ARRAY_DMA ? WO_IXD : m == 0x0100u ? WO_SD : WO_GEN;
    }
    u32 nx = CP_NREG;
    for (u32 i = CP_NREG; i-- > 0; ) { if (s_wf_cls[i]) nx = i; s_wf_next[i] = (u16)nx; }
    s_wf_next[CP_NREG] = CP_NREG;
    s_wf_init = 1;
}
static __forceinline void wf_rec(u32 idx, u32 v)
{
    if (s_cp_stamp[idx] != s_cp_seg) { s_cp_stamp[idx] = s_cp_seg; s_wf_old[s_cp_nlist] = s_cp_val[idx]; s_cp_list[s_cp_nlist++] = idx; }
    s_cp_val[idx] = v;
}
static void wf_undo(void)
{
    for (u32 k = 0; k < s_cp_nlist; k++) s_cp_val[s_cp_list[k]] = s_wf_old[k];
    s_cp_nlist = 0; s_cp_seg++; s_wf_np = 0;
}
/* shadow lists: is this packet one (its numbers, else 0), and the draws it may become when it has to be written out */
static __attribute__((noinline)) u32 wf_sd_n(const u8* p, u32 count)
{
    if (count <= SD_HEAD_WORDS) return 0;
    const u32 w = gcm_read_be32_direct(p), n = w & 0xFFFFu;
    return (w & 0xFFFF0000u) == SD_LIST && n == count - SD_HEAD_WORDS ? n : 0;
}
static __attribute__((noinline)) u32 wf_pd_n(const u8* p, u32 count)
{
    if (count < PD_HEAD_MIN + 1u) return 0;
    const u32 w = gcm_read_be32_direct(p), n = w & 0xFFFFu; if ((w & 0xFFFF0000u) != PD_LIST || !n) return 0;
    PdHead h; pd_head(&h, p + 4);
    return h.words + h.item * n == count ? n : 0;
}
static u32 s_wf_slack;   /* TIGHT_ROOM: the part of the chunk's bound its lists do not need as lists */
static __attribute__((noinline)) u32 wf_sd_room(const u8* p, u32 count)
{
    const u32 n = wf_sd_n(p, count); u32 r = 0;
    if (!n) { const u32 m = wf_pd_n(p, count); PdHead h; if (m) pd_head(&h, p + 4); for (u32 k = 0; k < m; k++) { const u32 i = gcm_read_be32_direct(h.items + 4u * h.item * k) & ~SD_PULL; if (i < PD_ENTS) r += g_pd_blk[i]; } return r; }
    for (u32 k = 0; k < n; k++) { const u32 i = gcm_read_be32_direct(p + 4u * (SD_HEAD_WORDS + k)) & ~SD_PULL; if (i < SD_ENTS) r += g_sd_blk[i]; }
    return r;
}
static __attribute__((noinline)) void wf_sd(rsx_state* st, const u8* p, u32 count, u32 touched, int* same, u32* nbeg, u32* nvert)
{
    const u32 m = wf_pd_n(p, count), n = m ? m : wf_sd_n(p, count);
    if (!n) { if (count == SD_HINT_WORDS && gcm_read_be32_direct(p) == SD_HINT && g_wf_ops.hint) g_wf_ops.hint(st, p + 4);
        else if (count == PD_HINT_WORDS && gcm_read_be32_direct(p) == PD_HINT && g_wf_ops.phint) g_wf_ops.phint(st, p + 4);
        return; }
    st->primitive_type = RSX_PRIMITIVE_TRIANGLES; st->begin_epoch++; st->imm_count = 0;
    g_wf_ops.begin(st, touched);
    st->surface_dirty = st->viewport_dirty = st->blend_dirty = st->depth_dirty = st->stencil_dirty = 0;
    st->color_mask_dirty = st->alpha_dirty = st->shader_dirty = st->vertex_dirty = st->texture_dirty = 0;
    if (m) { if (g_wf_ops.plist && g_wf_ops.plist(st, p + 4, n)) { *nbeg += n; *nvert += 128u * wf_sd_room(p, count); return; }
        *same = 0; rsx_cp_spill(); rsx_pd_expand(st, p + 4, n); *same = 0; return; }
    if (g_wf_ops.list && g_wf_ops.list(st, p + 4, n)) { *nbeg += n; *nvert += 128u * wf_sd_room(p, count); return; }
    *same = 0; rsx_cp_spill(); rsx_sd_expand(st, p + 4, n); *same = 0;
}
/* needs an empty open segment (after cp_close). -1 = taken: registers are recorded, constants noted (wf_consts); else the CPF_ reason, nothing changed */
static int wf_take(u32 tgt, u32 put, u32* nwords, u32* ndraw)
{
    extern uint8_t* vm_base;
    if (__builtin_expect(!s_wf_init, 0)) wf_init();
    u32 io = tgt, nw = 0, nd = 0, nj = 0, inb = 0, pg = 0xFFFFFFFFu; const u8* pb = NULL; int why;
    s_wf_np = 0; s_wf_nside = 0; s_wf_slack = 0;
#define WF_FAIL(r) do { why = (r); goto fail; } while (0)
    for (;;) {
        if (__builtin_expect((io >> 20) != pg, 0)) {
            const u32 ea = gcm_io2ea(io); if (!ea) WF_FAIL(CPF_UNMAPPED);
            pg = io >> 20; pb = vm_base + (ea & 0xFFF00000u);
        }
        if (__builtin_expect(io == put, 0)) WF_FAIL(CPF_PARK);
        const u8* const h = pb + (io & 0xFFFFFu); const u32 w = gcm_read_be32_direct(h), type = w >> 29;
        if (__builtin_expect(type != 0 && type != 2, 0)) {
            if ((w & 0xFFFFFF00u) == GCM_FLIP_NOTE || (w & 0xFFFF0000u) == 0xFEAD0000u) WF_FAIL(CPF_FLIP);
            if (type == 1) {
                const u32 jt = w & 0x1FFFFFFCu;
                if (jt == io || ++nj > 4096u) WF_FAIL(CPF_PARK);
                if (!gcm_io2ea(jt)) WF_FAIL(CPF_UNMAPPED);
                io = jt; nw++; continue;
            }
            if ((w & 3u) == 2u) WF_FAIL(CPF_CALL);
            nw++; io += 4u; if (nw > (1u << 21)) WF_FAIL(CPF_LONG);
            continue;
        }
        if (w == 0x00020000u) break;
        if (__builtin_expect((w & 3u) == 2u, 0)) WF_FAIL(CPF_CALL);
        const u32 count = (w >> 18) & 0x7FFu, a = (w & 0x1FFCu) >> 2;
        if (__builtin_expect((w >> 13) & 7u, 0)) WF_FAIL(CPF_SUBCH);
        nw += 1u + count;
        if (!count) { if (nw > (1u << 21)) WF_FAIL(CPF_LONG); io += 4u; continue; }
        const u8* p = h + 4;
        if (__builtin_expect((io >> 20) != ((io + 4u * count) >> 20), 0)) {
            if (!gcm_io2ea(io + 4u) || !gcm_io2ea(io + 4u * count)) WF_FAIL(CPF_UNMAPPED);
            if (s_wf_nside + 4u * count > WF_SIDE) WF_FAIL(CPF_LONG);
            u8* const o = s_wf_side + s_wf_nside; s_wf_nside += 4u * count;
            for (u32 i = 0; i < count; i++) memcpy(o + 4u * i, vm_base + gcm_io2ea(io + 4u + 4u * i), 4);
            p = o;
        }
        const u32 b = type == 0 ? a + count - 1u : a;
        if (__builtin_expect(b >= CP_NREG, 0)) WF_FAIL(CPF_METHOD);
        if (s_wf_next[a] > b) {                                         /* plain registers */
            if (type == 0) for (u32 i = 0; i < count; i++) wf_rec(a + i, gcm_read_be32_direct(p + 4u * i));
            else wf_rec(a, gcm_read_be32_direct(p + 4u * (count - 1u)));
        } else if (type == 0 && a >= (0x1F00u >> 2) && b < (0x1F80u >> 2)) {
            const u32 ld = s_cp_val[0x1EFCu >> 2];
            if (ld < RSX_MAX_VERTEX_CONSTANTS) {
                const u32 lane = ld * 4u + (a - (0x1F00u >> 2)); u32 n = count;
                if (lane < RSX_MAX_VERTEX_CONSTANTS * 4u) {
                    if (n > RSX_MAX_VERTEX_CONSTANTS * 4u - lane) n = RSX_MAX_VERTEX_CONSTANTS * 4u - lane;
                    if (s_wf_np == WF_NPEND) WF_FAIL(CPF_LONG);
                    WfPend* const q = &s_wf_pend[s_wf_np++]; q->lane = lane; q->n = n; q->p = p;
                }
            }
        } else if (type == 0 && a == (0x1EFCu >> 2) && b < (0x1F80u >> 2)) {   /* load index + constants */
            const u32 ld = gcm_read_be32_direct(p);
            wf_rec(0x1EFCu >> 2, ld);
            if (ld < RSX_MAX_VERTEX_CONSTANTS && count > 1u) {
                u32 n = count - 1u; const u32 room = (RSX_MAX_VERTEX_CONSTANTS - ld) * 4u; if (n > room) n = room;
                if (s_wf_np == WF_NPEND) WF_FAIL(CPF_LONG);
                WfPend* const q = &s_wf_pend[s_wf_np++]; q->lane = ld * 4u; q->n = n; q->p = p + 4;
            }
        } else {                                                        /* word by word */
            int dr = 0, ia = 0;
            for (u32 i = 0; i < count; i++) {
                const u32 r = type == 0 ? a + i : a, c = s_wf_cls[r], d = gcm_read_be32_direct(p + 4u * i);
                if (c & WF_BAD) WF_FAIL(CPF_METHOD);
                if (c & WF_BE) { inb = d != 0; continue; }
                if (c & WF_DRAW) { dr = 1; continue; }
                if ((c & WF_IMM) && inb) WF_FAIL(CPF_IMM);
                if (c & WF_TC) {
                    const u32 slot = s_cp_val[0x1EFCu >> 2] + ((r - (0x1F00u >> 2)) >> 2);
                    if (slot < RSX_MAX_VERTEX_CONSTANTS) {
                        if (s_wf_np == WF_NPEND) WF_FAIL(CPF_LONG);
                        WfPend* const q = &s_wf_pend[s_wf_np++]; q->lane = slot * 4u + (r & 3u); q->n = 1; q->p = p + 4u * i;
                    }
                    continue;
                }
                if (c & WF_IA) ia = 1;
                if ((c & WF_SD) && type == 2) { const u32 r = wf_sd_room(p, count), m = wf_pd_n(p, count), t = m ? m : 1u; nd += r; if (r > t) s_wf_slack += r - t; break; }
                wf_rec(r, d);
            }
            if (dr) nd += type == 2 ? count : 1u;
            if (ia) nd++;
        }
        if (nw > (1u << 21)) WF_FAIL(CPF_LONG);
        io += 4u + 4u * count;
    }
#undef WF_FAIL
    if (inb) { why = CPF_OPEN; goto fail; }
    *nwords = nw; *ndraw = nd; s_cpst_jumps += nj;
    return -1;
fail:
    wf_undo();
    return why;
}
/* the noted constants, last upload first: every lane is read once */
static void wf_consts(void)
{
    u64 done[RSX_MAX_VERTEX_CONSTANTS * 4u / 64u]; memset(done, 0, sizeof done);
    for (u32 k = s_wf_np; k-- > 0; ) {
        const WfPend* const q = &s_wf_pend[k]; const u32 lo = q->lane, hi = lo + q->n;
        for (u32 x = lo >> 6; x <= (hi - 1u) >> 6; x++) {
            u64 m = ~0ull;
            if (x == lo >> 6) m &= ~0ull << (lo & 63u);
            if (x == (hi - 1u) >> 6) m &= ~0ull >> (63u - ((hi - 1u) & 63u));
            m &= ~done[x]; done[x] |= m;
            for (; m; m &= m - 1u) { const u32 l = x * 64u + (u32)__builtin_ctzll(m); wf_rec(CP_NREG + l, gcm_read_be32_direct(q->p + 4u * (l - lo))); }
        }
    }
    s_wf_np = 0;
}

static __forceinline void wf_tex_word(rsx_state* st, u32 unit, u32 reg, u32 d)
{
    rsx_texture_state* const t = &st->textures[unit]; u32* const f = (u32*)t + reg;
    if (*f != d) { *f = d; t->dirty = 1; st->texture_dirty = 1; }
}
_Static_assert(offsetof(rsx_texture_state, format) == 4 && offsetof(rsx_texture_state, address) == 8 && offsetof(rsx_texture_state, control0) == 12 &&
               offsetof(rsx_texture_state, control1) == 16 && offsetof(rsx_texture_state, filter) == 20 && offsetof(rsx_texture_state, image_rect) == 24 &&
               offsetof(rsx_texture_state, border_color) == 28 && offsetof(rsx_texture_state, control3) == 32, "texture unit registers in method order");
static __forceinline void wf_dirty_consts(rsx_state* st, u32 s0, u32 s1)
{
    if (!st->vertex_constants_dirty) { st->vertex_constants_lo = s0; st->vertex_constants_hi = s1; st->vertex_constants_dirty = 1; }
    else { if (s0 < st->vertex_constants_lo) st->vertex_constants_lo = s0; if (s1 > st->vertex_constants_hi) st->vertex_constants_hi = s1; }
}
/* chunk taken by wf_take */
static void wf_decode(rsx_state* st, u32 tgt)
{
    extern uint8_t* vm_base; extern volatile unsigned g_rsx_frame_draws, g_rsx_frame_verts;
    int* const same = g_wf_ops.chunk(st);
    const int dcoal = gcm_dcoal_active();
    u32 io = tgt, pg = 0xFFFFFFFFu, touched = 0, nbeg = 0, nvert = 0; const u8* pb = NULL; u8 side[4u * 0x800u];
    for (;;) {
        if (__builtin_expect((io >> 20) != pg, 0)) { pg = io >> 20; pb = vm_base + (gcm_io2ea(io) & 0xFFF00000u); }
        const u8* const h = pb + (io & 0xFFFFFu); const u32 w = gcm_read_be32_direct(h), type = w >> 29;
        if (w == 0x00020000u) break;
        if (__builtin_expect(type != 0 && type != 2, 0)) { io = type == 1 ? w & 0x1FFFFFFCu : io + 4u; continue; }
        const u32 count = (w >> 18) & 0x7FFu, a = (w & 0x1FFCu) >> 2;
        const u8* p = h + 4;
        if (__builtin_expect((io >> 20) != ((io + 4u * count) >> 20), 0)) {
            for (u32 i = 0; i < count; i++) memcpy(side + 4u * i, vm_base + gcm_io2ea(io + 4u + 4u * i), 4);
            p = side;
        }
        io += 4u + 4u * count;
        if (type == 0 && a >= (0x1EFCu >> 2) && a + count <= (0x1F80u >> 2)) {   /* constants */
            if (!count) continue;
            u32 i0 = 0, ld = st->transform_constant_load;
            if (a == (0x1EFCu >> 2)) { ld = gcm_read_be32_direct(p); i0 = 1; st->transform_constant_load = ld; }
            u32 n = count - i0; const u32 base = ld * 4u + (a + i0 - (0x1F00u >> 2));
            if (!n || ld >= RSX_MAX_VERTEX_CONSTANTS || base >= RSX_MAX_VERTEX_CONSTANTS * 4u) continue;
            if (n > RSX_MAX_VERTEX_CONSTANTS * 4u - base) n = RSX_MAX_VERTEX_CONSTANTS * 4u - base;
            u32* const dst = (u32*)&st->vertex_constants[0][0] + base; const u8* const sp = p + 4u * i0; u32 k = 0;
#ifdef GCM_TC_VEC_X86
            const __m256i sw = _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
            for (; k + 8u <= n; k += 8u) _mm256_storeu_si256((__m256i*)(dst + k), _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(sp + 4u * k)), sw));
            if (k + 4u <= n) { _mm_storeu_si128((__m128i*)(dst + k), _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(sp + 4u * k)), _mm256_castsi256_si128(sw))); k += 4u; }
#endif
            for (; k < n; k++) dst[k] = gcm_read_be32_direct(sp + 4u * k);
            wf_dirty_consts(st, base >> 2, (base + n - 1u) >> 2);
            continue;
        }
        for (u32 i = 0; i < count; i++) {
            const u32 r = type == 0 ? a + i : a, d = gcm_read_be32_direct(p + 4u * i);
            switch (s_wf_op[r]) {
            case WO_BE:
                if (d) {
                    st->primitive_type = d; st->in_begin_end = 1; st->begin_epoch++; st->imm_count = 0; nbeg++;
                    g_wf_ops.begin(st, touched); touched = 0;
                    st->surface_dirty = st->viewport_dirty = st->blend_dirty = st->depth_dirty = st->stencil_dirty = 0;
                    st->color_mask_dirty = st->alpha_dirty = st->shader_dirty = st->vertex_dirty = st->texture_dirty = 0;
                } else if (__builtin_expect(st->imm_count != 0, 0)) { rsx_process_method(st, 0x1808u, 0); *same = 0; }
                else st->in_begin_end = 0;
                break;
            case WO_DIA: {
                const u32 f0 = d & 0xFFFFFFu; u32 last = (d >> 24) + 1u, tot = last;
                if (type == 2 && dcoal && st->primitive_type == RSX_PRIMITIVE_TRIANGLES)
                    while (last == 256u && i + 1u < count) {
                        const u32 d2 = gcm_read_be32_direct(p + 4u * (i + 1u));
                        if ((d2 & 0xFFFFFFu) != f0 + tot) break;
                        last = (d2 >> 24) + 1u; tot += last; i++;
                    }
                nvert += tot;
                g_wf_ops.draw(st, f0, tot);
                break; }
            case WO_VOFF: {
                rsx_vertex_attrib* const v = &st->vertex_attribs[r - (0x1680u >> 2)];
                if ((v->offset ^ d) >> 31) { st->vertex_dirty = 1; *same = 0; }     /* only the location bit is anybody's business before the draw */
                v->offset = d;
                break; }
            case WO_TEX: {
                const u32 q = r - (0x1A00u >> 2), unit = q >> 3;
                touched |= 1u << unit;
#ifdef GCM_TC_VEC_X86
                if (!(q & 7u) && type == 0 && i + 8u <= count) {                      /* a whole unit */
                    const __m256i sw = _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
                    rsx_texture_state* const t = &st->textures[unit];
                    const __m256i n = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(p + 4u * i)), sw), x = _mm256_xor_si256(n, _mm256_loadu_si256((const __m256i*)t));
                    if (!_mm256_testz_si256(x, x)) { _mm256_storeu_si256((__m256i*)t, n); t->dirty = 1; st->texture_dirty = 1; }
                    i += 7u;
                    break;
                }
#endif
                wf_tex_word(st, unit, q & 7u, d);
                break; }
            case WO_TEX3: { const u32 unit = r - (0x1840u >> 2); touched |= 1u << unit; wf_tex_word(st, unit, 8u, d); break; }
            case WO_SD: if (type == 2) { wf_sd(st, p, count, touched, same, &nbeg, &nvert); if (wf_sd_n(p, count) || wf_pd_n(p, count)) touched = 0; i = count; } break;
            case WO_IXA: st->index_array_offset = d; break;
            case WO_IXD: st->index_array_dma = d; break;
            default: *same = 0; rsx_reg_put(st, r, d); break;
            }
        }
    }
    g_wf_ops.end();
    InterlockedExchangeAdd((volatile LONG*)&g_rsx_frame_draws, (LONG)nbeg); InterlockedExchangeAdd((volatile LONG*)&g_rsx_frame_verts, (LONG)nvert);
}
