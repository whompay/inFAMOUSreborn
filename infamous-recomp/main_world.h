/* Included by main_native.cpp only, after main_char2.h: the world update of a frame (003243F8, 00287058, 003248E0, 0021D4B0), written by hand, same results bit for bit.
 * Here: looking for things near a place or along a line, nearest place on a curve, the clocks of a character's animations, the outer loop over all objects.
 *
 * The physics world o: +11C its bodies {box +0 .. +10, +80 first part, +88 next body}, +124 bodies that moved (their boxes are worked out first).
 * A part: +40 placement, +80 middle and radius, +94 next part, +A0 its shape {+30 materials, +3C plane tree}, +AE it is a plain ball. */
void func_00024818(ppu_context*); void func_00020F98(ppu_context*); void func_00204138_nat(ppu_context*); void func_002054F0(ppu_context*); void func_0011F230(ppu_context*); void func_001DF328(ppu_context*); void func_00181BD8(ppu_context*);
void func_002BF550(ppu_context*); void func_0010E5F0(ppu_context*); void func_00369698_nat(ppu_context*); void func_001D36F0(ppu_context*); void func_0037A1B0(ppu_context*); void func_001E06D0(ppu_context*); void func_0037DF68(ppu_context*);
void func_0036C0C8(ppu_context*); void func_001D47A8(ppu_context*); void func_001D3868(ppu_context*); void func_001DA488(ppu_context*); void func_001D8AF0(ppu_context*); void func_0036BE48(ppu_context*);
void func_00383290(ppu_context*); void func_00202598(ppu_context*); void func_002065C0(ppu_context*); void func_00208300(ppu_context*); void func_002061E0(ppu_context*); void func_00452AB0(ppu_context*);
void func_001E5040(ppu_context*); void func_001E57E0(ppu_context*); void func_001E56B8(ppu_context*); void func_00024A10(ppu_context*); void func_003243F8(ppu_context*); void func_001DB8B8(ppu_context*);
void func_0048FCB8(ppu_context*); void func_0048FCB0(ppu_context*); void func_0048FDA0(ppu_context*); void func_0011E850(ppu_context*);
PORT_LOCAL_NS {
/* ---- small things ---- */
inline V w_min(V a, V b) { return _mm_or_ps(_mm_min_ps(a, b), _mm_cmpunord_ps(a, b)); }   /* a broken number stays one, as in the original */
inline V w_max(V a, V b) { return _mm_or_ps(_mm_max_ps(a, b), _mm_cmpunord_ps(a, b)); }
inline bool w_gt(V a, V b, int lanes) { return (_mm_movemask_ps(_mm_cmpgt_ps(a, b)) & lanes) == lanes; }
inline V w_vr(const ppu_context* c, int n) { return ldv(&c->vr[n]); }
inline void w_pre(uint32_t a) { _mm_prefetch((const char*)vm_base + a, _MM_HINT_T0); }
inline float w_lane(V v, int i) { return _mm_cvtss_f32(jspl(v, i)); }
inline uint32_t w_ask(ppu_context* c, uint32_t opd, uint32_t what, uint32_t part) { c->gpr[3] = what; c->gpr[4] = part; c->ctr = rd32(opd); c->gpr[2] = rd32(opd + 4); ps3_indirect_call(c); drain(c); c->gpr[2] = PGM(0x0078BFC0ULL); return (uint32_t)c->gpr[3] & 0xFF; }
inline void w_fresh(ppu_context* c, uint32_t o) { while (const uint32_t n = rd32(o + 0x124)) { c->gpr[3] = n; func_00204138_nat(c); drain(c); } }   /* 00205B38 */
inline void w_vec(uint32_t ea, V v) { c_stv(ea, v); }

/* ---- a line from a to b ---- */
struct WSeg { V a, b, d, lo, hi, r; int axes; float len2, rec; };
inline WSeg w_seg(V a, V b)
{
    WSeg s; const V one = _mm_set1_ps(1.0f); s.a = a; s.b = b; s.d = _mm_sub_ps(b, a); s.lo = w_min(a, b); s.hi = w_max(a, b); const V e = _mm_div_ps(one, s.d); s.r = jmad(_mm_sub_ps(one, _mm_mul_ps(e, s.d)), e, e);
    s.axes = _mm_movemask_ps(_mm_cmpgt_ps(_mm_andnot_ps(_mm_set1_ps(-0.0f), s.d), _mm_set1_ps(1e-4f))); s.len2 = jlen2(s.d); s.rec = jrec(s.len2); return s;
}
inline bool w_box(const WSeg& s, uint32_t box, int axes)   /* 00382600 (axes 7), 00382750 (3: seen from above) */
{
    const V mn = ldg(box), mx = ldg(box + 16); if (!w_gt(mx, s.lo, axes) || !w_gt(s.hi, mn, axes)) return false;
    const V z = _mm_setzero_ps(), p = jmad(s.r, _mm_sub_ps(mn, s.a), z), q = jmad(s.r, _mm_sub_ps(mx, s.a), z); alignas(16) float t0[4], t1[4]; _mm_store_ps(t0, _mm_min_ps(p, q)); _mm_store_ps(t1, _mm_max_ps(p, q));
    float from = 0.0f, to = 1.0f; for (int i = 0; i < 3; i++) if (s.axes & axes & 1 << i) { from = from > t0[i] ? from : t0[i]; to = to < t1[i] ? to : t1[i]; }
    return to > from;
}
inline bool w_ball(const WSeg& s, V c, float t[2])   /* 00383008: from where to where the line is inside a ball */
{
    const V m = _mm_sub_ps(s.a, c), z = _mm_setzero_ps(), q = jmad(s.d, m, z); const float w = w_lane(c, 3), half = (j0(q) + j1(q)) + j2(q), out = jlen2(m) - (w * w + 0.0f);
    if (s.len2 < 1e-4f) { t[0] = 0.0f; t[1] = 1.0f; return 0.0f > out; }
    const float dis = (half * half + 0.0f) - (s.len2 * out + 0.0f); if (!(dis >= 0.0f)) return false;
    const float r = jlen(dis);
    for (int i = 0; i < 2; i++) { const float v = s.rec * ((r * (i ? 1.0f : -1.0f) + 0.0f) - half) + 0.0f, u = v < 1.0f ? v : 1.0f; t[i] = u > 0.0f ? u : 0.0f; }
    return t[0] != t[1];
}
/* 00383290: where the line goes in and out of a ball: two points (+0, +10), the planes there (+20, +30), how far along (+40, +44) */
inline void w_ball_out(const WSeg& s, V c, const float t[2], uint32_t out)
{
    const V z = _mm_setzero_ps(), one = _mm_set1_ps(1.0f); vm_write32(out + 0x44, jbf(t[1])); vm_write32(out + 0x40, jbf(t[0]));
    for (uint32_t i = 0; i < 2; i++) {
        const V p = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(t[i]), s.d), s.a), n = _mm_sub_ps(p, c); const float l = jlen2(n); const V u = l > 1e-30f ? jmad(n, _mm_set1_ps(inv_len(l, 1.0f, 0.5f)), z) : _mm_setr_ps(0, 0, 1, 0);
        const V q = jmad(_mm_blend_ps(p, one, 8), jxyz(u), z); w_vec(out + 16 * i, p); w_vec(out + 0x20 + 16 * i, _mm_blend_ps(u, _mm_set1_ps((j0(q) + j1(q)) + j2(q)), 8));
    }
}
/* 00202598: where a line goes through one part, at most n places; b: this function's stack, 0x40 bytes at +80 are free */
inline uint32_t w_part(ppu_context* c, uint32_t b, const WSeg& s, uint32_t part, uint32_t n, uint32_t out)
{
    if (rd8(part + 0xAE)) { float t[2]; if ((int32_t)n <= 0 || !w_ball(s, ldg(part + 0x80), t)) return 0; w_ball_out(s, ldg(part + 0x80), t, out); vm_write32(out + 0x50, 0); vm_write32(out + 0x4C, 0); return 1; }
    V m[4]; for (uint32_t i = 0; i < 4; i++) m[i] = ldg(part + 0x40 + 16 * i);
    const KInv v = k_inv(m); for (uint32_t i = 0; i < 3; i++) w_vec(b + 0x80 + 16 * i, v.r[i]); w_vec(b + 0xB0, v.t);
    vm_write64(b + 0x70, (uint64_t)(int64_t)(int32_t)n); vm_write64(b + 0x78, out);
    c->gpr[3] = rd32(part + 0xA0) + 0x3C; c->gpr[4] = part + 0x40; c->gpr[5] = b + 0x80; c->gpr[6] = 0xFFFFFFFFu; c->gpr[9] = 0xA0; c->gpr[10] = 4; stvr(c, 2, s.a); stvr(c, 3, s.b); func_00369698_nat(c); drain(c); return (uint32_t)c->gpr[3];
}
static void n_383290(ppu_context* c)
{
    const uint32_t out = (uint32_t)c->gpr[10]; float t[2]; const V m = w_vr(c, 2); const bool on = (int32_t)c->gpr[9] > 0; if (!on) { c->gpr[3] = 0; return; }
    const WSeg s = w_seg(w_vr(c, 3), w_vr(c, 4)); if (!w_ball(s, m, t)) { c->gpr[3] = 0; return; }
    w_ball_out(s, m, t, out); c->gpr[3] = 1;
}
static void n_202598(ppu_context* c)
{
    const uint32_t part = (uint32_t)c->gpr[3], n = (uint32_t)c->gpr[9], out = (uint32_t)c->gpr[10]; const WSeg s = w_seg(w_vr(c, 2), w_vr(c, 3)); JFrame f(c, 0xD0); c->gpr[3] = (uint64_t)(int64_t)(int32_t)w_part(c, f.b, s, part, n, out);
}
/* 002065C0: the first part a line meets. r9 / r10 a question about each part (0: all count), then on the stack where to put: the place, the plane, the part, its material */
static void n_2065C0(ppu_context* c)
{
    const uint32_t o = (uint32_t)c->gpr[3], ask = (uint32_t)c->gpr[9], who = (uint32_t)c->gpr[10], sp = (uint32_t)c->gpr[1], P[4] = { rd32(sp + 0x74), rd32(sp + 0x7C), rd32(sp + 0x84), rd32(sp + 0x8C) }; const V a = w_vr(c, 2), b = w_vr(c, 3); const WSeg s = w_seg(a, b);
    float best = 2.0f; uint32_t part = 0, face = 0; V plane = _mm_setzero_ps(); JFrame f(c, 0x1C0), g(c, 0xD0); const uint32_t out = f.b + 0x70; w_fresh(c, o);
    Bodies all; for (uint32_t body = rd32(o + 0x11C); body; body = rd32(body + 0x88)) { all.at(body);
        if (!w_box(s, body, 7)) continue;
        Trail tr(body); for (uint32_t p = rd32(body + 0x80); p; p = rd32(p + 0x94)) { tr.at(p);
            if (ask && !w_ask(c, ask, who, p)) continue;
            float t[2]; if (!w_ball(s, ldg(p + 0x80), t) || (int32_t)w_part(c, g.b, s, p, 1, out) <= 0) continue;
            const float at = rdf(out + 0x40); if (!(best > at)) continue;
            best = at; part = p; face = rd32(out + 0x4C); plane = ldg(out + 0x20);
        }
    }
    const V z = _mm_setzero_ps();
    if (P[0]) w_vec(P[0], jmad(a, _mm_set1_ps(1.0f - best), jmad(b, _mm_set1_ps(best), z)));
    if (P[1]) w_vec(P[1], plane);
    if (P[2]) vm_write32(P[2], part);
    if (P[3]) vm_write16(P[3], (uint16_t)(face ? (face - rd32(rd32(part + 0xA0) + 0x30)) >> 4 : 0xFFFFFFFFu));
    c->gpr[3] = best < 1.5f ? 1 : 0;
}
/* 00208300: all parts whose ball reaches into a box (vr2, vr3), into the list {data, count, .., room} on the stack; r9 / r10: the question */
inline bool w_ball_box(V c, V mn, V mx)   /* 00382398 */
{
    const V d = _mm_sub_ps(c, w_max(mn, w_min(mx, c))); const float w = w_lane(c, 3); return w * w + 0.0f > jlen2(d);
}
static void n_208300(ppu_context* c)
{
    const uint32_t o = (uint32_t)c->gpr[3], ask = (uint32_t)c->gpr[9], who = (uint32_t)c->gpr[10], L = rd32((uint32_t)c->gpr[1] + 0x74); const V a = w_vr(c, 2), b = w_vr(c, 3), mn = w_min(a, b), mx = w_max(a, b); JFrame f(c, 0x100);
    const uint32_t heap = rd32(rd32((uint32_t)c->gpr[2] - 0x7CC0) - 0x7FF8); vm_write32(L + 0xC, 0x200); vm_write32(f.b + 0x7C, 0x800); vm_write32(f.b + 0x80, 0x10); c->gpr[4] = f.b + 0x7C; const uint32_t d = c_vcall(c, heap, 0); vm_write32(L, d); w_fresh(c, o);
    Bodies all; for (uint32_t body = rd32(o + 0x11C); body; body = rd32(body + 0x88)) { all.at(body);
        if (!w_gt(ldg(body + 16), mn, 7) || !w_gt(mx, ldg(body), 7)) continue;
        Trail tr(body); for (uint32_t p = rd32(body + 0x80); p; p = rd32(p + 0x94)) { tr.at(p);
            if (!w_ball_box(ldg(p + 0x80), mn, mx) || (ask && !w_ask(c, ask, who, p))) continue;
            const uint32_t n = rd32(L + 4); if ((int32_t)n > 0x1FF) return;
            wk_w32(L + 4, n + 1); wk_w32(rd32(L) + n * 4, p);
        }
    }
}
/* 002061E0: r4 lines (r5: two points each, 20 bytes) against all parts; what each meets goes into its own list, sorted (002054F0) */
static void n_2061E0(ppu_context* c)
{
    const uint32_t o = (uint32_t)c->gpr[3], n = (uint32_t)c->gpr[4], in = (uint32_t)c->gpr[5], ask = (uint32_t)c->gpr[6], who = (uint32_t)c->gpr[7], heads = (uint32_t)c->gpr[8], room = (uint32_t)c->gpr[9], at = (uint32_t)c->gpr[10]; if (!n) { c->gpr[3] = 0; return; }
    JFrame f(c, 0xFA0), g(c, 0xD0); const uint32_t st = f.b + 0x70, hits = f.b + 0xD0; vm_write32(st, 0); vm_write32(st + 4, at); vm_write32(st + 8, at + room * 96); vm_write32(st + 12, 0); for (uint32_t i = 0; i < n; i++) vm_write32(heads + 4 * i, 0);
    w_fresh(c, o); const float big = rdf(rd32(rd32((uint32_t)c->gpr[2] - 0x7CC0) - 0x7FA0) + 0x28); V mn = _mm_set1_ps(big), mx = _mm_set1_ps(-big); WSeg few[16]; std::vector<WSeg> more; WSeg* const S = (int32_t)n > 16 ? (more.resize(n), more.data()) : few;
    for (int32_t i = 0; i < (int32_t)n; i++) {
        V e[2]; for (uint32_t k = 0; k < 2; k++) { const V v = ldv(vm_base + in + (uint32_t)i * 32 + 16 * k); e[k] = _mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 2, 1, 0)); mx = w_max(e[k], mx); mn = w_min(e[k], mn); }
        S[i] = w_seg(e[0], e[1]);
    }
    Bodies all; for (uint32_t body = rd32(o + 0x11C); body; body = rd32(body + 0x88)) { all.at(body);
        if (!w_gt(ldg(body + 16), mn, 7) || !w_gt(mx, ldg(body), 7)) continue;
        Trail tr(body); for (uint32_t p = rd32(body + 0x80); p; p = rd32(p + 0x94)) { tr.at(p);
            if (ask && !w_ask(c, ask, who, p)) continue;
            const V b = ldg(p + 0x80); const float far = jlen(jlen2(_mm_sub_ps(b, w_max(mn, w_min(mx, b))))); if (far > w_lane(b, 3)) continue;
            for (int32_t i = 0; i < (int32_t)n; i++) {
                const WSeg s = S[i]; for (uint32_t k = 0; k < 32; k++) { wk_w32(hits + k * 0x70 + 0x60, 0); wk_w32(hits + k * 0x70 + 0x5C, 0); }
                const uint32_t h = w_part(c, g.b, s, p, 32, hits); if ((int32_t)h <= 0) continue;
                c->gpr[3] = st; c->gpr[4] = in + (uint32_t)i * 32; c->gpr[5] = p; c->gpr[6] = h; c->gpr[7] = hits; c->gpr[8] = heads + 4 * (uint32_t)i; func_002054F0(c); drain(c);
            }
        }
    }
    c->gpr[3] = rd32(st);
}
/* 0011F230: the ground under (and over) a character. The line straight up and down through vr2, from vr3.x to vr3.y, against one part; where it goes in is noted in the owner's list (+10 {places, how many}, at most 8,
 * the highest first, one per thing). A place: +0 the thing, +4 its body, +8 the part, +C the material, +10 the point, +20 the plane, +30 the point as the body sees it. */
