/* rsx_grow.h (part of rsx_d3d12_backend.c): storage that takes memory only as it is needed, and grows before it is full.
 *
 * GBuf   a buffer in GPU memory with an address range as large as it may ever get and memory behind the part in use. Growing puts
 *        memory behind the next step: nothing moves, no address changes. Cards or systems without tiled buffers get a fixed one.
 * Arena  a GBuf cut into segments; a segment is used again when everything in it has gone and the GPU is done with it.
 * RecStep the per-draw records and their constants, REC_STEP draws at a time. A frame that needed more than 75 % of the room makes
 *        a helper thread add steps; they come into use between two batches. (A frame that does not fit is cut in two, ~5 ms.)
 *        Steps nothing needed for GROW_BACK frames (12000) are given back, but only while the settings menu is open or Windows is short of memory:
 *        the driver takes 23 ms for one of the pieces and holds the render thread up meanwhile, and a step needed again costs 11 to 19 ms.
 * Settings: the room at the start is what these settings usually need, or have needed before (shadercache\memory.txt), so a heavy place
 *        makes it grow once and not in every session. Menu row Graphics Memory (MEM_FULL=1, "Reserved"): room for the heaviest places and
 *        the GPU buffers in full, taken at once; nothing goes back, and nothing should grow any more. A change is made while the menu is open.
 * GROW=0: fixed sizes, as it was. [GROW] lines say what grew. */
#define REC_SH 12
#define REC_STEP (1u << REC_SH)
#define REC_FIRST 6u                                  /* steps at the start: 24,576 draws, 780 MB with three parities (it was 49,152, twice that) */
typedef struct { char *v, *f; u64 gv, gf; ID3D12Resource* r; } RecStep;
static RecStep s_rstep[3][MAX_DRAWS >> REC_SH];
static D3D12DrawRecord* s_draw_buf[3];
static volatile LONG s_rec_made, s_rec_want, s_rec_give; static u32 s_rec_lim, s_rec_going;   /* give: steps above `made` that no frame uses any more */
static int s_rec_part;                                /* this batch is the first part of a cut frame */
static u32 s_rec_need, s_rec_peak, s_rec_waste;       /* the last batch: slots it needed (lists as lists); the most so far; slots promised for nothing */
static u32 s_cp_zone = 4096u;                         /* TIGHT_ROOM: the spill zone, a sixth of the room */
static HANDLE s_grow_ev;
static __forceinline char* vcb_cpu(int par, u32 slot) { return s_rstep[par][slot >> REC_SH].v + (size_t)(slot & (REC_STEP - 1u)) * VP_CB_STRIDE; }
static __forceinline char* fcb_cpu(int par, u32 slot) { return s_rstep[par][slot >> REC_SH].f + (size_t)(slot & (REC_STEP - 1u)) * VP_FPCB_STRIDE; }
static __forceinline u64 vcb_gpu(int par, u32 slot) { return s_rstep[par][slot >> REC_SH].gv + (u64)(slot & (REC_STEP - 1u)) * VP_CB_STRIDE; }
static __forceinline u64 fcb_gpu(int par, u32 slot) { return s_rstep[par][slot >> REC_SH].gf + (u64)(slot & (REC_STEP - 1u)) * VP_FPCB_STRIDE; }
static int grow_on(void) { static int v = -1; if (v < 0) { const char* e = getenv("GROW"); v = !(e && *e == '0'); } return v; }

