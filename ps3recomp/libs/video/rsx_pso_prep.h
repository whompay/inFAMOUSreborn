/* PSO_PREP: shader preparation before the game starts (included by rsx_d3d12_backend.c).
 *
 * A pipeline is a pure function of: the vertex program, the fragment program, and the ten numbers vp_get_fp_pso is
 * called with. Every new one is appended as a text line to shadercache\pso_list.txt (hashes and state only, no program
 * bytes). At the next start the lines of pso_list.txt (shipped list) and shadercache\pso_list.txt (this player's own)
 * are built before the first frame: the programs themselves are read from the player's own game, all_shaders.xpp in
 * cache/psarc/install1/infamous1.psarc_s, and found there by hash. So a fresh install, a new graphics driver or a new
 * resolution costs one wait at start instead of a hitch per material while playing.
 * A line ends with the vertex layout (EXPL6). Lines written before that have none: they are used, with float4 registers,
 * until the same combination has been noted with its layout (their shaders are then compiled at least).
 * Shader texts are compiled by several threads first (cc_worker), the pipelines are then put together from the results.
 * Programs of the game that no line names yet (a new area, a boss) are compiled too, in the background after the start:
 * vertex programs exactly, pixel programs in the variants that known ones have (prep_guess). Then only the pipeline
 * itself is left to make when one of them first shows up, ~3 ms instead of 20-80. Results are kept, so this happens once.
 *   PSO_PREP=0  no preparation      PSO_PREP_REC=0  no recording      PSO_AHEAD=0  only the programs of the list */
