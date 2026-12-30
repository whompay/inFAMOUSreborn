/* local: the item loop of w6's command writer once more (items.h says what it does and which registers it takes).
 *
 * New here: the block transfers are made right in the loop instead of through the SPU's transfer registers, main memory
 * is prefetched one to three items ahead (a fifth of the loop's time was cache misses on these copies), and the draw
 * writers are called as plain functions. While a job is recorded, replayed or checked, or any transfer diagnostic is
 * on, everything goes the old way. */
#pragma once
#include "items.h"
#include "draw2.h"
#include "spu_jobrec.h"
#include "sd.h"

/* every condition under which spu_dmalane_cmd would copy and do nothing else, for the buffers of this loop.
 * 1 = copy here, 3 = prefetch too (off=nat_soon_e8de: not). The [DMASTAT] counts (PS3_TELEM) miss what is copied here. */
static int s_e8_soon_off = -1;
static __attribute__((noinline)) int e8_dma_ok(const spu_context* ctx, uint32_t R)
{
    if ((SPU_JOBREC_HERE() || g_spu_async_task_tls) && !g_spu_jobrec_mem) return 0;
    if (g_spu_dma_lane <= 0 || g_spu_wrch_fast_pub <= 0 || g_ab_mask || g_spu_rtslow_pct || g_ftl_line + 1u > 1u || g_barrier_sync_watch ||
        g_spu_pmprof > 0 || g_spu_llrec_on || g_spu_dma_lane_stat || g_occ_live > 0 || !g_spu_ovl_small_skip || !vm_base) return 0;
    if (!ctx->mfc_tagc || ctx->mfc_tagc_owner != (const void*)ctx || ctx->list_stall_mask || (ctx->event_mask & 1u)) return 0;
    for (int k = 0; k < 4; k++) if (ctx->resident_code[k].image_id) {   /* code the copies would overwrite */
        const uint32_t a = ctx->resident_code[k].lsa, e = a + ctx->resident_code[k].size;
        if ((a < 0x128B0 && e > 0x127D0) || (a < R + 23488 && e > R + 21760)) return 0;
    }
    if (__builtin_expect(s_e8_soon_off < 0, 0)) s_e8_soon_off = spu_native_offmask("nat_soon_e8de");
    return SPU_NATIVE_OFF_NOW(s_e8_soon_off) ? 1 : 3;
}
D4_INL void e8_copy(uint8_t* d, const uint8_t* s, uint32_t n)   /* n: a multiple of 16 */
{
    uint32_t i = 0;
    for (; i + 32 <= n; i += 32) _mm256_storeu_si256((__m256i*)(d + i), _mm256_loadu_si256((const __m256i*)(s + i)));
    if (n & 16) _mm_storeu_si128((__m128i*)(d + i), _mm_loadu_si128((const __m128i*)(s + i)));
}
D4_INL int e8_mapped(uint32_t ea) { return g_vm_page_bitmap[ea >> 19] >> (ea >> 16 & 7) & 1; }
D4_INL void e8_get2(spu_context* ctx, const int chk, const int fast, uint32_t tag, uint32_t lsa, uint32_t ea, uint32_t size)
{
    if (__builtin_expect(fast && (ea & 15) == 0 && size - 1u < 511u && (size & 15) == 0 && ea < 0xC0000000u && e8_mapped(ea) && e8_mapped(ea + size - 1), 1)) {
        e8_copy(ctx->ls + lsa, vm_base + ea, size);
        ctx->mfc_lsa = lsa; ctx->mfc_eal = ea; ctx->mfc_size = size; ctx->mfc_tag = tag & 31;   /* as the commands would leave them */
        *ctx->mfc_tagc |= 1u << (tag & 31);
        return;
    }
    e8_get(ctx, chk, tag, lsa, ea, size);
}
D4_INL void e8_wait2(spu_context* ctx, const int chk, const int fast, uint32_t tag)
{
    if (chk) return;
    const uint32_t bit = 1u << (tag & 31);
    if (__builtin_expect(fast && (*ctx->mfc_tagc & bit), 1)) { ctx->mfc_tag_mask = bit; ctx->mfc_tag_status = bit; return; }
    e8_wait(ctx, tag);
}
D4_INL void e8_soon(uint32_t ea, uint32_t size)   /* a prefetch of a bad address does nothing */
{
    const uintptr_t a = (uintptr_t)(vm_base + ea), e = a + size - 1;
    for (uintptr_t x = a & ~(uintptr_t)63; x <= e; x += 64) _mm_prefetch((const char*)x, _MM_HINT_T0);
}
/* may the loop call the natives itself: only when the hook in the lifted function would do just that */
static int s_e8_direct_off = -1;
static int e8_direct_ok(void)
{
    if (__builtin_expect(s_e8_direct_off < 0, 0))
        s_e8_direct_off = spu_native_offmask("nat_hand2_e8de_9838") | spu_native_offmask("nat_hand2_e8de_B2C8") | spu_native_offmask("nat_hand_e8de_5348") | spu_native_offmask("nat_hand_e8de_8140");
    return spu_native_mode() == 1 && !s_spu_probe && !s_spu_nat_busy && !SPU_NATIVE_OFF_NOW(s_e8_direct_off);
}
#define E8_DRAW(direct, NAT, LIFTED, PC, RET, VSP, ARGS) do {                                                                \
        if (__builtin_expect(direct, 1)) { ctx->gpr[0] = spu_link(RET); ctx->gpr[1] = (VSP); ctx->host_depth++; NAT(ctx); ctx->host_depth--; } \
        else e8_call(ctx, LIFTED, PC, RET, VSP, ARGS); } while (0)

