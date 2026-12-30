/* Included by main_native.cpp only, after main_r17.h: the second group of the hottest functions of 2026-12-29, written by hand, same results bit for bit.
 * Here: the frame's task list, the scenery list of a picture, shapes cut by a plane, the pairs of the physics world, small per-object steps of the drawing. */
void func_00045F90(ppu_context*); void func_00337B48(ppu_context*); void func_00221F90(ppu_context*); void func_0016A2A8(ppu_context*); void func_00287058(ppu_context*); void func_00098520(ppu_context*); void func_000B0ED0(ppu_context*);
void func_0020A340(ppu_context*); void func_0020AB18(ppu_context*); void func_0025E190(ppu_context*); void func_000B1608(ppu_context*); void func_0021C6FC(ppu_context*); void func_00444738(ppu_context*);
void func_002CFFE0(ppu_context*); void func_004AD270(ppu_context*); void func_004AD210(ppu_context*); void func_002208A0(ppu_context*); void func_0021A4E0(ppu_context*); void func_003576C8(ppu_context*);
void func_000BF150(ppu_context*); void func_00181498(ppu_context*); void func_0006C9A0(ppu_context*); void func_00362588(ppu_context*); void func_00362820(ppu_context*); void func_00361CE8(ppu_context*); void func_00495360(ppu_context*);
void func_00401628(ppu_context*); void func_00209DD8(ppu_context*); void func_000B3688(ppu_context*); void func_00264DD8(ppu_context*); void func_00354D88_nat(ppu_context*); void func_0020AB18_nat(ppu_context*);
void func_0020F750(ppu_context*); void func_00355188_nat(ppu_context*); void func_00090690(ppu_context*); void func_000937C8(ppu_context*); void func_00090790(ppu_context*); void func_00093B88(ppu_context*); void func_00092690(ppu_context*);
void func_0037CA98(ppu_context*); void func_0037CC78(ppu_context*); void func_0047BAA0(ppu_context*); void func_002CFDB8(ppu_context*); void func_000FB058(ppu_context*); void func_00484A48(ppu_context*); void func_00485330(ppu_context*); void func_004852B8(ppu_context*); void func_0025A990(ppu_context*);
void func_0020DCE8(ppu_context*); void func_0020D890(ppu_context*); void func_0020E2A0(ppu_context*); void func_004A8828(ppu_context*); void func_0020A930(ppu_context*); void func_00200BC0(ppu_context*); void func_0035A1D8(ppu_context*); void func_0035F460_nat(ppu_context*); void func_002056E0(ppu_context*);
void func_004A76B0(ppu_context*); void func_004A76A8(ppu_context*); void func_00196ED0(ppu_context*); void func_0025CD40_nat(ppu_context*); void func_0037F948(ppu_context*); void func_00447DAC_nat(ppu_context*);
void func_00401698_par(ppu_context*); void func_00401660_par(ppu_context*);
extern "C" void ps3_taskwait_begin(void); extern "C" void ps3_taskwait_spin(void); extern "C" void ps3_taskwait_end(void);
PORT_LOCAL_NS {
/* ---- 00045F90 and 00337B48: shapes cut by a plane ----
 * A shape: +0 its plane, +10 whose it is, +14 how many corners, +18 the corners' addresses. The pieces go to two lists {count, shapes}: behind, in front. */
inline float r_side(V pl, V p) { const V d = jmad(pl, p, _mm_setzero_ps()); return ((j0(d) + j1(d)) + j2(d)) - w_lane(pl, 3); }
inline V r_cut(V a, float da, V b, float db) { return jmad(_mm_set1_ps(jrec(da - db) * da + 0.0f), _mm_sub_ps(b, a), a); }
inline uint32_t r_shape(ppu_context* c, uint32_t H, uint32_t whose, int32_t n) { const uint32_t p = fx_alloc(c, H, (uint32_t)n * 4 + 0x1C, 16); wk_w32(p + 0x10, whose); wk_w32(p + 0x14, (uint32_t)n); return p; }
inline void r_put(uint32_t list, uint32_t p) { const uint32_t n = rd32(list); wk_w32(list, n + 1); wk_w32(list + 4 * n + 4, p); }
/* corners a .. b-1 and the two cuts are one piece, the others with the cuts the other one */
inline void r_split(ppu_context* c, uint32_t H, uint32_t P, int32_t a, uint32_t pa, int32_t b, uint32_t pb, uint32_t& in, uint32_t& out)
{
    const uint32_t whose = rd32(P + 0x10); const int32_t n = (int32_t)rd32(P + 0x14), k = b - a; in = r_shape(c, H, whose, k + 2); out = r_shape(c, H, whose, n - k + 2);
    for (int32_t i = 0; i < a; i++) wk_w32(out + 0x18 + 4 * i, rd32(P + 0x18 + 4 * i));
    for (int32_t i = 0; i < k; i++) wk_w32(in + 0x18 + 4 * i, rd32(P + 0x18 + 4 * (a + i)));
    for (int32_t i = b; i < n; i++) wk_w32(out + 0x20 + 4 * (a + i - b), rd32(P + 0x18 + 4 * i));
    wk_w32(out + 0x18 + 4 * a, pa); wk_w32(out + 0x1C + 4 * a, pb); wk_w32(in + 0x18 + 4 * k, pb); wk_w32(in + 0x1C + 4 * k, pa);
    const V pl = ldg(P); c_stv(in, pl); c_stv(out, pl);
}
}
static void n_045F90(ppu_context* c)
{
    const uint32_t L = (uint32_t)c->gpr[7], back = (uint32_t)c->gpr[8], front = (uint32_t)c->gpr[9]; if ((int32_t)rd32(L) <= 0) return;
    const uint32_t G = r_toc(c, -0x7F50), H = rd32(G - 0x8000); const V pl = w_vr(c, 2); const float zero = rdf(G - 0x7FC4);
    for (int32_t k = 0; k < (int32_t)rd32(L); k++) {
        const uint32_t P = rd32(L + 4 + 4 * k); if (k + 1 < (int32_t)rd32(L)) w_pre(rd32(L + 8 + 4 * k)); const int32_t n = (int32_t)rd32(P + 0x14);
        V a = ldg(rd32(P + 0x14 + 4 * (uint32_t)n)); float da = r_side(pl, a); int32_t ie = -1, io = -1; uint32_t pe = 0, po = 0;
        for (int32_t i = 0; i < n; i++) {
            const V b = ldg(rd32(P + 0x18 + 4 * i)); const float db = r_side(pl, b);
            if (db >= 0.0f && 0.0f > da) { pe = fx_alloc(c, H, 16, 16); ie = i; c_stv(pe, r_cut(a, da, b, db)); } else if (0.0f > db && da >= 0.0f) { po = fx_alloc(c, H, 16, 16); io = i; c_stv(po, r_cut(a, da, b, db)); }
            a = b; da = db;
        }
        if (!pe) { r_put(da < zero ? back : front, P); continue; }
        uint32_t f, b; if (ie < io) r_split(c, H, P, ie, pe, io, po, f, b); else r_split(c, H, P, io, po, ie, pe, b, f); r_put(back, b); r_put(front, f);
    }
}
static void n_337B48(ppu_context* c)
{
    const uint32_t L = (uint32_t)c->gpr[7], back = (uint32_t)c->gpr[8], front = (uint32_t)c->gpr[9]; if ((int32_t)rd32(L) <= 0) return;
    const uint32_t G = r_toc(c, -0x7B24), H = rd32(G - 0x8000); const V pl = w_vr(c, 2);
    for (int32_t k = 0; k < (int32_t)rd32(L); k++) {
        const uint32_t P = rd32(L + 4 + 4 * k); if (k + 1 < (int32_t)rd32(L)) w_pre(rd32(L + 8 + 4 * k)); const int32_t n = (int32_t)rd32(P + 0x14); auto at = [&](int32_t i) { return ldg(rd32(P + 0x18 + 4 * i)); };
        uint32_t was = 0.0f > r_side(pl, ldg(rd32(P + 0x14 + 4 * (uint32_t)n))); int32_t cut[3] = { -1, -1, -1 };
        for (int32_t i = 0; i < n; i++) { const uint32_t is = 0.0f > r_side(pl, at(i)); cut[(was ^ 1) + is] = i; was = is; }
        const int32_t ie = cut[0], io = cut[2]; if (ie < 0) { r_put(was ? back : front, P); continue; }
        const uint32_t q = fx_alloc(c, H, 32, 16);
        { const V a = at((n + ie - 1) % n), b = at(ie); c_stv(q, r_cut(a, r_side(pl, a), b, r_side(pl, b))); } { const V a = at((n + io - 1) % n), b = at(io); c_stv(q + 16, r_cut(a, r_side(pl, a), b, r_side(pl, b))); }
        uint32_t f, b; if (ie < io) r_split(c, H, P, ie, q, io, q + 16, f, b); else r_split(c, H, P, io, q + 16, ie, q, b, f); r_put(back, b); r_put(front, f);
    }
}
/* ---- 0016A2A8: how strongly a field of force (+B0 placement, +1D0 force) acts at a place: everywhere the same, by distance, in a cone, in a box ---- */
PORT_LOCAL_NS {
inline float r_ramp(uint32_t tab, float a, float b, float x) { const float w = b - a; if (w_gt(ldg(tab + 0xD0), _mm_set1_ps(w), 15)) return rdf(tab + (a >= x ? 0xC0 : 0x40)); return jrec(w) * (x - a) + 0.0f; }
inline float r_fit(float v) { v = v - 1.0f >= 0.0f ? 1.0f : v; return v >= 0.0f ? v : 0.0f; }
}
static void n_16A2A8(ppu_context* c)
{
    const uint32_t T = (uint32_t)c->gpr[3], D = rd32(T + 0x14), o1 = (uint32_t)c->gpr[9], o2 = (uint32_t)c->gpr[10], out = rd32((uint32_t)c->gpr[1] + 0x74), G = r_toc(c, -0x7D98); const V at = w_vr(c, 2), p = w_vr(c, 3), z = _mm_setzero_ps(); const float k = j0(w_vr(c, 4)); c_stv(o1, p); float s;
    switch (rd32(D + 0xC4)) {
    case 0: { const V ax = ldg(T + 0xB0); c_stv(o1, _mm_sub_ps(at, jmad(ax, _mm_set1_ps(rdf(rd32(G - 0x7EEC))), z))); c_stv(out, ldg(T + 0x1D0)); c_stv(o2, ax); return; }
    case 1: s = 1.0f - r_fit(r_ramp(rd32(G - 0x7FDC), rdf(D + 0x90), rdf(D + 0x94) * k + 0.0f, jlen(jlen2(_mm_sub_ps(p, at))))); break;
    case 2: {
        const V d = _mm_sub_ps(at, p), ax = _mm_sub_ps(z, ldg(T + 0xD0)); const float l = jlen2(d), s1 = 1.0f - r_fit(r_ramp(rd32(G - 0x7FDC), rdf(D + 0x90), rdf(D + 0x94) * k + 0.0f, jlen(l)));
        const float a = rdf(D + 0xB0), b = jrec(k) * rdf(D + 0xB4) + 0.0f; const V n = l > rdf(rd32(G - 0x7EDC)) ? jmad(d, _mm_set1_ps(jrsq(l)), z) : ax, e = jmad(ax, n, z);
        s = r_fit(jrec(b - a) * (b - ((j0(e) + j1(e)) + j2(e))) + 0.0f) * s1; break; }
    case 3: {
        V m[4]; for (uint32_t i = 0; i < 4; i++) m[i] = ldg(T + 0xB0 + 16 * i); const KInv v = k_inv(m);
        const V x = w_max(_mm_sub_ps(_mm_andnot_ps(_mm_set1_ps(-0.0f), _mm_add_ps(jdir(v.r, at), v.t)), ldg(D + 0x140)), z); s = 1.0f - r_fit(jlen(jlen2(x)) / (rdf(D + 0x150) * k + 0.0f)); break; }
    default: return;
    }
    c_stv(out, jmad(ldg(T + 0x1D0), _mm_set1_ps(s), z));
}
/* ---- 00221F90: the sparks and strips of an effect (+70 their list, next +A0) that can be seen go to a picture ---- */
static void n_221F90(ppu_context* c)
{
    const uint32_t D = (uint32_t)c->gpr[3], P = (uint32_t)c->gpr[4]; if (!(rd32(P + 0x284) & 1)) return;
    const uint32_t G = r_toc(c, -0x7C8C), T = rd32(G - 0x8000), Q = rd32(G - 0x7F9C); vm_write64((uint32_t)c->gpr[1] + 0x10, c->lr); JFrame f(c, 0x200); const uint32_t it = f.b + 0x70, box = f.b + 0xA0;
    vm_write32(it + 4, rd32(T)); vm_write32(T, it); vm_write32(it, D + 0x70); const V z = _mm_setzero_ps(), half = _mm_set1_ps(0.5f), sg = _mm_set1_ps(-0.0f); V m[4] = {}; bool have = false; uint32_t what = 0; uint64_t lod = 0;
    auto wait = [&](uint32_t e) { if (rd32(e + 0xBC) && rd32(Q + 0x58)) { c->gpr[3] = Q; c->gpr[4] = e + 0xB8; func_002CFFE0(c); drain(c); } };   /* 002208A0: its job is done */
    for (;;) {
        const uint32_t e = rd32(rd32(it)); vm_write32(it, e + 0xA0); if (!e) break; if (const uint32_t n = rd32(e + 0xA0)) { w_pre(n + 0x60); w_pre(n + 0xA0); }
        wait(e); const uint32_t live = rd32(e + 0x88) + (uint16_t)rd16(e + 0x8C) + (uint16_t)rd16(e + 0x8E);
        if (!live) {   /* nothing left of it */
            c->gpr[3] = D + 0x70; c->gpr[4] = e; func_004AD270(c); drain(c); const uint32_t nx = rd32(e + 0xA0), pv = rd32(e + 0xA4); vm_write32(pv ? pv + 0xA0 : D + 0x70, nx); vm_write32(nx ? nx + 0xA4 : D + 0x74, pv); vm_write32(e + 0xA4, 0); vm_write32(e + 0xA0, 0);
            wait(e); const uint32_t R = rd32(G - 0x7FB0), fr = rd32(R + 0x24), n = rd32(R + 0x40); vm_write32(R + 0x24, e); vm_write32(R + 0x40, n - 1); vm_write32(e, fr); continue;
        }
        if (!rd32(e + 0x94)) continue;
        if (!have) {
            have = true; what = rd32(rd32(D + 0x14) + 0x1E0); c->gpr[3] = D; c->gpr[4] = what; func_0021A4E0(c); drain(c); lod = c->gpr[3]; const uint32_t w = rd32(D + 0x34), o = rd32(w + 0x180);
            if (!o) { m[0] = _mm_setr_ps(1, 0, 0, 0); m[1] = _mm_setr_ps(0, 1, 0, 0); m[2] = _mm_setr_ps(0, 0, 1, 0); m[3] = _mm_setr_ps(0, 0, 0, 1); }
            else {
                const uint32_t j = rd32(w + 0x184); const int32_t ty = (int32_t)rd32(c_vcall(c, o, 8) + 4); uint32_t a = f.b + 0xE0; if (ty > 3 && ty <= 0x68) a = rd32(o + 0xF8) + ((j + 1) << 6); else { c->gpr[3] = a; c->gpr[4] = o; func_003576C8(c); drain(c); }
                for (uint32_t i = 0; i < 4; i++) m[i] = ldg(a + 16 * i);
            }
        }
        const V mn = _mm_setr_ps(rdf(e + 0x60), rdf(e + 0x64), rdf(e + 0x68), rdf(e + 0x68)), mx = _mm_setr_ps(rdf(e + 0x6C), rdf(e + 0x70), rdf(e + 0x74), rdf(e + 0x74)), mid = jmad(_mm_add_ps(mn, mx), half, z), h = _mm_sub_ps(mx, mid);   /* 00385700 */
        const V at = _mm_add_ps(jmad(m[2], jspl(mid, 2), jmad(m[1], jspl(mid, 1), jmad(m[0], jspl(mid, 0), z))), m[3]);
        const V r = _mm_add_ps(_mm_add_ps(jmad(jspl(h, 0), _mm_andnot_ps(sg, m[0]), z), jmad(jspl(h, 1), _mm_andnot_ps(sg, m[1]), z)), jmad(jspl(h, 2), _mm_andnot_ps(sg, m[2]), z));
        c_stv(box, _mm_sub_ps(at, r)); c_stv(box + 16, _mm_add_ps(at, r));
        if (!wk_tree(P + 0x800, box)) continue;
        c->gpr[3] = P; c->gpr[4] = lod; c->gpr[5] = 0; c->gpr[6] = what; c->gpr[7] = 0; c->gpr[8] = e; jvcall(c, P, 0x54);
    }
    c->gpr[3] = it; func_004AD210(c); drain(c);
}
/* ---- 00287058: the tasks of a frame, two lists {+4 tasks, +8 count, +10 room} at +BB78 (while something is loaded, r4 = 0: only the second one, or the trains get moved while no time passes and are gone): what hangs on something comes after it, then every task is asked until it says 1 = done ----
 * A task is part +A0 of an object: +0 table (+8 do it, +C which task goes first), +4 its number. */
