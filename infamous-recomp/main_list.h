/* Included by main_native.cpp only, after main_scene.h. Written by hand, same results bit for bit:
 * 002AF2F8, 003305E0: what in a list of solid things is near enough to be checked against a character or its cloth (the check itself, 0011F230, is the original);
 * 002BA8B0: every third character per frame looks for the thing most worth looking at, out of all there are;
 * 0041AA70: a vertex program into the command buffer. */
void func_002AF2F8(ppu_context*); void func_003305E0(ppu_context*); void func_002BA8B0(ppu_context*); void func_0041AA70(ppu_context*); void func_0011F230(ppu_context*); void func_0011F230_nat(ppu_context*);
void func_002AA530(ppu_context*); void func_0026D120(ppu_context*); void func_002B70F8(ppu_context*); void func_002B6CF8(ppu_context*); void func_002B6D98(ppu_context*); void func_002BA6F8(ppu_context*);
void func_0004F3E8(ppu_context*); void func_00387640(ppu_context*); void func_001F2AC0(ppu_context*); void func_004BF510(ppu_context*); void func_00362588(ppu_context*); void func_00362820(ppu_context*); void func_00361CE8(ppu_context*);
PORT_LOCAL_NS {
inline void ls_v(ppu_context* c, int i, __m128 v) { _mm_storeu_si128((__m128i*)&c->vr[i], _mm_shuffle_epi8(_mm_castps_si128(v), bsw())); }
inline uint32_t ls_near(uint32_t q, __m128 c, Trail& tr)   /* from q on, the first whose sphere (+80) touches the sphere c */
{
    for (; q; q = rd32(q + 0x94)) { tr.at(q);
        const __m128 v = ldv(vm_base + ((q + 0x80) & ~15u)), d = _mm_sub_ps(c, v), r = _mm_add_ps(c, v), dd = _mm_mul_ps(d, d), rr = _mm_mul_ps(r, r);
        if (_mm_comigt_ss(_mm_shuffle_ps(rr, rr, 0xFF), _mm_add_ss(_mm_add_ss(dd, _mm_movehdup_ps(dd)), _mm_movehl_ps(dd, dd)))) return q;
    }
    return 0;
}
inline void ls_check(ppu_context* c, uint32_t who, uint32_t q, __m128 at, __m128 how)
{
    ls_v(c, 2, at); ls_v(c, 3, how); c->gpr[3] = who; c->gpr[9] = q; c->gpr[10] = rd32(q + 0xA0) + 0x3C; func_0011F230_nat(c); drain(c);
}
inline uint32_t ls_call(ppu_context* c, void (*fn)(ppu_context*), uint32_t a, uint32_t b = 0) { c->gpr[3] = a; c->gpr[4] = b; fn(c); drain(c); return (uint32_t)c->gpr[3]; }
}
static void n_2AF2F8(ppu_context* ctx)
{
    const uint32_t T = (uint32_t)ctx->gpr[3], L = (uint32_t)ctx->gpr[4], K = rd32(rd32((uint32_t)ctx->gpr[2] - 0x7BC4) - 0x7FCC);
    const __m128 at = ldv(vm_base + ((rd32(T + 0xF8) + 0x70) & ~15u)), c = ldv(vm_base + ((rd32(T + 0x148) + 0x20) & ~15u)); JFrame f(ctx, 0x100);
    Trail tr(L); for (uint32_t q = rd32(L + 0x80); (q = ls_near(q, c, tr)) != 0; q = rd32(q + 0x94)) {
        if (!(rd32(rd32(q + 0xA0) + 0x60) & 1)) continue;
        const float y = rdf(K + 0xC); ls_check(ctx, T + 0x360, q, at, _mm_setr_ps(rdf(K + 8), y, y, y));
    }
}
static void n_3305E0(ppu_context* ctx)
{
    const uint32_t T = (uint32_t)ctx->gpr[3], L = (uint32_t)ctx->gpr[5]; if ((uint32_t)ctx->gpr[4]) return;
    const uint32_t x = rd32(L + 0xA8); for (uint32_t p = x; p;) { p = rd32(p + 0x1C); if (p == T) return; }   /* its own */
    if ((int32_t)rd32(x + 0x150) > 0) return;
    const int32_t k = sc_kind(ctx, x); if (k == 0x1C || (k > 0x13 && k <= 0x19) || (k > 0x37 && k <= 0x3A)) return;
    __m128 at[8] = {}; for (uint32_t i = 0; i < 8; i++) if (const uint32_t o = rd32(rd32(T + 0x2E0) + i * 0x280 + 8)) at[i] = sc_pos(o);
    const uint32_t K = rd32(rd32((uint32_t)ctx->gpr[2] - 0x7B2C) - 0x7F74); const float y = rdf(K + 0x70); const __m128 how = _mm_setr_ps(rdf(K + 0x6C), y, y, y), c = ldv(vm_base + ((rd32(T + 0x148) + 0x20) & ~15u));
    JFrame f(ctx, 0x1A0);
    Trail tr(L); for (uint32_t q = rd32(L + 0x80); (q = ls_near(q, c, tr)) != 0; q = rd32(q + 0x94)) {
        if (!(rd32(rd32(q + 0xA0) + 0x60) & 1)) continue;
        for (uint32_t i = 0; i < 8; i++) { const uint32_t s = rd32(T + 0x2E0) + i * 0x280; if (rd32(s + 8)) ls_check(ctx, s + 0x60, q, at[i], how); }
    }
}
static void n_2BA8B0(ppu_context* ctx)
{
    enum { MAXN = 2048 }; const uint32_t P = (uint32_t)ctx->gpr[3], K = rd32((uint32_t)ctx->gpr[2] - 0x7BC0), A = rd32(K - 0x7FF0), now = rd32(K - 0x7FD4);
    if (rd32(P + 0x10) > MAXN - 8) { func_002BA8B0(ctx); return; }
    alignas(16) static thread_local float X[MAXN], Y[MAXN], Z[MAXN], R[MAXN]; static thread_local uint32_t Q[MAXN]; int32_t n = -1; uint32_t mem = 0;
    JFrame f(ctx, 0x160); ls_call(ctx, func_00362588, A);
    const int32_t todo = (int32_t)(rd32(P + 0x1C) + 2) / 3;
    for (int32_t t = 0; t < todo; t++) {
        const uint32_t o = rd32(P + 0x14);   /* the first in the row: to its end */
        if (rd32(rd32(K - 0x7FE8))) ls_call(ctx, func_004BF510, P + 0x14, o);
        { const uint32_t next = rd32(o + 0xF18), prev = rd32(o + 0xF1C); if (prev) vm_write32(prev + 0xF18, next); else vm_write32(P + 0x14, next); if (next) vm_write32(next + 0xF1C, prev); else vm_write32(P + 0x18, prev);
          vm_write32(o + 0xF1C, 0); vm_write32(o + 0xF18, 0); const uint32_t tail = rd32(P + 0x18); if (tail) { vm_write32(tail + 0xF18, o); vm_write32(o + 0xF1C, tail); } else vm_write32(P + 0x14, o); vm_write32(P + 0x18, o); }
        const uint32_t w = ls_call(ctx, func_002AA530, o); if (!w || !ls_call(ctx, func_0026D120, w, 0x114)) continue;
        if (n < 0) {   /* all things there are, once */
            vm_write32(f.b + 0x8C, rd32(P + 0x10) << 5); vm_write32(f.b + 0x90, 0x10); ctx->gpr[3] = A; ctx->gpr[4] = f.b + 0x8C; jvcall(ctx, A, 0); mem = (uint32_t)ctx->gpr[3]; n = 0;
            for (uint32_t q = rd32(P + 8); q && n < MAXN - 4; q = rd32(q + 0x168), n++) { if (n < 2048 - 6) { const uint32_t h = s_things[n + 6]; tr_pre(h + 0x140); tr_pre(h + 0x80); tr_pre(h + 0x40); } s_things[n] = q;
                __m128 v; const int32_t c = (int32_t)rd32(now + 4);
                if (c > (int32_t)rd32(q + 0x140)) { v = sc_pos(q); stv(q + 0x150, v); vm_write32(q + 0x140, (uint32_t)c + 0x48); } else v = ldv(vm_base + ((q + 0x150) & ~15u));
                const uint32_t e = mem + (uint32_t)n * 32; stv(e, v); vm_write32(e + 0x10, q); vm_write32(e + 0x14, rd32(q + 0xBC));
                alignas(16) float a[4]; _mm_store_ps(a, v); X[n] = a[0]; Y[n] = a[1]; Z[n] = a[2]; R[n] = rdf(q + 0xBC); Q[n] = q;
            }
            for (int32_t i = n; i < n + 4; i++) { X[i] = Y[i] = Z[i] = 0; R[i] = 0; }
        }
        const __m128 at = sc_pos(o), ax = _mm_shuffle_ps(at, at, 0), ay = _mm_shuffle_ps(at, at, 0x55), az = _mm_shuffle_ps(at, at, 0xAA); uint32_t hit = 0, same = 0; float best = -1.0f;
        for (int32_t i = 0; i < n; i += 4) {
            const __m128 dx = _mm_sub_ps(_mm_load_ps(X + i), ax), dy = _mm_sub_ps(_mm_load_ps(Y + i), ay), dz = _mm_sub_ps(_mm_load_ps(Z + i), az), r = _mm_load_ps(R + i);
            int m = _mm_movemask_ps(_mm_cmpnge_ps(_mm_add_ps(_mm_add_ps(_mm_mul_ps(dx, dx), _mm_mul_ps(dy, dy)), _mm_mul_ps(dz, dz)), _mm_mul_ps(r, r)));   /* near enough (or not a number) */
            for (; m; m &= m - 1) {
                const int32_t j = i + __builtin_ctz(m); if (j >= n) break; const uint32_t q = Q[j];
                const auto age = [&] { return (float)((double)(float)(double)(int32_t)(rd32(now + 4) - rd32(q + 0x160)) * (double)rdf(K - 0x7FD0)); };
                if (age() < rdf(K - 0x7FC0) && !(ls_call(ctx, func_002B70F8, q) & 0xFF)) continue;
                if (dr8(rd32(q + 0x14) + 0xAC) && age() > rdf(K - 0x7F4C)) continue;
                if (!(ls_call(ctx, func_002B6CF8, q) & 0xFF) && !(ls_call(ctx, func_002B6D98, q, o) & 0xFF)) continue;
                ls_call(ctx, func_002BA6F8, q, o); if (-(double)rdf(rd32(K - 0x7FB0) + 0x28) == ctx->fpr[1]) continue;
                const double v = fabs(ctx->fpr[1]); ctx->fpr[1] = v; ctx->fpr[2] = best; ctx->fpr[3] = rdf(K - 0x7F54); func_0004F3E8(ctx); drain(ctx);
                if (ctx->gpr[3] & 0xFF) { same++; if (ls_call(ctx, func_00387640, 1, same) == 1) hit = q; }   /* as good as the best: one of them by chance */
                else if (v > (double)best) { best = (float)v; hit = q; same = 1; }
            }
        }
        ls_call(ctx, func_001F2AC0, o, hit);
    }
    ls_call(ctx, func_00361CE8, A, mem); ls_call(ctx, func_00362820, A);
}
static void n_41AA70(ppu_context* ctx)
{
    const uint32_t G = (uint32_t)ctx->gpr[3], S = (uint32_t)ctx->gpr[4], n = dr16(S), at = rd32(G + 8), len = 8 + n * 16 + ((n + 7) >> 3) * 4;
    if (__builtin_expect((uint32_t)(at + n * 16 + ((n >> 1) & 0x7FFC) + 12) > rd32(G + 4) || n > 512, 0)) { func_0041AA70(ctx); return; }
    alignas(16) uint8_t t[8 + 512 * 16 + 64 * 4 + 64]; const uint8_t* s = vm_base + S + dr16(S + 0x12); uint8_t* o = t; auto w = [&](uint32_t v) { v = _byteswap_ulong(v); memcpy(o, &v, 4); o += 4; };
    w(0x41E9C); w(dr16(S + 2)); uint32_t k = n; for (; k >= 8; k -= 8, s += 128, o += 128) { w(0x800B80); memcpy(o, s, 128); }
    if (k) { w(k << 20 | 0xB80); for (uint32_t i = 0; i < k; i++, s += 16, o += 16) memcpy(o, s, 16); }
    fx_put(at, t, len); vm_write32(G + 8, at + len);
}