static void n_11F230(ppu_context* c)
{
    const uint32_t me = (uint32_t)c->gpr[3], part = (uint32_t)c->gpr[9], shape = (uint32_t)c->gpr[10]; if (!rd32(shape + 0xC)) return;
    const V p = w_vr(c, 2), h = w_vr(c, 3), b = ldg(part + 0x80), d = _mm_sub_ps(p, b), z = _mm_setzero_ps(), q = jmad(d, d, z); const float w = w_lane(b, 3), left = ((w * w + 0.0f) - j0(q)) - j1(q); if (!(left >= 0.0f)) return;
    const float r = jlen(left), dz = j2(d), lo = j0(h), hi = j1(h); float t[2]; for (int i = 0; i < 2; i++) { const float v = (r * (i ? 1.0f : -1.0f) + 0.0f) - dz, u = v < hi ? v : hi; t[i] = u > lo ? u : lo; } if (t[0] == t[1]) return;
    const V up = _mm_setr_ps(0, 0, 1, 0); JFrame f(c, 0x240); const uint32_t hits = f.b + 0xD0; for (uint32_t k = 0; k < 2; k++) { wk_w32(hits + k * 0x70 + 0x5C, 0); wk_w32(hits + k * 0x70 + 0x60, 0); }
    V m[4]; for (uint32_t i = 0; i < 4; i++) m[i] = ldg(part + 0x40 + 16 * i);
    { const KInv v = k_inv(m); for (uint32_t i = 0; i < 3; i++) w_vec(f.b + 0x90 + 16 * i, v.r[i]); w_vec(f.b + 0xC0, v.t); } vm_write64(f.b + 0x70, 2); vm_write64(f.b + 0x78, hits);
    c->gpr[3] = shape; c->gpr[4] = part + 0x40; c->gpr[5] = f.b + 0x90; c->gpr[6] = 0xFFFFFFFFu; stvr(c, 2, _mm_add_ps(_mm_mul_ps(up, _mm_set1_ps(hi)), p)); stvr(c, 3, _mm_add_ps(_mm_mul_ps(up, _mm_set1_ps(lo)), p));   /* from the top down */ func_00369698_nat(c); drain(c);
    const int32_t n = (int32_t)c->gpr[3]; int32_t i = 0; while (i < n && !rd32(hits + (uint32_t)i * 0x70 + 0x4C)) i++; if (i >= n) return;
    const uint32_t hit = hits + (uint32_t)i * 0x70, L = me + 0x10, tie = rd32(part + 0x9C), thing = rd32(rd32(tie + 0x28) + 0xA8); const V at = ldg(hit); int32_t count = (int32_t)rd32(L + 4), k = 0, old; const uint32_t D = rd32(L);
    while (k < count && !(j2(at) > rdf(D + (uint32_t)k * 64 + 0x18))) k++;
    for (old = count - 1; old >= 0 && rd32(D + (uint32_t)old * 64) != thing; old--) {}
    if (old >= 0) { if (old < k) return; c->gpr[3] = L; c->gpr[4] = (uint64_t)old; c->gpr[5] = 1; func_0048FCB8(c); drain(c); count = (int32_t)rd32(L + 4); }
    if (count > 7) { c->gpr[3] = L; c->gpr[4] = (uint64_t)(count - 1); func_0048FCB0(c); drain(c); }
    c->gpr[3] = L; c->gpr[4] = (uint64_t)k; func_0048FDA0(c); drain(c); const uint32_t e = (uint32_t)c->gpr[3], body = rd32(tie + 0x14), sh = rd32(part + 0xA0), M = rd32(body + 0xF8) + ((uint32_t)((int32_t)rd32(sh + 0x64) >> 22) + 1) * 64;
    wk_w32(e, thing); wk_w32(e + 8, part); wk_w32(e + 4, body); w_vec(e + 0x10, at); w_vec(e + 0x20, ldg(hit + 0x20)); vm_write16(e + 0xC, (uint16_t)((int32_t)(rd32(hit + 0x4C) - rd32(sh + 0x30)) >> 4));
    for (uint32_t j = 0; j < 4; j++) m[j] = ldg(M + 16 * j);
    { const KInv v = k_inv(m); w_vec(e + 0x30, _mm_add_ps(jmad(v.r[2], jspl(at, 2), jmad(v.r[1], jspl(at, 1), jmad(v.r[0], jspl(at, 0), z))), v.t)); }
    if (!k) { c->gpr[3] = me; func_0011E850(c); drain(c); }
}
/* 00452AB0: fill r5 bytes at r3 with r4 */
static void n_452AB0(ppu_context* c)
{
    uint32_t a = (uint32_t)c->gpr[3], n = (uint32_t)c->gpr[5]; const uint8_t v = (uint8_t)c->gpr[4];
    while (n) {
        const uint32_t k = 128 - (a & 127) < n ? 128 - (a & 127) : n;
        if (__builtin_expect(!g_v243a_stflag[a >> 7], 1)) memset(vm_base + a, v, k); else { uint32_t i = 0; for (; i < k && (a + i) & 3; i++) vm_write8(a + i, v); for (; i + 4 <= k; i += 4) vm_write32(a + i, v * 0x01010101u); for (; i < k; i++) vm_write8(a + i, v); }
        a += k; n -= k;
    }
}

