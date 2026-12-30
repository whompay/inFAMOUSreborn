/* Included by main_native.cpp only, after main_world2.h: the hottest functions of the main thread that were still lifted code (2026-12-29), written by hand, same results bit for bit.
 * Most of them walk lists of things that lie all over the memory, so the next ones are asked for ahead of time (w_pre).
 * Here: what lies under a point, boxes of scenery, the allocator of a frame, small loops over lists. */
void func_001D7E50(ppu_context*); void func_00114BC0(ppu_context*); void func_00324160(ppu_context*); void func_000B1470(ppu_context*); void func_000B1730(ppu_context*); void func_000EFDE0(ppu_context*);
void func_00362680(ppu_context*); void func_00361A30(ppu_context*); void func_0021A610(ppu_context*); void func_000DB480(ppu_context*); void func_0031F6B8(ppu_context*); void func_0034B660(ppu_context*);
void func_0044A5A8_nat(ppu_context*); void func_0025E418_nat(ppu_context*); void func_00280440(ppu_context*); void func_0031BBC8(ppu_context*); void func_002DA3C0(ppu_context*); void func_004CF518(ppu_context*); void func_0034AE78(ppu_context*); void func_000B0720(ppu_context*); void func_00484400(ppu_context*); void func_00484B78(ppu_context*); void func_004856A0(ppu_context*); void func_003621E0(ppu_context*); void func_004843A0(ppu_context*);
PORT_LOCAL_NS {
/* a descriptor {code, toc} */
inline void r_opd(ppu_context* c, uint32_t d) { c->ctr = rd32(d); c->gpr[2] = rd32(d + 4); ps3_indirect_call(c); drain(c); c->gpr[2] = PGM(0x0078BFC0ULL); }
inline uint32_t r_toc(const ppu_context* c, int32_t at) { return rd32((uint32_t)c->gpr[2] + at); }
inline uint64_t r_i64(double v) { return v != v || v <= -9223372036854775808.0 ? 0x8000000000000000ULL : v >= 9223372036854775807.0 ? 0x7FFFFFFFFFFFFFFFULL : (uint64_t)(int64_t)v; }
inline bool r_free(uint32_t p) { for (; p; p = rd32(p + 0x1C)) if (rd8(p + 0x58)) return false; return true; }   /* 0016DDD8: neither it nor what it hangs on is switched off */

/* ---- 001D7E50: which walkable piece lies under (or closest above) a place ----
 * A piece p: +14 its shape {+90 points, +98 faces, +A8 edges, +CC left out, +E4 already in the world}, +B0 placement, +104 its tree, +130 / +140 its box in a turned space (x and y at 60 degrees). */
int32_t r_tree(uint32_t n, float px, float py, float z0, float rad)   /* 0036C3A8: down a tree of lines; where a line is too close both sides count, the lower number wins (001DFC50) */
{
    for (;;) {
        const float s = (((rdf(n) * px + 0.0f) + (rdf(n + 4) * py + 0.0f)) + z0) - rdf(n + 8); int32_t k;
        if (s > rad) k = rd16(n + 0xE); else if (0.0f - rad > s) k = rd16(n + 0xC);
        else {
            int32_t a = rd16(n + 0xC), b = rd16(n + 0xE); if (a >= 0) a = r_tree(n + (uint32_t)a * 16, px, py, z0, rad); if (b >= 0) b = r_tree(n + (uint32_t)b * 16, px, py, z0, rad);
            return a == -1 ? b : b == -1 ? a : a < b ? a : b;
        }
        if (k < 0) return k; n += (uint32_t)k * 16;
    }
}
inline uint32_t r_face(uint32_t p, uint32_t q, V at, float rad)   /* 001E1358: the face of a piece under a place, 0: none */
{
    const uint32_t root = rd32(rd32(p + 0x104)); if (!root) return 0;
    if (!rd32(q + 0xE4)) { V m[4]; for (uint32_t i = 0; i < 4; i++) m[i] = ldg(p + 0xB0 + 16 * i); const KInv v = k_inv(m); at = _mm_add_ps(jdir(v.r, at), v.t); }
    const int32_t k = r_tree(root, j0(at), j1(at), 0.0f * j2(at) + 0.0f, rad); return k == -1 ? 0 : ((uint32_t)k << 1 & 0xFFFE) + rd32(q + 0x98);
}
inline bool r_plane(V A, V B, V C, V& out, float small, float thin)   /* 0037B6C8 */
{
    const V z = _mm_setzero_ps(), b = _mm_sub_ps(B, A), c = _mm_sub_ps(C, A), x = jcross(b, c); const float l = jlen(jlen2(b)) * jlen(jlen2(c)) + 0.0f; if (l < small) return false;
    const float s = jlen(jlen2(x)); if (fabsf(jrec(l) * s + 0.0f) < thin) return false;
    const V n = jxyz(jmad(_mm_set1_ps(jrec(s)), x, z)), d = jmad(A, n, z); out = _mm_blend_ps(n, _mm_set1_ps((j0(d) + j1(d)) + j2(d)), 8); return true;
}
inline V r_onface(uint32_t p, uint32_t q, V at, uint32_t face, float small, float thin)   /* 001E0F38: the place moved straight up or down onto the face */
{
    const uint32_t first = (uint16_t)rd16(face), last = (uint32_t)(uint16_t)rd16(face + 2) - 1; if ((int32_t)first >= (int32_t)last) return at;
    V m[4]; for (uint32_t i = 0; i < 4; i++) m[i] = ldg(p + 0xB0 + 16 * i);
    const uint32_t pts = rd32(q + 0x90), e = rd32(q + 0xA8); auto P = [&](uint32_t a) { const uint32_t x = pts + (uint32_t)(uint16_t)rd16(a) * 16; return jpoint(m, _mm_setr_ps(rdf(x), rdf(x + 4), rdf(x + 8), 1.0f)); };
    const V A = P(e + first * 4); V B = P(e + first * 4 + 4), n;
    for (uint32_t i = first + 1; (int32_t)i < (int32_t)last; i++) {
        const V C = P(e + i * 4 + 4);
        if (r_plane(A, B, C, n, small, thin)) { const V d = jmad(jw1(at), jxyz(n), _mm_setzero_ps()); const float t = jrec(j2(n)) * (w_lane(n, 3) - ((j0(d) + j1(d)) + j2(d))) + 0.0f; return jmad(_mm_setr_ps(0, 0, 1, 0), _mm_set1_ps(t), at); }
        B = C;
    }
    return at;
}
}
static void n_1D7E50(ppu_context* c)
{
    const uint32_t R = (uint32_t)c->gpr[3]; const int32_t which = (int32_t)c->gpr[7]; const V at = w_vr(c, 2); uint32_t list = rd32(R + 0x208); int32_t n;
    if (which == -1) n = (int32_t)rd32(R + 0x20C); else { const uint32_t t = rd32(R + 0x218), a = rd32(t + (uint32_t)which * 4); n = (int32_t)(rd32(t + (uint32_t)which * 4 + 4) - a); list += a * 4; }
    if (n == 1 && which != -1) { const uint32_t e = rd32(list); c->gpr[3] = e ? rd32(e + 4) : 0; return; }   /* the only one in a field of the grid is taken unseen; in the whole list it is looked at */
    if (n <= 0) { c->gpr[3] = 0; return; }
    const uint32_t G = r_toc(c, -0x7CF0), H = r_toc(c, -0x7CEC), I = r_toc(c, -0x7A38); const float k = rdf(G - 0x7F8C), big = rdf(rd32(G - 0x7FA4) + 0x28), rad = rdf(rd32(H - 0x7FD8)), small = rdf(I - 0x7FE4), thin = rdf(I - 0x7FDC);
    const V z = _mm_setzero_ps(), y = jmad(_mm_setr_ps(0.5f, -0.5f, 1.0f, 0.0f), jspl(at, 1), z), u = _mm_blend_ps(jmad(_mm_setr_ps(k, k, 0, 0), jspl(at, 0), y), jspl(at, 2), 8);
    float above = big, below = -big; uint32_t pa = 0, pb = 0;
    for (int32_t i = 0; i < 4 && i < n; i++) if (const uint32_t e = rd32(list + 4 * i)) w_pre(e);
    for (int32_t i = 0; i < n; i++) {
        if (i + 8 < n) w_pre(rd32(list + 4 * i + 32)); if (i + 3 < n) if (const uint32_t e = rd32(list + 4 * i + 12)) w_pre(rd32(e + 4) + 0x130);
        const uint32_t e = rd32(list + 4 * i), p = e ? rd32(e + 4) : 0; if (!p) continue;
        if (_mm_movemask_ps(_mm_and_ps(_mm_cmpge_ps(u, ldg(p + 0x130)), _mm_cmpge_ps(ldg(p + 0x140), u))) != 15) continue;
        const uint32_t q = rd32(p + 0x14); if (which == -1 && rd8(q + 0xCC)) continue;
        const uint32_t f = r_face(p, q, at, rad); if (!f) continue;
        const float h = j2(r_onface(p, q, at, f, small, thin));
        if (h > j2(at)) { if (above > h) { above = h; pa = p; } } else if (h > below) { below = h; pb = p; }
    }
    c->gpr[3] = pb ? pb : pa;
}
/* ---- 00114BC0: the box around all pieces of a placed object (pieces +20 {list, count}; a piece is 20 bytes: +0 bit 40 left out, +10 {+C box, +14 {+8 turned placement, +C placement}}) ---- */
static void n_114BC0(ppu_context* c)
{
    const uint32_t S = (uint32_t)c->gpr[3], G = r_toc(c, -0x7E0C), L = rd32(S + 0x20); const int32_t n = (int32_t)rd32(S + 0x24); const float big = rdf(rd32(G - 0x7FE0) + 0x28); V lo = _mm_set1_ps(big), hi = _mm_set1_ps(-big);
    const V z = _mm_setzero_ps(), one = _mm_set1_ps(1.0f), half = _mm_set1_ps(0.5f), sg = _mm_set1_ps(-0.0f);
    for (int32_t i = 0; i < n; i++) {
        if (i + 3 < n) w_pre(rd32(L + 32 * i + 0x70)); if (i + 1 < n && !(rd8(L + 32 * i + 32) & 0x40)) { const uint32_t p = rd32(L + 32 * i + 0x30), x = rd32(p + 0x14); w_pre(rd32(p + 0xC) + 0x10); w_pre(rd32(x + 8)); w_pre(rd32(x + 0xC)); }
        if (rd8(L + 32 * i) & 0x40) continue;
        const uint32_t p = rd32(L + 32 * i + 0x10), b = rd32(p + 0xC), x = rd32(p + 0x14), A = rd32(x + 8), B = rd32(x + 0xC); const V a0 = ldg(A), a1 = ldg(A + 16), a2 = ldg(A + 32), b0 = ldg(B), b1 = ldg(B + 16), b2 = ldg(B + 32); V m[4];
        for (int k = 0; k < 4; k++) m[k] = jmad(b2, jspl(a2, k), jmad(b1, jspl(a1, k), jmad(b0, jspl(a0, k), z)));
        m[3] = _mm_add_ps(m[3], ldg(B + 48)); const V off = _mm_setr_ps(rdf(b + 0x28), rdf(b + 0x2C), rdf(b + 0x30), 0); m[3] = _mm_blend_ps(_mm_add_ps(m[3], jdir(m, off)), one, 8);
        const V mn = _mm_setr_ps(rdf(b + 0x10), rdf(b + 0x14), rdf(b + 0x18), 1.0f), mx = _mm_setr_ps(rdf(b + 0x1C), rdf(b + 0x20), rdf(b + 0x24), 1.0f), mid = jmad(_mm_add_ps(mn, mx), half, z), e = _mm_sub_ps(mx, mid);   /* 00385700 */
        const V at = _mm_add_ps(jmad(m[2], jspl(mid, 2), jmad(m[1], jspl(mid, 1), jmad(m[0], jspl(mid, 0), z))), m[3]);
        const V r = _mm_add_ps(_mm_add_ps(jmad(jspl(e, 0), _mm_andnot_ps(sg, m[0]), z), jmad(jspl(e, 1), _mm_andnot_ps(sg, m[1]), z)), jmad(jspl(e, 2), _mm_andnot_ps(sg, m[2]), z));
        hi = w_max(hi, _mm_add_ps(at, r)); lo = w_min(lo, _mm_sub_ps(at, r));
    }
    wk_w8(S + 0x98, 1); c_stv(S + 0x50, lo); c_stv(S + 0x60, hi);
}
/* ---- 00324160: in which of the thin height layers a piece lies (only for things of kind 4) ---- */
static void n_324160(ppu_context* c)
{
    if (rd32((uint32_t)c->gpr[3] + 0x328) != 4) { c->gpr[3] = 0; return; }
    const uint32_t p = (uint32_t)c->gpr[4], G = r_toc(c, -0x7B4C), x = rd32(p + 0x14), b = rd32(p + 0xC), A = rd32(x + 8), B = rd32(x + 0xC); const V z0 = _mm_setzero_ps();
    const V m = jmad(ldg(A + 32), _mm_set1_ps(rdf(B + 0x28)), jmad(ldg(A + 16), _mm_set1_ps(rdf(B + 0x18)), jmad(ldg(A), _mm_set1_ps(rdf(B + 8)), z0)));   /* the third row: up */
    const float far1 = rdf(rd32(G - 0x7FD8) + 0x10); float z = (w_lane(m, 3) + rdf(B + 0x38)) + (j2(m) * rdf(b + 0x30) + (j1(m) * rdf(b + 0x2C) + (j0(m) * rdf(b + 0x28) + 0.0f)));
    if (-far1 > z || z > far1) z = (double)z > (double)far1 ? far1 : (double)z - (double)-far1 >= 0.0 ? z : -far1;
    const float layers = (float)((double)rdf(G - 0x7E58) / (double)(float)((double)far1 + (double)far1)), at = layers * (z + far1) + 0.0f; c->gpr[3] = (uint32_t)(r_i64((double)at) + 1);
}
/* ---- the scenery that is drawn, by kind: 000B1470 throws away what is gone, 000B1730 draws the rest ---- */
static void n_0B1470(ppu_context* c)   /* an entry: +8 its things (next +8, +14 what they draw, 0 = gone) */
{
    const uint32_t S = (uint32_t)c->gpr[3], T = rd32(r_toc(c, -0x7E98) - 0x7FE0); JFrame f(c, 0xD0); const uint32_t it = f.b + 0x70; auto call = [&](void (*fn)(ppu_context*), uint32_t a, uint32_t b = 0, uint32_t d = 0) { c->gpr[3] = a; c->gpr[4] = b; c->gpr[5] = d; fn(c); drain(c); };
    for (int32_t i = 0; i < (int32_t)rd32(S + 8);) {
        const uint32_t L = rd32(S + 4); const int32_t n = (int32_t)rd32(S + 8); if (i + 8 < n) w_pre(rd32(L + 4 * i + 32) + 8); if (i + 4 < n) if (const uint32_t g = rd32(rd32(L + 4 * i + 16) + 8)) w_pre(g + 0x14);
        const uint32_t e = rd32(L + 4 * i); uint32_t g = rd32(e + 8); if (g && rd32(g + 0x14)) { i++; continue; }
        vm_write32(it + 4, rd32(T)); vm_write32(T, it); vm_write32(it, g + 8); while (g && !rd32(g + 0x14)) { call(func_000B0720, S, e, g); g = rd32(rd32(it)); vm_write32(it, g + 8); }
        if (rd32(e + 8)) i++; else { call(func_00484400, S + 4, (uint32_t)i, 1); call(func_00484B78, S + 0x14, e); if (e) { call(func_004856A0, e + 8); call(func_003621E0, e); } }
        call(func_004843A0, it);
    }
}
static void n_0B1730(ppu_context* c)
{
    const uint32_t S = (uint32_t)c->gpr[3], G = r_toc(c, -0x7E98), Q = rd32(G - 0x7FFC), T1 = rd32(G - 0x7FAC), T2 = rd32(G - 0x7FA8); JFrame f(c, 0xF0); auto call = [&](uint32_t d) { if (d) r_opd(c, d); };
    vm_write32(Q + 0x110, rd32(S)); n_0B1470(c); c->gpr[3] = rd32(S + 4); c->gpr[4] = rd32(S + 8); c->gpr[5] = 4; c->gpr[6] = rd32(G - 0x7FD0); func_0044A5A8_nat(c); drain(c); wk_w8(S + 0x58, 1);
    int32_t was = -1, wassub = -1; uint32_t wasg = 0;
    for (int32_t i = 0; i < (int32_t)rd32(S + 8); i++) {
        const uint32_t L = rd32(S + 4); const int32_t n = (int32_t)rd32(S + 8); if (i + 6 < n) w_pre(rd32(L + 4 * i + 24)); if (i + 3 < n) { const uint32_t o = rd32(rd32(L + 4 * i + 12)); w_pre(o); w_pre(o + 0x324); } if (i + 1 < n) { const uint32_t o = rd32(rd32(L + 4 * i + 4)); tr_pre(rd32(o + 0x14)); tr_pre(rd32(o + 0x1C)); tr_pre(o + 0x40); tr_pre(o + 0x300); }
        const uint32_t e = rd32(L + 4 * i); vm_write32(Q + 0x114, e); const uint32_t o = rd32(e), g = rd32(e + 4); const int32_t ty = (int32_t)rd32(o + 0x324), sub = (int32_t)rd32(o + 0x328);
        if (ty != was) {
            if (was != -1) call(rd32(T1 + (uint32_t)was * 12 + 8));
            for (int32_t k = was + 1; k <= ty; k++) call(rd32(T1 + (uint32_t)k * 12));
            call(rd32(T1 + (uint32_t)ty * 12 + 4));
        }
        if (sub != -1 && (ty != was ? true : g != wasg)) call(rd32(T2 + (uint32_t)sub * 12 + 4));
        c->gpr[3] = o; func_0025E418_nat(c); drain(c); c->gpr[3] = o; c->gpr[4] = rd32(S); jvcall(c, o, 0x14); c->gpr[3] = o; jvcall(c, o, 0x10); was = ty; wassub = sub; wasg = g;
    }
    (void)wassub; vm_write32(Q + 0x114, 0); if (was != -1) call(rd32(T1 + (uint32_t)was * 12 + 8));
    for (int32_t k = was + 1; k <= 0x1C; k++) call(rd32(T1 + (uint32_t)k * 12));
    vm_write32(Q + 0x110, 0);
}
/* ---- 000EFDE0: all things of a kind that belong to something, into a list; the number found ----
 * how & FF: which ones count (r_take), 100: only what is switched on, 200: the full number, 400: near does not matter, 800: only what hangs right on it. A thing: +14 {+C kind}, +18 what it belongs to, +1C what it hangs on, +34 passed over, +54 a mark. */
