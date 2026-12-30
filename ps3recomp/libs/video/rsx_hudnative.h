/* rsx_hudnative.h (part of rsx_d3d12_backend.c) -- the HUD and the menus at the output size while an upscaler is on.
 *
 * The game draws its scene, puts it on the display buffer with one full-screen draw (the composite) and draws the HUD over it. With
 * DLSS / FSR all of that has the render size, and the HUD used to be enlarged with the picture (and told apart from it afterwards,
 * pixel by pixel). Now the upscaler runs right after the composite, and what follows on the display buffer goes to the back buffer
 * instead, at the output size. Full-screen colours and dark corners the game lays over the scene then cover a smoothed picture, too.
 * Frames without a scene (menus, the big map, loading screens, videos) are drawn at the output size from their first draw on.
 *
 * HUD_NATIVE=0 = as before; = a file: its first character, read once in 30 frames (test; the map pictures keep the output size).
 * hn_plan() looks at the frame before it is replayed; anything unusual in it (see k_hn_why) leaves the frame on the old way. */

static int s_hn = 0;                 /* this batch: 0 = the old way, 1 = from the composite on, 2 = from the start */
static int s_hn_on = 0;              /* the game's display draws go to the back buffer now */
static int s_hn_slot = -99;          /* the display buffer that stands for */
static int s_hn_part = 0;            /* the batch before this one belongs to the same frame */
static int s_hn_zneed = 0;           /* a draw is tested against the scene's depth */
static u32 s_hn_zoff = 0;            /* the depth surface those draws use (guest offset) */
static ID3D12Resource* s_hn_z; static u32 s_hn_zw, s_hn_zh;      /* depth at the output size */
static ID3D12DescriptorHeap* s_hn_zheap; static ID3D12PipelineState* s_hn_zpso;

static const char* const k_hn_why[] = { "a frame in two parts", "no draw puts the scene on the screen", "the display buffer is not the one shown", "a draw reads the display buffer",
    "a display draw without a surface", "nothing covers the screen first", "two depth surfaces", "depth that was not cleared", "stencil that was not cleared", "no buffers" };
