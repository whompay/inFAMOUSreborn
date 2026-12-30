/* Included by rsx_ui_overlay.c: the picture of a story broadcast in the top right corner, where the second game shows its own.
 * The game side (infamous-recomp/main_tv.h) hands over every new picture of the video; here it is made RGB, enlarged with a
 * bicubic filter (the videos are 128x96) and faded in and out. Hidden while a menu, a cutscene or the pause menu is up. The subtitles
 * are the game side's too: they are in the game's own box. */
volatile int g_ui_tv_pip = 1;
#define TV_MW 256
#define TV_MH 192
#define TV_UP 4
static SRWLOCK s_tv_lk = SRWLOCK_INIT;
static unsigned char s_tv_px[TV_MW * TV_MH * 4]; static int s_tv_w, s_tv_h; static unsigned s_tv_gen; static volatile ULONGLONG s_tv_seen;
static float s_tv_a = 0.0f, s_tv_r[4];
static ID3D12RootSignature* s_tv_rs; static ID3D12PipelineState* s_tv_pso; static ID3D12DescriptorHeap* s_tv_heap; static ID3D12Resource *s_tv_tex, *s_tv_buf[TV_UP]; static unsigned char* s_tv_map[TV_UP];
static int s_tv_state, s_tv_fresh = 1; static unsigned s_tv_drawn, s_tv_k;