/* ---- a curve through points: {count, points of 18 bytes: where, and where it heads} ---- */
inline V w_xy(uint32_t a) { return _mm_castsi128_ps(_mm_shuffle_epi8(_mm_loadl_epi64((const __m128i*)(vm_base + a)), bsw())); }
struct WCur { V p, q, r; float t; };
inline WCur w_cur(uint32_t C, float at)
{
    const float fl = floorf(at); int32_t i = (int32_t)fl; float t = at - (float)i; if ((int32_t)(rd32(C) - 1) == i) { i--; t = 1.0f; }
    const uint32_t s = C + 4 + (uint32_t)i * 24; return { w_xy(s), w_xy(s + 8), w_xy(s + 0x18), t };
}
inline V w_curve(const WCur& k)
{
    const float t = k.t, w = 1.0f - t, m = (t * 2.0f + 0.0f) * w + 0.0f; const V z = _mm_setzero_ps(); return jmad(k.r, _mm_set1_ps(t * t + 0.0f), jmad(k.p, _mm_set1_ps(w * w + 0.0f), jmad(k.q, _mm_set1_ps(m), z)));
}
inline bool w_curve_ok(uint32_t C, float at) { return at >= 0.0f && at < 1e6f && (int32_t)rd32(C) >= 2; }
static void n_1E5040(ppu_context* c)
{
    const uint32_t C = (uint32_t)c->gpr[3], to = (uint32_t)c->gpr[5], dir = (uint32_t)c->gpr[6]; const float at = (float)c->fpr[1]; if (!w_curve_ok(C, at)) { func_001E5040(c); return; }
    const WCur k = w_cur(C, at); if (to) w_vec(to, w_curve(k));
    if (dir) {
        const float t = k.t, a = t * -4.0f + 0.0f, b = t * 2.0f + 0.0f; const V z = _mm_setzero_ps();
        const float A = a + 2.0f, B = (t * -2.0f + 0.0f) - 2.0f;   /* as the game has it */ const V d = jmad(k.r, _mm_set1_ps(b), jmad(k.p, _mm_set1_ps(B), jmad(k.q, _mm_set1_ps(A), z))); const float l = jlen2(d);
        w_vec(dir, l > 1e-30f ? jmad(d, _mm_set1_ps(inv_len(l, 1.0f, 0.5f)), z) : _mm_setr_ps(1, 0, 0, 0));
    }
}
struct WNear { uint32_t C; V p; float lo, hi; };
inline float w_far(const WNear& n, float at)   /* 001E57E0: from the point to the curve there; beyond the ends it grows quickly */
{
    const float t = n.lo > at ? n.lo : n.hi < at ? n.hi : at; const V d = _mm_sub_ps(w_curve(w_cur(n.C, t)), n.p), q = jmad(d, d, _mm_setzero_ps()); return jlen(j0(q) + j1(q)) + fabsf(t - at) * 100.0f;
}
inline float w_least(const WNear& n, float at, float step)   /* 003896F0: walks downhill, then narrows it down */
{
    const float G = jfb(0x3FCF1BBD), N = jfb(0x3EC39192); float a = step, b = step, x = at, fa = w_far(n, at - step), fx = w_far(n, at), fb = w_far(n, at + step), s = step;
    if (fa < fx) {
        fb = fx;
        for (;;) { x = x - s; a = s * G; const float y = w_far(n, x - a); if (!(y < fa)) { b = s; fx = fa; break; } fb = fa; s = a; fa = y; }
    }
    if (fb < fx) for (;;) { x = x + b; const float g = b * G, y = w_far(n, x + g); if (!(fb > y)) { a = b; b = g; fx = fb; break; } b = g; fb = y; }
    for (;;) {
        const float m = fabsf(x), u = m - 1.0f >= 0.0f ? m : 1.0f; if ((a + b) / u < 1e-4f) return x;
        if (a > b) { const float h = a * N, y = x - h; a = a - h; const float v = w_far(n, y); if (v < fx) { b = h; x = y; fx = v; } else a = h; }
        else { const float h = b * N, y = x + h; b = b - h; const float v = w_far(n, y); if (v < fx) { x = y; a = h; fx = v; } else b = h; }
    }
}
static void n_1E56B8(ppu_context* c)   /* the place on the curve r3 nearest to vr2, from fr1 on: how far along to r7, where to r8 */
{
    const uint32_t C = (uint32_t)c->gpr[3], along = (uint32_t)c->gpr[7], to = (uint32_t)c->gpr[8]; const float at = (float)c->fpr[1]; if ((int32_t)rd32(C) < 2 || (int32_t)rd32(C) > 100000 || !(fabsf(at) < 1e6f)) { func_001E56B8(c); return; }
    const float last = (float)(int32_t)(rd32(C) - 1), end = (float)(int32_t)rd32(C) - 1.0f; const WNear n = { C, w_vr(c, 2), 0.0f, last }; float t = w_least(n, at, 0.2f); t = t < 0.0f ? 0.0f : t - end >= 0.0f ? end : t;
    c->fpr[1] = t; if (along) vm_write32(along, jbf(t)); if (to) { c->gpr[3] = C; c->gpr[5] = to; c->gpr[6] = 0; n_1E5040(c); drain(c); }
}

