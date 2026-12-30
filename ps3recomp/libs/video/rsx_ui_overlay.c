/*
 * rsx_ui_overlay.c -- in-game system-dialog overlay (cellMsgDialog) for the D3D12 backend.
 *
 * Replaces the blocking Win32 MessageBox with a prompt drawn into the game's own frame, the
 * way the PS3 system software overlays its dialogs: the title keeps running, the dialog owns
 * the controller until it is answered, and the answer reaches the title through the normal
 * sysutil callback (cellMsgDialog_tick).
 *
 * Look: the title's own HUD typeface (font_main_latin) and controller glyphs (font_icons),
 * extracted from the game data by infamous-recomp/tools/extract_ui_font.py into
 * assets/ui_font.bin -- see that script for the format. No asset -> uiov_dialog_available()
 * is 0 and cellMsgDialog keeps its MessageBox fallback.
 *
 * Threads: cellMsgDialog (PPU thread) opens/polls/closes; the render thread draws and reads
 * input (uiov_render, once per presented frame); cellPadGetData asks uiov_pad_gate() whether
 * the title may see the pad. All shared state is behind s_cs.
 *
 * Input: Cross = XInput A / Enter / Space / Z, Circle = XInput B / Esc / Backspace / X / C,
 * left/right = d-pad / left stick / arrow keys / A,D / Tab; the mouse hovers and clicks buttons.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

#include "rsx_ui_trainer.h"
/* rsx_ui_trainer.h: the title's trainer page (F10); NULL = no trainer. */
const uiov_trainer_api* volatile g_uiov_trainer = 0;

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d12.h>
#include "rsx_d3d12_abi.h"   /* struct-returning D3D12 calls for every Windows SDK */
#include <d3dcompiler.h>
#include <xinput.h>
#ifdef PS3RECOMP_SDL3
#include "../input/pad_sdl3.h"
#endif
#include <math.h>
#include <limits.h>

#define UIOV_VW_H      720.0f     /* virtual layout height; width follows the backbuffer aspect */
#define UIOV_MAX_VERTS 24000
#define UIOV_FRAMES    3

typedef struct { float x, y, u, v, r, g, b, a; } UVert;
typedef struct { unsigned code; short x, y, w, h, xo, yo, adv, pad; } UGlyph;

/* ---------------- font asset ---------------- */
static int      s_font_state;            /* 0 untried, 1 ok, -1 failed */
static unsigned s_aw, s_ah, s_nt, s_tline, s_ni, s_iline, s_wx, s_wy;
static UGlyph*  s_gl;                    /* s_nt text glyphs then s_ni icon glyphs */
static unsigned char* s_pix;             /* RGBA8 atlas (freed after upload) */

static int font_try(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    char magic[8]; unsigned h[8];
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "IFUIFNT1", 8) || fread(h, 4, 8, f) != 8) { fclose(f); return 0; }
    s_aw = h[0]; s_ah = h[1]; s_nt = h[2]; s_tline = h[3]; s_ni = h[4]; s_iline = h[5]; s_wx = h[6]; s_wy = h[7];
    if (s_aw != 1024 || s_ah != 1024 || !s_nt || s_nt + s_ni > 4096) { fclose(f); return 0; }
    s_gl = (UGlyph*)calloc(s_nt + s_ni, sizeof(UGlyph));
    s_pix = (unsigned char*)malloc((size_t)s_aw * s_ah * 4);
    int ok = s_gl && s_pix;
    for (unsigned i = 0; ok && i < s_nt + s_ni; i++) {
        unsigned char r[20];
        if (fread(r, 1, 20, f) != 20) { ok = 0; break; }
        memcpy(&s_gl[i].code, r, 4); memcpy(&s_gl[i].x, r + 4, 16);
    }
    if (ok && fread(s_pix, 1, (size_t)s_aw * s_ah * 4, f) != (size_t)s_aw * s_ah * 4) ok = 0;
    fclose(f);
    if (!ok) { free(s_gl); free(s_pix); s_gl = NULL; s_pix = NULL; return 0; }
    fprintf(stderr, "[uiov] dialog font loaded: %s (%u text + %u icon glyphs)\n", path, s_nt, s_ni);
    return 1;
}

static int font_load(void)
{
    if (s_font_state) return s_font_state > 0;
    s_font_state = -1;
    const char* e = getenv("UI_FONT");
    if (e && *e && font_try(e)) { s_font_state = 1; return 1; }
    char exe[MAX_PATH]; DWORD n = GetModuleFileNameA(NULL, exe, MAX_PATH);
    if (n && n < MAX_PATH) {
        char* sl = strrchr(exe, '\\'); if (sl) *sl = 0;
        static const char* rel[] = { "\\assets\\ui_font.bin", "\\..\\assets\\ui_font.bin", "\\..\\..\\assets\\ui_font.bin" };
        for (int i = 0; i < 3; i++) {
            char p[MAX_PATH + 64]; snprintf(p, sizeof p, "%s%s", exe, rel[i]);
            if (font_try(p)) { s_font_state = 1; return 1; }
        }
    }
    fprintf(stderr, "[uiov] no assets\\ui_font.bin (run infamous-recomp\\tools\\extract_ui_font.py) -> MessageBox dialogs\n");
    return 0;
}

static const UGlyph* glyph(unsigned code, int icon)
{
    unsigned a = icon ? s_nt : 0, b = icon ? s_nt + s_ni : s_nt;
    for (unsigned i = a; i < b; i++) if (s_gl[i].code == code) return &s_gl[i];
    return NULL;
}

/* ---------------- dialog state ---------------- */
static CRITICAL_SECTION s_cs;
static volatile LONG s_cs_ready;
static void lock(void)
{
    if (s_cs_ready != 2) {
        if (InterlockedCompareExchange(&s_cs_ready, 1, 0) == 0) { InitializeCriticalSection(&s_cs); s_cs_ready = 2; }
        else while (s_cs_ready != 2) Sleep(0);
    }
    EnterCriticalSection(&s_cs);
}
static void unlock(void) { LeaveCriticalSection(&s_cs); }

static struct {
    int active;               /* dialog on screen and owning input */
    int kind;                 /* 1 = OK, 2 = YES/NO */
    int sel;                  /* 0 = first button (OK/Yes), 1 = No */
    int result;               /* 0 pending, 1 OK/YES, 2 NO -- read by the PPU side */
    char msg[2048];
    ULONGLONG t_open, t_close;
    int need_clear;           /* pad latch must be dropped once after the dialog */
    int held;                 /* a dialog key is still held after the answer */
    unsigned prev;            /* input bits last frame (edge detection) */
    float fade_close;         /* alpha the dialog had when it was answered (fade-out) */
    int last_kind, last_sel; char last_msg[2048];
} D;
static volatile ULONGLONG s_last_draw_ms;

int uiov_dialog_available(void)
{
    if (!font_load()) return 0;
    ULONGLONG now = GetTickCount64();
    return s_last_draw_ms && now - s_last_draw_ms < 1500;   /* the renderer is presenting frames */
}

unsigned long long uiov_last_draw_ms(void) { return s_last_draw_ms; }

void uiov_dialog_open(const char* msg, int kind, int default_no)
{
    lock();
    memset(D.msg, 0, sizeof D.msg);
    strncpy(D.msg, msg ? msg : "", sizeof D.msg - 1);
    D.kind = kind; D.sel = (kind == 2 && default_no) ? 1 : 0; D.result = 0;
    D.t_open = GetTickCount64(); D.active = 1; D.prev = 0xFFFFFFFFu;   /* keys already down at open are ignored */
    unlock();
    fprintf(stderr, "[uiov] dialog open (%s): %s\n", kind == 2 ? "yes/no" : "ok", msg ? msg : "");
}

int uiov_dialog_result(void)
{
    lock(); int r = D.result; unlock();
    return r;
}

void uiov_dialog_close(void)
{
    lock();
    if (D.active) { D.active = 0; D.t_close = GetTickCount64(); D.need_clear = 1; D.fade_close = 1.0f;
                    memcpy(D.last_msg, D.msg, sizeof D.msg); D.last_kind = D.kind; D.last_sel = D.sel; }
    D.result = 0;
    unlock();
}

/* 1 = hide the pad from the title, 2 = drop the press latch once then deliver, 0 = normal. */
static volatile int s_menu_open = 0;            /* v194 settings menu (render thread owns it) */
static volatile ULONGLONG s_menu_close_ms = 0;
static volatile int s_menu_need_clear = 0;
volatile int g_uiov_menu_open = 0;              /* read by cellPad.c (free the mouse, no Esc toggle) */
static volatile int s_tr_open = 0;              /* F10 trainer page (render thread owns it) */
static volatile ULONGLONG s_tr_close_ms = 0;
static volatile int s_tr_need_clear = 0;
int uiov_pad_gate(void)
{
    if (s_menu_open) return 1;                   /* v194: the settings menu owns the pad */
    if (s_tr_open) return 1;                     /* F10 trainer page owns the pad */
    if (s_tr_close_ms && GetTickCount64() - s_tr_close_ms < 250) return 1;
    if (s_tr_need_clear) { s_tr_need_clear = 0; return 2; }
    if (s_menu_close_ms && GetTickCount64() - s_menu_close_ms < 250) return 1;
    if (s_menu_need_clear) { s_menu_need_clear = 0; return 2; }
    if (s_cs_ready != 2) return 0;
    lock();
    int g = 0;
    ULONGLONG now = GetTickCount64();
    if (D.active || (D.held && now - D.t_close < 3000) || (D.t_close && now - D.t_close < 300)) g = 1;
    else if (D.need_clear) { D.need_clear = 0; g = 2; }
    unlock();
    return g;
}

/* ---------------- input ---------------- */
enum { IN_OK = 1, IN_BACK = 2, IN_LEFT = 4, IN_RIGHT = 8, IN_TAB = 16, IN_UP = 32, IN_DOWN = 64, IN_SELECT = 128,
       IN_TABL = 256, IN_TABR = 512 };   /* local: settings tabs, L1 / R1, Q / E */
static unsigned read_input(HWND hwnd)
{
    unsigned b = 0;
    for (DWORD i = 0; i < 4; i++) {
        XINPUT_STATE st; memset(&st, 0, sizeof st);
        if (XInputGetState(i, &st) != ERROR_SUCCESS) continue;
        WORD w = st.Gamepad.wButtons;
        if (w & XINPUT_GAMEPAD_A) b |= IN_OK;
        if (w & XINPUT_GAMEPAD_B) b |= IN_BACK;
        if ((w & XINPUT_GAMEPAD_DPAD_LEFT) || st.Gamepad.sThumbLX < -16000) b |= IN_LEFT;
        if ((w & XINPUT_GAMEPAD_DPAD_RIGHT) || st.Gamepad.sThumbLX > 16000) b |= IN_RIGHT;
        if ((w & XINPUT_GAMEPAD_DPAD_UP) || st.Gamepad.sThumbLY > 16000) b |= IN_UP;
        if ((w & XINPUT_GAMEPAD_DPAD_DOWN) || st.Gamepad.sThumbLY < -16000) b |= IN_DOWN;
        if (w & XINPUT_GAMEPAD_BACK) b |= IN_SELECT;
        if (w & XINPUT_GAMEPAD_LEFT_SHOULDER) b |= IN_TABL;
        if (w & XINPUT_GAMEPAD_RIGHT_SHOULDER) b |= IN_TABR;
    }
    { extern volatile unsigned g_pad_file_held;   /* v219: PAD_FILE (unattended bench driver), PS3 button mask */
      const unsigned m = g_pad_file_held;
      if (m & 0x4000) b |= IN_OK;     if (m & 0x2000) b |= IN_BACK;
      if (m & 0x0080) b |= IN_LEFT;   if (m & 0x0020) b |= IN_RIGHT;
      if (m & 0x0010) b |= IN_UP;     if (m & 0x0040) b |= IN_DOWN;
      if (m & 0x0001) b |= IN_SELECT;
      if (m & 0x0400) b |= IN_TABL;   if (m & 0x0800) b |= IN_TABR; }
#ifdef PS3RECOMP_SDL3
    {   /* local: PlayStation / Steam pads read through SDL3 (pad_sdl3.c) -- a DualShock 4's Cross must confirm these
         * dialogs too; this read only saw XInput pads and the keyboard (Enter), so "Press X" needed Enter. */
        PadSdlPad sp[4];
        const int ns = pad_sdl3_get(sp, 4);
        for (int i = 0; i < ns; i++) {
            if (!sp[i].connected) continue;
            const unsigned m = sp[i].buttons;
            if (m & 0x4000) b |= IN_OK;     if (m & 0x2000) b |= IN_BACK;
            if ((m & 0x0080) || sp[i].lx < 64)  b |= IN_LEFT;
            if ((m & 0x0020) || sp[i].lx > 192) b |= IN_RIGHT;
            if ((m & 0x0010) || sp[i].ly < 64)  b |= IN_UP;
            if ((m & 0x0040) || sp[i].ly > 192) b |= IN_DOWN;
            if (m & 0x0001) b |= IN_SELECT;
            if (m & 0x0400) b |= IN_TABL;   if (m & 0x0800) b |= IN_TABR;
        }
    }
#endif
    if (hwnd && GetForegroundWindow() == hwnd) {
        #define K(vk) (GetAsyncKeyState(vk) & 0x8000)
        if (K(VK_RETURN) || K(VK_SPACE) || K('Z')) b |= IN_OK;
        if (K(VK_ESCAPE) || K(VK_BACK) || K('X') || K('C')) b |= IN_BACK;
        if (K(VK_LEFT) || K('A')) b |= IN_LEFT;
        if (K(VK_RIGHT) || K('D')) b |= IN_RIGHT;
        if (K(VK_TAB)) b |= IN_TAB;
        if (K('Q')) b |= IN_TABL;
        if (K('E')) b |= IN_TABR;
        if (K(VK_UP) || K('W')) b |= IN_UP;
        if (K(VK_DOWN) || K('S')) b |= IN_DOWN;
        #undef K
    }
    return b;
}

/* ---------------- geometry ---------------- */
static UVert* s_v; static unsigned s_nv;
static float s_k, s_vw;                    /* backbuffer px per virtual px, virtual width */

static void quad_uv(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                    const float c0[4], const float c1[4], int horiz)
{
    if (s_nv + 6 > UIOV_MAX_VERTS) return;
    /* c0 at top/left, c1 at bottom/right */
    const float* tl = c0; const float* tr = horiz ? c1 : c0; const float* bl = horiz ? c0 : c1; const float* br = c1;
    UVert q[4] = {
        { x0, y0, u0, v0, tl[0], tl[1], tl[2], tl[3] }, { x1, y0, u1, v0, tr[0], tr[1], tr[2], tr[3] },
        { x0, y1, u0, v1, bl[0], bl[1], bl[2], bl[3] }, { x1, y1, u1, v1, br[0], br[1], br[2], br[3] } };
    UVert* o = s_v + s_nv;
    o[0] = q[0]; o[1] = q[1]; o[2] = q[2]; o[3] = q[2]; o[4] = q[1]; o[5] = q[3];
    s_nv += 6;
}
static void rect(float x0, float y0, float x1, float y1, const float c0[4], const float c1[4], int horiz)
{
    float u = (s_wx + 0.5f) / s_aw, v = (s_wy + 0.5f) / s_ah;
    quad_uv(x0, y0, x1, y1, u, v, u, v, c0, c1, horiz);
}
static void rgba(float o[4], float r, float g, float b, float a) { o[0] = r; o[1] = g; o[2] = b; o[3] = a; }
/* a line through n points (x, y, colour each), w thick, with soft edges one pixel wide */
typedef struct { float x, y, c[4]; } LPt;
static void line_strip(const LPt* p, int n, float w)
{
    const float u = (s_wx + 0.5f) / s_aw, v = (s_wy + 0.5f) / s_ah, in = w * 0.5f, out = in + 1.0f / s_k; float ox = 0, oy = 0, px = 0, py = 0;
    for (int i = 0; i < n; i++) {
        /* at a bend both pieces share the direction in between; it reaches a little further there, at most double */
        float ax = 0, ay = 0, bx = 0, by = 0;
        if (i > 0) { const float dx = p[i].x - p[i - 1].x, dy = p[i].y - p[i - 1].y, k = 1.0f / sqrtf(dx * dx + dy * dy + 1e-12f); ax = -dy * k; ay = dx * k; }
        if (i < n - 1) { const float dx = p[i + 1].x - p[i].x, dy = p[i + 1].y - p[i].y, k = 1.0f / sqrtf(dx * dx + dy * dy + 1e-12f); bx = -dy * k; by = dx * k; }
        if (!i) { ax = bx; ay = by; } if (i == n - 1) { bx = ax; by = ay; }
        ox = ax + bx; oy = ay + by; { const float l = ox * ox + oy * oy, k = l > 1.0f ? 2.0f / l : 2.0f / (sqrtf(l) + 1e-6f); ox *= k; oy *= k; }
        if (i && s_nv + 18 <= UIOV_MAX_VERTS) {
            static const float side[4] = { -1, -1, 1, 1 }, a[4] = { 0, 1, 1, 0 }; const LPt* q[2] = { &p[i - 1], &p[i] }; const float nx[2] = { px, ox }, ny[2] = { py, oy };
            UVert e[2][4];
            for (int j = 0; j < 2; j++) for (int k = 0; k < 4; k++) { const float d = side[k] * (a[k] ? in : out); const UVert t = { q[j]->x + nx[j] * d, q[j]->y + ny[j] * d, u, v, q[j]->c[0], q[j]->c[1], q[j]->c[2], q[j]->c[3] * a[k] }; e[j][k] = t; }
            for (int k = 0; k < 3; k++) { UVert* o = s_v + s_nv; o[0] = e[0][k]; o[1] = e[1][k]; o[2] = e[0][k + 1]; o[3] = e[0][k + 1]; o[4] = e[1][k]; o[5] = e[1][k + 1]; s_nv += 6; }
        }
        px = ox; py = oy;
    }
}