PORT_LOCAL_NS {
struct RFind { uint32_t how, x, near1, out; int32_t max, n, best; };
inline void r_take(RFind& F, uint32_t p)   /* 000EF658 */
{
    const bool on = (F.how & 0x100) != 0;
    switch (F.how & 0xFF) {
    case 1: { uint32_t q = p, v = 0; while (q && !(v = rd32(q + 0x54))) q = rd32(q + 0x1C); if (!q || v != 1) return; break; }
    case 2: if (rd32(p + 0x1C) != F.x) return; break;
    case 3: if ((int32_t)rd32(p + 0x54) <= 1) return; break;
    case 4: {
        uint32_t q = p; int32_t v = 0; for (; q; q = rd32(q + 0x1C)) { v = (int32_t)rd32(q + 0x54); if (v && F.best >= v) break; }
        if (!q) { if (F.best != 0x7FFFFFFF) return; break; }
        if (on && !r_free(p)) return; if (F.best > v) { F.best = v; F.n = 0; }
        if (F.n < F.max) vm_write32(F.out + 4 * (uint32_t)F.n, p); F.n++; return; }
    case 5: break;
    case 6: if ((int32_t)rd32(p + 0x54) <= 0) return; break;
    default: return;
    }
    if (on && !r_free(p)) return; if (F.n < F.max) vm_write32(F.out + 4 * (uint32_t)F.n, p); F.n++;
}
inline void r_ask(RFind& F, uint32_t p, uint32_t of)   /* 000EF858 */
{
    if (!(F.how & 0x400) && F.near1 && F.near1 != of) {
        if (F.how & 0x800) return; uint32_t a = F.near1; do a = rd32(a + 0x18); while (a && a != of);
        if (a != of) { uint32_t b = of; for (;;) { if (!rd8(b + 0x34)) return; b = rd32(b + 0x18); if (b == F.near1) break; if (!b) return; } }
    }
    r_take(F, p);
}
}
static void n_0EFDE0(ppu_context* c)
{
    const uint32_t B = (uint32_t)c->gpr[3], how = (uint32_t)c->gpr[4], kind = (uint32_t)c->gpr[5], x = (uint32_t)c->gpr[6], out = (uint32_t)c->gpr[9], mode = how & 0xFF; uint32_t nr = (uint32_t)c->gpr[7];
    if (kind == 0xFFFFFFFFu || (!x && mode != 5)) { c->gpr[3] = 0; return; }
    if (!nr) nr = rd32(x ? x + 0x18 : B + 0x10000 - 0x4950);
    const bool marks = mode <= 4 && (1u << mode & 0x1A); if (marks) { uint32_t k = 0; for (uint32_t q = x; q; q = rd32(q + 0x1C)) vm_write32(q + 0x54, ++k); }
    RFind F = { how, x, nr, out, (int32_t)c->gpr[8], 0, 0x7FFFFFFF }; const uint32_t at = (kind * 0x75u << 3) & 0xFF8;
    if (nr && !(how & 0x400)) {
        for (uint32_t of = nr;;) {
            while (rd8(of + 0x34)) of = rd32(of + 0x18);
            for (uint32_t p = rd32(B + 0x106C + ((kind * 0x95675u + of * 0x7D8B5u) << 3 & 0x7FF8)), nx; p; p = nx) {
                nx = rd32(p + 0x30); if (nx) w_pre(nx + 0x14); if (rd32(rd32(p + 0x14) + 0xC) != kind) continue; const uint32_t up = rd32(p + 0x18); if (!up) continue;
                uint32_t q = up; while (q && rd8(q + 0x34)) q = rd32(q + 0x18); if (!q || q != of || ((how & 0x800) && nr != up)) continue;
                r_take(F, p);
            }
            if ((how & 0x800) || !(of = rd32(of + 0x18))) break;
        }
    } else for (uint32_t p = rd32(B + 0x6C + at), nx; p; p = nx) { nx = rd32(p + 0x28); if (nx) w_pre(nx + 0x14); if (rd32(rd32(p + 0x14) + 0xC) == kind) r_ask(F, p, rd32(p + 0x18)); }
    for (uint32_t s = rd32(B + 0x10000 - 28564 + at), nx; s; s = nx) {
        nx = rd32(s + 0x2C); if (nx) w_pre(nx + 0x28); if (rd32(s + 0x28) != kind || !rd8(s + 0x35) || !rd32(s + 0x3C)) continue; const uint32_t p = rd32(rd32(s + 0x38)); if (!p) continue;
        if (rd32(rd32(p + 0x14) + 0xC) == kind) { int32_t i = 0; while (i < F.n && rd32(out + 4 * (uint32_t)i) != p) i++; if (i < F.n) continue; }
        r_ask(F, p, rd32(s + 0x18));
    }
    if (marks) for (uint32_t q = x; q; q = rd32(q + 0x1C)) vm_write32(q + 0x54, 0);
    c->gpr[3] = (uint64_t)(int64_t)(!(how & 0x200) && F.n > F.max ? F.max : F.n);
}
/* ---- 00362680: memory that lives until the end of the frame. H: +C {blocks {from, to, next free}, count}, +1C the block in use. 00361A30: the same, asked for with {size, alignment} ---- */
PORT_LOCAL_NS {
inline uint32_t r_bump(ppu_context* c, uint32_t H, uint32_t size, uint32_t al)
{
    const uint32_t i = rd32(H + 0x1C);
    if ((int32_t)rd32(H + 0x10) > (int32_t)i) { const uint32_t b = rd32(H + 0xC) + i * 12, a = (rd32(b + 8) + al - 1) & (0u - al); if (rd32(b + 4) >= a + size) { wk_w32(b + 8, a + size); return a; } }
    c->gpr[3] = H; c->gpr[4] = size; c->gpr[5] = al; func_00362680(c); drain(c); return (uint32_t)c->gpr[3];   /* the next block */
}
}
static void n_362680(ppu_context* c) { c->gpr[3] = r_bump(c, (uint32_t)c->gpr[3], (uint32_t)c->gpr[4], (uint32_t)c->gpr[5]); }
static void n_361A30(ppu_context* c)
{
    const uint32_t H = (uint32_t)c->gpr[3], w = (uint32_t)c->gpr[4], size = rd32(w); if (!size) { c->gpr[3] = 0; return; }
    const uint32_t d = rd32(rd32(H) + 0xC); if (__builtin_expect(rd32(d) == PGM(0x362680), 1)) { c->gpr[3] = r_bump(c, H, size, rd32(w + 4)); return; }
    JFrame f(c, 0x80); c->gpr[4] = size; c->gpr[5] = rd32(w + 4); r_opd(c, d);
}
/* ---- small loops ---- */
static void n_21A610(ppu_context* c)   /* tells everything that hangs on it (+170, next +68) */
{
    const uint64_t what = c->gpr[4]; uint32_t p = rd32((uint32_t)c->gpr[3] + 0x170); if (!p) return; JFrame f(c, 0x90);
    do { if (const uint32_t n = rd32(p + 0x68)) { w_pre(n); w_pre(n + 0x68); } c->gpr[3] = p; c->gpr[4] = what; jvcall(c, p, 0x28); } while ((p = rd32(p + 0x68)));
}
static void n_0DB480(ppu_context* c)   /* the entry with a key in a list (next +88) */
{
    const uint32_t key = (uint32_t)c->gpr[3]; uint32_t p = rd32(rd32(r_toc(c, -0x7E60) - 0x8000) + 4);
    while (p) { const uint32_t n = rd32(p + 0x88); if (n) w_pre(n + 0x78); if (rd32(p + 0x78) == key) break; p = n; }
    c->gpr[3] = p;
}
static void n_31F6B8(ppu_context* c)   /* an object with parts of its own (+110, next +20): some kinds of parts are drawn with it */
{
    const uint32_t o = (uint32_t)c->gpr[3], P = (uint32_t)c->gpr[4]; JFrame f(c, 0xA0); jvcall(c, o, 0x104); if (!(c->gpr[3] & 0xFF)) return;
    c->gpr[3] = o; c->gpr[4] = P; func_00280440(c); drain(c); if (!(rd32(P + 0x284) & 1)) return;
    for (uint32_t p = rd32(o + 0x110); p; p = rd32(p + 0x20)) {
        if (const uint32_t n = rd32(p + 0x20)) { w_pre(n); w_pre(n + 0x58); }
        if (!r_free(p)) continue; const uint32_t k = rd32(c_vcall(c, p, 8) + 4); if ((int32_t)k <= 0x70 || (int32_t)k > 0x73) continue;
        c->gpr[3] = o; c->gpr[4] = rd32(p + 0x60); func_0031BBC8(c); drain(c); c->gpr[3] = p; func_002DA3C0(c); drain(c);
    }
}
/* 0034B660: which of its pictures each part of a character's effect shows now: three named values pick one of eight; a change is handed to 0034AE78 */
static void n_34B660(ppu_context* c)
{
    const uint32_t X = (uint32_t)c->gpr[3], D = (uint32_t)c->gpr[4], key = (uint32_t)c->gpr[6]; const int32_t n = (int32_t)rd32(D + 4); JFrame f(c, 0x100); const uint32_t vals = (uint32_t)c->gpr[5], G = r_toc(c, -0x7AFC);
    if ((int32_t)rd32(X + 0xF4) != n) { c->gpr[3] = X + 0xF0; c->gpr[4] = (uint64_t)(int64_t)n; func_004CF518(c); drain(c); } else vm_write32(X + 0xF4, (uint32_t)n);
    const uint32_t V8 = rd32(vals), pick = rd32(G - 0x7EF4);
    for (int32_t i = 0; i < n; i++) {
        const uint32_t e = rd32(D) + 20 * (uint32_t)i, st = rd32(X + 0xF0) + 4 * (uint32_t)i, a = V8 + (uint32_t)(uint16_t)rd16(e + 0xC) * 8, b = V8 + (uint32_t)(uint16_t)rd16(e + 0xE) * 8, d = V8 + (uint32_t)(uint16_t)rd16(e + 0x10) * 8;
        const uint32_t av = rd32(a + 4), bv = rd32(b + 4), dv = rd32(d + 4); uint32_t w = 0xFFFFFFFFu;
        if (av != 0xFFFFFFFFu && bv != 0xFFFFFFFFu && dv != 0xFFFFFFFFu) w = rd32(pick + 0xC + ((rd32(a) == key && av ? 16u : 0u) | (rd32(b) == key && bv ? 8u : 0u) | (rd32(d) == key && dv ? 4u : 0u)));
        if ((int32_t)(int8_t)rd8(st + 3) == (int32_t)w) continue;
        c->gpr[3] = X; c->gpr[4] = e; c->gpr[5] = st; c->gpr[6] = w; func_0034AE78(c); drain(c);
    }
}