/* ---- buffers ---- */
typedef struct { ID3D12Resource* r; u64 max; volatile u64 cap; u32 step; int fixed; const char* what; volatile LONG ahead, busy; } GBuf;
static GBuf* s_gb[8]; static int s_gb_n;
static int gb_tiles(void)
{
    static int v = -1;
    if (v < 0) { D3D12_FEATURE_DATA_D3D12_OPTIONS o; memset(&o, 0, sizeof o);
        v = grow_on() && SUCCEEDED(s_d3d.device->lpVtbl->CheckFeatureSupport(s_d3d.device, D3D12_FEATURE_D3D12_OPTIONS, &o, sizeof o)) && o.TiledResourcesTier >= 1;
        fprintf(stderr, "[GROW] GPU buffers take memory as they need it: %s%c", v ? "ON (GROW=0 = fixed sizes)" : "off, fixed sizes", 10); }
    return v;
}
/* one step more; any thread. 0 = as large as it gets, or the card has no room */
static int gb_more(GBuf* b)
{
    if (b->fixed) return 0;
    while (InterlockedCompareExchange(&b->busy, 1, 0)) SwitchToThread();
    int ok = 0; const u64 cap = b->cap;
    if (cap + b->step <= b->max) {
        DXGI_QUERY_VIDEO_MEMORY_INFO vi; memset(&vi, 0, sizeof vi);
        const int room = !cap || !s_adapter3 || FAILED(s_adapter3->lpVtbl->QueryVideoMemoryInfo(s_adapter3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vi)) || !vi.Budget || vi.CurrentUsage + b->step < vi.Budget - vi.Budget / 16u;
        D3D12_HEAP_DESC hd; memset(&hd, 0, sizeof hd); hd.SizeInBytes = b->step; hd.Properties.Type = D3D12_HEAP_TYPE_DEFAULT; hd.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
        ID3D12Heap* h = NULL; LARGE_INTEGER q0, q1, f; QueryPerformanceCounter(&q0);
        if (room && SUCCEEDED(s_d3d.device->lpVtbl->CreateHeap(s_d3d.device, &hd, &IID_ID3D12Heap, (void**)&h)) && h) {   /* never released: the buffer lives as long as the game */
            D3D12_TILED_RESOURCE_COORDINATE at; memset(&at, 0, sizeof at); at.X = (UINT)(cap >> 16);
            D3D12_TILE_REGION_SIZE sz; memset(&sz, 0, sizeof sz); sz.NumTiles = b->step >> 16;
            const D3D12_TILE_RANGE_FLAGS rf = D3D12_TILE_RANGE_FLAG_NONE; const UINT ho = 0, n = b->step >> 16;
            s_d3d.cmd_queue->lpVtbl->UpdateTileMappings(s_d3d.cmd_queue, b->r, 1, &at, &sz, h, 1, &rf, &ho, &n, D3D12_TILE_MAPPING_FLAG_NONE);
            _ReadWriteBarrier(); b->cap = cap + b->step; ok = 1;
            QueryPerformanceCounter(&q1); QueryPerformanceFrequency(&f);
            fprintf(stderr, "[GROW] %s: %u MB (%.2f ms)%c", b->what, (unsigned)(b->cap >> 20), (double)(q1.QuadPart - q0.QuadPart) * 1e3 / (double)f.QuadPart, 10);
        } else { fprintf(stderr, "[GROW] %s stays at %u MB: no room on the card (%u of %u MB in use)%c", b->what, (unsigned)(cap >> 20), (unsigned)(vi.CurrentUsage >> 20), (unsigned)(vi.Budget >> 20), 10); b->max = cap; }
    }
    b->ahead = 0; InterlockedExchange(&b->busy, 0);
    return ok;
}
static int gb_make(GBuf* b, const char* what, u64 max, u32 step, u64 fixed)
{
    D3D12_RESOURCE_DESC bd; memset(&bd, 0, sizeof bd); b->what = what; b->step = step; b->max = max; b->cap = 0;
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = max; bd.Height = 1; bd.DepthOrArraySize = 1; bd.MipLevels = 1; bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (gb_tiles() && SUCCEEDED(s_d3d.device->lpVtbl->CreateReservedResource(s_d3d.device, &bd, D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource, (void**)&b->r)) && b->r) {
        if (gb_more(b)) { if (s_gb_n < 8) s_gb[s_gb_n++] = b; return 1; }
        b->r->lpVtbl->Release(b->r); }
    b->r = NULL; b->fixed = 1; b->cap = b->max = bd.Width = fixed;
    D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    return SUCCEEDED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device, &hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource, (void**)&b->r)) && b->r;
}
/* `used` bytes are taken: less than half a step left? Then the helper thread adds the next one */
static __forceinline void gb_ahead(GBuf* b, u64 used)
{
    if (__builtin_expect(used + b->step / 2u > b->cap, 0) && !b->fixed && !b->ahead && b->cap < b->max && s_grow_ev) { b->ahead = 1; SetEvent(s_grow_ev); }
}
/* room for `used` bytes? */
static __forceinline int gb_room(GBuf* b, u64 used) { gb_ahead(b, used); while (used > b->cap) if (!gb_more(b)) return 0; return 1; }

