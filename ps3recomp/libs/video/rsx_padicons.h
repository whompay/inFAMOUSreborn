/* CONTROLLER ICONS (included by rsx_d3d12_backend.c after rsx_picmods.h): the game's button pictures are 32x32, 32x16 and one
 * 512x256 icon font, all PlayStation 3. assets/pad_icons.bin (tools/make_pad_icons.py) has our own ones for seven controllers,
 * 4 to 8 times as large, no game data in it. One set is unpacked on a thread of its own (~15 ms) and then replaces the pictures
 * when the renderer uploads them; pictures are recognised by checksum + 64-bit hash.
 *
 * Which set: settings menu > Controls > Controller Icons, key PAD_ICONS: auto (the controller in use, cellPad.c), original, or a
 * set's name. Order for every single picture: keyboard/mouse prompts, then a picture mod that is on (rsx_picmods.h), then ours.
 *
 * The icon font also holds the inFAMOUS logo and a question mark. They are not ours, so they are enlarged from the game's picture
 * when it is first uploaded (pi_rest).
 * The replacement is larger than the size the game knows, so it needs its smaller levels, and the game's own sampler settings for
 * these pictures read level 0 only: pi_samp gives draws that use one a sampler with all levels (key mip = 3 in samp_table_get). */
#define PI_SETS 7
#define PI_PICS 32
#define PI_FILE 20    /* pictures in the file */
#define PI_CROSS 19   /* the black cross behind the HUD's four buttons, ours is empty; setting PAD_CROSS (0 hidden, 1 shown) */
#define PI_LEV  6
#define PI_ATS  64    /* places in the game's memory that hold one of the pictures */
#define PI_GLOW 12    /* the yellow frame of a prompt; before it its plates L2, L1, R1, after it the same
                       * frame for each of them, then the plates without their black outline: the frame goes there (pi_var) */
typedef struct { u32 w, h, csum, W, H, nlev; u64 fnv; u32 lofs[PI_LEV]; } PiPic;
static PiPic s_pi_pic[PI_PICS]; static int s_pi_npic = 0;
static u16 s_pi_cell[32][4]; static int s_pi_ncell = 0;
static struct { char name[9]; u32 at, zlen, len; u8* volatile px; volatile LONG busy; int rest; } s_pi_set[PI_SETS]; static int s_pi_nset = 0;
static u8* s_pi_file = NULL;
static u8* volatile s_pi_guest = NULL;   /* the game's icon font picture, kept from its first upload */
static int s_pi_state = 0;            /* 0 not looked for yet, 1 there, -1 not there */
static int s_pi_show = -1;            /* the set drawn this frame, -1 none; changed only by pi_frame */
static int s_pi_noglow = 0;           /* a mod replaces the L1 / R1 / L2 plates but not the signal behind them: ours would not fit */
extern volatile int g_ui_pad_icons;   /* rsx_ui_overlay.c: -1 env, 0 automatic, 1 original, 2.. = set + 2 */
static int s_pi_cross = 0;            /* 1 = leave the game's cross: the player wants it, or a mod draws the four buttons */
extern volatile int g_ui_pad_cross;   /* rsx_ui_overlay.c: -1 env, 0 hidden, 1 shown */
extern volatile int g_input_pad_kind; /* cellPad.c: 0 not known, else set + 1 */
extern int stbi_zlib_decode_buffer(char* obuffer, int olen, const char* ibuffer, int ilen);   /* libs/codec */