/* ---- 00024A10: the clocks of a character's running animations. r3: {character, number at work, the one that leads, stop, .., +20 list {animation, share}, +24 how many} ----
 * An animation: +4 {+14 what it plays: +28 its end, +66 keeps step with the leader, +6A goes round}, +8 next, +10 tells about events, +28 time, +2C length, +38 speed. */
static void n_024A10(ppu_context* c)
{
    const uint32_t A = (uint32_t)c->gpr[3], o = rd32(A), T = rd32((uint32_t)c->gpr[2] - 0x7F98), busy = rd32(T - 0x7FF4); wk_w32(busy, A);
    if (uint32_t n = rd32(o + 0x618)) {
        const uint32_t d = rd32(A + 0x20); uint32_t k = rd32(A + 0x24);
        do { w_pre(rd32(n + 4) + 0x14); wk_w32(A + 0x24, k + 1); wk_w32(d + k * 8, n); const uint32_t next = rd32(n + 8); wk_w32(d + k * 8 + 4, 0x3F800000); k++; n = next; } while (n);
        for (uint32_t i = 0; i < k && i < 64; i++) { const uint32_t a = rd32(d + i * 8); if (a) { const uint32_t q = rd32(rd32(a + 4) + 0x14); w_pre(q + 0x66); } }
    }
    const uint32_t own = rd32(o + 0x610), env = rd32(T - 0x8000); const float dt = rdf(env + (own && rd8(own + 0x1C) ? 0x28 : 8)); JFrame f(c, 0xE0);
    const auto tell = [&](uint32_t e, uint32_t n, float a, float b) { c->gpr[3] = A; c->gpr[4] = e; c->gpr[5] = n; c->fpr[1] = a; c->fpr[2] = b; func_00024818(c); drain(c); return rd8(A + 0xC); };
    const auto events = [](uint32_t n) { return rd32(n + 0x10) >> 31; };
    const auto part = [&](uint32_t e, uint32_t n, float t, float t0) { const float x = (t - rdf(n + 0x28)) * rdf(e + 4); c_wf(A + 0x10, x / (t - t0)); c->gpr[3] = rd32(n); c->gpr[4] = 0; func_00020F98(c); drain(c); return rd8(A + 0xC); };
    wk_w32(A + 4, 0); uint32_t i = 0; bool led = false; float ratio = 0.0f;
    while ((int32_t)rd32(A + 0x24) > (int32_t)i) {
        const uint32_t e = rd32(A + 0x20) + i * 8, n = rd32(e); const float len = rdf(n + 0x2C); bool stop = false;
        do {
            if (len == 0.0f) break;
            float x;
            if (!rd8(rd32(rd32(n + 4) + 0x14) + 0x66)) x = dt * rdf(n + 0x38);
            else if (led) x = len * ratio;
            else { led = true; x = dt * rdf(n + 0x38); wk_w32(A + 8, i); ratio = x / len; }
            x = x * rdf(e + 4); if (x == 0.0f) break;
            const float t0 = rdf(n + 0x28); float t = x + t0; const float end = rdf(n + 0x2C);
            if (t > end && rdf(n + 0x38) > 0.0f) {
                c_wf(n + 0x28, end);
                if (events(n)) { if (tell(e, n, t0, t)) { stop = true; break; } if (events(n) && part(e, n, t, t0)) { stop = true; break; } }
                if (!rd8(rd32(rd32(n + 4) + 0x14) + 0x6A)) { wk_w32(n + 0x38, 0); break; }
                uint32_t s = rd8(A + 0xC);
                for (float l = rdf(n + 0x2C); !(t < l); l = rdf(n + 0x2C)) { if (s) break; t = t - l; if (events(n)) { wk_w32(n + 0x3C, 0); s = tell(e, n, 0.0f, t); } }
                if (s) { stop = true; break; }
                c_wf(n + 0x28, t); break;
            }
            if (t < 0.0f && rdf(n + 0x38) < 0.0f) {
                wk_w32(n + 0x28, 0);
                if (events(n)) { if (tell(e, n, t0, t)) { stop = true; break; } if (events(n) && part(e, n, t, t0)) { stop = true; break; } }
                if (!rd8(rd32(rd32(n + 4) + 0x14) + 0x6A)) { wk_w32(n + 0x38, 0); break; }
                uint32_t s = rd8(A + 0xC);
                for (;;) { if (s) break; const float l = rdf(n + 0x2C); t = t + l; if (events(n)) { wk_w32(n + 0x3C, rd32(rd32(rd32(n + 4) + 0x14) + 0x28)); s = tell(e, n, l, t); } if (!(t < 0.0f)) break; }
                if (s) { stop = true; break; }
                c_wf(n + 0x28, t); break;
            }
            c_wf(n + 0x28, t); if (events(n)) tell(e, n, t0, t);
            stop = rd8(A + 0xC) != 0;
        } while (0);
        if (stop) { if (!rd32(A)) break; wk_w8(A + 0xC, 0); }
        i = rd32(A + 4) + 1; wk_w32(A + 4, i);
    }
    wk_w32(busy, 0);
}