/* ---- space inside such a buffer: a bit per `gran` bytes, first gap that fits. The callers free a mesh AR_KEEP frames after its last use,
 * so a gap can be written at once. (Sections that came back only when wholly empty held 192 MB for 50 MB of meshes after a ride.) ---- */
#define AR_KEEP 24u                                   /* frames until freed bytes may be written again */
typedef struct { GBuf b; u32 gran, most, top; u64 used; u64* bits; u32 from[33]; } Arena;     /* top: everything from here on is free; from: gaps for 2^k pieces start here or later */
static int ar_make(Arena* a, const char* what, u64 max, u32 most, u32 gran, u32 step, u64 fixed)
{
    a->gran = gran; a->most = most; a->bits = (u64*)calloc((size_t)((max > fixed ? max : fixed) / gran / 64u + 2u), 8);
    return a->bits && gb_make(&a->b, what, max, step, fixed);
}
static void ar_reset(Arena* a) { memset(a->bits, 0, ((size_t)a->top + 63u) / 64u * 8u); memset(a->from, 0, sizeof a->from); a->top = 0; a->used = 0; }
/* the first piece from g on that is taken (flip 0) or free (flip ~0); `end` if none before it */
static u32 ar_next(const Arena* a, u32 g, u32 end, u64 flip)
{
    if (g >= end) return end;
    u32 k = g >> 6; const u32 e = (end + 63u) >> 6; u64 w = (a->bits[k] ^ flip) & (~0ull << (g & 63u));
    while (!w) { if (++k >= e) return end; w = a->bits[k] ^ flip; }
    g = k << 6 | (u32)__builtin_ctzll(w); return g < end ? g : end;
}
static void ar_mark(Arena* a, u32 g, u32 e, int on)
{
    while (g < e) { const u32 k = g >> 6, n = 64u - (g & 63u) < e - g ? 64u - (g & 63u) : e - g; const u64 m = (n == 64u ? ~0ull : (1ull << n) - 1u) << (g & 63u);
        if (on) a->bits[k] |= m; else a->bits[k] &= ~m; g += n; }
}
/* bytes at a multiple of `unit` (at most gran); ~0 = no room */
static u32 ar_alloc(Arena* a, u32 bytes, u32 unit)
{
    if (!unit || unit > a->gran || !bytes || bytes > a->most) return ~0u;
    const u32 c = 32u - (u32)__builtin_clz(bytes / a->gran + 1u);
    for (u32 g = a->from[c];;) {
        const u32 f = ar_next(a, g, a->top, ~0ull), at = (f * a->gran + unit - 1u) / unit * unit, e = (at + bytes + a->gran - 1u) / a->gran, m = e < a->top ? e : a->top;
        const u32 x = ar_next(a, f, m, 0); if (x < m) { g = x; continue; }
        if (e > a->top) { if ((u64)e * a->gran > a->b.max || !gb_room(&a->b, (u64)e * a->gran)) return ~0u; a->top = e; }
        ar_mark(a, f, e, 1); a->from[c] = f; a->used += bytes; return at;
    }
}
static void ar_free(Arena* a, u32 at, u32 bytes)
{
    u32 g = at / a->gran; const u32 e = (at + bytes + a->gran - 1u) / a->gran; ar_mark(a, g, e, 0); a->used -= bytes;
    while (g) { const u64 w = a->bits[(g - 1u) >> 6] << (63u - ((g - 1u) & 63u)); if (w) { g -= (u32)__builtin_clzll(w); break; } g = (g - 1u) & ~63u; }     /* where the gap begins */
    if (e == a->top) a->top = g;
    for (int k = 0; k < 33; k++) if (g < a->from[k]) a->from[k] = g;
}