typedef struct { u32 vs, fp, blend, nrt, rtfmt, exp32, cmask, cull, cube; StencilKey sk; u64 lay; } PrepRec;   /* lay: vertex layout (rsx_vlay.h), 0 = float4 registers */
#define PREP_OLD (~0ull)         /* r.lay of a line without a layout */
#define PREP_MAX 3072            /* below VP_FP_CACHE, so that prepared pipelines do not push each other out */
static PrepRec s_pr[PREP_MAX]; static int s_pr_n = 0;
static int prep_known(const PrepRec* r)
{
    for (int i = 0; i < s_pr_n; i++) if (memcmp(&s_pr[i], r, sizeof *r) == 0) return 1;
    return 0;
}
static void prep_note(u32 vs, u32 fp, u32 blend, int nrt, u32 rtfmt, int exp32, u32 cmask, u32 cull, u32 cube, u64 lay)
{
    static int on = -1; static FILE* f = NULL;
    if (on < 0) { const char* e = getenv("PSO_PREP_REC"); on = (e && *e == '0') ? 0 : 1; }
    if (!on || s_prep_on || s_pr_n >= PREP_MAX) return;
    PrepRec r; memset(&r, 0, sizeof r);
    r.vs = vs; r.fp = fp; r.blend = blend; r.nrt = (u32)nrt; r.rtfmt = rtfmt; r.exp32 = (u32)exp32; r.cmask = cmask; r.cube = cube; r.lay = lay;
    r.cull = cull;
    if (cull & 0x8000u) {                        /* bits 16-23 index s_stk, whose order differs per run: store the state */
        const u32 si = (cull >> 16) & 0xFFu;
        if (si && (int)si < s_stk_n) r.sk = s_stk[si];
        r.cull &= ~0x00FF0000u;
    }
    if (prep_known(&r)) return;
    s_pr[s_pr_n++] = r;
    if (!f) { CreateDirectoryA("shadercache", NULL); f = fopen("shadercache\\pso_list.txt", "a"); if (!f) { on = 0; return; } }
    const u8* k = (const u8*)&r.sk;
    fprintf(f, "%08X %08X %08X %X %X %X %X %08X %X ", r.vs, r.fp, r.blend, r.nrt, r.rtfmt, r.exp32, r.cmask, r.cull, r.cube);
    for (size_t i = 0; i < sizeof r.sk; i++) fprintf(f, "%02X", k[i]);
    fprintf(f, " %llX\n", (unsigned long long)r.lay); fflush(f);
}
static void prep_load(const char* path)
{
    FILE* f = fopen(path, "r"); if (!f) return;
    char ln[256]; int n = 0;
    while (fgets(ln, sizeof ln, f) && s_pr_n < PREP_MAX) {
        PrepRec r; char hex[64]; memset(&r, 0, sizeof r); unsigned long long lay = 0;
        const int nf = sscanf(ln, "%x %x %x %x %x %x %x %x %x %63s %llx", &r.vs, &r.fp, &r.blend, &r.nrt, &r.rtfmt, &r.exp32, &r.cmask,
                   &r.cull, &r.cube, hex, &lay);
        if (nf < 10 || strlen(hex) != 2 * sizeof r.sk || r.nrt < 1 || r.nrt > 4) continue;
        if (!vb_compact_cfg()) lay = 0; else if (nf == 10) lay = PREP_OLD;
        else if (lay && !vl_sig_ok(lay)) continue;
        r.lay = lay;
        int ok = 1;
        for (size_t i = 0; i < sizeof r.sk; i++) { unsigned b; if (sscanf(hex + 2 * i, "%2x", &b) != 1) { ok = 0; break; } ((u8*)&r.sk)[i] = (u8)b; }
        if (ok && !prep_known(&r)) { s_pr[s_pr_n++] = r; n++; }
    }
    fclose(f);
    fprintf(stderr, "[PSO_PREP] %s: %d combinations%c", path, n, 10);
}
static u32 prep_be(const u8* p, int n) { u32 v = 0; while (n--) v = (v << 8) | *p++; return v; }
/* one file of a PSARC archive, unpacked, followed by 8 KB of zeros */
static u8* prep_psarc_entry(FILE* f, const u8* toc, u32 nent, const u8* zs, u32 nz, u32 bs, u32 idx, u32* len)
{
    extern int stbi_zlib_decode_buffer(char*, int, const char*, int);
    const u8* e = toc + (size_t)idx * 30u;
    u32 zi = prep_be(e + 16, 4); const u32 n = prep_be(e + 21, 4);
    const long long off = ((long long)e[25] << 32) | prep_be(e + 26, 4);
    if (idx >= nent || e[20] || n > (256u << 20) || _fseeki64(f, off, SEEK_SET)) return NULL;
    u8* out = (u8*)calloc(1, (size_t)n + 8192u); u8* tmp = (u8*)malloc(bs); u32 got = 0;
    while (out && tmp && got < n) {
        if (zi >= nz) break;
        const u32 want = n - got < bs ? n - got : bs; u32 c = prep_be(zs + 2u * zi++, 2); if (!c) c = bs;
        if (c > bs || (c = (u32)fread(tmp, 1, c, f)) == 0) break;
        if (c == want && !(tmp[0] == 0x78 && c < bs)) memcpy(out + got, tmp, want);
        else if (stbi_zlib_decode_buffer((char*)out + got, (int)want, (const char*)tmp, (int)c) != (int)want) break;
        got += want;
    }
    free(tmp);
    if (got < n) { free(out); return NULL; }
    *len = n; return out;
}
static u8* prep_read_pack(const char* name, u32* len)   /* a file of the game's two archives, by name */
{
    extern const char* ppu_vfs_root; const char* root = ppu_vfs_root; if (!root || !*root) return NULL;
    u8* r = NULL;
    for (int a = 1; a <= 2 && !r; a++) {
        char path[1024]; snprintf(path, sizeof path, "%s/PS3_GAME/USRDIR/cache/psarc/install%d/infamous%d.psarc_s", root, a, a);
        FILE* f = fopen(path, "rb"); if (!f) { fprintf(stderr, "[PSO_PREP] cannot open the game's archive %d%c", a, 10); continue; }
        u8 h[32]; u8* toc = NULL; u8* names = NULL;
        if (fread(h, 1, 32, f) == 32 && !memcmp(h, "PSAR", 4) && !memcmp(h + 8, "zlib", 4) && prep_be(h + 16, 4) == 30u && prep_be(h + 24, 4) == 65536u) {
            const u32 tl = prep_be(h + 12, 4), ne = prep_be(h + 20, 4);
            if (tl > 32u && tl < (16u << 20) && ne && (u64)ne * 30u < tl - 32u && (toc = (u8*)malloc(tl)) && fread(toc, 1, tl - 32u, f) == tl - 32u) {
                const u8* zs = toc + (size_t)ne * 30u; const u32 nz = (tl - 32u - ne * 30u) / 2u; u32 nl = 0;
                names = prep_psarc_entry(f, toc, ne, zs, nz, 65536u, 0, &nl);
                if (names) { u32 idx = 1; char* p = (char*)names;
                    while (*p && idx < ne) { char* q = strchr(p, '\n'); if (q) *q = 0;
                        const char* b = strrchr(p, '/'); if (!_stricmp(b ? b + 1 : p, name)) { r = prep_psarc_entry(f, toc, ne, zs, nz, 65536u, idx, len); break; }
                        if (!q) break; p = q + 1; idx++; } }
            }
        }
        free(names); free(toc); fclose(f);
    }
    return r;
}
static u8* prep_read_shaders(u32* len) { return prep_read_pack("all_shaders.xpp", len); }
static void prep_screen(int done, int total)
{
    MSG m; while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
    if (!s_d3d.hwnd) return;
    char t[128]; snprintf(t, sizeof t, "Preparing shaders: %d of %d", done, total);
    SetWindowTextA(s_d3d.hwnd, t);
    HDC dc = GetDC(s_d3d.hwnd); if (!dc) return;      /* plain GDI: the swapchain has not presented yet */
    RECT r; GetClientRect(s_d3d.hwnd, &r);
    const int w = r.right, h = r.bottom, bw = w / 2, bx = w / 4, by = h / 2, bh = h / 90 + 4;
    static HFONT fo = NULL; if (!fo) fo = CreateFontA(-(h / 28 + 8), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    RECT txt = { 0, by - h / 8, w, by - h / 40 }, bar = { bx, by, bx + bw, by + bh }, fill = { bx, by, bx + (int)((long long)bw * done / (total ? total : 1)), by + bh };
    static int first = 1; if (first) { first = 0; FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH)); }
    FillRect(dc, &txt, (HBRUSH)GetStockObject(BLACK_BRUSH));
    FillRect(dc, &bar, (HBRUSH)GetStockObject(DKGRAY_BRUSH)); FillRect(dc, &fill, (HBRUSH)GetStockObject(WHITE_BRUSH));
    HGDIOBJ of = SelectObject(dc, fo); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(230, 230, 230));
    DrawTextA(dc, t, -1, &txt, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    SelectObject(dc, of); ReleaseDC(s_d3d.hwnd, dc);
}
/* what a pixel program does not read does not belong to its line (dr_unit_mask): lines written before 2026-12-28 have it */
static void prep_canon(PrepRec* r, u32 units)
{
    if (!fpc_on() || (r->fp ^ 0xB0FFE7EDu) == FPC_KEEP) return;
    u32 c = r->cube & units & 0xFFFFu, x = r->exp32 & 0xFFu;
    for (int u = 0; u < 4; u++) if ((r->cube >> (16 + u)) & (units >> u) & 1u) c |= (1u << (16 + u)) | (r->cube & (7u << (20 + 3 * u)));
    for (int u = 0; u < 8; u++) if ((units >> u) & 1u) x |= r->exp32 & (3u << (8 + 2 * u));
    r->cube = c; r->exp32 = x;
}
/* drop doubles, and old lines whose combination is there with a layout */
static void prep_dedup(void)
{
    int n = 0;
    for (int i = 0; i < s_pr_n; i++) {
        int dup = 0;
        for (int j = 0; j < n && !dup; j++) dup = memcmp(&s_pr[i], &s_pr[j], sizeof s_pr[i]) == 0;
        if (!dup && s_pr[i].lay == PREP_OLD) { PrepRec a = s_pr[i]; a.lay = 0;
            for (int j = 0; j < s_pr_n && !dup; j++) if (s_pr[j].lay != PREP_OLD) { PrepRec b = s_pr[j]; b.lay = 0; dup = memcmp(&a, &b, sizeof a) == 0; } }
        if (!dup) s_pr[n++] = s_pr[i];
    }
    s_pr_n = n;
}
/* compile what is queued; quiet: a few threads in the background and return at once (the queue is not used again) */
static void prep_compile(int quiet, int before, int total)
{
    if (!s_cc_n) return;
    SYSTEM_INFO si; GetSystemInfo(&si); const int cpu = (int)si.dwNumberOfProcessors;
    int nt = quiet ? cpu / 4 : cpu - 1; if (nt < 1) nt = 1; if (nt > (quiet ? 4 : 24)) nt = quiet ? 4 : 24;
    HANDLE th[24]; int n = 0; s_cc_next = s_cc_done = 0;
    for (int i = 0; i < nt; i++) { HANDLE t = CreateThread(NULL, 0, cc_worker, quiet ? (LPVOID)1 : NULL, 0, NULL); if (t) th[n++] = t; }
    if (!quiet) {
        if (!n) cc_worker(NULL);
        while ((u32)s_cc_done < s_cc_n) { prep_screen(before + (int)s_cc_done, total); Sleep(30); }
        if (n) WaitForMultipleObjects((DWORD)n, th, TRUE, INFINITE);
        s_cc_n = 0;
    }
    for (int i = 0; i < n; i++) CloseHandle(th[i]);
}
/* where a program of the game's file begins (its header is at o): 1 vertex, 2 pixel, 0 neither */
static int prep_header(const u8* d, const u8* le, u32 len, u32 o, u32* at, u32* bytes)
{
#define PW(i) prep_be(d + o + 4u * (i), 4)
    const u32 w = PW(0), a = PW(4);
    if (a < 32u || a > 256u || (a & 15u)) return 0;
    if (!(w & 0xFFFFu) && w >> 16 && w >> 16 <= 512u && PW(3) == 0x20FFFFu) {
        const u32 n = (w >> 16) * 16u;
        if (o + a + n > len || rsx_vp_program_size_instrs(le + o + a, n) * 16u != n) return 0;
        *at = o + a; *bytes = n; return 1;
    }
    if (w && w <= 4096u && !(w & 15u) && !(PW(1) >> 16) && (PW(2) & 0xFF00u) == 0x8400u && PW(2) >> 24 && PW(2) >> 24 <= 48u && !PW(3) && o + a + w <= len) {
        u32 kc, full, used, code;
        if (!fp_scan(d + o + a, w, &kc, &code, &full, &used) || kc > FP_K_SLOTS) return 0;
        *at = o + a; *bytes = w; return 2;
    }
    return 0;
#undef PW
}
/* a pixel program without a line: queue it as known programs are used. Kinds: a cube map on one of the units 1-6 that is
 * read with three coordinates; a signed texture on unit 1, 2 or 3; and for the small ones signed blending or an alpha test.
 * 91% of the variants in a full list are among these; another one is compiled when it is needed, as before. */