PORT_LOCAL_NS {
inline uint32_t r_first(ppu_context* c, uint32_t t)
{
    const uint32_t d = rd32(rd32(t) + 0xC), f = rd32(d), o = t - 0xA0;
    if (f == PGM(0x4BEAD0)) { const uint32_t p = rd32(o + 0xE40); if (p && rd32(p + 0xA8) != 0xFFFFFFFFu) return p + 0xA0; } else if (f != PGM(0x4D1280)) { c->gpr[3] = t; r_opd(c, d); return (uint32_t)c->gpr[3]; }
    const uint32_t p = rd32(o + 0x1C); return p && rd32(p + 0xA8) != 0xFFFFFFFFu ? p + 0xA0 : 0;   /* 00354780 */
}
inline uint32_t r_do(ppu_context* c, uint32_t t)
{
    const uint32_t d = rd32(rd32(t) + 8); c->lr = PGM(0x00287530u);   /* zone_vwatch() looks for this one */
    if (rd32(d) != PGM(0x4D1288)) { c->gpr[3] = t; r_opd(c, d); return (uint32_t)c->gpr[3]; }
    const uint32_t r = c_vcall(c, t - 0xA0, 0x8C); c->gpr[3] = t - 0xA0; func_00354D88_nat(c); drain(c); return r;   /* 00354F20 */
}
void r_tasks(ppu_context* c, uint32_t G, uint32_t L)
{
    const uint32_t H = rd32(G - 0x8000), n = rd32(L + 8); auto push = [&] { c->gpr[3] = H; func_00362588(c); drain(c); }; auto pop = [&] { c->gpr[3] = H; func_00362820(c); drain(c); }; auto give = [&](uint32_t p) { c->gpr[3] = H; c->gpr[4] = p; func_00361CE8(c); drain(c); };
    push(); const uint32_t A = fx_alloc(c, H, 4 * n, 16); push(); const uint32_t B = fx_alloc(c, H, 4 * n, 16); for (uint32_t i = 0; (int32_t)i < (int32_t)n; i++) wk_w32(B + 4 * i, 0xFFFFFFFFu);
    const uint32_t C = fx_alloc(c, H, 4 * n, 16), S = fx_alloc(c, H, 0x80, 16), I = rd32(L + 4); uint32_t m = 0, sp = 0;
    for (uint32_t i = 0; (int32_t)i < (int32_t)n; i++) {
        if (i + 6 < n) if (const uint32_t t = rd32(I + 4 * i + 24)) { w_pre(t); w_pre(t - 0xA0); }
        uint32_t t = rd32(I + 4 * i), cur = i; if (!t || (int32_t)rd32(B + 4 * i) >= 0) continue; uint32_t up = 0xFFFFFFFFu;
        for (;;) {   /* first what it hangs on */
            t = r_first(c, t); if (!t) break; const uint32_t j = rd32(t + 4); up = rd32(B + 4 * j); if ((int32_t)up >= 0) break;
            uint32_t k = 0; while (k < sp && rd32(S + 4 * k) != cur) k++;
            if (k < sp) { cur = rd32(S + 4 * sp - 4); up = rd32(B + 4 * rd32(S + 4 * sp - 8)); sp--; break; }   /* round in a circle */
            wk_w32(S + 4 * sp, cur); sp++; cur = j;
        }
        for (;;) { wk_w32(B + 4 * cur, m); wk_w32(A + 4 * m, up); wk_w32(C + 4 * m, rd32(I + 4 * cur)); up = m++; if (!sp) break; cur = rd32(S + 4 * --sp); }
    }
    wk_w32(L + 8, 0); if ((int32_t)rd32(L + 0x10) < (int32_t)m) { c->gpr[3] = L + 4; c->gpr[4] = m; func_00495360(c); drain(c); }   /* 004BCBB8 */
    { const uint32_t T = rd32(L + 4); for (uint32_t i = 0; i < m; i++) wk_w32(T + 4 * i, rd32(C + 4 * i)); wk_w32(L + 8, m); for (uint32_t i = 0; i < m; i++) wk_w32(rd32(T + 4 * i) + 4, i); }
    give(S); give(C); give(B); pop(); const uint32_t D = fx_alloc(c, H, m, 16); for (uint32_t i = 0; i < m; i++) wk_w8(D + i, 0);
    if (m) {
        const uint64_t r30 = c->gpr[30]; c->gpr[30] = G; ps3_taskwait_begin(); int32_t i = 0, to = (int32_t)m;
        for (;;) {
            int32_t lo = 0x7FFFFFFF, hi = -1;
            while (i < to) {
                if (rd8(D + (uint32_t)i)) { i++; continue; }
                const int32_t p = (int32_t)rd32(A + 4 * (uint32_t)i); const uint32_t T = rd32(L + 4);
                if (p < 0 || rd8(D + (uint32_t)p)) {
                    if (i + 2 < to) { const uint32_t o = rd32(T + 4 * (uint32_t)i + 8) - 0xA0; w_pre(o); w_pre(o + 0x40); w_pre(o + 0x80); w_pre(o + 0xC0); w_pre(o + 0x100); w_pre(o + 0x140); w_pre(o + 0x180); }
                    if (r_do(c, rd32(T + 4 * (uint32_t)i)) == 1) { wk_w8(D + (uint32_t)i, 1); i++; continue; }
                    if (lo > i) lo = i;
                }
                i++; if (hi <= i) hi = i;
            }
            if (hi <= lo) break; to = hi; i = lo; ps3_taskwait_spin();
        }
        ps3_taskwait_end(); c->gpr[30] = r30;
    }
    give(D); give(A); pop();
}
}
static void n_287058(ppu_context* c)
{
    const uint32_t W = (uint32_t)c->gpr[3], G = r_toc(c, -0x7C08), far1 = W + 0x10000; const bool all = (c->gpr[4] & 0xFF) != 0; vm_write64((uint32_t)c->gpr[1] + 0x10, c->lr); JFrame f(c, 0x1C0);
    auto call = [&](void (*fn)(ppu_context*), uint32_t a, uint32_t b = 0) { c->gpr[3] = a; c->gpr[4] = b; fn(c); drain(c); };
    call(func_000BF150, rd32(G - 0x7FE4)); func_00401698_par(c); drain(c); if (all) { call(func_0020AB18_nat, far1 - 17500); call(func_0006C9A0, W); call(func_00181498, rd32(G - 0x7FE0)); }
    for (uint32_t k = all ? 0 : 1; k < 2; k++) if (rd32(far1 - 17544 + 20 * k + 8)) r_tasks(c, G, far1 - 17544 + 20 * k);
    func_00401660_par(c); drain(c); func_00401628(c); drain(c); call(func_0006C9A0, W); if (!all) return;
    call(func_00209DD8, far1 - 17500, 1); call(func_0020AB18_nat, far1 - 17500); call(func_0006C9A0, W); call(func_00209DD8, far1 - 17500, 6); call(func_000B3688, far1 - 17176); call(func_00264DD8, far1 - 17088);
}
/* ---- 00098520: which thing nearby a character's help or thought goes to: near enough, not used lately, the best mark ---- */
PORT_LOCAL_NS {
inline bool r_has(uint32_t S, uint32_t e)   /* 0047BB00: S +C0 {entries of 160, count} already has this one */
{
    const uint32_t A = rd32(rd32(e + 0x14) + 0xC), B = rd32(rd32(rd32(e + 0x18) + 0x14) + 0xC); uint32_t p = rd32(S + 0xC0); for (int32_t n = (int32_t)rd32(S + 0xC4); n > 0; n--, p += 0x160) if (rd32(p + 8) == A && rd32(p + 12) == B) return true; return false;
}
inline int32_t r_find(uint32_t v, uint32_t x, uint32_t step) { const uint32_t p = rd32(v); const int32_t n = (int32_t)rd32(v + 4); for (int32_t i = 0; i < n; i++) if (rd32(p + step * (uint32_t)i) == x) return i; return -1; }
}
static void n_098520(ppu_context* c)
{
    const uint32_t S = (uint32_t)c->gpr[3], G = r_toc(c, -0x7EE8); const uint64_t how = c->gpr[4] & 0xFF; const float big = rdf(rd32(G - 0x7FFC) + 0x28); JFrame f(c, 0x1A0);
    c->gpr[3] = 0; func_0020F750(c); drain(c); if (!(uint32_t)c->gpr[3]) return; func_00355188_nat(c); drain(c); const V me = w_vr(c, 2);
    int32_t left = (int32_t)rd32(S + 0xF0); for (int32_t i = 0; i < (int32_t)rd32(S + 0xC4); i++) { const uint32_t p = rd32(S + 0xC0) + 0x160 * (uint32_t)i; if (rd32(p + 0x14) != 0xFFFFFFFFu) left -= (int32_t)rd32(p + 0x20); else { c->gpr[3] = p; func_00090690(c); drain(c); left -= (int32_t)c->gpr[3]; } }
    if (left <= 0) return;
    const uint32_t T = rd32(G - 0x7FE4), Q = rd32(G - 0x8000), it = f.b + 0x7C; vm_write32(it, Q + 0x60); vm_write32(it + 4, rd32(T)); vm_write32(T, it);
    for (;;) {
        const uint32_t e = rd32(rd32(it)); vm_write32(it, e + 0x298); if (!e) break; if (const uint32_t n = rd32(e + 0x298)) { w_pre(n + 0x14); w_pre(n + 0x298); }
        if (!r_has(S, e)) { stvr(c, 2, me); c->gpr[3] = e; func_000937C8(c); drain(c); }
    }
    uint64_t open = 0; for (int32_t i = 0; i < (int32_t)rd32(S + 0xC4); i++) if (!(rd32(rd32(S + 0xC0) + 0x160 * (uint32_t)i + 0x10) & 0x10)) { open = 1; break; }
    const uint32_t ck = rd32(G - 0x7F50); const float t = (float)(double)(int64_t)((uint64_t)rd32(ck + 4) - (uint64_t)rd32(S + 0x70)) * rdf(G - 0x7EA8);   /* 00387F98 on {10, 20, 0, 1} */
    const float a = (t - 10.0f) / (20.0f - 10.0f), a1 = a - 1.0f >= 0.0f ? 1.0f : a, late = (a1 >= 0.0f ? a1 : 0.0f) * (1.0f - 0.0f) + 0.0f; const bool early = rdf(rd32(G - 0x7E9C)) > fabsf(late); const int32_t now = (int32_t)rd32(ck + 4);
    uint32_t best = 0; float mark = -big;
    for (uint32_t e = rd32(Q + 0x40); e; e = rd32(e + 0x290)) {
        if (const uint32_t n = rd32(e + 0x290)) { w_pre(n); w_pre(n + 0x230); w_pre(n + 0x290); } if (r_has(S, e)) continue;
        const uint32_t ty = rd32(c_vcall(c, e, 8) + 4); if (r_find(S + 0xA0, ty, 4) != -1) continue; const int32_t k = r_find(S + 0x90, ty, 0x30); if (k != -1 && (int32_t)rd32(rd32(S + 0x90) + 0x30 * (uint32_t)k + 0x20) > now) continue;
        const int32_t at = r_find(S + 0xD0, e, 4); if ((at == 0 || (at != -1 && early)) && !(rd32(e + 0x230) & 0x200)) continue;
        if ((int32_t)c_vcall(c, e, 0x78) > left) continue;
        c->gpr[3] = f.b + 0xD0; c->gpr[4] = e; func_00090790(c); drain(c); const V b = ldg(f.b + 0xD0), q = jmad(_mm_sub_ps(me, b), _mm_sub_ps(me, b), _mm_setzero_ps()); const float d = jlen(j0(q) + j1(q)), r = w_lane(b, 3); float v = r - d; if (0.0f >= v) continue;
        if ((rd32(e + 0x230) & 0x30) && w_gt(_mm_sub_ps(_mm_set1_ps(r), ldg(Q + 0x170)), _mm_set1_ps(d), 15)) { c->gpr[3] = e; func_00093B88(c); drain(c); continue; }
        c->gpr[3] = e; c->gpr[4] = how; c->gpr[5] = open; func_00092690(c); drain(c); if (!(c->gpr[3] & 0xFF)) continue;
        if (at != -1) { const float w = (float)((double)(float)(double)at * (double)late + (double)late), one = rdf(rd32(G - 0x7E90)); v = v * _mm_cvtss_f32(w_min(_mm_set_ss(w), _mm_set_ss(one))) + 0.0f; }
        if (v > mark) { best = e; mark = v; }
    }
    if (const uint32_t was = rd32(S + 0x78); was != best) { if (was) { c->gpr[3] = was + 8; c->gpr[4] = S + 0x78; func_0037CA98(c); drain(c); } vm_write32(S + 0x78, best); if (best) { c->gpr[3] = best + 8; c->gpr[4] = S + 0x78; func_0037CC78(c); drain(c); } }
    c->gpr[3] = it; func_0047BAA0(c); drain(c);
}
/* ---- 000B0ED0: the scenery of a picture, shared out among jobs: per kind of drawing as many parts as it had pieces last time ----
 * K: +0 the picture (+8A0 its jobs), +80 what the jobs read, +380 the parts {list of 50, count, -, room}. A part: +0 of how many, +4 which, +18 pieces found, +30 view, +34 kind, +40 its job. */
