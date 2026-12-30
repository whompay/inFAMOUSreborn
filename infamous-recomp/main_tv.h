/* Included by main_native.cpp only: the story broadcasts on the city's TVs (news, TV Jacker) in the top right corner, like in the second game.
 *
 * The game opens such a broadcast when one is due and Cole is near a TV, plays it once and closes it (script of the TVs: LOidPsaAvailable,
 * MovieOpenTv, PlayMovie). Everything else on screens in the city is a video of another kind that runs in a loop (ads, the cartoon,
 * static), so "opened by MovieOpenTv, playing, and on the list below" is exactly the story ones. The picture is handed to
 * rsx_tvpip.h once per picture of the video; it does not matter then whether the TV itself is still there.
 *
 * Sound: every frame the game works out how loud the nearest TV is and on which side, and gives both to the two functions here. While a
 * broadcast is shown in the corner they get full volume (times the game's own setting for TVs) and the middle instead.
 * Subtitles: the game has none for these. tv_subs\en.txt next to the exe or one folder up holds ours: "[name of the video]", then lines
 * "from to text" in seconds. They go through the game's own subtitle box, so place, font and size are those of the story's, its option
 * Subtitles turns them off too, and a line of the game itself goes first.
 * TV_PIP=0 = as before. TV_PIP_LOG=1 says what it does; TV_PIP_TEST=<number of the video in oid_manifest.txt>[,seconds] starts one. Hooks: tools/call_hooks.py. */
