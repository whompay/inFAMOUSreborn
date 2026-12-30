#include "ps3emu/region_addr.h"
/* rsx_gfxset.h (part of rsx_d3d12_backend.c) -- graphics settings that change while the game runs.
 *
 * The settings menu (rsx_ui_overlay.c, render thread) calls rsx_gfxset(key, value). What only one shader constant or one
 * table reads takes effect at once; the rest is noted and done by gfxset_tick(), which render_frame() (FIFO thread) calls
 * right after a finished frame went to the render thread. There no draw of the next frame is recorded yet, so after waiting
 * for the render thread and the GPU nothing refers to the old surfaces, sampler tables or back buffers any more.
 *
 *   DIST_BLUR=game|nohaze|off   the game's distance blur; without the haze it puts around nearer objects; none
 *   SHADOW_DIST=1|1.5|2|3       the border between the middle and the far shadow map (3000 units = 30 m in the game) moves
 *                               out by this factor. The middle map covers what lies inside its border, so its shadows get
 *                               coarser by the same factor: made for SHADOW_RES 2048 and up.
 *   SHADOW_RES=1024|2048|4096   size of the shadow maps (the game: 1024)
 *   BACK_BUFFERS=3|2            picture buffers: 2 = the GPU waits for the screen, a frame longer than one refresh costs two
 *   SHADOWS, TEX_ANISO, TEX_MIPS, RES_SCALE, UPSCALER   as at start-up, now also live
 *
 * RES_SCALE / UPSCALER stay start-up settings while FSR frame generation runs (its swap chain is AMD's). */

#define GS_SAMP   1   /* sampler tables again (anisotropy, mipmaps, the upscaler's LOD bias) */
#define GS_SHADOW 2   /* shadow maps on / off, their size */
#define GS_RES    4   /* render size, upscaler, back buffer size */
#define GS_BUFS   8   /* two or three picture buffers */
#define GS_WAIT_MS 350   /* the size settings: this long after the last change, so walking through a list costs one switch */
static void sd_empty(const char* why); static void pd_empty(const char* why);   /* rsx_statdraw.h, rsx_picdraw.h */
static volatile LONG s_gs_pend = 0;
static volatile ULONGLONG s_gs_res_ms = 0;
static volatile float s_gs_res = 0.0f;       /* RES_SCALE asked for */
static volatile int s_gs_shadows = -1;       /* SHADOWS asked for */
static volatile u32 s_gs_shdim = 1024;       /* SHADOW_RES asked for; s_shd_dim = in use */
static volatile float s_gs_shdist = 1.0f;    /* SHADOW_DIST */
static int s_gs_lit0 = 0;                    /* SHADOW_LIT as started */
static char s_gs_up[32];                     /* UPSCALER and RES_SCALE as last asked for (render thread) */
static volatile u32 s_gs_nbuf = 3;           /* BACK_BUFFERS asked for; s_nbuf = in use */
static float s_gs_rs = 0.0f;