static unsigned utf8_next(const unsigned char** p)
{
    const unsigned char* s = *p; unsigned c = *s++;
    if (c >= 0xC0 && c < 0xE0 && (*s & 0xC0) == 0x80) { c = ((c & 0x1F) << 6) | (*s++ & 0x3F); }
    else if (c >= 0xE0 && c < 0xF0 && (s[0] & 0xC0) == 0x80 && (s[1] & 0xC0) == 0x80) { c = ((c & 0x0F) << 12) | ((s[0] & 0x3F) << 6) | (s[1] & 0x3F); s += 2; }
    else if (c >= 0x80) c = '?';
    *p = s; return c;
}
static unsigned map_char(unsigned c)
{
    if (c == 0x2018 || c == 0x2019) return '\'';
    if (c == 0x201C || c == 0x201D) return '"';
    if (c == 0x2013 || c == 0x2014) return '-';
    return c;
}
static float text_width(const char* s, int n, float size)
{
    float w = 0; const unsigned char* p = (const unsigned char*)s; const unsigned char* e = p + n;
    while (p < e && *p) { unsigned c = map_char(utf8_next(&p)); const UGlyph* g = glyph(c, 0); if (!g) g = glyph(' ', 0); if (g) w += g->adv; }
    return w * size / s_tline;
}
static void text_draw(const char* s, int n, float x, float y, float size, const float col[4])
{
    float sc = size / s_tline, pen = x; const unsigned char* p = (const unsigned char*)s; const unsigned char* e = p + n;
    while (p < e && *p) {
        unsigned c = map_char(utf8_next(&p)); const UGlyph* g = glyph(c, 0);
        if (!g) g = glyph(' ', 0);
        if (!g) continue;
        if (g->w > 2 && g->h > 2) {
            float x0 = pen + g->xo * sc, y0 = y + g->yo * sc;
            quad_uv(x0, y0, x0 + g->w * sc, y0 + g->h * sc,
                    (float)g->x / s_aw, (float)g->y / s_ah, (float)(g->x + g->w) / s_aw, (float)(g->y + g->h) / s_ah, col, col, 0);
        }
        pen += g->adv * sc;
    }
}
static float icon_draw(unsigned code, float x, float y, float size, float alpha)
{
    const UGlyph* g = glyph(code, 1); if (!g) return 0;
    float sc = size / s_iline, c[4]; rgba(c, 1, 1, 1, alpha);
    quad_uv(x, y, x + g->w * sc, y + g->h * sc, (float)g->x / s_aw, (float)g->y / s_ah,
            (float)(g->x + g->w) / s_aw, (float)(g->y + g->h) / s_ah, c, c, 0);
    return g->adv * sc;
}

/* word-wrap into at most 12 lines: (start, len) pairs */
static int wrap(const char* msg, float size, float maxw, int st[12], int ln[12])
{
    int n = 0, len = (int)strlen(msg), i = 0;
    while (i < len && n < 12) {
        while (i < len && msg[i] == ' ') i++;
        int start = i, last_ok = -1, j = i;
        while (j <= len) {
            if (j == len || msg[j] == ' ' || msg[j] == '\n') {
                if (last_ok >= 0 && text_width(msg + start, j - start, size) > maxw) break;
                last_ok = j;
                if (j == len || msg[j] == '\n') break;
            }
            j++;
        }
        if (last_ok < 0) last_ok = j;
        st[n] = start; ln[n] = last_ok - start; n++;
        i = last_ok + ((last_ok < len && (msg[last_ok] == '\n' || msg[last_ok] == ' ')) ? 1 : 0);
    }
    return n;
}

typedef struct { float x0, y0, x1, y1; } BtnRect;
static BtnRect s_br[2];          /* last drawn button rects (mouse hit test), render thread only */
static int s_nb;

/* Builds the dialog; returns the button hit rectangles (virtual px). */
static int build_dialog(const char* msg, int kind, int sel, float alpha, float grow, BtnRect* br)
{
    const float cx = s_vw * 0.5f, cy = UIOV_VW_H * 0.5f;
    float c0[4], c1[4];
    static const float BLUE[3] = { 0.36f, 0.72f, 1.0f };
    /* dim the scene */
    rgba(c0, 0, 0, 0, 0.45f * alpha); rect(0, 0, s_vw, UIOV_VW_H, c0, c0, 0);
    float size = 30.0f, lh = 40.0f; int st[12], ln[12];
    int nl = wrap(msg, size, 720.0f, st, ln);
    if (nl > 5) { size = 25.0f; lh = 33.0f; nl = wrap(msg, size, 760.0f, st, ln); }
    float bh = (nl * lh + 110.0f) * grow, y0 = cy - bh * 0.5f, y1 = cy + bh * 0.5f, fade = 36.0f;
    /* the band, with soft top/bottom edges */
    rgba(c0, 0, 0, 0, 0); rgba(c1, 0, 0, 0, 0.80f * alpha);
    rect(0, y0 - fade, s_vw, y0, c0, c1, 0);
    rect(0, y0, s_vw, y1, c1, c1, 0);
    rect(0, y1, s_vw, y1 + fade, c1, c0, 0);
    /* electric edge lines: glow + core, fading out toward the ends */
    float lx0 = cx - 500.0f, lx1 = cx + 500.0f, ys[2] = { y0, y1 - 2.0f };
    for (int i = 0; i < 2; i++) {
        float y = ys[i];
        rgba(c0, BLUE[0], BLUE[1], BLUE[2], 0); rgba(c1, BLUE[0], BLUE[1], BLUE[2], 0.13f * alpha);
        rect(lx0, y - 3, cx, y + 5, c0, c1, 1); rect(cx, y - 3, lx1, y + 5, c1, c0, 1);
        rgba(c1, BLUE[0], BLUE[1], BLUE[2], 0.95f * alpha);
        rect(lx0, y, cx, y + 2, c0, c1, 1); rect(cx, y, lx1, y + 2, c1, c0, 1);
    }
    if (grow < 0.999f) return 0;
    /* message */
    float ty = y0 + 28.0f; float white[4]; rgba(white, 0.96f, 0.96f, 0.96f, alpha);
    for (int i = 0; i < nl; i++) {
        float w = text_width(msg + st[i], ln[i], size);
        text_draw(msg + st[i], ln[i], cx - w * 0.5f, ty - size * 0.18f, size, white);
        ty += lh;
    }
    /* buttons */
    const float isz = 30.0f, gap = 60.0f, lsz = 26.0f;
    int nb = kind == 2 ? 2 : 1;
    const char* lab[2] = { kind == 2 ? "Yes" : "OK", "No" };
    unsigned ico[2] = { 0xF083u, 0xF080u };            /* cross, circle */
    float bw[2], tot = 0;
    for (int i = 0; i < nb; i++) { bw[i] = isz + 10.0f + text_width(lab[i], (int)strlen(lab[i]), lsz); tot += bw[i]; }
    tot += gap * (nb - 1);
    float x = cx - tot * 0.5f, by = y1 - 62.0f;
    for (int i = 0; i < nb; i++) {
        int on = (i == sel);
        if (on && nb > 1) { rgba(c0, BLUE[0], BLUE[1], BLUE[2], 0.9f * alpha); rect(x - 14, by + isz + 8, x + bw[i] + 14, by + isz + 10, c0, c0, 0); }
        icon_draw(ico[i], x, by, isz, alpha);
        float col[4]; if (on || nb == 1) rgba(col, 1, 1, 1, alpha); else rgba(col, 0.62f, 0.62f, 0.62f, alpha);
        text_draw(lab[i], (int)strlen(lab[i]), x + isz + 10.0f, by + isz * 0.5f - lsz * 0.5f - lsz * 0.12f, lsz, col);
        if (br) { br[i].x0 = x - 14; br[i].y0 = by - 6; br[i].x1 = x + bw[i] + 14; br[i].y1 = by + isz + 12; }
        x += bw[i] + gap;
    }
    return nb;
}

/* ---------------- D3D12 ---------------- */
static int s_gfx_state;                     /* 0 untried, 1 ok, -1 failed */
static ID3D12RootSignature* s_rs;
static ID3D12PipelineState* s_pso;
static ID3D12DescriptorHeap* s_heap;
static ID3D12Resource* s_tex;
static ID3D12Resource* s_tex_up;
static int s_tex_uploaded;
static ID3D12Resource* s_vb[UIOV_FRAMES];
static UVert* s_vbmap[UIOV_FRAMES];
static unsigned s_vbi;

static int gfx_init(ID3D12Device* dev, DXGI_FORMAT rtfmt)
{
    if (s_gfx_state) return s_gfx_state > 0;
    s_gfx_state = -1;
    HRESULT hr;
    /* root signature: 4 VS constants (scale/offset), one SRV table, static linear-clamp sampler */
    D3D12_DESCRIPTOR_RANGE rg = {0};
    rg.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; rg.NumDescriptors = 1;
    rg.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    D3D12_ROOT_PARAMETER rp[2]; memset(rp, 0, sizeof rp);
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 4;
    rp[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rp[1].DescriptorTable.NumDescriptorRanges = 1; rp[1].DescriptorTable.pDescriptorRanges = &rg;
    rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sd = {0};
    sd.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sd.MaxLOD = D3D12_FLOAT32_MAX; sd.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd = {0};
    rd.NumParameters = 2; rd.pParameters = rp; rd.NumStaticSamplers = 1; rd.pStaticSamplers = &sd;
    rd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ID3DBlob *sig = NULL, *err = NULL;
    hr = D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err);
    if (FAILED(hr)) { fprintf(stderr, "[uiov] root signature serialize failed\n"); if (err) err->lpVtbl->Release(err); return 0; }
    hr = dev->lpVtbl->CreateRootSignature(dev, 0, sig->lpVtbl->GetBufferPointer(sig), sig->lpVtbl->GetBufferSize(sig),
                                         &IID_ID3D12RootSignature, (void**)&s_rs);
    sig->lpVtbl->Release(sig);
    if (FAILED(hr)) { fprintf(stderr, "[uiov] root signature failed 0x%08lX\n", hr); return 0; }

    static const char vs[] =
        "cbuffer c : register(b0) { float4 so; };\n"
        "struct I { float2 p:POSITION; float2 t:TEXCOORD; float4 c:COLOR; };\n"
        "struct O { float4 p:SV_POSITION; float2 t:TEXCOORD; float4 c:COLOR; };\n"
        "O main(I i) { O o; o.p = float4(i.p.x * so.x - 1.0, 1.0 - i.p.y * so.y, 0, 1); o.t = i.t; o.c = i.c; return o; }\n";
    static const char ps[] =
        "Texture2D tx : register(t0); SamplerState sm : register(s0);\n"
        "struct O { float4 p:SV_POSITION; float2 t:TEXCOORD; float4 c:COLOR; };\n"
        "float4 main(O i) : SV_TARGET { return tx.Sample(sm, i.t) * i.c; }\n";
    ID3DBlob *vb = NULL, *pb = NULL;
    hr = D3DCompile(vs, sizeof vs - 1, "uiov_vs", NULL, NULL, "main", "vs_5_0", 0, 0, &vb, &err);
    if (SUCCEEDED(hr)) hr = D3DCompile(ps, sizeof ps - 1, "uiov_ps", NULL, NULL, "main", "ps_5_0", 0, 0, &pb, &err);
    if (FAILED(hr)) { fprintf(stderr, "[uiov] shader compile failed: %s\n", err ? (const char*)err->lpVtbl->GetBufferPointer(err) : "?"); return 0; }
    D3D12_INPUT_ELEMENT_DESC il[3] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 8,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 } };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd; memset(&pd, 0, sizeof pd);
    pd.pRootSignature = s_rs;
    pd.VS.pShaderBytecode = vb->lpVtbl->GetBufferPointer(vb); pd.VS.BytecodeLength = vb->lpVtbl->GetBufferSize(vb);
    pd.PS.pShaderBytecode = pb->lpVtbl->GetBufferPointer(pb); pd.PS.BytecodeLength = pb->lpVtbl->GetBufferSize(pb);
    pd.InputLayout.pInputElementDescs = il; pd.InputLayout.NumElements = 3;
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pd.RasterizerState.DepthClipEnable = TRUE;
    D3D12_RENDER_TARGET_BLEND_DESC* bd = &pd.BlendState.RenderTarget[0];
    bd->BlendEnable = TRUE; bd->SrcBlend = D3D12_BLEND_SRC_ALPHA; bd->DestBlend = D3D12_BLEND_INV_SRC_ALPHA; bd->BlendOp = D3D12_BLEND_OP_ADD;
    bd->SrcBlendAlpha = D3D12_BLEND_ONE; bd->DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA; bd->BlendOpAlpha = D3D12_BLEND_OP_ADD;
    bd->LogicOp = D3D12_LOGIC_OP_NOOP; bd->RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.SampleMask = UINT_MAX; pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = 1; pd.RTVFormats[0] = rtfmt; pd.SampleDesc.Count = 1;
    hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, &pd, &IID_ID3D12PipelineState, (void**)&s_pso);
    vb->lpVtbl->Release(vb); pb->lpVtbl->Release(pb);
    if (FAILED(hr)) { fprintf(stderr, "[uiov] PSO failed 0x%08lX\n", hr); return 0; }

    D3D12_DESCRIPTOR_HEAP_DESC hd = {0};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = 1; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(dev->lpVtbl->CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void**)&s_heap))) { fprintf(stderr, "[uiov] heap failed\n"); return 0; }

    D3D12_HEAP_PROPERTIES hpd = {0}, hpu = {0}; hpd.Type = D3D12_HEAP_TYPE_DEFAULT; hpu.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC td = {0};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; td.Width = s_aw; td.Height = s_ah; td.DepthOrArraySize = 1; td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hpd, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, NULL,
                                                    &IID_ID3D12Resource, (void**)&s_tex))) { fprintf(stderr, "[uiov] texture failed\n"); return 0; }
    D3D12_RESOURCE_DESC bdsc = {0};
    bdsc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bdsc.Width = (UINT64)s_aw * s_ah * 4; bdsc.Height = 1; bdsc.DepthOrArraySize = 1;
    bdsc.MipLevels = 1; bdsc.SampleDesc.Count = 1; bdsc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hpu, D3D12_HEAP_FLAG_NONE, &bdsc, D3D12_RESOURCE_STATE_GENERIC_READ, NULL,
                                                    &IID_ID3D12Resource, (void**)&s_tex_up))) { fprintf(stderr, "[uiov] upload failed\n"); return 0; }
    void* m = NULL; D3D12_RANGE nr = { 0, 0 };
    if (FAILED(s_tex_up->lpVtbl->Map(s_tex_up, 0, &nr, &m))) return 0;
    memcpy(m, s_pix, (size_t)s_aw * s_ah * 4);     /* 1024 * 4 = 4096-byte rows: already 256-aligned */
    s_tex_up->lpVtbl->Unmap(s_tex_up, 0, NULL);
    free(s_pix); s_pix = NULL;

    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {0};
    sv.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
    D3D12_CPU_DESCRIPTOR_HANDLE ch; RSX_D3D12_CPU_HEAP_START(s_heap)(s_heap, &ch);
    dev->lpVtbl->CreateShaderResourceView(dev, s_tex, &sv, ch);

    bdsc.Width = (UINT64)UIOV_MAX_VERTS * sizeof(UVert);
    for (int i = 0; i < UIOV_FRAMES; i++) {
        if (FAILED(dev->lpVtbl->CreateCommittedResource(dev, &hpu, D3D12_HEAP_FLAG_NONE, &bdsc, D3D12_RESOURCE_STATE_GENERIC_READ, NULL,
                                                        &IID_ID3D12Resource, (void**)&s_vb[i]))) { fprintf(stderr, "[uiov] vb failed\n"); return 0; }
        if (FAILED(s_vb[i]->lpVtbl->Map(s_vb[i], 0, &nr, (void**)&s_vbmap[i]))) return 0;
    }
    s_gfx_state = 1;
    fprintf(stderr, "[uiov] in-game dialog renderer ready\n");
    return 1;
}

/* Called by the D3D12 backend once per presented frame, with the backbuffer bound-able as RTV
 * and in RENDER_TARGET state. Leaves the command list with our root signature/heap bound;
 * the backend only copies/transitions afterwards and re-binds everything next frame. */

/* ===========================================================================
 * v194 SETTINGS MENU (port overlay, same look as the system dialogs).
 * Open: F10 any time; while the game is paused (g_uiov_paused_fn, stubs.cpp: the game's world clock stopped while
 * its real clock runs = pause menu) a hint "F10 / Back  Settings & Quit" is shown -- controller Back or a click on
 * the hint opens it too. Up/Down select, Left/Right (or click / right click) change, Enter/A on a row, Esc/B close.
 * Values live in settings.ini (current directory = infamous-recomp\ for every launcher); main.cpp loads it into the
 * environment at startup (it overrides the launcher). Live settings apply at once through the g_* hooks below;
 * the ones marked "restart" are read once at startup.
 * =========================================================================*/
