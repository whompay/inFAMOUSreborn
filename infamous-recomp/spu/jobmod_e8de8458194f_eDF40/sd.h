/* local: the item loop's short way for shadow draws of scenery that never moves (ps3emu/ps3_statdraw.h).
 *
 * An item takes it when the job writes depth only, its record lies in the loaded area and has an entry, and 0xB2C8 would
 * write nothing but the matrix (to constant 256), one vertex stream and the index run: then its number goes into the
 * open list. A list is open while the next item's commands would follow it directly. Everything else about the item,
 * the material's commands and the counters included, stays as it was. */
#pragma once
#include "ps3emu/ps3_statdraw.h"

typedef struct { uint32_t on, end, head, n; uint32_t q_ok, q7, q13, last; } e8_sd;   /* end: put position behind the open list, 0 = none open; last: the number put before */
static int s_sd_alt; static uint32_t s_sd_until; static int s_sd_test = -1;   /* SD_TEST: 1 = compare each list item with the normal draw, 2 = lists; both offline, entries made on the spot. 3 = in the game: as 1 with the real entries; 4 = 3 and lists in turns, 512 frames each; 5 = 3 until frame SD_UNTIL, then lists */
static void sd_test_put(const uint8_t* view, uint32_t v);
static __attribute__((noinline, cold)) void sd_test_init(void) { const char* e = getenv("SD_TEST"); s_sd_test = e ? atoi(e) : 0; if (s_sd_test == 5) { const char* u = getenv("SD_UNTIL"); s_sd_alt = 2; s_sd_until = u ? (uint32_t)atoi(u) : 0; s_sd_test = 0; } if (s_sd_test == 4) { s_sd_alt = 1; s_sd_test = 0; } if (s_sd_test == 1 || s_sd_test == 2) { g_sd_on = 1; const char* p = getenv("PIC_LISTS"); g_pd_on = !(p && *p == '0'); } }

/* the registers this job's draws set (Q): may they go into a list? */
static __attribute__((noinline)) void e8_sd_regs(e8_sd* s, const uint8_t* ls, uint32_t G)
{
    const uint8_t* const q = ls + G + 1152;
    s->q_ok = q[0] == 1 && q[1] == 0 && d4_r32(q + 0x1C) == 0x100 && (int32_t)d4_r32(q + 0x30) < 0;
    s->q7 = q[7]; s->q13 = q[13];
}
static __attribute__((noinline)) void e8_sd_start(e8_sd* s, const uint8_t* ls, uint32_t G, int step, int fast, int direct)
{
    memset(s, 0, sizeof *s);
    if (__builtin_expect(s_sd_test < 0, 0)) sd_test_init();
    if (__builtin_expect(s_sd_alt, 0)) s_sd_test = (s_sd_alt == 2 ? g_sd_tick < s_sd_until : g_sd_tick >> 9 & 1) ? 3 : 0;
    if (!g_sd_on || ((s_sd_test <= 0 || s_sd_test == 3) && (step || !fast || !direct)) || ls[G + 772] == 0 || (int32_t)d4_r32(ls + G + 1128) > 0) return;
    s->on = 1;
    e8_sd_regs(s, ls, G);
}
/* the item's entry, 0 = the normal way. rec: its record's address, D: the record */
D4_INL uint32_t e8_sd_entry(const e8_sd* s, uint32_t rec)
{
    if (!SD_IN_AREA(rec)) return 0;
    const SdSlot* const t = sd_find(rec);
    if (!t) return 0;
    const uint32_t i = __atomic_load_n(&t->idx, __ATOMIC_ACQUIRE);
    return i - 1u < SD_ENTS - 1u && t->q7 == s->q7 && t->q13 == s->q13 ? i : 0;
}
/* ask for an entry: a hint in front of the commands that follow */
static __attribute__((noinline)) void e8_sd_hint(spu_context* ctx, const e8_sd* s, u128 vsp, u128 vB, uint32_t rec, uint32_t tri)
{
    if (!sd_ask(rec, sd_find(rec))) return;
    e8_out out = { ctx, vB, spu_ai(vsp, -352), 400, { 0, 0, vB._u32[0] } };
    e8_load(&out);
    const uint8_t* const d = ctx->ls + 0x12840; const uint32_t voff = s->q13 + d4_r32(d + 56 + 8 * s->q7), ix = d4_r32(d + 0x50);
    uint8_t* const p = e8_open(&out, 4 + 4 * SD_HINT_WORDS, 0xBD98);
    if (p) { e8_w32(p, SD_HINT_WORDS << 18 | 0x40000100u); e8_w32(p + 4, SD_HINT); e8_w32(p + 8, rec); e8_w32(p + 12, s->q7 << 8 | s->q13); e8_w32(p + 16, tri); e8_w32(p + 20, voff); e8_w32(p + 24, ix); }
    e8_sync(&out);
}
static __attribute__((noinline)) uint8_t* e8_sd_open(spu_context* ctx, e8_sd* s, u128 vsp, u128 vB, uint32_t G)   /* a new list with room for one number */
{
    e8_out out = { ctx, vB, spu_ai(vsp, -352), 400, { 0, 0, vB._u32[0] } };
    e8_load(&out);
    s->end = 0;
    uint8_t* const p = e8_open(&out, 4 + 4 * SD_HEAD_WORDS, 0xBD98);
    e8_sync(&out);
    if (!p) return 0;
    const uint8_t* const ls = ctx->ls;
    s->head = (uint32_t)(p - ls); s->n = 0; s->end = out.b.P;
    memcpy(p + 8, ls + G + 112, 64); memcpy(p + 72, ls + G + 0xB0, 16);
    return p;
}
/* May the open list go on? The put position alone does not say so: a buffer that was sent off fills again from its start and
 * can come by the very place where a list ended before. The list's two head words are still there only if it was not sent. */
