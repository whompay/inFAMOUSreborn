/* Temporal upscaling for the D3D12 backend: NVIDIA DLSS (DLAA + upscaling, DLSS=1) or AMD FSR 3.1 / FSR 4 (FSR=1,
 * through the AMD FSR API: FSR 4 on Radeon RX 7000 / 9000, FSR 3.1 on every other GPU). Both get the same inputs from
 * here; see rsx_dlss.h for what the backend hands over and the env switches.
 *
 * Per presented gameplay frame:
 *   1. copy the finished back buffer into colour_in (DLSS needs a shader-readable input),
 *   2. compute pass: scene depth -> R32F copy for DLSS + per-pixel motion vectors (camera reprojection),
 *   3. DLSS evaluate (DLAA: input size == output size) -> out,
 *   4. copy out back into the back buffer.
 * The port's overlay is drawn after this, so the FPS counter and menus never go through DLSS. */
/* The blocks for this file only. In the installer's build (PORT_PGO_BASENAMES) they have a name: without one, the names of their functions
 * contain a number made of the folder, and the compiler profile fitted those of no other PC. */
#ifdef PORT_PGO_NAMES
#define PORT_LOCAL_NS inline namespace rsx_dlss_l
#else
#define PORT_LOCAL_NS namespace
#endif
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <intrin.h>
#include <string>
#include <algorithm>
#include <vector>
#include <atomic>
#include <cstddef>

#ifdef PS3RECOMP_NGX
#include "nvsdk_ngx.h"
#include "nvsdk_ngx_defs.h"
#include "nvsdk_ngx_params.h"
#include "nvsdk_ngx_helpers_d3d.h"
#endif
#ifdef PS3RECOMP_FFX
#include "api/include/ffx_api.h"
#include "api/include/dx12/ffx_api_dx12.h"
#include "upscalers/include/ffx_upscale.h"
#ifdef PS3RECOMP_FFX_FG   /* frame generation: left out unless PS3RECOMP_FSR_FG=ON in CMake */
#include "framegeneration/include/ffx_framegeneration.h"
#include "framegeneration/include/dx12/ffx_api_framegeneration_dx12.h"
#endif
#include <dxgi1_6.h>
#endif
#include "rsx_dlss.h"
#include "../../third_party/ffx_fsr1/fsr1_cs.h"   /* AMD FSR 1.0 (MIT), compiled shaders */

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "d3dcompiler.lib")

PORT_LOCAL_NS {

/* ---------------------------------------------------------------- configuration */
struct Cfg {
    int mode = 0;            /* 0 off, 1 on */
    int up = 0;              /* DLSS_MODE: 0 DLAA, 1 Quality, 2 Balanced, 3 Performance, 4 Ultra Performance */
    int jitter = 1, mv = 1, mvfix = 1, debug_mv = 0, probe = 0;
    float mipbias = -1.0f, jsign = 1.0f;
    int mipbias_set = 0;     /* DLSS_MIPBIAS given (else log2(render / output) - 1) */
    int preset = 0;          /* NVSDK_NGX_DLSS_Hint_Render_Preset value, 0 = default */
    int backend = 0;         /* 0 NVIDIA DLSS (NGX), 1 AMD FSR (FSR API), 2 AMD FSR 1.0 (spatial: this frame only, built in) */
    float fsr1_sharp = 0.2f; /* FSR1_SHARPNESS: RCAS stops, 0 = sharpest, 2 = soft */
    float fsr_sharp = 0.0f;  /* FSR_SHARPNESS: FSR's own sharpening (RCAS), 0 off .. 1 */
    char fsr_ver[16] = {0};  /* FSR_VERSION: pick the FSR provider whose name contains this ("3.1", "4"), else the best */
    int fg = 0;              /* FSR_FG=1: AMD FSR frame generation (with DLSS or FSR upscaling) */
};
/* share of the output size each mode renders at: NVIDIA's ratios (DLSS_MODE) and AMD's (FSR_MODE: 1.5x/1.7x/2x/3x) */
const float kModeRatio[5] = { 1.0f, 0.6667f, 0.58f, 0.5f, 0.3333f };
const char* const kModeName[5] = { "DLAA", "Quality", "Balanced", "Performance", "Ultra Performance" };
const float kFsrRatio[5] = { 1.0f, 1.0f / 1.5f, 1.0f / 1.7f, 0.5f, 1.0f / 3.0f };
const char* const kFsrName[5] = { "Native AA", "Quality", "Balanced", "Performance", "Ultra Performance" };
const float kFsr1Ratio[5] = { 1.0f, 1.0f / 1.5f, 1.0f / 1.7f, 0.5f, 1.0f / 1.3f };   /* FSR 1.0 (backend 2) */
const char* const kFsr1Name[5] = { "off", "Quality", "Balanced", "Performance", "Ultra Quality" };
Cfg g;
int g_cfg_loaded = 0;
inline float ratio_of(int m) { return g.backend == 2 ? kFsr1Ratio[m] : g.backend ? kFsrRatio[m] : kModeRatio[m]; }
inline const char* name_of(int m) { return g.backend == 2 ? kFsr1Name[m] : g.backend ? kFsrName[m] : kModeName[m]; }
#define TAG (g.backend == 2 ? "[FSR1]" : g.backend ? "[FSR]" : "[DLSS]")

void cfg_load()
{
    if (g_cfg_loaded) return;
    g_cfg_loaded = 1;
    /* v243K: the in-game Settings menu stores one UPSCALER=<off|dlaa|dlss_quality|dlss_balanced|dlss_performance|
     * fsr_native|fsr_quality|fsr_balanced|fsr_performance> (settings.ini); explicit DLSS / FSR env still wins. */
    {   const char* u = getenv("UPSCALER");
        const char* d0 = getenv("DLSS"); const char* f0 = getenv("FSR");
        if (u && *u && !(d0 && *d0) && !(f0 && *f0)) {
            const char* m = strchr(u, '_');
            if (!_strnicmp(u, "fsr1", 4)) { _putenv_s("FSR1", m ? m + 1 : "quality"); }
            else if (!_stricmp(u, "dlaa") || !_strnicmp(u, "dlss", 4)) { _putenv_s("DLSS", "1"); if (m) _putenv_s("DLSS_MODE", m + 1); }
            else if (!_strnicmp(u, "fsr", 3)) { _putenv_s("FSR", "1"); if (m && _stricmp(m + 1, "native")) _putenv_s("FSR_MODE", m + 1); }
        }
    }
    const char* e = getenv("DLSS");
    if (e && *e && *e != '0' && _stricmp(e, "off") != 0) g.mode = 1;
    if ((e = getenv("DLSS_JITTER")) && *e == '0') g.jitter = 0;
    if ((e = getenv("DLSS_MV")) && *e == '0') g.mv = 0;
    if ((e = getenv("DLSS_MVFIX")) && *e == '0') g.mvfix = 0;
    if ((e = getenv("DLSS_DEBUG")) && _stricmp(e, "mv") == 0) g.debug_mv = 1;
    if (e && _stricmp(e, "depth") == 0) g.debug_mv = 2;
    if (e && _stricmp(e, "warp") == 0) g.debug_mv = 3;
    if (e && _stricmp(e, "nowarp") == 0) g.debug_mv = 4;
    if (e && _stricmp(e, "zcheck") == 0) g.debug_mv = 5;
    if ((e = getenv("DLSS_MIPBIAS")) && *e) { g.mipbias = (float)atof(e); g.mipbias_set = 1; }
    if ((e = getenv("DLSS_MODE")) && *e) {
        if (!_stricmp(e, "quality")) g.up = 1;
        else if (!_stricmp(e, "balanced")) g.up = 2;
        else if (!_stricmp(e, "performance")) g.up = 3;
        else if (!_stricmp(e, "ultra") || !_stricmp(e, "ultraperformance")) g.up = 4;
    }
    if ((e = getenv("DLSS_JSIGN")) && *e == '-') g.jsign = -1.0f;
    if ((e = getenv("DLSS_PROBE")) && *e) g.probe = atoi(e) > 0 ? atoi(e) : 1;
    if ((e = getenv("DLSS_PRESET")) && *e) {
        const char c = (char)toupper((unsigned char)*e);
        if (c >= 'A' && c <= 'O') g.preset = c - 'A' + 1;   /* A = 1 ... K = 11 (nvsdk_ngx_defs.h) */
    }
    e = getenv("FSR");
    if (e && *e && *e != '0' && _stricmp(e, "off") != 0) {
        g.mode = 1; g.backend = 1; g.up = 0;
        if ((e = getenv("FSR_MODE")) && *e) {
            if (!_stricmp(e, "quality")) g.up = 1;
            else if (!_stricmp(e, "balanced")) g.up = 2;
            else if (!_stricmp(e, "performance")) g.up = 3;
            else if (!_stricmp(e, "ultra") || !_stricmp(e, "ultraperformance")) g.up = 4;
        }
        if ((e = getenv("FSR_SHARPNESS")) && *e) { g.fsr_sharp = (float)atof(e); if (g.fsr_sharp < 0) g.fsr_sharp = 0; if (g.fsr_sharp > 1) g.fsr_sharp = 1; }
        if ((e = getenv("FSR_VERSION")) && *e) { strncpy(g.fsr_ver, e, sizeof g.fsr_ver - 1); }
    }
    /* FSR1=ultra|quality|balanced|performance: spatial upscaling of the finished frame. No history, so no jitter, no
     * motion vectors and none of the per-draw hooks. */
    if ((e = getenv("FSR1")) && *e && *e != '0' && _stricmp(e, "off") != 0) {
        g.mode = 1; g.backend = 2; g.jitter = 0; g.mv = 0; g.debug_mv = 0;
        g.up = !_stricmp(e, "balanced") ? 2 : !_stricmp(e, "performance") ? 3 : !_strnicmp(e, "ultra", 5) ? 4 : 1;
        if ((e = getenv("FSR1_SHARPNESS")) && *e) { g.fsr1_sharp = (float)atof(e); if (!(g.fsr1_sharp >= 0)) g.fsr1_sharp = 0; if (g.fsr1_sharp > 2) g.fsr1_sharp = 2; }
        return;
    }
    if ((e = getenv("FSR_FG")) && *e && *e != '0' && _stricmp(e, "off") != 0) g.fg = 1;
}

/* ---------------------------------------------------------------- NGX state */
ID3D12Device* s_dev = nullptr;
int s_ngx_ok = 0, s_ffx_ok = 0, s_fsr1_ok = 0, s_failed = 0;
#ifdef PS3RECOMP_NGX
NVSDK_NGX_Parameter* s_params = nullptr;
NVSDK_NGX_Handle* s_feature = nullptr;
#endif
#ifdef PS3RECOMP_FFX
/* AMD FSR API (amd_fidelityfx_loader_dx12.dll, loaded at run time; it loads amd_fidelityfx_upscaler_dx12.dll) */
PfnFfxCreateContext p_ffxCreate = nullptr;
PfnFfxDestroyContext p_ffxDestroy = nullptr;
PfnFfxQuery p_ffxQuery = nullptr;
PfnFfxDispatch p_ffxDispatch = nullptr;
PfnFfxConfigure p_ffxConfigure = nullptr;
ffxContext s_ffx = nullptr;
#ifdef PS3RECOMP_FFX_FG
/* frame generation: AMD's swap chain proxy (wraps the port's swap chain) + the generation context */
ffxContext s_fg_sc = nullptr, s_fg = nullptr;
IDXGISwapChain4* s_fg_swap = nullptr;
ID3D12Resource* s_hudless = nullptr;        /* this frame's upscaled image before the HUD went on (output size) */
D3D12_RESOURCE_STATES s_hudless_st = D3D12_RESOURCE_STATE_COPY_DEST;
int s_hudless_ok = 0;                       /* s_hudless holds this frame's HUD-less image */
uint64_t s_fg_frame = 0;
float s_cam_pos[3] = {0, 0, 0};             /* the camera's position, summed from its per-frame moves */
const char* s_fg_provider = "?";
#endif

/* amd_fidelityfx_loader_dx12.dll next to the exe, else in ..\\..\\fsr-sdk\\Kits\\FidelityFX\\signedbin (FSR_DLL_DIR overrides). That
 * folder also goes on the DLL search path: the loader loads the effect DLLs by name. */
int ffx_load()
{
    static int done = 0, ok = 0;
    if (done) return ok;
    done = 1;
    wchar_t exe_dir[MAX_PATH], dir[MAX_PATH], path[MAX_PATH + 64];
    GetModuleFileNameW(nullptr, exe_dir, MAX_PATH);
    if (wchar_t* sl = wcsrchr(exe_dir, L'\\')) *sl = 0;
    const char* fd = getenv("FSR_DLL_DIR");
    if (fd && *fd) MultiByteToWideChar(CP_ACP, 0, fd, -1, dir, MAX_PATH);
    else _snwprintf(dir, MAX_PATH, L"%ls\\..\\..\\fsr-sdk\\Kits\\FidelityFX\\signedbin", exe_dir);
    HMODULE h = nullptr;
    _snwprintf(path, MAX_PATH + 64, L"%ls\\amd_fidelityfx_loader_dx12.dll", exe_dir);
    if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) h = LoadLibraryW(path);
    if (!h) {
        SetDllDirectoryW(dir);
        _snwprintf(path, MAX_PATH + 64, L"%ls\\amd_fidelityfx_loader_dx12.dll", dir);
        h = LoadLibraryW(path);
    }
    if (h) {
        p_ffxCreate = (PfnFfxCreateContext)(void*)GetProcAddress(h, "ffxCreateContext");
        p_ffxDestroy = (PfnFfxDestroyContext)(void*)GetProcAddress(h, "ffxDestroyContext");
        p_ffxQuery = (PfnFfxQuery)(void*)GetProcAddress(h, "ffxQuery");
        p_ffxDispatch = (PfnFfxDispatch)(void*)GetProcAddress(h, "ffxDispatch");
        p_ffxConfigure = (PfnFfxConfigure)(void*)GetProcAddress(h, "ffxConfigure");
    }
    ok = h && p_ffxCreate && p_ffxDestroy && p_ffxQuery && p_ffxDispatch && p_ffxConfigure;
    if (!ok) fprintf(stderr, "[FSR] amd_fidelityfx_loader_dx12.dll not found or incomplete (next to the exe or in %ls)%c", dir, 10);
    return ok;
}
#endif
uint32_t s_feat_w = 0, s_feat_h = 0;
uint32_t s_render_w = 0, s_render_h = 0;   /* the size the game renders at */
/* 1 = no DLSS / FSR that needs depth and camera, but rsx_hide.inl does: draws are noted, the scene's depth is copied and moving
 * things are found as for the upscaler; no shift of the picture, no copies of it. Changes between frames only (rsx_dlss_watch_set). */
int s_watch = 0;
uint32_t s_out_w = 0, s_out_h = 0;         /* the size DLSS writes (the backbuffer); larger when upscaling */
uint32_t s_jphases = 16;                   /* jitter sequence length: 8 x (output / render)^2, at least 16 */
inline bool upscaling() { return s_out_w != s_render_w || s_out_h != s_render_h; }

void fail(const char* what, long long code)
{
    fprintf(stderr, "%s %s failed (0x%llX) -- %s off for this run%c", TAG, what, (unsigned long long)code, g.backend ? "FSR" : "DLSS", 10);
    s_failed = 1;
}

/* ---------------------------------------------------------------- jitter (Halton 2,3; s_jphases phases) */
float halton(int i, int b)
{
    float f = 1.0f, r = 0.0f;
    while (i > 0) { f /= (float)b; r += f * (float)(i % b); i /= b; }
    return r;
}
uint32_t s_rec_jidx = 0;                 /* presented frames handed off so far (record side) */
void jitter_px(uint32_t k, float* jx, float* jy)
{
    const int i = (int)(k % s_jphases) + 1;
    *jx = halton(i, 2) - 0.5f;
    *jy = halton(i, 3) - 0.5f;
}

/* ---------------------------------------------------------------- per-batch state (record -> exec) */
struct Batch {
    float jx = 0, jy = 0;                /* jitter in render pixels */
    uint32_t qualifying = 0;             /* jittered draws in the frame */
    uint32_t last_q = 0xFFFFFFFFu;       /* record index of the batch's last main-scene draw */
    uint32_t composite = 0xFFFFFFFFu;    /* record index of the full-screen draw that puts the finished scene on the
                                          * display buffer (after it: only the HUD) */
    uint32_t ovl[16]; int novl = 0;      /* full-screen overlays after it (rsx_dlss_exec_overlays) */
    int comp_done = 0;                   /* the composite was in this or an earlier batch of the frame */
    uint32_t zeta = 0;                   /* main depth surface (guest offset) */
    int cam_valid = 0; float cam[16] = {0};   /* camera-relative world -> D3D clip, row-major */
    int delta_valid = 0; float delta[3] = {0}; /* camera movement since the previous presented frame */
};
Batch s_rec, s_exec;
float s_prev_cam[16]; int s_prev_cam_valid = 0;

