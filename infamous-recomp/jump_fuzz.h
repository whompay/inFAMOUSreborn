/* Included by main_native.cpp only. JUMP_FUZZ=<rounds> with PPU_REPLAY=<recording>: invented jumps through the originals and through the new code (main_jump.h),
 * at the edges found in the recording's memory: other boxes for the edge lookup, then single scores and whole searches with random flights, places, kinds and deadlines. */
#include <vector>
#include <array>
PORT_LOCAL_NS {
struct JRng { uint64_t s = 0x9E3779B97F4A7C15ULL; uint32_t u() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 32); } float f(float a, float b) { return a + (b - a) * ((float)(u() & 0xFFFFFF) / 16777216.0f); } bool p(int pc) { return (int)(u() % 100) < pc; } } s_jr;
struct JEd { uint32_t w[3]; }; std::vector<JEd> s_jed;
struct JRef { JRef() { s_nat_ref = 1; t_jref = true; } ~JRef() { s_nat_ref = 0; t_jref = false; } };
}
static std::vector<std::array<uint32_t, 7>>* s_seen;
static int jfuzz_rounds() { static const int n = [] { const char* e = getenv("JUMP_FUZZ"); return e ? atoi(e) : 0; }(); return n; }
static void jfuzz_boxes(const ppu_context* c0)
{
    const int keep = g_nat_replay; g_nat_replay = 0; { const char* e = getenv("JUMP_SEED"); if (e) s_jr.s ^= (uint64_t)atoi(e) * 0xD1342543DE82EF95ULL; }
    const int N = 150; unsigned bad = 0, found = 0; alignas(16) ppu_context c = *c0; JFrame f(&c, 0x400); const uint32_t box = f.b + 0x100, o1 = f.b + 0x140, o2 = f.b + 0x160; const V lo = ldg((uint32_t)c0->gpr[4]), hi = ldg((uint32_t)c0->gpr[4] + 0x10);
    unsigned objs = 0, off = 0;   /* every edge of every object that takes part */
    for (uint32_t nd = rd32((uint32_t)c0->gpr[3]); nd; nd = rd32(nd + 0x14)) { objs++; if (!vm_base[nd + 8]) { off++; continue; } const uint32_t sh = rd32(nd + 4), np = rd32(sh + 0x14); if (!np) continue; const uint32_t m = rd32(rd32(sh + 0x10) + (np - 1) * 32 + 4); for (uint32_t k = 0; k < m; k++) s_jed.push_back({ { rd32(nd), nd, rd32(nd + 0x10) + k } }); }
    fprintf(stderr, "[JFUZZ] %u objects with edges, %u asleep, %zu edges; box %.1f %.1f %.1f to %.1f %.1f %.1f\n", objs, off, s_jed.size(), j0(lo), j1(lo), j2(lo), j0(hi), j1(hi), j2(hi));
    { unsigned awake = 0, many = 0, quick = 0, parts = 0, runs = 0; ppu_context y = c;
      for (uint32_t nd = rd32((uint32_t)c0->gpr[3]); nd; nd = rd32(nd + 0x14)) { if (!vm_base[nd + 8]) continue; awake++; const uint32_t body = rd32(nd); if ((int32_t)rd32(body + 0x150) > 1 && rd32(body + 0xA8) != 0xFFFFFFFFu) { many++; continue; } if (!rd32(body + 0xF4) && !rd32(body + 0x1C) && rd32(rd32(rd32(body) + 0x50)) == 0x286658) quick++; const uint32_t sh = rd32(nd + 4), p = rd32(sh + 0x10), np = rd32(sh + 0x14); parts += np; for (uint32_t i = 0; i < np; i++) runs += !i || rd32(p + 32 * i) != rd32(p + 32 * i - 32);  if (rd32(body + 0xF4) || rd32(body + 0x1C) || rd32(rd32(rd32(body) + 0x50)) != 0x286658) { static std::vector<std::array<uint32_t, 7>> seen; const uint32_t f4 = rd32(body + 0xF4), par = rd32(body + 0x1C); const V v = [&] { JFrame g(&y, 0x80); y.gpr[3] = body; func_00355280(&y); drain(&y); return ldv(&y.vr[2]); }(); { const V w = jmove(&y, body); alignas(16) uint32_t p1[4], p2[4]; _mm_store_ps((float*)p1, v); _mm_store_ps((float*)p2, w); if (memcmp(p1, p2, 12)) fprintf(stderr, "[JFUZZ] awake: SPEED DIFFERS %X\n", body); } const uint32_t mv = j0(v) != 0 || j1(v) != 0 || j2(v) != 0;
            std::array<uint32_t, 7> q = { rd32(rd32(rd32(body) + 0x50)), f4 ? rd32(rd32(rd32(f4) + 0x10)) : 0, par ? rd32(rd32(rd32(par) + 0x50)) : 0, (uint32_t)(par && rd32(par + 0xF4)), (uint32_t)(par && rd32(par + 0x1C)), mv, 1u }; bool hit = false; for (auto& z : seen) if (std::equal(z.begin(), z.begin() + 6, q.begin())) { z[6]++; hit = true; } if (!hit) seen.push_back(q);
            s_seen = &seen; } }
      if (s_seen) for (auto& z : *s_seen) fprintf(stderr, "[JFUZZ] awake: own %X, mover %X, parent %X (mover %u, parent %u), moving %u: %u\n", z[0], z[1], z[2], z[3], z[4], z[5], z[6]);
      auto time = [&](auto fn) { uint64_t best = ~0ull; for (int k = 0; k < 30; k++) { const uint64_t t = __rdtsc(); fn(); const uint64_t d = __rdtsc() - t; if (d < best) best = d; } return (double)best / 1e3; }; volatile float sink = 0;
      const double t1 = time([&] { for (uint32_t nd = rd32((uint32_t)c0->gpr[3]); nd; nd = rd32(nd + 0x14)) { if (!vm_base[nd + 8]) continue; const uint32_t body = rd32(nd); if ((int32_t)rd32(body + 0x150) > 1 && rd32(body + 0xA8) != 0xFFFFFFFFu) continue; sink = sink + 1; } }),
          t2 = time([&] { for (uint32_t nd = rd32((uint32_t)c0->gpr[3]); nd; nd = rd32(nd + 0x14)) { if (!vm_base[nd + 8]) continue; const uint32_t body = rd32(nd); if ((int32_t)rd32(body + 0x150) > 1 && rd32(body + 0xA8) != 0xFFFFFFFFu) continue; sink = sink + j0(jmove(&y, body)); } });
      fprintf(stderr, "[JFUZZ] awake %u, skipped %u, not moving %u, parts %u, placements %u; kilocycles: walk %.1f, with speeds %.1f\n", awake, many, quick, parts, runs, t1, t2); }
    for (int i = 0; i < N; i++) {
        V bl = lo, bh = hi; if (i > 0 && !s_jed.empty()) {   /* around a random edge, any size */
            const JEd& q = s_jed[s_jr.u() % s_jed.size()]; for (int k = 0; k < 3; k++) vm_write32(f.b + 0x180 + 4 * k, q.w[k]); const JE e = je_rd(f.b + 0x180); ppu_context y = c; const V p = jpos(&y, e, JP{ { 0, 0, 0, 0 } }, 0.0f), h = _mm_setr_ps(s_jr.f(5, i % 3 ? 600.0f : 3000.0f), s_jr.f(5, i % 3 ? 600.0f : 3000.0f), s_jr.f(5, i % 3 ? 300.0f : 2000.0f), 0), d = _mm_setr_ps(s_jr.f(-200, 200), s_jr.f(-200, 200), s_jr.f(-200, 200), 0); bl = _mm_sub_ps(_mm_add_ps(p, d), h); bh = _mm_add_ps(_mm_add_ps(p, d), h); }
        stg(box, bl); stg(box + 0x10, bh); const V t = _mm_set1_ps(s_jr.p(30) ? 0.0f : s_jr.f(0, 1.5f));
        uint32_t cnt[2]; std::vector<uint32_t> r[2];
        for (int k = 0; k < 2; k++) {
            const uint32_t o = k ? o2 : o1; memset(vm_base + o, 0, 16); ppu_context x = c; x.gpr[4] = box; x.gpr[7] = o; stvr(&x, 2, t); if (k) n_1C5E30(&x); else { JRef q; func_001C5E30(&x); drain(&x); }
            cnt[k] = rd32(o + 4); for (uint32_t j = 0; j < cnt[k] * 3; j++) r[k].push_back(rd32(rd32(o) + 4 * j)); for (uint32_t j = 0; j < cnt[k]; j++) { const uint32_t e = rd32(o) + 12 * j, ob = rd32(e); if (ob) { ppu_context y = c; y.gpr[3] = ob + 8; y.gpr[4] = e; func_0037CA98(&y); drain(&y); } }
        }
        found += cnt[0]; if (r[0] != r[1]) { if (bad++ < 5) fprintf(stderr, "[JFUZZ] box %d differs: %u/%u edges\n", i, cnt[0], cnt[1]); }
    }
    fprintf(stderr, "[JFUZZ] edge lookup: %d boxes, %u edges, %u differ\n", N, found, bad); g_nat_replay = keep;
}
static void jfuzz(const ppu_context* c0)
{
    const bool verb = getenv("JUMP_VERB") != nullptr; g_nat_replay = 0; const int N = jfuzz_rounds(); alignas(16) ppu_context c = *c0; JFrame fr(&c, 0x800); const uint32_t s0 = (uint32_t)c0->gpr[3], a0 = rd32(s0 + 8), a = fr.b + 0x100, ed = fr.b + 0x200, pl = fr.b + 0x220, sc = fr.b + 0x240, res = fr.b + 0x280, s = fr.b + 0x380, out = fr.b + 0x3E0;
    const uint32_t now = rd32(rd32(rd32(0x0078BFC0 - 0x7D0C) - 0x7F90) + 4); unsigned bad = 0, by[7] = {}, kinds[3] = {}, orig = 0, none = 0, sbad = 0, sn = 0, two = 0; if (s_jed.empty()) { fprintf(stderr, "[JFUZZ] no edges\n"); fflush(stderr); _exit(1); }
    std::vector<JEd> curv; for (const JEd& q : s_jed) { for (int k = 0; k < 3; k++) vm_write32(ed + 4 * k, q.w[k]); if (je_rd(ed).kind == 2) curv.push_back(q); }
    for (int i = 0; i < N; i++) {
        const JEd& q = !curv.empty() && s_jr.p(12) ? curv[s_jr.u() % curv.size()] : s_jed[s_jr.u() % s_jed.size()]; for (int k = 0; k < 3; k++) vm_write32(ed + 4 * k, q.w[k]); const JE e = je_rd(ed); const float top = e.kind ? (float)((int32_t)rd32(e.def + 0x60) - 1) : 1.0f; kinds[e.kind < 3 ? e.kind : 2]++;
        float at = s_jr.p(10) ? 0.0f : s_jr.p(10) ? top : s_jr.f(0, top); if (s_jr.p(8)) at = floorf(at); wf(pl, at); wf(pl + 4, 0); wf(pl + 8, 0); wf(pl + 12, s_jr.f(-3, 3));
        uint32_t kind = 0; { const uint32_t fl = rd32(e.def + 0x40), n = rd32(e.def + 0x44); uint32_t all = 0; for (uint32_t t = 0; t < n; t++) all |= rd32(fl + 0x2C * t); int32_t m; const uint32_t h = jflags(e, at, m); uint32_t here = 0; for (int32_t t = 0; t < m; t++) here |= rd32(h + 0x2C * (uint32_t)t);
            all &= 0x7FFFE; here &= 0x7FFFE; if (here && s_jr.p(85)) all = here; if (!all) { none++; continue; } while (!kind) kind = all & (1u << (s_jr.u() % 19)); }
        memcpy(vm_base + a, vm_base + a0, 0x100); V p; { ppu_context x = c; p = jpos(&x, e, jp_rd(pl), 0.0f); } const float far = s_jr.p(60) ? 250.0f : 1200.0f;
        stg(a + 0x30, _mm_add_ps(p, _mm_setr_ps(s_jr.f(-far, far), s_jr.f(-far, far), s_jr.f(-far, far * 0.6f), 0))); stg(a + 0x40, _mm_setr_ps(s_jr.f(-1200, 1200), s_jr.f(-1200, 1200), s_jr.f(-1500, 1200), 0));
        if (s_jr.p(55)) {   /* aimed at the place */
            const float t = s_jr.f(0.08f, 1.0f), k = 1.0f / t; const V d = _mm_sub_ps(p, ldg(a + 0x30)), v = _mm_sub_ps(_mm_mul_ps(d, _mm_set1_ps(k)), _mm_mul_ps(ldg(a + 0x50), _mm_set1_ps(t * 0.5f))); stg(a + 0x40, _mm_add_ps(v, _mm_setr_ps(s_jr.f(-60, 60), s_jr.f(-60, 60), s_jr.f(-150, 250), 0)));
        }
        if (s_jr.p(30)) { wf(a + 0x80, s_jr.f(0.05f, 4.0f)); wf(a + 0x84, s_jr.f(0, 20)); } if (s_jr.p(50)) { const float z = s_jr.p(50) ? s_jr.f(0.5f, 1.0f) : s_jr.f(1.0f, 3.0f); wf(a + 0xD0, z); wf(a + 0xD4, s_jr.f(1, 20)); wf(a + 0xD8, s_jr.f(-6, 6)); wf(a + 0xDC, s_jr.f(-6, 6)); wf(a + 0xE0, s_jr.f(-3.1f, 3.1f)); }
        const uint32_t dl[4] = { 0x88, 0xA0, 0xB4, 0xBC }; for (uint32_t d : dl) vm_write32(a + d, now + (s_jr.p(60) ? 0 : s_jr.u() % 4000) - 300);
        if (s_jr.p(25)) { memcpy(vm_base + a + 0xA4, vm_base + ed, 12); vm_write32(a + 0xB0, kind); } if (s_jr.p(25)) { memcpy(vm_base + a + 0x90, vm_base + ed, 12); vm_write32(a + 0x9C, kind); }
        const uint32_t sel = s_jr.u() & 1; const bool det = s_jr.p(80); uint8_t r[2][0x18 + 0x40] = {};
        if (verb) { fprintf(stderr, "[JV] %d kind %u place %X at %g of %g, def %X loop %u a80 %g pos %g %g %g step %g %g\n", i, e.kind, kind, at, top, e.def, vm_base[e.def + 0x50], rdf(a + 0x80), rdf(a + 0x30), rdf(a + 0x34), rdf(a + 0x38), rdf(rd32(rd32(0x0078BFC0 - 0x7D00) - 0x8000) + 0x78), rdf(rd32(rd32(0x0078BFC0 - 0x7D00) - 0x8000) + 0x7C)); fflush(stderr); }
        for (int k = 0; k < 2; k++) {
            if (verb) { fprintf(stderr, "[JV]  %s\n", k ? "new" : "old"); fflush(stderr); }
            memset(vm_base + sc, 0, 24); memset(vm_base + res, 0, 0x50); vm_write32(res + 0x10, 0xFFFFFFFF); ppu_context x = c; x.gpr[3] = a; x.gpr[4] = ed; x.gpr[5] = pl; x.gpr[6] = kind; x.gpr[7] = sel; x.gpr[8] = sc; x.gpr[9] = det ? res : 0;
            if (k) { const JScope scope; if (!jscore(&x, a, ed, pl, kind, sel, sc, det ? res : 0)) { orig++; memcpy(r[1], r[0], sizeof r[0]); continue; } if (t_jh.n == 2) two++; } else { JRef q2; func_001B7070(&x); drain(&x); }
            memcpy(r[k], vm_base + sc, 24); memcpy(r[k] + 24, vm_base + res, 0x40); if (const uint32_t ob = rd32(res)) { ppu_context y = c; y.gpr[3] = ob + 8; y.gpr[4] = res; func_0037CA98(&y); drain(&y); }
        }
        int w = 6; for (int k = 0; k < 5; k++) if (rdf(sc + 4 * k) != 0.0f) w = k; by[w]++;
        if (memcmp(r[0], r[1], sizeof r[0])) { if (bad++ < 6) { fprintf(stderr, "[JFUZZ] score %d differs: edge kind %u, kind %X, sel %u:", i, e.kind, kind, sel); for (int k = 0; k < 22; k++) { uint32_t x, y; memcpy(&x, r[0] + 4 * k, 4); memcpy(&y, r[1] + 4 * k, 4); if (x != y) fprintf(stderr, " [%d] %g/%g", k, jfb(_byteswap_ulong(x)), jfb(_byteswap_ulong(y))); } fprintf(stderr, "\n"); } }
        if (i % 20) continue;
        memcpy(vm_base + s, vm_base + s0, 0x50); vm_write32(s + 4, ed); vm_write32(s + 8, a); vm_write32(s + 0xC, kind); wf(s + 0x20, 0); wf(s + 0x30, top); vm_base[s + 0x40] = (uint8_t)sel; if (s_jr.p(80)) vm_base[s + 0x41] = 0; const float step = s_jr.f(0.05f, 1.0f); uint8_t v[2][28];
        if (verb) { fprintf(stderr, "[JV] search\n"); fflush(stderr); }
        for (int k = 0; k < 2; k++) { memset(vm_base + out, 0, 32); ppu_context x = c; x.gpr[3] = s; x.gpr[4] = 6; x.gpr[7] = out; x.gpr[8] = out + 4; x.fpr[1] = at; x.fpr[2] = step; if (k) n_389200(&x); else { JRef q2; func_00389200(&x); drain(&x); } memcpy(v[k], vm_base + out, 28); }
        sn++; if (memcmp(v[0], v[1], 28)) { if (sbad++ < 5) fprintf(stderr, "[JFUZZ] search %d differs: edge kind %u, kind %X\n", i, e.kind, kind); }
    }
    fprintf(stderr, "[JFUZZ] scores: %d, %u differ, %u left to the original, %u with no place, %u with two hands; edges point/line/curve %u/%u/%u of %zu; ended low %u, side %u, far %u, late %u, good %u, exact %u\n", N, bad, orig, none, two, kinds[0], kinds[1], kinds[2], s_jed.size(), by[0], by[1], by[2], by[3], by[4], by[6]);
    fprintf(stderr, "[JFUZZ] whole searches: %u, %u differ\n", sn, sbad); fflush(stderr); _exit(0);
}
