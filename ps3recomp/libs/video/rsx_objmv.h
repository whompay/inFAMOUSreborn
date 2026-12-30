/* local, inFamous: motion vectors of moving objects for DLSS / FSR (rsx_dlss.cpp). Included by rsx_d3d12_backend.c.
 *
 * rsx_dlss.cpp works out every pixel's motion from the camera alone. For a car, a person or the train that is wrong, and the
 * upscaler then mixes them with a wrong place of the last picture: far away they turn into haze.
 *
 *   recording   om_note   each opaque scene draw's object matrix, with what tells the object apart (program, textures, size)
 *   hand-off    om_flip   the frame's notes go to the render thread
 *   replay      om_pass   an object found in the last frame at another place than the camera's movement explains is drawn once more,
 *                         only where it is visible (depth equal), into a buffer of its own that holds the motion in pixels
 *
 * The scene's programs place an object with c256..c259 (camera-relative) and project with c263..c266, or do both at once with
 * c263..c266. Either way one matrix per object; people's vertices come out of the SPU skinning, so they move as a whole here.
 * Draws of the picture lists (rsx_picdraw.h) never move and are not noted. OBJ_MV=1 on (off until it is proven safe: the first test, 2026-12-26, crashed), OBJ_MV_LOG=1 a line every 600 frames. */
typedef struct { u64 key; u32 slot; u8 batch, form; u16 pad; float m[12]; } OmNote;      /* m: three columns and the place; form 1: rows x, y, w of the whole matrix */
typedef struct { OmNote* v[2]; u32 n[2], cap[2]; } OmList;
#define OM_LISTS 64
#define OM_MAX 4096u                                        /* moving objects per frame */
#define OM_TAB 16384u
static OmList s_om_all[OM_LISTS]; static volatile LONG s_om_nl; static __thread OmList* t_om;
static int s_om_w; static u8 s_om_batch, s_om_last; static int s_om_present;
static __declspec(noinline) int om_init(void) { const char* e = getenv("OBJ_MV"); return s_om_state = e && *e == '1' && dlss_hooks_on() && rsx_dlss_collects(); }
static __forceinline int om_on(void) { return s_om_state < 0 ? om_init() : s_om_state; }

/* recording: any thread */
static __declspec(noinline) void om_note(const VPVSEntry* ve, const float (*c)[4], const D3D12DrawRecord* dr, u32 slot)
{
    if ((dr->cull & 0x8300u) != 0x8300u || dr->blend || !ve || !ve->cvalid || ve->crel || !om_on()) return;
    const u32 u = ve->cuse[8]; int form;
    if ((u >> 7 & 15u) != 15u) return;                      /* c263..c266 */
    if ((u & 15u) == 15u) { if (c[259][3] != 1.0f) return; form = 0; } else if (!(u & 8u)) form = 1; else return;
    OmList* L = t_om;
    if (!L) { const LONG i = InterlockedIncrement(&s_om_nl) - 1; if (i >= OM_LISTS) return; L = t_om = &s_om_all[i]; }
    const int w = s_om_w;
    if (L->n[w] == L->cap[w]) {
        const u32 cap = L->cap[w] ? L->cap[w] * 2u : 2048u; OmNote* const v = (OmNote*)realloc(L->v[w], cap * sizeof *v); if (!v) return;
        L->v[w] = v; L->cap[w] = cap; }
    OmNote* const n = &L->v[w][L->n[w]++];
    n->key = vc_mix(vc_mix((u64)ve->hash << 32 | dr->vertex_count, (u64)dr->tex[0].off << 32 | dr->tex[1].off), form);
    n->slot = slot; n->batch = s_om_batch; n->form = (u8)form;
    if (!form) for (int k = 0; k < 4; k++) { n->m[3 * k] = c[256 + k][0]; n->m[3 * k + 1] = c[256 + k][1]; n->m[3 * k + 2] = c[256 + k][2]; }
    else       for (int k = 0; k < 4; k++) { n->m[3 * k] = c[263 + k][0]; n->m[3 * k + 1] = c[263 + k][1]; n->m[3 * k + 2] = c[263 + k][3]; }
}
/* every recording thread and the render thread idle */
static void om_flip(int present)
{
    s_om_last = s_om_batch; s_om_present = present;
    if (!present) { s_om_batch++; return; }
    s_om_w ^= 1; s_om_batch = 0;
    for (int i = 0; i < OM_LISTS; i++) s_om_all[i].n[s_om_w] = 0;
}