/* ---- 003243F8: every object of the world, group by group; an empty place in a group is filled with the last one ---- */
static void n_3243F8(ppu_context* c)
{
    const uint32_t o = (uint32_t)c->gpr[3], W = o + 0x10000, T = rd32((uint32_t)c->gpr[2] - 0x7B48); JFrame f(c, 0xB0); vm_write32(W - 0x4540, 0);
    for (uint32_t g = 0; g < 3; g++) {
        const uint32_t L = W - 17716 + g * 0x14;
        for (uint32_t i = 0; (int32_t)i < (int32_t)rd32(L + 4); i++) {
            const uint32_t d = rd32(L), a = d + i * 4; uint32_t e = rd32(a);
            if (!e) {
                uint32_t n = rd32(L + 4); while (n && !rd32(d + n * 4 - 4)) { n--; vm_write32(L + 4, n); } if ((int32_t)n <= (int32_t)i) break;
                e = rd32(d + n * 4 - 4); vm_write32(a, e); vm_write32(e + 4, i); vm_write32(L + 4, rd32(L + 4) - 1); if (!e) break;
            }
            if (const uint32_t n = rd32(L + 4); i + 2 < n) { const uint32_t p = rd32(a + 8), q = rd32(a + 4); if (p) for (uint32_t k = 0; k < 512; k += 64) w_pre(p + k); if (q) w_pre(rd32(q)); }
            wk_w32(W - 0x453C, rd32(e + 4)); c_vcall(c, e, 8);
        }
        if (g == 0) { c->gpr[3] = rd32(T - 0x8000); func_001DF328(c); drain(c); } else if (g == 1) { c->gpr[3] = rd32(T - 0x7FFC); func_00181BD8(c); drain(c); }
        vm_write32(W - 0x4540, g + 1);
    }
    vm_write32(W - 0x453C, 0xFFFFFFFFu); c->gpr[3] = o; func_002BF550(c); drain(c); c->gpr[3] = rd32(T - 0x7FF8); func_0010E5F0(c); drain(c);
}