static u32 s_hn_n[2 + sizeof k_hn_why / sizeof *k_hn_why];       /* frames: from the composite, from the start, then by reason */
static void hn_not(int why)
{
    static int n = 0; s_hn_n[2 + why]++;
    if (s_hn_n[2 + why] == 1u && n < 16) { n++; fprintf(stderr, "[HUD] frame %u: HUD at the render size (%s)%c", s_rf_frame_no, k_hn_why[why], 10); }
}
static int hn_live(void)
{
    static int on = -1; static const char* file = NULL; static u32 seen = 0;
    if (on < 0) { const char* e = getenv("HUD_NATIVE"); on = !(e && !strcmp(e, "0")); if (e && *e && (*e < '0' || *e > '9')) file = e; }
    if (file && s_rf_frame_no - seen >= 30u) { seen = s_rf_frame_no; FILE* f = fopen(file, "rb"); if (f) { const int c = fgetc(f); fclose(f); if (c == '0' || c == '1') on = c - '0'; } }
    return on;
}
static int hn_z_make(void)
{
    if (s_hn_z && s_hn_zw == BBW && s_hn_zh == BBH) return 1;
    ID3D12Device* const dv = s_d3d.device;
    if (!s_hn_zheap) { D3D12_DESCRIPTOR_HEAP_DESC hd = {0}; hd.NumDescriptors = 1; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        if (FAILED(dv->lpVtbl->CreateDescriptorHeap(dv, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_hn_zheap))) return 0; }
    if (!s_hn_zpso) {
        static int tried = 0; if (tried || !s_d3d.vp_root_sig) return 0;
        tried = 1;
        static const char vs[] = "struct O { float4 p : SV_Position; float2 t : T; };\n"
            "O main(uint id : SV_VertexID) { O o; o.t = float2((id << 1) & 2, id & 2); o.p = float4(o.t * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n";
        static const char ps[] = "Texture2D<float> z : register(t0);\n"
            "float main(float4 p : SV_Position, float2 t : T) : SV_Depth { uint w, h; z.GetDimensions(w, h); return z.Load(int3(min(int2(t * float2(w, h)), int2(w, h) - 1), 0)); }\n";
        ID3DBlob *vb = NULL, *pb = NULL, *e = NULL;
        HRESULT hr = D3DCompile(vs, sizeof vs - 1, "hud_z_vs", NULL, NULL, "main", "vs_5_0", 0, 0, &vb, &e);
        if (SUCCEEDED(hr)) hr = D3DCompile(ps, sizeof ps - 1, "hud_z_ps", NULL, NULL, "main", "ps_5_0", 0, 0, &pb, &e);
        if (e) { fprintf(stderr, "[HUD] depth shader: %s%c", (const char*)e->lpVtbl->GetBufferPointer(e), 10); e->lpVtbl->Release(e); }
        if (SUCCEEDED(hr) && vb && pb) {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd); pd.pRootSignature = s_d3d.vp_root_sig;
            pd.VS.pShaderBytecode = vb->lpVtbl->GetBufferPointer(vb); pd.VS.BytecodeLength = vb->lpVtbl->GetBufferSize(vb);
            pd.PS.pShaderBytecode = pb->lpVtbl->GetBufferPointer(pb); pd.PS.BytecodeLength = pb->lpVtbl->GetBufferSize(pb);
            pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; pd.SampleMask = UINT_MAX;
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; pd.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT; pd.SampleDesc.Count = 1;
            pd.DepthStencilState.DepthEnable = TRUE; pd.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL; pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            hr = dv->lpVtbl->CreateGraphicsPipelineState(dv, &pd, &IID_ID3D12PipelineState, (void**)&s_hn_zpso); }
        if (vb) vb->lpVtbl->Release(vb);
        if (pb) pb->lpVtbl->Release(pb);
        if (FAILED(hr) || !s_hn_zpso) { s_hn_zpso = NULL; return 0; }
    }
    if (s_hn_z) { defer_release(s_hn_z); s_hn_z = NULL; }
    D3D12_HEAP_PROPERTIES hp = {0}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd = {0}; rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; rd.Width = BBW; rd.Height = BBH; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; rd.SampleDesc.Count = 1; rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
    D3D12_CLEAR_VALUE cv = {0}; cv.Format = rd.Format; cv.DepthStencil.Depth = 1.0f;
    if (FAILED(dv->lpVtbl->CreateCommittedResource(dv, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv, &IID_ID3D12Resource, (void**)&s_hn_z)) || !s_hn_z) { s_hn_z = NULL; return 0; }
    s_hn_zw = BBW; s_hn_zh = BBH;
    D3D12_CPU_DESCRIPTOR_HANDLE h; RSX_D3D12_CPU_HEAP_START(s_hn_zheap)(s_hn_zheap, &h); dv->lpVtbl->CreateDepthStencilView(dv, s_hn_z, NULL, h);
    fprintf(stderr, "[HUD] drawn at the output size %ux%u (the scene %ux%u)%c", BBW, BBH, RBW, RBH, 10);
    return 1;
}
static inline int hn_other_size(void) { return RBW != BBW || RBH != BBH; }
/* the depth buffer a HUD draw uses: its own one while the sizes are the same */
static D3D12_CPU_DESCRIPTOR_HANDLE hn_dsv(D3D12_CPU_DESCRIPTOR_HANDLE own)
{
    if (hn_other_size()) RSX_D3D12_CPU_HEAP_START(s_hn_zheap)(s_hn_zheap, &own);
    return own;
}
static void hn_z_clear(D3D12_CLEAR_FLAGS f, float z, u32 stencil)
{
    if (!hn_other_size()) return;
    D3D12_CPU_DESCRIPTOR_HANDLE h; RSX_D3D12_CPU_HEAP_START(s_hn_zheap)(s_hn_zheap, &h);
    s_d3d.cmd_list->lpVtbl->ClearDepthStencilView(s_d3d.cmd_list, h, f, z, (UINT8)stencil, 0, NULL);
}
/* a clear the game makes on the depth surface its HUD uses */
static __declspec(noinline) void hn_guest_clear(const D3D12DrawRecord* dr, D3D12_CLEAR_FLAGS f)
{
    if (dr->zeta_off == s_hn_zoff && (!dr->zw || dr->zw == s_d3d.width) && (!dr->zh || dr->zh == s_d3d.height)) hn_z_clear(f, dr->clr_depth, dr->clr_stencil);
}
/* HUD_LOG: what the parts cost on the render thread (0 plan, 1 upscaler + bindings, 2 the draws after it, 3 frame end), by way (0 old, 1 new) */
static int s_hn_log = -1; static double s_hn_ms[2][4], s_hn_t2; static u32 s_hn_tn[2];
static double hn_t(void) { if (s_hn_log < 0) s_hn_log = getenv("HUD_LOG") != NULL; if (!s_hn_log) return 0.0; LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return (double)c.QuadPart * 1000.0 / (double)f.QuadPart; }
static int hn_slot_of(const D3D12DrawRecord* dr) { return !dr->rt_off && dr->disp_off ? dr->rt_slot : -1; }