/* ---- render thread ---- */
typedef struct { u64 key; float m[12]; u32 next; } OmObj;
typedef struct { u64 k; ID3D12PipelineState* p; volatile LONG st; ID3DBlob* vs; u32 lay, cull; int tex; } OmPso;   /* st: 0 being made, 1 ready, -1 no */
static OmObj* s_om_prev; static u32 s_om_np, s_om_capp, s_om_head[OM_TAB]; static OmObj* s_om_cur; static u32 s_om_capc;
static OmPso s_om_pso[256]; static int s_om_npso; static ID3DBlob* s_om_ps;
static ID3D12Resource *s_om_rt, *s_om_up; static u8* s_om_upp; static ID3D12DescriptorHeap *s_om_rtvh, *s_om_dsvh; static u32 s_om_rw, s_om_rh; static int s_om_bad;
static const char k_om_ps[] =
    "cbuffer O : register(b1) { row_major float4x4 P; float4 d; };\n"      /* this frame's clip space -> the last one's, for this object */
    "float2 main(float4 p : SV_Position) : SV_Target {\n"
    "  float2 c = p.xy - d.zw;\n"
    "  float4 q = mul(P, float4(c.x / d.x * 2.0 - 1.0, 1.0 - c.y / d.y * 2.0, p.z, 1.0));\n"
    "  if (q.w <= 1e-6) discard;\n"
    "  float2 n = q.xy / q.w;\n"
    "  return float2((n.x * 0.5 + 0.5) * d.x, (0.5 - n.y * 0.5) * d.y) - c;\n"
    "}\n";
