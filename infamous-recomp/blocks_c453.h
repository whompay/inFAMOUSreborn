/* Included by spu_recomp_mg.c only (put in by tools/blocks_c453.py). The traffic job keeps two tables with one place per traffic block at the start of its state (r80): +0 ... +3F = the block's data (filled at
 * CE70), +50 ... +8F = its first connection (filled at C8D8). 16 places each, and no check for more; behind them are the pointers to the job's other lists (+40 ... +4F) and its list of cars (+90 ...).
 * A city block has up to three traffic blocks. With the original 8 city blocks in detail there are never more than 16 of them around Cole; with Detailed City Blocks 12 or 16 there are (18 in the middle of
 * the Warren, once it has power). Block 17 is then read from the connection list: junk, a traffic light with no green time = HALT at 72C8 = the whole game waits for ever (issue 13).
 * Here blocks 17 and up have places of their own; the first 16 are untouched. C453_BLOCKS=0: as the game does it. C453_FROM=<n>: from block n on in places of their own (a test: 0 must give the same as 16). */
#include <stdio.h>
#include <stdlib.h>
#define C453_MAX 128   /* the game's own search for blocks ends at 128 */
static SPU_THREAD_LOCAL struct { const uint8_t* ls; uint32_t n, p[C453_MAX], row[C453_MAX]; } s_c453;
static volatile int32_t s_c453_from = -1;
static uint32_t c453_from(void)
{
    int32_t f = s_c453_from; if (__builtin_expect(f >= 0, 1)) return (uint32_t)f;
    const char* e = getenv("C453_BLOCKS"); const char* t = getenv("C453_FROM"); f = e && *e == '0' ? 0x7FFFFFFF : t ? atoi(t) : 16; if (f < 0) f = 16; s_c453_from = f; return (uint32_t)f;
}
/* start of the list: n blocks, their data from LS address d on */
static void c453_begin(spu_context* ctx, int32_t n, uint32_t d)
{
    static volatile int32_t most = 8; s_c453.ls = ctx->ls; s_c453.n = 0;
    if (n > (int32_t)c453_from()) memset(s_c453.row, 0, sizeof s_c453.row);
    if (n > most) { most = n; if (n > 12) fprintf(stderr, "[C453] %d traffic blocks in one traffic job (the game has places for 16)%s, data from %05X\n", n, n > 16 ? c453_from() <= 16 ? ", the rest kept apart" : ", TOO MANY" : "", d); }
}
/* block i's data are at LS address p; 0 = kept here, no write into the game's table */
static int c453_put(spu_context* ctx, uint32_t i, uint32_t p) { (void)ctx; if (i < c453_from() || i >= C453_MAX) return 1; s_c453.p[i] = p; s_c453.n = i + 1; return 0; }
static u128 c453_get(spu_context* ctx, uint32_t i, u128 v) { if (__builtin_expect(i >= c453_from(), 0) && i < s_c453.n && s_c453.ls == ctx->ls) return spu_ila(s_c453.p[i]); return v; }
/* a connection of block i is at LS address p: only the first one counts */
static int c453_row_put(spu_context* ctx, uint32_t i, uint32_t p) { if (i < c453_from() || i >= C453_MAX || s_c453.ls != ctx->ls) return 1; if (!s_c453.row[i]) s_c453.row[i] = p; return 0; }
static u128 c453_row(spu_context* ctx, uint32_t i, u128 v) { if (__builtin_expect(i >= c453_from(), 0) && i < C453_MAX && s_c453.ls == ctx->ls) return spu_ila(s_c453.row[i]); return v; }