/* comp: the composite in execution order, ~0 = none. Then the replay knows from s_hn what to do. */
static __declspec(noinline) void hn_plan(u32 comp)
{
    s_hn = s_hn_on = s_hn_zneed = 0; s_hn_zoff = 0; s_hn_slot = -99;
    if (!s_rf_present || !rsx_dlss_active() || !hn_live() || s_composite_src || !disp_as_rt() || !zs_on()) return;
    const int game = rsx_dlss_scene_frame(); int slot = -1;
    if (!game && !hn_other_size()) return;                       /* nothing to gain */
    if (s_hn_part) { hn_not(0); return; }
    if (game && comp == ~0u) { hn_not(1); return; }
    if (game) slot = hn_slot_of(&RFD(comp));
    else for (int k = 0; k < MAX_OFF_RTS && slot < 0; k++) if (s_d3d.off_rt[k].res && s_d3d.off_rt[k].off == s_rf_flip_off && s_d3d.off_rt[k].w == RBW && s_d3d.off_rt[k].h == RBH) slot = k;
    if (slot < 0 || slot >= MAX_OFF_RTS || !s_d3d.off_rt[slot].res || s_d3d.off_rt[slot].w != RBW || s_d3d.off_rt[slot].h != RBH ||
        s_d3d.off_rt[slot].dxgi != (u32)DXGI_FORMAT_R8G8B8A8_UNORM || (s_rf_flip_off && s_d3d.off_rt[slot].off != s_rf_flip_off)) { hn_not(2); return; }
    if (!game && s_turn_a != ~0u) { hn_not(3); return; }
    int any = game; u32 clz = 0;
    for (u32 d = game ? comp + 1u : 0u; d < s_rf_count && d < MAX_DRAWS; d++) {
        const D3D12DrawRecord* const dr = &RFD(d); if (!dr->is_vp) continue;
        const int s = hn_slot_of(dr), full = (!dr->zw || dr->zw == s_d3d.width) && (!dr->zh || dr->zh == s_d3d.height);
        if (dr->is_clear) {
            if (dr->rt_off || s == slot) { if (full && (dr->clr_mask & 1u) && dr->zeta_off) clz = dr->zeta_off; if (s == slot && dr->is_clear != 2 && (dr->clr_mask & 0xF0u)) any = 1; }
            continue; }
        for (int u = rf_tex_rt_first(dr); u < RSX_D3D_TEX_UNITS; u++) if (dr->tex_rt[u] == slot) { hn_not(3); return; }
        if (dr->rt_off) continue;
        if (s < 0) { hn_not(4); return; }
        if (s != slot) { if (!s_rf_flip_off) { hn_not(2); return; } continue; }      /* the other display buffer: shown later or never */
        if (!any) {                                               /* AB8F5AC0: the constant 0 0 0 1, the loading screen's black */
            if ((dr->blend && dr->fp_uh != 0xAB8F5AC0u) || dr->vertex_count < 3 || dr->vertex_count > 6 || dr->vp_w != s_d3d.width || dr->vp_h != s_d3d.height || (dr->cull & 0x8100u) != 0x8000u) { hn_not(5); return; }
            any = 1; }
        if ((dr->cull & 0x8000u) && !(dr->cull & 0x100u) && !(dr->cull >> 16 & 0xFFu)) continue;            /* no depth, no stencil */
        if (!dr->zeta_off || !full || (s_hn_zoff && s_hn_zoff != dr->zeta_off)) { hn_not(6); return; }
        s_hn_zoff = dr->zeta_off;
        if (clz == s_hn_zoff || s_hn_zneed) continue;
        if (!game) { hn_not(7); return; }
        if (dr->cull >> 16 & 0xFFu) { hn_not(8); return; }
        s_hn_zneed = 1;
    }
    if (!any) return;                                            /* nothing on this display buffer */
    if (!rsx_dlss_native_ok(BBW, BBH) || (hn_other_size() && !hn_z_make())) { hn_not(9); return; }
    s_hn = game ? 1 : 2; s_hn_slot = slot; s_hn_n[s_hn - 1]++;
    if (s_hn == 2) { s_hn_on = 1; hn_z_clear(D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f, 0); }
    { static int n[2]; if (!n[s_hn - 1]++) fprintf(stderr, "[HUD] frame %u: first frame with the HUD at the output size, %s%c", s_rf_frame_no, game ? "over a scene" : "without a scene", 10); }
}
/* Right after the composite: the upscaler, into the back buffer. The caller's bindings are void afterwards. */
static __declspec(noinline) void hn_scene(u32 fi, D3D12_CPU_DESCRIPTOR_HANDLE rtv)
{
    ID3D12GraphicsCommandList* const cl = s_d3d.cmd_list;
    rsx_gq_step(GS_OM); rsx_dlss_objmv_set(om_pass(cl));
    u32 st = (u32)s_d3d.off_rt[s_hn_slot].st;
    rsx_dlss_native_scene(cl, s_d3d.off_rt[s_hn_slot].res, &st, s_d3d.render_targets[fi], rtv.ptr);
    s_d3d.off_rt[s_hn_slot].st = (D3D12_RESOURCE_STATES)st;
    s_bb_pend = 0; s_hn_on = 1;
    cl->lpVtbl->SetGraphicsRootSignature(cl, s_d3d.vp_root_sig);
    ID3D12DescriptorHeap* heaps[] = { s_d3d.srv_heap, s_d3d.samp_heap };
    cl->lpVtbl->SetDescriptorHeaps(cl, s_d3d.samp_heap ? 2 : 1, heaps);
    cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    cmd_state_reset();
    if (!hn_other_size()) { rsx_gq_step(0); return; }
    hn_z_clear(D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f, 0);
    const int z = s_hn_zneed ? zs_get(s_hn_zoff, s_d3d.width, s_d3d.height) : -1;
    if (z >= 0 && s_zs[z].res) {
        rsx_gq_step(GS_ZCOPY);
        zs_init_if_needed(z); zs_transition(z, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        const D3D12_CPU_DESCRIPTOR_HANDLE h = hn_dsv(rtv); cl->lpVtbl->OMSetRenderTargets(cl, 0, NULL, FALSE, &h);
        const D3D12_VIEWPORT vp = { 0, 0, (float)BBW, (float)BBH, 0.0f, 1.0f }; const D3D12_RECT sc = { 0, 0, (LONG)BBW, (LONG)BBH }; cmd_rect(&vp, &sc); cmd_pso(s_hn_zpso);
        D3D12_GPU_DESCRIPTOR_HANDLE g; RSX_D3D12_GPU_HEAP_START(s_d3d.srv_heap)(s_d3d.srv_heap, &g); g.ptr += (u64)(ZS_SRV_BASE + (u32)z * RSX_D3D_TEX_UNITS) * s_d3d.srv_inc;
        cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 1, g); cl->lpVtbl->DrawInstanced(cl, 3, 1, 0, 0);
        zs_transition(z, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    }
    rsx_gq_step(0);
}
/* The end of a batch. 1 = the frame is on the back buffer already (instead of rsx_dlss_frame_end). */
static __declspec(noinline) int hn_end(void)
{
    const int on = s_hn_on && s_rf_present, m = s_hn;
    s_hn_part = !s_rf_present; s_hn_on = s_hn = 0;
    if (on && rsx_dlss_active()) {
        if (m == 2) { rsx_gq_step(GS_OM); rsx_dlss_objmv_set(om_pass(s_d3d.cmd_list)); }
        rsx_dlss_native_end(s_d3d.cmd_list, m == 1); s_bb_pend = 0; s_fin_slot = -1; }
    static u32 n = 0;
    if (s_hn_log > 0 && s_rf_present && n % 1200u == 1199u) for (int w = 0; w < 2; w++) if (s_hn_tn[w]) { const double k = 1.0 / s_hn_tn[w]; double* const m = s_hn_ms[w];
        fprintf(stderr, "[HUD] ms per frame, %s way (%u): plan %.3f, upscaler %.3f, draws after it %.3f, end %.3f%c", w ? "new" : "old", s_hn_tn[w], m[0] * k, m[1] * k, m[2] * k, m[3] * k, 10); s_hn_tn[w] = 0; m[0] = m[1] = m[2] = m[3] = 0; }
    if (s_rf_present && ++n % 3600u == 0u && s_hn_log > 0) {
        fprintf(stderr, "[HUD] frames at the output size: %u over a scene, %u without one; not:", s_hn_n[0], s_hn_n[1]);
        for (u32 i = 0; i < sizeof k_hn_why / sizeof *k_hn_why; i++) if (s_hn_n[2 + i]) fprintf(stderr, " %u %s;", s_hn_n[2 + i], k_hn_why[i]);
        fprintf(stderr, "%c", 10); }
    return on;
}