/* local: hold Cross to skip a comic (infamous-recomp/cutscene_skip.cpp sets these, skip_tick draws them) */
/* COMIC_SKIP_TEST: does not work yet, so only builds with this define have it (whatever settings.ini says) */
#ifdef COMIC_SKIP_TEST
volatile int g_ui_comic_skip = 1, g_skip_state = 0;
#else
volatile int g_ui_comic_skip = 0, g_skip_state = 0;
#endif
volatile unsigned long long g_skip_t = 0, g_skip_seen = 0, g_skip_hint_t = 0;
volatile float g_skip_hold = 0.0f;
extern volatile float g_audio_fade;   /* cellAudio.c */
volatile int g_ui_fps_cap = -2;      /* -2 not set (launcher F7 behaviour), 0 off, 1 auto (v209), else fps -- infamous_clock_probe.h */
volatile int g_ui_kbm_glyphs = -1;   /* -1 env, 0 controller, 1 auto, 2 keyboard/mouse -- rsx_d3d12_backend.c */
volatile int g_ui_pad_icons = -1;    /* local: -1 env, 0 automatic, 1 the game's own, 2.. a set -- rsx_padicons.h */
volatile int g_ui_map_icons = -1;    /* local: -1 env, 0 the game's small map symbols, 1 ours (above 720p) -- rsx_padicons.h */
volatile int g_ui_pad_cross = -1;    /* local: -1 env, 0 hide the black cross behind the HUD's four buttons, 1 keep it */
const char* rsx_pi_auto(void); const char* rsx_pi_mod(void);
volatile int g_ui_mouse_speed = 0;   /* 0 env, else px/s for a full stick -- cellPad.c */
volatile int g_set_vsync = -1;       /* -1 env, 0/1 -- rsx_d3d12_backend.c present_sync_interval */
int rsx_back_buffers(void);            /* rsx_d3d12_backend.c: picture buffers in use */
/* local: detail distances, live (0 / -1 = as started): rsx_d3d12_backend.c lodtab_tick; lodx_v231.h; car_v233.h; infamous_clock_probe.h; stubs.cpp */
volatile float g_set_lod_class = 0.0f, g_set_car_park = 0.0f;
volatile int g_set_lod_shadow = -1, g_set_adapt_lod = -1, g_set_anim_lod = -1;
volatile int g_set_jump_hz = -1;   /* infamous-recomp/main_native.cpp func_00155448_air */
void rsx_grow_settings(void); int rsx_mem_of(const char* key, const char* v, int* upto); void rsx_mem_line(char* t, size_t cap);   /* rsx_grow.h: storage for drawing */
void rsx_gfxset(const char* key, const char* v, int boot);   /* rsx_gfxset.h: graphics settings while the game runs */
int rsx_gfxset_fixed(void);
extern volatile int g_win_fullscreen;   /* rsx_d3d12_backend.c window proc (F11) */
extern volatile int g_ui_tv_pip;   /* rsx_tvpip.h */
extern volatile int g_fs_cutscene_open; /* runtime/ppu/ppu_fs.cpp: story-cutscene movies open right now */
int (*volatile g_uiov_paused_fn)(void) = 0;
volatile unsigned long long g_pause_menu_built_ms = 0;   /* infamous-recomp/stubs.cpp: last time the pause menu was built */
/* v195: set by the native pause-menu entries (stubs.cpp, script natives on the PPU thread): 1 = Settings, 2 = Quit Game */
volatile int g_uiov_request = 0;
/* v243K: val/name 8 -> 12 (Language has 12 choices) */
/* local: 16 -> 24 (the stick rows have 21 steps) */
#define MI_MAXV 24
typedef struct { const char* key; const char* label; int restart; int n; const char* val[MI_MAXV]; const char* name[MI_MAXV]; int cur, saved; } MItem;
/* local: controller stick rows, read by cellPad.c (-1 = not set here) */
extern volatile int g_ui_pad_port_dz, g_ui_pad_dz_l, g_ui_pad_dz_r, g_ui_pad_cam_accel;
#define PCT21(a, b) { "0", "5", "10", "15", "20", "25", "30", "35", "40", "45", "50", "55", "60", "65", "70", "75", "80", "85", "90", "95", "100" }, \
    { a, "5%", "10%", "15%", "20%", "25%", "30%", "35%" b, "40%", "45%", "50%", "55%", "60%", "65%", "70%", "75%", "80%", "85%", "90%", "95%", "100%" }
static MItem s_mi[] = {
    { "FULLSCREEN",      "Display Mode",       0, 2, { "0", "1" }, { "Windowed", "Fullscreen" } },
    { "RES_SCALE",       "Resolution",         0, 5, { "1", "1.5", "2", "2.5", "3" }, { "720p", "1080p", "1440p", "1800p", "2160p (4K)" } },
    /* v243K (from PR #25): DLSS / FSR upscaling and FSR frame generation -- rows exist only in a build made with the
     * NVIDIA DLSS SDK (PS3RECOMP_NGX) and/or the AMD FSR SDK (PS3RECOMP_FFX); rsx_dlss.cpp reads UPSCALER / FSR_FG. */
#if defined(PS3RECOMP_NGX) && defined(PS3RECOMP_FFX)
    { "UPSCALER",        "Upscaling",          0, 13, { "off", "dlaa", "dlss_quality", "dlss_balanced", "dlss_performance", "fsr_native", "fsr_quality", "fsr_balanced", "fsr_performance", "fsr1_ultra", "fsr1_quality", "fsr1_balanced", "fsr1_performance" },
                                                     { "Off", "NVIDIA DLAA", "DLSS Quality", "DLSS Balanced", "DLSS Performance", "FSR Native AA", "FSR Quality", "FSR Balanced", "FSR Performance", "FSR 1.0 Ultra Quality", "FSR 1.0 Quality", "FSR 1.0 Balanced", "FSR 1.0 Performance" } },
#elif defined(PS3RECOMP_NGX)
    { "UPSCALER",        "Upscaling",          0, 9, { "off", "dlaa", "dlss_quality", "dlss_balanced", "dlss_performance", "fsr1_ultra", "fsr1_quality", "fsr1_balanced", "fsr1_performance" },
                                                     { "Off", "NVIDIA DLAA", "DLSS Quality", "DLSS Balanced", "DLSS Performance", "FSR 1.0 Ultra Quality", "FSR 1.0 Quality", "FSR 1.0 Balanced", "FSR 1.0 Performance" } },
#elif defined(PS3RECOMP_FFX)
    { "UPSCALER",        "Upscaling",          0, 9, { "off", "fsr_native", "fsr_quality", "fsr_balanced", "fsr_performance", "fsr1_ultra", "fsr1_quality", "fsr1_balanced", "fsr1_performance" },
                                                     { "Off", "FSR Native AA", "FSR Quality", "FSR Balanced", "FSR Performance", "FSR 1.0 Ultra Quality", "FSR 1.0 Quality", "FSR 1.0 Balanced", "FSR 1.0 Performance" } },
#elif defined(PS3RECOMP_DLSS)   /* FSR 1.0 needs no SDK */
    { "UPSCALER",        "Upscaling",          0, 5, { "off", "fsr1_ultra", "fsr1_quality", "fsr1_balanced", "fsr1_performance" },
                                                     { "Off", "FSR 1.0 Ultra Quality", "FSR 1.0 Quality", "FSR 1.0 Balanced", "FSR 1.0 Performance" } },
#endif
#ifdef PS3RECOMP_FFX_FG   /* not in a normal build: PS3RECOMP_FSR_FG in CMakeLists.txt */
    { "FSR_FG",          "Frame Generation",   1, 2, { "0", "1" }, { "Off", "On (FSR)" } },
#endif
    { "PRESENT_VSYNC",   "VSync",              0, 2, { "0", "1" }, { "Off", "On" } },
    { "BACK_BUFFERS",    "Buffering",          0, 2, { "3", "2" }, { "Triple", "Double" } },
    { "UI_FPS_CAP",      "Frame Rate Limit",   0, 16, { "0", "240", "200", "180", "165", "144", "120", "100", "90", "82", "72", "60", "50", "45", "40", "30" },
                                                     { "Off", "240 FPS", "200 FPS", "180 FPS", "165 FPS", "144 FPS", "120 FPS", "100 FPS", "90 FPS", "82 FPS", "72 FPS", "60 FPS", "50 FPS", "45 FPS", "40 FPS", "30 FPS" } },   /* v209b: Auto removed; local: 72..240 added, stays a < > row (mi_slider) */
    { "LOW_LATENCY",     "Low Latency",        0, 4, { "0", "1", "2", "3" }, { "Off", "On", "On + NVIDIA Reflex", "On + Reflex Boost" } },   /* rsx_reflex.h; the last two only where the driver has Reflex (menu_open) */
    { "MEM_FULL",        "Graphics Memory",    0, 2, { "0", "1" }, { "As Needed", "Reserved" } },   /* rsx_grow.h */
    { "KBM_GLYPHS",      "Button Prompts",     0, 3, { "1", "0", "2" }, { "Automatic", "Controller", "Keyboard & Mouse" } },
    /* local: our own button icons (rsx_padicons.h, tools/make_pad_icons.py), order = PAD_KIND_* in pad_sdl3.h */
    { "PAD_ICONS",       "Controller Icons",   0, 9, { "auto", "original", "ds3", "ds4", "ds5", "x360", "xone", "xser", "swpro" },
                                                     { "Automatic", "Original (PS3)", "DualShock 3", "DualShock 4", "DualSense", "Xbox 360", "Xbox One", "Xbox Series", "Switch Pro" } },
    { "PAD_CROSS",       "Black Cross Behind Buttons", 0, 2, { "0", "1" }, { "Hidden", "Shown (original)" } },
    { "PAD_MOUSE_SPEED", "Mouse Speed",        0, 5, { "900", "650", "450", "325", "225" }, { "1 (Slow)", "2", "3", "4", "5 (Fast)" } },
    /* local: controller sticks (cellPad.c): the port's extra dead zone, the game's own dead zone per stick, camera turn acceleration */
    { "PAD_PORT_DZ",     "Extra Stick Dead Zone (port)", 0, 2, { "0", "1" }, { "Off", "On (24%)" } },
    { "PAD_DZ_RIGHT",    "Camera Stick Dead Zone", 0, 21, PCT21("0% (none)", " (original)") },
    { "PAD_DZ_LEFT",     "Move Stick Dead Zone",   0, 21, PCT21("0% (none)", " (original)") },
    { "PAD_CAM_ACCEL",   "Camera Acceleration",    0, 21, { "0", "5", "10", "15", "20", "25", "30", "35", "40", "45", "50", "55", "60", "65", "70", "75", "80", "85", "90", "95", "100" },
                                                           { "Off", "5%", "10%", "15%", "20%", "25%", "30%", "35%", "40%", "45%", "50%", "55%", "60%", "65%", "70%", "75%", "80%", "85%", "90%", "95%", "100% (original)" } },
    { "SHADOWS",         "Shadows",            0, 2, { "1", "0" }, { "On", "Off" } },
    { "SHADOW_RES",      "Shadow Quality",     0, 3, { "1024", "2048", "4096" }, { "Original", "High", "Very High" } },
    { "SHADOW_DIST",     "Shadow Distance",    0, 4, { "1", "1.5", "2", "3" }, { "Original", "1.5x", "2x", "3x" } },
    { "DIST_BLUR",       "Distance Blur",      0, 3, { "game", "nohaze", "off" }, { "Original", "No Haze", "Off" } },
    { "TEX_ANISO",       "Texture Filtering",  0, 5, { "-1", "0", "4", "8", "16" }, { "Game Default", "Bilinear", "4x Anisotropic", "8x Anisotropic", "16x Anisotropic" } },
    { "TEX_MIPS",        "Mipmaps",            0, 2, { "1", "0" }, { "On", "Off" } },
    /* the port's detail distances, so far only launcher variables */
    { "LOD_CLASS_SCALE", "Detail Distance",    0, 6, { "1", "1.25", "1.5", "2", "2.5", "3" }, { "Original", "1.25x", "1.5x (default)", "2x", "2.5x", "3x" } },
    { "BLOCK_SLOTS",     "Detailed City Blocks", 0, 4, { "8", "10", "12", "16" }, { "8 (original)", "10", "12", "16" } },
#ifdef PS3RECOMP_DLSS
    { "MAP_ICONS",       "Map Icons",          0, 2, { "1", "0" }, { "Redrawn", "Original" } },   /* rsx_padicons.h */
    { "TV_PIP",          "TV Broadcasts",      0, 2, { "1", "0" }, { "Top Right Corner", "Only on TVs (original)" } },   /* rsx_tvpip.h */
    { "HIDE_LAST",       "Skip Covered Scenery", 0, 2, { "1", "0" }, { "On", "Off (original)" } },   /* ps3_hide.h */
#endif
    { "LOD_SHADOW_ORIG", "Detail Distance in Shadows", 0, 2, { "1", "0" }, { "Original", "Same as Picture" } },
    { "CAR_PARK_SCALE",  "Parked Car Distance", 0, 4, { "1", "1.5", "2", "3" }, { "Original", "1.5x", "2x", "3x" } },
    { "ANIM_LOD",        "Crowd Animation",    0, 2, { "0", "1" }, { "Every Frame", "Every 2nd Frame" } },
    { "ADAPT_LOD",       "Dynamic Detail",     0, 2, { "0", "1" }, { "Off", "Below 60 FPS" } },
#ifdef COMIC_SKIP_TEST
    { "CUTSCENE_SKIP",   "Skip Comics",        0, 2, { "1", "0" }, { "Hold Cross", "Off" } },   /* local: cutscene_skip.cpp */
#endif
    /* local: how often the game looks for something to grab or land on while Cole is in the air (main_native.cpp) */
    { "JUMP_HZ",         "Parkour Grab Search", 0, 6, { "0", "30", "45", "60", "90", "120" }, { "Every Frame", "30 per Second", "45 per Second", "60 per Second", "90 per Second", "120 per Second" } },
    /* local: skip the startup logo movie and the autosave notice (ppu_fs.cpp, cellMsgDialog.c; read at the next start) */
    { "SKIP_INTRO",      "Skip Intro Logos and Notice", 0, 2, { "0", "1" }, { "Off", "On" } },
    /* v243K (from PR #25): game language (dialogue, subtitles, HUD); cellSysutil.c + infamous_lang.h read PS3_LANG */
    { "PS3_LANG",        "Language",           1, 12, { "english", "british", "french", "german", "italian", "spanish", "dutch", "polish", "portuguese", "russian", "korean", "chinese_t" },
                                                      { "English (US)", "English (UK)", "French", "German", "Italian", "Spanish", "Dutch", "Polish", "Portuguese", "Russian", "Korean (text)", "Chinese (text)" } },
    /* local: the Mods tab, filled by menu_init from the mods folder (rsx_picmods.h) */
#define MOD_ROW { "", "", 0, 2, { "1", "0" }, { "On", "Off" } }
#define MOD_ROW16 MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW, MOD_ROW
    MOD_ROW16, MOD_ROW16, MOD_ROW16, MOD_ROW16
};
#define MI_N ((int)(sizeof s_mi / sizeof s_mi[0]))
#define MOD_N 64                  /* PM_UNITS in rsx_picmods.h */
#define MOD_VIS 13                /* rows of the Mods tab on screen; more of them scroll */
#define MOD_0 (MI_N - MOD_N)      /* first row of the Mods tab */
int rsx_pm_count(void); const char* rsx_pm_name(int i); const char* rsx_pm_envkey(int i); void rsx_pm_set(int i, int on);
int rsx_pm_info(int i, int* total, int* found, int* other); const char* rsx_pm_above(int i, int* n);
enum { MR_RESET = MI_N, MR_RESUME = MI_N + 1, MR_QUIT = MI_N + 2, MR_N = MI_N + 3 };   /* local: + Reset to Defaults */
static int s_menu_inited, s_menu_sel, s_menu_confirm, s_menu_csel, s_restart_note;
static ULONGLONG s_menu_t_open;
static unsigned s_menu_prev;
static float s_row_y0[MR_N], s_row_y1[MR_N], s_row_x0, s_row_x1, s_hint_r[4];
static int s_hint_on, s_menu_quitonly;
static int s_wm_on; static ULONGLONG s_wm_last;   /* v238 pause watermark */
static float s_cbtn[2][4];   /* v195: confirm buttons (mouse) */
/* local: tabs (Q / E, L1 / R1, or click). Video = display and picture size, Graphics = what is drawn and how, Controls = PAD_*. */
static const char* const s_tab_name[] = { "General", "Video", "Graphics", "Controls", "Mods" };
#define TAB_N 5
enum { TAB_GENERAL, TAB_VIDEO, TAB_GRAPHICS, TAB_CONTROLS, TAB_MODS };
static int s_menu_tab;
static float s_tab_r[TAB_N][4];
static float s_trk_x0[MR_N], s_trk_x1[MR_N];   /* slider tracks of the last layout (0 = not a slider) */
static int mi_live_gfx(const char* k)   /* the graphics settings rsx_gfxset.h switches while the game runs */
{
    static const char* const g[] = { "RES_SCALE", "UPSCALER", "SHADOWS", "SHADOW_RES", "SHADOW_DIST", "DIST_BLUR", "TEX_ANISO", "TEX_MIPS", "BACK_BUFFERS" };
    for (int i = 0; i < (int)(sizeof g / sizeof g[0]); i++) if (!strcmp(k, g[i])) return 1;
    return 0;
}
int rsx_reflex_available(void); extern volatile int g_set_reflex;
static int mi_tab(int i)
{
    const char* k = s_mi[i].key;
    static const char* const video[] = { "FULLSCREEN", "RES_SCALE", "UPSCALER", "FSR_FG", "PRESENT_VSYNC", "BACK_BUFFERS", "UI_FPS_CAP", "LOW_LATENCY", "MEM_FULL" };
    if (i >= MOD_0) return *k ? TAB_MODS : -1;
    if (!strncmp(k, "PAD_", 4) || !strcmp(k, "KBM_GLYPHS")) return TAB_CONTROLS;
    for (int v = 0; v < (int)(sizeof video / sizeof video[0]); v++) if (!strcmp(k, video[v])) return TAB_VIDEO;
    if (mi_live_gfx(k) || strstr(k, "LOD") || !strcmp(k, "BLOCK_SLOTS") || !strcmp(k, "HIDE_LAST") || !strcmp(k, "MAP_ICONS") || !strcmp(k, "CAR_PARK_SCALE")) return TAB_GRAPHICS;
    return TAB_GENERAL;
}
static int tab_side(int t) { return t == TAB_VIDEO || t == TAB_GRAPHICS || t == TAB_MODS; }
static int mi_restart(int i)   /* resolution and upscaler wait for the next start while FSR frame generation runs */
{
    return s_mi[i].restart || ((!strcmp(s_mi[i].key, "RES_SCALE") || !strcmp(s_mi[i].key, "UPSCALER") || !strcmp(s_mi[i].key, "BACK_BUFFERS")) && rsx_gfxset_fixed());
}
/* a few lines under the rows of the Video and Graphics tabs, for the selected one */
static const char* mi_help(int i)
{
    static const char* const h[][2] = {
        { "RES_SCALE",       "Output size of the picture. Costs GPU time only." },
        { "UPSCALER",        "Renders smaller and rebuilds the full picture. DLAA, Native AA and DLSS / FSR also smooth edges." },
        { "PRESENT_VSYNC",   "Waits for the screen: no torn pictures, but never faster than its refresh rate." },
        { "BACK_BUFFERS",    "Double can be a little more responsive with VSync on; triple is usually smoother." },
        { "UI_FPS_CAP",      "Highest frame rate. A limit saves power and heat." },
        { "LOW_LATENCY",     "Starts each frame as late as possible, so the picture follows the controller sooner. Helps most without a frame rate limit when the GPU is the bottleneck." },
        { "MEM_FULL",        "As Needed takes memory when a scene needs it; the first time in a heavy place that can stutter for a moment. Reserved takes enough for the heaviest places at once and keeps it." },
        { "FSR_FG",          "AMD frame generation: one made-up frame between two real ones." },
        { "SHADOWS",         "Off puts everything in full light. Only for comparing or very weak GPUs." },
        { "SHADOW_RES",      "Finer shadows: thin things like power lines keep theirs. Costs GPU time." },
        { "SHADOW_DIST",     "Sharper shadows reach further out. The nearer ones get coarser by the same factor, so raise Shadow Quality too. Costs CPU time." },
        { "DIST_BLUR",       "No Haze keeps the far blur but not the glow it puts around nearer things. Off shows the distance sharp, objects popping in too." },
        { "TEX_ANISO",       "Sharper ground and walls seen at a flat angle." },
        { "TEX_MIPS",        "Off = distant surfaces shimmer. Only for comparing." },
        { "LOD_CLASS_SCALE", "How far away things keep their full detail, within the city blocks loaded in detail (see Detailed City Blocks). Costs CPU time." },
        { "BLOCK_SLOTS",     "How many city blocks around you are loaded in full. The others are blurry stand-ins. Best with Detail Distance 2x or more. Costs CPU time, most of all high up." },
        { "MAP_ICONS",       "The symbols on the map and minimap. Redrawn: sharper above 720p, the same look. At 720p the game's own are always used." },
        { "TV_PIP",          "Story broadcasts (news and TV Jacker) play in the top right corner with normal sound while they run on a TV nearby. Ads and cartoons stay on the TVs." },
        { "HIDE_LAST",       "Scenery that stands fully behind buildings is not drawn. Saves CPU time." },
        { "LOD_SHADOW_ORIG", "Same as Picture: shadows are cast by the detailed models as far out as you see them. Costs CPU time." },
        { "CAR_PARK_SCALE",  "How far away parked cars appear and vanish." },
        { "ANIM_LOD",        "Every 2nd Frame: simple characters move at half the frame rate. Saves CPU time." },
        { "KBM_GLYPHS",      "Which buttons the game's prompts show. Automatic follows what you used last." },
        { "PAD_ICONS",       "The look of the controller buttons. Automatic follows the controller in use. Drawn for this version, not official icons. Button mods (Mods tab) are prioritized." },
        { "PAD_CROSS",       "The faint black cross behind the four buttons while you play. Always shown with the Original (PS3) icons." },
        { "JUMP_HZ",         "How often the game looks for something to grab or land on while Cole is in the air. Fewer searches save CPU time in jumps. The PS3 did it about 30 times a second." },
        { "ADAPT_LOD",       "Brings the detail distance down towards the original while the game runs below 60 FPS." },
    };
    if (s_menu_tab == TAB_MODS && (i < MOD_0 || i >= MI_N))
        return *s_mi[MOD_0].key ? "" : "No picture mods found. Put a mod's folder into the mods folder of your inFamous install and start the game again.";
    if (i < 0 || i >= MI_N) return "";
    if (i >= MOD_0) {
        static char t[320]; int n = 0, f = 0, o = 0, c = 0;
        if (!rsx_pm_info(i - MOD_0, &n, &f, &o)) return "Looking for the pictures this mod replaces ...";
        n -= o;   /* for files this version of the game does not have */
        const char* up = rsx_pm_above(i - MOD_0, &c);
        if (up) snprintf(t, sizeof t, "%s hidden by \"%s\", which is higher in the list and also on.", f == 1 ? "Its picture is" : c >= f ? "All its pictures are" : "Some of its pictures are", up);
        else if (f >= n) snprintf(t, sizeof t, "Replaces %d picture%s. With two mods for the same picture the upper one counts.", f, f == 1 ? "" : "s");
        else snprintf(t, sizeof t, "Replaces %d of the mod's %d pictures; the others were not recognised.", f, n);
        return t;
    }
    for (int k = 0; k < (int)(sizeof h / sizeof h[0]); k++) if (!strcmp(s_mi[i].key, h[k][0])) return h[k][1];
    return "";
}
/* the text of the row's value: Automatic also says which controller it found; a button mod that is on is named, because it counts first */
static const char* mi_shown(int i)
{
    const MItem* m = &s_mi[i]; static char t[64]; const char* a;
    if (strcmp(m->key, "PAD_ICONS")) return m->name[m->cur];
    if (rsx_pi_mod()) { snprintf(t, sizeof t, "%s (mod in use)", m->name[m->cur]); return t; }
    if (m->cur != 0 || !(a = rsx_pi_auto())) return m->name[m->cur];
    snprintf(t, sizeof t, "Automatic (%s)", a); return t;
}
static int mi_slider(int i) { return i < MI_N && s_mi[i].n >= 11 && strcmp(s_mi[i].key, "UI_FPS_CAP"); }
/* the rows of the current tab: its settings, then Reset to Defaults, Back and Quit Game */
static int menu_rows(int* out)
{
    int n = 0;
    for (int i = 0; i < MI_N; i++) if (mi_tab(i) == s_menu_tab) out[n++] = i;
    out[n++] = MR_RESET; out[n++] = MR_RESUME; out[n++] = MR_QUIT;
    return n;
}
static void menu_set_tab(int t)
{
    s_menu_tab = (t + TAB_N) % TAB_N;
    int rows[MR_N]; menu_rows(rows); s_menu_sel = rows[0];
}
static int mi_match(const MItem* m, const char* v)
{
    if (!v || !*v) return -1;
    for (int i = 0; i < m->n; i++) {
        if (!strcmp(m->val[i], v)) return i;
        if ((strstr(m->key, "_SCALE") || !strcmp(m->key, "SHADOW_DIST")) && fabs(atof(m->val[i]) - atof(v)) < 0.01) return i;
    }
    return -1;
}
static void menu_apply(int i, HWND hwnd)
{
    const MItem* m = &s_mi[i]; const char* v = m->val[m->cur];
    if (!*m->key) return;
    _putenv_s(m->key, v);
    if (i >= MOD_0) { rsx_pm_set(i - MOD_0, atoi(v)); return; }
    if (!strcmp(m->key, "FULLSCREEN")) {
        /* local: never for the hidden bench window (PS3_WINDOW_HIDDEN): F11 shows the window */
        const char* hid = getenv("PS3_WINDOW_HIDDEN");
        if (hwnd && !(hid && *hid && *hid != '0') && (atoi(v) != 0) != (g_win_fullscreen != 0)) PostMessageA(hwnd, WM_KEYDOWN, VK_F11, 0);
    }
    else if (!strcmp(m->key, "PRESENT_VSYNC")) g_set_vsync = atoi(v);
    else if (!strcmp(m->key, "UI_FPS_CAP")) g_ui_fps_cap = atoi(v);
    else if (!strcmp(m->key, "LOW_LATENCY")) g_set_reflex = atoi(v) > 0 ? atoi(v) + 3 : 0;   /* 4 ours, 5 + Reflex, 6 + boost */
    else if (!strcmp(m->key, "CUTSCENE_SKIP")) g_ui_comic_skip = atoi(v);
    else if (!strcmp(m->key, "KBM_GLYPHS")) g_ui_kbm_glyphs = atoi(v);
    else if (!strcmp(m->key, "PAD_ICONS")) g_ui_pad_icons = m->cur;
    else if (!strcmp(m->key, "PAD_CROSS")) g_ui_pad_cross = atoi(v);
    else if (!strcmp(m->key, "MAP_ICONS")) g_ui_map_icons = atoi(v);
    else if (!strcmp(m->key, "TV_PIP")) g_ui_tv_pip = atoi(v);
    else if (!strcmp(m->key, "PAD_MOUSE_SPEED")) g_ui_mouse_speed = atoi(v);
    else if (!strcmp(m->key, "PAD_PORT_DZ")) g_ui_pad_port_dz = atoi(v);
    else if (!strcmp(m->key, "PAD_DZ_RIGHT")) g_ui_pad_dz_r = atoi(v);
    else if (!strcmp(m->key, "PAD_DZ_LEFT")) g_ui_pad_dz_l = atoi(v);
    else if (!strcmp(m->key, "PAD_CAM_ACCEL")) g_ui_pad_cam_accel = atoi(v);
    else if (!strcmp(m->key, "LOD_CLASS_SCALE")) { g_set_lod_class = (float)atof(v); rsx_grow_settings(); }
    else if (!strcmp(m->key, "BLOCK_SLOTS")) { extern int blocks_set(int n); blocks_set(atoi(v)); rsx_grow_settings(); }   /* infamous-recomp/main_blocks.h */
    else if (!strcmp(m->key, "MEM_FULL")) rsx_grow_settings();
#ifdef PS3RECOMP_DLSS
    else if (!strcmp(m->key, "HIDE_LAST")) { extern void ps3_hide_set(int on); ps3_hide_set(atoi(v)); }
#endif
    else if (!strcmp(m->key, "LOD_SHADOW_ORIG")) g_set_lod_shadow = atoi(v);
    else if (!strcmp(m->key, "CAR_PARK_SCALE")) g_set_car_park = (float)atof(v);
    else if (!strcmp(m->key, "ANIM_LOD")) g_set_anim_lod = atoi(v);
    else if (!strcmp(m->key, "JUMP_HZ")) g_set_jump_hz = atoi(v);
    else if (!strcmp(m->key, "ADAPT_LOD")) g_set_adapt_lod = atoi(v);
    else if (mi_live_gfx(m->key)) { rsx_gfxset(m->key, v, 0); if (!strcmp(m->key, "SHADOW_DIST")) rsx_grow_settings(); }
}
static unsigned char s_mi_own[MI_N];   /* set to something the list does not have: shown as the default, left alone until changed */
static const char* settings_path(void) { const char* e = getenv("SETTINGS_FILE"); return e && *e ? e : "settings.ini"; }   /* SETTINGS_FILE: benches */
static void menu_save(void)
{
    FILE* f = fopen(settings_path(), "w");
    if (!f) { fprintf(stderr, "[settings] could not write settings.ini\n"); return; }
    fprintf(f, "; inFamous recomp settings (written by the in-game Settings menu, pause menu > Settings). Loaded at startup; overrides the launcher.\n");
    for (int i = 0; i < MI_N; i++) { if (!*s_mi[i].key) continue;
        const char* own = s_mi_own[i] ? getenv(s_mi[i].key) : NULL;
        fprintf(f, "%s=%s\n", s_mi[i].key, own && *own ? own : s_mi[i].val[s_mi[i].cur]); }
    fclose(f);
    fprintf(stderr, "[settings] saved settings.ini\n");
}
static int mi_default(int i)   /* the built-in default's index */
{
    const char* k = s_mi[i].key;
    if (!strcmp(k, "PAD_MOUSE_SPEED")) return 2;
    if (!strcmp(k, "FULLSCREEN")) return 1;   /* local: fullscreen by default */
    if (!strcmp(k, "PAD_DZ_RIGHT") || !strcmp(k, "PAD_DZ_LEFT")) return 7;   /* 35 %, the game's own */
    if (!strcmp(k, "LOD_CLASS_SCALE")) return 2;   /* 1.5x, as the launcher sets it */
    return 0;
}
static void menu_init(HWND hwnd)
{
    s_menu_inited = 1;
    for (int i = 0, n = rsx_pm_count(); i < n && i < MOD_N; i++) { s_mi[MOD_0 + i].key = rsx_pm_envkey(i); s_mi[MOD_0 + i].label = rsx_pm_name(i); }
    for (int i = 0; i < MI_N; i++) {
        MItem* m = &s_mi[i];
        if (!*m->key) continue;
        const char* const ev = getenv(m->key);
        int k = mi_match(m, ev);
        s_mi_own[i] = k < 0 && ((ev && *ev) || mi_live_gfx(m->key) || mi_tab(i) == TAB_GRAPHICS);   /* also: not set at all -- the graphics start as they are */
        if (k < 0) k = mi_default(i);   /* not set: show the built-in default */
        m->cur = m->saved = k;
    }
    /* live settings from settings.ini take effect now (restart ones were read at startup) */
    { FILE* f = fopen(settings_path(), "r");
      if (f) { fclose(f);
          for (int i = 0; i < MI_N; i++) if (!s_mi[i].restart && !(s_mi_own[i] && (mi_live_gfx(s_mi[i].key) || mi_tab(i) == TAB_GRAPHICS))) menu_apply(i, hwnd); }
      else for (int i = 0; i < MI_N; i++) if (!strcmp(s_mi[i].key, "FULLSCREEN")) menu_apply(i, hwnd); }   /* local: the default applies too */
}
/* The panel's place: 0 = centre (over a darkened picture), 1 = left, the picture beside it untouched. Graphics settings are
 * chosen by eye, so their tab slides to the left; opened with F12 during play the whole menu stays there. */