/* The render and output size for a RES_SCALE, with the upscaler's share of it. */
static void res_sizes(float sc)
{
    const u32 width = s_d3d.width, height = s_d3d.height;
    if (!(sc >= 1.0f)) sc = 1.0f;
    if (sc > 3.0f) sc = 3.0f;
    { const char* e = getenv("MAP_RES"); s_map_res = !(e && *e == '0'); }
    s_outw = s_outh = 0; s_out_scale = 1.0f;
    s_res_scale = sc;
    s_bbw = ((u32)((float)width * sc + 0.5f) + 1u) & ~1u;
    s_bbh = ((u32)((float)height * sc + 0.5f) + 1u) & ~1u;
    if (sc <= 1.0f) { s_bbw = width; s_bbh = height; }
    fprintf(stderr, "[RES] v154 internal resolution %ux%u (RES_SCALE %.2f, guest %ux%u)%c", s_bbw, s_bbh, sc, width, height, 10);
#ifdef PS3RECOMP_DLSS
    {   /* DLSS upscaling (DLSS_MODE quality / balanced / performance): the game renders at the mode's share of that
         * size, never below the PS3's own 720p, and DLSS rebuilds the image at the full size */
        float rs = sc * rsx_dlss_render_ratio();
        if (rs < 1.0f) rs = 1.0f;
        if (rs < sc - 0.001f) {
            s_outw = s_bbw; s_outh = s_bbh; s_out_scale = sc;
            s_res_scale = rs;
            s_bbw = ((u32)((float)width * rs + 0.5f) + 1u) & ~1u;
            s_bbh = ((u32)((float)height * rs + 0.5f) + 1u) & ~1u;
            if (rs <= 1.0f) { s_bbw = width; s_bbh = height; }
            fprintf(stderr, "[RES] DLSS upscaling: rendering %ux%u, output %ux%u%c", s_bbw, s_bbh, s_outw, s_outh, 10);
        }
    }
#endif
}
#ifdef PS3RECOMP_DLSS
static void res_no_upscaler(void)   /* upscaling asked for, but it cannot run here: render at the full size after all */
{
    if (!s_outw || rsx_dlss_active()) return;
    s_bbw = s_outw; s_bbh = s_outh; s_res_scale = s_out_scale; s_outw = s_outh = 0;
    fprintf(stderr, "[RES] DLSS unavailable: rendering at the output size %ux%u%c", s_bbw, s_bbh, 10);
}
#endif

/* The depth buffer draws without a depth surface of their own share; at least as large as every target. */
static u32 s_shared_z = 0;
static int shared_depth_make(void)
{
    const u32 dim = BBW > 2048 ? BBW : 2048;
    if (s_d3d.depth_buffer && s_shared_z >= dim) return 0;
    D3D12_HEAP_PROPERTIES hp = {0}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC dd = {0};
    dd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    dd.Width = dim; dd.Height = dim; dd.DepthOrArraySize = 1; dd.MipLevels = 1;
    dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dd.SampleDesc.Count = 1; dd.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    dd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE cv = {0}; cv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; cv.DepthStencil.Depth = 1.0f;
    ID3D12Resource* r = NULL;
    const HRESULT hr = s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device, &hp, D3D12_HEAP_FLAG_NONE, &dd,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv, &IID_ID3D12Resource, (void**)&r);
    if (FAILED(hr) || !r) { fprintf(stderr, "[D3D12] shared depth buffer %ux%u failed (0x%08lX)%c", dim, dim, (unsigned long)hr, 10); return -1; }
    if (s_d3d.depth_buffer) s_d3d.depth_buffer->lpVtbl->Release(s_d3d.depth_buffer);
    s_d3d.depth_buffer = r; s_shared_z = dim;
    D3D12_DEPTH_STENCIL_VIEW_DESC dv = {0};
    dv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    D3D12_CPU_DESCRIPTOR_HANDLE h;
    RSX_D3D12_CPU_HEAP_START(s_d3d.dsv_heap)(s_d3d.dsv_heap, &h);
    s_d3d.device->lpVtbl->CreateDepthStencilView(s_d3d.device, r, &dv, h);
    return 0;
}

/* ---- the game's own numbers ---- */

/* Shadow borders: EBOOT 0x00568338 = {300, 910, 3000} (300 only for a step the game leaves unused), read every frame by
 * func_002579F8, which also fits each map to its border. The blend across a border is a width in DEPTH (0x00789960, 0.001),
 * so it grows with the square of the distance; divided by the factor it stays in proportion. */