/* what the material sets anew for each of its draws (0x63D8, a small interpreter); when there is any: G + 1128 */
static __attribute__((noinline)) void e8_item_more(spu_context* ctx, u128 vG, u128 vO, uint32_t D, u128 vT, u128 vR, u128 vB, u128 vsp)
{
    uint8_t* const spu_rc_ls = ctx->ls;
    const u128 q = spu_ls_read128(ctx, D);
    ctx->gpr[3] = spu_ai(vG, 768); ctx->gpr[4] = vO; ctx->gpr[5] = spu_rotqbyi(q, 14); ctx->gpr[6] = spu_andi(spu_rotqbyi(q, 4), 15);
    ctx->gpr[7] = vT; ctx->gpr[8] = vG; ctx->gpr[9] = spu_a(vR, spu_il(21696)); ctx->gpr[10] = vB;
    e8_call(ctx, jobmod_e8de8458194f_eDF40_rc_spu_func_000063D8, 0x63D8, 0xFFA8, vsp, 8);
}
static uint32_t nat_hand2_e8de_loop(spu_context* ctx, int step)
{
    if (E8_PREV2()) return nat_hand_e8de_loop(ctx, step);
    if (!SPU_LOOP_ENTRY_OK(ctx)) return 0xFBA8;
    const u128 vsp = ctx->gpr[1], vG = ctx->gpr[84], vR = ctx->gpr[87], v101 = ctx->gpr[101], vB = ctx->gpr[102], v105 = ctx->gpr[105];
    const uint32_t sp = vsp._u32[0], G = vG._u32[0], R = vR._u32[0];
    uint32_t cur = ctx->gpr[83]._u32[0], next = ctx->gpr[90]._u32[0], list = ctx->gpr[91]._u32[0];
    uint32_t rec = ctx->gpr[86]._u32[0] >> 5, rec1 = ctx->gpr[88]._u32[0];          /* this item's record buffer, the next one's */
    uint32_t obj = ctx->gpr[89]._u32[0], obj1 = ctx->gpr[94]._u32[0], tile = ctx->gpr[93]._u32[0], tile1 = ctx->gpr[92]._u32[0];
    const uint32_t n = ctx->gpr[95]._u32[0]; uint32_t i = ctx->gpr[96]._u32[0];
    if (__builtin_expect(((sp | G | R) & 15) != 0 || ((cur | next | list) & 3) != 0 || (sp | G | R | cur | next | list) > 0x3FFFF ||
                         (rec | rec1 | tile | tile1) > 1 || (obj | obj1) > 3 || R > 0x3A000 || !e8_hand(), 0)) return nat_e8de_loop(ctx, step);
    s_spu_loop_abi = 1;
    u128 v99 = ctx->gpr[99], v100 = ctx->gpr[100];   /* the object last written, and its address in main memory */
    const __m128 row3 = d4_finq(_mm_loadu_si128((const __m128i*)&ctx->gpr[103]));   /* 0 0 0 1 */
    if (!s_h8_ready) h8_init();
    const int fast = !step && e8_dma_ok(ctx, R), direct = !step && e8_direct_ok();
    if (fast) ctx->int_enable = 1;
    uint32_t pc;
    e8_sd sd; e8_sd_start(&sd, ctx->ls, G, step, fast, direct);   /* shadow draws as lists (sd.h) */
    const int more = (int32_t)d4_r32(ctx->ls + G + 1128) > 0;
    e8_pd pd; e8_pd_start(&pd, ctx->ls, G, step, fast, direct);   /* the other draws of unmoving objects as numbers (pd.h) */
    for (;;) {
        uint8_t* ls = ctx->ls; uint8_t* const spu_rc_ls = ls;
        uint32_t tag = d4_r32(ls + sp + 432 + 4 * rec);
        e8_wait2(ctx, step, fast, tag);
        const uint32_t D = R + 21760 + 32 * rec;
        if (fast) PS3_LAB_POINT();   /* LIVE_AB: the transfers below leave it out */
        if (ls[G + 776] == 0 || d4_r32(ls + D) << 24 >> 29 == d4_r32(ls + G + 1412)) {
            const uint32_t O = R + 21888 + 512 * obj, T = R + 23424 + 32 * tile;
            const u128 vD = e8_v(D), vO = e8_v(O), vT = e8_v(T);
            const uint32_t place = d4_r32(ls + cur + 4);
            uint32_t ent = sd.on && !(ls[D] & 24) ? e8_sd_entry(&sd, place) : 0;
            if (__builtin_expect(s_sd_test > 0, 0)) ent = 0;
            if (!ent && !pd.on) {   /* pd: only once the material is known, below */
            e8_get2(ctx, step, fast, tag, 0x12840, d4_r32(ls + D + 4) & ~15u, 112);
            e8_get2(ctx, step, fast, tag, 0x12810, d4_r32(ls + D + 8), 48);
            e8_get2(ctx, step, fast, tag, 0x127D0, d4_r32(ls + D + 12), 64);
            }
            uint32_t fresh = 0;
            if (d4_r32(ls + cur) != v100._u32[0]) {
                ctx->gpr[3] = vG; ctx->gpr[4] = vO; ctx->gpr[5] = v99; ctx->gpr[6] = vB;
                E8_DRAW(direct, nat_hand_e8de_5348, jobmod_e8de8458194f_eDF40_rc_spu_func_00005348, 0x5348, 0xFECC, vsp, 4);
                ctx->gpr[3] = spu_ai(vG, 780); ctx->gpr[4] = vG; ctx->gpr[5] = vO; ctx->gpr[6] = v99; ctx->gpr[7] = vB;
                E8_DRAW(direct, nat_hand_e8de_8140, jobmod_e8de8458194f_eDF40_rc_spu_func_00008140, 0x8140, 0xFEF8, vsp, 5);
                ls = ctx->ls;
                fresh = (ctx->gpr[3]._u32[0] & 255) != 0;
                if (ls[G + 776] == 0) { v100 = e8_v(d4_r32(ls + cur)); v99 = vO; }
                if (sd.on) e8_sd_regs(&sd, ls, G);
                if (pd.on) e8_pd_regs(&pd, ls, G);
            }
            uint32_t pen = 0, ask = 0;
            if (pd.on) {
                const int may = pd.q_ok && !(sd.on && sd.q_ok) && SD_IN_AREA(place) && !(ls[D] & 24), seen = !((ls[D] & 64) || ls[T]), spot = __builtin_expect(s_sd_test == 1 || s_sd_test == 2, 0) && may;
                pen = may ? e8_pd_entry(&pd, place) : 0;
                if (!ent && (!pen || spot || s_sd_test == 3)) {
                    e8_get2(ctx, step, fast, tag, 0x12840, d4_r32(ls + D + 4) & ~15u, 112);
                    e8_get2(ctx, step, fast, tag, 0x12810, d4_r32(ls + D + 8), 48);
                    e8_get2(ctx, step, fast, tag, 0x127D0, d4_r32(ls + D + 12), 64);
                }
                if (spot) { sd_test_pd_enter(ls, &pd, place); pen = e8_pd_entry(&pd, place); }   /* offline: entries on the spot */
                if (pen && !(s_sd_test & 1 && s_sd_test > 0)) {
                    if (more) { e8_item_more(ctx, vG, vO, D, vT, vR, vB, vsp); ls = ctx->ls; }
                    if (seen) e8_pd_put(ctx, &pd, vsp, vB, G, D, R, v101._u32[0], pen);
                    sd.end = 0; if (seen) sd.last = 0;
                    goto drawn;
                }
                ask = may && seen && !pen; pd.last = 0;
            }
            if (sd.on) {
                if (d4_r32(ls + vB._u32[0] + 8) != sd.end) sd.end = 0;   /* the material wrote something: the list is closed */
                const int may = sd.q_ok && SD_IN_AREA(place) && !(ls[D] & 24), seen = !((ls[D] & 64) || ls[T]);
                const uint32_t had = ent;
                if (__builtin_expect(s_sd_test > 0 && s_sd_test != 3, 0) && may) { sd_test_enter(ls, &sd, place); s_sdt_items++; }
                ent = may ? e8_sd_entry(&sd, place) : 0;
                if (ent && !(s_sd_test & 1 && s_sd_test > 0)) {
                    if (seen) e8_sd_put(ctx, &sd, vsp, vB, G, D, v101._u32[0], ent, sd_find(place)->tri);
                    goto drawn;
                }
                if (had) {   /* another vertex program came with the object, or the entry just went: the normal way after all */
                    e8_get2(ctx, step, fast, tag, 0x12840, d4_r32(ls + D + 4) & ~15u, 112);
                    e8_get2(ctx, step, fast, tag, 0x12810, d4_r32(ls + D + 8), 48);
                    e8_get2(ctx, step, fast, tag, 0x127D0, d4_r32(ls + D + 12), 64);
                }
                if (may && seen && !ent) { e8_sd_hint(ctx, &sd, vsp, vB, place, d4_r16(ls + 0x12844)); ls = ctx->ls; }
                sd.end = 0; if (seen) sd.last = 0;
            }
            if (more) e8_item_more(ctx, vG, vO, D, vT, vR, vB, vsp);
            e8_wait2(ctx, step, fast, tag);
            ls = ctx->ls;
            const uint32_t before = d4_r32(ls + vB._u32[0] + 8), bend = d4_r32(ls + vB._u32[0] + 4);
            {   /* the object's 3 x 4 matrix (rows) after the view's, moved to the eye */
                __m128 c[4] = { e8_fq(ls + 0x12810), e8_fq(ls + 0x12820), e8_fq(ls + 0x12830), row3 }, v[4], o[4];
                _MM_TRANSPOSE4_PS(c[0], c[1], c[2], c[3]);
                for (int k = 0; k < 4; k++) v[k] = e8_fq(ls + 0x127D0 + k * 16);
                for (int k = 0; k < 4; k++) o[k] = e8_mix3(v, c[k]);
                const __m128 p = d4_finq(d4_rq(ls + 0x12868));
                const __m128 at = _mm_fmadd_ps(o[2], e8_sp(p, 2), _mm_fmadd_ps(o[1], e8_sp(p, 1), _mm_mul_ps(o[0], e8_sp(p, 0))));
                const __m128 w = _mm_sub_ps(_mm_add_ps(_mm_add_ps(o[3], v[3]), at), e8_fq(ls + G + 0xB0));
                uint8_t* m = ls + sp + 0x240;
                for (int k = 0; k < 3; k++) d4_wq(m + k * 16, _mm_castps_si128(o[k]));
                d4_wq(m + 48, _mm_castps_si128(e8_xyz(w, 1.0f)));
            }
            ctx->gpr[3] = vG; ctx->gpr[4] = spu_ai(spu_ai(vsp, 32), 544); ctx->gpr[5] = spu_ila(0x12840); ctx->gpr[6] = vD; ctx->gpr[7] = vT;
            ctx->gpr[8] = vB; ctx->gpr[9] = vR;
            if (ls[G + 772] != 0) {
                ctx->gpr[10] = v105; ctx->gpr[11] = v101;
                E8_DRAW(direct, nat_hand2_e8de_B2C8, jobmod_e8de8458194f_eDF40_rc_spu_func_0000B2C8, 0xB2C8, 0x1034C, vsp, 8);
                if (__builtin_expect(s_sd_test > 0 && (s_sd_test & 1), 0) && ent && !sd_test_flushed(ctx->ls, vB._u32[0], before, bend) && !((ctx->ls[D] & 64) || ctx->ls[T])) sd_test_draw(ctx->ls, G, D, before, d4_r32(ctx->ls + vB._u32[0] + 8), ent);
            } else if (ls[G + 773] == 0) {
                ctx->gpr[10] = v105; ctx->gpr[11] = v101;
                E8_DRAW(direct, nat_hand2_e8de_9838, jobmod_e8de8458194f_eDF40_rc_spu_func_00009838, 0x9838, 0x10314, vsp, 8);
            } else {
                ctx->gpr[10] = e8_v(fresh); ctx->gpr[11] = v105; ctx->gpr[12] = v101;
                e8_call(ctx, jobmod_e8de8458194f_eDF40_rc_spu_func_0000C2F8, 0xC2F8, 0x101B4, vsp, 8);
            }
            if (__builtin_expect(ask | pen, 0)) {
                if (pen) { if (!sd_test_flushed(ctx->ls, vB._u32[0], before, bend) && !((ctx->ls[D] & 64) || ctx->ls[T])) sd_test_pd_draw(ctx->ls, G, D, before, d4_r32(ctx->ls + vB._u32[0] + 8), pen, &pd); }
                else e8_pd_hint(ctx, &pd, vsp, vB, place, d4_r16(ctx->ls + 0x12844));
            }
            drawn: ls = ctx->ls;
        }
        ctx->steps += 8;
        /* the next item */
        cur = next; list += 12; obj = obj1; tile = tile1;
        if (i == n) { next = rec1; i = 0xFFFFFFFFu; pc = 0x101DC; break; }
        i++;
        rec = rec1; rec1 = 1 - rec; next = list;
        if ((int32_t)n > (int32_t)i) {   /* start on the one after */
            tag = d4_r32(ls + sp + 432 + 4 * rec1);
            e8_get2(ctx, step, fast, tag, R + 21760 + 32 * rec1, d4_r32(ls + list + 4), 32);
            if (fast & 2) {   /* its three blocks are needed one item from now, the records after it two and three */
                const uint8_t* d = ls + R + 21760 + 32 * rec1;
                if (!(sd.on && e8_sd_entry(&sd, d4_r32(ls + list + 4))) && !(pd.on && e8_pd_soon(&pd, d4_r32(ls + list + 4)))) { e8_soon(d4_r32(d + 4) & ~15u, 112); e8_soon(d4_r32(d + 8), 48); e8_soon(d4_r32(d + 12), 64); }
                for (uint32_t k = 1; k <= 2 && (int32_t)n > (int32_t)(i + k); k++) {
                    const uint8_t* it = ls + ((list + 12 * k) & SPU_LS_MASK);
                    e8_soon(d4_r32(it + 4), 32);
                    if (sd.on) _mm_prefetch((const char*)&g_sd_slot[sd_home(d4_r32(it + 4))], _MM_HINT_T0);
                    if (pd.on) _mm_prefetch((const char*)&g_pd_slot[pd_home(d4_r32(it + 4) | pd.var)], _MM_HINT_T0);
                    if (memcmp(it, it - 12, 4)) e8_soon(d4_r32(it), (d4_r32(ls + G + 1124) + 15) & 0x1F0u);
                    if (memcmp(it + 8, it - 4, 4)) e8_soon(d4_r32(it + 8), 32);
                }
            }
            if (d4_r32(ls + list) != d4_r32(ls + cur)) {
                obj1 = (obj + 1) % 3;
                e8_get2(ctx, step, fast, tag, R + 21888 + 512 * obj1, d4_r32(ls + list), (d4_r32(ls + G + 1124) + 15) & ~15u);
            }
            if (d4_r32(ls + list + 8) != d4_r32(ls + cur + 8)) {
                tile1 = 1 - tile;
                e8_get2(ctx, step, fast, tag, R + 23424 + 32 * tile1, d4_r32(ls + list + 8), 32);
            }
        }
        if (step || SPU_LOOP_HOP_STOP(ctx)) { pc = 0xFBA8; break; }
    }
    ctx->gpr[1] = vsp;
    ctx->gpr[83] = e8_v(cur); ctx->gpr[90] = e8_v(next); ctx->gpr[91] = e8_v(list);
    ctx->gpr[85] = e8_v(rec << 2); ctx->gpr[86] = e8_v(rec << 5); ctx->gpr[88] = e8_v(rec1);
    ctx->gpr[89] = e8_v(obj); ctx->gpr[94] = e8_v(obj1); ctx->gpr[93] = e8_v(tile); ctx->gpr[92] = e8_v(tile1);
    ctx->gpr[96] = e8_v(i); ctx->gpr[99] = v99; ctx->gpr[100] = v100;
    return pc;
}