static float s_side = 0.0f; static int s_side_all = 0; static ULONGLONG s_side_ms;
volatile char g_menu_cmd[96]; volatile int g_menu_cmd_req = 0;   /* MEMCMD "menu open|close|tab <n>|<KEY>=<value>" (cellPad.c): benches */
static void side_tick(void)
{
    const ULONGLONG now = GetTickCount64(); const float to = s_side_all || tab_side(s_menu_tab) ? 1.0f : 0.0f;
    const float dt = now - s_side_ms > 200 ? 0.016f : (float)(now - s_side_ms) / 1000.0f; s_side_ms = now;
    s_side += (to - s_side) * (1.0f - expf(-dt / 0.07f));
    if (fabsf(to - s_side) < 0.003f) s_side = to;
}
static void menu_open(void)
{
    if (!rsx_reflex_available()) for (int i = 0; i < MI_N; i++) if (!strcmp(s_mi[i].key, "LOW_LATENCY")) { s_mi[i].n = 2; if (s_mi[i].cur > 1) s_mi[i].cur = 1; }
    s_menu_open = 1; g_uiov_menu_open = 1; menu_set_tab(s_menu_tab); s_menu_confirm = 0; s_menu_t_open = GetTickCount64();
    s_menu_prev = 0xFFFFFFFFu;
    fprintf(stderr, "[settings] menu open\n");
}
static void menu_close(void)
{
    s_menu_open = 0; g_uiov_menu_open = 0; s_menu_close_ms = GetTickCount64(); s_menu_need_clear = 1; s_menu_quitonly = 0; s_side_all = 0;
    int dirty = 0; for (int i = 0; i < MI_N; i++) if (s_mi[i].cur != s_mi[i].saved) dirty = 1;
    if (dirty) { menu_save(); for (int i = 0; i < MI_N; i++) s_mi[i].saved = s_mi[i].cur; }
    fprintf(stderr, "[settings] menu closed\n");
}
static void menu_change(int i, int d, HWND hwnd);
/* local: Reset to Defaults -- the current tab's settings go back to their built-in defaults */
static void menu_reset_tab(HWND hwnd)
{
    for (int i = 0; i < MI_N; i++) if (mi_tab(i) == s_menu_tab) {
        const int k = mi_default(i);
        if (s_mi[i].cur != k) menu_change(i, k - s_mi[i].cur, hwnd);
    }
    fprintf(stderr, "[settings] %s tab reset to defaults\n", s_tab_name[s_menu_tab]);
}
static void menu_change(int i, int d, HWND hwnd)
{
    MItem* m = &s_mi[i];
    const int was = m->cur;
    if (mi_slider(i)) { m->cur += d; if (m->cur < 0) m->cur = 0; if (m->cur >= m->n) m->cur = m->n - 1; }   /* local: sliders stop at the ends */
    else m->cur = (m->cur + d + m->n) % m->n;
    if (m->cur == was) return;
    s_mi_own[i] = 0;
    menu_apply(i, hwnd);
    if (mi_restart(i)) s_restart_note = 1;
    fprintf(stderr, "[settings] %s = %s%s\n", m->key, m->val[m->cur], mi_restart(i) ? " (after restart)" : "");
}
/* virtual-px mouse position; 0 if the cursor is not over the game window */
static int mouse_virt(HWND hwnd, unsigned bbw, unsigned bbh, float* vx, float* vy)
{
    POINT pt; RECT rc;
    if (!hwnd || GetForegroundWindow() != hwnd || !GetCursorPos(&pt) || !ScreenToClient(hwnd, &pt) || !GetClientRect(hwnd, &rc) || rc.bottom <= 0) return 0;
    if (pt.x < 0 || pt.y < 0 || pt.x >= rc.right || pt.y >= rc.bottom) return 0;
    *vx = pt.x * (UIOV_VW_H / (float)rc.bottom) * ((float)rc.bottom / rc.right) * ((float)bbw / bbh);
    *vy = pt.y * (UIOV_VW_H / (float)rc.bottom);
    return 1;
}
/* returns 1 when the menu (or the hint) wants to draw this frame */
static int menu_tick(HWND hwnd, unsigned bbw, unsigned bbh)
{
    ULONGLONG now = GetTickCount64();
    if (!s_menu_inited) menu_init(hwnd);
    const int fg = hwnd && GetForegroundWindow() == hwnd;
    static int f10_was, sel_was, lb_was, rb_was;
    const int f10 = fg && (GetAsyncKeyState(VK_F12) & 0x8000);   /* local: F12 opens and closes it during play; otherwise from the pause menu (g_uiov_request). F10 = trainer page */
    if (g_menu_cmd_req) {   /* benches */
        char c[96]; memcpy(c, (const char*)g_menu_cmd, sizeof c); c[95] = 0; g_menu_cmd_req = 0;
        if (!strcmp(c, "open")) { if (!s_menu_open && !D.active) { s_side_all = 1; s_side = 1.0f; s_menu_tab = TAB_GRAPHICS; menu_open(); } }
        else if (!strcmp(c, "pause")) g_uiov_request = 1;
        else if (!strcmp(c, "rec")) { extern volatile int g_rec_req; g_rec_req = 1; }
        else if (!strcmp(c, "close")) { if (s_menu_open) menu_close(); }
        else if (!strncmp(c, "tab ", 4)) menu_set_tab(atoi(c + 4));
        else if (!strncmp(c, "fps ", 4)) { extern volatile int g_uiov_show_fps; g_uiov_show_fps = atoi(c + 4) % 3; }
        else if (strchr(c, '=')) { char* v = strchr(c, '='); *v++ = 0;
            for (int i = 0; i < MI_N; i++) if (!strcmp(s_mi[i].key, c)) { const int k = mi_match(&s_mi[i], v);
                if (k >= 0) { s_menu_sel = i; if (k != s_mi[i].cur) menu_change(i, k - s_mi[i].cur, hwnd); } } }
        fprintf(stderr, "[settings] bench: %s\n", c);
    }
    const int paused = g_uiov_paused_fn ? g_uiov_paused_fn() : 0;
    if (!s_menu_open) {
        int open = f10 && !f10_was && !s_tr_open;
        /* v195: the pause menu's own "Settings" / "Quit Game" entries (native, stubs.cpp) ask for us */
        const int req = g_uiov_request;
        if (req) { g_uiov_request = 0; if (!D.active) open = req; }
        /* v195: the old "F10 / Back" hint is gone (UI_PAUSE_HINT=1 brings it back) */
        static int hint_env = -1;
        if (hint_env < 0) { const char* e = getenv("UI_PAUSE_HINT"); hint_env = e && *e == '1'; }
        s_hint_on = hint_env && paused && !D.active;
        /* v238 pause-screen watermark, only on the real pause menu. "paused" (world clock stopped) is also true
         * in cutscenes, so it is shown only if the pause menu was built shortly before or during this pause. */
        { static int was_paused; static ULONGLONG t_pause;
          if (paused && !was_paused) t_pause = now;
          was_paused = paused;
          const ULONGLONG built = g_pause_menu_built_ms;
          s_wm_on = paused && built && built + 2000 >= t_pause && !D.active && !g_fs_cutscene_open; }
        if (s_hint_on) {
            unsigned in = read_input(hwnd);   /* only polled while paused (XInput on empty slots is slow) */
            if ((in & IN_SELECT) && !sel_was) open = 1;
            sel_was = (in & IN_SELECT) != 0;
            const int lb = fg && (GetAsyncKeyState(VK_LBUTTON) & 0x8000);
            float vx, vy;
            if (lb && !lb_was && mouse_virt(hwnd, bbw, bbh, &vx, &vy) &&
                vx >= s_hint_r[0] && vx <= s_hint_r[2] && vy >= s_hint_r[1] && vy <= s_hint_r[3]) open = 1;
            lb_was = lb;
        } else sel_was = 0;
        f10_was = f10;
        if (open && !D.active) {
            if (f10) { s_side_all = 1; s_side = 1.0f; if (!tab_side(s_menu_tab)) s_menu_tab = TAB_GRAPHICS; } else s_side = 0.0f;
            menu_open();
            if (open == 2) { s_menu_quitonly = 1; s_menu_confirm = 1; s_menu_csel = 1; }
        }
        else return s_hint_on || s_wm_on;
    }
    /* ---- menu input ---- */
    unsigned in = read_input(hwnd);
    if (s_menu_prev == 0xFFFFFFFFu) s_menu_prev = in;   /* keys held at open are ignored */
    unsigned dn = in & ~s_menu_prev; s_menu_prev = in;
    if (f10 && !f10_was) { f10_was = f10; menu_close(); return 0; }
    f10_was = f10;
    if (now - s_menu_t_open < 150) dn = 0;
    if (s_menu_confirm) {
        if (dn & (IN_LEFT | IN_RIGHT | IN_UP | IN_DOWN | IN_TAB)) s_menu_csel ^= 1;
        if (dn & IN_BACK) { s_menu_confirm = 0; if (s_menu_quitonly) { menu_close(); return 0; } }
        { /* v195: mouse on the confirm buttons: hover selects, click activates */
          static int clb_was; float vx, vy;
          const int lb = fg && (GetAsyncKeyState(VK_LBUTTON) & 0x8000);
          if (mouse_virt(hwnd, bbw, bbh, &vx, &vy))
              for (int i = 0; i < 2; i++)
                  if (vx >= s_cbtn[i][0] && vx <= s_cbtn[i][2] && vy >= s_cbtn[i][1] && vy <= s_cbtn[i][3]) {
                      s_menu_csel = i; if (lb && !clb_was) dn |= IN_OK; }
          clb_was = lb; }
        if (dn & IN_OK) {
            if (s_menu_csel == 0) {   /* Quit: the v189c window-close path ends the process */
                fprintf(stderr, "[settings] Quit Game\n");
                menu_close();
                if (hwnd) PostMessageA(hwnd, WM_CLOSE, 0, 0);
                return 0;
            }
            s_menu_confirm = 0;
            if (s_menu_quitonly) { menu_close(); return 0; }
        }
    } else {
        if (dn & IN_TABL) menu_set_tab(s_menu_tab - 1);
        if (dn & IN_TABR) menu_set_tab(s_menu_tab + 1);
        { int rows[MR_N]; const int nr = menu_rows(rows); int at = 0;
          for (int k = 0; k < nr; k++) if (rows[k] == s_menu_sel) at = k;
          if (dn & IN_UP)   at = (at + nr - 1) % nr;
          if (dn & IN_DOWN) at = (at + 1) % nr;
          s_menu_sel = rows[at]; }
        {   /* local: holding left / right on a slider repeats (after 350 ms, every 50 ms) */
            static ULONGLONG rep_t; static unsigned rep_k;
            if (dn & (IN_LEFT | IN_RIGHT)) { rep_k = dn & (IN_LEFT | IN_RIGHT); rep_t = now + 350; }
            else if (rep_k && (in & rep_k) && mi_slider(s_menu_sel) && now >= rep_t) { dn |= rep_k; rep_t = now + 50; }
            if (!(in & rep_k)) rep_k = 0;
        }
        if (s_menu_sel < MI_N) {
            if (dn & IN_LEFT)  menu_change(s_menu_sel, -1, hwnd);
            if (dn & IN_RIGHT) menu_change(s_menu_sel, +1, hwnd);
            if ((dn & IN_OK) && !mi_slider(s_menu_sel)) menu_change(s_menu_sel, +1, hwnd);
        } else if (dn & IN_OK) {
            if (s_menu_sel == MR_RESET) menu_reset_tab(hwnd);
            if (s_menu_sel == MR_RESUME) { menu_close(); return 0; }
            if (s_menu_sel == MR_QUIT) { s_menu_confirm = 1; s_menu_csel = 1; }
        }
        if (dn & (IN_BACK | IN_SELECT)) { menu_close(); return 0; }
    }
    /* mouse: hover selects, left click = next value / activate, right click = previous value */
    { float vx, vy; static POINT s_last;
      const int lb = fg && (GetAsyncKeyState(VK_LBUTTON) & 0x8000), rb = fg && (GetAsyncKeyState(VK_RBUTTON) & 0x8000);
      static int s_drag = -1;   /* local: the slider being dragged */
      if (!lb) s_drag = -1;
      if (!s_menu_confirm && mouse_virt(hwnd, bbw, bbh, &vx, &vy)) {   /* local: tabs */
          if (lb && !lb_was) for (int t = 0; t < TAB_N; t++)
              if (vx >= s_tab_r[t][0] && vx <= s_tab_r[t][2] && vy >= s_tab_r[t][1] && vy <= s_tab_r[t][3]) { if (t != s_menu_tab) menu_set_tab(t); lb_was = lb; rb_was = rb; return 1; }
          if (s_drag >= 0 && s_trk_x1[s_drag] > s_trk_x0[s_drag]) {
              MItem* m = &s_mi[s_drag]; float f = (vx - s_trk_x0[s_drag]) / (s_trk_x1[s_drag] - s_trk_x0[s_drag]);
              if (f < 0) f = 0; if (f > 1) f = 1;
              const int k = (int)(f * (m->n - 1) + 0.5f);
              if (k != m->cur) menu_change(s_drag, k - m->cur, hwnd);
          }
      }
      if (!s_menu_confirm && mouse_virt(hwnd, bbw, bbh, &vx, &vy) && vx >= s_row_x0 && vx <= s_row_x1) {
          POINT pt; GetCursorPos(&pt);
          for (int r = 0; r < MR_N; r++) if (vy >= s_row_y0[r] && vy <= s_row_y1[r]) {
              if (pt.x != s_last.x || pt.y != s_last.y) s_menu_sel = r;
              if (lb && !lb_was && mi_slider(r) && vx >= s_trk_x0[r] - 16.0f && vx <= s_trk_x1[r] + 16.0f) {   /* local: grab the slider */
                  s_drag = r; MItem* m = &s_mi[r]; float f = (vx - s_trk_x0[r]) / (s_trk_x1[r] - s_trk_x0[r]);
                  if (f < 0) f = 0; if (f > 1) f = 1;
                  const int k = (int)(f * (m->n - 1) + 0.5f);
                  if (k != m->cur) menu_change(r, k - m->cur, hwnd);
              }
              else if (lb && !lb_was) { if (r < MI_N) menu_change(r, +1, hwnd);
                                   else if (r == MR_RESET) menu_reset_tab(hwnd);
                                   else if (r == MR_RESUME) { s_last = pt; lb_was = lb; menu_close(); return 0; }
                                   else { s_menu_confirm = 1; s_menu_csel = 1; } }
              if (rb && !rb_was && r < MI_N) menu_change(r, -1, hwnd);
          }
          s_last = pt;
      } else if (s_menu_confirm && lb && !lb_was) { s_menu_csel ^= 0; }
      lb_was = lb; rb_was = rb; }
    return 1;
}
/* v238 PAUSE WATERMARK: faint centred title in the pause screen's empty top black bar (the game draws nothing there).
 * UI_WATERMARK=<text> overrides it, UI_WATERMARK=0 turns it off; UI_WATERMARK_ALPHA (default 0.22). Fades in 0.3 s. */