static void shadow_dist_tick(void)
{
    static float have = 1.0f; static int st = 0;
    extern uint8_t* vm_base;
    const float k = s_gs_shdist;
    if (k == have || st < 0 || !vm_base) return;
    if (!st) {
        if (lod_f(PGM(0x00568338u)) != 300.0f || lod_f(PGM(0x0056833Cu)) != 910.0f || lod_f(PGM(0x00568340u)) != 3000.0f || lod_f(PGM(0x00789960u)) != 0.001f) {
            if (lod_be(PGM(0x00568338u))) { st = -1; fprintf(stderr, "[SHADOW] border table not found -- SHADOW_DIST has no effect%c", 10); }
            return;   /* not loaded yet */
        }
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(vm_base + PGM(0x00568340u), &mbi, sizeof mbi) || !(mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE))) {
            st = -1; fprintf(stderr, "[SHADOW] border table is read-only (0x%lX) -- SHADOW_DIST has no effect%c", (unsigned long)mbi.Protect, 10); return; }
        st = 1;
    }
    lod_wf(PGM(0x00568340u), 3000.0f * k); lod_wf(PGM(0x00789960u), 0.001f / k); have = k;
    fprintf(stderr, "[SHADOW] middle / far shadow border at %.0f (SHADOW_DIST %.2f)%c", 3000.0f * k, k, 10);
}

/* The SPU jobs drop triangles that cover no pixel centre of the target, by the viewport block of the view they work for
 * (CULLVP does this for the normal picture). Shadow views: [0x008EA038] = the shadow system (type 0x00728568), +0x1F0 = its
 * views, +0x1F4 = how many; a view (type 0x0072BD78) has its block at +0x8C8: w, h, and at +0x48 offX, scaleX, scaleY, offY.
 * Without this a finer map would still miss the thin wires the small one dropped. The game fills the block anew every frame
 * (func_002539B0), so the size is put in there (tools/shadow_hooks.py); the tick only covers the frame of the switch. */
unsigned ps3_shadow_view_dim(unsigned d) { return d == 1024u ? s_shd_dim : d; }
/* The pool the visibility jobs (50f3) put their finds into: one for all views of a frame, 360 KB in the game (func_00250638), made for
 * the PS3's draw distances. A job that finds it full drops its whole block without a word, so with longer distances (SHADOW_DIST,
 * LOD_CLASS_SCALE) a piece of the city was missing from the far shadow map in some frames: shadows of whole buildings flickered. Ours is
 * larger and lies above everything sys_memory hands out (0x40000000 up, ~0x4B000000 in use); the game's own stays allocated, so its heap
 * looks as before. Put in by tools/pool_hooks.py. VIS_POOL_KB=0 keeps the game's own, another number sets the size (tests). */