static void pi_load(void)
{
    char exe[MAX_PATH]; DWORD n = GetModuleFileNameA(NULL, exe, MAX_PATH); u32 len = 0; s_pi_state = -1;
    if (!n || n >= MAX_PATH) return;
    char* sl = strrchr(exe, '\\'); if (sl) *sl = 0;
    static const char* const rel[] = { "\\assets\\", "\\..\\assets\\", "\\..\\..\\assets\\" };
    for (int i = 0; i < 3 && !s_pi_file; i++) { char p[MAX_PATH + 64]; snprintf(p, sizeof p, "%s%spad_icons.bin", exe, rel[i]); s_pi_file = pm_file(p, &len, 64u << 20); }
    const u8* f = s_pi_file; u32 h[3];
    if (!f) { fprintf(stderr, "[PADICONS] no assets\\pad_icons.bin -> the game's own button pictures%c", 10); return; }
    if (len < 20u || memcmp(f, "IFPADIC4", 8)) goto bad;
    memcpy(h, f + 8, 12);
    if (h[0] > PI_SETS || h[1] != PI_FILE || h[2] > 32u || len < 20u + h[1] * 32u + h[2] * 8u + h[0] * 20u) goto bad;
    u32 o = 20, tot = 0;
    for (u32 i = 0; i < h[1]; i++, o += 32) { PiPic* p = &s_pi_pic[i]; memcpy(&p->w, f + o, 24); memcpy(&p->fnv, f + o + 24, 8);
        if (!p->w || !p->h || p->W > 4096u || p->H > 4096u || p->W < p->w || p->H < p->h || !p->nlev || p->nlev > PI_LEV || ((p->W >> (p->nlev - 1)) & 3u) || ((p->H >> (p->nlev - 1)) & 3u)) goto bad;
        for (u32 l = 0; l < p->nlev; l++) { p->lofs[l] = tot; tot += (p->W >> l) * (p->H >> l); } }
    for (u32 i = 0; i < h[2]; i++, o += 8) memcpy(s_pi_cell[i], f + o, 8);
    for (u32 i = 0; i < h[0]; i++, o += 20) { memcpy(s_pi_set[i].name, f + o, 8); memcpy(&s_pi_set[i].at, f + o + 8, 12);
        if (s_pi_set[i].len != tot || (u64)s_pi_set[i].at + s_pi_set[i].zlen > len) goto bad; }
    s_pi_npic = (int)h[1]; s_pi_ncell = (int)h[2]; s_pi_nset = (int)h[0]; s_pi_state = 1;
    fprintf(stderr, "[PADICONS] %d icon sets, %d pictures each%c", s_pi_nset, s_pi_npic, 10); return;
bad:
    fprintf(stderr, "[PADICONS] assets\\pad_icons.bin is damaged -> the game's own button pictures%c", 10); free(s_pi_file); s_pi_file = NULL;
}
static DWORD WINAPI pi_thread(LPVOID a);
static int pi_set_by_name(const char* v) { for (int i = 0; i < s_pi_nset; i++) if (!_stricmp(v, s_pi_set[i].name)) return i; return -1; }
/* MAP ICONS: the symbols of the map and minimap (missions, clinics, enemies, bolt, search area, the minimap's ring) are 16x16 to 128x128.
 * assets/map_icons.bin (tools/make_map_icons.py) has them drawn again, 4 to 16 times as large, no game data in it; one set for
 * everybody. Same way as above: recognised by checksum + hash at the upload, read with all levels, a picture mod counts first.
 * Only above 720p: there the game's own fit the picture best. Settings menu > Graphics > Map Icons, key MAP_ICONS (0 = the game's). */