static void build_watermark(void)
{
    static const char* txt = NULL; static float a_max = 0.22f;
    if (!txt) { const char* e = getenv("UI_WATERMARK"); txt = (e && *e) ? e : "Infamous Reborn";
                if (!strcmp(txt, "0")) txt = "";
                e = getenv("UI_WATERMARK_ALPHA"); if (e && *e) a_max = (float)atof(e);
                if (a_max < 0.0f) a_max = 0.0f; if (a_max > 1.0f) a_max = 1.0f; }
    if (!*txt) return;
    static ULONGLONG t_on = 0; const ULONGLONG now = GetTickCount64();
    if (!t_on || now - s_wm_last > 200) t_on = now;   /* new pause -> restart the fade */
    s_wm_last = now;
    float k = (float)(now - t_on) / 300.0f; if (k > 1.0f) k = 1.0f;
    const float sz = 34.0f, w = text_width(txt, (int)strlen(txt), sz);
    float c[4]; rgba(c, 1.0f, 1.0f, 1.0f, a_max * k);
    text_draw(txt, (int)strlen(txt), (s_vw - w) * 0.5f, 42.0f - sz * 0.62f, sz, c);   /* bar = top ~80 of 720 */
}
static void build_hint(void)
{
    const char* t = "Back   Settings & Quit";
    float sz = 22.0f, w = text_width(t, (int)strlen(t), sz), x1 = s_vw - 40.0f, x0 = x1 - w - 32.0f, y0 = 30.0f, y1 = y0 + 40.0f;   /* top-right: the game's pause screen keeps that black bar empty */
    float c0[4], c1[4], wt[4];
    rgba(c0, 0, 0, 0, 0.55f); rect(x0, y0, x1, y1, c0, c0, 0);
    rgba(c1, 0.36f, 0.72f, 1.0f, 0.9f); rect(x0, y1 - 2, x1, y1, c1, c1, 0);
    rgba(wt, 0.95f, 0.95f, 0.95f, 1.0f);
    text_draw(t, (int)strlen(t), x0 + 16.0f, y0 + 20.0f - sz * 0.62f, sz, wt);
    s_hint_r[0] = x0; s_hint_r[1] = y0; s_hint_r[2] = x1; s_hint_r[3] = y1;
}
/* text broken into lines no wider than w; returns the height used */
static float text_wrap(const char* t, float x, float y, float w, float sz, const float col[4])
{
    const float y0 = y;
    while (*t) {
        int n = 0, ok = 0;
        while (t[n]) { while (t[n] && t[n] != ' ') n++; if (ok && text_width(t, n, sz) > w) break; ok = n; while (t[n] == ' ') n++; }
        text_draw(t, ok, x, y, sz, col); y += sz * 1.25f;
        t += ok; while (*t == ' ') t++;
    }
    return y - y0;
}
static float mix(float a, float b, float t) { return a + (b - a) * t; }
static void build_menu(void)
{
    static const float BLUE[3] = { 0.36f, 0.72f, 1.0f };
    /* v243K: rows shrink when the list grows (720-unit virtual height): 40 units / 26 pt up to 11 rows */
    /* local: no 30-unit floor any more (17 rows with the stick settings): rows end above the footer lines */
    /* local: tabs -- only the current tab's rows; 40-unit rows, smaller only when a tab would run into the footer */
    int rows[MR_N]; int nrow = menu_rows(rows);
    static int s_mod_top; int mod_up = 0, mod_dn = 0;   /* Mods tab: the part of a long list that is on screen */
    if (s_menu_tab == TAB_MODS && nrow - 3 > MOD_VIS) {
        const int n = nrow - 3; int at = n - 1; for (int k = 0; k < n; k++) if (rows[k] == s_menu_sel) at = k;
        if (at <= s_mod_top) s_mod_top = at - 1;                                   /* one row more than the selected one stays in sight */
        if (at >= s_mod_top + MOD_VIS - 1) s_mod_top = at - MOD_VIS + 2;
        if (s_mod_top > n - MOD_VIS) s_mod_top = n - MOD_VIS; if (s_mod_top < 0) s_mod_top = 0;
        mod_up = s_mod_top; mod_dn = n - MOD_VIS - s_mod_top;
        memmove(rows, rows + s_mod_top, MOD_VIS * sizeof rows[0]); memmove(rows + MOD_VIS, rows + n, 3 * sizeof rows[0]); nrow = MOD_VIS + 3;
    }
    side_tick();
    const float sd = s_side, sl = sd * sd * (3.0f - 2.0f * sd);   /* 0 centre .. 1 left */
    const float half = mix(400.0f, 246.0f, sl), px0 = mix(0.0f, 14.0f, sl), px1 = mix(s_vw, 14.0f + 2.0f * 270.0f, sl);
    const float top = mix(92.0f, 40.0f, sl), bot = mix(UIOV_VW_H - 70.0f, UIOV_VW_H - 26.0f, sl), fade = 30.0f;
    const float rows_h = mix(398.0f, 440.0f, sl), rmax = mix(40.0f, 32.0f, sl);
    const float rh = (nrow + 0.4f) * rmax <= rows_h ? rmax : rows_h / (nrow + 0.4f);
    const float cx = (px0 + px1) * 0.5f, lsz = rh * mix(0.65f, 0.60f, sl);
    float c0[4], c1[4], wt[4], gr[4], bl[4];
    if (s_menu_quitonly) {   /* v195: "Quit Game" from the pause menu: only the confirmation */
        rgba(wt, 0.97f, 0.97f, 0.97f, 1); rgba(gr, 0.60f, 0.60f, 0.60f, 1); rgba(bl, BLUE[0], BLUE[1], BLUE[2], 1);
        goto confirm;
    }
    if (sl < 1.0f) { rgba(c0, 0, 0, 0, 0.55f * (1.0f - sl)); rect(0, 0, s_vw, UIOV_VW_H, c0, c0, 0); }
    rgba(c0, 0, 0, 0, 0); rgba(c1, 0, 0, 0, 0.86f);
    rect(px0, top - fade, px1, top, c0, c1, 0); rect(px0, top, px1, bot, c1, c1, 0); rect(px0, bot, px1, bot + mix(fade, 20.0f, sl), c1, c0, 0);
    const float lh = mix(520.0f, 262.0f, sl), lx0 = cx - lh, lx1 = cx + lh, ys[2] = { top, bot - 2.0f };
    for (int i = 0; i < 2; i++) {
        rgba(c0, BLUE[0], BLUE[1], BLUE[2], 0); rgba(c1, BLUE[0], BLUE[1], BLUE[2], 0.95f);
        rect(lx0, ys[i], cx, ys[i] + 2, c0, c1, 1); rect(cx, ys[i], lx1, ys[i] + 2, c1, c0, 1);
    }
    rgba(wt, 0.97f, 0.97f, 0.97f, 1); rgba(gr, mix(0.60f, 0.72f, sl), mix(0.60f, 0.72f, sl), mix(0.60f, 0.72f, sl), 1); rgba(bl, BLUE[0], BLUE[1], BLUE[2], 1);
    const char* title = "SETTINGS"; const float hsz0 = mix(38.0f, 26.0f, sl);
    text_draw(title, 8, cx - text_width(title, 8, hsz0) * 0.5f, top + 10.0f, hsz0, wt);
    {   /* local: tab bar */
        const float tsz = mix(24.0f, 19.0f, sl), gap = mix(52.0f, 26.0f, sl), ty = top + mix(62.0f, 48.0f, sl), hx = mix(40.0f, 20.0f, sl);
        float tw = 0; for (int t = 0; t < TAB_N; t++) tw += text_width(s_tab_name[t], (int)strlen(s_tab_name[t]), tsz) + (t ? gap : 0);
        float tx = cx - tw * 0.5f;
        const char* hl = "Q / L1", * hr = "E / R1"; const float hsz = mix(17.0f, 13.0f, sl);
        text_draw(hl, 6, tx - hx - text_width(hl, 6, hsz), ty + 4.0f, hsz, gr);
        for (int t = 0; t < TAB_N; t++) {
            const float w = text_width(s_tab_name[t], (int)strlen(s_tab_name[t]), tsz);
            text_draw(s_tab_name[t], (int)strlen(s_tab_name[t]), tx, ty, tsz, t == s_menu_tab ? wt : gr);
            if (t == s_menu_tab) rect(tx - 6.0f, ty + tsz + 6.0f, tx + w + 6.0f, ty + tsz + 9.0f, bl, bl, 0);
            s_tab_r[t][0] = tx - gap * 0.25f; s_tab_r[t][1] = ty - 8.0f; s_tab_r[t][2] = tx + w + gap * 0.25f; s_tab_r[t][3] = ty + tsz + 12.0f;
            tx += w + gap;
        }
        text_draw(hr, 6, tx - gap + hx, ty + 4.0f, hsz, gr);
    }
    const float x0 = cx - half, x1 = cx + half, ov = mix(20.0f, 12.0f, sl);
    s_row_x0 = x0 - ov; s_row_x1 = x1 + ov;
    for (int r = 0; r < MR_N; r++) { s_row_y0[r] = s_row_y1[r] = -1.0f; s_trk_x0[r] = s_trk_x1[r] = 0.0f; }
    float y = top + mix(116.0f, 92.0f, sl);
    for (int ri = 0; ri < nrow; ri++) {
        const int r = rows[ri];
        if (r == MR_RESET) y += rh * 0.4f;
        if (r == MR_RESET && (mod_up || mod_dn)) {
            char t[64]; if (mod_up && mod_dn) snprintf(t, sizeof t, "%d more above, %d below", mod_up, mod_dn); else snprintf(t, sizeof t, "%d more %s", mod_up + mod_dn, mod_dn ? "below" : "above");
            text_draw(t, (int)strlen(t), x1 - text_width(t, (int)strlen(t), lsz * 0.8f), y, lsz * 0.8f, gr); }
        const int on = (r == s_menu_sel) && !s_menu_confirm;
        s_row_y0[r] = y - 4.0f; s_row_y1[r] = y + rh - 4.0f;
        if (on) { rgba(c0, BLUE[0], BLUE[1], BLUE[2], 0.0f); rgba(c1, BLUE[0], BLUE[1], BLUE[2], 0.22f);
                  rect(x0 - ov, y - 4.0f, cx, y + rh - 6.0f, c0, c1, 1); rect(cx, y - 4.0f, x1 + ov, y + rh - 6.0f, c1, c0, 1);
                  rect(x0 - ov, y + rh - 6.0f, x1 + ov, y + rh - 4.0f, bl, bl, 0); }
        const float* col = on ? wt : gr;
        if (r < MI_N) {
            const MItem* m = &s_mi[r]; const char* const vn = mi_shown(r);
            int ll = (int)strlen(m->label);
            if (r >= MOD_0 && text_width(m->label, ll, lsz) > x1 - x0 - lsz * 4.5f) {   /* a mod's name can be any length */
                while (ll > 1 && text_width(m->label, ll, lsz) > x1 - x0 - lsz * 5.5f) ll--;
                text_draw("...", 3, x0 + text_width(m->label, ll, lsz), y, lsz, col); }
            text_draw(m->label, ll, x0, y, lsz, col);
            int upto = 0; const int mb = !mi_restart(r) && (s_menu_tab == TAB_VIDEO || s_menu_tab == TAB_GRAPHICS) ? rsx_mem_of(m->key, m->val[m->cur], &upto) : 0;   /* about how much graphics memory this setting takes */
            if (mb > 0) { char mt[24]; float g2[4]; rgba(g2, 0.50f, 0.56f, 0.62f, 1); if (mb < 1000) snprintf(mt, sizeof mt, "%s%d MB", upto ? "up to " : "", mb); else snprintf(mt, sizeof mt, "%.1f GB", mb / 1024.0);
                          text_draw(mt, (int)strlen(mt), x0 + text_width(m->label, ll, lsz) + 10.0f, y + rh * 0.15f, lsz * 0.7f, g2); }
            if (mi_restart(r)) { const char* rs = "(restart)"; float lw = text_width(m->label, (int)strlen(m->label), lsz);
                              float g2[4]; rgba(g2, 0.45f, 0.45f, 0.45f, 1); text_draw(rs, 9, x0 + lw + 12.0f, y + rh * 0.15f, lsz * 0.7f, g2); }   /* v243K: scales with the row */
            if (mi_slider(r)) {   /* local: slider -- track, fill, knob, value on the right */
                const float tx0 = cx - 0.075f * half, tx1 = cx + 0.425f * half, tyc = y + lsz * 0.55f, f = (float)m->cur / (float)(m->n - 1), kx = tx0 + (tx1 - tx0) * f;
                float tr[4]; rgba(tr, 1, 1, 1, on ? 0.30f : 0.18f);
                rect(tx0, tyc - 2.0f, tx1, tyc + 2.0f, tr, tr, 0);
                float fl[4]; rgba(fl, BLUE[0], BLUE[1], BLUE[2], on ? 1.0f : 0.6f);
                rect(tx0, tyc - 2.0f, kx, tyc + 2.0f, fl, fl, 0);
                rect(kx - 5.0f, tyc - lsz * 0.42f, kx + 5.0f, tyc + lsz * 0.42f, on ? wt : gr, on ? wt : gr, 0);
                s_trk_x0[r] = tx0; s_trk_x1[r] = tx1;
                const char* nm = m->name[m->cur];
                text_draw(nm, (int)strlen(nm), x1 - text_width(nm, (int)strlen(nm), lsz), y, lsz, on ? wt : gr);
            } else {
            char v[96]; snprintf(v, sizeof v, "%s   %s   %s", on ? "<" : " ", s_mi_own[r] && getenv(m->key) && *getenv(m->key) ? getenv(m->key) : vn, on ? ">" : " ");
            text_draw(v, (int)strlen(v), x1 - text_width(v, (int)strlen(v), lsz), y, lsz, on ? wt : gr);
            }
        } else {
            const char* t = r == MR_RESET ? "Reset to Defaults" : r == MR_RESUME ? "Back" : "Quit Game";
            text_draw(t, (int)strlen(t), x0, y, lsz, col);
        }
        y += rh;
    }
    const float fsz = mix(19.0f, 14.5f, sl);
    const char* foot = s_menu_confirm ? "" : sl > 0.5f ? "Left/Right change    Q/E or L1/R1 tabs    F12, Esc or B close" : "Up/Down select    Left/Right, click or drag change    Q/E or L1/R1 tabs    Esc / B close";
    if (*foot) text_draw(foot, (int)strlen(foot), cx - text_width(foot, (int)strlen(foot), fsz) * 0.5f, bot - mix(34.0f, 26.0f, sl), fsz, gr);
    int tab_rs = 0; for (int i = 0; i < MI_N; i++) if (mi_tab(i) == s_menu_tab && mi_restart(i)) tab_rs = 1;   /* local: tabs */
    const int note = s_restart_note && tab_rs;
    if (note) { const char* n = "Settings marked (restart) apply the next time the game starts.";
        float y2[4]; rgba(y2, 1.0f, 0.82f, 0.35f, 1); text_draw(n, (int)strlen(n), cx - text_width(n, (int)strlen(n), fsz) * 0.5f, bot - mix(62.0f, 48.0f, sl), fsz, y2); }
    if (sl > 0.5f && !s_menu_confirm && !(note && s_menu_sel < MI_N && mi_restart(s_menu_sel))) {   /* what the selected setting does */
        const char* t = mi_help(s_menu_sel); float hc[4]; rgba(hc, 0.85f, 0.88f, 0.92f, (sl - 0.5f) * 2.0f);
        float ht = y + 10.0f;
        if (s_menu_tab == TAB_VIDEO || s_menu_tab == TAB_GRAPHICS) { char ml[128]; rsx_mem_line(ml, sizeof ml); text_draw(ml, (int)strlen(ml), x0, ht, 14.0f, gr); ht += 24.0f; }
        if (*t) text_wrap(t, x0, ht, x1 - x0, 15.5f, hc);
    }
confirm:
    if (s_menu_confirm) {
        const float qx = s_vw * 0.5f, lx0 = qx - 520.0f, lx1 = qx + 520.0f;
        rgba(c0, 0, 0, 0, 0.6f); rect(0, 0, s_vw, UIOV_VW_H, c0, c0, 0);
        const float by0 = UIOV_VW_H * 0.5f - 80.0f, by1 = UIOV_VW_H * 0.5f + 80.0f;
        rgba(c1, 0.02f, 0.02f, 0.03f, 0.95f); rect(0, by0, s_vw, by1, c1, c1, 0);
        rect(lx0, by0, lx1, by0 + 2, bl, bl, 0); rect(lx0, by1 - 2, lx1, by1, bl, bl, 0);
        const char* q = "Quit the game? Unsaved progress will be lost.";
        text_draw(q, (int)strlen(q), qx - text_width(q, (int)strlen(q), 28.0f) * 0.5f, by0 + 26.0f, 28.0f, wt);
        const char* yn[2] = { "Quit", "Cancel" };
        for (int i = 0; i < 2; i++) {
            float bx = qx + (i ? 60.0f : -60.0f - text_width(yn[0], 4, 28.0f));
            const float* cc = (i == s_menu_csel) ? wt : gr;
            text_draw(yn[i], (int)strlen(yn[i]), bx, by1 - 62.0f, 28.0f, cc);
            s_cbtn[i][0] = bx - 16; s_cbtn[i][1] = by1 - 70.0f; s_cbtn[i][2] = bx + text_width(yn[i], (int)strlen(yn[i]), 28.0f) + 16; s_cbtn[i][3] = by1 - 18.0f;
            if (i == s_menu_csel) rect(bx - 10, by1 - 26.0f, bx + text_width(yn[i], (int)strlen(yn[i]), 28.0f) + 10, by1 - 24.0f, bl, bl, 0);
        }
    }
}
/* ---------------- F10 trainer page (rsx_ui_trainer.h) ----------------
 * The title supplies the rows (g_uiov_trainer); this draws them in a left-side panel so the game stays visible, owns
 * the pad while open (uiov_pad_gate) and turns input into change() calls.  While closed it draws the title's short
 * "active cheats" line (hud) at the top centre, except on the pause screen. */