/* ---- 001DB8B8: what a line meets among the things on the map (seen from above), as stretches of the line, 20 bytes each ---- */
static void n_1DB8B8(ppu_context* c)
{
    const uint32_t G = (uint32_t)c->gpr[3], k = (uint32_t)c->gpr[4], ask = (uint32_t)c->gpr[5], who = (uint32_t)c->gpr[6], sp = (uint32_t)c->gpr[1], most = rd32(sp + 0x74), to = rd32(sp + 0x7C), T = rd32((uint32_t)c->gpr[2] - 0x7CF0); const V a = w_vr(c, 2), b = w_vr(c, 3);
    JFrame f(c, 0x11F0); const uint32_t B = f.b, tmp = B + 0x900; uint32_t cur = B + 0x500, oth = B + 0xD00, n = 0;
    const auto line = [&](V p, V q) { stvr(c, 2, p); stvr(c, 3, q); };
    const auto join = [&](uint32_t m, uint32_t from) { vm_write32(B + 0x74, 0); c->gpr[3] = who; c->gpr[4] = (uint64_t)(int64_t)(int32_t)n; c->gpr[5] = cur; c->gpr[6] = (uint64_t)(int64_t)(int32_t)m; c->gpr[7] = from; c->gpr[8] = 0x20; c->gpr[9] = B + 0x74; c->gpr[10] = oth;
        func_0036C0C8(c); drain(c); n = rd32(B + 0x74); std::swap(cur, oth); };
    const auto name = [&](uint32_t t, uint32_t e) { c->gpr[3] = t; c->gpr[4] = e; func_0037DF68(c); drain(c); return (uint32_t)c->gpr[3]; };
    if (k == 0xFFFFFFFFu || !rd32(G + 0x174)) { const uint32_t t = rd32(T - 0x7EE8); for (uint32_t i = 0; i < 32; i += 4) vm_write32(cur + i, rd32(t + i)); n = 1; }
    else {
        c->gpr[5] = B + 0x70; c->gpr[6] = B + 0x78; func_001D36F0(c); drain(c);
        const V z = _mm_setzero_ps(), r = _mm_setr_ps(0.5f, -0.5f, 1.0f, 0.0f), q = _mm_blend_ps(_mm_set1_ps(rdf(T - 0x7F8C)), z, 12);   /* the line in the slanted axes of the big boxes */
        const V p1 = _mm_blend_ps(jmad(q, jspl(a, 0), jmad(r, jspl(a, 1), z)), jspl(a, 2), 8), p2 = _mm_blend_ps(jmad(q, jspl(b, 0), jmad(r, jspl(b, 1), z)), jspl(b, 2), 8);
        for (uint32_t i = 0; (int32_t)i < (int32_t)rd32(B + 0x70); i++) {
            const uint32_t e = rd32(rd32(B + 0x78) + i * 4), h = e ? rd32(e + 4) : 0; if (!h) continue;
            uint32_t box = h + 0x110; if (who && !(c_vcall(c, who, 0x10) & 0xFF)) box = h + 0x130;
            c->gpr[3] = box; line(p1, p2); func_0037A1B0(c); drain(c); if (!(c->gpr[3] & 0xFF)) continue;
            if (who) { c->gpr[4] = h; c_vcall(c, who, 0xC); }
            c->gpr[3] = h; c->gpr[4] = who; c->gpr[9] = 0x20; c->gpr[10] = tmp; line(a, b); func_001E06D0(c); drain(c); const uint32_t m = (uint32_t)c->gpr[3];
            for (uint32_t j = 0; (int32_t)j < (int32_t)m; j++) { const uint32_t w = name(G + 0x48, e); vm_write32(tmp + j * 32 + 0x18, w); vm_write32(tmp + j * 32 + 8, w); }
            join(m, tmp);
        }
    }
    const uint32_t say = ask ? c_vcall(c, ask, 4) : 1;
    if (say) {
        c->gpr[3] = G; c->gpr[9] = 0x80; c->gpr[10] = B + 0xE4; line(a, b); func_001D47A8(c); drain(c); const uint32_t cells = (uint32_t)c->gpr[3];
        c->gpr[3] = G; c->gpr[4] = (uint64_t)(int64_t)(int32_t)cells; c->gpr[5] = B + 0xE4; c->gpr[6] = 0x80; c->gpr[7] = B + 0x300; func_001D3868(c); drain(c); const uint32_t m = (uint32_t)c->gpr[3]; bool any = false; const WSeg s = w_seg(a, b);
        for (uint32_t i = 0; (int32_t)i < (int32_t)m; i++) if (i < 128) w_pre(rd32(B + 0x300 + i * 4));
        for (uint32_t i = 0; (int32_t)i < (int32_t)m; i++) {
            const uint32_t e = rd32(B + 0x300 + i * 4); if (!w_box(s, e, 3) || !rd32(rd32(e + 0x30) + 4)) continue;
            if (!rd8(e + 0x3C)) { c->gpr[3] = rd32(T - 0x8000) + 0x4C; c->gpr[4] = e; func_001DA488(c); drain(c); }
            if (!rd32(e + 0x34)) continue;
            if (say == 0xFFFFFFFFu) { c->gpr[4] = e; if (!(c_vcall(c, ask, 0) & 0xFF)) continue; }
            c->gpr[3] = e; c->gpr[9] = 1; c->gpr[10] = B + 0xC0; line(a, b); func_001D8AF0(c); drain(c); const uint32_t h = (uint32_t)c->gpr[3]; if (!h) continue;
            const uint32_t w = name(G + 0xD0, e); vm_write16(B + 0xD8, (uint16_t)w); vm_write16(B + 0xC8, (uint16_t)w);
            if (!any) { c->gpr[3] = (uint64_t)(int64_t)(int32_t)n; c->gpr[4] = cur; c->gpr[5] = 0x20; c->gpr[6] = oth; any = true; func_0036BE48(c); drain(c); n = (uint32_t)c->gpr[3]; std::swap(cur, oth); }
            join(h, B + 0xC0);
        }
        if (any) { c->gpr[3] = (uint64_t)(int64_t)(int32_t)n; c->gpr[4] = cur; c->gpr[5] = (uint64_t)(int64_t)(int32_t)most; c->gpr[6] = to; func_0036BE48(c); drain(c); return; }
    }
    const uint32_t r = (int32_t)most > (int32_t)n ? n : most; if ((int32_t)r > 0) { uint8_t t[0x800]; const uint32_t len = r * 32 < sizeof t ? r * 32 : (uint32_t)sizeof t; memcpy(t, vm_base + cur, len); fx_put(to, t, len); } c->gpr[3] = (uint64_t)(int64_t)(int32_t)r;
}
}