static void prep_guess(const u8* uc, u32 ctrl, int slot)
{
    const u32 units = rsx_fp_texture_mask(uc, 4096); if (units == 0xFFFFu) return;
    u32 c3 = 0, any = 0;
    for (u32 off = 0; off + 16u <= 4096u;) {
        const u32 w0 = rsx_fp_read_word(uc + off), w1 = rsx_fp_read_word(uc + off + 4), w2 = rsx_fp_read_word(uc + off + 8), w3 = rsx_fp_read_word(uc + off + 12);
        const u32 op = (w0 >> 24) & 0x3Fu, u = (w0 >> 17) & 15u;
        if (op == 0x17u) { any |= 1u << u; if (((w1 >> 9) & 63u) == (0u | 1u << 2 | 2u << 4)) c3 |= 1u << u; }
        off += 16; if (fp_has_const(w1, w2, w3)) off += 16;
        if (w0 & 1u) break;
    }
    const int ex = ((ctrl & 0x40u) ? 1 : 0) | ((ctrl & 0x0Eu) ? 2 : 0);
    u32 cu[8], tk[4]; int nc = 0, nt = 0;
    cu[nc++] = 0; for (int u = 1; u <= 6; u++) if ((c3 >> u) & 1u) cu[nc++] = 1u << u;
    if ((c3 & 0x60u) == 0x60u) cu[nc++] = 0x60u;
    tk[nt++] = 0; for (int u = 1; u <= 3; u++) if ((any >> u) & 1u) tk[nt++] = 1u << (8 + 2 * u);
#define PG(bl, x, cull, cube) do { s_fp_uc_override = uc; s_fp_meta_override = NULL; vp_get_fp_pso_impl(VSK(slot, 0), 1u, bl, 1, DXGI_FORMAT_R8G8B8A8_UNORM, x, 0xFu, cull, cube); s_fp_uc_override = NULL; } while (0)
    for (int t = 0; t < nt; t++) for (int c = 0; c < nc; c++) PG(0u, ex | (int)tk[t], 0x8F05u, cu[c]);
    if (units == 3u) { PG(0x19221085u, ex, 0x8F05u, 0u); PG(0x59221085u, ex, 0x8F05u, 0u); }
    if (!(units & (units - 1u)) || units == 3u || units == 7u) { PG(0u, ex, 0x02008F05u | 1u << 26, 0u); PG(0u, ex, 0x02008F05u | 4u << 26, 0u); PG(0u, ex, 0x02008F05u | 6u << 26, 0u); }
#undef PG
}
static void pso_prep_run(const char* title)
{
    { const char* e = getenv("PSO_PREP"); if (e && *e == '0') return; }
    if (!s_d3d.device || !s_d3d.vp_root_sig) return;
    prep_load("pso_list.txt"); prep_load("shadercache\\pso_list.txt");
    static int ahead = -1; if (ahead < 0) { const char* e = getenv("PSO_AHEAD"); ahead = (e && *e == '0') ? 0 : 1; }
    if (!s_pr_n && !ahead) return;
    const double t0 = perf_now() * 1000.0;
    u32 len = 0; u8* d = prep_read_shaders(&len);
    if (!d) { fprintf(stderr, "[PSO_PREP] shader file not readable -> shaders are made while playing%c", 10); return; }
    u8* le = (u8*)calloc(1, (size_t)len + 8192u); if (!le) { free(d); return; }
    for (u32 i = 0; i + 4 <= len; i += 4) { le[i] = d[i + 3]; le[i + 1] = d[i + 2]; le[i + 2] = d[i + 1]; le[i + 3] = d[i]; }
    /* programs are found by content: hash what starts at every 8-byte step, keep the offsets of the wanted ones */
    u32* vo = (u32*)malloc(sizeof(u32) * 2u * PREP_MAX); u32* fo = vo ? vo + PREP_MAX : NULL;
    static u32 hk[2][8192]; static int hv[2][8192]; memset(hk, 0, sizeof hk);
    if (!vo) { free(d); free(le); return; }
    for (int i = 0; i < s_pr_n; i++) { vo[i] = fo[i] = 0xFFFFFFFFu; }
    for (int k = 0; k < 2; k++) for (int i = 0; i < s_pr_n; i++) {   /* hash -> first record with it */
        const u32 h = k ? s_pr[i].fp : s_pr[i].vs; u32 b = h & 8191u;
        while (hk[k][b] && hk[k][b] != h) b = (b + 1u) & 8191u;
        if (!hk[k][b]) { hk[k][b] = h; hv[k][b] = i; }
    }
    for (u32 o = 0; o + 16u <= len; o += 8u) {
        const u32 vn = rsx_vp_program_size_instrs(le + o, len - o < 8192u ? len - o : 8192u);
        for (int k = 0; k < 2; k++) {
            u32 h;
            if (k) { u32 kc, full, used, code; if (!fp_scan(d + o, 4096, &kc, &code, &full, &used) || kc > FP_K_SLOTS) continue; h = code ^ 0xB0FFE7EDu; }
            else { if (!vn) continue; h = vp_hash_ucode(le + o, vn * 16u); }
            u32 b = h & 8191u; while (hk[k][b] && hk[k][b] != h) b = (b + 1u) & 8191u;
            if (hk[k][b]) { u32* t = (k ? fo : vo) + hv[k][b]; if (*t == 0xFFFFFFFFu) *t = o; }
        }
    }
    const double t1 = perf_now() * 1000.0;
#define PR_FIND(k, h_, o_) do { u32 b_ = (h_) & 8191u; while (hk[k][b_] != (h_)) b_ = (b_ + 1u) & 8191u; o_ = ((k) ? fo : vo)[hv[k][b_]]; } while (0)
    /* programs found: where they are goes with the line from here on (the line's place changes) */
    static u32 pv[PREP_MAX], pp[PREP_MAX]; const int lines = s_pr_n;
    for (int i = 0; i < s_pr_n; i++) { u32 p; PR_FIND(1, s_pr[i].fp, p); if (p != 0xFFFFFFFFu) prep_canon(&s_pr[i], rsx_fp_texture_mask(d + p, 4096)); }
    prep_dedup();
    for (int i = 0; i < s_pr_n; i++) { PR_FIND(0, s_pr[i].vs, pv[i]); PR_FIND(1, s_pr[i].fp, pp[i]); }
    /* round 1: the texts of all vertex programs, round 2: of all pixel programs; what has no result yet is compiled now */
    int njob = 0, slot0 = -1; if (shcp_cfg()) for (int i = 0; i < 300 && !s_shcp_loaded; i++) Sleep(10);
    const int prep0 = s_prep_on; s_prep_on = 1;
    s_cc_collect = 1;
    for (int i = 0; i < s_pr_n; i++) if (pv[i] != 0xFFFFFFFFu) { int j = 0; while (j < i && pv[j] != pv[i]) j++; if (j == i) vp_vs_build(NULL, le + pv[i], rsx_vp_program_size_instrs(le + pv[i], 8192u) * 16u, s_pr[i].vs); }
    s_cc_collect = 0;
    njob += (int)s_cc_n; prep_compile(0, 0, (int)s_cc_n + s_pr_n);
    for (int i = 0; i < s_pr_n && slot0 < 0; i++) if (pv[i] != 0xFFFFFFFFu) slot0 = vp_vs_build(NULL, le + pv[i], rsx_vp_program_size_instrs(le + pv[i], 8192u) * 16u, s_pr[i].vs);
    if (slot0 >= 0) {
        s_cc_collect = 1;
        for (int i = 0; i < s_pr_n; i++) if (pp[i] != 0xFFFFFFFFu) {
            const PrepRec* r = &s_pr[i]; int j = 0;   /* the numbers the text depends on */
            while (j < i && !(pp[j] == pp[i] && s_pr[j].exp32 == r->exp32 && s_pr[j].cube == r->cube && (s_pr[j].cull >> 25) == (r->cull >> 25) && s_pr[j].blend == r->blend && s_pr[j].nrt == r->nrt)) j++;
            if (j < i) continue;
            s_fp_uc_override = d + pp[i]; s_fp_meta_override = NULL;
            vp_get_fp_pso_impl(VSK(slot0, 0), 1u, r->blend, (int)r->nrt, (DXGI_FORMAT)r->rtfmt, (int)r->exp32, r->cmask, r->cull & ~0x00FF0000u, r->cube);
            s_fp_uc_override = NULL;
        }
        s_cc_collect = 0;
        njob += (int)s_cc_n; prep_compile(0, 0, (int)s_cc_n + s_pr_n);
    }
    s_prep_on = prep0;
    const double t2 = perf_now() * 1000.0;
    /* compile_vp bumps vp_gen once at the first draw; build the entries under the value the draws will use */
    const u32 gen_add = s_d3d.vp_ready ? 0u : 1u; s_d3d.vp_gen += gen_add;
    int nov = 0, nof = 0, bad = 0, ok = 0; double tlast = 0.0;
    s_prep_on = 1;
    for (int i = 0; i < s_pr_n; i++) {
        const PrepRec* r = &s_pr[i];
        if (perf_now() - tlast > 0.1) { prep_screen(i, s_pr_n); tlast = perf_now(); }
        const u32 v = pv[i], p = pp[i];
        if (v == 0xFFFFFFFFu) { nov++; continue; }
        if (p == 0xFFFFFFFFu) { nof++; continue; }
        int slot = -1;
        for (int j = 0; j < s_d3d.vp_vs_n; j++) if (s_d3d.vp_vs[j].hash == r->vs) { slot = j; break; }
        if (slot < 0) slot = vp_vs_build(NULL, le + v, rsx_vp_program_size_instrs(le + v, 8192u) * 16u, r->vs);
        if (slot < 0) { bad++; continue; }
        u32 cull = r->cull;
        static const StencilKey none = { 0 };
        if ((cull & 0x8000u) && memcmp(&r->sk, &none, sizeof none)) { int add = 0; const u32 si = stk_intern(&r->sk, &add); if (!si) { bad++; continue; } cull |= si << 16; }
        const u32 lay = r->lay == PREP_OLD ? 0u : vl_intern(r->lay);
        s_fp_uc_override = d + p; s_fp_meta_override = NULL;
        if (vp_get_fp_pso_impl(VSK(slot, lay), 1u, r->blend, (int)r->nrt, (DXGI_FORMAT)r->rtfmt, (int)r->exp32, r->cmask, cull, r->cube)) ok++; else bad++;
        s_fp_uc_override = NULL;
    }
    s_prep_on = 0; s_d3d.vp_gen -= gen_add;
    prep_screen(s_pr_n, s_pr_n);
    if (title) SetWindowTextA(s_d3d.hwnd, title);
    psl_save("prepared");
    /* the programs no line names, in the background */
    int nav = 0, nap = 0;
    const double t3 = perf_now() * 1000.0;
    if (ahead && slot0 >= 0) {
        static u32 seen[1024]; int ns = 0; const u32 have0 = s_cc_have;
        s_prep_on = 1; s_cc_collect = 1;
        for (u32 o = 0; o + 32u <= len;) {
            u32 at = 0, by = 0; const int k = prep_header(d, le, len, o, &at, &by);
            if (!k) { o += 4u; continue; }
            u32 h, kc, full, used, code;
            if (k == 1) h = vp_hash_ucode(le + at, by); else { fp_scan(d + at, by, &kc, &code, &full, &used); h = code ^ 0xB0FFE7EDu; }
            const u32 ctrl = prep_be(d + o + 8u, 4); o = at + by;
            int i = 0; while (i < ns && seen[i] != h) i++;
            if (i < ns || ns == 1024) continue;
            seen[ns++] = h;
            i = 0; while (i < s_pr_n && (k == 1 ? s_pr[i].vs : s_pr[i].fp) != h) i++;
            if (i < s_pr_n) continue;
            if (k == 1) { nav++; vp_vs_build(NULL, le + at, by, h); } else { nap++; prep_guess(d + at, ctrl, slot0); }
        }
        s_prep_on = 0; s_cc_collect = 0;
        fprintf(stderr, "[PSO_PREP] %d programs in the game's file; not met yet: %d vertex, %d pixel programs -> %u shaders, %u of them stored, %u to compile (%.0f ms)%c",
                ns, nav, nap, s_cc_n + s_cc_have - have0, s_cc_have - have0, s_cc_n, perf_now() * 1000.0 - t3, 10);
        prep_compile(1, 0, 0);
    }
    free(vo); free(le); free(d);
    fprintf(stderr, "[PSO_PREP] %d of %d pipelines ready in %.0f ms (%d lines; reading the game's shaders %.0f ms, %d shaders compiled in %.0f ms); vertex program not found %d, pixel program not found %d, failed %d%c",
            ok, s_pr_n, perf_now() * 1000.0 - t0, lines, t1 - t0, njob, t2 - t1, nov, nof, bad, 10);
    fprintf(stderr, "[PSO_PREP] pipeline library: hits %ld, misses %ld%c", (long)s_psl_hit, (long)s_psl_miss, 10);
}