#define MAPI_BASE 64                  /* index + 1 of a map picture = 65.. */
#define MAPI_PICS 32
static PiPic s_mapi_pic[MAPI_PICS]; static int s_mapi_n = 0, s_mapi_state = 0; static u8* s_mapi_px = NULL;
static int s_mapi_on = 0;             /* shown this frame; changed only by mapi_frame */
extern volatile int g_ui_map_icons;   /* rsx_ui_overlay.c: -1 env, 0 the game's, 1 ours */
static void mapi_load(void)
{
    char exe[MAX_PATH]; const DWORD n = GetModuleFileNameA(NULL, exe, MAX_PATH); u32 len = 0, h[3]; u8* f = NULL; s_mapi_state = -1;
    if (!n || n >= MAX_PATH) return;
    char* sl = strrchr(exe, '\\'); if (sl) *sl = 0;
    static const char* const rel[] = { "\\assets\\", "\\..\\assets\\", "\\..\\..\\assets\\" };
    for (int i = 0; i < 3 && !f; i++) { char p[MAX_PATH + 64]; snprintf(p, sizeof p, "%s%smap_icons.bin", exe, rel[i]); f = pm_file(p, &len, 64u << 20); }
    if (!f) { fprintf(stderr, "[MAPICONS] no assets\\map_icons.bin -> the game's own map symbols%c", 10); return; }
    u32 tot = 0, o = 20; int ok = len >= 20u && !memcmp(f, "IFMAPIC1", 8);
    if (ok) { memcpy(h, f + 8, 12); ok = h[0] && h[0] <= MAPI_PICS && h[2] <= 16u << 20 && (u64)20u + h[0] * 32u + h[1] <= len; }
    for (u32 i = 0; ok && i < h[0]; i++, o += 32) { PiPic* const p = &s_mapi_pic[i]; memcpy(&p->w, f + o, 24); memcpy(&p->fnv, f + o + 24, 8);
        ok = p->w && p->h && p->W <= 2048u && p->H <= 2048u && p->W >= p->w && p->H >= p->h && p->nlev && p->nlev <= PI_LEV && !((p->W >> (p->nlev - 1)) & 3u) && !((p->H >> (p->nlev - 1)) & 3u);
        for (u32 l = 0; ok && l < p->nlev; l++) { p->lofs[l] = tot; tot += (p->W >> l) * (p->H >> l); } }
    if (ok && tot == h[2] && (s_mapi_px = (u8*)malloc(tot)) != NULL && stbi_zlib_decode_buffer((char*)s_mapi_px, (int)tot, (const char*)f + o, (int)h[1]) == (int)tot) { s_mapi_n = (int)h[0]; s_mapi_state = 1; }
    else { free(s_mapi_px); s_mapi_px = NULL; fprintf(stderr, "[MAPICONS] assets\\map_icons.bin is damaged -> the game's own map symbols%c", 10); }
    free(f);
}
static void mapi_frame(void)
{
    if (!s_mapi_state) mapi_load();
    static int env = -1; if (env < 0) { const char* e = getenv("MAP_ICONS"); env = !(e && *e == '0'); }
    const int on = s_mapi_state > 0 && hud_height() > s_d3d.height && (g_ui_map_icons >= 0 ? g_ui_map_icons : env);
    if (on != s_mapi_on) { s_mapi_on = on; static int n = 0; if (n < 40) { n++; fprintf(stderr, "[MAPICONS] map symbols: %s%c", on ? "redrawn" : "the game's own", 10); } }
}
static inline int mapi_hit(u32 w, u32 h, u32 cs)
{
    if (w != h || (w != 32u && w != 16u && w != 128u)) return 0;
    for (int i = 0; i < s_mapi_n; i++) if (s_mapi_pic[i].csum == cs && s_mapi_pic[i].w == w) return MAPI_BASE + i + 1;
    return 0;
}
/* once per frame, before its first texture */
static void pi_frame(void)
{
    mapi_frame();
    if (!s_pi_state) pi_load();
    if (s_pi_state < 0) return;
    static int env = -2;
    if (env == -2) { const char* e = getenv("PAD_ICONS"); env = !e || !*e || !_stricmp(e, "auto") ? 0 : pi_set_by_name(e) >= 0 ? pi_set_by_name(e) + 2 : 1; }
    const int c = g_ui_pad_icons >= 0 ? g_ui_pad_icons : env, k = g_input_pad_kind;
    const int want = c == 0 ? (k > 0 && k <= s_pi_nset ? k - 1 : -1) : c - 2 < s_pi_nset ? c - 2 : -1;
    int show = want < 0 ? -1 : s_pi_show;
    if (want >= 0) {
        if (s_pi_set[want].px) show = want;
        else if (!InterlockedExchange(&s_pi_set[want].busy, 1)) { HANDLE t = CreateThread(NULL, 0, pi_thread, (LPVOID)(INT_PTR)want, 0, NULL); if (t) CloseHandle(t); }
    }
    if (show != s_pi_show) { s_pi_show = show; static int n = 0; if (n < 40) { n++; fprintf(stderr, "[PADICONS] icons: %s (%s)%c", show < 0 ? "the game's own" : s_pi_set[show].name, c == 0 ? "automatic" : "chosen", 10); } }
    static int cenv = -1; if (cenv < 0) { const char* e = getenv("PAD_CROSS"); cenv = e && *e == '1'; }
    s_pi_cross = g_ui_pad_cross >= 0 ? g_ui_pad_cross : cenv;
    if (show >= 0 && s_pm_tab) {
        for (int i = 1; i <= 4; i++) s_pi_cross |= pm_hit(s_pi_pic[i].w, s_pi_pic[i].h, 0x88u, 0, s_pi_pic[i].csum) != 0;
        int m = 0; const int g = PI_GLOW; for (int i = g - 3; i < g; i++) m |= pm_hit(s_pi_pic[i].w, s_pi_pic[i].h, 0x88u, 0, s_pi_pic[i].csum);
        s_pi_noglow = m && !pm_hit(s_pi_pic[g].w, s_pi_pic[g].h, 0x88u, 0, s_pi_pic[g].csum);
    }
}
/* The game has one yellow frame for L1, R1 and L2. Ours follows the button's own outline, so a frame's draw looks which button is at
 * the same place (pi_var_of in rsx_d3d12_backend.c); each frame then has a texture slot of its own (key_off in vp_upload_tex_slot_impl). */
