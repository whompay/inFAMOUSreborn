/* ps3_statdraw.h -- local, inFamous: shadow draws of scenery that never moves, handed on as one number each.
 *
 * A draw record of the loaded area (main memory below SD_AREA_END) keeps its mesh, matrix and placement for as long as
 * the area is loaded. The first time w6's command writer (jobmod e8de) meets such a record in a depth-only job it puts a
 * hint in front of the draw's normal commands. The walker adds what the registers say (addresses, vertex format) and the
 * render thread makes an entry: the placed matrix, and the mesh copied into GPU memory once. From then on the writer
 * puts only the entry's number into a list; the walker multiplies each matrix with the light's and the render thread
 * draws the list with one call. The game's own culling still decides what is drawn, in the same order.
 *
 * In the command stream both are data of method 0x100 (NO_OPERATION), not incrementing:
 *   hint: SD_HINT, record address, Q byte 7 << 8 | Q byte 13, triangles, stream address, index address
 *   list: SD_LIST | n, 16 words projection, 4 words eye, n numbers (bit 31: pulled towards the viewer, z += w * 0.0015)
 * Entries never change; what a later write to guest memory touches gets a new one (rsx_statdraw.h).
 * SHADOW_LISTS=0 turns it off. */
#ifndef PS3_STATDRAW_H
#define PS3_STATDRAW_H
#include <stdint.h>
#include <string.h>
#include <immintrin.h>
#ifdef __cplusplus
extern "C" {
#endif
#define SD_AREA_END 0x49D00000u
/* the loaded area, or a city block in our own memory (main_blocks.h: from 0x70000000, 128 MB at most) */
#define SD_IN_AREA(a) ((uint32_t)(a) < SD_AREA_END || (uint32_t)(a) - 0x70000000u < 0x08000000u)
#define SD_LIST 0x5D0A0000u
#define SD_HINT 0x5D0B0000u
#define SD_HINT_WORDS 6u
#define SD_HEAD_WORDS 21u
#define SD_LIST_MAX 1024u
#define SD_PULL 0x80000000u
#define SD_SLOTS 524288u         /* power of two; sd_home */
#define SD_ENTS 262144u          /* alive at the same time; a full turn on a roof at 3x distances with 16 blocks: ~45,000. Dead ones are used again */
#define SD_TOMB 1u               /* a slot given back: lookups go on past it, new records may take it */
typedef struct { volatile uint32_t rec, idx; uint32_t tri; uint8_t q7, q13; uint16_t asked; } SdSlot;   /* idx: the entry, 0 = none (asked: when a hint went out), SD_NEVER */
#define SD_NEVER 0xFFFFFFFFu
typedef struct {
    __attribute__((aligned(64))) float m[16];   /* the record's matrix by rows; the last row before the eye is taken off */
    uint32_t voff, ix, ixdma, n;                /* registers of the normal draw */
    uint32_t vbase, ifirst, fmt, rec;           /* place in the mesh buffers (vertices, indices), vertex format */
    uint64_t hash; uint32_t mesh, matrix, place, span, first, dead;
} SdEnt;
extern SdSlot g_sd_slot[SD_SLOTS];
extern SdEnt g_sd_ent[SD_ENTS];
extern uint8_t g_sd_blk[SD_ENTS];               /* index runs (of 256) the normal draw takes: room to keep free */
extern volatile int g_sd_on;                    /* the writer makes lists */
extern volatile int g_sd_trace;                 /* SD_TRACE=<file>, tests: what differs and what goes, with the frame */
void sd_trace(const char* fmt, ...);
extern volatile uint32_t g_sd_tick;             /* render frames, for asking again */
static inline uint32_t sd_home(uint32_t rec) { return (rec >> 4) * 2654435761u >> 13; }
static inline SdSlot* sd_find(uint32_t rec)     /* the record's slot or NULL */
{
    for (uint32_t h = sd_home(rec), k = 0; k < 64; k++, h = (h + 1) & (SD_SLOTS - 1u)) {
        const uint32_t r = g_sd_slot[h].rec;
        if (r == rec) return &g_sd_slot[h];
        if (!r) return 0;
    }
    return 0;
}
/* is a hint due for this record? Then nobody else sends one for the next two seconds or so */
static inline int sd_ask(uint32_t rec, SdSlot* s)
{
    const uint16_t now = (uint16_t)(g_sd_tick | 1u);
    if (!s) {
        uint32_t tomb = ~0u, z;
        for (uint32_t h = sd_home(rec), k = 0; k < 64; k++, h = (h + 1) & (SD_SLOTS - 1u)) {
            const uint32_t r = g_sd_slot[h].rec;
            if (r == rec) { s = &g_sd_slot[h]; break; }
            if (r == SD_TOMB) { if (tomb == ~0u) tomb = h; continue; }
            if (r) continue;
            if (tomb != ~0u) break;
            z = 0; if (__atomic_compare_exchange_n(&g_sd_slot[h].rec, &z, rec, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) || z == rec) { s = &g_sd_slot[h]; break; }
        }
        z = SD_TOMB; if (!s && tomb != ~0u && (__atomic_compare_exchange_n(&g_sd_slot[tomb].rec, &z, rec, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) || z == rec)) s = &g_sd_slot[tomb];
    }
    if (!s || s->idx) return 0;
    if (s->asked && (uint16_t)(now - s->asked) < 200u) return 0;
    s->asked = now;
    return 1;
}
/* ---- the matrix maths of the writer's item loop and 0xB2C8, split where the eye comes in; same operations, same bits ---- */
#define SD_INL static inline __attribute__((always_inline))
SD_INL __m128 sd_q(const void* p)               /* four big-endian floats, Inf / NaN patterns -> largest finite */
{
    const __m128i x = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12));
    return _mm_castsi128_ps(_mm_min_epi32(_mm_min_epu32(x, _mm_set1_epi32((int)0xFF7FFFFFu)), _mm_set1_epi32(0x7F7FFFFF)));
}
SD_INL __m128 sd_fin(__m128 v)                  /* as if written to memory and read again */
{
    return _mm_castsi128_ps(_mm_min_epi32(_mm_min_epu32(_mm_castps_si128(v), _mm_set1_epi32((int)0xFF7FFFFFu)), _mm_set1_epi32(0x7F7FFFFF)));
}
#define SD_SP(v, i) _mm_shuffle_ps(v, v, (i) * 0x55)
SD_INL __m128 sd_mix3(const __m128* c, __m128 v) { return _mm_fmadd_ps(c[2], SD_SP(v, 2), _mm_fmadd_ps(c[1], SD_SP(v, 1), _mm_mul_ps(c[0], SD_SP(v, 0)))); }
SD_INL __m128 sd_mix4(const __m128* c, __m128 v) { return _mm_fmadd_ps(c[3], SD_SP(v, 3), sd_mix3(c, v)); }
/* matrix: 48 bytes (3 x 4), place: 64 bytes, mesh: the mesh block (its offset vector at +0x28) */
SD_INL void sd_place(const uint8_t* mesh, const uint8_t* matrix, const uint8_t* place, float* m)
{
    __m128 c[4] = { sd_q(matrix), sd_q(matrix + 16), sd_q(matrix + 32), _mm_setr_ps(0, 0, 0, 1) }, v[4], o[4];
    _MM_TRANSPOSE4_PS(c[0], c[1], c[2], c[3]);
    for (int k = 0; k < 4; k++) v[k] = sd_q(place + k * 16);
    for (int k = 0; k < 4; k++) o[k] = sd_mix3(v, c[k]);
    const __m128 p = sd_q(mesh + 0x28);
    const __m128 at = _mm_fmadd_ps(o[2], SD_SP(p, 2), _mm_fmadd_ps(o[1], SD_SP(p, 1), _mm_mul_ps(o[0], SD_SP(p, 0))));
    for (int k = 0; k < 3; k++) _mm_storeu_ps(m + 4 * k, o[k]);
    _mm_storeu_ps(m + 12, _mm_add_ps(_mm_add_ps(o[3], v[3]), at));
}
typedef struct { __m128 p[4], eye; } SdView;
SD_INL void sd_view(SdView* v, const uint8_t* w)   /* the 20 words of a list's head */
{
    for (int i = 0; i < 4; i++) v->p[i] = sd_q(w + 16 * i);
    v->eye = sd_q(w + 64);
}
/* the four constants of the normal draw (host order) */
SD_INL void sd_mvp(const SdView* v, const float* m, int pull, __m128* o)
{
    const __m128 zero = _mm_setzero_ps(), one = _mm_set1_ps(1.0f);
    for (int i = 0; i < 3; i++) o[i] = sd_mix4(v->p, _mm_blend_ps(sd_fin(_mm_loadu_ps(m + 4 * i)), zero, 8));
    o[3] = sd_mix4(v->p, _mm_blend_ps(sd_fin(_mm_sub_ps(_mm_loadu_ps(m + 12), v->eye)), one, 8));
    if (pull) {
        const __m128 b[4] = { _mm_setr_ps(1, 0, 0, 0), _mm_setr_ps(0, 1, 0, 0), _mm_setr_ps(0, 0, 1, 0), _mm_setr_ps(0, 0, 0x1.89374Ap-10f, 1) };
        for (int i = 0; i < 4; i++) o[i] = sd_mix4(b, o[i]);
    }
}
/* ---- the normal picture (PIC_LISTS=0 off) ----
 * There nearly every draw has textures of its own, so the material commands stay and only the draw itself becomes a number:
 * the job leaves out fetching the object's three blocks, the matrices and the vertex and index commands; the walker leaves out
 * reading the indices and hashing the vertices, the mesh lies in GPU memory.
 *   list: PD_LIST | n, a head as long as its flags say (pd_head: registers to set, Q bytes 0..19, what the constants need of the view),
 *         n items: number, the record's first word, its words 5..7; in depth-only jobs just the number (bit 31: pulled)
 *   hint: PD_HINT, key, signature, triangles, 5 words Q bytes 0..19; behind the draw it is about */