void ps3_vis_pool(unsigned view_sys)
{
    extern uint8_t* vm_base;
    const char* e = getenv("VIS_POOL_KB"); unsigned kb = e && *e ? (unsigned)atoi(e) : 1536u;
    const u32 at = 0x4E000000u;
    if (!vm_base || !kb) return;
    if (kb < 64u) kb = 64u; if (kb > 8192u) kb = 8192u;
    kb &= ~63u;
    for (u32 i = 0; i < kb * 1024u; i += 0x10000u) *(volatile uint8_t*)(vm_base + at + i) = 0;   /* commits the pages */
    const u32 v[3] = { at, at, at + kb * 1024u };                                             /* start, next free, end */
    for (int i = 0; i < 3; i++) { const u32 b = _byteswap_ulong(v[i]); memcpy(vm_base + view_sys + 0x180u + 4u * (u32)i, &b, 4); }
    fprintf(stderr, "[VIS_POOL] room for the visibility results: %u KB (the game's own: 360)%c", kb, 10);
}
static void shadow_cull_tick(void)
{
    static u32 have = 1024; static int logged = 0;
    extern uint8_t* vm_base;
    const u32 d = s_shd_dim;
    if ((d == 1024 && have == 1024) || !vm_base) return;
    const u32 sys = lod_be(0x008EA038u);
    if (sys < 0x40000000u || sys >= 0x4F000000u || lod_be(sys) != PGM(0x00728568u)) return;
    const u32 arr = lod_be(sys + 0x1F0u), n = lod_be(sys + 0x1F4u);
    if (arr < 0x40000000u || arr >= 0x4F000000u || n > 8u) return;
    u32 seen = 0, set = 0;
    for (u32 i = 0; i < n; i++) {
        const u32 v = lod_be(arr + 4u * i);
        if (v < 0x40000000u || v >= 0x4F000000u || lod_be(v) != PGM(0x0072BD78u)) continue;
        const u32 b = v + 0x8C8u, w = lod_be(b);
        if (w != lod_be(b + 4u) || (w != 1024u && w != 2048u && w != 4096u)) continue;
        const float h = (float)w * 0.5f;
        if (lod_f(b + 0x48u) != h || lod_f(b + 0x4Cu) != h || lod_f(b + 0x50u) != -h || lod_f(b + 0x54u) != h) continue;
        seen++;
        if (w == d) continue;
        const float nh = (float)d * 0.5f;
        *(volatile u32*)(vm_base + b) = __builtin_bswap32(d); *(volatile u32*)(vm_base + b + 4u) = __builtin_bswap32(d);
        lod_wf(b + 0x48u, nh); lod_wf(b + 0x4Cu, nh); lod_wf(b + 0x50u, -nh); lod_wf(b + 0x54u, nh);
        set++;
    }
    if (seen) have = d;
    if (set && logged < 12) { logged++; fprintf(stderr, "[SHADOW] small-triangle test of %u of %u shadow views now at %ux%u%c", set, seen, d, d, 10); }
}
/* CULLVP (render_frame_exec) knows the normal picture's block at the game's size and at the current scale only: put back
 * the game's size before the scale changes, it sets the new one with the next frame. */
static void cull_block_reset(void)
{
    extern uint8_t* vm_base; const u32 b = 0x008E40F8u;
    if (!vm_base) return;
    const u32 w = lod_be(b), h = lod_be(b + 4u); const float s = (float)w / 1280.0f;
    if (w <= 1280u || w * 720u != h * 1280u || lod_f(b + 0x48u) != 640.0f * s || lod_f(b + 0x4Cu) != 640.0f * s ||
        lod_f(b + 0x50u) != -360.0f * s || lod_f(b + 0x54u) != 360.0f * s) return;
    *(volatile u32*)(vm_base + b) = __builtin_bswap32(1280u); *(volatile u32*)(vm_base + b + 4u) = __builtin_bswap32(720u);
    lod_wf(b + 0x48u, 640.0f); lod_wf(b + 0x4Cu, 640.0f); lod_wf(b + 0x50u, -360.0f); lod_wf(b + 0x54u, 360.0f);
}

/* ---- the switch itself: render thread idle, GPU idle, no records ---- */