static int s_pi_var = 0;              /* the frame being looked up now: 0 = round all three, 1 L2, 2 L1, 3 R1; for a plate: 1 = has a frame */
/* our picture for one of the game's (size, format, checksum of the guest bytes); 0 = none, else index + 1 */
static inline int pi_hit(u32 w, u32 h, u32 basef, int cube, u32 cs)
{
    if (s_mapi_on && !cube && basef == 0x88u) { const int m = mapi_hit(w, h, cs); if (m) return m; }
    if (s_pi_show < 0 || cube || basef != 0x88u || (w != 512u && w != 32u && w != 64u) || h > 256u) return 0;
    if (w == 64u) return !s_pi_cross && h == 64u && cs == s_pi_pic[PI_CROSS].csum ? PI_CROSS + 1 : 0;
    for (int i = 0; i < s_pi_npic; i++) if (s_pi_pic[i].csum == cs && s_pi_pic[i].w == w && s_pi_pic[i].h == h) return i != PI_GLOW ? i + 1 + (s_pi_var && i >= PI_GLOW - 3 ? 7 : 0) : s_pi_noglow ? 0 : i + 1 + s_pi_var;
    return 0;
}
static inline u32 pi_key(int i) { return i > MAPI_BASE ? 0x4D490001u + (u32)i * 2654435761u : 0x50490001u + (u32)(s_pi_show * PI_PICS + i) * 2654435761u; }
/* the icon font's logo and question mark, from the game's picture (bottom-up BC3, like ours). Levels: 4x and 2x drawn between the game's
 * texels, 1x copied, half size averaged. Only blocks that are empty in ours and outside its cells. On pi_thread; only the first set, whose
 * picture is uploaded before we know the game's, is done by the upload. */
