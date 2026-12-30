/* Temporal upscaling for the D3D12 backend -- rsx_dlss.cpp: NVIDIA DLSS, or AMD FSR 3.1 / FSR 4 plus FSR frame
 * generation.
 *
 * Built when the DLSS SDK (dlss-sdk/, PS3RECOMP_NGX) and/or the AMD FSR SDK (fsr-sdk/, PS3RECOMP_FFX) sits next to the
 * checkout (see CMakeLists.txt); either defines PS3RECOMP_DLSS. Off unless DLSS=1 or FSR=1 (in-game Settings menu > Upscaling / Frame Generation; was the launcher's Graphics
 * page sets them; FSR wins when both are set).
 *   DLSS_MODE=dlaa (default): the game renders at its normal internal resolution and DLSS replaces the aliased image
 *     with a temporally anti-aliased one of the same size.
 *   DLSS_MODE=quality | balanced | performance (| ultra): upscaling. The game renders at 67 / 58 / 50 (/ 33) % of the
 *     output size (RES_SCALE), never below the PS3's own 720p, and DLSS rebuilds the full-size image. The HUD and the
 *     menus are drawn at the output size on top of it (rsx_hudnative.h; HUD_NATIVE=0: at the render size, enlarged).
 *
 * What the backend provides:
 *   - record time (FIFO thread): every draw that rasterizes the main 3D scene gets a sub-pixel camera jitter
 *     added to its viewport epilogue (rsx_dlss_draw_qualifies / rsx_dlss_jitter_ndc), so successive frames
 *     sample different points inside each pixel;
 *   - hand-off (render_frame): the jitter and camera of the batch going to the render thread;
 *   - end of the presented frame (render thread): the finished back buffer plus the scene depth surface.
 *     DLSS runs there, before the port's own overlay (FPS counter, settings menu, dialogs) is drawn. When upscaling,
 *     the backbuffer is the output size and the display buffer the render size: the backend hands the display buffer
 *     over (rsx_dlss_capture_finished) instead of copying it, and rsx_dlss_frame_end fills the backbuffer.
 *
 * Env: DLSS=1 on. DLSS_MODE=dlaa|quality|balanced|performance|ultra (above). DLSS_PRESET=<letter> the model
 *      (default: DLSS picks, K). DLSS_JITTER=0 no jitter (debug).
 *      DLSS_MV=0 zero motion vectors (debug). DLSS_MIPBIAS=<f> texture LOD bias while on (default: NVIDIA's
 *      log2(render/output) - 1). DLSS_JSIGN=-1 flips the jitter sign reported to DLSS. DLSS_DEBUG=mv shows the
 *      motion vectors instead of the image, =depth the depth, =warp the error left after moving last frame along
 *      the motion vectors (=nowarp: without them), =zcheck which vector each pixel got. DLSS_MVFIX=0: camera
 *      motion only (no zero-motion fallback for objects moving with the camera, e.g. Cole while running).
 *      DLSS_PROBE=<n>: write one gameplay frame's vertex-constant layout
 *      (dlss_probe.txt + dlss_probe_vs_*.hlsl in the working directory) after n gameplay frames.
 *      FSR=1 AMD FSR instead: FSR 4 on Radeon RX 7000 / 9000, FSR 3.1 on other GPUs (AMD's loader picks).
 *      FSR_MODE=native|quality|balanced|performance|ultra (1x, 1.5x, 1.7x, 2x, 3x). FSR_SHARPNESS=<0..1> FSR's own
 *      sharpening (default 0, off). FSR_VERSION=<text> use the FSR provider whose name contains it (e.g. 3.1).
 *      FSR1=ultra|quality|balanced|performance AMD FSR 1.0 instead: renders at 1/1.3, 1/1.5, 1/1.7 or 1/2 of the
 *      output size (never below 720p), then enlarges and sharpens the finished frame. Uses no earlier frame, so
 *      nothing can smear; it is not anti-aliasing. Built in (third_party/ffx_fsr1), no SDK. FSR1_SHARPNESS=<0..2>
 *      stops, 0 = sharpest (default 0.2).
 *      FSR_FG=1 (only in a build with PS3RECOMP_FSR_FG=ON) AMD FSR frame generation (with DLSS or FSR upscaling on): the swap chain is wrapped in AMD's proxy,
 *      which presents a generated frame between every two real ones; off on menus, loading screens and videos.
 *      FSR_DLL_DIR=<dir> where amd_fidelityfx_loader_dx12.dll is (default: next to the exe, then
 *      ..\..\fsr-sdk\Kits\FidelityFX\signedbin).
 */
#ifndef RSX_DLSS_H
#define RSX_DLSS_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ID3D12Device;
struct ID3D12GraphicsCommandList;
struct ID3D12Resource;
struct ID3D12CommandQueue;