/* ---- draws ---- */
static void rec_reserve(void)                         /* addresses for the most draws there can be, memory for the first steps */
{
    if (s_draw_buf[0]) return;
    for (int p = 0; p < 3; p++) {
        s_draw_buf[p] = (D3D12DrawRecord*)VirtualAlloc(NULL, (size_t)MAX_DRAWS * sizeof(D3D12DrawRecord), MEM_RESERVE, PAGE_READWRITE);
        if (!s_draw_buf[p] || !VirtualAlloc(s_draw_buf[p], (size_t)REC_FIRST * REC_STEP * sizeof(D3D12DrawRecord), MEM_COMMIT, PAGE_READWRITE)) { fprintf(stderr, "[GROW] no memory for the draw records%c", 10); exit(1); }
    }
    s_rf_draws = s_draw_buf[0];
}
static int rec_make(u32 k)                            /* step k in every parity */
{
    for (int p = 0; p < rf_npar(); p++) {
        RecStep* const t = &s_rstep[p][k]; if (t->v) continue;
        if (!VirtualAlloc(s_draw_buf[p] + ((size_t)k << REC_SH), (size_t)REC_STEP * sizeof(D3D12DrawRecord), MEM_COMMIT, PAGE_READWRITE)) return 0;
        D3D12_HEAP_PROPERTIES hp; memset(&hp, 0, sizeof hp); hp.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC bd; memset(&bd, 0, sizeof bd); bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = (u64)REC_STEP * (VP_CB_STRIDE + VP_FPCB_STRIDE);
        bd.Height = 1; bd.DepthOrArraySize = 1; bd.MipLevels = 1; bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ID3D12Resource* r = NULL; void* m = NULL; D3D12_RANGE nr = { 0, 0 };
        if (FAILED(s_d3d.device->lpVtbl->CreateCommittedResource(s_d3d.device, &hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, NULL, &IID_ID3D12Resource, (void**)&r)) || !r) return 0;
        if (FAILED(r->lpVtbl->Map(r, 0, &nr, &m)) || !m) { r->lpVtbl->Release(r); return 0; }
        t->r = r; t->gv = r->lpVtbl->GetGPUVirtualAddress(r); t->gf = t->gv + (u64)REC_STEP * VP_CB_STRIDE; t->f = (char*)m + (size_t)REC_STEP * VP_CB_STRIDE; _ReadWriteBarrier(); t->v = (char*)m;
    }
    return 1;
}
/* ---- settings ---- */
static volatile LONG s_rec_min = REC_FIRST; static volatile int s_grow_full;   /* steps there should always be; MEM_FULL */
static struct { char key[40]; u32 steps; } s_mneed[64]; static int s_mneed_n = -1; static SRWLOCK s_mneed_lk = SRWLOCK_INIT;   /* what settings have needed */
static double mneed_num(const char* k, double none) { const char* e = (getenv)(k); return e && *e ? atof(e) : none; }    /* as set now, not as at the start */
static void mneed_key(char* k, size_t n) { snprintf(k, n, "%.2f %d %.2f", mneed_num("LOD_CLASS_SCALE", 1.5), (int)mneed_num("BLOCK_SLOTS", 8), mneed_num("SHADOW_DIST", 1)); }
static u32 mneed_steps(const char* key, u32 put)         /* put: these settings needed so many; else what they needed so far (0 = not known) */
{
    AcquireSRWLockExclusive(&s_mneed_lk);
    if (s_mneed_n < 0) { s_mneed_n = 0; FILE* f = fopen("shadercache\\memory.txt", "r"); char ln[96];
        while (f && s_mneed_n < 64 && fgets(ln, sizeof ln, f)) { char* q = strchr(ln, '='); if (!q || q - ln >= 40) continue; *q = 0; const int v = atoi(q + 1);
            if (v > 1 && v < 4096) { strcpy(s_mneed[s_mneed_n].key, ln); s_mneed[s_mneed_n++].steps = (u32)v; } }
        if (f) fclose(f); }
    int i = 0; while (i < s_mneed_n && strcmp(s_mneed[i].key, key)) i++;
    if (put && (i < s_mneed_n || i < 64) && (i == s_mneed_n || s_mneed[i].steps < put)) {
        if (i == s_mneed_n) { s_mneed_n++; strcpy(s_mneed[i].key, key); }
        s_mneed[i].steps = put; FILE* f = fopen("shadercache\\memory.txt", "w");
        if (f) { for (int j = 0; j < s_mneed_n; j++) fprintf(f, "%s=%u\n", s_mneed[j].key, s_mneed[j].steps); fclose(f); } }
    const u32 r = i < s_mneed_n ? s_mneed[i].steps : 0;
    ReleaseSRWLockExclusive(&s_mneed_lk); return r;
}
/* most draws in a frame seen: 24,000 with the original settings, 66,216 with detail 3x, 16 blocks and shadow distance 3x */
static u32 mneed_now(int full)
{
    const double lod = mneed_num("LOD_CLASS_SCALE", 1.5), sd = mneed_num("SHADOW_DIST", 1); const int bl = (int)mneed_num("BLOCK_SLOTS", 8);
    u32 k = full ? 8u + (lod > 2.1 ? 4u : lod > 1.6 ? 2u : 0u) + (bl > 12 ? 4u : bl > 8 ? 2u : 0u) + (sd > 2.1 ? 6u : sd > 1.6 ? 3u : sd > 1.1 ? 2u : 0u)
                 : REC_FIRST + (lod > 2.1 ? 4u : lod > 1.6 ? 2u : 0u) + (bl > 12 ? 3u : bl > 8 ? 2u : 0u) + (sd > 2.1 ? 4u : sd > 1.1 ? 2u : 0u);   /* 3x, 16 blocks, 3x: 17 steps on the second island */
    char key[40]; mneed_key(key, sizeof key); const u32 had = mneed_steps(key, 0);
    return had > k ? had : k;
}
void rsx_grow_settings(void)                          /* the settings menu, after a change of one of the four */
{
    s_grow_full = mneed_num("MEM_FULL", 0) == 1.0; InterlockedExchange(&s_rec_min, (LONG)mneed_now(s_grow_full));
}
/* a buffer's size when all is reserved */
static u64 gb_full(const GBuf* b)
{
    u32 mb = !strncmp(b->what, "converted", 9) ? 256u + 24u * (u32)s_rec_min : !strcmp(b->what, "picture list vertices") ? 128u : !strcmp(b->what, "shadow list vertices") ? 64u : 16u;
    const u64 v = (u64)mb << 20; return v < b->max ? v : b->max;
}
static void grow_ahead(void) { for (int i = 0; i < s_gb_n; i++) { GBuf* const b = s_gb[i]; if (b->ahead) gb_more(b); if (s_grow_full && !b->fixed) while (b->cap + b->step <= gb_full(b)) if (!gb_more(b)) break; } }
static void rec_free(LONG k)                          /* step k back to Windows, one piece at a time: all of six steps in one go held the render thread up for 20 ms */
{
    LARGE_INTEGER a, b, f; double most = 0; QueryPerformanceFrequency(&f);
    for (int i = 0; i < rf_npar() * 2; i++) {
        const int p = i / 2; RecStep* const t = &s_rstep[p][k]; QueryPerformanceCounter(&a);
        if (!(i & 1)) { ID3D12Resource* const r = t->r; memset(t, 0, sizeof *t); if (r) r->lpVtbl->Release(r); }
        else VirtualFree(s_draw_buf[p] + ((size_t)k << REC_SH), (size_t)REC_STEP * sizeof(D3D12DrawRecord), MEM_DECOMMIT);
        QueryPerformanceCounter(&b); const double ms = (double)(b.QuadPart - a.QuadPart) * 1e3 / (double)f.QuadPart; if (ms > most) most = ms;
        WaitForSingleObject(s_grow_ev, 12); grow_ahead(); }
    fprintf(stderr, "[GROW] draws: a step given back, longest piece %.2f ms%c", most, 10);
}
static DWORD WINAPI grow_main(LPVOID x)
{
    (void)x;
    for (;;) {
        WaitForSingleObject(s_grow_ev, INFINITE);
        grow_ahead();
        while (s_rec_made < s_rec_want && (u32)s_rec_made < s_rec_lim) {
            LARGE_INTEGER a, b, f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); const int ok = rec_make((u32)s_rec_made); QueryPerformanceCounter(&b);
            if (!ok) { s_rec_lim = (u32)s_rec_made; fprintf(stderr, "[GROW] draws: no memory for more than %u%c", s_rec_lim << REC_SH, 10); break; }
            InterlockedIncrement(&s_rec_made); fprintf(stderr, "[GROW] draws: a step more, %.2f ms%c", (double)(b.QuadPart - a.QuadPart) * 1e3 / (double)f.QuadPart, 10);
            if (s_rec_made > s_rec_min) { char key[40]; mneed_key(key, sizeof key); mneed_steps(key, (u32)s_rec_made); } }
        if (s_rec_give) { rec_free(s_rec_made); InterlockedExchange(&s_rec_give, 0); }
    }
}
static void rec_use(void)                             /* nobody is writing records */
{
    const u32 n = (u32)s_rec_made << REC_SH; if (n == s_max_draws) return;
    fprintf(stderr, "[GROW] draws: room for %u in a frame (was %u; the most so far %u)%c", n, s_max_draws, s_rec_peak, 10);
    s_max_draws = n; s_cp_zone = n / 6u; s_bc0.rec_end = n;
}
static int rec_init(void)
{
    rec_reserve();
    MEMORYSTATUSEX ms; ms.dwLength = sizeof ms; const u64 one = REC_STEP * (3u * (u64)(VP_CB_STRIDE + VP_FPCB_STRIDE + sizeof(D3D12DrawRecord)));
    s_rec_lim = GlobalMemoryStatusEx(&ms) ? (u32)(ms.ullTotalPhys / 5u / one) : 12u;   /* at most a fifth of the PC's memory, but always the 49,152 of before */
    if (s_rec_lim < 12u) s_rec_lim = 12u; if (s_rec_lim > (MAX_DRAWS >> REC_SH)) s_rec_lim = MAX_DRAWS >> REC_SH;
    /* what the graphics settings are likely to need; the rest comes by itself */
    rsx_grow_settings(); u32 k = (u32)s_rec_min < s_rec_lim ? (u32)s_rec_min : s_rec_lim;
    if (!grow_on()) k = s_rec_lim = 12u;
    const char* e = getenv("REC_STEPS"); if (e && atoi(e) >= 2) k = (u32)atoi(e) < s_rec_lim ? (u32)atoi(e) : s_rec_lim;   /* tests */
    u32 n = 0; while (n < k && rec_make(n)) n++;
    s_rec_made = s_rec_want = (LONG)n; if (n < k) s_rec_lim = n; if (e) s_rec_min = (LONG)n;
    s_max_draws = n << REC_SH; s_cp_zone = s_max_draws / 6u; s_bc0.rec_end = s_max_draws;
    fprintf(stderr, "[GROW] draws: room for %u in a frame, %u MB%s; grows by itself up to %u%c", s_max_draws, (unsigned)(n * one >> 20), s_grow_full ? ", reserved" : "", s_rec_lim << REC_SH, 10);
    if (grow_on() && !s_grow_ev) { s_grow_ev = CreateEventA(NULL, FALSE, FALSE, NULL); HANDLE h = s_grow_ev ? CreateThread(NULL, 64u << 10, grow_main, NULL, 0, NULL) : NULL; if (h) CloseHandle(h); else s_grow_ev = NULL; }
    return n >= 2u;
}
/* walker, between two batches */
static u32 s_win_max;
static int rec_quiet(u32 n)                           /* may steps go back now? */
{
    extern volatile int g_uiov_menu_open; static HANDLE low; static int little;
    if (!(n & 511u)) { BOOL b = FALSE; if (!low) low = CreateMemoryResourceNotification(LowMemoryResourceNotification); little = low && QueryMemoryResourceNotification(low, &b) && b; }
    return g_uiov_menu_open || little;
}
static void rec_tick(void)
{
    static u32 n, top, high, since, giveat, back, parts, down;   /* down: so many steps are enough, the ones above go back one after the other */
    s_rec_need += parts; parts = s_rec_part ? s_rec_need : 0;   /* a cut frame needed the sum of its parts */
    if (s_rec_need > top) top = s_rec_need; if (s_rec_need > high) high = s_rec_need;
    if (!back) { const char* e = getenv("GROW_BACK"); back = e && atoi(e) > 0 ? (u32)atoi(e) : 12000u; }
    if (s_rec_going) {                                     /* 16 batches later neither the render thread nor the GPU has anything there */
        if (n - giveat == 16u) { InterlockedExchange(&s_rec_give, (LONG)s_rec_going); SetEvent(s_grow_ev); } else if (n - giveat > 16u && !s_rec_give) s_rec_going = 0;
    } else if (++since >= back) {
        u32 w = (high / 3u * 4u >> REC_SH) + 1u; if (w < (u32)s_rec_min) w = (u32)s_rec_min; since = high = 0;
        down = s_grow_ev && w + 2u <= (u32)s_rec_made ? w : 0;
    }
    if (down && s_rec_need * 4u > s_max_draws * 3u) down = 0;   /* needed after all */
    if (down && !s_rec_going && s_rec_want == s_rec_made && rec_quiet(n)) {
        if ((u32)s_rec_made <= down) down = 0; else { s_rec_going = 1; s_rec_want = s_rec_made - 1; s_rec_made = s_rec_want; giveat = n; } }
    if (++n % 3000u == 0) { DXGI_QUERY_VIDEO_MEMORY_INFO vi; memset(&vi, 0, sizeof vi); if (s_adapter3) s_adapter3->lpVtbl->QueryVideoMemoryInfo(s_adapter3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vi);
        fprintf(stderr, "[GROW] most in one frame, last 3000: %u of %u draws; so far: %u of %u texture tables, %u of %u MB indices, %u of %u vertex blocks; card %u MB,", top, s_max_draws, s_win_max, (unsigned)MAX_WIN, s_ib_gmax >> 20, VIB_BYTES >> 20, s_vpc_gmax + 1u, (unsigned)VP_MAX_CHUNKS, (unsigned)(vi.CurrentUsage >> 20));
        for (int i = 0; i < s_gb_n; i++) fprintf(stderr, " %s %u%s", s_gb[i]->what, (unsigned)(s_gb[i]->cap >> 20), i + 1 < s_gb_n ? "," : " MB"); fputc(10, stderr); top = 0; }
    if (s_rec_need > s_rec_peak) s_rec_peak = s_rec_need;
    if (s_grow_ev && !s_rec_going) {                       /* the settings changed */
        const u32 m = (u32)s_rec_min < s_rec_lim ? (u32)s_rec_min : s_rec_lim; int go = 0;
        if (s_rec_want < (LONG)m) { s_rec_want = (LONG)m; go = 1; }
        if (s_grow_full && !(n & 31u)) for (int i = 0; i < s_gb_n; i++) if (!s_gb[i]->fixed && s_gb[i]->cap + s_gb[i]->step <= gb_full(s_gb[i])) go = 1;
        if (go) SetEvent(s_grow_ev); }
    if (s_grow_ev && !s_rec_going && s_rec_need * 4u > s_max_draws * 3u && (u32)s_rec_want < s_rec_lim) {
        u32 w = (s_rec_need / 3u * 4u >> REC_SH) + 1u; if (w > s_rec_lim) w = s_rec_lim;
        if ((LONG)w > s_rec_want) { s_rec_want = (LONG)w; SetEvent(s_grow_ev); } }
    rec_use();
}
/* ---- for the settings menu: what the settings take on the graphics card, in MB (0 = nothing to speak of) ---- */
/* measured 2026-12-28, a fresh start each, card total: off 720p 502, 1080p 582, 1440p 683, 4K 998; 4K DLAA 1,636, Quality 1,310, Performance 1,336, FSR 1.0 Quality 1,006; 1080p DLAA 817;
 * shadow maps 2048 +24, 4096 +120 */
