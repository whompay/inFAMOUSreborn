/* Included by main_native.cpp only. What is left of the car and debris physics, written by hand, same results bit for bit.
 * 0035B480: the edges of body C near the contact against the solid of body B: every edge between two of the chosen faces (r6) is cut by B's planes; per stretch that is inside
 * one 0x70 record {start, end, start plane, end plane, .., corner, face, corner, face}, then all moved into the world. Returns how many. */
void func_0035B480(ppu_context*);
PORT_LOCAL_NS {
/* a plane through a placement: turned by Q, its distance moved along, then length one again (left alone when almost nothing) */
inline V db_plane(const V* Q, V q3, V p, float eps, V half)
{
    const V z = _mm_setzero_ps(), o = _mm_set1_ps(1.0f), n = jxyz(jdir(Q, jxyz(p))), s = jmad(q3, n, z); const float add = (j0(s) + j1(s)) + j2(s); const V w = _mm_add_ps(jspl(p, 3), _mm_set1_ps(add));
    const V v = _mm_blend_ps(n, w, 8), l = jmad(v, v, z); const float l2 = (j0(l) + j1(l)) + j2(l); if (fabsf(l2) < eps) return v;
    const V L = _mm_set1_ps(l2), r = _mm_div_ps(o, _mm_sqrt_ps(L)), k = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(o, _mm_mul_ps(L, jmad(r, r, z))), jmad(r, half, z)), r); return jmad(v, k, z);
}
}
static void n_35B480(ppu_context* c)
{
    const uint32_t A = (uint32_t)c->gpr[3], B = (uint32_t)c->gpr[4], C = (uint32_t)c->gpr[5], S = (uint32_t)c->gpr[6], most = (uint32_t)c->gpr[7], out = (uint32_t)c->gpr[8], env = rd32((uint32_t)c->gpr[2] - 0x7AEC);
    const uint32_t mesh = rd32(C + 0xA0), solid = rd32(B + 0xA0) + 0x3C, edges = rd32(mesh + 0x18), faces = rd32(mesh + 0x20), pts = rd32(mesh + 0x10), list = rd32(S + 8), flags = rd32(A + 0xCC); const int32_t n = (int32_t)rd32(S + 0xC);
    V M[4], N[4], X[4]; for (int i = 0; i < 4; i++) { M[i] = ldg(B + 0x40 + 16 * i); N[i] = ldg(C + 0x40 + 16 * i); }
    const KInv v = k_inv(M); for (int i = 0; i < 3; i++) X[i] = jdir(v.r, N[i]); X[3] = _mm_add_ps(jdir(v.r, N[3]), v.t);
    for (int32_t i = n - 1; i > 1; i--) { const uint32_t f = flags + (uint32_t)(uint16_t)rd16(list + (uint32_t)i * 6) * 4; vm_write32(f, rd32(f) | 1); }
    uint32_t cnt = 0;
    for (int32_t i = n - 1; i > 1; i--) {
        const uint32_t p = (uint16_t)rd16(list + (uint32_t)i * 6), f = flags + p * 4, fl = rd32(f); if (!(fl & 1) || (fl & 2)) continue;
        vm_write32(f, fl | 2); const int32_t a = (uint16_t)rd16(faces + p * 6), e = (uint16_t)rd16(faces + p * 6 + 6) - 1; uint32_t had = 0xFFFFFFFF; V at = _mm_setzero_ps();
        auto corner = [&](uint32_t k) -> V { if (k == had) return at; const uint8_t* q = vm_base + pts + k * 12; const __m128i w = _mm_insert_epi32(_mm_loadl_epi64((const __m128i*)q), *(const int*)(q + 8), 2); had = k; return at = jpoint(X, _mm_castsi128_ps(_mm_shuffle_epi8(w, bsw()))); };
        for (int32_t k = a; k < e; k++) {
            const uint32_t d = edges + (uint32_t)k * 4; const int nb = rd16(d + 6); if (nb < 0 || p > (uint32_t)nb || !(vm_base[flags + (uint32_t)nb * 4 + 3] & 1)) continue;
            const uint32_t k0 = (uint16_t)rd16(d), k1 = (uint16_t)rd16(d + 4); const V p0 = corner(k0), p1 = corner(k1);
            stvr(c, 2, p0); stvr(c, 3, p1); c->gpr[3] = solid; c->gpr[4] = 0xFFFFFFFF; c->gpr[9] = (uint64_t)(int64_t)(int32_t)(most - cnt); c->gpr[10] = out + cnt * 0x70; n_369118(c);
            const int32_t got = (int32_t)c->gpr[3]; for (int32_t j = 0; j < got; j++) vm_write64(out + (cnt + (uint32_t)j) * 0x70 + 0x54, (uint64_t)p << 48 | (uint64_t)(uint32_t)nb << 32 | (uint64_t)k0 << 16 | k1);
            cnt += (uint32_t)got;
        }
    }
    for (int32_t i = n - 1; i > 1; i--) { const uint32_t f = flags + (uint32_t)(uint16_t)rd16(list + (uint32_t)i * 6) * 4; vm_write32(f, rd32(f) & ~3u); }
    if ((int32_t)cnt > 0) {
        JFrame g(c, 0x100); const uint32_t qa = g.b + 0x70, ma = g.b + 0xB0; fx_mat(ma, M); c->gpr[3] = qa; c->gpr[4] = ma; n_487530(c); V Q[4]; for (int i = 0; i < 4; i++) Q[i] = ldg(qa + 16 * i);
        const V q3 = jw1(Q[3]), half = _mm_set1_ps(rdf(rd32(env - 0x7FA8))); const float eps = rdf(env - 0x7FB0);
        for (uint32_t j = 0; j < cnt; j++) {
            const uint32_t o = out + j * 0x70; alignas(16) __m128i t[4]; V r[4] = { jpoint(M, ldg(o)), jpoint(M, ldg(o + 16)), db_plane(Q, q3, ldg(o + 0x20), eps, half), db_plane(Q, q3, ldg(o + 0x30), eps, half) };
            for (int i = 0; i < 4; i++) t[i] = _mm_shuffle_epi8(_mm_castps_si128(r[i]), bsw()); fx_put(o, t, 64);
        }
    }
    c->gpr[3] = (uint64_t)cnt;
}
/* 00204138: the box and the ball around one group of bodies: min, max, {centre, radius}. The bodies' corners now, and a body's last few as well where it was before. */
void func_00204138(ppu_context*); void func_00381BE8(ppu_context*); void func_00385700(ppu_context*); void func_002075F0(ppu_context*); void func_001FFDF0(ppu_context*);
PORT_LOCAL_NS {
inline V db_len4(V d, V half)   /* four lengths at once; almost nothing counts as 0 */
{
    const V z = _mm_setzero_ps(), o = _mm_set1_ps(1.0f), r = _mm_div_ps(o, _mm_sqrt_ps(d)), k = jmad(_mm_sub_ps(o, _mm_mul_ps(d, jmad(r, r, z))), jmad(r, half, z), r);
    return _mm_and_ps(jmad(k, d, z), _mm_cmpgt_ps(d, _mm_castsi128_ps(_mm_set1_epi32(0x00800000))));
}
}
static void db_box(ppu_context* c, uint32_t G, V& lo, V& hi, V& mid)
{
    const uint32_t env = rd32((uint32_t)c->gpr[2] - 0x7CC4), own = rd32(rd32(G + 0xA8) + 0x130); const V z = _mm_setzero_ps(), half = _mm_set1_ps(rdf(rd32(env - 0x7F1C))); JFrame f(c, 0x170); float far = 0;
    const V a = ldg(own), b = ldg(own + 16);
    if ((_mm_movemask_ps(_mm_cmpge_ps(a, b)) & 7) == 7) {   /* no box of its own: around its bodies */
        static thread_local std::vector<V> pts, balls; pts.clear(); balls.clear(); const float big = rdf(rd32(env - 0x7FA0) + 0x28); lo = _mm_set1_ps(big); hi = _mm_set1_ps(-big);
        auto add = [&](uint32_t P, uint32_t from, uint32_t n, uint32_t at) {
            V m[4]; for (int i = 0; i < 4; i++) m[i] = ldg(at + 16 * i);
            for (uint32_t i = from; i < n; i++) { const uint8_t* q = vm_base + P + i * 12; const __m128i w = _mm_insert_epi32(_mm_loadl_epi64((const __m128i*)q), *(const int*)(q + 8), 2); const V p = jpoint(m, _mm_castsi128_ps(_mm_shuffle_epi8(w, bsw()))); lo = _mm_min_ps(lo, p); hi = _mm_max_ps(hi, p); pts.push_back(p); }
        };
        for (uint32_t o = rd32(G + 0x80); o; o = rd32(o + 0x94)) {
            const uint32_t mesh = rd32(o + 0xA0), P = rd32(mesh + 0x10); const int32_t n = (int32_t)rd32(mesh + 0x14);
            if (vm_base[o + 0xAE]) { const V s = ldg(o + 0x80), r = jspl(s, 3); hi = _mm_max_ps(hi, _mm_add_ps(s, r)); lo = _mm_min_ps(lo, _mm_sub_ps(s, r)); balls.push_back(s); }
            else if (n > 0) add(P, 0, (uint32_t)n, o + 0x40);
            if (rd32(o + 0xA4) != rd32(o + 0xA8)) if (const int32_t k = (int32_t)(rd32(mesh + 0x64) >> 16 & 0x3F)) if (n > n - k) add(P, (uint32_t)(n - k), (uint32_t)n, o);
        }
        mid = jmad(_mm_sub_ps(hi, lo), half, lo);
        const V cx = jspl(mid, 0), cy = jspl(mid, 1), cz = jspl(mid, 2); V most = z; const size_t n = pts.size(); while (pts.size() & 3) pts.push_back(pts[n - 1]);
        for (size_t i = 0; i < pts.size(); i += 4) {
            V x = pts[i], y = pts[i + 1], t = pts[i + 2], w = pts[i + 3]; _MM_TRANSPOSE4_PS(x, y, t, w); x = _mm_sub_ps(x, cx); y = _mm_sub_ps(y, cy); t = _mm_sub_ps(t, cz);
            most = _mm_max_ps(most, db_len4(_mm_add_ps(_mm_add_ps(jmad(x, x, z), jmad(y, y, z)), jmad(t, t, z)), half));
        }
        for (const V& s : balls) most = _mm_max_ps(most, _mm_add_ps(db_len4(_mm_set1_ps(jlen2(_mm_sub_ps(s, mid))), half), jspl(s, 3)));
        alignas(16) float q[4]; _mm_store_ps(q, most); for (float v : q) if (v > far) far = v;
    } else {
        const uint32_t t = f.b + 0xB0; c->gpr[3] = t; c->gpr[4] = own; c->gpr[5] = rd32(G + 0xA8) + 0xB0; func_00385700(c); drain(c); lo = ldg(t); hi = ldg(t + 16);
        mid = jmad(_mm_sub_ps(hi, lo), half, lo); far = j0(db_len4(_mm_set1_ps(jlen2(_mm_sub_ps(mid, lo))), half));
    }
    mid = _mm_blend_ps(mid, _mm_set1_ps(far), 8);
}
static void n_204138(ppu_context* c)
{
    const uint32_t G = (uint32_t)c->gpr[3], env = rd32((uint32_t)c->gpr[2] - 0x7CC4); V lo, hi, mid; db_box(c, G, lo, hi, mid); JFrame f(c, 0x170); stv(G, lo); stv(G + 16, hi); stv(G + 0x20, mid);
    const uint32_t O = rd32(G + 0xA8); c->gpr[3] = O; jvcall(c, O, 0xC8); c->gpr[3] = rd32(env - 0x7FD4); c->gpr[4] = G; func_002075F0(c); drain(c); c->gpr[3] = G; func_001FFDF0(c); drain(c);
}
/* 002078F8: two groups passed each other along an axis: a pair begins, goes on or ends. 00207D10: puts one axis's list {end or begin, .., place, group} back in order. */
void func_002078F8(ppu_context*); void func_00207D10(ppu_context*); void func_002056E0(ppu_context*); void func_002077D8(ppu_context*); void func_0035A1D8(ppu_context*); void func_00206DC0(ppu_context*);
PORT_LOCAL_NS {
inline V db_z3(V v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 2, 1, 0)); }
int32_t db_ask(ppu_context* c, uint32_t a, uint32_t b, uint32_t slot)   /* what each says to the other: the larger answer */
{
    const uint32_t x = rd32(a + 0xA8), y = rd32(b + 0xA8); c->gpr[3] = x; c->gpr[4] = y; jvcall(c, x, slot); const int32_t r = (int32_t)c->gpr[3];
    const uint32_t y2 = rd32(b + 0xA8), x2 = rd32(a + 0xA8); c->gpr[3] = y2; c->gpr[4] = x2; jvcall(c, y2, slot); const int32_t s = (int32_t)c->gpr[3]; return r > s ? r : s;
}
void db_pair(ppu_context* c, uint32_t A, uint32_t a, uint32_t b, uint32_t tick)
{
    uint32_t p = rd32(a + 0xAC); while (p && rd32(p + 8) != b) p = rd32(p); if (p) p = rd32(p + 4);
    if (p && rd32(p + 0x1C) == tick && tick != 0xFFFFFFFF) return;
    const bool near = _mm_movemask_ps(_mm_cmpgt_ps(db_z3(ldg(a + 16)), db_z3(ldg(b)))) == 15 && _mm_movemask_ps(_mm_cmpgt_ps(db_z3(ldg(b + 16)), db_z3(ldg(a)))) == 15; if (!near && !p) return;
    JFrame f(c, 0xC0);
    if (near && !(db_ask(c, a, b, 0xD4) & 1)) {
        if (!p) { c->gpr[3] = A; c->gpr[4] = a; c->gpr[5] = b; func_00206DC0(c); drain(c); p = (uint32_t)c->gpr[3]; }
        const bool off = db_ask(c, a, b, 0xD8) & 1; const uint8_t on = off ? 0 : 1;
        if (vm_base[p + 0x24] != on) { vm_write8(p + 0x24, on); if (off) { db_ask(c, a, b, 0xC4); if (rd32(p)) { c->gpr[3] = A; c->gpr[4] = a; c->gpr[5] = b; func_002056E0(c); drain(c); c->gpr[3] = A; c->gpr[4] = p; func_0035A1D8(c); drain(c); } } }
        vm_write32(p + 0x1C, tick); return;
    }
    if (!p) return;
    db_ask(c, a, b, 0xC4); if (rd32(p)) { c->gpr[3] = A; c->gpr[4] = a; c->gpr[5] = b; func_002056E0(c); drain(c); } c->gpr[3] = A; c->gpr[4] = p; func_002077D8(c); drain(c);
}
}
static void n_2078F8(ppu_context* c) { db_pair(c, (uint32_t)c->gpr[3], (uint32_t)c->gpr[4], (uint32_t)c->gpr[5], (uint32_t)c->gpr[6]); }
static void n_207D10(ppu_context* c)
{
    const uint32_t A = (uint32_t)c->gpr[3], axis = (uint32_t)c->gpr[4], tick = (uint32_t)c->gpr[5], L = (uint32_t)c->gpr[6], E = (uint32_t)c->gpr[7]; JFrame f(c, 0x100); float top = rdf(L + 4);
    for (uint32_t e = L + 12; e < E; e += 12) {
        const float k = rdf(e + 4); if (!(k < top)) { top = k; continue; }
        uint32_t j = e - 12; uint8_t kind = vm_base[e];
        for (;;) {
            if (kind != vm_base[j]) { db_pair(c, A, rd32(e + 8), rd32(j + 8), tick); kind = vm_base[e]; }
            vm_write16(rd32(j + 8) + 0x70 + (axis * 2 + vm_base[j]) * 2, (uint16_t)((j - L) / 12 + 1)); j -= 12; if (L > j || !(rdf(j + 4) > k)) break;
        }
        j += 12; const uint32_t g = rd32(e + 8), kk = rd32(e + 4); const uint8_t b1 = vm_base[e + 1], b2 = vm_base[e + 2];
        for (uint32_t q = e; q > j; q -= 12) { vm_write32(q + 8, rd32(q - 4)); vm_write32(q + 4, rd32(q - 8)); vm_write32(q, rd32(q - 12)); }
        vm_write32(j, (uint32_t)kind << 24 | (uint32_t)b1 << 16 | (uint32_t)b2 << 8 | vm_base[j + 3]); vm_write32(j + 4, kk); vm_write32(j + 8, g); vm_write16(g + 0x70 + (axis * 2 + kind) * 2, (uint16_t)((j - L) / 12));
    }
}
/* 0035EE70: two bodies that may touch: the edges of each against the other's solid; from what is inside, the contacts. */
void func_0035EE70(ppu_context*); void func_0035AC28(ppu_context*); void func_0035A2C8(ppu_context*); void func_0035D188(ppu_context*); void func_004D1510(ppu_context*); void func_004D1610(ppu_context*); void func_004D12F8(ppu_context*); void func_00362530(ppu_context*); void func_00362820(ppu_context*);
static void n_35EE70(ppu_context* c)
{
    const uint32_t W = (uint32_t)c->gpr[3], A = (uint32_t)c->gpr[4], B = (uint32_t)c->gpr[5], S = (uint32_t)c->gpr[6], R = (uint32_t)c->gpr[7], env = rd32((uint32_t)c->gpr[2] - 0x7AEC), had = rd32(R), H = rd32(env - 0x8000); JFrame f(c, 0x260); const uint32_t s = f.b;
    auto set = [&](uint64_t a3, uint64_t a4, uint64_t a5 = 0, uint64_t a6 = 0, uint64_t a7 = 0, uint64_t a8 = 0, uint64_t a9 = 0) { c->gpr[3] = a3; c->gpr[4] = a4; c->gpr[5] = a5; c->gpr[6] = a6; c->gpr[7] = a7; c->gpr[8] = a8; c->gpr[9] = a9; };
    auto call = [&](void (*fn)(ppu_context*)) { fn(c); drain(c); return (uint32_t)c->gpr[3]; };
    c->gpr[3] = H; call(func_00362588); uint32_t buf[2], cnt[2]; for (uint32_t& b : buf) { set(0x3800, H); b = call(func_00362530); }
    set(W, B, A, S, 0x80, buf[0]); cnt[0] = call(n_35E5D8); set(W, A, B, S, 0x80, buf[1]); cnt[1] = call(n_35B480);
    if (cnt[0] | cnt[1]) {
        for (int k = 0; k < 2; k++) for (uint32_t i = 0; i < cnt[k]; i++) { vm_write32(buf[k] + i * 0x70 + 0x5C, 0); vm_write32(buf[k] + i * 0x70 + 0x60, 0); }   /* only those in use */
        for (uint32_t i = 0; i < 4; i++) vm_write32(s + 0xC0 + i * 4, 0);
        for (uint32_t t : { 0x14Cu, 0x15Cu, 0x10Cu, 0x11Cu, 0x12Cu, 0x13Cu }) { vm_write32(s + t, 0); vm_write32(s + t + 4, 0); vm_write32(s + t + 8, 5); vm_write32(s + t + 12, 0xFFFFFFFF); }
        auto table = [&](uint32_t t, uint32_t n, uint32_t arg, uint32_t bytes) { vm_write32(t + 12, n); vm_write32(arg - 4, H); vm_write32(arg - 8, 0); vm_write32(arg - 12, 1); vm_write32(arg, bytes); vm_write32(arg + 4, 0x10); c->gpr[3] = H; c->gpr[4] = arg; jvcall(c, H, 0); vm_write32(t, (uint32_t)c->gpr[3]); };
        for (uint32_t i = 0; i < 2; i++) {
            const uint32_t e = s + 0x14C + i * 16, u = s + 0x10C + i * 16, v = s + 0x12C + i * 16; table(e, 0x100, s + 0xDC, 0x1000); table(u, 0x80, s + 0x104, 0x800); table(v, 0x80, s + 0xF0, 0x800);
            const uint64_t n = (uint64_t)(int64_t)(int32_t)cnt[i]; set(W, n, buf[i], e); call(func_0035AC28); set(W, n, buf[i], u, v, s + 0xC0 + i * 8); call(func_0035A2C8);
        }
        set(W, A, B, s + 0x15C, s + 0x10C, s + 0x12C, R); call(n_35DBC0); set(W, B, A, s + 0x14C, s + 0x11C, s + 0x13C, R); call(n_35DBC0);
        set(W, A, B, s + 0xC0, cnt[1], buf[1], R); call(func_0035D188);
        if (rd32(R) == had && !(cnt[0] && cnt[1])) {   /* nothing came of it, only one side inside: one contact in the middle */
            vm_write32(s + 0xB0, 0); vm_write32(s + 0xB4, 0xFFFFFFFF); vm_write32(s + 0xB8, 0); vm_write32(s + 0xBC, 0xFFFFFFFF); vm_write64(s + 0x78, 0x14); vm_write64(s + 0x80, s + 0xB8); vm_write64(s + 0x88, s + 0xB0); vm_write64(s + 0x90, R);
            c->fpr[1] = rdf(env - 0x7F88); stvr(c, 2, ldg(A + 0x70)); stvr(c, 3, _mm_setr_ps(0, 0, 1, 0)); set(W, 7, A, B); c->gpr[9] = 0; call(n_35C4D0);
        }
        for (uint32_t t : { 0xC8u, 0xC0u }) { c->gpr[3] = s + t; call(func_004D1510); } for (uint32_t t : { 0x13Cu, 0x12Cu }) { c->gpr[3] = s + t; call(func_004D1610); } for (uint32_t t : { 0x11Cu, 0x10Cu, 0x15Cu, 0x14Cu }) { c->gpr[3] = s + t; call(func_004D12F8); }
    }
    c->gpr[3] = H; call(func_00362820);
}