/* ---------------------------------------------------------------- camera (record side)
 * inFamous renders camera-relative. Its scene vertex programs compute
 *     r   = c256 * v.x + c257 * v.y + c258 * v.z + c259      object -> camera-relative world (columns)
 *     pos = c263 * r.x + c264 * r.y + c265 * r.z + c266 * r.w   projection x camera rotation (columns)
 * so the camera matrix is the most common c263..c266 of the frame's scene draws, and the camera's movement between
 * two frames is how far every STATIC object's c259 (its position relative to the camera) shifted: t_prev - t_cur.
 * Objects are matched across frames by program, material, vertex count and orientation (c256..c258); the shift
 * most of them agree on wins, so moving cars and people do not disturb it. */
struct CamVote { uint64_t h; uint32_t n; float raw[16]; float m[16]; float zs, zo; };   /* raw = c263..c266 as they were */
#include "rsx_dlss_cam.h"   /* ObjT, ObjTab, cam_move */

/* What one recording thread saw. The FIFO walker and the chunk workers (CHUNK_PAR) translate draws at the same time,
 * each into its own RecT; rsx_dlss_handoff joins them on the walker's thread while every worker is idle. */
struct alignas(128) RecT {   /* a cache line pair of its own: several threads write theirs at every draw */
    uint32_t qualifying = 0, last_q = 0;                  /* last_q = record index + 1 (0 = none in this batch) */
    std::vector<uint32_t> comp;                           /* record indices of possible composites in this batch */
    std::vector<uint32_t> ovl;                            /* ... and of full-screen overlays */
    std::vector<std::pair<uint32_t, uint32_t>> zeta;      /* depth surface, draws */
    std::vector<CamVote> cams; size_t cam_last = 0;
    std::vector<ObjT> objs;
};
std::mutex s_recs_mx;
std::vector<RecT*> s_recs;                                /* never freed: one per recording thread */
thread_local RecT* t_rec = nullptr;
inline RecT& rec_here()
{
    if (!t_rec) { t_rec = new RecT; std::lock_guard<std::mutex> lk(s_recs_mx); s_recs.push_back(t_rec); }
    return *t_rec;
}

ObjTab s_obj_a, s_obj_b; ObjTab *s_obj_cur = &s_obj_a, *s_obj_prev = &s_obj_b;
int s_obj_prev_valid = 0;

uint64_t fnv(const void* p, size_t n, uint64_t h = 1469598103934665603ull)
{
    const unsigned char* b = (const unsigned char*)p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}

/* 16 bytes at a time; these run for every scene draw (~10k per frame, 0.4 us each with a byte-wise hash) */
inline uint64_t mix(uint64_t a, uint64_t b) { uint64_t hi; const uint64_t lo = _umul128(a, b, &hi); return lo ^ hi; }
inline uint64_t rd64(const void* p) { uint64_t v; memcpy(&v, p, 8); return v; }
inline uint64_t hash48(const void* p, uint64_t seed)
{
    const char* b = (const char*)p;
    const uint64_t x = mix(rd64(b) ^ 0xA0761D6478BD642Full, rd64(b + 8) ^ 0xE7037ED1A0B428DBull);
    const uint64_t y = mix(rd64(b + 16) ^ 0x8EBC6AF09C88C6E3ull, rd64(b + 24) ^ 0x589965CC75374CC3ull);
    const uint64_t z = mix(rd64(b + 32) ^ 0x1D8E4E27C47D124Full, rd64(b + 40) ^ seed);
    return mix(x ^ y ^ 0x9E3779B97F4A7C15ull, z ^ (y >> 32 | y << 32) ^ 0xD6E8FEB86659FD93ull);
}
/* Only objects whose hash has these bits 0 are followed: ~1500 of them show the camera's movement as well as all do. The
 * same object is followed (or not) in every frame and in all its copies. Changed at the handoff only, all threads idle. */
uint64_t s_obj_skip = 0;

void cam_note(RecT& R, const uint32_t* cuse, const float* c, uint32_t vs_hash, uint32_t fp_addr, uint32_t vcount, float zs, float zo)
{
    if (!cuse || !c) return;
    static_assert(256 / 32 == 8, "c256.. are the low bits of word 8");
    const uint32_t u = cuse[8];
    if ((u >> 7 & 15u) == 15u) {                           /* c263..c266 */
        const float* const m = c + 263 * 4;
        size_t k0 = R.cam_last;                            /* nearly always the draw before's camera */
        if (k0 >= R.cams.size() || memcmp(R.cams[k0].raw, m, 64))
            for (k0 = 0; k0 < R.cams.size() && memcmp(R.cams[k0].raw, m, 64); k0++) {}
        if (k0 == R.cams.size()) {   /* columns c263..c266 -> row-major rows; z lane through the draw's viewport epilogue */
            CamVote v; v.h = fnv(m, 64); v.n = 0; memcpy(v.raw, m, 64);
            for (int r = 0; r < 4; r++) for (int k = 0; k < 4; k++) v.m[r * 4 + k] = m[k * 4 + r];
            v.zs = zs; v.zo = zo;
            R.cams.push_back(v);
        }
        R.cams[k0].n++; R.cam_last = k0;
    }
    if ((u & 15u) == 15u && c[259 * 4 + 3] == 1.0f) {      /* c256..c259 */
        const uint64_t h = hash48(c + 256 * 4, mix((uint64_t)vs_hash << 32 | fp_addr, vcount ^ 0x2D358DCCAA6C78A5ull));   /* orientation/scale columns */
        if (h & s_obj_skip) return;
        R.objs.push_back({ h, { c[259 * 4 + 0], c[259 * 4 + 1], c[259 * 4 + 2] }, 1u });
    }
}

/* The frame's camera and its movement since the previous presented frame. */
void cam_finish(Batch& b)
{
    b.cam_valid = 0; b.delta_valid = 0;
    std::vector<CamVote> cams; size_t nobj = 0;
    for (RecT* R : s_recs) {
        nobj += R->objs.size();
        for (const CamVote& v : R->cams) {
            size_t i = 0; while (i < cams.size() && cams[i].h != v.h) i++;
            if (i == cams.size()) cams.push_back(v); else cams[i].n += v.n;
        }
        for (const ObjT& o : R->objs) s_obj_cur->add(o);
        R->cams.clear(); R->cam_last = 0; R->objs.clear();
    }
    const CamVote* best = nullptr; uint32_t total = 0;
    for (const CamVote& v : cams) { total += v.n; if (!best || v.n > best->n) best = &v; }
    if (best && best->n >= 20 && best->n * 4 >= total) {
        memcpy(b.cam, best->m, sizeof b.cam);
        for (int k = 0; k < 4; k++) b.cam[8 + k] = best->zs * best->m[8 + k] + best->zo * best->m[12 + k];   /* GL z -> D3D z */
        b.cam_valid = 1;
    }
    if (s_obj_prev_valid) {
        const CamMove v = cam_move(*s_obj_cur, *s_obj_prev);
        if (v.of) {
            if (v.ok) { memcpy(b.delta, v.d, sizeof b.delta); b.delta_valid = 1; }
            static int nlog = 0;
            if (nlog < 12 || (nlog % 600) == 0)
                fprintf(stderr, "[DLSS] camera: %s, moved %s (%.2f %.2f %.2f cm; %zu of %zu matched objects agree)%c",
                        b.cam_valid ? "found" : "NOT found", b.delta_valid ? "ok" : "UNKNOWN",
                        b.delta[0], b.delta[1], b.delta[2], v.agree, v.of, 10);
            nlog++;
        }
    }
    std::swap(s_obj_prev, s_obj_cur); s_obj_cur->clear();
    s_obj_prev_valid = 1;
    /* follow half as many next time, or twice as many (the bits start at 40: the table uses the low ones) */
    if (nobj > 3000 && s_obj_skip < (7ull << 40)) s_obj_skip = s_obj_skip << 1 | 1ull << 40;
    else if (nobj < 1000 && s_obj_skip) s_obj_skip = s_obj_skip >> 1 & (7ull << 40);
}

/* ---------------------------------------------------------------- probe (one gameplay frame's constants) */
struct ProbeDraw { rsx_dlss_draw_info di; int q; std::vector<std::pair<int, std::vector<float>>> c; };
std::vector<ProbeDraw> s_pd;
std::map<int, std::string> s_pvs;
uint32_t s_pframe = 0xFFFFFFFFu; uint32_t s_pq = 0; int s_pstate = 0, s_pskip = 0;

void probe_write()
{
    FILE* f = fopen("dlss_probe.txt", "w");
    if (!f) return;
    fprintf(f, "# DLSS probe: frame %u, %zu draws (q = qualifies for jitter)\n", s_pframe, s_pd.size());
    for (size_t i = 0; i < s_pd.size(); i++) {
        const ProbeDraw& p = s_pd[i]; const rsx_dlss_draw_info& d = p.di;
        fprintf(f, "d %zu vs=%d h=%08X q=%d rt=%X %ux%u z=%X %ux%u vp=%u,%u,%u,%u dt=%d dm=%d ct=%X mrt=%u bl=%d fp=%X vc=%u ps=%g,%g,%g po=%g,%g,%g\n",
                i, d.vs_idx, d.vs_hash, p.q, d.rt_off, d.rt_w, d.rt_h, d.zeta_off, d.zw, d.zh, d.vp_x, d.vp_y, d.vp_w, d.vp_h,
                d.depth_test, d.depth_mask, d.color_target, d.mrt, d.blend, d.fp_addr, d.vcount,
                d.posscale[0], d.posscale[1], d.posscale[2], d.posoffset[0], d.posoffset[1], d.posoffset[2]);
        for (const auto& c : p.c)
            fprintf(f, " c%d=%.9g,%.9g,%.9g,%.9g\n", c.first, c.second[0], c.second[1], c.second[2], c.second[3]);
    }
    fclose(f);
    for (const auto& v : s_pvs) {
        char name[64]; snprintf(name, sizeof name, "dlss_probe_vs_%d.hlsl", v.first);
        FILE* h = fopen(name, "w");
        if (h) { fwrite(v.second.data(), 1, v.second.size(), h); fclose(h); }
    }
    fprintf(stderr, "[DLSS] probe: wrote dlss_probe.txt (%zu draws) and %zu vertex programs%c", s_pd.size(), s_pvs.size(), 10);
}

void probe_draw(const rsx_dlss_draw_info* di, int q)
{
    if (di->frame != s_pframe) {
        if (s_pstate == 1 && !s_pd.empty()) { probe_write(); s_pstate = 2; s_pd.clear(); }
        else if (s_pstate == 0 && s_pq >= 300) { if (--s_pskip <= 0) s_pstate = 1; }
        s_pframe = di->frame; s_pq = 0;
    }
    s_pq += (uint32_t)q;
    if (s_pstate != 1 || s_pd.size() >= 60000) return;
    ProbeDraw p; p.di = *di; p.q = q;
    p.di.vs_src = nullptr; p.di.cuse = nullptr; p.di.consts = nullptr;
    if (di->cuse && di->consts)
        for (int i = 0; i < 512; i++)
            if ((di->cuse[i >> 5] >> (i & 31)) & 1u)
                p.c.push_back({ i, std::vector<float>(di->consts + i * 4, di->consts + i * 4 + 4) });
    s_pd.push_back(std::move(p));
    if (di->vs_src && di->vs_idx >= 0 && !s_pvs.count(di->vs_idx)) s_pvs[di->vs_idx] = di->vs_src;
}

/* ---------------------------------------------------------------- GPU resources */
/* s_in = DLSS's colour input: the scene right after the composite (no HUD), or failing that the finished frame.
 * s_hud = the finished frame (with the HUD), used to put the HUD back over DLSS's output unchanged. */
ID3D12Resource *s_in = nullptr, *s_out = nullptr, *s_mv = nullptr, *s_dz = nullptr, *s_hud = nullptr;
D3D12_RESOURCE_STATES s_in_st, s_out_st, s_mv_st, s_dz_st, s_hud_st;
ID3D12Resource* s_pdz = nullptr;           /* last frame's s_dz: checks the camera's motion vectors */
ID3D12Resource* s_prev = nullptr;          /* DLSS_DEBUG=warp/nowarp only: last frame's s_in */
D3D12_RESOURCE_STATES s_prev_st, s_pdz_st;
float s_prev_jx = 0.0f, s_prev_jy = 0.0f;
ID3D12Resource* s_zcopy = nullptr;       /* the scene depth, copied right after the last scene draw */
D3D12_RESOURCE_STATES s_zcopy_st;
/* DLSS takes the game's depth as it is (24 bit), and last frame's snapshot serves as "last frame's depth": two snapshots in turns
 * instead of a converted copy (s_dz) of each. FSR and the debug pictures still use s_dz. DLSS_ZDIRECT=0 = as before. */
ID3D12Resource* s_zother = nullptr;      /* last frame's snapshot */
D3D12_RESOURCE_STATES s_zother_st;
int s_zi = 0, s_zviews = 0;              /* which of the two s_zcopy is; their descriptors are written */
bool zdirect()
{
    static int on = -1; if (on < 0) { const char* e = getenv("DLSS_ZDIRECT"); on = e ? atoi(e) : 1; }
#ifdef PS3RECOMP_FFX_FG
    return false;
#else
    return on && !g.backend && !g.debug_mv;
#endif
}
uint32_t s_zc_w = 0, s_zc_h = 0;
int s_hd_snap = 0;                        /* the same for rsx_hide.inl */
ID3D12Resource* s_hd_omv = nullptr;       /* this frame's moving objects, for rsx_hide.inl */
ID3D12Resource* s_hd_gz = nullptr; uint32_t s_hd_gw = 0, s_hd_gh = 0; int s_hd_gtaken = 0;   /* the depth before the first pane of glass; taken in this frame */
D3D12_RESOURCE_STATES s_hd_gst = D3D12_RESOURCE_STATE_DEPTH_WRITE;
int s_zsnap = 0;                          /* scene depth taken since the last DLAA frame */
int s_csnap = 0;                          /* pre-HUD scene colour taken (into s_in) since the last DLAA frame */
/* full-screen overlays drawn after the composite: the display buffer before / after each run of them */
ID3D12Resource *s_ov[RSX_DLSS_OVL_MAX][2] = {}; D3D12_RESOURCE_STATES s_ov_st[RSX_DLSS_OVL_MAX][2]; int s_ov_have[RSX_DLSS_OVL_MAX] = {};
uint32_t s_res_w = 0, s_res_h = 0;
ID3D12DescriptorHeap* s_heap = nullptr;   /* 0 depth SRV, 1-3 UAV mv/dz/out, 4-7 SRV scene/hud/prev/prev depth */
UINT s_heap_inc = 0;
ID3D12RootSignature* s_rs = nullptr;
ID3D12PipelineState *s_pso_mv = nullptr, *s_pso_dbg = nullptr, *s_pso_merge = nullptr, *s_pso_blit = nullptr, *s_pso_ovl = nullptr, *s_pso_easu = nullptr, *s_pso_rcas = nullptr;
ID3D12Resource* s_mid = nullptr;           /* FSR 1.0: EASU's result, RCAS's input (output size) */
D3D12_RESOURCE_STATES s_mid_st;

extern "C" void rsx_gq_step(int n);   /* rsx_d3d12_backend.c, GPUPROF: 16.. = GS_ZCOPY.. */
extern "C" void rsx_late_wait(void);   /* rsx_d3d12_backend.c: until the GPU has finished the previous frame (RF_LATEWAIT) */
void release(ID3D12Resource*& r) { if (r) { r->Release(); r = nullptr; } }

ID3D12Resource* make_tex(DXGI_FORMAT fmt, uint32_t w, uint32_t h, D3D12_RESOURCE_FLAGS fl, D3D12_RESOURCE_STATES st)
{
    D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd = {};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; rd.Width = w; rd.Height = h;
    rd.DepthOrArraySize = 1; rd.MipLevels = 1; rd.Format = fmt; rd.SampleDesc.Count = 1; rd.Flags = fl;
    ID3D12Resource* r = nullptr;
    if (FAILED(s_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, st, nullptr, IID_PPV_ARGS(&r)))) return nullptr;
    return r;
}

/* Shared by all passes. Constants: ic = inverse of this frame's camera, pv = last frame's camera x the camera move;
 * dims = render size, this frame's jitter (px); opt.x = 0 no vectors, 1 camera only, 2 camera + fallback;
 * opt.zw = last frame's jitter; outd.xy = output size (= dims.xy unless upscaling). pz = last frame's depth. */