static DWORD WINAPI om_pso_make(void* a)
{
    OmPso* const o = (OmPso*)a; D3D12_GRAPHICS_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd);
    D3D12_INPUT_ELEMENT_DESC il[16]; vl_input_layout(o->lay, il);
    pd.pRootSignature = s_d3d.vp_root_sig; pd.InputLayout.pInputElementDescs = il; pd.InputLayout.NumElements = 16;
    pd.VS.pShaderBytecode = o->vs->lpVtbl->GetBufferPointer(o->vs); pd.VS.BytecodeLength = o->vs->lpVtbl->GetBufferSize(o->vs);
    pd.PS.pShaderBytecode = s_om_ps->lpVtbl->GetBufferPointer(s_om_ps); pd.PS.BytecodeLength = s_om_ps->lpVtbl->GetBufferSize(s_om_ps);
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.DepthClipEnable = TRUE;
    pd.RasterizerState.CullMode = (o->cull & 1u) ? ((o->cull & 2u) ? D3D12_CULL_MODE_FRONT : D3D12_CULL_MODE_BACK) : D3D12_CULL_MODE_NONE;
    pd.RasterizerState.FrontCounterClockwise = (o->cull & 4u) ? TRUE : FALSE;
    { const u32 z = o->cull >> 30; if (z) { pd.RasterizerState.DepthBias = s_cz_units[z]; pd.RasterizerState.SlopeScaledDepthBias = s_cz_slope[z]; } }
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL; pd.SampleMask = UINT_MAX;
    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; pd.NumRenderTargets = 1; pd.RTVFormats[0] = DXGI_FORMAT_R16G16_FLOAT;
    pd.DSVFormat = DXGI_FORMAT_D24_UNORM_S8_UINT; pd.DepthStencilState.DepthEnable = TRUE; pd.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL; pd.SampleDesc.Count = 1;
    const HRESULT hr = s_d3d.device->lpVtbl->CreateGraphicsPipelineState(s_d3d.device, &pd, &IID_ID3D12PipelineState, (void**)&o->p);
    if (FAILED(hr)) fprintf(stderr, "[OBJ_MV] pipeline FAILED 0x%08lX%c", (unsigned long)hr, 10);
    o->vs->lpVtbl->Release(o->vs); o->vs = NULL;
    InterlockedExchange(&o->st, SUCCEEDED(hr) ? 1 : -1); return 0;
}
static ID3D12PipelineState* om_pso(const D3D12DrawRecord* dr)
{
    if (dr->vs_idx < 0 || dr->vs_idx >= s_d3d.vp_vs_n) return NULL;
    const VPVSEntry* const ve = &s_d3d.vp_vs[dr->vs_idx]; const u32 cull = dr->cull & 0xC0000007u;
    const u64 k = vc_mix((u64)ve->hash << 32 | dr->vlay, cull) | 1u;
    for (int i = 0; i < s_om_npso; i++) if (s_om_pso[i].k == k) return s_om_pso[i].st == 1 ? s_om_pso[i].p : NULL;
    if (s_om_npso == 256 || !ve->vs) return NULL;
    OmPso* const o = &s_om_pso[s_om_npso++]; memset(o, 0, sizeof *o); o->k = k; o->lay = dr->vlay; o->cull = cull;
    if (!ve->src || strstr(ve->src, "rsx_vtex0.")) { o->st = -1; return NULL; }          /* reads a texture: not bound here */
    o->vs = ve->vs; o->vs->lpVtbl->AddRef(o->vs);                                        /* a slot can get another program meanwhile */
    if (!QueueUserWorkItem(om_pso_make, o, WT_EXECUTELONGFUNCTION)) { o->vs->lpVtbl->Release(o->vs); o->st = -1; }
    return NULL;
}
static int om_resources(u32 w, u32 h)
{
    if (s_om_bad) return 0;
    if (s_om_rt && s_om_rw == w && s_om_rh == h) return 1;
    ID3D12Device* const dv = s_d3d.device; HRESULT hr = S_OK;
    if (!s_om_ps) { ID3DBlob* e = NULL; hr = cached_compile(k_om_ps, sizeof k_om_ps - 1, "obj_mv", NULL, NULL, "main", "ps_5_0", 0, 0, &s_om_ps, &e);
        if (e) { fprintf(stderr, "[OBJ_MV] %s%c", (const char*)e->lpVtbl->GetBufferPointer(e), 10); e->lpVtbl->Release(e); } }
    if (!s_om_up && SUCCEEDED(hr)) { s_om_up = sd_buffer((u64)OM_MAX * 256u * 3u, 1, (void**)&s_om_upp); if (!s_om_up) hr = E_FAIL; }
    if (!s_om_rtvh && SUCCEEDED(hr)) {
        D3D12_DESCRIPTOR_HEAP_DESC hd; memset(&hd, 0, sizeof hd); hd.NumDescriptors = 1; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hr = dv->lpVtbl->CreateDescriptorHeap(dv, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_om_rtvh); hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        if (SUCCEEDED(hr)) hr = dv->lpVtbl->CreateDescriptorHeap(dv, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_om_dsvh); }
    if (SUCCEEDED(hr)) {
        if (s_om_rt) { defer_release(s_om_rt); s_om_rt = NULL; }            /* frames still on their way read it */
        D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_DEFAULT; D3D12_RESOURCE_DESC rd; memset(&rd, 0, sizeof rd);
        rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; rd.Width = w; rd.Height = h; rd.DepthOrArraySize = 1; rd.MipLevels = 1; rd.Format = DXGI_FORMAT_R16G16_FLOAT; rd.SampleDesc.Count = 1;
        rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET; D3D12_CLEAR_VALUE cv; memset(&cv, 0, sizeof cv); cv.Format = rd.Format; cv.Color[0] = cv.Color[1] = 32768.0f;
        hr = dv->lpVtbl->CreateCommittedResource(dv, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, &cv, &IID_ID3D12Resource, (void**)&s_om_rt); }
    if (FAILED(hr)) { s_om_bad = 1; fprintf(stderr, "[OBJ_MV] off: no buffers (0x%08lX)%c", (unsigned long)hr, 10); return 0; }
    s_om_rw = w; s_om_rh = h;
    fprintf(stderr, "[OBJ_MV] moving objects get their own motion vectors (%ux%u)%c", w, h, 10);
    return 1;
}
static int om_inv3(const double* a, double* o)              /* rows */
{
    const double c0 = a[4] * a[8] - a[5] * a[7], c1 = a[5] * a[6] - a[3] * a[8], c2 = a[3] * a[7] - a[4] * a[6], det = a[0] * c0 + a[1] * c1 + a[2] * c2;
    if (!(fabs(det) > 1e-30)) return 0;
    const double r = 1.0 / det;
    o[0] = c0 * r; o[1] = (a[2] * a[7] - a[1] * a[8]) * r; o[2] = (a[1] * a[5] - a[2] * a[4]) * r;
    o[3] = c1 * r; o[4] = (a[0] * a[8] - a[2] * a[6]) * r; o[5] = (a[2] * a[3] - a[0] * a[5]) * r;
    o[6] = c2 * r; o[7] = (a[1] * a[6] - a[0] * a[7]) * r; o[8] = (a[0] * a[4] - a[1] * a[3]) * r;
    return 1;
}
/* prev = M (rows 3x4) of cur: the same point of the object, camera-relative, one frame earlier */
static int om_delta(const float* cur, const float* prev, double* M)
{
    double a[9], ai[9]; for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) a[3 * r + k] = cur[3 * k + r];
    if (!om_inv3(a, ai)) return 0;
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) M[4 * r + k] = prev[r] * ai[k] + prev[3 + r] * ai[3 + k] + prev[6 + r] * ai[6 + k];
        M[4 * r + 3] = prev[9 + r] - (M[4 * r] * cur[9] + M[4 * r + 1] * cur[10] + M[4 * r + 2] * cur[11]); }
    return 1;
}
static __forceinline u32 om_h(u64 k) { return (u32)((k ^ k >> 31) & (OM_TAB - 1u)); }
/* one draw of a moving object: its vertices, bound as the replay loop does it */
static int om_draw(ID3D12GraphicsCommandList* cl, const D3D12DrawRecord* dr, D3D12_VERTEX_BUFFER_VIEW* cur)
{
    D3D12_VERTEX_BUFFER_VIEW v; memset(&v, 0, sizeof v); v.StrideInBytes = VB_STRIDE_OF(dr);
    if (dr->vb_chunk == VC_CHUNK_ID) { u64 z = 0; ID3D12Resource* const r = vc_resource(&z); if (!r) return 0; v.BufferLocation = r->lpVtbl->GetGPUVirtualAddress(r); v.SizeInBytes = (UINT)z; }
    else {
        const u32 k = dr->vb_chunk < VP_MAX_CHUNKS ? dr->vb_chunk : 0;
        ID3D12Resource* const r = (s_vbm_use[k] && vbm_covered(k, dr->vb_byte_offset, (u64)dr->vb_byte_offset + (u64)dr->vertex_count * v.StrideInBytes)) ? s_vbm_use[k] : s_vpc_res[s_rf_parity][k];
        if (!r || dr->vb_byte_offset >= s_vp_max_verts * 256u) return 0;
        v.BufferLocation = r->lpVtbl->GetGPUVirtualAddress(r) + dr->vb_byte_offset; v.SizeInBytes = (r == s_vbm_use[k] ? (UINT)s_vbm_usz[k] : s_vp_max_verts * 256u) - dr->vb_byte_offset; }
    if (memcmp(&v, cur, sizeof v)) { cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &v); *cur = v; }
    ID3D12Resource* const ir = (s_ibm_use && vbm_covered(VP_MAX_CHUNKS, dr->ib_off, (u64)dr->ib_off + (u64)dr->index_count * 4u)) ? s_ibm_use : s_ib_res[s_rf_parity];
    const D3D12_INDEX_BUFFER_VIEW ib = { ir->lpVtbl->GetGPUVirtualAddress(ir) + dr->ib_off, dr->index_count * 4u, DXGI_FORMAT_R32_UINT };
    cl->lpVtbl->IASetIndexBuffer(cl, &ib); cl->lpVtbl->DrawIndexedInstanced(cl, dr->index_count, 1, 0, 0, 0);
    return 1;
}
/* before the upscaler: the motion buffer, or NULL */
static ID3D12Resource* om_pass(ID3D12GraphicsCommandList* cl)
{
    if (!om_on() || !s_om_present || !s_d3d.vp_fpcb) return NULL;
    const u64 t0 = __rdtsc(); const int w = s_om_w ^ 1;
    float cam[16], pcam[16], d[3], jw[4]; ID3D12Resource* z = NULL;
    const int ok = rsx_dlss_objmv_state(cam, pcam, d, jw);
    /* this frame's objects, camera-relative */
    u32 total = 0; for (int i = 0; i < OM_LISTS; i++) total += s_om_all[i].n[w];
    if (total > s_om_capc) { OmObj* const v = (OmObj*)realloc(s_om_cur, (size_t)total * 2u * sizeof *v); if (!v) return NULL; s_om_cur = v; s_om_capc = total * 2u; }
    double A[9], Ai[9]; int cok = 0;
    if (ok & 1) { static const int rw[3] = { 0, 1, 3 }; for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) A[3 * r + k] = cam[4 * rw[r] + k]; cok = om_inv3(A, Ai); }
    u32 n = 0, moving = 0, drawn = 0, wait = 0, found = 0; double inv[16], pc[16];
    D3D12_VERTEX_BUFFER_VIEW vb; memset(&vb, 0, sizeof vb); ID3D12PipelineState* cp = NULL;
    int go = ok == 3 && s_om_np && s_rf_parity >= 0 && s_rf_parity < 3 && rsx_dlss_objmv_inverse(cam, inv);
    if (go && !om_resources((u32)jw[0], (u32)jw[1])) return NULL;      /* first: the pipelines are made from its shader */
    for (int i = 0; i < 16; i++) pc[i] = pcam[i];
    for (int i = 0; i < OM_LISTS; i++) for (u32 j = 0; j < s_om_all[i].n[w]; j++) {
        const OmNote* const q = &s_om_all[i].v[w][j]; OmObj* const o = &s_om_cur[n];
        if (q->form) {                                      /* camera x object: take the camera out */
            if (!cok) continue;
            for (int k = 0; k < 4; k++) { const double x = q->m[3 * k] - (k == 3 ? cam[3] : 0.0f), y = q->m[3 * k + 1] - (k == 3 ? cam[7] : 0.0f), v = q->m[3 * k + 2] - (k == 3 ? cam[15] : 0.0f);
                for (int r = 0; r < 3; r++) o->m[3 * k + r] = (float)(Ai[3 * r] * x + Ai[3 * r + 1] * y + Ai[3 * r + 2] * v); }
        } else memcpy(o->m, q->m, sizeof o->m);
        o->key = q->key; n++;
        if (!go) continue;
        const float ex = o->m[9] + d[0], ey = o->m[10] + d[1], ez = o->m[11] + d[2]; const OmObj* best = NULL; float bd = 200.0f * 200.0f;
        for (u32 h = s_om_head[om_h(q->key)]; h; h = s_om_prev[h - 1].next) { const OmObj* const p = &s_om_prev[h - 1]; if (p->key != q->key) continue;
            const float x = p->m[9] - ex, y = p->m[10] - ey, y2 = p->m[11] - ez, s = x * x + y * y + y2 * y2; if (s < bd) { bd = s; best = p; } }
        if (!best) continue;
        found++;
        float rot = 0; for (int k = 0; k < 9; k++) rot += fabsf(best->m[k] - o->m[k]);
        if (bd < 0.36f && rot < 0.004f) continue;           /* where the camera's movement puts it: 0.6 cm */
        moving++;
        if (q->batch != s_om_last || moving > OM_MAX) continue;
        const D3D12DrawRecord* dr = &s_rf_draws[q->slot]; ID3D12PipelineState* const p = om_pso(dr); if (!p) { wait++; continue; }
        double M[16] = { 0 }, T[16]; if (!om_delta(o->m, best->m, M)) continue;
        M[15] = 1.0;
        if (!drawn) {                                       /* the first one */
            if (!(z = rsx_dlss_objmv_depth(cl))) return NULL;
            D3D12_RESOURCE_BARRIER b; memset(&b, 0, sizeof b); b.Transition.pResource = s_om_rt; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE; b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET; cl->lpVtbl->ResourceBarrier(cl, 1, &b);
            D3D12_CPU_DESCRIPTOR_HANDLE rh, dh; RSX_D3D12_CPU_HEAP_START(s_om_rtvh)(s_om_rtvh, &rh); RSX_D3D12_CPU_HEAP_START(s_om_dsvh)(s_om_dsvh, &dh);
            D3D12_DEPTH_STENCIL_VIEW_DESC dd; memset(&dd, 0, sizeof dd); dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            if (rsx_dlss_watching()) dd.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH | D3D12_DSV_FLAG_READ_ONLY_STENCIL;   /* rsx_dlss_objmv_depth */
            s_d3d.device->lpVtbl->CreateRenderTargetView(s_d3d.device, s_om_rt, NULL, rh); s_d3d.device->lpVtbl->CreateDepthStencilView(s_d3d.device, z, &dd, dh);
            const float none[4] = { 32768.0f, 32768.0f, 0, 0 }; cl->lpVtbl->ClearRenderTargetView(cl, rh, none, 0, NULL); cl->lpVtbl->OMSetRenderTargets(cl, 1, &rh, FALSE, &dh);
            const D3D12_RECT sc = { 0, 0, (LONG)jw[0], (LONG)jw[1] }; cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
            cl->lpVtbl->SetGraphicsRootSignature(cl, s_d3d.vp_root_sig); cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); }
        for (int r = 0; r < 4; r++) for (int k = 0; k < 4; k++) T[4 * r + k] = M[4 * r] * inv[k] + M[4 * r + 1] * inv[4 + k] + M[4 * r + 2] * inv[8 + k] + M[4 * r + 3] * inv[12 + k];
        const u32 at = ((u32)s_rf_parity * OM_MAX + moving - 1u) * 256u; float* const cb = (float*)(s_om_upp + at);
        for (int r = 0; r < 4; r++) for (int k = 0; k < 4; k++) cb[4 * r + k] = (float)(pc[4 * r] * T[k] + pc[4 * r + 1] * T[4 + k] + pc[4 * r + 2] * T[8 + k] + pc[4 * r + 3] * T[12 + k]);
        memcpy(cb + 16, jw, 16);
        const D3D12_VIEWPORT vp = { 0, 0, jw[0], jw[1], dr->zmin, dr->zmax > 0.0f || dr->zmin > 0.0f ? dr->zmax : 1.0f }; cl->lpVtbl->RSSetViewports(cl, 1, &vp);
        cl->lpVtbl->SetGraphicsRootConstantBufferView(cl, 0, vcb_gpu(s_rf_parity, q->slot));
        cl->lpVtbl->SetGraphicsRootConstantBufferView(cl, 2, s_om_up->lpVtbl->GetGPUVirtualAddress(s_om_up) + at);
        /* the draws right behind it with the same constants belong to the object too */
        for (u32 s = q->slot; s < MAX_DRAWS && dr->vcb_slot == q->slot && dr->is_vp && !dr->is_clear && dr->ib_stamp == s_rf_frame_no && dr->index_count; dr = &s_rf_draws[++s]) {
            if ((dr->cull & 0x8300u) != 0x8300u || dr->blend) continue;
            ID3D12PipelineState* const p2 = om_pso(dr); if (!p2) { wait++; continue; }
            if (p2 != cp) { cl->lpVtbl->SetPipelineState(cl, p2); cp = p2; }
            drawn += (u32)om_draw(cl, dr, &vb); }
        if (!drawn) drawn = 1;                              /* the target is bound: nothing drawn is a cleared buffer */
    }
    if (drawn) { D3D12_RESOURCE_BARRIER b; memset(&b, 0, sizeof b); b.Transition.pResource = s_om_rt; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET; b.Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE; cl->lpVtbl->ResourceBarrier(cl, 1, &b); }
    /* this frame's objects become the last one's */
    { OmObj* const t = s_om_prev; const u32 c = s_om_capp; s_om_prev = s_om_cur; s_om_capp = s_om_capc; s_om_cur = t; s_om_capc = c; }
    s_om_np = (ok & 1) ? n : 0; memset(s_om_head, 0, sizeof s_om_head);
    for (u32 i = 0; i < s_om_np; i++) { u32* const h = &s_om_head[om_h(s_om_prev[i].key)]; s_om_prev[i].next = *h; *h = i + 1u; }
    { static int lg = -1; static u32 fr; static u64 tt, sn, sm, sd, sw; if (lg < 0) lg = getenv("OBJ_MV_LOG") != NULL;
      tt += __rdtsc() - t0; sn += n; sm += moving; sd += drawn; sw += wait;
      if (++fr == 600u) { if (lg) fprintf(stderr, "[OBJ_MV] per frame: %.0f noted, last one %u found again, %.1f moving, %.1f draws, %.2f waiting, %.0f kcycles; %d pipelines%c",
                                          sn / 600.0, found, sm / 600.0, sd / 600.0, sw / 600.0, tt / 600000.0, s_om_npso, 10); fr = 0; tt = sn = sm = sd = sw = 0; } }
    return drawn ? s_om_rt : NULL;
}