static void n_0B0ED0(ppu_context* c)
{
    const uint32_t K = (uint32_t)c->gpr[3], view = (uint32_t)c->gpr[5], P = rd32(K), J = rd32(P + 0x8A0); if (!J) { func_000B0ED0(c); drain(c); return; }
    JFrame f(c, 0x350); const uint32_t A = K + 0x380; c->gpr[3] = f.b + 0x88; c->gpr[4] = J; c->gpr[5] = 0; func_002CFDB8(c); drain(c); c->gpr[3] = K + 0x1B0; c->gpr[4] = f.b + 0x80; func_000FB058(c); drain(c);
    int32_t had[0x80] = {}; int32_t all = 0; { uint32_t p = rd32(A); for (int32_t n = (int32_t)rd32(A + 4); n > 0; n--, p += 0x50) { const int32_t k = (int32_t)rd32(p + 0x18); all += k; had[rd32(p + 0x34) & 0x7F] += k; } }
    const uint32_t T = rd32(r_toc(c, -0x7C2C) - 0x7FF8) + view * 0x1E8 + 0x3C, room = (uint32_t)all + 0x40; uint32_t kd[0x78]; int32_t parts[0x78], sum = 0;
    for (uint32_t k = 0; k < 0x78; k++) { kd[k] = rd32(T + 4 * k); if (kd[k] - 121u > (uint32_t)-123) kd[k] = 0; else { w_pre(kd[k]); w_pre(kd[k] + 0x88); w_pre(kd[k] + 0x1FC); w_pre(kd[k] + 0x2C0); } }
    for (uint32_t k = 0; k < 0x78; k++) if (kd[k]) { const int32_t x = (int32_t)((uint32_t)had[k] << 3); parts[k] = rd8(kd[k] + 0x88) ? 8 : (room ? (room == 0xFFFFFFFFu ? (int32_t)(0u - (uint32_t)x) : x / (int32_t)room) : 0) + 1; sum += parts[k]; }
    if ((int32_t)rd32(A + 0xC) < sum) { c->gpr[3] = A; c->gpr[4] = (uint64_t)(int64_t)sum; func_00484A48(c); drain(c); } if ((int32_t)rd32(A + 4) >= 0) wk_w32(A + 4, 0); else { c->gpr[3] = A; c->gpr[4] = 0; func_00485330(c); drain(c); }
    for (uint32_t k = 0; k < 0x78; k++) {
        const uint32_t d = kd[k]; if (!d) continue; uint32_t more = 0; if (rd8(d + 0x1FC) || rd8(d + 0x2C0)) { c->gpr[3] = d; c->gpr[4] = P; jvcall(c, d, 0x14); if (!rd32(d + 0x24)) { const uint32_t x = rd32(d + 0x1C); more = x + rd32(x + 0x10); } else { c->gpr[3] = d; func_0025A990(c); drain(c); more = (uint32_t)c->gpr[3]; } }
        for (int32_t s = 0; s < parts[k]; s++) {
            const uint32_t i = rd32(A + 4); if ((int32_t)rd32(A + 0xC) < (int32_t)(i + 1)) { c->gpr[3] = A; c->gpr[4] = (uint64_t)(int64_t)(int32_t)(i + 1); func_004852B8(c); drain(c); }
            const uint32_t e = rd32(A) + 0x50 * i; w_pre(e + 0x80); wk_w32(A + 4, i + 1); vm_write16(e + 0x40, 0); wk_w32(e + 0x48, 0xFFFFFFFFu); wk_w32(e + 4, (uint32_t)s); wk_w32(e + 0x30, view); wk_w32(e + 0x44, 0); wk_w32(e, (uint32_t)parts[k]); wk_w32(e + 0x10, 0); wk_w32(e + 0x34, k); wk_w32(e + 0x38, 0);
            FxEnt E[8]; uint32_t n = 0; E[n++] = { 0x300, K + 0x80, 1 }; E[n++] = { 0x280, d + 0x80, 1 }; E[n++] = { 0x10, e, 1 }; E[n++] = { 0x2400, rd32(f.b + 0x80), 1 }; if (more) { E[n++] = { 0x100, rd32(d + 0x1C), 1 }; E[n++] = { 0xC00, more, 1 }; } E[n++] = { 0x20, e + 0x10, 2 }; E[n++] = { 0, 0, 0 };   /* 00298A50 */
            fx_job(c, f.b + 0x98, J, 6, E, n, 1); vm_write64(e + 0x40, vm_read64(f.b + 0x98)); wk_w32(e + 0x48, rd32(f.b + 0xA0));
            c->gpr[3] = P; c->gpr[4] = d; c->gpr[5] = 0; c->gpr[6] = (uint32_t)~i; c->gpr[7] = 0; c->gpr[8] = 0; jvcall(c, P, 0x54);
        }
    }
}
/* ---- the physics world o: 0020A340 sorts new boxes into its three rows of box ends (+DC, +EC, +FC, entries {side, value, box}, a box: +70 its places in the rows), 0020AB18 works out what touches what for all bodies that moved ---- */
PORT_LOCAL_NS {
inline void r_w16(uint32_t ea, uint32_t v) { if (__builtin_expect(!g_v243a_stflag[ea >> 7], 1)) { const uint16_t x = _byteswap_ushort((uint16_t)v); memcpy(vm_base + ea, &x, 2); } else vm_write16(ea, (uint16_t)v); }
inline void r_cp12(uint32_t to, uint32_t from) { wk_w32(to, rd32(from)); wk_w32(to + 4, rd32(from + 4)); wk_w32(to + 8, rd32(from + 8)); }
inline bool r_after(uint32_t a, uint32_t b, float zero)   /* 00205AB0 > 0 */
{
    const float d = rdf(a + 4) - rdf(b + 4); if (d > zero) return true; if (d < zero) return false; const uint32_t s = rd8(a); if (rd8(b) == s) return false; return (s != 0) == (rd32(a + 8) == rd32(b + 8));
}
}
static void n_20A340(ppu_context* c)
{
    const uint32_t R = (uint32_t)c->gpr[3], G = r_toc(c, -0x7CC0), S = R + 0xDC, H = rd32(G - 0x7FF8); const uint64_t how = c->gpr[4]; const int32_t old = (int32_t)c->gpr[5], nw = (int32_t)c->gpr[6], tot = old + nw; const uint32_t ob = 12u * (uint32_t)old, nb = 12u * (uint32_t)nw; JFrame f(c, 0x1D0); const uint32_t grid = f.b + 0xB0;
    const float big = rdf(rd32(G - 0x7FA0) + 0x28), zero = rdf(G - 0x7FB8); V lo = _mm_set1_ps(big), hi = _mm_set1_ps(-big); auto call = [&](void (*fn)(ppu_context*), uint32_t a, uint32_t b = 0) { c->gpr[3] = a; c->gpr[4] = b; fn(c); drain(c); };
    { const uint32_t p0 = rd32(S) + ob, p1 = p0 + nb; for (uint32_t p = p0; p < p1; p += 24) { const uint32_t b = rd32(p + 8); hi = w_max(hi, ldg(b + 16)); lo = w_min(lo, ldg(b)); } }
    c_stv(f.b + 0xA0, hi); c_stv(f.b + 0x90, lo); call(func_00362588, H); c->gpr[3] = grid; c->gpr[4] = R; c->gpr[5] = how; c->gpr[6] = (uint64_t)(int64_t)(tot / 2); c->gpr[7] = f.b + 0x90; func_0020DCE8(c); drain(c);
    { const uint32_t p0 = rd32(S), p1 = p0 + ob; for (uint32_t p = p0; p < p1; p += 12) { if (p + 72 < p1) w_pre(rd32(p + 68)); if (!rd8(p)) call(func_0020D890, grid, rd32(p + 8)); } }
    { const uint32_t p0 = rd32(S) + ob, p1 = p0 + nb; for (uint32_t p = p0; p < p1; p += 24) { const uint32_t b = rd32(p + 8); call(func_0020E2A0, grid, b); call(func_0020D890, grid, b); } }
    for (uint32_t ax = 0; ax < 3; ax++) {
        const uint32_t row = rd32(S + 16 * ax), at = 0x70 + 4 * ax; c->gpr[3] = row + ob; c->gpr[4] = row + ob + nb; c->gpr[5] = (uint64_t)(int64_t)nw; c->gpr[6] = rd32(G - 0x7EE8); func_004A8828(c); drain(c); auto note = [&](uint32_t p, int32_t k) { r_w16(rd32(p + 8) + at + 2 * rd8(p), (uint32_t)k); };
        if (!old) { for (int32_t i = 0; i < nw; i++) note(row + ob + 12 * (uint32_t)i, i); continue; }
        call(func_00362588, H); uint32_t d = rd32(G - 0x7EE4), buf; if (d & 1) d = rd32(rd32(H) + d - 1);
        if (rd32(d) == PGM(0x361EC0)) { buf = fx_alloc(c, H, 12u * (uint32_t)tot, 16); c->gpr[3] = buf; c->gpr[4] = row; c->gpr[5] = 12u * (uint32_t)tot; func_00447DAC_nat(c); drain(c); }
        else { vm_write32(f.b + 0x7C, 12u * (uint32_t)tot); vm_write32(f.b + 0x80, 16); c->gpr[3] = H; c->gpr[4] = f.b + 0x7C; c->gpr[5] = row; r_opd(c, d); buf = (uint32_t)c->gpr[3]; }
        uint32_t a = buf, b = buf + ob, to = row; const uint32_t ae = b, be = b + nb; int32_t k = 0;
        while (a < ae && b < be) { uint32_t& t = r_after(a, b, zero) ? b : a; if (a + 108 < ae) w_pre(rd32(a + 104) + at); note(t, k++); r_cp12(to, t); t += 12; to += 12; }
        if (a < ae) { c->gpr[3] = to; c->gpr[4] = a; c->gpr[5] = ae - a; func_00447DAC_nat(c); drain(c); } else if (b < be) { c->gpr[3] = to; c->gpr[4] = b; c->gpr[5] = be - b; func_00447DAC_nat(c); drain(c); }
        for (; k < tot; k++, to += 12) { if (k + 8 < tot) w_pre(rd32(to + 104) + at); note(to, k); }
        call(func_00362820, H);
    }
    call(func_00362820, H);
}
static void n_20AB18(ppu_context* c)   /* a body: +98 list of those that moved, +A8 whose it is, +AC its pairs {next, pair, other}, +B4 how often it moved, +B2 in the list of this round */
{
    const uint32_t W = (uint32_t)c->gpr[3], G = r_toc(c, -0x7CC0), Q = W + 0x12C; JFrame f(c, 0x20F0); auto call = [&](void (*fn)(ppu_context*), uint32_t a, uint32_t b = 0, uint32_t d = 0) { c->gpr[3] = a; c->gpr[4] = b; c->gpr[5] = d; fn(c); drain(c); };
    w_fresh(c, W); call(func_0020A930, W); const uint32_t T = rd32(G - 0x8000), it = f.b + 0x70, L = f.b + 0x90; vm_write32(f.b + 0x80, L); vm_write32(f.b + 0x84, 0); vm_write32(it + 4, rd32(T)); vm_write32(T, it); vm_write32(it, Q); uint32_t n = 0;
    auto add = [&](uint32_t b) { const bool dirty = rd8(b + 0xC0) != 0; wk_w8(b + 0xB2, 1); if (dirty) call(func_00200BC0, b); if (n > 0x7FF) return false; vm_write32(f.b + 0x84, n + 1); vm_write32(L + 4 * n++, b); return true; };
    while (const uint32_t b = rd32(Q)) {
        const uint32_t nx = rd32(b + 0x98), pv = rd32(b + 0x9C); if (nx) { w_pre(nx + 0x98); w_pre(nx + 0xC0); } wk_w32(pv ? pv + 0x98 : Q, nx); wk_w32(nx ? nx + 0x9C : Q + 4, pv); wk_w32(b + 0x9C, 0); wk_w32(b + 0x98, 0);
        const bool in = rd8(b + 0xB2) != 0; wk_w8(b + 0xB1, 0); if (!in && !add(b)) continue;
        for (uint32_t e = rd32(b + 0xAC); e; e = rd32(e)) {
            if (const uint32_t x = rd32(e)) { w_pre(rd32(x + 4)); w_pre(rd32(x + 8) + 0xA8); }
            const uint32_t o = rd32(e + 8), p = rd32(e + 4); const int32_t x = (int32_t)rd32(b + 0xB4), y = (int32_t)rd32(o + 0xB4), v = x < y ? y : x; if ((int32_t)rd32(p + 0x20) >= v) continue;
            const bool oin = rd8(o + 0xB2) != 0; wk_w32(p + 0x20, (uint32_t)v); if (!oin && !add(o)) continue;
            c->gpr[4] = rd32(o + 0xA8); c_vcall(c, rd32(b + 0xA8), 0xC4); c->gpr[4] = rd32(b + 0xA8); c_vcall(c, rd32(o + 0xA8), 0xC4);
            const uint32_t had = rd32(p); call(func_0035A1D8, W, p); c->gpr[3] = W; c->gpr[4] = rd8(p + 0x24); c->gpr[5] = b; c->gpr[6] = o; c->gpr[7] = p; func_0035F460_nat(c); drain(c);
            if (rd8(p + 0x25)) { if (rd32(p)) call(func_0035A1D8, W, p); else wk_w8(p + 0x25, 0); }
            if (had || rd32(p)) call(func_002056E0, W, b, o);
        }
    }
    for (uint32_t i = 0; i < n; i++) { const uint32_t b = rd32(L + 4 * i), x = rd32(b + 0xA8); if (i + 3 < n) w_pre(rd32(L + 4 * i + 12) + 0xA8); wk_w8(b + 0xB2, 0); c_vcall(c, x, 0xBC); }
    call(func_004A76B0, it); call(func_004A76A8, f.b + 0x80);
}
/* ---- small steps of the drawing ---- */
static void n_25E190(ppu_context* c)   /* where in the picture this pass draws, for the kinds of drawing that ask (+314 .. +320) */
{
    const uint32_t o = (uint32_t)c->gpr[3]; const int32_t i0 = (int32_t)rd32(o + 0x314), i1 = (int32_t)rd32(o + 0x318), i2 = (int32_t)rd32(o + 0x320); if (i0 < 0 && i1 < 0 && i2 < 0) return; const uint32_t G = r_toc(c, -0x7C2C); JFrame f(c, 0x110); const uint32_t v = f.b + 0xC0;
    auto tell = [&](uint32_t i, V x) { c_stv(v, x); c->gpr[3] = o; c->gpr[4] = i; c->gpr[5] = 1; c->gpr[6] = v; func_0025CD40_nat(c); drain(c); };
    if (i0 >= 0 || i1 >= 0) {
        c->gpr[3] = f.b + 0xA0; func_00196ED0(c); drain(c); const uint32_t r = f.b + 0xA0; const float x0 = rdf(r), y0 = rdf(r + 4), x1 = rdf(r + 8), y1 = rdf(r + 12), h = rdf(G - 0x7E30), g = rdf(G - 0x7E28), one = rdf(G - 0x7EF4);
        const float sx = (x1 - x0) * h, sy = (y1 - y0) * g, mx = (x1 + x0) * h, my = (float)((double)(y1 + y0) * (double)g + (double)one);
        if (i0 >= 0) tell((uint32_t)i0, _mm_setr_ps(sx, sy, mx, my)); if (i1 >= 0) { tell(rd32(o + 0x318), _mm_setr_ps(sx, sy, h, h)); tell(rd32(o + 0x31C), _mm_setr_ps(mx, my, h, h)); }
    }
    if (const uint32_t i = rd32(o + 0x320); (int32_t)i >= 0) tell(i, ldg(rd32(G - 0x7FE4) + 0x1870));
}
static void n_0B1608(ppu_context* c)   /* the scenery that is drawn, without looking at its kind */
{
    const uint32_t S = (uint32_t)c->gpr[3], Q = rd32(r_toc(c, -0x7E98) - 0x7FFC), a = rd32(Q + 0x110), b = rd32(Q + 0x114); JFrame f(c, 0xB0); vm_write32(Q + 0x110, rd32(S)); n_0B1470(c);
    for (int32_t i = 0; i < (int32_t)rd32(S + 8); i++) {
        const uint32_t L = rd32(S + 4); const int32_t n = (int32_t)rd32(S + 8); if (i + 6 < n) w_pre(rd32(L + 4 * i + 24)); if (i + 3 < n) { const uint32_t o = rd32(rd32(L + 4 * i + 12)); w_pre(o); w_pre(o + 0x324); } if (i + 1 < n) { const uint32_t o = rd32(rd32(L + 4 * i + 4)); tr_pre(rd32(o + 0x14)); tr_pre(rd32(o + 0x1C)); tr_pre(o + 0x40); tr_pre(o + 0x300); }
        const uint32_t e = rd32(L + 4 * i); vm_write32(Q + 0x114, e); const uint32_t o = rd32(e); c->gpr[3] = o; func_0025E418_nat(c); drain(c); c->gpr[4] = rd32(S); c_vcall(c, o, 0x14); c_vcall(c, o, 0x10);
    }
    vm_write32(Q + 0x114, b); vm_write32(Q + 0x110, a);
}
static void n_21C6FC(ppu_context* c)   /* where a part of an effect is after a time: grown, moved, turned */
{
    const uint32_t O = (uint32_t)c->gpr[3], D = (uint32_t)c->gpr[4], M = (uint32_t)c->gpr[5], how = rd32(D + 0xE8); const float t = (float)c->fpr[1]; const V z = _mm_setzero_ps(); V go = z;
    if (how == 0) go = _mm_setr_ps(rdf(D + 0xA8), rdf(D + 0xAC), rdf(D + 0xB0), rdf(D + 0xB0)); else if (how == 1) { V m[3] = { ldg(M), ldg(M + 16), ldg(M + 32) }; go = jdir(m, _mm_setr_ps(rdf(D + 0xA8), rdf(D + 0xAC), rdf(D + 0xB0), 0)); }
    const float s = (float)((double)t * (double)rdf(D + 0xCC) + 1.0); V m[4] = { _mm_setr_ps(s, 0, 0, 0), _mm_setr_ps(0, s, 0, 0), _mm_setr_ps(0, 0, s, 0), jw1(jmad(_mm_set1_ps(t), go, z)) }; const float turn = rdf(D + 0xD0);
    if (turn != 0.0f) {
        JFrame f(c, 0x140); stvr(c, 2, _mm_setr_ps(rdf(D + 0xB4), rdf(D + 0xB8), rdf(D + 0xBC), rdf(D + 0xBC))); c->fpr[1] = t * turn; c->gpr[3] = f.b + 0xA0; func_0037F948(c); drain(c); V r[4]; for (uint32_t i = 0; i < 4; i++) r[i] = ldg(f.b + 0xA0 + 16 * i);
        const V a = jdir(m, r[0]), b = jdir(m, r[1]), d = jdir(m, r[2]), e = _mm_add_ps(jdir(m, r[3]), m[3]); m[0] = a; m[1] = b; m[2] = d; m[3] = e;
    }
    for (uint32_t i = 0; i < 4; i++) c_stv(O + 16 * i, m[i]); c->gpr[3] = O;
}
static void n_444738(ppu_context* c) { c->fpr[1] = floorf((float)c->fpr[1]); }