#define TR_MAX_ROWS 64
static int s_tr_sel = -1, s_tr_scroll;
static unsigned s_tr_prev, s_tr_rep_key;
static ULONGLONG s_tr_t_open, s_tr_rep_t;
static float s_tr_y0[TR_MAX_ROWS], s_tr_y1[TR_MAX_ROWS], s_tr_x0, s_tr_x1;   /* last layout, for the mouse */
static int s_tr_hud_on; static char s_tr_hud[128];
static int tr_row(const uiov_trainer_api* t, int i, uiov_trainer_row* r)
{
    memset(r, 0, sizeof *r);
    return t->row(i, r);
}
static int tr_selectable(const uiov_trainer_api* t, int i)
{
    uiov_trainer_row r;
    return tr_row(t, i, &r) && r.kind != UIOV_TR_HEADER;
}
static void tr_move(const uiov_trainer_api* t, int n, int d)
{
    if (n <= 0) { s_tr_sel = -1; return; }
    int i = s_tr_sel < 0 ? (d > 0 ? -1 : 0) : s_tr_sel;
    for (int k = 0; k < n; k++) { i = (i + d + n) % n; if (tr_selectable(t, i)) { s_tr_sel = i; return; } }
    s_tr_sel = -1;
}
static void tr_open(void)
{
    s_tr_open = 1; g_uiov_menu_open = 1; s_tr_t_open = GetTickCount64(); s_tr_prev = 0xFFFFFFFFu; s_tr_rep_key = 0;
    fprintf(stderr, "[trainer] open\n");
}
static void tr_close(void)
{
    s_tr_open = 0; g_uiov_menu_open = 0; s_tr_close_ms = GetTickCount64(); s_tr_need_clear = 1;
    fprintf(stderr, "[trainer] closed\n");
}
/* returns 1 when the page (or the active-cheat line) wants to draw this frame */
static int tr_tick(HWND hwnd, unsigned bbw, unsigned bbh)
{
    const uiov_trainer_api* t = g_uiov_trainer;
    static int f10_was, lb_was, rb_was;
    if (!t) { s_tr_hud_on = 0; if (s_tr_open) tr_close(); return 0; }
    const int fg = hwnd && GetForegroundWindow() == hwnd;
    const int f10 = fg && (GetAsyncKeyState(VK_F10) & 0x8000);
    const int press = f10 && !f10_was;
    f10_was = f10;
    if (!s_tr_open) {
        if (press && !D.active && !s_menu_open) tr_open();
        else { s_tr_hud_on = t->hud ? t->hud(s_tr_hud, sizeof s_tr_hud) : 0; return s_tr_hud_on; }
    } else if (press) { tr_close(); return 0; }
    s_tr_hud_on = 0;
    int n = t->count ? t->count() : 0; if (n > TR_MAX_ROWS) n = TR_MAX_ROWS;
    if (s_tr_sel < 0 || s_tr_sel >= n || !tr_selectable(t, s_tr_sel)) { s_tr_sel = -1; tr_move(t, n, +1); }
    /* keys / pad */
    const ULONGLONG now = GetTickCount64();
    unsigned in = read_input(hwnd);
    if (s_tr_prev == 0xFFFFFFFFu) s_tr_prev = in;   /* keys held at open are ignored */
    unsigned dn = in & ~s_tr_prev; s_tr_prev = in;
    if (now - s_tr_t_open < 150) dn = 0;
    { const unsigned dirs = in & (IN_UP | IN_DOWN | IN_LEFT | IN_RIGHT);   /* held direction auto-repeat */
      if (dn & dirs) { s_tr_rep_key = dn & dirs; s_tr_rep_t = now + 350; }
      else if (dirs & s_tr_rep_key) { if (now >= s_tr_rep_t) { dn |= dirs & s_tr_rep_key; s_tr_rep_t = now + 80; } }
      else s_tr_rep_key = 0; }
    if (dn & IN_UP)   tr_move(t, n, -1);
    if (dn & IN_DOWN) tr_move(t, n, +1);
    if (s_tr_sel >= 0) {
        uiov_trainer_row r;
        if (tr_row(t, s_tr_sel, &r)) {
            if (r.kind == UIOV_TR_CHOICE) {
                if (dn & IN_LEFT) t->change(s_tr_sel, -1);
                if (dn & (IN_RIGHT | IN_OK)) t->change(s_tr_sel, +1);
            } else if (r.kind == UIOV_TR_ACTION && (dn & IN_OK)) t->change(s_tr_sel, 0);
        }
    }
    if (dn & (IN_BACK | IN_SELECT)) { tr_close(); return 0; }
    /* mouse: hover selects, left click = next value / run, right click = previous value */
    { float vx, vy; static POINT s_last;
      const int lb = fg && (GetAsyncKeyState(VK_LBUTTON) & 0x8000), rb = fg && (GetAsyncKeyState(VK_RBUTTON) & 0x8000);
      if (mouse_virt(hwnd, bbw, bbh, &vx, &vy) && vx >= s_tr_x0 && vx <= s_tr_x1) {
          POINT pt; GetCursorPos(&pt);
          for (int i = 0; i < n; i++) {
              if (!(s_tr_y1[i] > s_tr_y0[i] && vy >= s_tr_y0[i] && vy <= s_tr_y1[i])) continue;
              uiov_trainer_row r;
              if (!tr_row(t, i, &r) || r.kind == UIOV_TR_HEADER) continue;
              if (pt.x != s_last.x || pt.y != s_last.y) s_tr_sel = i;
              if (lb && !lb_was) { if (r.kind == UIOV_TR_CHOICE) t->change(i, +1); else if (r.kind == UIOV_TR_ACTION) t->change(i, 0); }
              if (rb && !rb_was && r.kind == UIOV_TR_CHOICE) t->change(i, -1);
          }
          s_last = pt;
      }
      lb_was = lb; rb_was = rb; }
    return 1;
}
static void build_trainer(void)
{
    const uiov_trainer_api* t = g_uiov_trainer;
    if (!t) return;
    static const float BLUE[3] = { 0.36f, 0.72f, 1.0f };
    float c0[4], c1[4], wt[4], gr[4], dim[4], bl[4], grn[4];
    rgba(wt, 0.97f, 0.97f, 0.97f, 1); rgba(gr, 0.62f, 0.62f, 0.62f, 1); rgba(dim, 0.40f, 0.40f, 0.40f, 1);
    rgba(bl, BLUE[0], BLUE[1], BLUE[2], 1); rgba(grn, 0.55f, 1.0f, 0.55f, 1);
    const float px0 = 32.0f, px1 = px0 + 600.0f, top = 36.0f, bot = UIOV_VW_H - 36.0f;
    rgba(c0, 0, 0, 0, 0.84f); rgba(c1, 0, 0, 0, 0.0f);
    rect(px0, top, px1, bot, c0, c0, 0);
    rect(px1, top, px1 + 48.0f, bot, c0, c1, 1);
    rect(px0, top, px1, top + 2, bl, bl, 0);
    rect(px0, bot - 2, px1, bot, bl, bl, 0);
    const float x0 = px0 + 30.0f, x1 = px1 - 30.0f;
    const char* title = t->title ? t->title : "TRAINER";
    text_draw(title, (int)strlen(title), x0, top + 16.0f, 34.0f, wt);
    float y = top + 62.0f;
    { char st[128]; if (t->status && t->status(st, sizeof st)) text_draw(st, (int)strlen(st), x0, y, 19.0f, bl); }
    y += 36.0f;
    const float rh = 31.0f, lsz = 21.0f, list_bot = bot - 44.0f;
    s_tr_x0 = px0; s_tr_x1 = px1;
    int n = t->count ? t->count() : 0; if (n > TR_MAX_ROWS) n = TR_MAX_ROWS;
    int vis = (int)((list_bot - y) / rh); if (vis < 1) vis = 1;
    if (s_tr_sel >= 0) {
        if (s_tr_sel < s_tr_scroll) s_tr_scroll = s_tr_sel;
        if (s_tr_sel >= s_tr_scroll + vis) s_tr_scroll = s_tr_sel - vis + 1;
        if (s_tr_scroll > 0 && s_tr_sel == s_tr_scroll) {   /* keep a section title above the selection visible */
            uiov_trainer_row h; if (tr_row(t, s_tr_scroll - 1, &h) && h.kind == UIOV_TR_HEADER) s_tr_scroll--; }
    }
    if (s_tr_scroll > n - vis) s_tr_scroll = n - vis > 0 ? n - vis : 0;
    for (int i = 0; i < TR_MAX_ROWS; i++) s_tr_y0[i] = s_tr_y1[i] = 0.0f;
    if (s_tr_scroll > 0) text_draw("...", 3, x1 - text_width("...", 3, lsz), y - 26.0f, lsz, gr);
    for (int i = s_tr_scroll; i < n && i < s_tr_scroll + vis; i++, y += rh) {
        uiov_trainer_row r;
        if (!tr_row(t, i, &r)) continue;
        if (r.kind == UIOV_TR_HEADER) {
            text_draw(r.label, (int)strlen(r.label), x0, y + 8.0f, 17.0f, bl);
            rgba(c0, BLUE[0], BLUE[1], BLUE[2], 0.30f); rect(x0, y + rh - 5.0f, x1, y + rh - 4.0f, c0, c0, 0);
            continue;
        }
        const int on = i == s_tr_sel, locked = r.kind == UIOV_TR_LOCKED;
        s_tr_y0[i] = y - 4.0f; s_tr_y1[i] = y + rh - 4.0f;
        if (on) {
            rgba(c0, BLUE[0], BLUE[1], BLUE[2], 0.0f); rgba(c1, BLUE[0], BLUE[1], BLUE[2], 0.26f);
            rect(x0 - 16.0f, y - 4.0f, x1 + 16.0f, y + rh - 6.0f, c1, c0, 1);
            rect(x0 - 16.0f, y - 4.0f, x0 - 12.0f, y + rh - 6.0f, bl, bl, 0);
        }
        text_draw(r.label, (int)strlen(r.label), x0, y, lsz, locked ? dim : on ? wt : gr);
        char v[96];
        if (r.kind == UIOV_TR_CHOICE) snprintf(v, sizeof v, "%s  %s  %s", on ? "<" : " ", r.value, on ? ">" : " ");
        else snprintf(v, sizeof v, "%s", r.value);
        if (*v) {
            const float vsz = locked ? lsz * 0.78f : lsz;
            const float* vc = locked ? dim : (r.kind == UIOV_TR_CHOICE && r.on) ? grn : on ? wt : gr;
            text_draw(v, (int)strlen(v), x1 - text_width(v, (int)strlen(v), vsz), y + (lsz - vsz) * 0.5f, vsz, vc);
        }
    }
    if (s_tr_scroll + vis < n) text_draw("...", 3, x1 - text_width("...", 3, lsz), y - 8.0f, lsz, gr);
    const char* foot = "Up/Down select   Left/Right change   Enter run   F10/Esc close";
    text_draw(foot, (int)strlen(foot), x0, bot - 32.0f, 15.0f, gr);
}
static void tr_hud_build(void)
{
    if (!s_tr_hud_on || !s_tr_hud[0]) return;
    const int len = (int)strlen(s_tr_hud);
    const float sz = 17.0f, w = text_width(s_tr_hud, len, sz), x0 = (s_vw - w) * 0.5f - 12.0f, y0 = 6.0f;
    float bg[4], fg[4];
    rgba(bg, 0, 0, 0, 0.45f); rgba(fg, 0.55f, 1.0f, 0.55f, 0.92f);
    rect(x0, y0, x0 + w + 24.0f, y0 + 28.0f, bg, bg, 0);
    text_draw(s_tr_hud, len, x0 + 12.0f, y0 + 14.0f - sz * 0.62f, sz, fg);
}
/* local: comic skip. Black comes up in 350 ms, stays until the movie file is closed (at least 300, at most 5000 ms), then goes. */
#include "rsx_tvpip.h"
static float s_skip_black, s_skip_hint;
static int skip_tick(void)
{
#ifdef COMIC_SKIP_TEST
    static int init; if (!init) { init = 1; const char* e = getenv("CUTSCENE_SKIP"); if (e && *e) g_ui_comic_skip = atoi(e); }
#endif
    const ULONGLONG now = GetTickCount64(), dt = now - g_skip_t;
    static ULONGLONG t_in;
    float a = 0.0f;
    if (g_skip_state == 1) { a = dt < 350 ? dt / 350.0f : 1.0f; if (now - g_skip_seen > 2000) { g_skip_t = now; g_skip_state = 2; } t_in = 0; }
    else if (g_skip_state == 2) {
        a = 1.0f;
        if (!t_in && dt > 300 && (!g_fs_cutscene_open || dt > 5000)) t_in = now;
        if (t_in) { a = 1.0f - (now - t_in) / 500.0f; if (a <= 0.0f) { a = 0.0f; t_in = 0; g_skip_state = 0; } }
    } else t_in = 0;
    s_skip_black = a;
    g_audio_fade = 1.0f - a;
    /* the hint: for 4 s from the start of a comic and after every button press */
    float h = 0.0f;
    if (g_ui_comic_skip && !g_skip_state && now - g_skip_seen < 250) {
        const ULONGLONG t = now - g_skip_hint_t;
        h = g_skip_hold > 0.0f ? 1.0f : t < 4000 ? 1.0f : t < 4400 ? 1.0f - (t - 4000) / 400.0f : 0.0f;
    }
    s_skip_hint = h;
    return a > 0.0f || h > 0.0f;
}
static void skip_build(void)
{
    if (s_skip_hint > 0.0f) {
        const char *t0 = "Hold", *t1 = "to skip";
        const float sz = 22.0f, isz = 26.0f, a = s_skip_hint, w0 = text_width(t0, 4, sz), w1 = text_width(t1, 7, sz);
        const float w = w0 + w1 + isz + 48.0f, x0 = s_vw - 40.0f - w, y0 = UIOV_VW_H - 84.0f, y1 = y0 + 42.0f;
        float bg[4], fg[4], bl[4];
        rgba(bg, 0, 0, 0, 0.60f * a); rgba(fg, 0.95f, 0.95f, 0.95f, a); rgba(bl, 0.36f, 0.72f, 1.0f, a);
        rect(x0, y0, x0 + w, y1, bg, bg, 0);
        if (g_skip_hold > 0.0f) rect(x0, y1 - 4.0f, x0 + w * g_skip_hold, y1, bl, bl, 0);
        const float ty = y0 + 20.0f - sz * 0.62f;
        text_draw(t0, 4, x0 + 16.0f, ty, sz, fg);
        icon_draw(0xF083u, x0 + 24.0f + w0, y0 + 8.0f, isz, a);
        text_draw(t1, 7, x0 + 32.0f + w0 + isz, ty, sz, fg);
    }
    if (s_skip_black > 0.0f) { float c[4]; rgba(c, 0, 0, 0, s_skip_black); rect(0, 0, s_vw, UIOV_VW_H, c, c, 0); }
}
static void uiov_draw_list(ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv, unsigned bbw, unsigned bbh);
/* v212 F1 FPS counter: frames this overlay was drawn for (= presented guest frames), averaged over 0.5 s, top-left.
 * F1 again: the detailed one -- frame time, 1 % and 0.1 % lows of the last minute, a graph of the last frames, GPU time
 * (rsx_perfhud.h), processor use, video memory, sizes, and what holds the frame rate back. F1 once more: off. */
