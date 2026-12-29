/* rsx_hide.inl (part of rsx_dlss.cpp) -- the finished picture's depth as HIDE_W x HIDE_H tiles, for ps3_hide.h */
#include "ps3emu/ps3_hide.h"
extern "C" {
ps3_hide_pic* volatile g_hide_pic = nullptr;
volatile int g_hide_on = 0, g_hide_rest = 0;   /* rest: the card is the limit, less work for the CPU would not help (rsx_hide_load) */
int g_hide_check = 0; volatile int g_hide_mode = 0;
volatile long g_hide_st[8], g_hide_kind[4], g_hide_old[4];
ps3_hide_pic g_hide_hist[HIDE_HIST]; ps3_hide_key g_hide_key[HIDE_HIST]; volatile int g_hide_hist_on = 0;       /* HIDE_KEEP=0: no kept pictures */
uint32_t ps3_hide_ms(void) { return GetTickCount() | 1u; }
int g_hide_glass = 0;                        /* 1 = the coming first pane of glass wants rsx_hide_glass */
extern volatile int g_lab_sw;
}
PORT_LOCAL_NS {
int s_hd_init = 0, s_hd_log = 0;
std::mutex s_hd_mx;
/* the views with an eye that a frame's jobs saw: mostly the player's, at some places a second one. The finished picture's own matrix
 * says which of them it was (hd_picture) */
struct HdCams { volatile int n; ps3_hide_cam c[4]; };
HdCams s_hd_cur, s_hd_last, s_hd_older, s_hd_ring[32]; volatile uint32_t s_hd_ser = 0, s_hd_rfr[32];
/* the view of that frame that stands nearest to p: the same view, a frame or two on */
const float* hd_near(const HdCams& s, const float* p)
{
    const float* r = nullptr; float bd = 1e30f;
    for (int i = 0; i < s.n; i++) { const float* q = s.c[i].pos; const float d = (q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2]); if (d < bd) { bd = d; r = q; } }
    return r;
}
/* how well view q agrees with the picture's four sides (1 = the same direction) */
float hd_agree(const ps3_hide_pic* p, const ps3_hide_cam& q)
{
    float w = 1.f; for (int s = 0; s < 4; s++) { float b = -1.f; for (int k = 0; k < 4; k++) b = (std::max)(b, hide_dot(p->n[s], q.n[k])); w = (std::min)(w, b); }
    return w;
}
ps3_hide_pic s_hd_pic[HIDE_PICS]; uint32_t s_hd_pi = 0;
ID3D12RootSignature* s_hd_rs = nullptr; ID3D12PipelineState *s_hd_pso = nullptr, *s_hd_pso1 = nullptr; int s_hd_same = 0; uint32_t s_hd_sn = 0, s_hd_sbad = 0;   /* HIDE_SAME=1 (test): both shaders, compared */ ID3D12DescriptorHeap* s_hd_heap = nullptr;
ID3D12Resource *s_hd_buf = nullptr, *s_hd_rb = nullptr; UINT s_hd_inc = 0; const uint8_t* s_hd_map = nullptr;
struct { int used; uint32_t exec, frame; float cam[16]; } s_hd_slot[4]; uint32_t s_hd_exec = 0, s_hd_si = 0;
uint32_t s_hd_miss[4];                       /* frames without: camera, matching planes; pictures; with a depth from before the glass */
const UINT HD_BYTES = HIDE_W * HIDE_H * 8;
const char* kHide =
    "cbuffer K : register(b0) { uint2 dim; uint2 grid; uint at; uint mov; };\n"
    "Texture2D<float> z : register(t0); Texture2D<float2> om : register(t1); RWByteAddressBuffer o : register(u0); SamplerState s : register(s0);\n"
    "[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) {\n"
    "  if (any(id.xy >= grid)) return;\n"
    "  const uint2 a = id.xy * dim / grid, b = ((id.xy + 1) * dim + grid - 1) / grid;\n"
    "  float hi = 0, lo = 1;\n"
    "#ifdef FOUR\n"          /* four pixels a read; the last read of a row or column is moved back so that it stays inside the tile */
    "  float2 q; om.GetDimensions(q.x, q.y); q = 1.0 / q; const float2 p = 1.0 / float2(dim); float4 H = 0, L = 1;\n"
    "  for (uint y = a.y; y < b.y; y += 2) for (uint x = a.x; x < b.x; x += 2) {\n"
    "    const float2 c = float2(min(uint2(x, y), b - 2) + 1);\n"
    "    const float4 v = z.GatherRed(s, c * p); float4 h = v; if (mov) h = om.GatherRed(s, c * q) < 16384 ? 1 : v;\n"
    "    H = max(H, h); L = min(L, v); }\n"
    "  hi = max(max(H.x, H.y), max(H.z, H.w)); lo = min(min(L.x, L.y), min(L.z, L.w));\n"
    "#else\n"
    "  for (uint y = a.y; y < b.y; y++) for (uint x = a.x; x < b.x; x++) { const float v = z.Load(int3(x, y, 0)); hi = max(hi, mov && om.Load(int3(x, y, 0)).x < 16384 ? 1 : v); lo = min(lo, v); }\n"
    "#endif\n"
    "  o.Store2(at + (id.y * grid.x + id.x) * 8, asuint(float2(hi, lo)));\n"
    "}\n";
