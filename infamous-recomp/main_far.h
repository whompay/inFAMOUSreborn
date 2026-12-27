#include "ps3emu/region_addr.h"
/* Included by main_char2.h only. People and cars that are OUT OF VIEW get a new pose 30 times a second instead of every frame (the idea comes from SamiEnazi/infamous2-port,
 * inf2_worldclock.c; done differently here). Everything still MOVES in every frame by the game's own step: contacts are solved with the frame's length, so a body that moved by a longer
 * one would be pushed too far. So no clock is changed. In a frame without a new pose the joints are moved along with the body (func_00284BC8, the game's own way for one without an
 * animation); a pose is worked out from the time itself, so nothing is lost. Measured 2026-12-24: -0.35 ms a frame; leaving out the parts that hang on them as well gave nothing.
 * HIDDEN_30=0 turns it off; LIVE_AB far:1 = on. The game's clock: 0x7BC650, +4 = ticks, 1440 a second. */
inline bool far_on() { static const bool env = [] { const char* e = getenv("HIDDEN_30"); return !(e && *e == '0'); }(); return __builtin_expect(g_lab_on != 0, 0) ? g_lab_far != 0 : env; }
constexpr uint32_t kFarTick = 0x007BC654u, kFarLen = 0x007BC658u, kFarCam = 0x008F8ED0u, kFarStep = 48;   /* 48 ticks = 1/30 s */
struct FarE { uint32_t key, shape, now, next, ran, sized; float reach; bool wait, hid; };
FarE s_far[1u << 13]; uint32_t s_fnow; float s_flen; V s_fcam[4]; uint32_t s_fcole;
struct { uint64_t frames, leads, hid, pose[2], late; } s_fst;   /* [1] = left out */
inline uint32_t far_lead(uint32_t o) { for (int i = 0; i < 8; i++) { const uint32_t p = rd32(o + 0x1C); if (!p) break; o = p; } return o; }
/* The minimap (and whatever else of the HUD has a pose) is an object too, but its place is one on the screen, +-640 by +-360: held against the camera it was in or out of view by
 * chance, and the map turned 30 times a second. In the city that is a spot of 30 x 20 m round the origin; what stands there just gets every pose. */