typedef struct rsx_dlss_draw_info {
    uint32_t frame;                 /* batch number being recorded (s_frame_no) */
    uint32_t rec_index;             /* the draw's record index in its batch */
    int vs_idx; uint32_t vs_hash;
    const char* vs_src;             /* decompiled HLSL of the draw's vertex program (may be NULL) */
    const uint32_t* cuse;           /* 16 words: vertex constants the program reads (NULL = unknown) */
    const float* consts;            /* rsx_state vertex constants, 512 x float4 */
    uint32_t rt_off, rt_w, rt_h, zeta_off, zw, zh;
    uint32_t vp_x, vp_y, vp_w, vp_h;
    uint32_t fp_addr, vcount, color_target, mrt;
    int depth_test, depth_mask, blend;
    float posscale[3], posoffset[3];
    uint32_t guest_w, guest_h;      /* guest display size (1280x720) */
} rsx_dlss_draw_info;

/* Before the window and the render targets exist: the share of the output size the game should render at
 * (1 = DLAA / off; the backend clamps the render size at the guest size). */
float rsx_dlss_render_ratio(void);
/* Device creation: starts NGX when DLSS=1. Afterwards rsx_dlss_active() says whether DLSS can run.
 * render_w/h = the internal render size; out_w/h = the backbuffer (larger when upscaling). */
void  rsx_dlss_device_init(struct ID3D12Device* dev, uint32_t render_w, uint32_t render_h, uint32_t out_w, uint32_t out_h);
/* The settings menu chose another upscaler (rsx_gfxset.h): forget the configuration and the feature, read UPSCALER again.
 * Render thread and GPU idle; rsx_dlss_device_init follows. fg_on: FSR frame generation owns the swap chain (no change then). */
void  rsx_dlss_reload(void);
int   rsx_dlss_fg_on(void);
int   rsx_dlss_active(void);
int   rsx_dlss_upscaling(void);      /* active, and the output is larger than the render size */
float rsx_dlss_mip_bias(void);       /* add to mipmapped samplers' LOD bias (0 when off) */
int   rsx_dlss_probe_on(void);
/* Right after the swap chain is created, before its buffers are taken: FSR_FG=1 replaces it (*swapchain3, the port's
 * IDXGISwapChain3 and only reference to it) with AMD's frame generation swap chain. Returns 1 when replaced, 0 when
 * not (the swap chain is unchanged), -1 when no swap chain is left. */
int   rsx_dlss_wrap_swapchain(void** swapchain3, struct ID3D12CommandQueue* queue);

/* Record time. qualifies: this draw rasterizes the main scene (gets the jitter). jitter_ndc: the jitter of the
 * frame being recorded, as an NDC offset for the viewport epilogue. */
int   rsx_dlss_draw_qualifies(int depth_test, uint32_t zeta_off, uint32_t zw, uint32_t zh, uint32_t rt_off,
                              uint32_t rt_w, uint32_t rt_h, uint32_t vp_w, uint32_t vp_h,
                              uint32_t guest_w, uint32_t guest_h);
void  rsx_dlss_jitter_ndc(float* dx, float* dy);
void  rsx_dlss_note_draw(const rsx_dlss_draw_info* di, int qualifies);   /* camera tracking + probe; any recording thread */
void  rsx_dlss_note_scene_draw(const uint32_t* cuse, const float* consts, uint32_t vs_hash, uint32_t fp_addr, uint32_t vcount,
                               float zs, float zo);   /* a qualifying draw when the probe is off: camera tracking only */
/* every draw (any recording thread): which record is the last of the scene, which one puts the scene on the display
 * buffer. composite_like: opaque full-screen triangle/quad on the display buffer without depth test. */
void  rsx_dlss_note_overlay(uint32_t rec_index);   /* a full-screen overlay among the display-buffer draws */
void  rsx_dlss_note_index(uint32_t rec_index, int qualifies, uint32_t zeta_off, int composite_like);
void  rsx_dlss_note_many(uint32_t n, uint32_t last_index, uint32_t zeta_off);   /* n scene draws at once */

/* render_frame: the batch just handed to the render thread; present = it ends with a Present. */
void  rsx_dlss_handoff(int present);
int   rsx_dlss_hooks_on(void);   /* v243K: DLSS / FSR / probe configured (per-draw hooks needed) */
int   rsx_dlss_watching(void);   /* no upscaler, but depth and camera are collected (rsx_hide.inl) */
int   rsx_dlss_watch_due(void); void rsx_dlss_watch_set(void);   /* that has to change / change it: both threads idle, between two frames */
int  rsx_dlss_jitter_on(void);   /* the picture is moved by parts of a pixel each frame */
uint32_t rsx_dlss_exec_zeta(void);   /* main depth surface (guest offset) of the batch being executed */
/* Replay: index of the batch's last main-scene draw (0xFFFFFFFF = none). Right after it the scene depth is complete;
 * the game clears it later in the frame (its HUD draws with depth), so the backend hands it over there. */