int hd_build()
{
    static int tried = 0; if (s_hd_map) return 1; if (tried) return 0; tried = 1;
    D3D12_DESCRIPTOR_RANGE r = {}; r.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; r.NumDescriptors = 2;
    D3D12_ROOT_PARAMETER p[3] = {};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[0].Constants.Num32BitValues = 6;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[1].DescriptorTable.NumDescriptorRanges = 1; p[1].DescriptorTable.pDescriptorRanges = &r;
    p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    D3D12_STATIC_SAMPLER_DESC sm = {}; sm.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT; sm.AddressU = sm.AddressV = sm.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP; sm.MaxLOD = 0.0f;
    sm.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS; sm.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC rd = {}; rd.NumParameters = 3; rd.pParameters = p; rd.NumStaticSamplers = 1; rd.pStaticSamplers = &sm;
    ID3DBlob *sig = nullptr, *err = nullptr, *cs = nullptr;
    if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err))) return 0;
    HRESULT hr = s_dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&s_hd_rs)); sig->Release();
    if (FAILED(hr)) return 0;
    { const char* e = getenv("HIDE_SAME"); s_hd_same = e && *e == '1'; }
    const D3D_SHADER_MACRO four[] = { { "FOUR", "1" }, { nullptr, nullptr } };
    for (int k = 0; k <= s_hd_same; k++) {
    if (FAILED(D3DCompile(kHide, strlen(kHide), "hide", k ? nullptr : four, nullptr, "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &cs, &err))) {
        if (err) fprintf(stderr, "[HIDE] shader: %s%c", (const char*)err->GetBufferPointer(), 10); return 0; }
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = s_hd_rs; pd.CS.pShaderBytecode = cs->GetBufferPointer(); pd.CS.BytecodeLength = cs->GetBufferSize();
    hr = s_dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(k ? &s_hd_pso1 : &s_hd_pso)); cs->Release(); if (FAILED(hr)) return 0; }
    D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = 8; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(s_dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&s_hd_heap)))) return 0;
    s_hd_inc = s_dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    D3D12_HEAP_PROPERTIES hp = {}; D3D12_RESOURCE_DESC bd = {};
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = HD_BYTES * 8;   /* 4..7: HIDE_SAME */
    bd.Height = 1; bd.DepthOrArraySize = 1; bd.MipLevels = 1; bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    hp.Type = D3D12_HEAP_TYPE_READBACK;
    if (FAILED(s_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&s_hd_rb)))) return 0;
    hp.Type = D3D12_HEAP_TYPE_DEFAULT; bd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    if (FAILED(s_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&s_hd_buf)))) return 0;
    void* m = nullptr; if (FAILED(s_hd_rb->Map(0, nullptr, &m)) || !m) return 0;
    s_hd_map = (const uint8_t*)m;
    fprintf(stderr, "[HIDE] on: scenery behind the last picture is left out (HIDE_LAST=0 = off)%c", 10);
    return 1;
}
#include "rsx_hide_build.h"
/* HIDE_CHECK: does the picture show something farther than all of the box where the box is? Tiles well inside its outline only:
 * the middle half of its rectangle. Says how many such tiles; the first ones go to the log */