static void pi_texel(const u8* g, int x, int y, float o[4])   /* premultiplied */
{
    const u8* b = g + ((size_t)(y >> 2) * 128u + (size_t)(x >> 2)) * 16u; const int i = (y & 3) * 4 + (x & 3); u64 v = 0; memcpy(&v, b + 2, 6);
    const int a0 = b[0], a1 = b[1], k = (int)((v >> (3 * i)) & 7u);
    const float a = (k == 0 ? (float)a0 : k == 1 ? (float)a1 : a0 > a1 ? (float)((8 - k) * a0 + (k - 1) * a1) / 7.0f : k == 6 ? 0.0f : k == 7 ? 255.0f : (float)((6 - k) * a0 + (k - 1) * a1) / 5.0f) / 255.0f;
    const u32 c0 = b[8] | (u32)b[9] << 8, c1 = b[10] | (u32)b[11] << 8, q = (b[12 + (i >> 2)] >> (2 * (i & 3))) & 3u; static const float W[4] = { 1.0f, 0.0f, 2.0f / 3.0f, 1.0f / 3.0f }; const float t = W[q];
    o[0] = ((float)(c0 >> 11) * t + (float)(c1 >> 11) * (1 - t)) / 31.0f * a; o[1] = ((float)((c0 >> 5) & 63) * t + (float)((c1 >> 5) & 63) * (1 - t)) / 63.0f * a;
    o[2] = ((float)(c0 & 31) * t + (float)(c1 & 31) * (1 - t)) / 31.0f * a; o[3] = a;
}
static void pi_block(u8* d, float p[16][4])   /* straight alpha in; colours along the brightness: the logo is grey */
{
    float lo = 1e9f, hi = -1e9f, a0 = 0, a1 = 1; int l = 0, h = 0;
    for (int i = 0; i < 16; i++) { const float s = p[i][0] + p[i][1] + p[i][2]; if (p[i][3] > a0) a0 = p[i][3]; if (p[i][3] < a1) a1 = p[i][3]; if (p[i][3] < 0.02f) continue; if (s < lo) { lo = s; l = i; } if (s > hi) { hi = s; h = i; } }
    int A0 = (int)(a0 * 255.0f + 0.5f), A1 = (int)(a1 * 255.0f + 0.5f); if (!A0) { memset(d, 0, 16); return; } if (A0 == A1) A1--;
    u64 v = 0; for (int i = 0; i < 16; i++) { int s = (int)((p[i][3] * 255.0f - (float)A1) / (float)(A0 - A1) * 7.0f + 0.5f); s = s < 0 ? 0 : s > 7 ? 7 : s; v |= (u64)(s == 7 ? 0 : s == 0 ? 1 : 8 - s) << (3 * i); }
    d[0] = (u8)A0; d[1] = (u8)A1; memcpy(d + 2, &v, 6);
    #define PI_565(c) ((u32)((c)[0] * 31.0f + 0.5f) << 11 | (u32)((c)[1] * 63.0f + 0.5f) << 5 | (u32)((c)[2] * 31.0f + 0.5f))
    u32 c0 = PI_565(p[h]), c1 = PI_565(p[l]), ix = 0;
    #undef PI_565
    if (hi - lo > 0.02f && c0 != c1) for (int i = 0; i < 16; i++) { const float s = (p[i][0] + p[i][1] + p[i][2] - lo) / (hi - lo); ix |= (u32)(s > 5.0f / 6 ? 0 : s > 0.5f ? 2 : s > 1.0f / 6 ? 3 : 1) << (2 * i); }
    if (c0 < c1) { const u32 t = c0; c0 = c1; c1 = t; ix ^= 0x55555555u; }
    d[8] = (u8)c0; d[9] = (u8)(c0 >> 8); d[10] = (u8)c1; d[11] = (u8)(c1 >> 8); memcpy(d + 12, &ix, 4);
}
static void pi_rest(u8* px, const PiPic* p, const u8* guest)
{
    static const u8 none[16] = { 0 };
    float (*g)[4] = (float (*)[4])malloc((size_t)p->w * p->h * 16u); if (!g) return;
    for (u32 y = 0; y < p->h; y++) for (u32 x = 0; x < p->w; x++) pi_texel(guest, (int)x, (int)y, g[y * p->w + x]);
    static const float clear[4] = { 0 };
    for (u32 l = 0; l < p->nlev; l++) {
        const u32 bw = (p->W >> l) / 4u, bh = (p->H >> l) / 4u; const float s = (float)p->w / (float)(p->W >> l);   /* game texels per texel of this level */
        for (u32 y = 0; y < bh; y++) for (u32 x = 0; x < bw; x++) {
            u8* d = px + p->lofs[l] + ((size_t)y * bw + x) * 16u; if (memcmp(d, none, 16)) continue;
            const float cx = ((float)x * 4.0f + 2.0f) * s, cy = (float)p->h - ((float)y * 4.0f + 2.0f) * s; int in = 0;   /* the cells count from the top */
            for (int i = 0; i < s_pi_ncell && !in; i++) { const u16* c = s_pi_cell[i]; in = cx > c[0] - 1.6f && cx < c[0] + c[2] + 1.6f && cy > c[1] - 1.6f && cy < c[1] + c[3] + 1.6f; }   /* with the gap between two cells: the game's icons reach into it */
            if (in) continue;
            if (p->W >> l == p->w) { memcpy(d, guest + ((size_t)y * bw + x) * 16u, 16); continue; }
            float q[16][4]; int any = 0;
            for (int i = 0; i < 16; i++) {
                const float u = ((float)(x * 4u + (u32)(i & 3)) + 0.5f) * s - 0.5f, v = ((float)(y * 4u + (u32)(i >> 2)) + 0.5f) * s - 0.5f; const int X = (int)floorf(u), Y = (int)floorf(v); const float fx = u - (float)X, fy = v - (float)Y; const float* t[4];
                for (int k = 0; k < 4; k++) { const int a = X + (k & 1), b = Y + (k >> 1); t[k] = a < 0 || b < 0 || a >= (int)p->w || b >= (int)p->h ? clear : g[(u32)b * p->w + (u32)a]; }
                if (t[0][3] + t[1][3] + t[2][3] + t[3][3] < 1.0f / 512) { q[i][0] = q[i][1] = q[i][2] = q[i][3] = 0.0f; continue; }
                for (int c = 0; c < 4; c++) q[i][c] = (t[0][c] * (1 - fx) + t[1][c] * fx) * (1 - fy) + (t[2][c] * (1 - fx) + t[3][c] * fx) * fy;
                const float a = q[i][3]; if (a > 1.0f / 512) { any = 1; for (int c = 0; c < 3; c++) q[i][c] = q[i][c] >= a ? 1.0f : q[i][c] / a; } else q[i][0] = q[i][1] = q[i][2] = 0.0f;
            }
            if (any) pi_block(d, q);
        }
    }
    free(g);
}
static DWORD WINAPI pi_thread(LPVOID a)
{
    const int i = (int)(INT_PTR)a; u8* q = (u8*)malloc(s_pi_set[i].len);
    if (q && stbi_zlib_decode_buffer((char*)q, (int)s_pi_set[i].len, (const char*)s_pi_file + s_pi_set[i].at, (int)s_pi_set[i].zlen) != (int)s_pi_set[i].len) {
        free(q); q = NULL; fprintf(stderr, "[PADICONS] set %s could not be unpacked%c", s_pi_set[i].name, 10); }
    if (q && s_pi_guest) { pi_rest(q, &s_pi_pic[0], s_pi_guest); s_pi_set[i].rest = 1; }
    MemoryBarrier(); s_pi_set[i].px = q; return 0;   /* busy stays: one try per set */
}
/* the pixels for an upload: checked against the whole picture of the game; NULL = leave the game's */
static const u8* pi_take(int i, const u8* guest, u32 nb, const PiPic** out)
{
    if (i > MAPI_BASE) { const PiPic* const m = &s_mapi_pic[i - MAPI_BASE - 1]; if (nb != m->w * m->h || kg_fnv(guest, nb) != m->fnv) return NULL; *out = m; return s_mapi_px + m->lofs[0]; }
    const PiPic* p = &s_pi_pic[i - 1]; u8* px = s_pi_set[s_pi_show].px;
    if (!px || nb != p->w * p->h || kg_fnv(guest, nb) != p->fnv) return NULL;
    if (p->w == 512u && !s_pi_set[s_pi_show].rest) {
        s_pi_set[s_pi_show].rest = 1; pi_rest(px, p, guest);
        if (!s_pi_guest) { u8* c = (u8*)malloc(nb); if (c) { memcpy(c, guest, nb); MemoryBarrier(); s_pi_guest = c; } } }
    *out = p; return px + p->lofs[0];
}
/* places in guest memory whose picture is one of ours right now: their draws read all levels. Kept by the upload, read when a draw is
 * recorded, so the first frame of a picture may still have the game's sampler. */