int rsx_mem_of(const char* key, const char* v, int* upto)
{
    const double rm = (double)RBW * RBH / 1048576.0, om = (double)BBW * BBH / 1048576.0; double mb = 0; *upto = 0;
    if (!strcmp(key, "RES_SCALE")) mb = 58.0 * rm + 12.0 * om;
#ifdef PS3RECOMP_DLSS
    else if (!strcmp(key, "UPSCALER") && strcmp(v, "off")) mb = !strncmp(v, "fsr1", 4) ? 40.0 * rm + 16.0 * om : 103.0 + 67.0 * om;
#endif
    else if (!strcmp(key, "SHADOW_RES")) mb = 8.0 * s_shd_dim * s_shd_dim / 1048576.0;
    else if (!strcmp(key, "LOD_CLASS_SCALE") || !strcmp(key, "BLOCK_SLOTS") || !strcmp(key, "SHADOW_DIST")) {   /* room for vertices, see mneed_now and gb_full */
        const double n = atof(v); *upto = !s_grow_full;
        mb = 24.0 * (*key == 'L' ? (n > 2.1 ? 4 : n > 1.6 ? 2 : 0) : *key == 'B' ? (n > 12 ? 4 : n > 8 ? 2 : 0) : (n > 2.1 ? 6 : n > 1.6 ? 3 : n > 1.1 ? 2 : 0)); }
    else if (!strcmp(key, "MEM_FULL")) { u64 a = 0; for (int i = 0; i < s_gb_n; i++) a += s_grow_full && !s_gb[i]->fixed && gb_full(s_gb[i]) > s_gb[i]->cap ? gb_full(s_gb[i]) : s_gb[i]->cap; return (int)(a >> 20); }
    return mb < 20.0 ? (int)mb : (int)(mb / 10.0 + 0.5) * 10;
}
void rsx_mem_line(char* t, size_t cap)
{
    static ULONGLONG at; static unsigned use, all, was; const ULONGLONG now = GetTickCount64();
    if (now - at >= 250) { at = now; DXGI_QUERY_VIDEO_MEMORY_INFO vi; memset(&vi, 0, sizeof vi);
        if (s_adapter3 && SUCCEEDED(s_adapter3->lpVtbl->QueryVideoMemoryInfo(s_adapter3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vi))) { use = (unsigned)(vi.CurrentUsage >> 20); all = (unsigned)(vi.Budget >> 20); }
        if (use != was) { was = use; fprintf(stderr, "[GROW] menu: card %u MB, %u draws%c", use, (unsigned)s_rec_made << REC_SH, 10); } }
    const double pc = (double)s_rec_made * REC_STEP * rf_npar() * (VP_CB_STRIDE + VP_FPCB_STRIDE + sizeof(D3D12DrawRecord)) / 1073741824.0;
    snprintf(t, cap, "Graphics card: %.1f of %.1f GB in use. PC memory for drawing: %.1f GB.", use / 1024.0, all / 1024.0, pc);
}