#define DLSS_HLSL_COMMON \
    "cbuffer K : register(b0) { float4 ic0, ic1, ic2, ic3; float4 pv0, pv1, pv2, pv3; float4 dims; float4 opt; float4 outd; };\n" \
    "Texture2D<float> pz : register(t4);\n" \
    "Texture2D<float2> om : register(t5);\n" \
    /* relative distance error of a predicted last-frame depth zq against last frame's depth at pixel position pos, \
       best of the 2x2 texels around it (1 - z is proportional to 1 / distance here): .x its size (-1 = off-screen  \
       last frame), .y signed: > 0 = last frame had something nearer there (this point was hidden behind it) */ \
    "float2 zerr(float2 pos, float zq) {\n" \
    "  if (pos.x < 0 || pos.y < 0 || pos.x >= dims.x || pos.y >= dims.y) return float2(-1, 0);\n" \
    "  int2 i = (int2)floor(pos - 0.5); float2 b = float2(1e9, 0);\n" \
    "  [unroll] for (int k = 0; k < 4; k++) {\n" \
    "    float zp = pz.Load(int3(clamp(i + int2(k & 1, k >> 1), int2(0, 0), int2(dims.xy) - 1), 0));\n" \
    "    float s = (zq - zp) / max(1.0 - zp, 1e-7);\n" \
    "    if (abs(s) < b.x) b = float2(abs(s), s);\n" \
    "  }\n" \
    "  return b;\n" \
    "}\n" \
    /* camera reprojection of the pixel id (depth z): .xy motion (px, last frame - this frame, unjittered), .z the  \
       depth it had last frame, .w 0 if it was behind the camera. The sample at a pixel centre was rasterized with  \
       the jitter added, so its unjittered position is centre - jitter. */ \
    "float4 reproj(uint2 id, float z) {\n" \
    "  float2 pc = (float2(id) + 0.5) - dims.zw;\n" \
    "  float4 p = float4(pc.x / dims.x * 2.0 - 1.0, 1.0 - pc.y / dims.y * 2.0, z, 1.0);\n" \
    "  float4 w = float4(dot(ic0, p), dot(ic1, p), dot(ic2, p), dot(ic3, p));\n" \
    "  float4 q = float4(dot(pv0, w), dot(pv1, w), dot(pv2, w), dot(pv3, w));\n" \
    "  if (q.w <= 1e-6) return float4(0, 0, z, 0);\n" \
    "  float2 n = q.xy / q.w;\n" \
    "  return float4(float2((n.x * 0.5 + 0.5) * dims.x, (0.5 - n.y * 0.5) * dims.y) - pc, q.z / q.w, 1);\n" \
    "}\n" \
    /* the vector to use: the camera's, unless this point would have been in front of what last frame shows there  \
       (so it moved) while 'moved with the camera' (zero motion, same depth) fits -- the player character the camera \
       follows. Where last frame had something nearer in front, the point is newly visible and the camera's vector \
       is right. .z: 0 camera (fits), 1 zero motion, 2 camera (nothing fits: animated/moving), 3 camera (newly visible), 4 the object's own (rsx_objmv.h) */ \
    "float3 pick(uint2 id, float z) {\n" \
    "  if (opt.x > 0.5 && outd.z > 0.5) { float2 o = om.Load(int3(id, 0)); if (o.x < 16384.0) return float3(o, 4); }\n" \
    "  float4 r = reproj(id, z);\n" \
    "  if (r.w == 0) return float3(0, 0, 2);\n" \
    "  if (z >= 1.0 || opt.x < 1.5) return float3(r.xy, 0);\n" \
    "  float2 pc = (float2(id) + 0.5) - dims.zw;\n" \
    "  float2 ec = zerr(pc + r.xy + opt.zw, r.z);\n" \
    "  if (ec.x < 0.02) return float3(r.xy, 0);\n" \
    "  if (ec.y > 0.0) return float3(r.xy, 3);\n" \
    "  float2 e0 = zerr(pc + opt.zw, z);\n" \
    "  if (e0.x >= 0.0 && e0.x < 0.005 && e0.x * 4.0 < ec.x) return float3(0, 0, 1);\n" \
    "  return float3(r.xy, 2);\n" \
    "}\n"

const char* kCS =
    DLSS_HLSL_COMMON
    "Texture2D<float> zt : register(t0);\n"
    "RWTexture2D<float2> mv : register(u0);\n"
    "RWTexture2D<float> dz : register(u1);\n"
    "[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= (uint)dims.x || id.y >= (uint)dims.y) return;\n"
    "  float z = zt.Load(int3(id.xy, 0));\n"
    "  if (outd.w < 0.5) dz[id.xy] = z;\n"
    "  mv[id.xy] = opt.x > 0.5 ? pick(id.xy, z).xy : float2(0, 0);\n"
    "}\n";

/* DLSS_DEBUG=mv: motion vectors as colour (red = x, green = y, 8 px = full); DLSS_DEBUG=depth: the depth DLSS
 * gets (bright = near); DLSS_DEBUG=warp: |this frame - last frame fetched along the motion vectors| x4 (black where
 * the vectors are right), nowarp: the same without the vectors, for comparison; zcheck: which vector each pixel got
 * (green = the camera's, consistent with last frame's depth; cyan = zero motion, an object moving with the camera;
 * red = nothing fits, e.g. an animated character; orange = newly visible; blue = sky). Written over DLSS's output,
 * which is the output size: each output pixel shows the render pixel under it. */
const char* kCSDbg =
    DLSS_HLSL_COMMON
    "RWTexture2D<float2> mv : register(u0);\n"
    "RWTexture2D<float> dz : register(u1);\n"
    "RWTexture2D<unorm float4> o : register(u2);\n"
    "Texture2D<float4> sc : register(t1);\n"
    "Texture2D<float4> pr : register(t3);\n"
    "float4 ld(int2 i) { return pr.Load(int3(clamp(i, int2(0, 0), int2(dims.xy) - 1), 0)); }\n"
    "[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= (uint)outd.x || id.y >= (uint)outd.y) return;\n"
    "  const uint2 r = min(uint2(float2(id.xy) * dims.xy / outd.xy), uint2(dims.xy) - 1);\n"
    "  if (opt.y > 4.5) {\n"
    "    float z = dz[r];\n"
    "    if (z >= 1.0) { o[id.xy] = float4(0, 0, 0.4, 1); return; }\n"
    "    const float3 cols[5] = { float3(0, 1, 0), float3(0, 0.8, 1), float3(1, 0, 0), float3(1, 0.6, 0), float3(1, 0, 1) };\n"
    "    float3 c = opt.x > 0.5 ? cols[(int)pick(r, z).z] : float3(1, 1, 1);\n"
    "    float lum = dot(sc.Load(int3(r, 0)).rgb, float3(0.3, 0.5, 0.2));\n"
    "    o[id.xy] = float4(c * (0.35 + 0.65 * lum), 1);\n"
    "    return;\n"
    "  }\n"
    "  if (opt.y > 2.5) {\n"
    /* this pixel's sample, unjittered, moved by its vector, re-jittered with last frame's jitter (opt.zw) */
    "    float2 m = opt.y > 3.5 ? float2(0, 0) : mv[r];\n"
    "    float2 q = float2(r) + m - dims.zw + opt.zw;\n"
    "    int2 i = (int2)floor(q); float2 f = q - floor(q);\n"
    "    float4 p = lerp(lerp(ld(i), ld(i + int2(1, 0)), f.x), lerp(ld(i + int2(0, 1)), ld(i + int2(1, 1)), f.x), f.y);\n"
    "    o[id.xy] = float4(saturate(abs(sc.Load(int3(r, 0)).rgb - p.rgb) * 4.0), 1);\n"
    "    return;\n"
    "  }\n"
    "  if (opt.y > 1.5) { float z = dz[r]; float v = saturate((1.0 - z) * 200.0); o[id.xy] = float4(v, v, z >= 1.0 ? 1 : v, 1); return; }\n"
    "  float2 m = mv[r];\n"
    "  o[id.xy] = float4(saturate(0.5 + m.x / 16.0), saturate(0.5 + m.y / 16.0), saturate(length(m) / 32.0), 1);\n"
    "}\n";

/* Puts the HUD back: wherever the finished frame differs from the pre-HUD scene, the HUD (or a dialog) drew there,
 * so that pixel is taken from the finished frame instead of DLSS's output. Both are render size and DLSS's output is
 * the output size: each output pixel blends the 2x2 render pixels under it, so when upscaling the HUD is enlarged
 * smoothly and its edges fade into the DLSS image. At the same size this is exactly a per-pixel replace. */
const char* kCSMerge =
    DLSS_HLSL_COMMON
    "Texture2D<float4> sc : register(t1);\n"
    "Texture2D<float4> hu : register(t2);\n"
    "RWTexture2D<unorm float4> o : register(u2);\n"
    "[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= (uint)outd.x || id.y >= (uint)outd.y) return;\n"
    "  float2 p = (float2(id.xy) + 0.5) * dims.xy / outd.xy - 0.5;\n"
    "  int2 i = (int2)floor(p); float2 f = p - floor(p);\n"
    "  float a = 0.0; float3 c = 0.0;\n"
    "  [unroll] for (int k = 0; k < 4; k++) {\n"
    "    int2 t = clamp(i + int2(k & 1, k >> 1), int2(0, 0), int2(dims.xy) - 1);\n"
    "    float w = ((k & 1) ? f.x : 1.0 - f.x) * ((k >> 1) ? f.y : 1.0 - f.y);\n"
    "    float4 s = sc.Load(int3(t, 0)), h = hu.Load(int3(t, 0));\n"
    "    a += any(abs(s.rgb - h.rgb) > 0.5 / 255.0) ? w : 0.0;\n"
    "    c += w * h.rgb;\n"
    "  }\n"
    "  if (a > 0.0) o[id.xy] = float4(a >= 1.0 ? c : lerp(o[id.xy].rgb, c, a), 1);\n"
    "}\n";

/* A full-screen overlay (t1 = the display buffer before it, t2 = after it) carried over into DLSS's input (u2):
 * wherever no HUD had been drawn before the overlay, the input becomes the picture with the overlay. Pixels that had
 * HUD keep the plain scene; the merge takes those from the finished frame anyway. */
const char* kCSOverlay =
    DLSS_HLSL_COMMON
    "Texture2D<float4> be : register(t1);\n"
    "Texture2D<float4> af : register(t2);\n"
    "RWTexture2D<unorm float4> o : register(u2);\n"
    "[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= (uint)dims.x || id.y >= (uint)dims.y) return;\n"
    "  if (all(abs(o[id.xy].rgb - be.Load(int3(id.xy, 0)).rgb) < 0.5 / 255.0)) o[id.xy] = af.Load(int3(id.xy, 0));\n"
    "}\n";

/* Upscaling, on frames DLSS does not run (menus, loading screens, videos): the finished frame (render size) enlarged
 * to the output size, bilinear. */
const char* kCSBlit =
    DLSS_HLSL_COMMON
    "Texture2D<float4> hu : register(t2);\n"
    "RWTexture2D<unorm float4> o : register(u2);\n"
    "[numthreads(8, 8, 1)] void main(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= (uint)outd.x || id.y >= (uint)outd.y) return;\n"
    "  float2 p = (float2(id.xy) + 0.5) * dims.xy / outd.xy - 0.5;\n"
    "  int2 i = (int2)floor(p); float2 f = p - floor(p);\n"
    "  float3 c = 0.0;\n"
    "  [unroll] for (int k = 0; k < 4; k++) {\n"
    "    int2 t = clamp(i + int2(k & 1, k >> 1), int2(0, 0), int2(dims.xy) - 1);\n"
    "    c += ((k & 1) ? f.x : 1.0 - f.x) * ((k >> 1) ? f.y : 1.0 - f.y) * hu.Load(int3(t, 0)).rgb;\n"
    "  }\n"
    "  o[id.xy] = float4(c, 1);\n"
    "}\n";

/* The last step in one full-screen draw straight into the backbuffer: t0 = the upscaler's output, t1 = the scene before the HUD,
 * t2 = the finished frame, read from the display buffer itself. V 0: same size, V 1: the HUD enlarged (as kCSMerge), V 2: only the
 * finished frame, enlarged (as kCSBlit), V 3: only the upscaler's output, for the HUD to be drawn on (rsx_hudnative.h). Replaces a copy of the finished frame, the merge over s_out and the copy of s_out. */
const char* kFin =
    "cbuffer K : register(b0) { float4 d; };\n"   /* render size, output size */
    "Texture2D<float4> ou : register(t0); Texture2D<float4> sc : register(t1); Texture2D<float4> hu : register(t2);\n"
    "float4 vs(uint id : SV_VertexID) : SV_Position { float2 t = float2((id << 1) & 2, id & 2); return float4(t * float2(2, -2) + float2(-1, 1), 0, 1); }\n"
    "float4 ps(float4 p : SV_Position) : SV_Target {\n"
    "  const int3 u = int3(p.xy, 0);\n"
    "#if V == 3\n"
    "  return ou.Load(u);\n"
    "#elif V == 0\n"
    "  const float3 h = hu.Load(u).rgb;\n"
    "  return float4(any(abs(sc.Load(u).rgb - h) > 0.5 / 255.0) ? h : ou.Load(u).rgb, 1);\n"
    "#else\n"
    "  const float2 q = p.xy * d.xy / d.zw - 0.5; const int2 i = (int2)floor(q); const float2 f = q - floor(q);\n"
    "  float a = 0.0; float3 c = 0.0;\n"
    "  [unroll] for (int k = 0; k < 4; k++) {\n"
    "    const int3 t = int3(clamp(i + int2(k & 1, k >> 1), int2(0, 0), int2(d.xy) - 1), 0);\n"
    "    const float w = ((k & 1) ? f.x : 1.0 - f.x) * ((k >> 1) ? f.y : 1.0 - f.y);\n"
    "    const float3 h = hu.Load(t).rgb; c += w * h;\n"
    "#if V == 1\n"
    "    a += any(abs(sc.Load(t).rgb - h) > 0.5 / 255.0) ? w : 0.0;\n"
    "#endif\n"
    "  }\n"
    "#if V == 1\n"
    "  if (a < 1.0) c = a > 0.0 ? lerp(ou.Load(u).rgb, c, a) : ou.Load(u).rgb;\n"
    "#endif\n"
    "  return float4(c, 1);\n"
    "#endif\n"
    "}\n";
ID3D12RootSignature* s_fin_rs = nullptr;
ID3D12PipelineState* s_fin_pso[4] = {};
ID3D12DescriptorHeap* s_in_rtv = nullptr;   /* s_in as a target: overlays are drawn into it as well */
int s_zflip = 0;                            /* which of the two depth buffers is this frame's (s_dz) */
int build_fin()
{
    if (s_fin_pso[2]) return 1;
    static int tried = 0; if (tried) return 0;
    tried = 1;
    D3D12_DESCRIPTOR_RANGE rg = {}; rg.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; rg.NumDescriptors = 3;
    D3D12_ROOT_PARAMETER p[2] = {};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[0].Constants.Num32BitValues = 4; p[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[1].DescriptorTable.NumDescriptorRanges = 1;
    p[1].DescriptorTable.pDescriptorRanges = &rg; p[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rsd = {}; rsd.NumParameters = 2; rsd.pParameters = p;
    ID3DBlob *sig = nullptr, *err = nullptr, *vs = nullptr;
    if (FAILED(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err))) { if (err) err->Release(); return 0; }
    HRESULT hr = s_dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&s_fin_rs)); sig->Release();
    if (FAILED(hr)) return 0;
    for (int v = 0; v < 4; v++) {
        const char num[2] = { (char)('0' + v), 0 }; const D3D_SHADER_MACRO m[] = { { "V", num }, { nullptr, nullptr } }; ID3DBlob* ps = nullptr;
        if (!vs && FAILED(D3DCompile(kFin, strlen(kFin), "fin_vs", m, nullptr, "vs", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vs, nullptr))) return 0;
        if (FAILED(D3DCompile(kFin, strlen(kFin), "fin_ps", m, nullptr, "ps", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &ps, &err))) {
            if (err) { fprintf(stderr, "[DLSS] last step: %s%c", (const char*)err->GetBufferPointer(), 10); err->Release(); }
            return 0;
        }
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = s_fin_rs;
        pd.VS.pShaderBytecode = vs->GetBufferPointer(); pd.VS.BytecodeLength = vs->GetBufferSize();
        pd.PS.pShaderBytecode = ps->GetBufferPointer(); pd.PS.BytecodeLength = ps->GetBufferSize();
        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL; pd.SampleMask = UINT_MAX;
        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; pd.NumRenderTargets = 1; pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; pd.SampleDesc.Count = 1;
        hr = s_dev->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&s_fin_pso[v])); ps->Release();
        if (FAILED(hr)) { s_fin_pso[2] = nullptr; return 0; }
    }
    vs->Release();
    D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = 1;
    if (FAILED(s_dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&s_in_rtv)))) { s_fin_pso[2] = nullptr; return 0; }
    return 1;
}

