/* local: WALK_CHECK=<file> with WALK_REPLAY (gcm_walkrec.h): what every draw of every batch comes to -- per record one hash each
 * of its geometry, programs, fixed state, textures, samplers, targets, vertex and fragment constants and uploaded vertices, by
 * content and not by where it was put -- so two builds can be compared draw by draw (_bench/wrcmp.py). */
static FILE* s_wck_f; static u32 s_wck_batch; static char* s_wck_vc; static u32 s_wck_oob;
static u32 wck_h(u32 h, const void* p, size_t n)
{
    const u8* b = (const u8*)p; u64 x = ((u64)h << 32 | (u32)n) ^ 0x9E3779B97F4A7C15ull;
    for (; n >= 8; n -= 8, b += 8) { u64 w; memcpy(&w, b, 8); x = (x ^ w) * 0xFF51AFD7ED558CCDull; x ^= x >> 32; }
    if (n) { u64 w = 0; memcpy(&w, b, n); x = (x ^ w) * 0xFF51AFD7ED558CCDull; x ^= x >> 32; }
    return (u32)(x ^ x >> 29);
}
#define WCK(h, x) ((h) = wck_h((h), &(x), sizeof(x)))
__attribute__((noinline, cold)) static void wck_batch(void)
{
    if (s_wck_on < 0) { const char* e = getenv("WALK_CHECK"); s_wck_on = e && *e && getenv("WALK_REPLAY") ? 1 : 0; if (s_wck_on) s_wck_f = fopen(e, "wb"); }
    if (!s_wck_on || !s_wck_f) return;
    rsx_vtx_sync();
    const int par = s_d3d.vp_parity; const u32* const map = s_recmap_a[par]; const u32 n = s_d3d.draw_count;
    static u32 out[MAX_DRAWS][12];
    if (!s_wck_vc && s_vc_size) s_wck_vc = (char*)calloc(1, s_vc_size + 64);
    for (u32 k = 0; s_wck_vc && k < s_vc_ncp[par]; k++) {    /* the uploads this frame is about to queue, into our own copy of the cache */
        const VcCopy* const c = &s_vc_cp[par][k]; const char* const from = c->chunk == VCW_STAGE_CHUNK ? (const char*)s_vcw_stage_map[par] : (const char*)s_vpc_map[par][c->chunk];
        if (from && (u64)c->dst + c->bytes <= s_vc_size) memcpy(s_wck_vc + c->dst, from + c->src, c->bytes); else s_wck_oob++;
    }
    for (u32 i = 0; i < n; i++) {
        const D3D12DrawRecord* const r = &s_d3d.draws[s_recmap_on ? map[i] : i]; u32* const o = out[i];
        memset(o, 0, sizeof out[0]);
        o[11] = r->is_clear ? 0xC1EA0000u : r->fp_addr ^ (r->textured ? 0x80000000u : 0u);   /* textured: a flag all threads share, depends on timing */
        WCK(o[6], r->rt_off); WCK(o[6], r->rt_mrt); WCK(o[6], r->rt_w); WCK(o[6], r->rt_h); WCK(o[6], r->is_clear);
        if (r->is_clear) { WCK(o[2], r->clr_mask); WCK(o[2], r->clr_depth); WCK(o[2], r->clr_stencil); WCK(o[2], r->cc); continue; }
        WCK(o[6], r->rt_fmt); WCK(o[6], r->vp_x); WCK(o[6], r->vp_y); WCK(o[6], r->vp_w); WCK(o[6], r->vp_h); WCK(o[6], r->zeta_off);
        WCK(o[6], r->zw); WCK(o[6], r->zh); WCK(o[6], r->disp_off);
        const int ix = r->ib_stamp == s_frame_no; const u32 ni = ix ? r->index_count : 0;
        WCK(o[0], r->vertex_count); WCK(o[0], r->topology); WCK(o[0], ni); WCK(o[0], r->vb_stride); WCK(o[0], r->is_vp);
        u32 ibh = 0;
        if (ni) {   /* every index as the vertex it points at (placement in the cache is up to timing) */
            const u32* const ib = (const u32*)(s_ib_map[par] + r->ib_off); const u32 st = r->vb_stride; ibh = wck_h(1, &ni, 4);
            const char* const vb = r->vb_chunk == VC_CHUNK_ID ? s_wck_vc : r->vb_chunk < VP_MAX_CHUNKS && s_vpc_map[par][r->vb_chunk] ? (const char*)s_vpc_map[par][r->vb_chunk] + r->vb_byte_offset : NULL;
            const u64 lim = r->vb_chunk == VC_CHUNK_ID ? s_vc_size : (u64)r->vertex_count * st;
            for (u32 k = 0; k < ni; k++) { const u32 x = ib[k]; if (vb && (u64)(x + 1ull) * st <= lim) ibh = wck_h(ibh, vb + (u64)x * st, st); else { ibh = wck_h(ibh, "bad", 3); s_wck_oob++; } }
        }
        WCK(o[1], r->fp_addr); WCK(o[1], r->fp_exp32); WCK(o[1], r->alpha_ctl); WCK(o[1], r->fp_uh); WCK(o[1], r->fp_meta_valid);
        { static int dv = -1; if (dv < 0) { const char* e = getenv("WCK_DUMP"); dv = e ? atoi(e) : 0; }
          if (dv && s_wck_batch == (u32)dv) fprintf(stderr, "[WCKD] %u fp %X exp %X al %X uh %08X mv %u ch %08X cc %u tm %X uc %d prim %u nv %u ni %u vs %d%c", i, r->fp_addr, (u32)r->fp_exp32, r->alpha_ctl, r->fp_uh, r->fp_meta_valid,
              r->fp_code_hash, r->fp_const_count, r->fp_tex_mask, r->fp_uc != NULL, r->topology, r->vertex_count, ni, r->vs_idx, 10); }
        if (r->fp_meta_valid) { WCK(o[1], r->fp_code_hash); WCK(o[1], r->fp_const_count); WCK(o[1], r->fp_tex_mask); }
        WCK(o[2], r->sref); WCK(o[2], r->zmin); WCK(o[2], r->zmax); WCK(o[2], r->dbmin); WCK(o[2], r->dbmax); WCK(o[2], r->cull);   /* not ct (only logged; stale for draws) */
        WCK(o[2], r->mrtk); WCK(o[2], r->cmask); WCK(o[2], r->blend); WCK(o[2], r->blend_key);   /* not fade_z: FADE only, stale otherwise */
        WCK(o[3], r->tex); WCK(o[3], r->tex_rt); WCK(o[3], r->shkey);
        if (r->samp_tbl >= 0 && r->samp_tbl < s_samp_n) WCK(o[4], s_samp_keys[r->samp_tbl]);
        const VPVSEntry* const ve = r->vs_idx >= 0 && r->vs_idx < s_d3d.vp_vs_n ? &s_d3d.vp_vs[r->vs_idx] : NULL;
        if (ve) WCK(o[5], ve->hash);
        const char* const vc = vcb_cpu(par, r->vcb_slot);
        for (u32 c = 0; c < RSX_MAX_VERTEX_CONSTANTS; c++)
            if (!ve || !ve->cvalid || ve->crel || ((ve->cuse[c >> 5] >> (c & 31u)) & 1u)) o[7] = wck_h(o[7], vc + c * 16u, 16);
        o[8] = wck_h(0, vc + RSX_MAX_VERTEX_CONSTANTS * 16u, 32);
        const char* const fc = fcb_cpu(par, r->fcb_slot);
        const u32 nk = r->fp_meta_valid ? (r->fp_const_count < FP_K_SLOTS ? r->fp_const_count : FP_K_SLOTS) : 0;
        o[9] = wck_h(wck_h(0, fc, 80u + nk * 16u), fc + 1120, 16);
        if (r->vb_chunk != VC_CHUNK_ID && r->vb_chunk < VP_MAX_CHUNKS && s_vpc_map[par][r->vb_chunk])
            o[10] = wck_h(0, s_vpc_map[par][r->vb_chunk] + r->vb_byte_offset, (size_t)r->vertex_count * r->vb_stride);
        WCK(o[10], ibh);
    }
    fprintf(stderr, "[WCK] batch %u: %u draws, %u uploads, %u places out of range%c", s_wck_batch, n, s_vc_ncp[par], s_wck_oob, 10);
    const u32 hd[4] = { 0x4B435257u, s_wck_batch++, n, (u32)s_present_this_frame };
    fwrite(hd, 4, 4, s_wck_f); fwrite(out, sizeof out[0], n, s_wck_f); fflush(s_wck_f);
}