/* every colour and depth surface of this size goes; the next frame makes the ones it needs */
static void surf_drop(u32 w, u32 h)
{
    int nc = 0, nz = 0;
    for (int i = 0; i < MAX_OFF_RTS; i++) {
        OffRT* const r = &s_d3d.off_rt[i];
        if (!r->res || r->w != w || r->h != h) continue;
        for (int k = 0; k < s_rt_latest_n; k++) if (s_rt_latest[k].slot == i) s_rt_latest[k].slot = -1;
        for (int k = 0; k < MAX_ZS; k++) if (s_zs[k].conv_rt == i) { s_zs[k].conv_rt = -1; s_zs[k].dirty = 1; }
        defer_release(r->res); r->res = NULL;
        defer_release(r->up); r->up = NULL;
        defer_release(r->feedback); r->feedback = NULL;
        nc++;
    }
    for (int i = 0; i < MAX_ZS; i++) {
        ZSurf* const z = &s_zs[i];
        if (!z->res || z->w != w || z->h != h) continue;
        defer_release(z->res); memset(z, 0, sizeof *z); z->conv_rt = -1; s_lsk_marked[i] = 0; nz++;
    }
    s_srv_gen++;
    fprintf(stderr, "[GFXSET] %d colour and %d depth surfaces of %ux%u dropped%c", nc, nz, w, h, 10);
}
/* all sampler tables again under the same numbers and places: samp_table_get makes them from their keys in the same order */
static void samp_rebuild(void)
{
    const int n = s_samp_n;
    if (n <= 0 || !s_d3d.samp_heap) return;
    u32 (*const k)[16] = (u32 (*)[16])malloc((size_t)n * sizeof *k);
    if (!k) return;
    memcpy(k, s_samp_keys, (size_t)n * sizeof *k);
    s_samp_n = 0; s_samp_next = 0;
    int bad = 0;
    for (int i = 0; i < n; i++) if (samp_table_get(k[i]) != i) bad++;
    free(k);
    fprintf(stderr, "[GFXSET] %d sampler tables again (anisotropy %d, mipmaps %s)%s%c", n, s_samp_fa, s_samp_maxlod > 0.0f ? "on" : "off", bad ? " -- ORDER CHANGED" : "", 10);
}
static int back_buffers_get(void)
{
    D3D12_CPU_DESCRIPTOR_HANDLE h;
    RSX_D3D12_CPU_HEAP_START(s_d3d.rtv_heap)(s_d3d.rtv_heap, &h);
    for (u32 i = 0; i < s_nbuf; i++) {
        if (FAILED(s_d3d.swap_chain->lpVtbl->GetBuffer(s_d3d.swap_chain, i, &IID_ID3D12Resource, (void**)&s_d3d.render_targets[i]))) return 0;
        s_d3d.device->lpVtbl->CreateRenderTargetView(s_d3d.device, s_d3d.render_targets[i], NULL, h);
        h.ptr += s_d3d.rtv_descriptor_size;
    }
    return 1;
}
static int back_buffers_resize(void)
{
    const u64 fv = s_d3d.fence_values[s_d3d.frame_index];
    for (u32 i = 0; i < FRAME_COUNT; i++) if (s_d3d.render_targets[i]) { s_d3d.render_targets[i]->lpVtbl->Release(s_d3d.render_targets[i]); s_d3d.render_targets[i] = NULL; }
    const HRESULT hr = s_d3d.swap_chain->lpVtbl->ResizeBuffers(s_d3d.swap_chain, s_nbuf, BBW, BBH, DXGI_FORMAT_R8G8B8A8_UNORM,
                                                             s_tearing_ok ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);
    if (!back_buffers_get()) fprintf(stderr, "[GFXSET] back buffers lost%c", 10);
    s_d3d.frame_index = s_d3d.swap_chain->lpVtbl->GetCurrentBackBufferIndex(s_d3d.swap_chain);
    for (u32 i = 0; i < FRAME_COUNT; i++) s_d3d.fence_values[i] = fv;
    if (FAILED(hr)) { fprintf(stderr, "[GFXSET] back buffer %ux%u refused (0x%08lX)%c", BBW, BBH, (unsigned long)hr, 10); return 0; }
    if (s_screen_copy) { defer_release(s_screen_copy); s_screen_copy = NULL; }
    if (s_d3d.readback_buf) { s_d3d.readback_buf->lpVtbl->Release(s_d3d.readback_buf); s_d3d.readback_buf = NULL; }
    return 1;
}
static void gfx_res_apply(void)
{
    const struct { float rs, os; u32 w, h, ow, oh; } o = { s_res_scale, s_out_scale, s_bbw, s_bbh, s_outw, s_outh };
    const u32 rw = RBW, rh = RBH, bw = BBW, bh = BBH;
    u32 mm[2] = { 256u, 256u }, bm[2] = { 896u, 512u }; res_scale_dims(&mm[0], &mm[1]); res_scale_dims(&bm[0], &bm[1]);   /* the two maps' pictures */
#ifdef PS3RECOMP_DLSS
    rsx_dlss_reload();
#endif
    res_sizes(s_gs_res);
#ifdef PS3RECOMP_DLSS
    rsx_dlss_device_init(s_d3d.device, RBW, RBH, BBW, BBH);
    res_no_upscaler();
#endif
    if ((BBW != bw || BBH != bh) && !back_buffers_resize()) {   /* stay as we were */
        s_res_scale = o.rs; s_out_scale = o.os; s_bbw = o.w; s_bbh = o.h; s_outw = o.ow; s_outh = o.oh;
    }
#ifdef PS3RECOMP_DLSS
    rsx_dlss_device_init(s_d3d.device, RBW, RBH, BBW, BBH);     /* the sizes that came out (nothing else the second time) */
    s_dlss_hk = rsx_dlss_hooks_on(); s_om_state = -1;
#endif
    if (RBW != rw || RBH != rh) { surf_drop(rw, rh); cull_block_reset(); pd_empty("render size changed"); }
    { u32 a[2] = { 256u, 256u }, b[2] = { 896u, 512u }; res_scale_dims(&a[0], &a[1]); res_scale_dims(&b[0], &b[1]);
      if (a[1] != mm[1] || b[1] != bm[1]) { surf_drop(mm[0], mm[1]); surf_drop(bm[0], bm[1]); } }
    shared_depth_make();
    s_gs_pend |= GS_SAMP;
}
static __declspec(noinline) void gfxset_tick(void)
{
    shadow_dist_tick(); shadow_cull_tick();
#ifdef PS3RECOMP_DLSS
    if (s_present_this_frame && s_d3d.device && (rsx_dlss_watch_due() || (s_dlss_hk >= 0 && s_dlss_hk != rsx_dlss_hooks_on()))) {   /* Skip Covered Scenery without an upscaler */
        rf_wait_idle(); if (rsx_dlss_watch_due()) rsx_dlss_watch_set(); s_dlss_hk = rsx_dlss_hooks_on(); s_om_state = -1; }
#endif
    LONG p = s_gs_pend;
    if (!p || !s_present_this_frame || !s_d3d.device) return;
    if ((p & GS_RES) && GetTickCount64() - s_gs_res_ms < GS_WAIT_MS) p &= ~GS_RES;
    if (!p) return;
    const double t0 = perf_now();
    InterlockedAnd(&s_gs_pend, ~p);
    rf_wait_idle(); wait_for_gpu();
    if (p & GS_SHADOW) {
        const int on = s_gs_shadows;
        if (on >= 0) { s_shadows_v = on; s_shadow_lit_v = on ? s_gs_lit0 : 1; }
        const u32 d = s_gs_shdim, was = s_shd_dim;
        if (d != was) { surf_drop(was, was); s_shd_dim = d; sd_empty("shadow map size changed"); shadow_cull_tick();
            fprintf(stderr, "[SHADOW] shadow maps %ux%u (SHADOW_RES)%c", d, d, 10); }
    }
    if ((p & GS_BUFS) && s_gs_nbuf != s_nbuf) {
        const u32 was = s_nbuf; s_nbuf = s_gs_nbuf;
        if (!back_buffers_resize()) { s_nbuf = was; back_buffers_resize(); }
        fprintf(stderr, "[GFXSET] %u picture buffers%c", s_nbuf, 10);
    }
    if (p & GS_RES) { gfx_res_apply(); p |= InterlockedAnd(&s_gs_pend, ~GS_SAMP) & GS_SAMP; }
    if (p & GS_SAMP) samp_rebuild();
    flush_graveyard();
    fprintf(stderr, "[GFXSET] switched (%ld) in %.1f ms: render %ux%u, output %ux%u%c", (long)p, (perf_now() - t0) * 1000.0, RBW, RBH, BBW, BBH, 10);
}