/* FSR 1.0's two shaders: made when it is first used -- the menu can switch to it long after the rest was built */
int build_fsr1()
{
    if (s_pso_easu && s_pso_rcas) return 1;
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = s_rs;
    pd.CS.pShaderBytecode = kFsr1Easu; pd.CS.BytecodeLength = sizeof kFsr1Easu;
    if (!s_pso_easu && FAILED(s_dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&s_pso_easu)))) return 0;
    pd.CS.pShaderBytecode = kFsr1Rcas; pd.CS.BytecodeLength = sizeof kFsr1Rcas;
    if (!s_pso_rcas && FAILED(s_dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&s_pso_rcas)))) return 0;
    return 1;
}
const UINT OM_SLOT = 15 + 7 * RSX_DLSS_OVL_MAX;
const UINT Z2_SLOT = OM_SLOT + 1;    /* slots 1..7 again with the two depth buffers the other way round */
const UINT ZT_SLOT = Z2_SLOT + 7;    /* slot 0 again, for the other snapshot */
const UINT FIN_SLOT = ZT_SLOT + 1;   /* last step: 8 sets of 3, written anew each frame */
ID3D12Resource *s_objmv = nullptr, *s_objmv_for = nullptr; int s_objmv_srv = 0;   /* this frame's; what the descriptor shows */
int build_pipeline()
{
    if (s_pso_mv && s_heap) { if (g.backend != 2) build_fin(); return g.backend != 2 || build_fsr1(); }
    /* root: [0] 44 constants b0, [1] SRV t0, [2] UAVs u0..u2, [3] SRVs t1..t4, [4] SRV t5 (moving objects) */
    D3D12_DESCRIPTOR_RANGE r0 = {}; r0.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; r0.NumDescriptors = 1;
    D3D12_DESCRIPTOR_RANGE r1 = {}; r1.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; r1.NumDescriptors = 3;
    D3D12_DESCRIPTOR_RANGE r2 = {}; r2.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; r2.NumDescriptors = 4; r2.BaseShaderRegister = 1;
    D3D12_DESCRIPTOR_RANGE r3 = {}; r3.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; r3.NumDescriptors = 1; r3.BaseShaderRegister = 5;
    D3D12_ROOT_PARAMETER p[5] = {};
    p[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[4].DescriptorTable.NumDescriptorRanges = 1;
    p[4].DescriptorTable.pDescriptorRanges = &r3; p[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[0].Constants.Num32BitValues = 44;
    p[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[1].DescriptorTable.NumDescriptorRanges = 1;
    p[1].DescriptorTable.pDescriptorRanges = &r0; p[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[2].DescriptorTable.NumDescriptorRanges = 1;
    p[2].DescriptorTable.pDescriptorRanges = &r1; p[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    p[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[3].DescriptorTable.NumDescriptorRanges = 1;
    p[3].DescriptorTable.pDescriptorRanges = &r2; p[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC rsd = {}; rsd.NumParameters = 5; rsd.pParameters = p;
    D3D12_STATIC_SAMPLER_DESC ss = {};   /* s0: linear, clamp (FSR 1.0's gathers) */
    ss.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR; ss.AddressU = ss.AddressV = ss.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    ss.MaxLOD = D3D12_FLOAT32_MAX; ss.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER; ss.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    rsd.NumStaticSamplers = 1; rsd.pStaticSamplers = &ss;
    ID3DBlob *sig = nullptr, *err = nullptr;
    if (FAILED(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err))) {
        if (err) { fprintf(stderr, "[DLSS] root signature: %s%c", (const char*)err->GetBufferPointer(), 10); err->Release(); }
        return 0;
    }
    HRESULT hr = s_dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&s_rs));
    sig->Release();
    if (FAILED(hr)) return 0;
    const char* srcs[5] = { kCS, kCSDbg, kCSMerge, kCSBlit, kCSOverlay };
    const char* names[5] = { "dlss_mv", "dlss_dbg", "dlss_merge", "dlss_blit", "dlss_overlay" };
    ID3D12PipelineState** outs[5] = { &s_pso_mv, &s_pso_dbg, &s_pso_merge, &s_pso_blit, &s_pso_ovl };
    for (int k = 0; k < 5; k++) {
        ID3DBlob *cs = nullptr; err = nullptr;
        if (FAILED(D3DCompile(srcs[k], strlen(srcs[k]), names[k], nullptr, nullptr, "main", "cs_5_0",
                              D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &cs, &err))) {
            if (err) { fprintf(stderr, "[DLSS] shader: %s%c", (const char*)err->GetBufferPointer(), 10); err->Release(); }
            return 0;
        }
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {};
        pd.pRootSignature = s_rs; pd.CS.pShaderBytecode = cs->GetBufferPointer(); pd.CS.BytecodeLength = cs->GetBufferSize();
        hr = s_dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(outs[k]));
        cs->Release();
        if (FAILED(hr)) return 0;
    }
    if (g.backend == 2 && !build_fsr1()) return 0;
    D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = FIN_SLOT + 24;   /* 8.. FSR 1.0, 15.. overlays, then the moving objects */
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(s_dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&s_heap)))) return 0;
    s_heap_inc = s_dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    if (g.backend != 2) build_fin();
    return 1;
}

/* Buffers at the render size (DLSS's inputs, the HUD snapshots, last frame's depth) and DLSS's output at the
 * output size (the backbuffer). */