static __attribute__((noinline, cold)) int e8_list_gone(void)
{
    static volatile long n; const long k = __atomic_add_fetch(&n, 1, __ATOMIC_RELAXED);
    if (k <= 8 || !(k & (k - 1))) fprintf(stderr, "[LISTS] a list ended where the next buffer now stands: new list (%ld so far)%c", k, 10);
    return 0;
}
D4_INL int e8_list_open(const uint8_t* head, uint32_t w0, uint32_t w1) { return __builtin_expect(d4_r32(head) == w0 && d4_r32(head + 4) == w1, 1) || e8_list_gone(); }
/* 0xB2C8 sends no matrix when the draw before had the same one, so the pull of that draw stays */
static __attribute__((noinline)) uint32_t e8_sd_same(uint32_t last, uint32_t v)
{
    return last && !memcmp(g_sd_ent[last & ~SD_PULL].m, g_sd_ent[v & ~SD_PULL].m, 64) ? v ^ SD_PULL : v;
}
/* item with entry i into the list */
D4_INL void e8_sd_put(spu_context* ctx, e8_sd* s, u128 vsp, u128 vB, uint32_t G, uint32_t D, uint32_t C, uint32_t i, uint32_t tri)
{
    uint8_t* ls = ctx->ls; const uint32_t B = vB._u32[0]; uint32_t v = i | ((ls[G + 1152 + 0x17] & ls[D] & 32) ? SD_PULL : 0);
    if ((v ^ s->last) & SD_PULL) v = e8_sd_same(s->last, v);
    s->last = v;
    const uint32_t P = d4_r32(ls + B + 8);
    if (P == s->end && P && !e8_list_open(ls + s->head, (SD_HEAD_WORDS + s->n) << 18 | 0x40000100u, SD_LIST | s->n)) s->end = 0;
    if (__builtin_expect(P != s->end || !P || P + 4 > d4_r32(ls + B + 4) || s->n >= SD_LIST_MAX, 0)) {
        /* room for the number too: a list that does not fit goes through the flush before anything of it is written */
        if (P + 8 + 4 * SD_HEAD_WORDS > d4_r32(ls + B + 4)) {
            e8_out out = { ctx, vB, spu_ai(vsp, -352), 400, { 0, 0, B } };
            e8_load(&out);
            if (!e8_more(&out, 256, 0xBD98)) return;   /* as a draw whose block finds no room */
            e8_sync(&out);
        }
        if (!e8_sd_open(ctx, s, vsp, vB, G)) return;
        ls = ctx->ls;
    }
    e8_w32(ls + s->end, v);
    if (__builtin_expect(s_sd_test == 2, 0)) sd_test_put(ls + s->head + 8, v);
    s->n++; s->end += 4;
    e8_w32(ls + s->head, (SD_HEAD_WORDS + s->n) << 18 | 0x40000100u); e8_w32(ls + s->head + 4, SD_LIST | s->n);
    e8_w32(ls + B + 8, s->end);
    e8_w32(ls + C + 8, d4_r32(ls + C + 8) + 1);
    e8_w32(ls + C + 20, d4_r32(ls + C + 20) + tri);
}
#include "pd.h"
#include "sd_test.h"