/* The menu (render thread). boot: the values the game started with -- only what start-up does not read by itself. */
int rsx_gfxset_fixed(void)   /* 1 = resolution and upscaler wait for a restart */
{
#ifdef PS3RECOMP_DLSS
    return rsx_dlss_fg_on();
#else
    return 0;
#endif
}
void rsx_gfxset(const char* key, const char* v, int boot)
{
    if (!key || !v) return;
    if (!strcmp(key, "DIST_BLUR")) g_rsx_dist_blur = !strcmp(v, "nohaze") ? 1.0f : !strcmp(v, "off") ? 2.0f : 0.0f;
    else if (!strcmp(key, "SHADOW_DIST")) { const float k = (float)atof(v); s_gs_shdist = k >= 1.0f && k <= 4.0f ? k : 1.0f; }
    else if (!strcmp(key, "SHADOW_RES")) { const int d = atoi(v); s_gs_shdim = d == 2048 || d == 4096 ? (u32)d : 1024u;
        if (boot) s_shd_dim = s_gs_shdim; else if (s_gs_shdim != s_shd_dim) InterlockedOr(&s_gs_pend, GS_SHADOW); }
    else if (boot) return;
    else if (!strcmp(key, "SHADOWS")) { const int on = atoi(v) != 0; if (on != shadows_on() || (s_gs_pend & GS_SHADOW)) { s_gs_shadows = on; InterlockedOr(&s_gs_pend, GS_SHADOW); } }
    else if (!strcmp(key, "BACK_BUFFERS")) { if (rsx_gfxset_fixed()) return; s_gs_nbuf = atoi(v) == 2 ? 2u : 3u; InterlockedOr(&s_gs_pend, GS_BUFS); }
    else if (!strcmp(key, "TEX_ANISO")) { int a = atoi(v); if (a > 16) a = 16; if (a != s_samp_fa && s_samp_fa != -2) { s_samp_fa = a; InterlockedOr(&s_gs_pend, GS_SAMP); } }
    else if (!strcmp(key, "TEX_MIPS")) { const float m = atoi(v) ? D3D12_FLOAT32_MAX : 0.0f; if (m != s_samp_maxlod) { s_samp_maxlod = m; InterlockedOr(&s_gs_pend, GS_SAMP); } }
    else if (!strcmp(key, "RES_SCALE") || !strcmp(key, "UPSCALER")) {
        if (rsx_gfxset_fixed()) return;
        if (key[0] == 'R') { const float k = (float)atof(v); if (fabsf(k - s_gs_rs) < 0.01f) return; s_gs_rs = s_gs_res = k; }
        else { if (!strcmp(s_gs_up, v)) return; snprintf(s_gs_up, sizeof s_gs_up, "%s", v); }
        s_gs_res_ms = GetTickCount64(); InterlockedOr(&s_gs_pend, GS_RES);
    }
}
static void gfxset_boot(void)
{
    static const char* const keys[] = { "DIST_BLUR", "SHADOW_DIST", "SHADOW_RES" };
    for (int i = 0; i < 3; i++) { const char* e = getenv(keys[i]); if (e && *e) rsx_gfxset(keys[i], e, 1); }
    { const char* e = getenv("TEX_MIPS"); if (e && *e == '0') s_samp_maxlod = 0.0f; }
    { const char* e = getenv("UPSCALER"); snprintf(s_gs_up, sizeof s_gs_up, "%s", e ? e : ""); }
    s_gs_rs = s_gs_res = s_out_scale > 1.0f ? s_out_scale : s_res_scale;
    s_gs_lit0 = shadow_lit_on();
    if (!shadows_on()) s_shadow_lit_v = 1;   /* no shadow maps = everything lit, not the leftover of another texture */
    if (g_rsx_dist_blur != 0.0f || s_gs_shdist != 1.0f || s_shd_dim != 1024u)
        fprintf(stderr, "[GFXSET] distance blur %.0f (0 game, 1 no haze, 2 off), shadow distance x%.2f, shadow maps %u%c", g_rsx_dist_blur, s_gs_shdist, s_shd_dim, 10);
}