volatile int g_uiov_show_fps = 0;
#define HF_N 16384                       /* a minute at 270 FPS */
static float s_hf[HF_N]; static unsigned s_hf_i = 0, s_hf_n = 0;   /* frame times in ms, newest at s_hf_i - 1 */
static float s_hf_low1 = 0, s_hf_low01 = 0, s_hf_cpu = 0;
static int hf_cmp(const void* a, const void* b) { const float x = *(const float*)a, y = *(const float*)b; return x < y ? 1 : x > y ? -1 : 0; }
/* lows: the mean of the slowest 1 % (0.1 %) of the frames of the last 60 seconds, as a frame rate */
static void hf_lows(void)
{
    static float t[HF_N]; unsigned n = 0; double ms = 0;
    while (n < s_hf_n && ms < 60000.0) { t[n] = s_hf[(s_hf_i - 1u - n) & (HF_N - 1)]; ms += t[n++]; }
    s_hf_low1 = s_hf_low01 = 0;
    if (n < 100) return;
    /* only the slowest hundredth has to be in order: keep it at the front, everything faster goes behind it */
    const unsigned k1 = (n + 99) / 100, k01 = (n + 999) / 1000; unsigned lo = 0, hi = n - 1;
    while (lo < hi) {
        const float pv = t[(lo + hi) / 2]; unsigned i = lo, j = hi;
        for (;;) { while (t[i] > pv) i++; while (t[j] < pv) j--; if (i >= j) break; const float q = t[i]; t[i++] = t[j]; t[j--] = q; }
        if (k1 - 1 <= j) hi = j; else lo = j + 1;
    }
    qsort(t, k1, sizeof t[0], hf_cmp);
    double s = 0; for (unsigned i = 0; i < k1; i++) { s += t[i]; if (i + 1 == k01) s_hf_low01 = (float)(1000.0 * k01 / s); }
    s_hf_low1 = (float)(1000.0 * k1 / s);
}
static void hf_cpu(void)   /* processor use of the whole PC, as the Task Manager counts it */
{
    static ULONGLONG i0, a0; FILETIME i, k, u;
    if (!GetSystemTimes(&i, &k, &u)) return;
    const ULONGLONG in = ((ULONGLONG)i.dwHighDateTime << 32) | i.dwLowDateTime,
                    al = (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime);
    if (a0 && al > a0) s_hf_cpu = (float)(100.0 * (1.0 - (double)(in - i0) / (double)(al - a0)));
    i0 = in; a0 = al;
}
static void hf_frame(float ms)
{
    static int was = 0;
    if (g_uiov_show_fps != 2) { was = 0; return; }
    if (!was) { was = 1; s_hf_i = s_hf_n = 0; s_hf_low1 = s_hf_low01 = 0; hf_cpu(); return; }   /* starts counting when it is opened */
    if (ms > 1000.0f) return;   /* loading, window moved */
    s_hf[s_hf_i & (HF_N - 1)] = ms; s_hf_i++; if (s_hf_n < HF_N) s_hf_n++;
}
/* rsx_pace.h: a picture goes to the screen, at this time in ms. Timed there and not while the overlay is drawn, which happens at a
 * different moment of every frame: the graph then showed differences the screen never had. */
void uiov_frame_shown(double ms) { static double last = 0; if (last > 0) hf_frame((float)(ms - last)); last = ms; }
static double s_fps_val = 0.0;
static void fps_log(double v)   /* PS3_TELEM: how steady the shown number is, every 10 s */
{
    static int on = -1; if (on < 0) { const char* e = getenv("PS3_TELEM"); on = e && *e == '1'; }
    static double lo = 1e9, hi = 0, sum = 0; static int k = 0;
    if (!on) return;
    if (v < lo) lo = v; if (v > hi) hi = v; sum += v;
    if (++k < 20) return;
    fprintf(stderr, "[FPSSHOWN] 10 s of the counter: %.1f to %.1f, mean %.1f%c", lo, hi, sum / k, 10); lo = 1e9; hi = sum = 0; k = 0;
}
static void fps_tick(void)
{
    static LARGE_INTEGER f, t0; static unsigned n = 0;
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    if (!f.QuadPart) { QueryPerformanceFrequency(&f); t0 = t; }
    n++;
    const double dt = (double)(t.QuadPart - t0.QuadPart) / (double)f.QuadPart;
    if (dt >= 0.5) { s_fps_val = n / dt; n = 0; t0 = t; fps_log(s_fps_val); if (g_uiov_show_fps == 2) { hf_lows(); hf_cpu(); } }
}
/* local (2026-12-20) REC key (F7, rsx_d3d12_backend.c WndProc): records the same profile as "Profile inFamous.cmd" -- the
 * frame/job timeline (ps3_ftrace.h) and the main thread's call chains every 1 ms (ppu_loader.cpp) -- into
 * _bench\runs\cap\prof-<date>-<time>.*, until F7 again or 8 minutes. Off: nothing runs; one test per frame here. */