uint32_t s_res_ow = 0, s_res_oh = 0;
int ensure_resources()
{
    const uint32_t w = s_render_w, h = s_render_h, ow = s_out_w, oh = s_out_h;
    if (!w || !h || !ow || !oh) return 0;
    if (s_in && s_res_w == w && s_res_h == h && s_res_ow == ow && s_res_oh == oh) return 1;
    rsx_late_wait();   /* the previous frame may still use the old ones (RF_LATEWAIT) */
    release(s_in); release(s_out); release(s_mv); release(s_dz); release(s_hud); release(s_prev); release(s_pdz);
    s_csnap = 0;
    if (g.debug_mv == 3 || g.debug_mv == 4) {
        s_prev = make_tex(DXGI_FORMAT_R8G8B8A8_UNORM, w, h, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
        s_prev_st = D3D12_RESOURCE_STATE_COPY_DEST;
    }
    s_zviews = 0;   /* the views below overwrite two of z_views */
    const uint32_t zw = zdirect() ? 4 : w, zh = zdirect() ? 4 : h;
    s_pdz = make_tex(DXGI_FORMAT_R32_FLOAT, zw, zh, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    s_pdz_st = D3D12_RESOURCE_STATE_UNORDERED_ACCESS; s_zflip = 0;
    s_in  = make_tex(DXGI_FORMAT_R8G8B8A8_UNORM, w, h, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS | D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST);
    s_hud = make_tex(DXGI_FORMAT_R8G8B8A8_UNORM, w, h, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
    s_out = make_tex(DXGI_FORMAT_R8G8B8A8_UNORM, ow, oh, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    s_mv  = make_tex(DXGI_FORMAT_R16G16_FLOAT, w, h, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    s_dz  = make_tex(DXGI_FORMAT_R32_FLOAT, zw, zh, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    if (!s_in || !s_out || !s_mv || !s_dz || !s_hud || !s_pdz) return 0;
    s_in_st = s_hud_st = D3D12_RESOURCE_STATE_COPY_DEST; s_out_st = s_mv_st = s_dz_st = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    s_res_w = w; s_res_h = h; s_res_ow = ow; s_res_oh = oh;
    if (s_in_rtv) s_dev->CreateRenderTargetView(s_in, nullptr, s_in_rtv->GetCPUDescriptorHandleForHeapStart());
    for (int f = 0; f < 2; f++) {   /* slots 4, 5: the pre-HUD scene and the finished frame, read by the merge */
        D3D12_CPU_DESCRIPTOR_HANDLE c = s_heap->GetCPUDescriptorHandleForHeapStart(); if (f) c.ptr += (Z2_SLOT - 1) * (SIZE_T)s_heap_inc;
        D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
        sv.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
        c.ptr += 4 * (SIZE_T)s_heap_inc; s_dev->CreateShaderResourceView(s_in, &sv, c);
        c.ptr += s_heap_inc;             s_dev->CreateShaderResourceView(s_hud, &sv, c);
        c.ptr += s_heap_inc;             s_dev->CreateShaderResourceView(s_prev, &sv, c);   /* null views when off */
        sv.Format = DXGI_FORMAT_R32_FLOAT;
        c.ptr += s_heap_inc;             s_dev->CreateShaderResourceView(f ? s_dz : s_pdz, &sv, c);
    }
    /* overlays: per group u0, u1 (null), u2 = s_in, then t1 = before, t2 = after, t3, t4 (null) */
    for (int j = 0; j < RSX_DLSS_OVL_MAX; j++) {
        s_ov_have[j] = 0;
        for (int a = 0; a < 2; a++) {
            release(s_ov[j][a]);
            s_ov[j][a] = make_tex(DXGI_FORMAT_R8G8B8A8_UNORM, w, h, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
            s_ov_st[j][a] = D3D12_RESOURCE_STATE_COPY_DEST;
            if (!s_ov[j][a]) return 0;
        }
        D3D12_CPU_DESCRIPTOR_HANDLE c = s_heap->GetCPUDescriptorHandleForHeapStart(); c.ptr += (15 + 7 * (SIZE_T)j) * s_heap_inc;
        D3D12_UNORDERED_ACCESS_VIEW_DESC u = {}; u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D; u.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        for (int i = 0; i < 3; i++, c.ptr += s_heap_inc) s_dev->CreateUnorderedAccessView(i == 2 ? s_in : nullptr, nullptr, &u, c);
        D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
        sv.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
        for (int i = 0; i < 4; i++, c.ptr += s_heap_inc) s_dev->CreateShaderResourceView(i < 2 ? s_ov[j][i] : nullptr, &sv, c);
    }
    /* fixed UAV descriptors: slots 1..3 = mv, dz, out (slot 0 = the scene depth SRV, rewritten per frame) */
    D3D12_CPU_DESCRIPTOR_HANDLE c;
    D3D12_UNORDERED_ACCESS_VIEW_DESC u = {}; u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    for (int f = 0; f < 2; f++) {
        c = s_heap->GetCPUDescriptorHandleForHeapStart(); if (f) c.ptr += (Z2_SLOT - 1) * (SIZE_T)s_heap_inc;
        u.Format = DXGI_FORMAT_R16G16_FLOAT; c.ptr += s_heap_inc; s_dev->CreateUnorderedAccessView(s_mv, nullptr, &u, c);
        u.Format = DXGI_FORMAT_R32_FLOAT;    c.ptr += s_heap_inc; s_dev->CreateUnorderedAccessView(f ? s_pdz : s_dz, nullptr, &u, c);
        u.Format = DXGI_FORMAT_R8G8B8A8_UNORM; c.ptr += s_heap_inc; s_dev->CreateUnorderedAccessView(s_out, nullptr, &u, c);
    }
    if (g.backend == 2) {   /* 8..10 = u0..u2 with s_mid as the target, 11..14 = t1..t4 with s_mid as t1 */
        release(s_mid);
        s_mid = make_tex(DXGI_FORMAT_R8G8B8A8_UNORM, ow, oh, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        if (!s_mid) return 0;
        s_mid_st = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        c = s_heap->GetCPUDescriptorHandleForHeapStart(); c.ptr += 8 * (SIZE_T)s_heap_inc;
        u.Format = DXGI_FORMAT_R16G16_FLOAT; s_dev->CreateUnorderedAccessView(s_mv, nullptr, &u, c); c.ptr += s_heap_inc;
        u.Format = DXGI_FORMAT_R32_FLOAT;    s_dev->CreateUnorderedAccessView(s_dz, nullptr, &u, c); c.ptr += s_heap_inc;
        u.Format = DXGI_FORMAT_R8G8B8A8_UNORM; s_dev->CreateUnorderedAccessView(s_mid, nullptr, &u, c); c.ptr += s_heap_inc;
        D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
        sv.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
        for (int i = 0; i < 4; i++, c.ptr += s_heap_inc) s_dev->CreateShaderResourceView(i ? s_hud : s_mid, &sv, c);
    }
    fprintf(stderr, "%s buffers ready: render %ux%u, output %ux%u%c", TAG, w, h, ow, oh, 10);
    return 1;
}

void barrier(ID3D12GraphicsCommandList* cl, ID3D12Resource* r, D3D12_RESOURCE_STATES& cur, D3D12_RESOURCE_STATES to)
{
    if (cur == to) return;
    D3D12_RESOURCE_BARRIER b = {};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = r;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = cur; b.Transition.StateAfter = to;
    cl->ResourceBarrier(1, &b);
    cur = to;
}
void uav_barrier(ID3D12GraphicsCommandList* cl, ID3D12Resource* r)
{
    D3D12_RESOURCE_BARRIER b = {}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; b.UAV.pResource = r;
    cl->ResourceBarrier(1, &b);
}

/* 4x4 inverse (row-major, general) */
int invert4(const float* m, float* o)
{
    float inv[16];
    inv[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];
    double det = (double)m[0]*inv[0] + (double)m[1]*inv[4] + (double)m[2]*inv[8] + (double)m[3]*inv[12];
    if (!(fabs(det) > 1e-30)) return 0;
    const float id = (float)(1.0 / det);
    for (int i = 0; i < 16; i++) o[i] = inv[i] * id;
    return 1;
}

/* The upscaler: render size in, output size out. Quality mode = the user's DLSS_MODE / FSR_MODE when upscaling, else
 * DLAA / Native AA (also when upscaling was asked for but the render size ended up equal to the output, e.g. clamped
 * at 720p). */
int s_feat_mode = 0;
#ifdef PS3RECOMP_FFX
void ffx_message(uint32_t type, const wchar_t* m)
{
    static int n = 0;
    if (n++ < 40) fprintf(stderr, "[FSR] %s: %ls%c", type == FFX_API_MESSAGE_TYPE_ERROR ? "error" : "warning", m, 10);
}
const char* s_ffx_provider = "?";
int ffx_create()
{
    const int mode = upscaling() ? (g.up ? g.up : 1) : 0;
    if (s_ffx && s_feat_w == s_render_w && s_feat_h == s_render_h && s_feat_mode == mode) return 1;
    if (s_ffx) { rsx_late_wait(); p_ffxDestroy(&s_ffx, nullptr); s_ffx = nullptr; }
    ffxCreateBackendDX12Desc be = {};
    be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12; be.device = s_dev;
    ffxCreateContextDescUpscaleVersion ver = {};
    ver.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION; ver.version = FFX_UPSCALER_VERSION;
    ver.header.pNext = &be.header;
    ffxCreateContextDescUpscale cd = {};
    cd.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; cd.header.pNext = &ver.header;
    /* the game's colour is the finished, tone-mapped 8-bit image; depth is standard (0 near, 1 far) */
    cd.flags = FFX_UPSCALE_ENABLE_AUTO_EXPOSURE | FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE;
    cd.maxRenderSize.width = s_render_w; cd.maxRenderSize.height = s_render_h;
    cd.maxUpscaleSize.width = s_out_w; cd.maxUpscaleSize.height = s_out_h;
    cd.fpMessage = ffx_message;
    /* FSR_VERSION: a specific provider (by name, e.g. "3.1"), otherwise the loader's best one for this GPU */
    ffxOverrideVersion ov = {};
    {
        uint64_t cnt = 0;
        ffxQueryDescGetVersions q = {};
        q.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS; q.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
        q.device = s_dev; q.outputCount = &cnt;
        if (p_ffxQuery(nullptr, &q.header) == FFX_API_RETURN_OK && cnt > 0 && cnt < 32) {
            uint64_t ids[32] = {0}; const char* names[32] = {0};
            q.versionIds = ids; q.versionNames = names;
            if (p_ffxQuery(nullptr, &q.header) == FFX_API_RETURN_OK) {
                static int logged = 0;
                for (uint64_t i = 0; i < cnt && !logged; i++) fprintf(stderr, "[FSR] provider %llu: %s%c", (unsigned long long)i, names[i] ? names[i] : "?", 10);
                logged = 1;
                if (g.fsr_ver[0])
                    for (uint64_t i = 0; i < cnt; i++)
                        if (names[i] && strstr(names[i], g.fsr_ver)) {
                            ov.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION; ov.versionId = ids[i];
                            ov.header.pNext = cd.header.pNext; cd.header.pNext = &ov.header;
                            fprintf(stderr, "[FSR] FSR_VERSION=%s: using %s%c", g.fsr_ver, names[i], 10);
                            break;
                        }
            }
        }
    }
    const ffxReturnCode_t r = p_ffxCreate(&s_ffx, &cd.header, nullptr);
    if (r != FFX_API_RETURN_OK || !s_ffx) { fail("FSR context creation", r); s_ffx = nullptr; return 0; }
    ffxQueryGetProviderVersion pv = {};
    pv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    if (p_ffxQuery(&s_ffx, &pv.header) == FFX_API_RETURN_OK && pv.versionName) s_ffx_provider = pv.versionName;
    s_feat_w = s_render_w; s_feat_h = s_render_h; s_feat_mode = mode;
    fprintf(stderr, "[FSR] %s %ux%u -> %ux%u created (provider %s, sharpening %.2f)%c", kFsrName[mode], s_render_w, s_render_h,
            s_out_w, s_out_h, s_ffx_provider, g.fsr_sharp, 10);
    return 1;
}
#endif
#ifdef PS3RECOMP_NGX
int ngx_create(ID3D12GraphicsCommandList* cl)
{
    const int mode = upscaling() ? (g.up ? g.up : 1) : 0;
    if (s_feature && s_feat_w == s_render_w && s_feat_h == s_render_h && s_feat_mode == mode) return 1;
    rsx_late_wait();
    if (s_feature) { NVSDK_NGX_D3D12_ReleaseFeature(s_feature); s_feature = nullptr; }
    static const NVSDK_NGX_PerfQuality_Value pq[5] = { NVSDK_NGX_PerfQuality_Value_DLAA, NVSDK_NGX_PerfQuality_Value_MaxQuality,
        NVSDK_NGX_PerfQuality_Value_Balanced, NVSDK_NGX_PerfQuality_Value_MaxPerf, NVSDK_NGX_PerfQuality_Value_UltraPerformance };
    NVSDK_NGX_DLSS_Create_Params cp = {};
    cp.Feature.InWidth = s_render_w; cp.Feature.InHeight = s_render_h;
    cp.Feature.InTargetWidth = s_out_w; cp.Feature.InTargetHeight = s_out_h;
    cp.Feature.InPerfQualityValue = pq[mode];
    cp.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;
    if (g.preset) {   /* DLSS_PRESET: the same model for whichever mode is in use */
        NVSDK_NGX_Parameter_SetUI(s_params, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA, (unsigned)g.preset);
        NVSDK_NGX_Parameter_SetUI(s_params, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Quality, (unsigned)g.preset);
        NVSDK_NGX_Parameter_SetUI(s_params, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Balanced, (unsigned)g.preset);
        NVSDK_NGX_Parameter_SetUI(s_params, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Performance, (unsigned)g.preset);
        NVSDK_NGX_Parameter_SetUI(s_params, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraPerformance, (unsigned)g.preset);
    }
    NVSDK_NGX_Result r = NGX_D3D12_CREATE_DLSS_EXT(cl, 1, 1, &s_feature, s_params, &cp);
    if (NVSDK_NGX_FAILED(r)) { fail("DLSS feature creation", r); s_feature = nullptr; return 0; }
    s_feat_w = s_render_w; s_feat_h = s_render_h; s_feat_mode = mode;
    fprintf(stderr, "[DLSS] %s %ux%u -> %ux%u created (preset %s)%c", kModeName[mode], s_render_w, s_render_h,
            s_out_w, s_out_h, g.preset ? "set" : "default", 10);
    return 1;
}
#endif
int create_feature(ID3D12GraphicsCommandList* cl)
{
#ifdef PS3RECOMP_FFX
    if (g.backend) return ffx_create();
#endif
#ifdef PS3RECOMP_NGX
    if (!g.backend) return ngx_create(cl);
#endif
    (void)cl;
    return 0;
}

/* FSR also wants the camera's near / far planes and vertical field of view. The camera matrix (camera-relative world
 * -> D3D clip, row-major) is projection x rotation: its w row is the unit view direction (times w's scale), its z row
 * a * w-direction + b, its y row the vertical focal length. depth = (a d + b) / (lw d) -> 0 at near, 1 at far. */
void cam_planes(const float* m, float* nearp, float* farp, float* fov)
{
    const float lw = sqrtf(m[12] * m[12] + m[13] * m[13] + m[14] * m[14]);
    const float ly = sqrtf(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);
    if (lw < 1e-6f || ly < 1e-6f) return;
    const float a = (m[8] * m[12] + m[9] * m[13] + m[10] * m[14]) / lw, b = m[11];
    if (fabsf(a) > 1e-9f && fabsf(lw - a) > 1e-9f) {
        const float n = -b / a, f = b / (lw - a);
        if (n > 0.0f && f > n) { *nearp = n; *farp = f; }
    }
    *fov = 2.0f * atanf(lw / ly);
}

} // namespace

/* ======================================================================= C API */
extern "C" {

float rsx_dlss_render_ratio(void)
{
    cfg_load();
    return (g.mode && g.up > 0 && g.up < 5) ? ratio_of(g.up) : 1.0f;
}

static int watch_want(void);
void rsx_dlss_device_init(ID3D12Device* dev, uint32_t render_w, uint32_t render_h, uint32_t out_w, uint32_t out_h)
{
    cfg_load();
    if (dev) s_dev = dev;
    struct Latch { ~Latch() { s_watch = watch_want(); } } latch;   /* whichever way this ends */
    s_render_w = render_w; s_render_h = render_h;
    s_out_w = out_w ? out_w : render_w; s_out_h = out_h ? out_h : render_h;
    {   /* NVIDIA's guidance: texture LOD bias log2(render / output) - 1, and 8 x (output / render)^2 jitter phases */
        const float ratio = s_out_w ? (float)s_render_w / (float)s_out_w : 1.0f;
        if (!g.mipbias_set) g.mipbias = log2f(ratio) - (g.backend == 2 ? 0.0f : 1.0f);   /* FSR 1.0: no history to average the extra detail */
        const float ph = 8.0f / (ratio * ratio);
        s_jphases = ph > 64.0f ? 64u : ph < 16.0f ? 16u : (uint32_t)ceilf(ph);
    }
    if (g.probe) { s_pskip = g.probe; fprintf(stderr, "[DLSS] probe armed: frame after %d gameplay frames%c", g.probe, 10); }
    if (!g.mode || !dev || s_ngx_ok || s_ffx_ok || s_fsr1_ok || s_failed) return;
    if (g.backend == 2) {
        s_fsr1_ok = 1;
        fprintf(stderr, "[FSR1] ready: FSR 1.0 %s, render %ux%u -> output %ux%u, sharpness %.2f stops, mip bias %+.2f%s%c", kFsr1Name[g.up],
                s_render_w, s_render_h, s_out_w, s_out_h, g.fsr1_sharp, g.mipbias, upscaling() ? "" : " (nothing to enlarge: idle)", 10);
        return;
    }
    if (g.backend) {
#ifdef PS3RECOMP_FFX
        if (!ffx_load()) { fprintf(stderr, "[FSR] -- off%c", 10); s_failed = 1; return; }
        s_ffx_ok = 1;
        fprintf(stderr, "[FSR] ready: %s, render %ux%u -> output %ux%u, jitter %s (%u phases), motion vectors %s, mip bias %+.2f%c",
                kFsrName[upscaling() ? (g.up ? g.up : 1) : 0], s_render_w, s_render_h, s_out_w, s_out_h,
                g.jitter ? "on" : "off", s_jphases, g.mv ? "on" : "off", g.mipbias, 10);
#else
        fprintf(stderr, "[FSR] FSR=1, but this build has no AMD FSR (no fsr-sdk folder at build time) -- off%c", 10);
        s_failed = 1;
#endif
        return;
    }
#ifndef PS3RECOMP_NGX
    fprintf(stderr, "[DLSS] DLSS=1, but this build has no NVIDIA DLSS (no dlss-sdk folder at build time) -- off%c", 10);
    s_failed = 1;
    return;
#else
    /* NGX logs + scratch next to the game (cwd = infamous-recomp); the DLSS model DLL is looked up next to the
     * exe and in ..\..\dlss-sdk\lib\Windows_x86_64\rel (DLSS_DLL_DIR overrides). */
    static wchar_t data_dir[MAX_PATH], dll_dir[MAX_PATH], exe_dir[MAX_PATH];
    GetCurrentDirectoryW(MAX_PATH, data_dir);
    GetModuleFileNameW(nullptr, exe_dir, MAX_PATH);
    if (wchar_t* s = wcsrchr(exe_dir, L'\\')) *s = 0;
    const char* dd = getenv("DLSS_DLL_DIR");
    if (dd && *dd) MultiByteToWideChar(CP_ACP, 0, dd, -1, dll_dir, MAX_PATH);
    else _snwprintf(dll_dir, MAX_PATH, L"%ls\\..\\..\\dlss-sdk\\lib\\Windows_x86_64\\rel", exe_dir);
    static const wchar_t* paths[2]; paths[0] = dll_dir; paths[1] = exe_dir;
    NVSDK_NGX_FeatureCommonInfo fi = {};
    fi.PathListInfo.Path = paths; fi.PathListInfo.Length = 2;
    fi.LoggingInfo.MinimumLoggingLevel = NVSDK_NGX_LOGGING_LEVEL_OFF;
    static int up = 0;   /* 1 running, -1 not to be had: the menu can come back to DLSS later */
    if (up < 0) { s_failed = 1; return; }
    if (up > 0) {
        s_ngx_ok = 1;
        fprintf(stderr, "[DLSS] again: %s, render %ux%u -> output %ux%u, mip bias %+.2f%c", kModeName[upscaling() ? (g.up ? g.up : 1) : 0],
                s_render_w, s_render_h, s_out_w, s_out_h, g.mipbias, 10);
        return;
    }
    up = -1;
    NVSDK_NGX_Result r = NVSDK_NGX_D3D12_Init_with_ProjectID("7c3a1e52-2f4b-4d6e-9a8c-1b5d0f2e6a93",
        NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0", data_dir, dev, &fi, NVSDK_NGX_Version_API);
    if (NVSDK_NGX_FAILED(r)) { fail("NGX init", r); return; }
    r = NVSDK_NGX_D3D12_GetCapabilityParameters(&s_params);
    if (NVSDK_NGX_FAILED(r) || !s_params) { fail("NGX capability query", r); return; }
    int avail = 0, need_drv = 0; unsigned drv_maj = 0, drv_min = 0;
    NVSDK_NGX_Parameter_GetI(s_params, NVSDK_NGX_Parameter_SuperSampling_Available, &avail);
    NVSDK_NGX_Parameter_GetI(s_params, NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, &need_drv);
    NVSDK_NGX_Parameter_GetUI(s_params, NVSDK_NGX_Parameter_SuperSampling_MinDriverVersionMajor, &drv_maj);
    NVSDK_NGX_Parameter_GetUI(s_params, NVSDK_NGX_Parameter_SuperSampling_MinDriverVersionMinor, &drv_min);
    if (!avail) {
        fprintf(stderr, "[DLSS] DLSS is not available on this system%s (min driver %u.%u) -- off%c",
                need_drv ? ": the graphics driver is too old" : "", drv_maj, drv_min, 10);
        s_failed = 1; return;
    }
    s_ngx_ok = 1; up = 1;
    fprintf(stderr, "[DLSS] NGX ready: %s, render %ux%u -> output %ux%u, jitter %s (%u phases), motion vectors %s, mip bias %+.2f%c",
            kModeName[upscaling() ? (g.up ? g.up : 1) : 0], s_render_w, s_render_h, s_out_w, s_out_h,
            g.jitter ? "on" : "off", s_jphases, g.mv ? "on" : "off", g.mipbias, 10);
#endif
}

int rsx_dlss_active(void) { return (s_ngx_ok || s_ffx_ok || s_fsr1_ok) && !s_failed; }
static int collecting(void) { return s_watch || (rsx_dlss_active() && g.mv); }   /* camera and objects of every scene draw (g.mv is 0 for FSR 1.0) */
int rsx_dlss_watching(void) { return s_watch; }
int rsx_dlss_upscaling(void) { return rsx_dlss_active() && upscaling(); }
int rsx_dlss_probe_on(void) { cfg_load(); return g.probe && s_pstate < 2; }
float rsx_dlss_mip_bias(void) { cfg_load(); return (g.mode && !s_failed) ? g.mipbias : 0.0f; }

int rsx_dlss_draw_qualifies(int depth_test, uint32_t zeta_off, uint32_t zw, uint32_t zh, uint32_t rt_off,
                            uint32_t rt_w, uint32_t rt_h, uint32_t vp_w, uint32_t vp_h, uint32_t guest_w, uint32_t guest_h)
{
    if (!depth_test || !zeta_off) return 0;
    if (zw != guest_w || zh != guest_h) return 0;                         /* the full-size scene depth only */
    if (!rt_off) return 0;                  /* inFamous draws its scene off-screen; display-buffer draws are the HUD */
    if (rt_w != guest_w || rt_h != guest_h) return 0;                      /* no reduced-size passes */
    if (vp_w && vp_h && (vp_w != guest_w || vp_h != guest_h)) return 0;   /* no sub-viewport passes */
    return 1;
}

void rsx_dlss_jitter_ndc(float* dx, float* dy)
{
    if (!rsx_dlss_active() || !g.jitter || !s_render_w || !s_render_h) return;
    static thread_local struct { uint32_t k = 0xFFFFFFFFu, w = 0, h = 0; float x = 0, y = 0; } J;   /* the same for a whole frame */
    if (J.k != s_rec_jidx || J.w != s_render_w || J.h != s_render_h) {
        float jx, jy; jitter_px(s_rec_jidx, &jx, &jy);
        J.x = 2.0f * jx / (float)s_render_w; J.y = 2.0f * jy / (float)s_render_h;
        J.k = s_rec_jidx; J.w = s_render_w; J.h = s_render_h;
    }
    *dx += J.x;      /* geometry moves +jx px right ...  */
    *dy -= J.y;      /* ... and +jy px down (NDC y is up) */
}

void rsx_dlss_note_draw(const rsx_dlss_draw_info* di, int qualifies)
{
    if (!di) return;
    if (g.probe && s_pstate < 2) { static std::mutex mx; std::lock_guard<std::mutex> lk(mx); probe_draw(di, qualifies); }
    if (qualifies && collecting())
        cam_note(rec_here(), di->cuse, di->consts, di->vs_hash, di->fp_addr, di->vcount, di->posscale[2], di->posoffset[2]);
}
/* The same without the probe, which needs the whole draw. */
void rsx_dlss_note_scene_draw(const uint32_t* cuse, const float* consts, uint32_t vs_hash, uint32_t fp_addr, uint32_t vcount, float zs, float zo)
{
    if (collecting()) cam_note(rec_here(), cuse, consts, vs_hash, fp_addr, vcount, zs, zo);
}

/* Every draw, also one that re-uses the constants of the draw before it (note_draw does not see those). */
void rsx_dlss_note_index(uint32_t rec_index, int qualifies, uint32_t zeta_off, int composite_like)
{
    if (!qualifies && !composite_like) return;
    RecT& R = rec_here();
    if (!qualifies) { R.comp.push_back(rec_index); return; }
    R.qualifying++;
    if (rec_index + 1u > R.last_q) R.last_q = rec_index + 1u;
    for (auto& z : R.zeta) if (z.first == zeta_off) { z.second++; return; }
    R.zeta.push_back({ zeta_off, 1u });
}

void rsx_dlss_note_overlay(uint32_t rec_index) { rec_here().ovl.push_back(rec_index); }

void rsx_dlss_note_many(uint32_t n, uint32_t last_index, uint32_t zeta_off)
{
    RecT& R = rec_here();
    R.qualifying += n;
    if (last_index + 1u > R.last_q) R.last_q = last_index + 1u;
    for (auto& z : R.zeta) if (z.first == zeta_off) { z.second += n; return; }
    R.zeta.push_back({ zeta_off, n });
}

/* v243K: 1 when DLSS / FSR or the probe is configured; the backend skips all per-draw hooks otherwise. */
int rsx_dlss_hooks_on(void) { cfg_load(); return ((g.mode && (g.backend != 2 || rsx_dlss_hud_native())) || g.probe || s_watch) ? 1 : 0; }   /* FSR 1.0: only to know where the scene ends */

void rsx_dlss_handoff(int present)
{
    if (!rsx_dlss_hooks_on()) return;   /* v243K: nothing was recorded */
    /* join what the recording threads saw (all idle now). Record indices grow in stream order whichever thread wrote
     * them. The composite: after the frame's scene, the first opaque full-screen triangle/quad on the display buffer
     * without depth test. In inFamous it applies the post-processing; everything after it is the HUD. */
    uint32_t last = 0, comp = 0xFFFFFFFFu, best = 0, bz = 0;
    std::vector<std::pair<uint32_t, uint32_t>> zv;
    for (RecT* R : s_recs) {
        s_rec.qualifying += R->qualifying; R->qualifying = 0;
        if (R->last_q > last) last = R->last_q;
        R->last_q = 0;
        for (const auto& z : R->zeta) {
            size_t i = 0; while (i < zv.size() && zv[i].first != z.first) i++;
            if (i == zv.size()) zv.push_back(z); else zv[i].second += z.second;
        }
        if (present) R->zeta.clear();
    }
    for (RecT* R : s_recs) {
        if (s_rec.qualifying) for (uint32_t c : R->comp) if (c >= last && c < comp) comp = c;
        R->comp.clear();
    }
    if (last) s_rec.last_q = last - 1u;
    s_rec.composite = comp;
    s_rec.novl = 0;
    if (comp != 0xFFFFFFFFu || s_rec.comp_done) {
        for (RecT* R : s_recs) for (uint32_t c : R->ovl)
            if ((comp == 0xFFFFFFFFu || c > comp) && s_rec.novl < 16) s_rec.ovl[s_rec.novl++] = c;
        std::sort(s_rec.ovl, s_rec.ovl + s_rec.novl);
        s_rec.comp_done = 1;
    }
    for (RecT* R : s_recs) R->ovl.clear();
    if (present && collecting()) cam_finish(s_rec);
    s_exec = s_rec;
    for (const auto& v : zv) if (v.second > best || (v.second == best && v.first < bz)) { best = v.second; bz = v.first; }
    s_exec.zeta = bz;
    if (rsx_dlss_active() && g.jitter) jitter_px(s_rec_jidx, &s_exec.jx, &s_exec.jy);
    else s_exec.jx = s_exec.jy = 0.0f;
    s_rec.last_q = 0xFFFFFFFFu;          /* record indices restart with the next batch */
    s_rec.composite = 0xFFFFFFFFu; s_rec.novl = 0;
    if (present) {
        s_rec_jidx++;
        s_rec = Batch();
    }
}

uint32_t rsx_dlss_exec_zeta(void) { return s_exec.zeta; }
int rsx_dlss_exec_cam(float* m16) { memcpy(m16, s_exec.cam, 64); return s_exec.cam_valid; }
uint32_t rsx_dlss_exec_last_scene_draw(void) { return (rsx_dlss_active() && g.backend != 2) || s_watch ? s_exec.last_q : 0xFFFFFFFFu; }
uint32_t rsx_dlss_exec_composite_draw(void) { return rsx_dlss_active() && (g.backend == 2 ? rsx_dlss_hud_native() : !s_watch) ? s_exec.composite : 0xFFFFFFFFu; }
int rsx_dlss_exec_overlays(const uint32_t** idx)
{
    /* DLSS_OVERLAY=0: off (full-screen overlays count as HUD, as before); =<file>: its first character, read twice a second (test) */
    static int on = -1; static const char* file = nullptr; static uint64_t t0 = 0;
    if (on < 0) { const char* e = getenv("DLSS_OVERLAY"); on = !(e && !strcmp(e, "0")); if (e && strlen(e) > 1) file = e; }
    if (file && GetTickCount64() - t0 > 500) { t0 = GetTickCount64(); if (FILE* f = fopen(file, "rb")) { on = fgetc(f) != '0'; fclose(f); } }
    *idx = s_exec.ovl; return on && rsx_dlss_active() && g.backend != 2 && !s_watch ? s_exec.novl : 0;
}

/* The render-size colour snapshots must match the render size DLSS was set up for. */
static int capture_ok(ID3D12Resource* src, const char* what)
{
    const D3D12_RESOURCE_DESC d = src->GetDesc();
    if (d.Format != DXGI_FORMAT_R8G8B8A8_UNORM) {
        static int n = 0; if (n++ < 2) fprintf(stderr, "[DLSS] %s format %d is not RGBA8 -- not used%c", what, (int)d.Format, 10);
        return 0;
    }
    if ((uint32_t)d.Width != s_render_w || d.Height != s_render_h) {
        static int n = 0; if (n++ < 2) fprintf(stderr, "[DLSS] %s is %ux%u, not the render size %ux%u -- not used%c", what,
                                               (uint32_t)d.Width, d.Height, s_render_w, s_render_h, 10);
        return 0;
    }
    return build_pipeline() && ensure_resources();
}

void rsx_dlss_capture_color(ID3D12GraphicsCommandList* cl, ID3D12Resource* src, uint32_t* state)
{
    if (!rsx_dlss_active() || g.backend == 2 || !cl || !src || !state) return;
    if (!capture_ok(src, "display buffer")) return;
    D3D12_RESOURCE_STATES st = (D3D12_RESOURCE_STATES)*state;
    const D3D12_RESOURCE_STATES orig = st;
    barrier(cl, src, st, D3D12_RESOURCE_STATE_COPY_SOURCE);
    barrier(cl, s_in, s_in_st, D3D12_RESOURCE_STATE_COPY_DEST);
    cl->CopyResource(s_in, src);
    barrier(cl, src, st, orig);
    *state = (uint32_t)st;
    s_csnap = 1;
    for (int& h : s_ov_have) h = 0;
}

void rsx_dlss_capture_overlay(ID3D12GraphicsCommandList* cl, ID3D12Resource* src, uint32_t* state, int j, int after)
{
    if (!rsx_dlss_active() || !cl || !src || !state || j < 0 || j >= RSX_DLSS_OVL_MAX || !s_csnap || s_ov_have[j] != after) return;
    if (!capture_ok(src, "display buffer") || !s_ov[j][after]) return;
    D3D12_RESOURCE_STATES st = (D3D12_RESOURCE_STATES)*state;
    const D3D12_RESOURCE_STATES orig = st;
    barrier(cl, src, st, D3D12_RESOURCE_STATE_COPY_SOURCE);
    barrier(cl, s_ov[j][after], s_ov_st[j][after], D3D12_RESOURCE_STATE_COPY_DEST);
    cl->CopyResource(s_ov[j][after], src);
    barrier(cl, src, st, orig);
    *state = (uint32_t)st;
    s_ov_have[j] = after + 1;
}

static int s_fsnap = 0;   /* upscaling: the finished frame (render size, with the HUD) taken into s_hud for this present */
void rsx_dlss_capture_finished(ID3D12GraphicsCommandList* cl, ID3D12Resource* src)
{
    if (!rsx_dlss_upscaling() || !cl || !src) return;
    if (!capture_ok(src, "finished frame")) return;
    barrier(cl, s_hud, s_hud_st, D3D12_RESOURCE_STATE_COPY_DEST);
    cl->CopyResource(s_hud, src);   /* src: COPY_SOURCE (the caller's) */
    s_fsnap = 1;
}

/* The two snapshots' descriptors: this frame's (t0) and last frame's (t4), both ways round. */
static void z_views()
{
    if (s_zviews) return;
    rsx_late_wait();
    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {}; sv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
    const UINT now[2] = { 0, ZT_SLOT }, last[2] = { Z2_SLOT - 1 + 7, 7 };
    ID3D12Resource* const z[2] = { s_zi ? s_zother : s_zcopy, s_zi ? s_zcopy : s_zother };
    for (int i = 0; i < 2; i++) for (int j = 0; j < 2; j++) {
        D3D12_CPU_DESCRIPTOR_HANDLE c = s_heap->GetCPUDescriptorHandleForHeapStart(); c.ptr += (j ? last[i] : now[i]) * (SIZE_T)s_heap_inc;
        s_dev->CreateShaderResourceView(z[i], &sv, c);
    }
    s_zviews = 1;
}
static ID3D12Resource* s_srv_for = nullptr;   /* the surface heap slot 0 describes; a new one can get the address of the one just released */
void rsx_dlss_capture_depth(ID3D12GraphicsCommandList* cl, ID3D12Resource* z, uint32_t* zstate)
{
    if ((!rsx_dlss_active() && !s_watch) || !cl || !z || !zstate) return;
    if (s_watch && s_hd_gtaken) { s_zsnap = s_hd_snap = 1; return; }   /* the depth from before the glass serves both purposes */
    const D3D12_RESOURCE_DESC d = z->GetDesc();
    const bool two = zdirect() && !s_watch;   /* last frame's depth is for the upscaler */
    if (!s_zcopy || s_zc_w != (uint32_t)d.Width || s_zc_h != d.Height) {
        if (s_zcopy) rsx_late_wait();
        release(s_zcopy); release(s_zother); s_srv_for = nullptr; s_zi = s_zviews = 0;
        s_zother = make_tex(DXGI_FORMAT_R24G8_TYPELESS, two ? (uint32_t)d.Width : 4, two ? d.Height : 4, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
                            D3D12_RESOURCE_STATE_DEPTH_WRITE);
        s_zother_st = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        if (!s_zother) { fail("depth snapshot buffer", 0); return; }
        s_zcopy = make_tex(DXGI_FORMAT_R24G8_TYPELESS, (uint32_t)d.Width, d.Height, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
                           D3D12_RESOURCE_STATE_DEPTH_WRITE);
        if (!s_zcopy) { fail("depth snapshot buffer", 0); return; }
        s_zcopy_st = D3D12_RESOURCE_STATE_DEPTH_WRITE; s_zc_w = (uint32_t)d.Width; s_zc_h = d.Height;
    }
    if (two && !s_zsnap) {   /* the first snapshot of a frame goes into the older of the two */
        ID3D12Resource* const t = s_zcopy; s_zcopy = s_zother; s_zother = t;
        const D3D12_RESOURCE_STATES ts = s_zcopy_st; s_zcopy_st = s_zother_st; s_zother_st = ts; s_zi ^= 1;
    }
    D3D12_RESOURCE_STATES st = (D3D12_RESOURCE_STATES)*zstate;
    const D3D12_RESOURCE_STATES orig = st;
    barrier(cl, z, st, D3D12_RESOURCE_STATE_COPY_SOURCE);
    barrier(cl, s_zcopy, s_zcopy_st, D3D12_RESOURCE_STATE_COPY_DEST);
    cl->CopyResource(s_zcopy, z);
    barrier(cl, z, st, orig);
    *zstate = (uint32_t)st;
    s_zsnap = 1; s_hd_snap = 1;
}

} // extern "C"

PORT_LOCAL_NS {
int s_hist_ok = 0;   /* DLSS history belongs to an unbroken run of gameplay frames */
int s_last_reset = 1; float s_last_dt = 16.6f;   /* this frame's upscaler reset flag and frame time, for frame generation */

void bind_compute(ID3D12GraphicsCommandList* cl, const float* k)
{
    ID3D12DescriptorHeap* heaps[] = { s_heap };
    cl->SetDescriptorHeaps(1, heaps);
    cl->SetComputeRootSignature(s_rs);
    cl->SetComputeRoot32BitConstants(0, 44, k, 0);
    D3D12_GPU_DESCRIPTOR_HANDLE g0 = s_heap->GetGPUDescriptorHandleForHeapStart(), g1 = g0, g4 = g0;
    if (zdirect() ? s_zi : s_zflip) { if (zdirect()) g0.ptr += ZT_SLOT * (UINT64)s_heap_inc; g1.ptr += (Z2_SLOT - 1) * (UINT64)s_heap_inc; g4 = g1; }
    g1.ptr += s_heap_inc; g4.ptr += 4 * (UINT64)s_heap_inc;
    cl->SetComputeRootDescriptorTable(1, g0);
    cl->SetComputeRootDescriptorTable(2, g1);
    cl->SetComputeRootDescriptorTable(3, g4);
    g0 = s_heap->GetGPUDescriptorHandleForHeapStart(); g0.ptr += OM_SLOT * (UINT64)s_heap_inc; cl->SetComputeRootDescriptorTable(4, g0);
}

void out_to_backbuffer(ID3D12GraphicsCommandList* cl, ID3D12Resource* bb)
{
    D3D12_RESOURCE_STATES bb_st = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier(cl, s_out, s_out_st, D3D12_RESOURCE_STATE_COPY_SOURCE);
    barrier(cl, bb, bb_st, D3D12_RESOURCE_STATE_COPY_DEST);
    cl->CopyResource(bb, s_out);
    barrier(cl, bb, bb_st, D3D12_RESOURCE_STATE_RENDER_TARGET);
}

/* The last step (kFin) into the backbuffer (in RENDER_TARGET); fin = the display buffer, in PIXEL_SHADER_RESOURCE. */
void draw_fin(ID3D12GraphicsCommandList* cl, int v, ID3D12Resource* fin, D3D12_CPU_DESCRIPTOR_HANDLE rtv)
{
    static UINT turn = 0; const UINT at = FIN_SLOT + 3 * (turn++ & 7u);
    D3D12_SHADER_RESOURCE_VIEW_DESC sv = {}; sv.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
    D3D12_CPU_DESCRIPTOR_HANDLE c = s_heap->GetCPUDescriptorHandleForHeapStart(); c.ptr += at * (SIZE_T)s_heap_inc;
    ID3D12Resource* const t[3] = { s_out, s_in, fin };
    for (int i = 0; i < 3; i++, c.ptr += s_heap_inc) s_dev->CreateShaderResourceView(t[i], &sv, c);
    barrier(cl, s_out, s_out_st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    barrier(cl, s_in, s_in_st, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    ID3D12DescriptorHeap* heaps[] = { s_heap }; cl->SetDescriptorHeaps(1, heaps);
    cl->SetGraphicsRootSignature(s_fin_rs); cl->SetPipelineState(s_fin_pso[v]);
    const float k[4] = { (float)s_render_w, (float)s_render_h, (float)s_out_w, (float)s_out_h };
    cl->SetGraphicsRoot32BitConstants(0, 4, k, 0);
    D3D12_GPU_DESCRIPTOR_HANDLE gt = s_heap->GetGPUDescriptorHandleForHeapStart(); gt.ptr += at * (UINT64)s_heap_inc;
    cl->SetGraphicsRootDescriptorTable(1, gt);
    D3D12_VIEWPORT vp = { 0, 0, (float)s_out_w, (float)s_out_h, 0, 1 }; D3D12_RECT sc = { 0, 0, (LONG)s_out_w, (LONG)s_out_h };
    cl->RSSetViewports(1, &vp); cl->RSSetScissorRects(1, &sc); cl->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); cl->DrawInstanced(3, 1, 0, 0);
}

/* Upscaling without DLSS this frame: the finished frame enlarged into the backbuffer. */
void upscale_fallback(ID3D12GraphicsCommandList* cl, ID3D12Resource* bb)
{
    if (!s_fsnap || !build_pipeline() || !ensure_resources()) return;
    float k[44] = {0};
    k[32] = (float)s_render_w; k[33] = (float)s_render_h; k[40] = (float)s_out_w; k[41] = (float)s_out_h;
    barrier(cl, s_hud, s_hud_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    barrier(cl, s_out, s_out_st, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    bind_compute(cl, k);
    cl->SetPipelineState(s_pso_blit);
    cl->Dispatch((s_out_w + 7) / 8, (s_out_h + 7) / 8, 1);
    uav_barrier(cl, s_out);
    out_to_backbuffer(cl, bb);
}

/* FSR 1.0: the finished frame enlarged (EASU) and sharpened (RCAS) into the backbuffer. Menus and videos too. */
int fsr1_frame(ID3D12GraphicsCommandList* cl, ID3D12Resource* bb)
{
    if (!s_fsnap) return 0;
    if (!build_pipeline() || !ensure_resources()) { fail("FSR 1.0 resources", 0); return 0; }
    float k[44] = {0};
    k[32] = (float)s_render_w; k[33] = (float)s_render_h; k[40] = (float)s_out_w; k[41] = (float)s_out_h; k[42] = g.fsr1_sharp;
    bind_compute(cl, k);
    D3D12_GPU_DESCRIPTOR_HANDLE g8 = s_heap->GetGPUDescriptorHandleForHeapStart(), g11 = g8, g1 = g8;
    g8.ptr += 8 * (UINT64)s_heap_inc; g11.ptr += 11 * (UINT64)s_heap_inc; g1.ptr += s_heap_inc;
    barrier(cl, s_hud, s_hud_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    barrier(cl, s_mid, s_mid_st, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    cl->SetComputeRootDescriptorTable(2, g8);
    cl->SetPipelineState(s_pso_easu);
    cl->Dispatch((s_out_w + 7) / 8, (s_out_h + 7) / 8, 1);
    barrier(cl, s_mid, s_mid_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    barrier(cl, s_out, s_out_st, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    cl->SetComputeRootDescriptorTable(2, g1);
    cl->SetComputeRootDescriptorTable(3, g11);
    cl->SetPipelineState(s_pso_rcas);
    cl->Dispatch((s_out_w + 7) / 8, (s_out_h + 7) / 8, 1);
    out_to_backbuffer(cl, bb);
    return 1;
}

static int s_native = 0;   /* the HUD comes later, drawn onto the backbuffer at its own size (rsx_hudnative.h): nothing to merge */
/* One DLSS frame into the backbuffer. Returns 0 when DLSS did not run (nothing written to the backbuffer). */
int dlss_frame(ID3D12GraphicsCommandList* cl, ID3D12Resource* bb, ID3D12Resource* fin, D3D12_CPU_DESCRIPTOR_HANDLE rtv)
{
    const bool up = upscaling();
    const uint32_t w = s_render_w, h = s_render_h, ow = s_out_w, oh = s_out_h;
    if (s_exec.qualifying < 50) { s_hist_ok = 0; s_zsnap = 0; return 0; }   /* menus, loading screens, video */
    if (!s_zsnap || !s_zcopy) {
        static int n = 0; if (n++ < 3) fprintf(stderr, "[DLSS] no scene depth snapshot this frame -- skipped%c", 10);
        s_hist_ok = 0; return 0;
    }
    if (up && !s_fsnap && !fin && !s_native) { s_hist_ok = 0; return 0; }   /* no finished frame to merge the HUD from */
    s_zsnap = 0;
    ID3D12Resource* const zs = s_zcopy;
    if (!build_pipeline() || !ensure_resources()) { fail("DLSS resources", 0); return 0; }
    ID3D12Resource* const omv = s_objmv; s_objmv = nullptr;
    if (!s_objmv_srv || (omv && s_objmv_for != omv)) {   /* the buffer is made anew only with the render size: rarely */
        if (s_objmv_srv) rsx_late_wait();
        D3D12_SHADER_RESOURCE_VIEW_DESC sv = {}; sv.Format = DXGI_FORMAT_R16G16_FLOAT; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
        D3D12_CPU_DESCRIPTOR_HANDLE c = s_heap->GetCPUDescriptorHandleForHeapStart(); c.ptr += OM_SLOT * (SIZE_T)s_heap_inc;
        s_dev->CreateShaderResourceView(omv, &sv, c); s_objmv_srv = 1;
        /* held while the descriptor shows it: a new buffer otherwise gets the address of the old one (every time, measured) and passes
         * for it, and the GPU reads freed memory: hang on a live switch to DLSS Quality, 2026-12-26 */
        if (omv) omv->AddRef();
        if (s_objmv_for) s_objmv_for->Release();
        s_objmv_for = omv;
    }
    if (!create_feature(cl)) return 0;

    /* 1. colour: the pre-HUD scene (taken right after the composite) + the finished frame for the HUD merge; without
     *    that snapshot, the finished frame itself (the HUD then goes through DLSS too). DLAA takes the finished frame
     *    from the backbuffer; upscaling took it from the display buffer (rsx_dlss_capture_finished). */
    rsx_gq_step(23);
    const int merge = s_csnap;
    s_csnap = 0;
    if (s_native) {
    } else if (fin) {   /* the finished frame is read where it is */
        if (!merge) {
            D3D12_RESOURCE_STATES fst = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            barrier(cl, fin, fst, D3D12_RESOURCE_STATE_COPY_SOURCE);
            barrier(cl, s_in, s_in_st, D3D12_RESOURCE_STATE_COPY_DEST);
            cl->CopyResource(s_in, fin);
            barrier(cl, fin, fst, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            static int n = 0; if (n++ < 3) fprintf(stderr, "[DLSS] no pre-HUD snapshot this frame -- HUD included%c", 10);
        }
    } else if (up) {
        if (!merge) {
            barrier(cl, s_hud, s_hud_st, D3D12_RESOURCE_STATE_COPY_SOURCE);
            barrier(cl, s_in, s_in_st, D3D12_RESOURCE_STATE_COPY_DEST);
            cl->CopyResource(s_in, s_hud);
            static int n = 0; if (n++ < 3) fprintf(stderr, "[DLSS] no pre-HUD snapshot this frame -- HUD included%c", 10);
        }
        barrier(cl, s_hud, s_hud_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    } else {
        D3D12_RESOURCE_STATES bb_st = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier(cl, bb, bb_st, D3D12_RESOURCE_STATE_COPY_SOURCE);
        if (merge) {
            barrier(cl, s_hud, s_hud_st, D3D12_RESOURCE_STATE_COPY_DEST);
            cl->CopyResource(s_hud, bb);
            barrier(cl, s_hud, s_hud_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        } else {
            barrier(cl, s_in, s_in_st, D3D12_RESOURCE_STATE_COPY_DEST);
            cl->CopyResource(s_in, bb);
            static int n = 0; if (n++ < 3) fprintf(stderr, "[DLSS] no pre-HUD snapshot this frame -- HUD included%c", 10);
        }
        barrier(cl, bb, bb_st, D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
    if (merge) {   /* full-screen overlays drawn with the HUD (dark corners): part of the scene, not of the HUD */
        const float k0[44] = { 0 }; int bound = 0;
        for (int j = 0; j < RSX_DLSS_OVL_MAX; j++) {
            if (s_ov_have[j] != 2) continue;
            if (!bound) {
                float kk[44]; memcpy(kk, k0, sizeof kk); kk[32] = (float)w; kk[33] = (float)h; kk[40] = (float)ow; kk[41] = (float)oh;
                bind_compute(cl, kk); cl->SetPipelineState(s_pso_ovl); bound = 1;
                barrier(cl, s_in, s_in_st, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            } else uav_barrier(cl, s_in);
            for (int a = 0; a < 2; a++) barrier(cl, s_ov[j][a], s_ov_st[j][a], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            D3D12_GPU_DESCRIPTOR_HANDLE gu = s_heap->GetGPUDescriptorHandleForHeapStart(), gs = gu;
            gu.ptr += (15 + 7 * (UINT64)j) * s_heap_inc; gs.ptr += (18 + 7 * (UINT64)j) * s_heap_inc;
            cl->SetComputeRootDescriptorTable(2, gu); cl->SetComputeRootDescriptorTable(3, gs);
            cl->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
            { static int n = 0; if (n++ == 0) fprintf(stderr, "%s full-screen overlay (dark corners) smoothed with the scene%c", TAG, 10); }
        }
        if (bound) uav_barrier(cl, s_in);
    }
    for (int& hv : s_ov_have) hv = 0;
    barrier(cl, s_in, s_in_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

    rsx_gq_step(24);
    /* 2. depth copy + motion vectors (render size) */
    barrier(cl, zs, s_zcopy_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    barrier(cl, s_mv, s_mv_st, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    barrier(cl, s_dz, s_dz_st, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    if (zdirect()) z_views();
    else {   /* the previous frame's command list may still read this descriptor: rewrite it only for a new surface */
        if (s_srv_for != zs) {
            rsx_late_wait();
            D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
            sv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
            s_dev->CreateShaderResourceView(zs, &sv, s_heap->GetCPUDescriptorHandleForHeapStart());
            s_srv_for = zs;
        }
    }
    float k[44] = {0};
    int mv_on = 0, cut = 0;
    if (g.mv) {
        const float* d = s_exec.delta;
        if (!s_exec.cam_valid || !s_exec.delta_valid || d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 1000.0f * 1000.0f) cut = 1;
        float inv[16];
        if (!cut && s_prev_cam_valid && s_hist_ok && invert4(s_exec.cam, inv)) {
            /* previous camera x translate(delta): camera-relative position now -> camera-relative position then */
            float pv[16]; memcpy(pv, s_prev_cam, 64);
            for (int r = 0; r < 4; r++) pv[r * 4 + 3] += s_prev_cam[r * 4 + 0] * d[0] + s_prev_cam[r * 4 + 1] * d[1] + s_prev_cam[r * 4 + 2] * d[2];
            memcpy(k, inv, 64); memcpy(k + 16, pv, 64); mv_on = 1;
        }
    }
    k[32] = (float)w; k[33] = (float)h; k[34] = s_exec.jx; k[35] = s_exec.jy;
    k[36] = mv_on ? (g.mvfix ? 2.0f : 1.0f) : 0.0f; k[37] = (float)g.debug_mv; k[38] = s_prev_jx; k[39] = s_prev_jy;
    k[40] = (float)ow; k[41] = (float)oh; k[42] = omv ? 1.0f : 0.0f; k[43] = zdirect() ? 1.0f : 0.0f;
    if (zdirect()) barrier(cl, s_zother, s_zother_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    barrier(cl, s_pdz, s_pdz_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);   /* last frame's depth */
    bind_compute(cl, k);
    cl->SetPipelineState(s_pso_mv);
    cl->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
    uav_barrier(cl, s_mv); uav_barrier(cl, s_dz);
    barrier(cl, s_mv, s_mv_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    barrier(cl, s_dz, s_dz_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

    /* 3. the upscaler (DLSS or FSR): render size in, output size out. Both take motion vectors in render pixels,
     *    pointing from this frame to the last one, and the jitter in pixels as applied to the projection. */
    rsx_gq_step(25);
    barrier(cl, s_out, s_out_st, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    const int reset = (s_hist_ok && !cut) ? 0 : 1;   /* new run of gameplay frames, or a camera cut */
    float dt_ms;
    {   static LARGE_INTEGER f, t0; LARGE_INTEGER t; QueryPerformanceCounter(&t);
        if (!f.QuadPart) QueryPerformanceFrequency(&f);
        dt_ms = t0.QuadPart ? (float)((double)(t.QuadPart - t0.QuadPart) * 1000.0 / (double)f.QuadPart) : 16.6f;
        t0 = t; }
#ifdef PS3RECOMP_FFX
    if (g.backend) {
        float nearp = 10.0f, farp = 100000.0f, fov = 1.0f;
        if (s_exec.cam_valid) cam_planes(s_exec.cam, &nearp, &farp, &fov);
        { static int n = 0; if (n++ == 0) fprintf(stderr, "[FSR] camera: near %.3f, far %.1f, vertical fov %.1f deg%c", nearp, farp, fov * 57.29578f, 10); }
        ffxDispatchDescUpscale d = {};
        d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
        d.commandList = cl;
        d.color = ffxApiGetResourceDX12(s_in, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        d.depth = ffxApiGetResourceDX12(s_dz, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        d.motionVectors = ffxApiGetResourceDX12(s_mv, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        d.output = ffxApiGetResourceDX12(s_out, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
        d.jitterOffset.x = g.jsign * s_exec.jx; d.jitterOffset.y = g.jsign * s_exec.jy;
        d.motionVectorScale.x = 1.0f; d.motionVectorScale.y = 1.0f;
        d.renderSize.width = w; d.renderSize.height = h;
        d.upscaleSize.width = ow; d.upscaleSize.height = oh;
        d.enableSharpening = g.fsr_sharp > 0.0f; d.sharpness = g.fsr_sharp;
        d.frameTimeDelta = dt_ms; d.preExposure = 1.0f; d.reset = reset != 0;
        d.cameraNear = nearp; d.cameraFar = farp; d.cameraFovAngleVertical = fov;
        d.viewSpaceToMetersFactor = 0.01f;   /* the game works in centimetres */
        d.flags = FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB;
        const ffxReturnCode_t r = p_ffxDispatch(&s_ffx, &d.header);
        if (r != FFX_API_RETURN_OK) {
            static int n = 0; if (n++ < 5) fprintf(stderr, "[FSR] dispatch failed (%u)%c", (unsigned)r, 10);
            s_hist_ok = 0;
            return 0;
        }
    }
#endif
#ifdef PS3RECOMP_NGX
    if (!g.backend) {
        NVSDK_NGX_D3D12_DLSS_Eval_Params ep = {};
        ep.Feature.pInColor = s_in; ep.Feature.pInOutput = s_out;
        ep.pInDepth = zdirect() ? zs : s_dz; ep.pInMotionVectors = s_mv;
        ep.InJitterOffsetX = g.jsign * s_exec.jx; ep.InJitterOffsetY = g.jsign * s_exec.jy;
        ep.InRenderSubrectDimensions.Width = w; ep.InRenderSubrectDimensions.Height = h;
        ep.InReset = reset;
        ep.InMVScaleX = 1.0f; ep.InMVScaleY = 1.0f;
        ep.InFrameTimeDeltaInMsec = dt_ms;
        NVSDK_NGX_Result r = NGX_D3D12_EVALUATE_DLSS_EXT(cl, s_feature, s_params, &ep);
        if (NVSDK_NGX_FAILED(r)) {
            static int n = 0; if (n++ < 5) fprintf(stderr, "[DLSS] evaluate failed (0x%X)%c", (unsigned)r, 10);
            s_hist_ok = 0;
            return 0;
        }
    }
#endif
#ifdef PS3RECOMP_FFX_FG
    s_hudless_ok = 0;
    if (s_fg && merge) {   /* frame generation: the upscaled image before the HUD, so it can keep the HUD undistorted */
        if (!s_hudless) {
            s_hudless = make_tex(DXGI_FORMAT_R8G8B8A8_UNORM, ow, oh, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST);
            s_hudless_st = D3D12_RESOURCE_STATE_COPY_DEST;
        }
        if (s_hudless) {
            barrier(cl, s_out, s_out_st, D3D12_RESOURCE_STATE_COPY_SOURCE);
            barrier(cl, s_hudless, s_hudless_st, D3D12_RESOURCE_STATE_COPY_DEST);
            cl->CopyResource(s_hudless, s_out);
            barrier(cl, s_hudless, s_hudless_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            barrier(cl, s_out, s_out_st, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            s_hudless_ok = 1;
        }
    }
#endif
    rsx_gq_step(26);
    if ((merge && !fin && !s_native) || g.debug_mv) bind_compute(cl, k);   /* the upscaler left its own heaps and state on the list */
    if (merge && !fin && !s_native) {   /* 3b. the HUD back on top (output size; enlarged smoothly when upscaling) */
        cl->SetPipelineState(s_pso_merge);
        uav_barrier(cl, s_out);
        cl->Dispatch((ow + 7) / 8, (oh + 7) / 8, 1);
        uav_barrier(cl, s_out);
    }
    if (g.debug_mv) {   /* motion vectors / depth / reprojection error over the image */
        cl->SetPipelineState(s_pso_dbg);
        barrier(cl, s_mv, s_mv_st, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        barrier(cl, s_dz, s_dz_st, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        if (s_prev) barrier(cl, s_prev, s_prev_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        uav_barrier(cl, s_out);
        cl->Dispatch((ow + 7) / 8, (oh + 7) / 8, 1);
        uav_barrier(cl, s_out);
        if (s_prev) {   /* this frame's input becomes the next one's "last frame" */
            barrier(cl, s_prev, s_prev_st, D3D12_RESOURCE_STATE_COPY_DEST);
            barrier(cl, s_in, s_in_st, D3D12_RESOURCE_STATE_COPY_SOURCE);
            cl->CopyResource(s_prev, s_in);
        }
    }
    rsx_gq_step(27);
    /* this frame's depth and jitter become the next one's "last frame" */
    { ID3D12Resource* const t = s_dz; s_dz = s_pdz; s_pdz = t; const D3D12_RESOURCE_STATES ts = s_dz_st; s_dz_st = s_pdz_st; s_pdz_st = ts; s_zflip ^= 1; }
    s_prev_jx = s_exec.jx; s_prev_jy = s_exec.jy;
    s_last_reset = reset; s_last_dt = dt_ms;

    rsx_gq_step(28);
    /* 4. out -> back buffer */
    if (s_native) draw_fin(cl, 3, s_in, rtv); else if (fin && merge) draw_fin(cl, up ? 1 : 0, fin, rtv); else out_to_backbuffer(cl, bb);

    if (s_exec.cam_valid) { memcpy(s_prev_cam, s_exec.cam, 64); s_prev_cam_valid = 1; } else s_prev_cam_valid = 0;
    s_hist_ok = 1;
    { static int n = 0; if (n++ == 0) fprintf(stderr, "%s first %s frame (%u jittered draws, depth 0x%X, %ux%u -> %ux%u)%c",
                                              TAG, name_of(s_feat_mode), s_exec.qualifying, s_exec.zeta, w, h, ow, oh, 10); }
    return 1;
}
} // namespace

#ifdef PS3RECOMP_FFX_FG
PORT_LOCAL_NS {
ffxReturnCode_t fg_dispatch(ffxDispatchDescFrameGeneration* params, void* ctx)
{
    return p_ffxDispatch((ffxContext*)ctx, &params->header);
}

/* Once per presented frame, before Present: frame generation runs for gameplay frames the upscaler handled (it has
 * their depth and motion vectors), and is off for menus, loading screens and videos. */
void fg_frame(ID3D12GraphicsCommandList* cl, int ran)
{
    if (!s_fg || !s_fg_swap) return;
    s_fg_frame++;
    const int on = ran && s_pdz && s_mv;
    ffxConfigureDescFrameGeneration c = {};
    c.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
    c.swapChain = s_fg_swap;
    c.frameGenerationCallback = fg_dispatch; c.frameGenerationCallbackUserContext = &s_fg;
    c.frameGenerationEnabled = on != 0;
    c.allowAsyncWorkloads = false;
    if (on && s_hudless_ok) c.HUDLessColor = ffxApiGetResourceDX12(s_hudless, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    c.generationRect.left = 0; c.generationRect.top = 0; c.generationRect.width = (int32_t)s_out_w; c.generationRect.height = (int32_t)s_out_h;
    c.frameID = s_fg_frame;
    ffxReturnCode_t r = p_ffxConfigure(&s_fg, &c.header);
    if (r != FFX_API_RETURN_OK) { static int n = 0; if (n++ < 5) fprintf(stderr, "[FSR] frame generation configure failed (%u)%c", (unsigned)r, 10); return; }
    if (!on) return;

    /* the generation inputs: this frame's depth and motion vectors (render size), jitter and camera */
    barrier(cl, s_pdz, s_pdz_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    barrier(cl, s_mv, s_mv_st, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    float nearp = 10.0f, farp = 100000.0f, fov = 1.0f;
    if (s_exec.cam_valid) cam_planes(s_exec.cam, &nearp, &farp, &fov);
    if (s_exec.delta_valid) for (int i = 0; i < 3; i++) s_cam_pos[i] += s_exec.delta[i];
    ffxDispatchDescFrameGenerationPrepareV2 d = {};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
    d.frameID = s_fg_frame; d.flags = 0; d.commandList = cl;
    d.renderSize.width = s_render_w; d.renderSize.height = s_render_h;
    d.jitterOffset.x = g.jsign * s_exec.jx; d.jitterOffset.y = g.jsign * s_exec.jy;
    d.motionVectorScale.x = 1.0f; d.motionVectorScale.y = 1.0f;
    d.frameTimeDelta = s_last_dt; d.reset = s_last_reset != 0;
    d.cameraNear = nearp; d.cameraFar = farp; d.cameraFovAngleVertical = fov; d.viewSpaceToMetersFactor = 0.01f;
    d.depth = ffxApiGetResourceDX12(s_pdz, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.motionVectors = ffxApiGetResourceDX12(s_mv, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    if (s_exec.cam_valid) {   /* camera axes from the camera matrix rows (right, up, forward), position from its moves */
        const float* m = s_exec.cam;
        const float* rows[3] = { m, m + 4, m + 12 };
        float* outs[3] = { d.cameraRight, d.cameraUp, d.cameraForward };
        for (int k = 0; k < 3; k++) {
            const float l = sqrtf(rows[k][0] * rows[k][0] + rows[k][1] * rows[k][1] + rows[k][2] * rows[k][2]);
            for (int i = 0; i < 3; i++) outs[k][i] = l > 1e-9f ? rows[k][i] / l : 0.0f;
        }
        for (int i = 0; i < 3; i++) d.cameraPosition[i] = s_cam_pos[i];
    }
    r = p_ffxDispatch(&s_fg, &d.header);
    if (r != FFX_API_RETURN_OK) { static int n = 0; if (n++ < 5) fprintf(stderr, "[FSR] frame generation prepare failed (%u)%c", (unsigned)r, 10); }
    { static int n = 0; if (n++ == 0) fprintf(stderr, "[FSR] frame generation running (%s, HUD-less image %s)%c", s_fg_provider, s_hudless_ok ? "yes" : "no", 10); }
}
} // namespace
#endif

/* FSR_FG=1: right after the port created its swap chain (before it takes the back buffers), replace it with AMD's
 * frame generation swap chain and create the generation context. *swap3 is the port's IDXGISwapChain3 and must be
 * its only reference: AMD's proxy releases it and makes a new swap chain on the same window. Returns 1 when the
 * swap chain was replaced (*swap3 is then the proxy). */
extern "C" int rsx_dlss_wrap_swapchain(void** swap3, ID3D12CommandQueue* queue)
{
    cfg_load();
#ifdef PS3RECOMP_FFX_FG
    if (!g.fg) return 0;
    if (!rsx_dlss_active()) { fprintf(stderr, "[FSR] frame generation needs DLSS or FSR on (their depth and motion vectors) -- off%c", 10); return 0; }
    if (!swap3 || !*swap3 || !queue || !ffx_load()) return 0;
    IDXGISwapChain3* sc3 = (IDXGISwapChain3*)*swap3;
    IDXGISwapChain4* sc4 = nullptr;
    if (FAILED(sc3->QueryInterface(IID_PPV_ARGS(&sc4))) || !sc4) return 0;
    sc3->Release();   /* sc4 now holds the only reference */
    *swap3 = nullptr;
    ffxCreateContextDescFrameGenerationSwapChainVersionDX12 v = {};
    v.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_DX12;
    v.version = FFX_FRAMEGENERATION_SWAPCHAIN_DX12_VERSION;
    ffxCreateContextDescFrameGenerationSwapChainWrapDX12 w = {};
    w.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_WRAP_DX12; w.header.pNext = &v.header;
    w.swapchain = &sc4; w.gameQueue = queue;
    ffxReturnCode_t r = p_ffxCreate(&s_fg_sc, &w.header, nullptr);
    int wrapped = r == FFX_API_RETURN_OK && sc4;
    if (!wrapped) fprintf(stderr, "[FSR] frame generation swap chain failed (%u) -- frame generation off%c", (unsigned)r, 10);
    if (!sc4) return -1;   /* no swap chain left at all */
    IDXGISwapChain3* out = nullptr;
    if (FAILED(sc4->QueryInterface(IID_PPV_ARGS(&out))) || !out) { sc4->Release(); return -1; }
    *swap3 = out;
    if (!wrapped) { sc4->Release(); s_fg_sc = nullptr; return 0; }
    s_fg_swap = sc4;   /* kept for ffxConfigure (one reference) */

    ffxCreateBackendDX12Desc be = {};
    be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12; be.device = s_dev;
    ffxCreateContextDescFrameGenerationVersion fv = {};
    fv.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION; fv.version = FFX_FRAMEGENERATION_VERSION;
    fv.header.pNext = &be.header;
    ffxCreateContextDescFrameGenerationHudless hl = {};
    hl.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_HUDLESS; hl.hudlessBackBufferFormat = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
    hl.header.pNext = &fv.header;
    ffxCreateContextDescFrameGeneration fd = {};
    fd.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION; fd.header.pNext = &hl.header;
    fd.flags = 0;
    fd.displaySize.width = s_out_w; fd.displaySize.height = s_out_h;
    fd.maxRenderSize.width = s_render_w; fd.maxRenderSize.height = s_render_h;
    fd.backBufferFormat = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
    r = p_ffxCreate(&s_fg, &fd.header, nullptr);
    if (r != FFX_API_RETURN_OK || !s_fg) {
        fprintf(stderr, "[FSR] frame generation context failed (%u) -- the swap chain stays, generation off%c", (unsigned)r, 10);
        s_fg = nullptr;
        return 1;
    }
    ffxQueryGetProviderVersion pv = {};
    pv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    if (p_ffxQuery(&s_fg, &pv.header) == FFX_API_RETURN_OK && pv.versionName) s_fg_provider = pv.versionName;
    fprintf(stderr, "[FSR] frame generation ready: provider %s, %ux%u output, render up to %ux%u%c", s_fg_provider, s_out_w, s_out_h,
            s_render_w, s_render_h, 10);
    return 1;
#else
    (void)swap3; (void)queue;
    if (g.fg) fprintf(stderr, "[FSR] FSR_FG=1, but frame generation is not part of this build -- off%c", 10);
    return 0;
#endif
}

extern "C" int rsx_dlss_direct(void)
{
    static int on = -1; if (on < 0) { const char* e = getenv("DLSS_DIRECT"); on = e ? atoi(e) : 1; }
    if (!on || !rsx_dlss_active() || g.backend == 2 || g.debug_mv) return 0;
#ifdef PS3RECOMP_FFX_FG
    if (s_fg) return 0;
#endif
    return build_pipeline() && s_fin_pso[2] && s_in_rtv;
}
extern "C" int rsx_dlss_overlay_target(ID3D12GraphicsCommandList* cl, size_t* rtv)
{
    if (!s_csnap || !s_in || !rsx_dlss_direct()) return 0;
    barrier(cl, s_in, s_in_st, D3D12_RESOURCE_STATE_RENDER_TARGET);
    *rtv = s_in_rtv->GetCPUDescriptorHandleForHeapStart().ptr;
    { static int n = 0; if (n++ == 0) fprintf(stderr, "%s full-screen overlay (dark corners) drawn into the scene as well%c", TAG, 10); }
    return 1;
}
extern "C" int rsx_dlss_frame_end(ID3D12GraphicsCommandList* cl, ID3D12Resource* bb, uint32_t w, uint32_t h, ID3D12Resource* fin, size_t rtv_)
{
    if (!rsx_dlss_active() || !cl || !bb || !w || !h) return -1;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv; rtv.ptr = rtv_;
    if (w != s_out_w || h != s_out_h) {
        static int n = 0; if (n++ < 3) fprintf(stderr, "[DLSS] backbuffer %ux%u is not the output size %ux%u -- skipped%c", w, h, s_out_w, s_out_h, 10);
        return -1;
    }
    if (g.backend == 2) {
        if (upscaling() && !fsr1_frame(cl, bb)) upscale_fallback(cl, bb);
        s_fsnap = 0;
        return 1;
    }
    int ran = dlss_frame(cl, bb, fin, rtv);
    if (!ran && upscaling()) {   /* the backbuffer always gets the frame */
        if (fin && build_pipeline() && ensure_resources()) { draw_fin(cl, 2, fin, rtv); ran = 1; }
        else upscale_fallback(cl, bb);
    }
    s_fsnap = 0;
#ifdef PS3RECOMP_FFX_FG
    fg_frame(cl, ran);
#endif
    return ran;
}

/* The HUD at the output size (rsx_hudnative.h): the upscaler runs in the middle of the frame, on the finished scene. */
extern "C" int rsx_dlss_native_ok(uint32_t w, uint32_t h)
{
    return rsx_dlss_active() && w == s_out_w && h == s_out_h && (g.backend != 2 || upscaling()) && build_pipeline() && ensure_resources() && build_fin();   /* FSR 1.0 needs that step only here */
}
extern "C" int rsx_dlss_scene_frame(void) { return s_exec.qualifying >= (g.backend == 2 ? 1u : 50u); }
static int s_native_ran = 0;
extern "C" void rsx_dlss_native_scene(ID3D12GraphicsCommandList* cl, ID3D12Resource* display, uint32_t* state, ID3D12Resource* bb, size_t rtv_)
{
    D3D12_CPU_DESCRIPTOR_HANDLE rtv; rtv.ptr = rtv_;
    s_fsnap = 0; s_native_ran = 1;
    if (g.backend == 2) {
        D3D12_RESOURCE_STATES st = (D3D12_RESOURCE_STATES)*state; const D3D12_RESOURCE_STATES orig = st;
        barrier(cl, display, st, D3D12_RESOURCE_STATE_COPY_SOURCE); rsx_dlss_capture_finished(cl, display); barrier(cl, display, st, orig);
        if (!fsr1_frame(cl, bb)) upscale_fallback(cl, bb);
        s_fsnap = 0;
        return;
    }
    rsx_dlss_capture_color(cl, display, state);
    s_native = 1; s_native_ran = dlss_frame(cl, bb, nullptr, rtv); s_native = 0; s_csnap = 0;
    if (!s_native_ran) draw_fin(cl, 2, s_in, rtv);   /* the scene as it is, enlarged; the HUD follows all the same */
}
extern "C" void rsx_dlss_native_end(ID3D12GraphicsCommandList* cl, int scene)
{
    if (!scene) { s_hist_ok = 0; s_zsnap = 0; }   /* a menu, a loading screen, a video: as dlss_frame */
    s_csnap = s_fsnap = 0;
#ifdef PS3RECOMP_FFX_FG
    fg_frame(cl, scene && s_native_ran);
#else
    (void)cl;
#endif
}
extern "C" int rsx_dlss_hud_native(void) { static int on = -1; if (on < 0) { const char* e = getenv("HUD_NATIVE"); on = !(e && !strcmp(e, "0")); } return on; }
extern "C" int rsx_dlss_collects(void) { return collecting(); }

/* A live change of the upscaler or of the sizes (see rsx_dlss.h). */
extern "C" int rsx_dlss_fg_on(void)
{
#ifdef PS3RECOMP_FFX_FG
    return s_fg_swap != nullptr;
#else
    return 0;
#endif
}
extern "C" int rsx_dlss_objmv_state(float* cam, float* prev, float* delta, float* sj)
{
    memcpy(cam, s_exec.cam, 64); memcpy(prev, s_prev_cam, 64); memcpy(delta, s_exec.delta, 12);
    sj[0] = (float)s_render_w; sj[1] = (float)s_render_h; sj[2] = s_exec.jx; sj[3] = s_exec.jy;
    if (!collecting() || !s_exec.cam_valid) return 0;
    return s_exec.delta_valid && s_prev_cam_valid && s_hist_ok && s_zsnap && (s_zcopy || s_hd_gtaken) ? 3 : 1;
}
extern "C" int rsx_dlss_objmv_inverse(const float* m, double* o)
{
    float f[16]; if (!invert4(m, f)) return 0;
    for (int i = 0; i < 16; i++) o[i] = f[i];
    return 1;
}
extern "C" ID3D12Resource* rsx_dlss_objmv_depth(ID3D12GraphicsCommandList* cl)
{
    if (s_watch && s_hd_gtaken) {
        if (s_hd_gw != s_render_w || s_hd_gh != s_render_h) return nullptr;
        /* only read here, and by the tiles' shader afterwards: one state for both */
        barrier(cl, s_hd_gz, s_hd_gst, D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); return s_hd_gz; }
    if (!s_zcopy || s_zc_w != s_render_w || s_zc_h != s_render_h) return nullptr;
    barrier(cl, s_zcopy, s_zcopy_st, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    return s_zcopy;
}
extern "C" void rsx_dlss_objmv_set(ID3D12Resource* mv) { s_objmv = s_hd_omv = mv; }
extern "C" int rsx_dlss_jitter_on(void) { return rsx_dlss_hooks_on() && g.mode && g.backend != 2 && g.jitter; }

extern "C" { extern volatile int g_hide_on, g_hide_rest, g_lab_sw; static void hd_init(void); }   /* rsx_hide.inl */
static int watch_want(void) { hd_init(); return g_hide_on && !g_hide_rest && !(g_lab_sw & 2048) && s_dev && !(rsx_dlss_active() && g.backend != 2); }
/* recording and render thread idle, nothing of the next frame noted yet */
static void notes_clear(void)
{
    s_rec = Batch(); s_exec = Batch();
    for (RecT* R : s_recs) { R->qualifying = R->last_q = 0; R->comp.clear(); R->ovl.clear(); R->zeta.clear(); R->cams.clear(); R->cam_last = 0; R->objs.clear(); }
    s_hist_ok = 0; s_prev_cam_valid = 0; s_obj_prev_valid = 0; s_zsnap = 0;
}
extern "C" int rsx_dlss_watch_due(void) { return watch_want() != s_watch; }
extern "C" void rsx_dlss_watch_set(void) { s_watch = watch_want(); notes_clear(); }
/* the end of a presented frame: what dlss_frame does for its own history */
static void watch_end(void)
{
    if (!s_watch) return;
    const int game = s_exec.qualifying >= 50;
    if (game && s_exec.cam_valid) { memcpy(s_prev_cam, s_exec.cam, 64); s_prev_cam_valid = 1; } else s_prev_cam_valid = 0;
    s_hist_ok = game && s_zsnap; s_zsnap = 0;
}

extern "C" void rsx_dlss_reload(void)
{
    s_objmv = nullptr;
#ifdef PS3RECOMP_NGX
    if (s_feature) { NVSDK_NGX_D3D12_ReleaseFeature(s_feature); s_feature = nullptr; }
#endif
#ifdef PS3RECOMP_FFX
    if (s_ffx && p_ffxDestroy) { rsx_late_wait(); p_ffxDestroy(&s_ffx, nullptr); s_ffx = nullptr; }
#endif
    s_feat_w = s_feat_h = 0; s_feat_mode = 0;
    release(s_zcopy); release(s_zother); s_zviews = 0; s_srv_for = nullptr; s_zc_w = s_zc_h = 0;
    /* ensure_resources makes every buffer again (FSR 1.0 needs one more); with the upscaler off nobody would, and they stayed: 540 MB at 4K */
    release(s_in); release(s_out); release(s_mv); release(s_dz); release(s_hud); release(s_prev); release(s_pdz); s_res_w = s_res_h = 0;
    for (int j = 0; j < RSX_DLSS_OVL_MAX; j++) for (int a = 0; a < 2; a++) release(s_ov[j][a]);
    s_ngx_ok = s_ffx_ok = s_fsr1_ok = s_failed = 0;
    s_csnap = s_fsnap = 0;
    for (int& h : s_ov_have) h = 0;
    notes_clear();
    /* what UPSCALER had been turned into, or the launcher's own choice: the menu's word counts now */
    static const char* const k[] = { "DLSS", "DLSS_MODE", "FSR", "FSR_MODE", "FSR1" };
    for (const char* e : k) _putenv_s(e, "");
    const int probe = g.probe;
    g = Cfg(); g_cfg_loaded = 0; cfg_load();
    g.probe = probe; g.fg = rsx_dlss_fg_on();
}

#include "rsx_hide.inl"   /* scenery behind the last picture */