inline bool far_hud(uint32_t o) { return fabsf(rdf(o + 0xE0)) < 1500.f && fabsf(rdf(o + 0xE4)) < 1000.f; }
/* wide, high: half the picture's width and height at 1 m; room: how far outside its edge still counts as in view */
inline bool far_seen(uint32_t o, float wide, float high, float room, float close)
{
    const V d = _mm_sub_ps(ldg(o + 0xE0), s_fcam[3]); if (!(jlen2(d) > close * close)) return true;
    const float f = _mm_cvtss_f32(_mm_dp_ps(d, s_fcam[0], 0x71)), s = _mm_cvtss_f32(_mm_dp_ps(d, s_fcam[1], 0x71)), u = _mm_cvtss_f32(_mm_dp_ps(d, s_fcam[2], 0x71)), g = f > 0 ? f : 0;
    return f > -room && fabsf(s) < wide * g + room && fabsf(u) < high * g + room;
}
void far_frame(uint32_t now)
{
    s_fnow = now; s_flen = rdf(kFarLen); s_fcole = rd32(0x007BA080u); for (int i = 0; i < 4; i++) s_fcam[i] = ldg(kFarCam + 16 * i); s_fst.frames++;
    static const bool say = [] { const char* e = getenv("FAR_STATS"); return e && *e == '1'; }();
    if (__builtin_expect(say, 0)) {
        for (FarE& e : s_far) if (e.key && e.wait && now - e.now < 200 && far_seen(e.key, 0.77f, 0.44f, 0, 0)) s_fst.late++;   /* left out in the frame before and inside the picture now */
        if (s_fst.frames % 1000 == 0) { const double a = 0.001; fprintf(stderr, "[FAR] per frame: %.1f things, %.1f out of view | poses %.1f, left out %.1f | inside the picture one frame late: %llu in 1000 frames\n",
            (double)s_fst.leads * a, (double)s_fst.hid * a, (double)s_fst.pose[0] * a, (double)s_fst.pose[1] * a, (unsigned long long)s_fst.late); s_fst = {}; }
    }
}
inline float far_reach(uint32_t o)   /* how far its joints are from it: a giant can be in the picture while its middle is not */
{
    const uint32_t J = rd32(o + 0xF8), n = rd32(o + 0xFC); if (!J || n > 1024) return 0; const V at = ldg(J + 0x30); V m = _mm_setzero_ps();
    for (uint32_t i = 1; i < n; i++) { const V d = _mm_sub_ps(ldg(J + 64 * i + 0x30), at); m = _mm_max_ps(m, _mm_dp_ps(d, d, 0x77)); } const float r = sqrtf(_mm_cvtss_f32(m)); return r < 1e5f ? r : 1e5f;
}
bool far_ask(uint32_t lead)   /* true = not in this frame; the same answer for all that hangs together, for the whole frame */
{
    const uint32_t now = rd32(kFarTick); if (now != s_fnow) far_frame(now);
    const uint32_t h = (lead >> 4) * 2654435761u >> 19; FarE* e = 0;
    for (uint32_t i = 0; i < 8; i++) { FarE* q = &s_far[(h + i) & 8191]; if (q->key == lead) { e = q; break; } if (!e && now - q->now > 1440) e = q; }
    if (!e) return false; if (e->key == lead && e->now == now) return e->wait;
    const uint32_t shape = rd32(lead + 0x14); const bool fresh = e->key != lead || e->shape != shape || now - e->ran > 200 || now - e->now > 100;   /* new, changed, or not seen for a while */
    if (fresh) { e->key = lead; e->shape = shape; e->next = now + h % kFarStep; e->sized = now - 9999; }
    e->now = now; e->hid = lead != s_fcole && !far_hud(lead) && !far_seen(lead, 0.9f, 0.52f, 650.f, 1500.f);
    if (e->hid) { if (now - e->sized > 360) { e->reach = far_reach(lead); e->sized = now; } if (e->reach > 150.f) e->hid = !far_seen(lead, 0.9f, 0.52f, 500.f + 1.3f * e->reach, 1500.f + e->reach); }   /* a quarter of a second */
    s_fst.leads++; s_fst.hid += e->hid;
    e->wait = !fresh && e->hid && s_flen > 0 && (int32_t)(now + (uint32_t)(int32_t)(s_flen * 720.f) - e->next) < 0;
    if (!e->wait) { e->ran = now; e->next = !e->hid || (int32_t)(now - e->next) > (int32_t)kFarStep / 2 ? now + kFarStep : e->next + kFarStep; }
    return e->wait;
}
const bool s_far_force = [] { const char* e = getenv("FAR_FORCE"); return e && *e == '1'; }();   /* offline test: every new pose is left out */
inline bool far_wait(uint32_t o) { if (__builtin_expect(g_nat_replay, 0)) return s_far_force; return far_on() && far_ask(far_lead(o)); }
/* The rest of the joints after their object moved: func_00284BC8 with 00284680. Joint 0 is the object itself. */
void c_joints(uint32_t o)
{
    const uint32_t stamp = rd32(o + 0xF0); if (rd32(o + 0x250) == stamp) return;
    const uint32_t n = rd32(o + 0xFC); wk_w32(o + 0x250, stamp); if ((int32_t)n <= 1) return;
    const uint32_t J = rd32(o + 0xF8); const float one = rdf(rd32(rd32(PGM(0x0078BFC0u) - 0x7C0C) - 0x7F54)); Mat m; for (uint32_t i = 0; i < 3; i++) m.r[i] = jxyz(ldg(J + 16 * i)); m.r[3] = _mm_setzero_ps();
    const Mat v = mat_inv(m, _mm_set1_ps(one)); const V off = _mm_sub_ps(_mm_setzero_ps(), ldg(J + 0x30)); V N[4], R[4]; for (uint32_t i = 0; i < 4; i++) { N[i] = ldg(o + 0xB0 + 16 * i); }
    for (int i = 0; i < 3; i++) R[i] = jdir(N, v.r[i]); R[3] = jpoint(N, v.r[3]); for (uint32_t i = 0; i < 4; i++) c_stv(J + 16 * i, N[i]);
    const __m256 r0 = _mm256_set_m128(R[0], R[0]), r1 = _mm256_set_m128(R[1], R[1]), r2 = _mm256_set_m128(R[2], R[2]), z = _mm256_setzero_ps(), t = _mm256_set_m128(R[3], _mm_setzero_ps()), d = _mm256_set_m128(off, _mm_setzero_ps());
    for (uint32_t e = J + 0x40; e != J + (n << 6); e += 0x40) {   /* two rows at a time */
        const __m256 a = _mm256_set_m128(ldg(e + 0x10), ldg(e)), b = _mm256_add_ps(_mm256_set_m128(ldg(e + 0x30), ldg(e + 0x20)), d);
        const auto turn = [&](__m256 p) { return _mm256_add_ps(_mm256_mul_ps(r2, _mm256_shuffle_ps(p, p, 0xAA)), _mm256_add_ps(_mm256_mul_ps(r1, _mm256_shuffle_ps(p, p, 0x55)), _mm256_add_ps(_mm256_mul_ps(r0, _mm256_shuffle_ps(p, p, 0)), z))); };
        const __m256 x = turn(a), y = turn(b); c_stv(e, _mm256_castps256_ps128(x)); c_stv(e + 0x10, _mm256_extractf128_ps(x, 1)); c_stv(e + 0x20, _mm256_castps256_ps128(y)); c_stv(e + 0x30, _mm256_extractf128_ps(_mm256_add_ps(y, t), 1));
    }
}
inline void c_follow(ppu_context* c, uint32_t o) { if (c_fn(o, 0xEC) == PGM(0x284BC8)) c_joints(o); else c_vcall(c, o, 0xEC); }