#include "ps3emu/ps3_ftrace.h"
volatile int g_rec_req = 0;
extern int ps3_prof_live_start(const char* path, const char* pc_path);
extern void ps3_prof_live_stop(void);
static int s_rec = 0;   /* 0 off, 1 recording, 2 saving, 3 "saved" message */
static ULONGLONG s_rec_t0 = 0, s_rec_until = 0;
static char s_rec_name[64];
static void rec_tick(void)
{
    if (!g_rec_req && !s_rec) return;
    const ULONGLONG now = GetTickCount64();
    const int req = g_rec_req; g_rec_req = 0;
    if (req && s_rec == 0) {
        CreateDirectoryA("_bench", NULL); CreateDirectoryA("_bench\\runs", NULL); CreateDirectoryA("_bench\\runs\\cap", NULL);
        SYSTEMTIME st; GetLocalTime(&st);
        snprintf(s_rec_name, sizeof s_rec_name, "prof-%04u%02u%02u-%02u%02u%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        char rel[128], base[1024], path[1100];
        snprintf(rel, sizeof rel, "_bench\\runs\\cap\\%s", s_rec_name);
        if (!GetFullPathNameA(rel, sizeof base, base, NULL)) snprintf(base, sizeof base, "%s", rel);
        snprintf(path, sizeof path, "%s.info.txt", base);
        FILE* f = fopen(path, "w");
        if (f) { char exe[1024]; exe[0] = 0; GetModuleFileNameA(NULL, exe, sizeof exe);
            fprintf(f, "REC key profile\nexe %s\nstarted %02u:%02u:%02u\n", exe, st.wHour, st.wMinute, st.wSecond); fclose(f); }
        snprintf(path, sizeof path, "%s.ftrace.txt", base);
        if (!ps3_ft_live_start(path, 480.0, 32u << 20)) { fprintf(stderr, "[REC] could not start the trace%c", 10); return; }
        snprintf(path, sizeof path, "%s.chain.bin", base);
        { char pc[1100]; snprintf(pc, sizeof pc, "%s.pc.bin", base); ps3_prof_live_start(path, pc); }
        { extern void (*g_zone_dump)(void); if (g_zone_dump) g_zone_dump(); }   /* streaming state at the press (zone_load.cpp) */
        s_rec = 1; s_rec_t0 = now;
        return;
    }
    if (s_rec == 1 && (req || ps3_ft_live_state() != 1)) {   /* F7 again, or 8 minutes / buffer full */
        ps3_prof_live_stop();
        ps3_ft_dump_bg();
        s_rec = 2;
        fprintf(stderr, "[REC] stopped after %.0f s%c", (now - s_rec_t0) / 1000.0, 10);
        return;
    }
    if (s_rec == 2 && ps3_ft_live_state() == 0) { s_rec = 3; s_rec_until = now + 6000; return; }
    if (s_rec == 3 && (now > s_rec_until || req)) s_rec = 0;
}
#define HP_W 268.0f   /* the detailed counter's panel */
#define HP_H 172.0f
static void rec_build(void)
{
    if (!s_rec) return;
    char t[64];
    if (s_rec == 1) { const unsigned sec = (unsigned)((GetTickCount64() - s_rec_t0) / 1000);
        snprintf(t, sizeof t, "REC %u:%02u   F7 = stop", sec / 60, sec % 60); }
    else if (s_rec == 2) snprintf(t, sizeof t, "Saving profile...");
    else snprintf(t, sizeof t, "Profile saved");
    const float sz = 22.0f, w = text_width(t, (int)strlen(t), sz), y = g_uiov_show_fps == 2 ? 16.0f + HP_H + 8.0f : g_uiov_show_fps ? 64.0f : 16.0f;
    const float x = s_menu_open && s_side > 0.0f ? s_vw - 16.0f - w - 24.0f : 16.0f;   /* beside the menu, like the counter */
    float bg[4], fg[4];
    rgba(bg, 0, 0, 0, 0.55f); rect(x, y, x + w + 24.0f, y + 36.0f, bg, bg, 0);
    if (s_rec == 1) rgba(fg, 1.0f, 0.42f, 0.38f, 1); else rgba(fg, 0.55f, 1.0f, 0.55f, 1);
    text_draw(t, (int)strlen(t), x + 12.0f, y + 18.0f - sz * 0.62f, sz, fg);
}
static void fps_col(float fg[4])
{
    if (s_fps_val >= 58.0) rgba(fg, 0.55f, 1.0f, 0.55f, 1); else if (s_fps_val >= 45.0) rgba(fg, 1.0f, 0.9f, 0.4f, 1); else rgba(fg, 1.0f, 0.5f, 0.45f, 1);
}
static void hud_text(float x, float y, float sz, const float col[4], int right, const char* fmt, ...)
{
    char t[96]; va_list a; va_start(a, fmt); vsnprintf(t, sizeof t, fmt, a); va_end(a);
    const int n = (int)strlen(t); text_draw(t, n, right ? x - text_width(t, n, sz) : x, y, sz, col);
}
static void hud_detail(void)
{
    extern volatile float g_hud_gpu_ms; extern volatile unsigned g_hud_vram_mb, g_hud_vram_max, g_hud_size[4];   /* rsx_perfhud.h */
    const float x0 = s_menu_open && s_side > 0.0f ? s_vw - 16.0f - HP_W : 16.0f, y0 = 16.0f, x1 = x0 + HP_W, l = x0 + 12.0f, r = x1 - 12.0f;
    float bg[4], fg[4], wt[4], gr[4], c[4];
    rgba(bg, 0, 0, 0, 0.62f); rect(x0, y0, x1, y0 + HP_H, bg, bg, 0);
    rgba(wt, 0.97f, 0.97f, 0.97f, 1); rgba(gr, 0.70f, 0.73f, 0.77f, 1); fps_col(fg);
    const float ms = s_fps_val > 0.0 ? (float)(1000.0 / s_fps_val) : 0.0f;
    hud_text(l, y0 + 6.0f, 25.0f, fg, 0, "%.0f FPS", s_fps_val);
    hud_text(r, y0 + 11.0f, 18.0f, wt, 1, "%.1f ms", ms);
    hud_text(l, y0 + 40.0f, 15.0f, gr, 0, "1%% low"); hud_text(x0 + HP_W * 0.47f, y0 + 40.0f, 15.0f, wt, 1, s_hf_low1 > 0 ? "%.0f" : "-", s_hf_low1);
    hud_text(x0 + HP_W * 0.55f, y0 + 40.0f, 15.0f, gr, 0, "0.1%% low"); hud_text(r, y0 + 40.0f, 15.0f, wt, 1, s_hf_low01 > 0 ? "%.0f" : "-", s_hf_low01);
    {   /* the last 244 frames as a line, newest on the right; higher = longer */
        const float gy0 = y0 + 62.0f, gy1 = gy0 + 48.0f, gh = gy1 - gy0; const int n = (int)(r - l) + 1; static LPt p[512];
        double sum = 0; int m = 0;
        for (int i = 0; i < n && i < 512 && i < (int)s_hf_n; i++) { const float f = s_hf[(s_hf_i - 1u - (unsigned)i) & (HF_N - 1)]; sum += f; m++; }
        /* a fixed scale, the one MSI Afterburner uses: zoomed in to the frame times of the moment, jumps of 1 ms looked like stutter */
        const float mean = m ? (float)(sum / m) : 0, top = 50.0f;
        rgba(c, 1, 1, 1, 0.05f); rect(l, gy0, r, gy1, c, c, 0);
        rgba(c, 1, 1, 1, 0.09f); for (int i = 0; i <= 5; i++) { const float y = gy0 + gh * 0.20f * (float)i; rect(l, y - 0.35f, r, y + 0.35f, c, c, 0); }
        if (fabsf(mean - 16.667f) > 3.0f) { const float y = gy1 - gh * 16.667f / top; rgba(c, 1, 1, 1, 0.28f); rect(l, y - 0.35f, r, y + 0.35f, c, c, 0); hud_text(l + 2.0f, y - 12.5f, 11.0f, gr, 0, "60 FPS"); }
        for (int i = 0; i < m; i++) {
            const float f = s_hf[(s_hf_i - 1u - (unsigned)i) & (HF_N - 1)], h = f >= top ? gh : gh * f / top, a = i > n - 45 ? 0.15f + 0.85f * (float)(n - 1 - i) / 44.0f : 1.0f;
            p[i].x = r - (float)i; p[i].y = gy1 - h;
            if (f > mean * 2.5f && f > 12.0f) rgba(p[i].c, 1.0f, 0.42f, 0.38f, a); else if (f > mean * 1.5f && f > 8.0f) rgba(p[i].c, 1.0f, 0.80f, 0.35f, a); else rgba(p[i].c, 0.45f, 0.80f, 1.0f, a);
        }
        if (m > 1) line_strip(p, m, 1.1f);
        hud_text(r - 2.0f, gy0 + 0.5f, 11.0f, gr, 1, "%.0f ms", top);
    }
    const float gpu = g_hud_gpu_ms;
    if (gpu > 0) hud_text(l, y0 + 115.0f, 15.0f, wt, 0, "GPU %.1f ms", gpu); else hud_text(l, y0 + 115.0f, 15.0f, gr, 0, "GPU -");
    hud_text(r, y0 + 115.0f, 15.0f, wt, 1, "CPU %.0f%%", s_hf_cpu);
    if (g_hud_vram_max) hud_text(l, y0 + 133.0f, 15.0f, gr, 0, "VRAM %.1f / %.1f GB", g_hud_vram_mb / 1024.0f, g_hud_vram_max / 1024.0f);
    if (g_hud_size[0] != g_hud_size[2]) hud_text(r, y0 + 134.5f, 13.0f, gr, 1, "%up to %up", g_hud_size[1], g_hud_size[3]);
    else if (g_hud_size[1]) hud_text(r, y0 + 134.5f, 13.0f, gr, 1, "%up", g_hud_size[1]);
    /* what a frame waits for: the GPU when its own work fills the frame, else the limit or the screen when one is reached */
    /* steady: the share of the frame the GPU works, averaged over ~0.6 s; another answer must hold for a second, and has to be clear of the border */
    static float share = 0; static int is = 0, nx = 0; static ULONGLONG at = 0, since = 0; const ULONGLONG tn = GetTickCount64();
    if (gpu > 0 && ms > 0) {
        const float s = gpu / ms > 1.2f ? 1.2f : gpu / ms, dt = (float)(tn - at); if (!at || dt > 2000.0f) share = s; else share += (s - share) * (dt / (dt + 600.0f)); at = tn;
        const float up = is == 2 ? 0.90f : 0.95f, lo = is == 0 ? 0.87f : 0.82f; const int k = share >= up ? 2 : share >= lo ? 1 : 0;   /* 0 CPU, 1 both, 2 GPU */
        if (k == is) nx = k; else if (k != nx) { nx = k; since = tn; } else if (tn - since > 1000) is = k;
    } else is = 0;
    static const char* const k_lim[3] = { "CPU", "CPU and GPU", "GPU" }; const char* w = k_lim[is];
    if (is != 2) {
        DEVMODEW dm; static float hz = 0; static ULONGLONG hz_t = 0; const ULONGLONG now = GetTickCount64();
        if (now - hz_t > 5000) { hz_t = now; memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm; hz = EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm) ? (float)dm.dmDisplayFrequency : 0; }
        if (g_ui_fps_cap > 1 && s_fps_val > g_ui_fps_cap * 0.985) w = "frame rate limit";
        else if ((g_set_vsync == 1 || rsx_back_buffers() == 2) && hz > 1)   /* two buffers wait for the screen even with VSync off; a frame that misses a refresh waits for the next one: 165 Hz gives 165, 82.5, 55, 41.3 */
            for (int d = 1; d <= 4; d++) if (fabs(s_fps_val - hz / d) < hz / d * 0.015) { static char vs[48];
                const char* nm = g_set_vsync == 1 ? "VSync" : "screen"; if (d == 1) w = nm; else { snprintf(vs, sizeof vs, "%s (%.0f Hz / %d)", nm, hz, d); w = vs; } break; }
    }
    if (ms > 0) hud_text(l, y0 + 151.0f, 15.0f, gr, 0, "Limited by: %s", w);
}
static void fps_build(void)
{
    rec_build();
    if (!g_uiov_show_fps) return;
    if (g_uiov_show_fps == 2) { hud_detail(); return; }
    char t[32]; snprintf(t, sizeof t, "%.0f FPS", s_fps_val);
    const float sz = 26.0f, w = text_width(t, (int)strlen(t), sz);
    float bg[4], fg[4];
    if (s_menu_open && s_side > 0.0f) {   /* the settings panel is on the left: top right instead */
        const float x = s_vw - 16.0f - w - 24.0f;
        rgba(bg, 0, 0, 0, 0.55f); rect(x, 16.0f, x + w + 24.0f, 56.0f, bg, bg, 0); fps_col(fg);
        text_draw(t, (int)strlen(t), x + 12.0f, 36.0f - sz * 0.62f, sz, fg); return;
    }
    rgba(bg, 0, 0, 0, 0.55f); rect(16.0f, 16.0f, 16.0f + w + 24.0f, 16.0f + 40.0f, bg, bg, 0);
    fps_col(fg);
    text_draw(t, (int)strlen(t), 28.0f, 16.0f + 20.0f - sz * 0.62f, sz, fg);
}
static void uiov_draw_list(ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv, unsigned bbw, unsigned bbh);
static void fps_only(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv, unsigned bbw, unsigned bbh, DXGI_FORMAT rtfmt)
{
    if ((!g_uiov_show_fps && !s_rec) || !font_load() || !gfx_init(dev, rtfmt)) return;
    s_k = bbh / UIOV_VW_H; s_vw = bbw / s_k;
    s_vbi = (s_vbi + 1) % UIOV_FRAMES;
    s_v = s_vbmap[s_vbi]; s_nv = 0;
    fps_build();
    if (s_nv) uiov_draw_list(cl, rtv, bbw, bbh);
}
void uiov_render(ID3D12Device* dev, ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                 unsigned bbw, unsigned bbh, DXGI_FORMAT rtfmt, HWND hwnd)
{
    fps_tick();   /* v212 */
    rec_tick();   /* local REC key (F7) */
    /* v194: settings menu / pause hint (when no system dialog is up) */
    if (!D.active && font_load()) {
        s_k = bbh / UIOV_VW_H; s_vw = bbw / s_k;
        int want = s_menu_open ? 0 : tr_tick(hwnd, bbw, bbh);   /* F10 trainer page / active-cheat line */
        if (!s_tr_open) want |= menu_tick(hwnd, bbw, bbh);
        want |= skip_tick();
        want |= tv_tick();
        if (want && gfx_init(dev, rtfmt)) {
            s_last_draw_ms = GetTickCount64();
            s_vbi = (s_vbi + 1) % UIOV_FRAMES;
            s_v = s_vbmap[s_vbi]; s_nv = 0;
            tv_build();
            skip_build();
            if (s_tr_open) build_trainer();
            else if (s_menu_open) build_menu();
            else { if (s_hint_on) build_hint(); if (s_wm_on) build_watermark(); else tr_hud_build(); }   /* v238 */
            fps_build();   /* v212 */
            if (s_nv) uiov_draw_list(cl, rtv, bbw, bbh);
            tv_draw(dev, cl, rtv, bbw, bbh, rtfmt);
            return;
        }
    }
    ULONGLONG now = GetTickCount64();
    s_last_draw_ms = now;
    if (s_cs_ready != 2) { fps_only(dev, cl, rtv, bbw, bbh, rtfmt); return; }   /* no dialog was ever opened */
    lock();
    int active = D.active;
    float a_close = 0.0f;
    if (!active && D.t_close && now - D.t_close < 140) a_close = D.fade_close * (1.0f - (now - D.t_close) / 140.0f);
    /* v168: nothing on screen and no answering key to wait for -> no input polling (XInputGetState on empty
     * slots is slow and this runs every frame). */
    if (!active && !D.held && a_close <= 0.0f) { unlock(); fps_only(dev, cl, rtv, bbw, bbh, rtfmt); return; }
    /* input */
    unsigned in = read_input(hwnd);
    /* v168 FIX: 'held' only covers the key that ANSWERED the dialog, until it is released (v164 re-armed it on
     * every later Space/C/X/Z/Enter/Esc press after any dialog -> the game saw a neutral pad: no jump, WASD dropped). */
    if (!active && D.held && (!(in & (IN_OK | IN_BACK)) || now - D.t_close > 3000)) D.held = 0;
    BtnRect br[2]; int nb = 0;
    if (active && now - D.t_open > 200) {
        unsigned prev = D.prev == 0xFFFFFFFFu ? in : D.prev;
        unsigned dn = in & ~prev;
        D.prev = in;
        if (D.kind == 2 && (dn & (IN_LEFT | IN_RIGHT | IN_TAB))) D.sel ^= 1;
        int answer = 0;
        if (dn & IN_OK)   answer = (D.kind == 2 && D.sel == 1) ? 2 : 1;
        if (dn & IN_BACK) answer = D.kind == 2 ? 2 : 1;
        /* mouse: hover selects, click answers (positions from the last frame's layout) */
        static int s_lbtn;
        int lb = (hwnd && GetForegroundWindow() == hwnd && (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) ? 1 : 0;
        POINT pt; RECT rc;
        if (hwnd && s_nb && GetCursorPos(&pt) && ScreenToClient(hwnd, &pt) && GetClientRect(hwnd, &rc) && rc.bottom > 0) {
            float vx = pt.x * (UIOV_VW_H / (float)rc.bottom), vy = pt.y * (UIOV_VW_H / (float)rc.bottom);
            vx *= ((float)rc.bottom / rc.right) * ((float)bbw / bbh);   /* client aspect may differ from backbuffer */
            for (int i = 0; i < s_nb; i++)
                if (vx >= s_br[i].x0 && vx <= s_br[i].x1 && vy >= s_br[i].y0 && vy <= s_br[i].y1) {
                    static POINT s_last; if (pt.x != s_last.x || pt.y != s_last.y) D.sel = i;
                    s_last = pt;
                    if (lb && !s_lbtn) answer = (D.kind == 2 && i == 1) ? 2 : 1;
                }
        }
        s_lbtn = lb;
        if (answer) {
            D.result = answer; D.active = 0; D.t_close = now; D.need_clear = 1; D.held = 1;
            D.fade_close = 1.0f; memcpy(D.last_msg, D.msg, sizeof D.msg); D.last_kind = D.kind; D.last_sel = answer == 2 && D.kind == 2 ? 1 : 0;
            fprintf(stderr, "[uiov] dialog answered: %s\n", answer == 1 ? (D.kind == 2 ? "YES" : "OK") : "NO");
            active = 0; a_close = 1.0f;
        }
        if (!active) s_nb = 0;
    } else if (active) {
        D.prev = D.prev == 0xFFFFFFFFu ? in : D.prev;
    }
    if (!active && a_close <= 0.0f) { unlock(); fps_only(dev, cl, rtv, bbw, bbh, rtfmt); return; }
    char msg[2048]; int kind, sel; float alpha, grow = 1.0f;
    if (active) {
        memcpy(msg, D.msg, sizeof msg); kind = D.kind; sel = D.sel;
        float t = (now - D.t_open) / 180.0f; if (t > 1) t = 1;
        alpha = 1.0f - (1.0f - t) * (1.0f - t);
        grow = 0.85f + 0.15f * alpha; if (t >= 1) grow = 1.0f;
    } else { memcpy(msg, D.last_msg, sizeof msg); kind = D.last_kind; sel = D.last_sel; alpha = a_close; }
    unlock();

    if (!font_load() || !gfx_init(dev, rtfmt)) return;
    s_vbi = (s_vbi + 1) % UIOV_FRAMES;
    s_v = s_vbmap[s_vbi]; s_nv = 0;
    s_k = bbh / UIOV_VW_H; s_vw = bbw / s_k;
    nb = build_dialog(msg, kind, sel, alpha, grow, br);
    s_nb = active ? nb : 0;                      /* button rects for next frame's mouse test */
    if (s_nb) memcpy(s_br, br, sizeof(BtnRect) * s_nb);
    fps_build();   /* v212 */
    if (!s_nv) return;
    uiov_draw_list(cl, rtv, bbw, bbh);
}
static void uiov_draw_list(ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv, unsigned bbw, unsigned bbh)
{
    if (!s_tex_uploaded) {
        D3D12_TEXTURE_COPY_LOCATION dst = {0}, src = {0};
        dst.pResource = s_tex; dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        src.pResource = s_tex_up; src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        src.PlacedFootprint.Footprint.Width = s_aw; src.PlacedFootprint.Footprint.Height = s_ah;
        src.PlacedFootprint.Footprint.Depth = 1; src.PlacedFootprint.Footprint.RowPitch = s_aw * 4;
        cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
        D3D12_RESOURCE_BARRIER b = {0};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = s_tex;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST; b.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        cl->lpVtbl->ResourceBarrier(cl, 1, &b);
        s_tex_uploaded = 1;
    }
    D3D12_VIEWPORT vp = { 0, 0, (float)bbw, (float)bbh, 0, 1 };
    D3D12_RECT sc = { 0, 0, (LONG)bbw, (LONG)bbh };
    cl->lpVtbl->OMSetRenderTargets(cl, 1, &rtv, FALSE, NULL);
    cl->lpVtbl->RSSetViewports(cl, 1, &vp);
    cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
    cl->lpVtbl->SetGraphicsRootSignature(cl, s_rs);
    cl->lpVtbl->SetDescriptorHeaps(cl, 1, &s_heap);
    D3D12_GPU_DESCRIPTOR_HANDLE gh; RSX_D3D12_GPU_HEAP_START(s_heap)(s_heap, &gh);
    cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 1, gh);
    float so[4] = { 2.0f / s_vw, 2.0f / UIOV_VW_H, 0, 0 };
    cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 4, so, 0);
    cl->lpVtbl->SetPipelineState(cl, s_pso);
    cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    D3D12_VERTEX_BUFFER_VIEW vbv;
    vbv.BufferLocation = s_vb[s_vbi]->lpVtbl->GetGPUVirtualAddress(s_vb[s_vbi]);
    vbv.SizeInBytes = s_nv * sizeof(UVert); vbv.StrideInBytes = sizeof(UVert);
    cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
    cl->lpVtbl->DrawInstanced(cl, s_nv, 1, 0, 0);
}

#else  /* !_WIN32: no overlay; cellMsgDialog keeps its non-interactive behaviour */
int  uiov_dialog_available(void) { return 0; }
unsigned long long uiov_last_draw_ms(void) { return 0; }
void uiov_dialog_open(const char* m, int k, int d) { (void)m; (void)k; (void)d; }
int  uiov_dialog_result(void) { return 0; }
void uiov_dialog_close(void) {}
int  uiov_pad_gate(void) { return 0; }
#endif