#define PD_LIST 0x5D0D0000u
#define PD_HINT 0x5D0E0000u
#define PD_HINT_WORDS 9u
#define PD_HEAD_WORDS 48u        /* at most, the first word included */
#define PD_HEAD_MIN 15u
#define PD_ITEM_WORDS 5u
#define PD_LIST_MAX 96u
#define PD_SLOTS 524288u         /* pd_home */
#define PD_ENTS 262144u
/* byte offsets behind the first word */
enum { PDH_REG = 0, PDH_FLAGS = 18, PDH_Q = 20, PDH_EYE = 40, PDH_VAR = 56 };   /* registers: 9 half words, 0xFFFF = none */
enum { PDR_WORLD, PDR_MVP, PDR_INV, PDR_EYE, PDR_LIGHT, PDR_SET, PDR_TINT, PDR_B2, PDR_B1, PDR_N };
static const uint8_t k_pd_rows[PDR_N] = { 4, 4, 3, 1, 3, 1, 3, 1, 1 };
enum { PDF_ONE = 1, PDF_PROJ = 2, PDF_LIGHT = 4, PDF_EYE2 = 8 };   /* items of one word; behind the eye: projection 64 bytes, three lights 48 + scale 4, eye 16 */
typedef struct { const uint8_t *base, *proj, *light, *eye2, *items; uint32_t flags, words, item; } PdHead;   /* words: with the first; item: words of one */
static inline uint32_t pd_head_words(uint32_t f) { return PD_HEAD_MIN + ((f & PDF_PROJ) ? 16u : 0u) + ((f & PDF_LIGHT) ? 13u : 0u) + ((f & PDF_EYE2) ? 4u : 0u); }
static inline void pd_head(PdHead* h, const uint8_t* p)
{
    const uint8_t* q = p + PDH_VAR; const uint32_t f = (uint32_t)p[PDH_FLAGS] << 8 | p[PDH_FLAGS + 1];
    h->base = p; h->flags = f; h->proj = h->light = h->eye2 = 0; h->item = (f & PDF_ONE) ? 1u : PD_ITEM_WORDS; h->words = pd_head_words(f);
    if (f & PDF_PROJ) { h->proj = q; q += 64; }
    if (f & PDF_LIGHT) { h->light = q; q += 52; }
    if (f & PDF_EYE2) { h->eye2 = q; q += 16; }
    h->items = q;
}
typedef struct { volatile uint32_t key, idx; uint32_t tri, sig; uint16_t asked; uint8_t kills, pad; } PdSlot;
typedef struct {
    __attribute__((aligned(64))) float m[16];   /* as SdEnt */
    float raw[12], k[4];                        /* inverse of the 3 x 3 part before the division, one over the determinant */
    uint64_t plan, hash; uint32_t n, vbase, ifirst, span, key, dead;
    uint32_t ix, ixdma, voff[3], mesh_id, next, mesh, matrix, place;
} PdEnt;
extern PdSlot g_pd_slot[PD_SLOTS]; extern PdEnt g_pd_ent[PD_ENTS]; extern uint8_t g_pd_blk[PD_ENTS]; extern volatile int g_pd_on;
/* from the draw job's code (pd.h): the constants of one item -- registers, rows each, values one after the other; returns the blocks */
extern uint32_t (*volatile g_pd_rows)(const PdHead* head, const PdEnt* e, const uint8_t* item, uint16_t* reg, uint16_t* rows, float (*out)[4]);
extern void (*volatile g_pd_fix)(PdEnt* e);     /* raw, k from m */
static inline uint32_t pd_home(uint32_t key) { return (key * 2654435761u) >> 13; }
static inline PdSlot* pd_find(uint32_t key, int add)
{
    uint32_t tomb = ~0u, z;
    for (uint32_t h = pd_home(key), k = 0; k < 64; k++, h = (h + 1) & (PD_SLOTS - 1u)) {
        const uint32_t r = g_pd_slot[h].key;
        if (r == key) return &g_pd_slot[h];
        if (r == SD_TOMB) { if (tomb == ~0u) tomb = h; continue; }
        if (!r) { if (!add) return 0;
            if (tomb != ~0u) break;
            z = 0; if (__atomic_compare_exchange_n(&g_pd_slot[h].key, &z, key, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) || z == key) return &g_pd_slot[h]; }
    }
    z = SD_TOMB; if (add && tomb != ~0u && (__atomic_compare_exchange_n(&g_pd_slot[tomb].key, &z, key, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) || z == key)) return &g_pd_slot[tomb];
    return 0;
}

/* The jobs round towards zero and take denormals as zero (spu_channels.c); the walker and the render thread do not. The maths
 * above gives the job's bits only between these two, in a function that is not inlined. */
static inline unsigned sd_fp_job(void) { const unsigned c = _mm_getcsr(); _mm_setcsr((c & ~0x6000u) | 0x6000u | 0x8000u | 0x0040u); return c; }
static inline void sd_fp_back(unsigned c) { _mm_setcsr((_mm_getcsr() & 0x3Fu) | (c & ~0x3Fu)); }
#ifdef __cplusplus
}
#endif
#endif