int hd_open(const ps3_hide_pic* p, const float* t2, const float* b, uint32_t frame, int by)
{
    const float *W = p->m + 12, A = hide_dot(p->m + 8, W) / hide_dot(W, W), B = p->m[11] - A * p->m[15];
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, fr = 0.f;
    for (int k = 0; k < 8; k++) {
        const float r[3] = { b[k & 1 ? 3 : 0] - p->pos[0], b[k & 2 ? 4 : 1] - p->pos[1], b[k & 4 ? 5 : 2] - p->pos[2] }, w = hide_dot(W, r) + p->m[15]; if (w < 50.f) return 0;
        const float x = ((hide_dot(p->m, r) + p->m[3]) / w * 0.5f + 0.5f) * HIDE_W, y = (0.5f - (hide_dot(p->m + 4, r) + p->m[7]) / w * 0.5f) * HIDE_H;
        x0 = (std::min)(x0, x); x1 = (std::max)(x1, x); y0 = (std::min)(y0, y); y1 = (std::max)(y1, y); fr = (std::max)(fr, w);
    }
    const float qx = (x1 - x0) * 0.25f, qy = (y1 - y0) * 0.25f; int n = 0, all = 0;
    for (int j = (std::max)(0, (int)(y0 + qy)); j <= (std::min)(HIDE_H - 1, (int)(y1 - qy)); j++) for (int i = (std::max)(0, (int)(x0 + qx)); i <= (std::min)(HIDE_W - 1, (int)(x1 - qx)); i++) {
        const float z = t2[(j * HIDE_W + i) * 2 + 1], w = B / (z - A); all++; if (z >= 0.999999f || w > fr * 1.01f + 5.f) n++; }
    static int lg = 0; if (n && lg < 60) { lg++; fprintf(stderr, "[HIDE] open: frame %u by %d box %.0f %.0f %.0f - %.0f %.0f %.0f, tiles %.1f-%.1f %.1f-%.1f, %d of %d open, up to %.0f away%c", frame, by, b[0], b[1], b[2], b[3], b[4], b[5], x0, x1, y0, y1, n, all, fr, 10); }
    return n;
}
/* this picture is kept too, unless there is a recent one from the same place with the same view */
int s_hd_keep = 1; uint32_t s_hd_hi = 0;
void hd_keep(const ps3_hide_pic* p, const float* t2, const float* cam, const ps3_hide_cam& c)
{
    static float* mem = nullptr;
    if (!s_hd_keep) return;
    if (!mem) { mem = (float*)VirtualAlloc(nullptr, (size_t)HIDE_HIST * HIDE_PX * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); if (!mem) { s_hd_keep = 0; return; }
        for (int i = 0; i < HIDE_HIST; i++) hd_place(&g_hide_hist[i], mem + (size_t)i * HIDE_PX, nullptr, nullptr); }
    const uint32_t now = ps3_hide_ms();
    for (int i = 0; i < HIDE_HIST; i++) {
        const ps3_hide_key* h = &g_hide_key[i]; if (!h->ms || now - h->ms > 1000) continue;
        const float d[3] = { h->pos[0] - c.pos[0], h->pos[1] - c.pos[1], h->pos[2] - c.pos[2] };
        /* 12 cm, 3 degrees: turning fast it moves 15 cm a frame, a turn around Cole is about 25 m = up to 200 pictures */
        if (hide_dot(d, d) < 144.f && hd_agree(&g_hide_hist[i], c) > 0.9986f) return;
    }
    g_hide_key[(s_hd_hi + HIDE_DEAD) % HIDE_HIST].ms = 0;       /* a job may still read it: its memory comes up only HIDE_DEAD pictures later */
    const uint32_t at = s_hd_hi++ % HIDE_HIST; ps3_hide_pic* h = &g_hide_hist[at]; g_hide_key[at].ms = 0;
    hd_planes(h, cam, c); memcpy(h->pos, c.pos, 12); h->frame = p->frame; h->t = p->t;
    hd_tiles_round(h, t2);
    memcpy(g_hide_key[at].pos, c.pos, 12);
    std::atomic_thread_fence(std::memory_order_release);
    g_hide_key[at].ms = now; g_hide_hist_on = 1;
}
struct HdNote { uint32_t frame; volatile long n; float b[16384][6]; uint8_t by[16384]; } s_hd_note[8];
void hd_picture(const float* t2, const float* cam, uint32_t frame)
{
    static float m_lv[HIDE_PICS][HIDE_PX], m_fr[HIDE_PICS][HIDE_PX], m_raw[HIDE_PICS][HIDE_W * HIDE_H];
    const int pi = (int)(++s_hd_pi % HIDE_PICS); ps3_hide_pic* p = &s_hd_pic[pi]; if (!p->lv[0]) hd_place(p, m_lv[pi], m_fr[pi], m_raw[pi]);
    p->frame = frame;
    const HdCams& S = s_hd_ring[frame & 31u];
    if (s_hd_rfr[frame & 31u] != frame || !S.n) { s_hd_miss[0]++; g_hide_pic = nullptr; return; }
    float worst = hd_planes(p, cam, S.c[0]); int at = 0;
    for (int i = 1; i < S.n; i++) { const float w = hd_agree(p, S.c[i]); if (w > worst) { worst = w; at = i; } }
    const ps3_hide_cam c = S.c[at]; memcpy(p->pos, c.pos, 12);
    if (s_hd_log > 1) { static int n = 0; if (n++ % 200 == 0) { fprintf(stderr, "[HIDE] frame %u worst %.7f;", frame, worst);
        for (int d = -4; d <= 4; d++) { const HdCams& q = s_hd_ring[(frame + d) & 31u]; for (int i = 0; i < q.n; i++) fprintf(stderr, " %+d:%.6f", d, hd_agree(p, q.c[i])); }
        for (int i = 0; i < S.n; i++) fprintf(stderr, " | eye %.0f %.0f %.0f%s", S.c[i].pos[0], S.c[i].pos[1], S.c[i].pos[2], i == at ? " <-" : "");
        fprintf(stderr, "%c", 10); } }
    if (worst < 0.999995f) { s_hd_miss[1]++; g_hide_pic = nullptr; return; }
    float most[3]; { std::lock_guard<std::mutex> lk(s_hd_mx); const float *a = hd_near(s_hd_cur, c.pos), *b = hd_near(s_hd_last, c.pos); if (!a) { a = b; b = hd_near(s_hd_older, c.pos); }   /* now, and a frame before */
        if (!a) a = c.pos; if (!b) b = a; hd_most(c.pos, a, b, most); }
    hd_tiles(p, t2, most);
    p->t = (int64_t)GetTickCount64(); s_hd_miss[2]++;
    std::atomic_thread_fence(std::memory_order_release);
    g_hide_pic = p;
    hd_keep(p, t2, cam, c);
    if (g_hide_check > 1) {   /* HIDE_CHECK=2: this frame's picture, camera and boxes into hide_<n>.bin for an offline test */
        HdNote& N = s_hd_note[frame & 7u]; static int k = 0; static uint64_t t0 = 0;
        if (N.frame == frame && N.n > 500 && GetTickCount64() - t0 > 700 && k < 40) { t0 = GetTickCount64(); char f[64]; snprintf(f, sizeof f, "%s_%02d.bin", getenv("HIDE_DUMP") ? getenv("HIDE_DUMP") : "hide", k++);
            if (FILE* o = fopen(f, "wb")) { const int h[4] = { HIDE_W, HIDE_H, (int)(N.n < 16384 ? N.n : 16384), (int)frame }; fwrite(h, 4, 4, o); fwrite(cam, 4, 16, o); fwrite(&c, 1, sizeof c, o); fwrite(t2, 8, HIDE_W * HIDE_H, o); fwrite(N.b, 24, h[2], o); fclose(o); } }
        return;
    }
    if (g_hide_check) {   /* boxes left out in this very frame, against this very frame's picture */
        HdNote& N = s_hd_note[frame & 7u]; ps3_hide_one v; v.p = p; v.closed = 15;
        v.tx = p->m[3] - hide_dot(p->m, p->pos); v.ty = p->m[7] - hide_dot(p->m + 4, p->pos); v.tw = p->m[15] - hide_dot(p->m + 12, p->pos);
        if (N.frame == frame) for (long i = 0; i < N.n && i < 16384; i++) {
            g_hide_st[4]++; const float* b = N.b[i];
            if (!ps3_hide_box1(&v, _mm_setr_ps(b[0], b[1], b[2], 0), _mm_setr_ps(b[3], b[4], b[5], 0), 0.0f, 1)) { g_hide_st[5]++; if (hd_open(p, t2, b, frame, N.by[i])) g_hide_st[7]++; }
        }
    }
}
} // namespace
extern "C" {
unsigned rsx_reflex_frame_now(void);
void ps3_hide_cam_now(const ps3_hide_cam* c)
{
    const auto known = [c] { for (int i = s_hd_cur.n - 1; i >= 0; i--) if (!memcmp((const void*)c, (const void*)&s_hd_cur.c[i], offsetof(ps3_hide_cam, serial))) return true; return false; };
    if (known()) return;
    std::lock_guard<std::mutex> lk(s_hd_mx);
    const int n = s_hd_cur.n; if (n >= 4 || known()) return;
    s_hd_cur.c[n] = *c; s_hd_cur.c[n].serial = ++s_hd_ser; std::atomic_thread_fence(std::memory_order_release); s_hd_cur.n = n + 1;
}
void ps3_hide_flip(uint32_t frame)
{
    if (!g_hide_on) return;
    std::lock_guard<std::mutex> lk(s_hd_mx);
    if (s_hd_cur.n) { memcpy((void*)&s_hd_older, (const void*)&s_hd_last, sizeof s_hd_last); memcpy((void*)&s_hd_last, (const void*)&s_hd_cur, sizeof s_hd_cur); s_hd_cur.n = 0; }   /* a frame without such a job: the views stay */
    s_hd_rfr[frame & 31u] = 0xFFFFFFFFu; memcpy((void*)&s_hd_ring[frame & 31u], (const void*)&s_hd_last, sizeof s_hd_last); s_hd_rfr[frame & 31u] = frame;
}
static int hd_off(void) { return !g_hide_on || g_hide_rest || (g_lab_sw & 2048); }
int ps3_hide_usable(const ps3_hide_pic* p, const float* pos)
{
    if (hd_off() || (g_lab_sw & 1024)) return 0;
    if ((int64_t)GetTickCount64() - p->t > 150) return 0;
    return !pos || hd_fits(p, pos);
}
void ps3_hide_note(const float* mn, const float* mx, int by)
{
    const uint32_t f = rsx_reflex_frame_now(); HdNote& N = s_hd_note[f & 7u];
    if (N.frame != f) { std::lock_guard<std::mutex> lk(s_hd_mx); if (N.frame != f) { N.n = 0; N.frame = f; } }
    const long i = InterlockedIncrement(&N.n) - 1; if (i < 16384) { memcpy(N.b[i], mn, 12); memcpy(N.b[i] + 3, mx, 12); N.by[i] = (uint8_t)by; }
}
static void hd_init(void)
{
    if (!s_hd_init) { s_hd_init = 1; const char* e = getenv("HIDE_LAST"); g_hide_on = !(e && *e == '0'); e = getenv("HIDE_LOG"); s_hd_log = e ? atoi(e) : 0; e = getenv("HIDE_CHECK"); g_hide_check = e ? atoi(e) : 0; e = getenv("HIDE_MODE"); g_hide_mode = e ? atoi(e) : 0; e = getenv("HIDE_KEEP"); s_hd_keep = !(e && *e == '0'); g_hide_glass = g_hide_on; }
}
void ps3_hide_set(int on) { hd_init(); g_hide_on = on != 0; }      /* the menu; the picture in use goes stale by itself */
/* a helper thread makes the tiles ready: 0.2 to 1.2 ms, most of it while the camera turns, when the render thread has the least time */
static volatile long s_hd_busy = -1;                    /* the slot it reads */
static void hd_work(int best)
{
    LARGE_INTEGER a, b, f; QueryPerformanceCounter(&a);
    if (s_hd_same) { const uint32_t *x = (const uint32_t*)(s_hd_map + best * HD_BYTES), *y = (const uint32_t*)(s_hd_map + (best + 4) * HD_BYTES); int d = 0; for (int i = 0; i < HIDE_W * HIDE_H * 2; i++) d += x[i] != y[i];
        s_hd_sn++; s_hd_sbad += d; if (s_hd_sn % 500 == 0) fprintf(stderr, "[HIDE] same: %u pictures, %u numbers differ%c", s_hd_sn, s_hd_sbad, 10); }
    hd_picture((const float*)(s_hd_map + best * HD_BYTES), s_hd_slot[best].cam, s_hd_slot[best].frame);
    if (s_hd_log) {
        static double ms = 0; static int n = 0; static long o[8]; static uint32_t om[4]; static uint64_t t0 = 0; QueryPerformanceCounter(&b); QueryPerformanceFrequency(&f);
        ms += (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)f.QuadPart; n++;
        const uint64_t t = GetTickCount64();
        if (t - t0 > 2000) {
            long c[8]; for (int i = 0; i < 8; i++) { c[i] = g_hide_st[i] - o[i]; o[i] = g_hide_st[i]; }
            uint32_t m[4]; for (int i = 0; i < 4; i++) { m[i] = s_hd_miss[i] - om[i]; om[i] = s_hd_miss[i]; }
            static long ok_[4], oo[4]; double kd[4]; for (int i = 0; i < 4; i++) { kd[i] = (double)(g_hide_kind[i] - ok_[i]) / n; ok_[i] = g_hide_kind[i]; }
            fprintf(stderr, "[HIDE] %.0f pictures/s (%u ok, %u no camera, %u other camera, %u before glass%s), %.3f ms each; per picture: %.0f boxes asked, %.0f hidden, jobs %.1f with, %.1f without (sun %.1f + %.1f, eye %.1f + %.1f with blockers); checked %ld, visible after all %ld, of these open %ld; no margins %.0f; kept pictures: %.1f jobs with one, %.1f with two, %.0f hidden, %.0f refused%c",
                n * 1000.0 / (double)(t - t0), m[2], m[0], m[1], m[3], s_watch ? ", no upscaler" : "", ms / n, (double)c[0] / n, (double)c[1] / n, (double)c[2] / n, (double)c[3] / n, kd[0], kd[1], kd[2], kd[3], c[4], c[5], c[7], (double)c[6] / n, (double)(g_hide_old[2] - oo[2]) / n, (double)(g_hide_old[3] - oo[3]) / n, (double)(g_hide_old[0] - oo[0]) / n, (double)(g_hide_old[1] - oo[1]) / n, 10);
            for (int i = 0; i < 4; i++) oo[i] = g_hide_old[i];
            t0 = t; n = 0; ms = 0;
        }
    }
}
static DWORD WINAPI hd_thread(void* ev) { for (;;) { WaitForSingleObject((HANDLE)ev, INFINITE); const long k = s_hd_busy; if (k >= 0) { hd_work((int)k); InterlockedExchange(&s_hd_busy, -1); } } }
/* render thread: a list starts / the lists before this one have run on the card */
void rsx_hide_exec(void)
{
    hd_init();
    s_hd_exec++;
}
void rsx_hide_ready(void)
{
    if (!g_hide_on || !s_hd_map || s_hd_busy >= 0) return;      /* still at the one before: next time */
    int best = -1;
    for (int i = 0; i < 4; i++) if (s_hd_slot[i].used && s_hd_slot[i].exec != s_hd_exec) { if (best < 0 || (int32_t)(s_hd_slot[i].exec - s_hd_slot[best].exec) > 0) best = i; }
    if (best < 0) return;
    for (int i = 0; i < 4; i++) if (s_hd_slot[i].exec != s_hd_exec) s_hd_slot[i].used = 0;
    static HANDLE ev = nullptr; static int tried = 0;
    if (!tried) { tried = 1; const char* e = getenv("HIDE_THREAD"); if (!(e && *e == '0')) ev = CreateEventA(nullptr, FALSE, FALSE, nullptr);
        if (ev) { HANDLE t = CreateThread(nullptr, 0, hd_thread, ev, 0, nullptr); if (t) { SetThreadPriority(t, THREAD_PRIORITY_ABOVE_NORMAL); CloseHandle(t); } else { CloseHandle(ev); ev = nullptr; } } }
    if (!ev) { hd_work(best); return; }
    InterlockedExchange(&s_hd_busy, best); SetEvent(ev);
}
/* render thread, right before the frame's first see-through surface that writes depth (panes of glass; the game draws them after
 * everything solid): what lies behind it can be seen, so the tiles come from the depth as it is now */
void rsx_hide_glass(ID3D12GraphicsCommandList* cl, ID3D12Resource* z, uint32_t* zstate)
{
    if (hd_off() || !s_dev || !cl || !z || s_exec.qualifying < 50) return;
    const D3D12_RESOURCE_DESC d = z->GetDesc();
    if (!s_hd_gz || s_hd_gw != (uint32_t)d.Width || s_hd_gh != d.Height) {
        if (s_hd_gz) rsx_late_wait();
        release(s_hd_gz); s_hd_gz = make_tex(DXGI_FORMAT_R24G8_TYPELESS, (uint32_t)d.Width, d.Height, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        if (!s_hd_gz) return;
        s_hd_gst = D3D12_RESOURCE_STATE_DEPTH_WRITE; s_hd_gw = (uint32_t)d.Width; s_hd_gh = d.Height;
    }
    D3D12_RESOURCE_STATES st = (D3D12_RESOURCE_STATES)*zstate; const D3D12_RESOURCE_STATES orig = st;
    barrier(cl, z, st, D3D12_RESOURCE_STATE_COPY_SOURCE); barrier(cl, s_hd_gz, s_hd_gst, D3D12_RESOURCE_STATE_COPY_DEST);
    cl->CopyResource(s_hd_gz, z);
    barrier(cl, z, st, orig); *zstate = (uint32_t)st;
    g_hide_glass = 0; s_hd_gtaken = 1;
}
/* render thread, once per presented frame: how long it stood waiting for the card, and the frame's draws. Copies and tiles cost the card
 * 0.2 (1080p) to 0.6 ms (4K) a frame, which is only worth it while the CPU is the limit. Only the frames with the most to draw count:
 * they are the slow ones, and the ones this can make shorter (looking out to sea the card is nearly always the limit; that must not
 * switch it off for the city that comes into view a moment later). It saves the CPU 2 to 3 ms there, so: rest when the card is late by
 * more than that, go on when there is no wait any more, pauses of 2 to 8 s. HIDE_REST=0 = never rest. */
void rsx_hide_load(double waited, unsigned draws)
{
    static int on = -1, n = 0; static double sum = 0, top = 0; static uint64_t t0 = 0, tl = 0, since = 0; static uint32_t hold = 2000;
    if (on < 0) { const char* e = getenv("HIDE_REST"); on = !(e && *e == '0'); }
    if (!on || !g_hide_on) { g_hide_rest = 0; return; }
    const uint64_t t = GetTickCount64(); const double gone = (double)(t - tl) * 0.00012; tl = t;
    top *= 1.0 - (gone < 0.05 ? gone : 0.05); if (draws > top) top = draws;       /* the most of the last seconds */
    if (draws >= 0.7 * top) { sum += waited; n++; }
    if (t - t0 < 500 || n < 12) return;
    const double w = sum / n; sum = 0; n = 0; t0 = t;
    if (!g_hide_rest && w > 2.0) { hold = t - since < 5000 ? (hold < 4000 ? hold * 2 : 8000) : 2000; since = t; g_hide_rest = 1; }
    else if (g_hide_rest && w < 0.3 && t - since > hold) { since = t; g_hide_rest = 0; }
    else return;
    if (s_hd_log) fprintf(stderr, "[HIDE] %s: %.2f ms a heavy frame waiting for the card, next look after %.0f s%c", g_hide_rest ? "resting" : "going on", w, hold / 1000.0, 10);
}
/* render thread, end of a presented frame: the scene's depth is in the snapshot buffer */
void rsx_hide_record(ID3D12GraphicsCommandList* cl, uint32_t frame)
{
    const int snap = s_hd_snap; s_hd_snap = 0; ID3D12Resource* const omv = s_hd_omv; s_hd_omv = nullptr;
    const int glass = s_hd_gtaken; s_hd_gtaken = 0; g_hide_glass = !hd_off(); s_hd_miss[3] += (uint32_t)glass; watch_end();
    if (hd_off() || !snap || !cl || (!s_zcopy && !glass) || !s_exec.cam_valid || s_exec.qualifying < 50 || !hd_build()) return;
    if ((long)(s_hd_si & 3u) == s_hd_busy) return;          /* the helper thread still reads it */
    const uint32_t i = s_hd_si++ & 3u;
    rsx_gq_step(31);
    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {}; sv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
    D3D12_CPU_DESCRIPTOR_HANDLE ch = s_hd_heap->GetCPUDescriptorHandleForHeapStart(); ch.ptr += (SIZE_T)i * 2 * s_hd_inc;
    D3D12_GPU_DESCRIPTOR_HANDLE gh = s_hd_heap->GetGPUDescriptorHandleForHeapStart(); gh.ptr += (UINT64)i * 2 * s_hd_inc;
    ID3D12Resource* const zt = glass ? s_hd_gz : s_zcopy; D3D12_RESOURCE_STATES& zst = glass ? s_hd_gst : s_zcopy_st; const uint32_t zw = glass ? s_hd_gw : s_zc_w, zh = glass ? s_hd_gh : s_zc_h;
    s_dev->CreateShaderResourceView(zt, &sv, ch);
    /* what moved by itself in this frame (rsx_objmv.h) */
    int mov = 0; if (omv) { const D3D12_RESOURCE_DESC od = omv->GetDesc(); mov = od.Width >= zw && od.Height >= zh; }
    sv.Format = DXGI_FORMAT_R16G16_FLOAT; ch.ptr += s_hd_inc; s_dev->CreateShaderResourceView(mov ? omv : nullptr, &sv, ch);
    if (!(zst & D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)) barrier(cl, zt, zst, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    ID3D12DescriptorHeap* hh[] = { s_hd_heap }; cl->SetDescriptorHeaps(1, hh);
    cl->SetComputeRootSignature(s_hd_rs); cl->SetPipelineState(s_hd_pso);
    const uint32_t k[6] = { zw, zh, HIDE_W, HIDE_H, i * HD_BYTES, (uint32_t)mov };
    cl->SetComputeRoot32BitConstants(0, 6, k, 0); cl->SetComputeRootDescriptorTable(1, gh); cl->SetComputeRootUnorderedAccessView(2, s_hd_buf->GetGPUVirtualAddress());
    cl->Dispatch((HIDE_W + 7) / 8, (HIDE_H + 7) / 8, 1);
    if (s_hd_same) { const uint32_t at = (i + 4) * HD_BYTES; cl->SetPipelineState(s_hd_pso1); cl->SetComputeRoot32BitConstants(0, 1, &at, 4); cl->Dispatch((HIDE_W + 7) / 8, (HIDE_H + 7) / 8, 1); }
    D3D12_RESOURCE_STATES st = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;      /* a buffer: promoted from COMMON, falls back after the list */
    barrier(cl, s_hd_buf, st, D3D12_RESOURCE_STATE_COPY_SOURCE);
    cl->CopyBufferRegion(s_hd_rb, (UINT64)i * HD_BYTES, s_hd_buf, (UINT64)i * HD_BYTES, HD_BYTES);
    if (s_hd_same) cl->CopyBufferRegion(s_hd_rb, (UINT64)(i + 4) * HD_BYTES, s_hd_buf, (UINT64)(i + 4) * HD_BYTES, HD_BYTES);
    s_hd_slot[i].used = 1; s_hd_slot[i].exec = s_hd_exec; s_hd_slot[i].frame = frame; memcpy(s_hd_slot[i].cam, s_exec.cam, 64);
}
}