#include <chrono>
void func_002D9C20_game(ppu_context*); void func_00182B68_game(ppu_context*); void func_00183508_game(ppu_context*); void func_00287F40(ppu_context*);
void func_00051408(ppu_context*); void func_00051560(ppu_context*); void func_0031F050(ppu_context*);
extern "C" { extern volatile int g_ui_tv_pip; void uiov_tv_alive(void); FILE* uiov_tv_subs(void);
void uiov_tv_frame(int w, int h, const uint8_t* y, uint32_t yp, const uint8_t* cr, uint32_t crp, const uint8_t* cb, uint32_t cbp); }
PORT_LOCAL_NS {
constexpr uint32_t kMovies = PGM(0x008EB1E0u), kTvSound = PGM(0x008EB270u), kVolumes = PGM(0x00907DB0u);
constexpr uint32_t kTvId = 0x00F05E00u, kTvText = 0x0FD01000u, kTvStore = PGM(0x007D5F80u);   /* 8 numbers of texts that are ours, 0x200 bytes each; the game's settings */
inline uint64_t tv_ms() { return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
const bool s_tv_log = getenv("TV_PIP_LOG") != nullptr;
inline bool tv_ok(uint32_t p, uint32_t n = 4) { return p >= 0x10000u && p < 0x50000000u - n; }

/* dallas = the TV Jacker. The first number is the island. The last two are the same man on Zeke's TV and on the big screen; they only
 * count when the game plays them as a broadcast, not as a loop. */
bool tv_story(const char* s)
{
    static const struct { const char* t; int n; } k[] = { { "dallas_i1_", 10 }, { "dallas_i2_", 10 }, { "dallas_i3_", 4 }, { "news_i1_a", 6 }, { "news_i2_a", 5 }, { "news_i3_a", 2 } };
    for (const auto& e : k) { const size_t l = strlen(e.t); if (strncmp(s, e.t, l)) continue;
        const char* d = s + l; return d[0] >= '0' && d[0] <= '9' && d[1] >= '0' && d[1] <= '9' && !d[2] && atoi(d) >= 1 && atoi(d) <= e.n; }
    return !strcmp(s, "zekes_tv_dallas_feed") || !strcmp(s, "jumbotron_dallas");
}
bool tv_name(uint32_t m, char* o)   /* u16 users, then the path in UTF-16 */
{
    const uint32_t p = rd32(m + 0x20); int n = 0; if (!tv_ok(p, 256)) return false;
    for (uint32_t i = 2; i < 200; i += 2) { const unsigned c = vm_base[p + i] << 8 | vm_base[p + i + 1];
        if (!c || c == '.') break; if (c == '/' || c == '\\') { n = 0; continue; } if (c > 126 || n >= 47) return false; o[n++] = (char)c; }
    o[n] = 0; return n > 0;
}
char s_tv_what[48]; double s_tv_sec;
/* main thread, once per frame: the broadcast that is playing (0 = none); its picture goes to the overlay when the video is one further */
uint32_t tv_now()
{
    static uint32_t last_m, last_f; char* const what = s_tv_what; const uint32_t a = rd32(kMovies + 0x40), n = rd32(kMovies + 0x44); uint32_t m = 0; char s[48];
    if (n && n <= 64 && tv_ok(a, 4 * n)) for (uint32_t i = 0; i < n && !m; i++) {
        const uint32_t x = rd32(a + 4 * i); if (tv_ok(x, 0x60) && rd32(x + 0x28) == 1 && rd32(x + 0x1C) == 2 && !rd32(x + 0x54) && tv_name(x, s) && tv_story(s)) m = x; }
    if (!m) { if (last_m && s_tv_log) fprintf(stderr, "[TV] %s over, last picture %u\n", what, last_f); last_m = last_f = 0; return 0; }
    if (m != last_m) { last_m = m; last_f = 0; memcpy(what, s, sizeof s_tv_what); s_tv_sec = 0; if (s_tv_log) fprintf(stderr, "[TV] %s begins\n", s); }
    /* Bink's own structures: the video (width, height, pictures, the next one from 1, .., rate as a fraction) and its two buffers with their planes */
    const uint32_t h = rd32(m + 0x40), b = rd32(m + 0x44); if (!tv_ok(h, 0x20) || !tv_ok(b, 0x78)) return m;
    const uint32_t w = rd32(h), t = rd32(h + 4), f = rd32(h + 0xC), num = rd32(h + 0x14), den = rd32(h + 0x18), cur = rd32(b + 0x14);
    if (f < 2 || cur > 1 || !num || w > 256 || t > 192 || w < 16 || t < 16) return m;
    s_tv_sec = (double)(f - 2) * den / num;
    if (f == last_f) { uiov_tv_alive(); return m; }
    uint32_t p[6]; for (uint32_t i = 0; i < 3; i++) { p[2 * i] = rd32(b + 0x18 + 0x30 * cur + 12 * i + 4); p[2 * i + 1] = rd32(b + 0x18 + 0x30 * cur + 12 * i + 8); }
    for (uint32_t i = 0; i < 3; i++) if (p[2 * i + 1] < (i ? w / 2 : w) || p[2 * i + 1] > 1024 || !p[2 * i] || p[2 * i] > 0xCFF00000u) return m;
    last_f = f; uiov_tv_frame((int)w, (int)t, vm_base + p[0], p[1], vm_base + p[2], p[3], vm_base + p[4], p[5]);
    return m;
}
void tv_call(ppu_context* c, void (*f)(ppu_context*), uint32_t a, uint32_t b, uint32_t d) { c->gpr[3] = a; c->gpr[4] = b; c->gpr[5] = d; f(c); drain(c); }
struct TvLine { std::string what, text; double t0, t1; };
std::vector<TvLine> tv_subs_load()
{
    std::vector<TvLine> o; const char* l = getenv("PS3_LANG"); if (l && *l && strcmp(l, "english") && strcmp(l, "british")) return o;   /* the broadcast speaks the game's language */
    FILE* f = uiov_tv_subs(); if (!f) return o;
    char b[640], what[48] = "";
    while (fgets(b, sizeof b, f)) {
        b[strcspn(b, "\r\n")] = 0; double t0, t1; int at = 0;
        if (*b == '[') { b[strcspn(b, "]")] = 0; snprintf(what, sizeof what, "%s", b + 1); }
        else if (*what && sscanf(b, "%lf %lf %n", &t0, &t1, &at) >= 2 && at && b[at] && strlen(b + at) < 0x200) o.push_back({ what, b + at, t0, t1 }); }
    fclose(f); fprintf(stderr, "[TV] %d subtitle lines\n", (int)o.size()); return o;
}
void tv_subs(ppu_context* ctx)   /* the line that is due goes to the subtitle box, once */
{
    static const std::vector<TvLine> ln = tv_subs_load(); static int shown = -1; int i = -1;
    for (size_t k = 0; k < ln.size(); k++) if (s_tv_sec >= ln[k].t0 && s_tv_sec < ln[k].t1 && ln[k].what == s_tv_what) { i = (int)k; break; }
    if (i == shown) return; if (i < 0) { shown = -1; return; }
    const uint32_t box = rd32(PGM(0x00917904u)); if (!tv_ok(box, 0x2E0) || !vm_base[kTvStore + 0x108] || ln[i].t1 - s_tv_sec < 0.3) return;
    if (rd32(box + 0x2DC) != ~0u && rd32(box + 0x2C0) - kTvId >= 8u) return;   /* the game's own line is up */
    shown = i; const uint32_t k = (uint32_t)i & 7u; memcpy(vm_base + kTvText + k * 0x200u, ln[i].text.c_str(), ln[i].text.size() + 1);
    ppu_context c; memcpy(&c, ctx, sizeof c); c.gpr[1] = ((uint32_t)ctx->gpr[1] - 0x2000u) & ~0xFu; c.fpr[1] = ln[i].t1 - s_tv_sec; tv_call(&c, func_0031F050, box, kTvId + k, 0);
    if (s_tv_log) fprintf(stderr, "[TV] %.2f line %d\n", s_tv_sec, i);
}
void tv_test(ppu_context* ctx)   /* what the TV's script does: open, play */
{
    static int id = -1; static double at; static uint64_t t0; if (!id) return;
    if (id < 0) { const char* e = getenv("TV_PIP_TEST"), *k = e ? strchr(e, ',') : nullptr; id = e ? atoi(e) : 0; at = k ? atof(k + 1) : 5; t0 = tv_ms(); return; }
    if (tv_ms() - t0 < (uint64_t)(at * 1000)) return;
    ppu_context c; memcpy(&c, ctx, sizeof c); c.gpr[1] = ((uint32_t)ctx->gpr[1] - 0x2000u) & ~0xFu;
    tv_call(&c, func_00051408, 0, (uint32_t)id, 0); const uint32_t m = (uint32_t)c.gpr[3]; fprintf(stderr, "[TV] test: opened %d = %08X\n", id, m); id = 0;
    if (!m) return; vm_write32(m + 4, rd32(m + 4) + 1);   /* the reference the script would hold */
    c.gpr[1] = ((uint32_t)ctx->gpr[1] - 0x2000u) & ~0xFu; tv_call(&c, func_00051560, 0, m, 0);
}
uint32_t s_tv_m = 0; uint32_t s_tv_v = 0;
}
void func_002D9C20(ppu_context* ctx)   /* the text of a number */
{
    if (__builtin_expect((uint32_t)ctx->gpr[3] - kTvId < 8u, 0)) { ctx->gpr[3] = kTvText + ((uint32_t)ctx->gpr[3] - kTvId) * 0x200u; return; }
    func_002D9C20_game(ctx);
}
void func_00182B68(ppu_context* ctx)   /* volume of the TVs (f1), once per frame; always followed by the side */
{
    if ((uint32_t)ctx->gpr[3] == kTvSound) {
        tv_test(ctx); s_tv_m = tv_now(); const double was = ctx->fpr[1];
        if (s_tv_m && g_ui_tv_pip) { ppu_context c; memcpy(&c, ctx, sizeof c); c.gpr[1] = ((uint32_t)ctx->gpr[1] - 0x400u) & ~0xFu; tv_call(&c, func_00287F40, kVolumes, 14, 0); ctx->fpr[1] = c.fpr[1]; tv_subs(ctx); }
        if (s_tv_log && s_tv_m && !(s_tv_v++ % 120)) fprintf(stderr, "[TV] volume %.3f instead of %.3f\n", ctx->fpr[1], was);
    }
    func_00182B68_game(ctx);
}
void func_00183508(ppu_context* ctx)   /* left -1 .. right 1 (f1) */
{
    if ((uint32_t)ctx->gpr[3] == kTvSound && s_tv_m && g_ui_tv_pip) ctx->fpr[1] = 0.0;
    func_00183508_game(ctx);
}
