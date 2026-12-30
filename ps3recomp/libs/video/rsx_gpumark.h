/* rsx_gpumark.h (local, 2026-12-28): where does the graphics card stand when it stops? Included by rsx_d3d12_backend.c only.
 * The card itself writes a running number into a small readback buffer at every pass, at every 128th draw and at the end of each command
 * list (WriteBufferImmediate): once when it begins there (IN) and once when everything before it is finished (OUT). While it is stuck the
 * buffer stays readable, so the log names the step: [GPU-MARK] at the first two seconds of waiting and when the device is lost.
 * Reason: 2026-12-28 the card stopped in a still pause menu picture, no reset for 24 s, nothing in the log said where.
 * LIVE_AB sw:256 = no marks (what they cost).
 * About 150 marks a frame. GPU_MARK=0 = off; GPU_MARK_TEST=<n> prints n reports in normal frames while the card is still at work. */
#define GM_LISTS 8u
#define GM_MAX 1024u
enum { GM_DRAW = 200, GM_END = 201 };
typedef struct { u32 step, draw, fp, kind, count; } GmRec;
static GmRec s_gm[GM_LISTS][GM_MAX]; static u32 s_gm_cnt[GM_LISTS], s_gm_list = 1;
static int s_gm_on = -1; static volatile u32* s_gm_p; static D3D12_GPU_VIRTUAL_ADDRESS s_gm_va;
static ID3D12GraphicsCommandList2* s_gm_cl; static ID3D12GraphicsCommandList* s_gm_for;
static __declspec(noinline) void gm_init(void)
{
    s_gm_on = 0;
    { const char* e = getenv("GPU_MARK"); if ((e && *e == '0') || !s_d3d.device) return; }
    D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC bd; memset(&bd, 0, sizeof bd);
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = 256; bd.Height = 1; bd.DepthOrArraySize = 1; bd.MipLevels = 1; bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource* r = NULL; void* m = NULL;
    if (FAILED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device, &hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void**)&r)) || !r) return;
    if (FAILED(r->lpVtbl->Map(r, 0, NULL, &m)) || !m) { r->lpVtbl->Release(r); return; }
    memset(m, 0, 256); s_gm_p = (volatile u32*)m; s_gm_va = r->lpVtbl->GetGPUVirtualAddress(r); s_gm_on = 1;   /* mapped for good */
}
static void gm_mark(u32 step, u32 draw, u32 fp, u32 kind, u32 count)
{
    if (s_gm_on <= 0) { if (s_gm_on < 0) gm_init(); if (s_gm_on <= 0) return; }
    if (g_lab_sw & 256) return;   /* LIVE_AB sw:256 = no marks */
    if (s_gm_for != s_d3d.cmd_list) {
        if (s_gm_cl) { s_gm_cl->lpVtbl->Release(s_gm_cl); s_gm_cl = NULL; }
        s_gm_for = s_d3d.cmd_list; if (s_gm_for) s_gm_for->lpVtbl->QueryInterface(s_gm_for, &IID_ID3D12GraphicsCommandList2, (void**)&s_gm_cl);
    }
    if (!s_gm_cl) { s_gm_on = 0; return; }
    const u32 l = s_gm_list % GM_LISTS, i = s_gm_cnt[l];
    if (i >= GM_MAX - (step == GM_END ? 0u : 1u)) return;
    GmRec* const g = &s_gm[l][i]; g->step = step; g->draw = draw; g->fp = fp; g->kind = kind; g->count = count; s_gm_cnt[l] = i + 1;
    const u32 v = (s_gm_list & 0xFFFFFu) << 12 | i;
    const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER p[2] = { { s_gm_va, v }, { s_gm_va + 128, v } };
    const D3D12_WRITEBUFFERIMMEDIATE_MODE md[2] = { D3D12_WRITEBUFFERIMMEDIATE_MODE_MARKER_IN, D3D12_WRITEBUFFERIMMEDIATE_MODE_MARKER_OUT };
    s_gm_cl->lpVtbl->WriteBufferImmediate(s_gm_cl, 2, p, md);
}
/* right before the list is closed; the next marks belong to the next list */
static void gm_list_end(void)
{
    if (s_gm_on <= 0) return;
    gm_mark(GM_END, 0, 0, 0, 0); s_gm_list++; s_gm_cnt[s_gm_list % GM_LISTS] = 0;
}
static void gq_label_str(u64 lab, char* o, size_t on);
static void gm_name(u32 v, char* o, size_t on)
{
    const u32 l = v >> 12, i = v & 0xFFFu;
    if (!v) { snprintf(o, on, "nothing yet"); return; }
    if (((s_gm_list - l) & 0xFFFFFu) >= GM_LISTS || i >= s_gm_cnt[l % GM_LISTS]) { snprintf(o, on, "list %u mark %u (record gone)", l, i); return; }
    const GmRec* const g = &s_gm[l % GM_LISTS][i]; char n[80];
    if (g->step == GM_END) snprintf(o, on, "list %u: its end", l);
    else if (g->step == GM_DRAW) { static const char* const kd[] = { "normal", "shadow list", "picture list", "cached vertices", "clear" };
        snprintf(o, on, "list %u: draw %u (%s, %u, fragment program %08X)", l, g->draw, kd[g->kind < 5 ? g->kind : 0], g->count, g->fp); }
    else { gq_label_str(g->step, n, sizeof n); snprintf(o, on, "list %u: %s", l, n); }
}
static void gm_report(const char* why)
{
    if (s_gm_on <= 0) return;
    const u32 in = s_gm_p[0], out = s_gm_p[32]; char a[160], b[160]; gm_name(in, a, sizeof a); gm_name(out, b, sizeof b);
    fprintf(stderr, "[GPU-MARK] %s: last list submitted %u. The card has begun: %s; finished: %s. Copies: %llu of %llu done%s%c", why, (s_gm_list - 1) & 0xFFFFFu, a, b,
            (unsigned long long)(s_cq_fence ? s_cq_fence->lpVtbl->GetCompletedValue(s_cq_fence) : 0), (unsigned long long)s_cq_val,
            in == out && in && ((in >> 12) == ((s_gm_list - 1) & 0xFFFFFu)) && s_gm[(in >> 12) % GM_LISTS][in & 0xFFFu].step == GM_END ? " -> every list is finished: it stands in the present or behind it" : "", 10);
    for (u32 v = out, k = 0; v && v != in && k < 6 && (v >> 12) == (in >> 12); k++) { v++; gm_name(v, a, sizeof a); fprintf(stderr, "[GPU-MARK]   in between: %s%c", a, 10); }
    fflush(stderr);
}
/* right after the submit: looks at once and 1, 2 and 3 ms later */
static void gm_test(void)
{
    static int left = -1; static u32 n; if (__builtin_expect(left == 0, 1)) return;
    if (left < 0) { const char* e = getenv("GPU_MARK_TEST"); left = e ? atoi(e) : 0; }
    if (left > 0 && (++n % 400u) == 0) { left--;
        LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
        for (int k = 0; k < 4; k++) { char w[40]; snprintf(w, sizeof w, "test, %d ms after the submit", k);
            do { _mm_pause(); QueryPerformanceCounter(&b); } while ((b.QuadPart - a.QuadPart) * 1000 < k * f.QuadPart);
            gm_report(w); } }
}