void uiov_tv_alive(void) { s_tv_seen = GetTickCount64(); }
void uiov_tv_frame(int w, int h, const unsigned char* y, unsigned yp, const unsigned char* cr, unsigned crp, const unsigned char* cb, unsigned cbp)
{
    if (!g_ui_tv_pip || w > TV_MW || h > TV_MH) return;
    AcquireSRWLockExclusive(&s_tv_lk);
    for (int j = 0; j < h; j++) {
        /* colour is stored at half size: the four nearest values weighted 9:3:3:1 */
        const int c0 = j >> 1, c1 = (j & 1) ? (c0 + 1 < h / 2 ? c0 + 1 : c0) : (c0 ? c0 - 1 : 0); unsigned char* o = s_tv_px + (size_t)j * w * 4;
        for (int i = 0; i < w; i++, o += 4) {
            const int d0 = i >> 1, d1 = (i & 1) ? (d0 + 1 < w / 2 ? d0 + 1 : d0) : (d0 ? d0 - 1 : 0);
#define TV_C(p, s) ((9 * p[c0 * s + d0] + 3 * p[c0 * s + d1] + 3 * p[c1 * s + d0] + p[c1 * s + d1]) / 16.0f - 128.0f)
            const float l = (y[(size_t)j * yp + i] - 16) * 1.164f, r = TV_C(cr, crp), b = TV_C(cb, cbp), v[3] = { l + 1.596f * r, l - 0.813f * r - 0.391f * b, l + 2.018f * b };
#undef TV_C
            for (int k = 0; k < 3; k++) o[k] = v[k] <= 0 ? 0 : v[k] >= 255 ? 255 : (unsigned char)(v[k] + 0.5f);
            o[3] = 255;
        }
    }
    s_tv_w = w; s_tv_h = h; s_tv_gen++; s_tv_seen = GetTickCount64();
    ReleaseSRWLockExclusive(&s_tv_lk);
}
FILE* uiov_tv_subs(void)   /* the text of the subtitles, for the game side */
{
    char p[MAX_PATH + 32]; const DWORD n = GetModuleFileNameA(NULL, p, MAX_PATH); char* s = n ? strrchr(p, '\\') : NULL; if (!s) return NULL;
    snprintf(s + 1, 32, "tv_subs\\en.txt"); FILE* f = fopen(p, "rb"); if (!f) { snprintf(s + 1, 32, "..\\tv_subs\\en.txt"); f = fopen(p, "rb"); } return f;
}
static int tv_tick(void)   /* render thread, once per frame: 1 = something to draw */
{
    static int init; if (!init) { const char* e = getenv("TV_PIP"); init = 1; if (e && *e) g_ui_tv_pip = atoi(e); }   /* the menu writes it */
    static ULONGLONG t0; const ULONGLONG now = GetTickCount64(); float dt = (float)(now - t0); t0 = now; if (dt > 100.0f) dt = 100.0f;
    const int on = g_ui_tv_pip && s_tv_seen && now - s_tv_seen < 400 && !s_menu_open && !s_tr_open && !g_fs_cutscene_open && !(g_uiov_paused_fn && g_uiov_paused_fn());
    if (on) { s_tv_a += dt / 250.0f; if (s_tv_a > 1.0f) s_tv_a = 1.0f; } else if (s_tv_a > 0.0f) { s_tv_a -= dt / 250.0f; if (s_tv_a < 0.0f) s_tv_a = 0.0f; }
    return s_tv_a > 0.0f && s_tv_gen;
}
static void tv_build(void)   /* its place, a thin dark edge */
{
    if (s_tv_a <= 0.0f || !s_tv_gen) return;
    const float w = s_vw * 0.20f > 256.0f ? 256.0f : s_vw * 0.20f, h = w * s_tv_h / s_tv_w, x1 = s_vw * 0.923f, y0 = UIOV_VW_H * 0.07f, a = s_tv_a, e = 1.5f; float c[4];
    s_tv_r[0] = x1 - w; s_tv_r[1] = y0; s_tv_r[2] = x1; s_tv_r[3] = y0 + h;
    rgba(c, 0, 0, 0, 0.75f * a); rect(x1 - w - e, y0 - e, x1 + e, y0, c, c, 0); rect(x1 - w - e, y0 + h, x1 + e, y0 + h + e, c, c, 0); rect(x1 - w - e, y0, x1 - w, y0 + h, c, c, 0); rect(x1, y0, x1 + e, y0 + h, c, c, 0);
}
static int tv_init(ID3D12Device* dev, DXGI_FORMAT rtfmt)
{
    if (s_tv_state) return s_tv_state > 0; s_tv_state = -1;
    D3D12_DESCRIPTOR_RANGE rg = {0}; rg.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; rg.NumDescriptors = 1; D3D12_ROOT_PARAMETER rp[2]; memset(rp, 0, sizeof rp);
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 8; rp[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[1].DescriptorTable.NumDescriptorRanges = 1; rp[1].DescriptorTable.pDescriptorRanges = &rg; rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd = {0}; rd.NumParameters = 2; rd.pParameters = rp; ID3DBlob *sig = NULL, *err = NULL, *vb = NULL, *pb = NULL;
    if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err))) return 0;
    HRESULT hr = dev->lpVtbl->CreateRootSignature(dev, 0, sig->lpVtbl->GetBufferPointer(sig), sig->lpVtbl->GetBufferSize(sig), &IID_ID3D12RootSignature, (void**)&s_tv_rs); sig->lpVtbl->Release(sig); if (FAILED(hr)) return 0;
    static const char sh[] =
        "cbuffer c : register(b0) { float4 r; float2 sz; float a; float pad; };\n"   /* r = the rectangle in clip space */
        "Texture2D<float4> tx : register(t0);\n"
        "struct O { float4 p:SV_POSITION; float2 t:TEXCOORD; };\n"
        "O vsm(uint i : SV_VertexID) { O o; o.t = float2(i & 1, i >> 1); o.p = float4(lerp(r.xy, r.zw, o.t), 0, 1); return o; }\n"
        "float4 w(float x) { float x2 = x * x, x3 = x2 * x; return float4(-0.5*x3 + x2 - 0.5*x, 1.5*x3 - 2.5*x2 + 1, -1.5*x3 + 2*x2 + 0.5*x, 0.5*x3 - 0.5*x2); }\n"
        "float4 psm(O i) : SV_TARGET {\n"
        "  float2 p = i.t * sz - 0.5, f = frac(p); int2 b = int2(floor(p)); float4 u = w(f.x), v = w(f.y); float3 s = 0, lo = 1, hi = 0;\n"
        "  [unroll] for (int y = 0; y < 4; y++) [unroll] for (int x = 0; x < 4; x++) {\n"
        "    float3 q = tx.Load(int3(clamp(b + int2(x - 1, y - 1), int2(0, 0), int2(sz) - 1), 0)).rgb; s += q * (u[x] * v[y]);\n"
        "    if (x > 0 && x < 3 && y > 0 && y < 3) { lo = min(lo, q); hi = max(hi, q); } }\n"
        "  return float4(lerp(s, clamp(s, lo, hi), 0.7), a); }\n";   /* sharp, but hardly any halos */
    if (FAILED(D3DCompile(sh, sizeof sh - 1, "tv", NULL, NULL, "vsm", "vs_5_0", 0, 0, &vb, &err)) || FAILED(D3DCompile(sh, sizeof sh - 1, "tv", NULL, NULL, "psm", "ps_5_0", 0, 0, &pb, &err))) {
        fprintf(stderr, "[TV] shader: %s\n", err ? (const char*)err->lpVtbl->GetBufferPointer(err) : "?"); return 0; }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd); pd.pRootSignature = s_tv_rs;
    pd.VS.pShaderBytecode = vb->lpVtbl->GetBufferPointer(vb); pd.VS.BytecodeLength = vb->lpVtbl->GetBufferSize(vb); pd.PS.pShaderBytecode = pb->lpVtbl->GetBufferPointer(pb); pd.PS.BytecodeLength = pb->lpVtbl->GetBufferSize(pb);
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; pd.RasterizerState.DepthClipEnable = TRUE;
    D3D12_RENDER_TARGET_BLEND_DESC* bd = &pd.BlendState.RenderTarget[0]; bd->BlendEnable = TRUE; bd->SrcBlend = D3D12_BLEND_SRC_ALPHA; bd->DestBlend = D3D12_BLEND_INV_SRC_ALPHA; bd->BlendOp = D3D12_BLEND_OP_ADD;
    bd->SrcBlendAlpha = D3D12_BLEND_ONE; bd->DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA; bd->BlendOpAlpha = D3D12_BLEND_OP_ADD; bd->LogicOp = D3D12_LOGIC_OP_NOOP; bd->RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.SampleMask = UINT_MAX; pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; pd.NumRenderTargets = 1; pd.RTVFormats[0] = rtfmt; pd.SampleDesc.Count = 1;
    hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, &pd, &IID_ID3D12PipelineState, (void**)&s_tv_pso); vb->lpVtbl->Release(vb); pb->lpVtbl->Release(pb); if (FAILED(hr)) return 0;
    D3D12_DESCRIPTOR_HEAP_DESC hd = {0}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = 1; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(dev->lpVtbl->CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_tv_heap))) return 0;
    D3D12_HEAP_PROPERTIES hp = {0}, hu = {0}; hp.Type = D3D12_HEAP_TYPE_DEFAULT; hu.Type = D3D12_HEAP_TYPE_UPLOAD; D3D12_RESOURCE_DESC td = {0}, bf = {0};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; td.Width = TV_MW; td.Height = TV_MH; td.DepthOrArraySize = 1; td.MipLevels = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
    if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void**)&s_tv_tex))) return 0;
    bf.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bf.Width = TV_MW * TV_MH * 4; bf.Height = 1; bf.DepthOrArraySize = 1; bf.MipLevels = 1; bf.SampleDesc.Count = 1; bf.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; D3D12_RANGE nr = { 0, 0 };
    for (int i = 0; i < TV_UP; i++) if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hu, D3D12_HEAP_FLAG_NONE, &bf, D3D12_RESOURCE_STATE_GENERIC_READ, NULL, &IID_ID3D12Resource, (void**)&s_tv_buf[i]))
        || FAILED(s_tv_buf[i]->lpVtbl->Map(s_tv_buf[i], 0, &nr, (void**)&s_tv_map[i]))) return 0;
    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {0}; sv.Format = td.Format; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
    D3D12_CPU_DESCRIPTOR_HANDLE ch; RSX_D3D12_CPU_HEAP_START(s_tv_heap)(s_tv_heap, &ch); dev->lpVtbl->CreateShaderResourceView(dev, s_tv_tex, &sv, ch);
    s_tv_state = 1; return 1;
}
static void tv_draw(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv, unsigned bbw, unsigned bbh, DXGI_FORMAT rtfmt)
{
    if (s_tv_a <= 0.0f || !s_tv_gen || !tv_init(dev, rtfmt)) return;
    D3D12_RESOURCE_BARRIER b = {0}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = s_tv_tex; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    if (s_tv_drawn != s_tv_gen) {   /* a new picture, 30 times a second: four buffers are 130 ms, longer than any frame waits */
        s_tv_k = (s_tv_k + 1) % TV_UP; D3D12_TEXTURE_COPY_LOCATION d = {0}, s = {0};
        AcquireSRWLockShared(&s_tv_lk); const int w = s_tv_w, h = s_tv_h; for (int j = 0; j < h; j++) memcpy(s_tv_map[s_tv_k] + (size_t)j * TV_MW * 4, s_tv_px + (size_t)j * w * 4, (size_t)w * 4); s_tv_drawn = s_tv_gen; ReleaseSRWLockShared(&s_tv_lk);
        if (!s_tv_fresh) { b.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE; b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST; cl->lpVtbl->ResourceBarrier(cl, 1, &b); }
        d.pResource = s_tv_tex; d.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; s.pResource = s_tv_buf[s_tv_k]; s.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        s.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM; s.PlacedFootprint.Footprint.Width = TV_MW; s.PlacedFootprint.Footprint.Height = TV_MH; s.PlacedFootprint.Footprint.Depth = 1; s.PlacedFootprint.Footprint.RowPitch = TV_MW * 4;
        cl->lpVtbl->CopyTextureRegion(cl, &d, 0, 0, 0, &s, NULL); s_tv_fresh = 0;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST; b.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE; cl->lpVtbl->ResourceBarrier(cl, 1, &b);
    }
    /* whole pixels, so the edges are clean */
    const float px[4] = { floorf(s_tv_r[0] * s_k + 0.5f), floorf(s_tv_r[1] * s_k + 0.5f), floorf(s_tv_r[2] * s_k + 0.5f), floorf(s_tv_r[3] * s_k + 0.5f) };
    const float k[8] = { px[0] * 2.0f / bbw - 1.0f, 1.0f - px[1] * 2.0f / bbh, px[2] * 2.0f / bbw - 1.0f, 1.0f - px[3] * 2.0f / bbh, (float)s_tv_w, (float)s_tv_h, s_tv_a, 0 };
    D3D12_VIEWPORT vp = { 0, 0, (float)bbw, (float)bbh, 0, 1 }; D3D12_RECT sc = { 0, 0, (LONG)bbw, (LONG)bbh }; D3D12_GPU_DESCRIPTOR_HANDLE gh; RSX_D3D12_GPU_HEAP_START(s_tv_heap)(s_tv_heap, &gh);
    cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv, FALSE, NULL); cl->lpVtbl->RSSetViewports(cl, 1, &vp); cl->lpVtbl->RSSetScissorRects(cl, 1, &sc); cl->lpVtbl->SetGraphicsRootSignature(cl, s_tv_rs);
    cl->lpVtbl->SetDescriptorHeaps(cl, 1, &s_tv_heap); cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 8, k, 0); cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 1, gh); cl->lpVtbl->SetPipelineState(cl, s_tv_pso);
    cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP); cl->lpVtbl->DrawInstanced(cl, 4, 1, 0, 0);
}