uint32_t rsx_dlss_exec_last_scene_draw(void);
int   rsx_dlss_exec_cam(float* m16);   /* the frame's camera (camera-relative world -> clip, by rows); 0 = unknown */
void  rsx_dlss_capture_depth(struct ID3D12GraphicsCommandList* cl, struct ID3D12Resource* zeta, uint32_t* zeta_state);
/* Replay: index of the full-screen draw that composites the finished scene onto the display buffer (0xFFFFFFFF =
 * none). Right after it the backend hands over the display buffer: DLSS works on that HUD-less image and the HUD
 * is laid back over the result unchanged. */
uint32_t rsx_dlss_exec_composite_draw(void);
/* Replay: full-screen draws laid over the scene AFTER the composite, together with the HUD (inFamous: the dark screen
 * corners of areas without power; full-screen dimming). They change nearly every pixel, so the HUD merge would take the
 * whole picture from the unsmoothed frame. The backend hands over the display buffer right before (after = 0) and right
 * after (1) each run of them; where no HUD was drawn yet, DLSS then works on the scene with the overlay. Returns the
 * number of record indices (ascending). group = 0..RSX_DLSS_OVL_MAX-1. */
#define RSX_DLSS_OVL_MAX 2
int  rsx_dlss_exec_overlays(const uint32_t** idx);
void rsx_dlss_capture_overlay(struct ID3D12GraphicsCommandList* cl, struct ID3D12Resource* display, uint32_t* state, int group, int after);
void  rsx_dlss_capture_color(struct ID3D12GraphicsCommandList* cl, struct ID3D12Resource* display, uint32_t* state);
/* Upscaling, at present time: the finished display buffer (render size, in COPY_SOURCE) in place of the copy to the
 * backbuffer. */
void  rsx_dlss_capture_finished(struct ID3D12GraphicsCommandList* cl, struct ID3D12Resource* display);

/* Moving objects (rsx_objmv.h), render thread, before rsx_dlss_frame_end. state: this frame's camera and the last one's (by
 * rows, D3D depth), the camera's movement, render size and jitter in pixels; bit 0 = this frame's camera is known, bit 1 = the
 * motion since the last frame too. inverse: of a 4x4. depth: the scene's depth, ready to be bound (DEPTH_WRITE). set: the
 * buffer with the objects' motion (R16G16_FLOAT, render size, 32768 = no object there), NULL = none this frame. */
int   rsx_dlss_objmv_state(float* cam, float* prev, float* delta, float* size_jitter);
int   rsx_dlss_objmv_inverse(const float* m, double* o);
struct ID3D12Resource* rsx_dlss_objmv_depth(struct ID3D12GraphicsCommandList* cl);
void  rsx_dlss_objmv_set(struct ID3D12Resource* mv);

/* End of a presented frame on the render thread: back buffer in RENDER_TARGET state (restored on return), rtv = its view.
 * fin: the finished display buffer (render size, PIXEL_SHADER_RESOURCE), read where it is when rsx_dlss_direct() says so; NULL = the
 * frame is on the back buffer already (or was taken by rsx_dlss_capture_finished). Returns 0 when nothing was written: with fin, the
 * caller then copies the display buffer. */
int   rsx_dlss_frame_end(struct ID3D12GraphicsCommandList* cl, struct ID3D12Resource* backbuffer,
                         uint32_t w, uint32_t h, struct ID3D12Resource* fin, size_t rtv);
int   rsx_dlss_direct(void);
/* The HUD at the output size (rsx_hudnative.h). native_ok: everything is there for an output of w x h. scene_frame: the batch being
 * executed holds a scene the upscaler works on. native_scene: right after the composite -- the display buffer (render size) goes
 * through the upscaler into the backbuffer (RENDER_TARGET), always filled afterwards. native_end: instead of rsx_dlss_frame_end;
 * scene = native_scene ran. hud_native: HUD_NATIVE, not 0. collects: camera and objects of every scene draw are noted. */
int   rsx_dlss_native_ok(uint32_t w, uint32_t h);
int   rsx_dlss_scene_frame(void);
void  rsx_dlss_native_scene(struct ID3D12GraphicsCommandList* cl, struct ID3D12Resource* display, uint32_t* state, struct ID3D12Resource* backbuffer, size_t rtv);
void  rsx_dlss_native_end(struct ID3D12GraphicsCommandList* cl, int scene);
int   rsx_dlss_hud_native(void);
int   rsx_dlss_collects(void);
/* A full-screen overlay without depth writes is drawn a second time into the scene DLSS works on, instead of being carried over from
 * two copies of the picture (rsx_dlss_capture_overlay). Returns 0 when there is no such scene; the caller restores its target. */
int   rsx_dlss_overlay_target(struct ID3D12GraphicsCommandList* cl, size_t* rtv);

#ifdef __cplusplus
}
#endif
#endif