static volatile u32 s_pi_at[PI_ATS]; static u8 s_pi_ix[PI_ATS];   /* and which picture (index + 1) */
static volatile LONG s_pi_nat = 0;
static volatile u64 s_pi_mask = 0;   /* a bit per address: nearly every other texture of a frame is told apart by one test */
#define PI_BIT(off) (1ull << (((off) * 2654435761u) >> 26))
static void pi_note(u32 off, int ours)   /* ours: index + 1, 0 = the game's */
{
    const int n = (int)s_pi_nat; int at = -1, fr = -1; for (int i = 0; i < n; i++) { if (s_pi_at[i] == off) at = i; if (!s_pi_at[i]) fr = i; }
    if (!ours) { if (at < 0) return; s_pi_at[at] = 0u; }
    else { const u8 ix = (u8)(ours > PI_CROSS ? ours : ours > PI_GLOW + 4 ? ours - 7 : ours > PI_GLOW ? PI_GLOW + 1 : ours); if (at >= 0) { s_pi_ix[at] = ix; return; }
        if (fr >= 0) { s_pi_ix[fr] = ix; s_pi_at[fr] = off; } else if (n < PI_ATS) { s_pi_ix[n] = ix; s_pi_at[n] = off; MemoryBarrier(); s_pi_nat = n + 1; } }
    u64 m = 0; for (int i = 0; i < (int)s_pi_nat; i++) if (s_pi_at[i]) m |= PI_BIT(s_pi_at[i]); s_pi_mask = m;
}
static inline u32 pi_samp(u32 key, u32 off)
{
    if (!(s_pi_mask & PI_BIT(off)) || !key || !off) return key;
    const int n = (int)s_pi_nat;
    for (int i = 0; i < n; i++) if (s_pi_at[i] == off) return (key & 0xF800FFF0u) | 0xFu;   /* linear, mip = 3: all levels, no bias, no anisotropy */
    return key;
}
static int pi_ix(u32 off)   /* which of our pictures is at this place, index + 1 */
{
    if (off && (s_pi_mask & PI_BIT(off))) for (int i = 0; i < (int)s_pi_nat; i++) if (s_pi_at[i] == off) return s_pi_ix[i];
    return 0;
}
/* the settings menu: the set "Automatic" shows, NULL = none */
const char* rsx_pi_auto(void)
{
    static const char* const nm[PI_SETS] = { "DualShock 3", "DualShock 4", "DualSense", "Xbox 360", "Xbox One", "Xbox Series", "Switch Pro" };
    const int k = g_input_pad_kind; return s_pi_state > 0 && k > 0 && k <= s_pi_nset ? nm[k - 1] : NULL;
}
const char* rsx_pi_mod(void)   /* a mod that is on and replaces one of the button pictures */
{
    for (int i = 0; s_pm_tab && i < s_pi_npic; i++) { const int k = pm_hit(s_pi_pic[i].w, s_pi_pic[i].h, 0x88u, 0, s_pi_pic[i].csum); if (k) return s_pm_unit[s_pm_pic[k - 1].unit].name; }
    return NULL;
}
