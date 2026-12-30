/* Included by main_native.cpp only. The shockwave's distance code, written by hand, same results bit for bit. Every object that can carry the charge is held against
 * every other one, each frame while the shockwave lasts.
 * 000D9BE0: how far two of them are apart. Each {.., +8 shape, +C {object}}; a shape: +4 a point, +10 the part of the object it moves with, +14 a line of points {points, count}
 * (none: the point itself). First the place on a nearest to b's point, then the place on b nearest to that.
 * 000DA6D8: all of the list r3 +2C (next at +28) that a = r4 reaches (its radius at +40), at most 64, handed to 000DA2E8. */
void func_000D9BE0(ppu_context*); void func_000DA6D8(ppu_context*); void func_000DA2E8(ppu_context*);
PORT_LOCAL_NS {
struct KSide { V m[4], at; uint32_t obj, line; };   /* placement of the part, the shape's point in the world */
inline KSide k_side(uint32_t n)
{
    KSide s; const uint32_t sh = rd32(n + 8); s.obj = rd32(rd32(n + 0xC)); const uint32_t m = rd32(s.obj + 0xF8) + (rd32(sh + 0x10) + 1) * 64;
    for (uint32_t i = 0; i < 4; i++) s.m[i] = ldg(m + 16 * i);
    s.at = jpoint(s.m, ldv(vm_base + sh + 4)); s.line = rd32(sh + 0x18) ? sh + 0x14 : 0; return s;
}
struct KInv { V r[3], t; };
inline KInv k_inv(const V* m)   /* inverse placement: cross products over the determinant, the reciprocal refined once */
{
    const V z = _mm_setzero_ps(), o = _mm_set1_ps(1.0f), c01 = jcross(m[0], m[1]), c20 = jcross(m[2], m[0]), c12 = jcross(m[1], m[2]), q = jmad(c01, m[2], z), det = _mm_set1_ps((j0(q) + j1(q)) + j2(q)), n = _mm_sub_ps(z, m[3]);
    const V h = _mm_unpacklo_ps(c12, c01), l = _mm_unpackhi_ps(c12, c01), g = _mm_unpacklo_ps(c20, z), k = _mm_unpackhi_ps(c20, z); const V r0 = _mm_unpacklo_ps(h, g), r1 = _mm_unpackhi_ps(h, g), r2 = _mm_unpacklo_ps(l, k);
    const V t = jmad(r2, jspl(n, 2), jmad(r1, jspl(n, 1), jmad(r0, jspl(n, 0), z))), e = _mm_div_ps(o, det), i = jxyz(jmad(_mm_sub_ps(o, _mm_mul_ps(e, det)), e, e));
    return { { jmad(r0, i, z), jmad(r1, i, z), jmad(r2, i, z) }, jmad(t, i, _mm_setr_ps(0, 0, 0, 1)) };
}
inline V k_near(ppu_context* c, const KSide& s, const KInv& v, V p)   /* the place on the line of s nearest to p */
{
    stvr(c, 2, _mm_add_ps(jdir(v.r, p), v.t)); c->gpr[3] = s.line; n_0D12C0(c); return jpoint(s.m, ldv(&c->vr[2]));
}
inline float k_dist(ppu_context* c, const KSide& a, const KInv* ia, uint32_t bn, KSide& b)
{
    b = k_side(bn); const V p = a.line ? k_near(c, a, *ia, b.at) : a.at, q = b.line ? k_near(c, b, k_inv(b.m), p) : b.at; return jlen(jlen2(_mm_sub_ps(q, p)));
}
inline uint32_t k_type(ppu_context* c, uint32_t obj) { c->gpr[3] = obj; jvcall(c, obj, 8); return rd32((uint32_t)c->gpr[3] + 4); }
inline bool k_odd(ppu_context* c, const KSide& b)   /* b someone who may be shielded: left to the original */
{
    if (k_type(c, b.obj) != 9) return false; const uint32_t w = rd32(b.obj + 0xF64); return w && vm_base[w + 0x2B0];
}
}
static void n_0D9BE0(ppu_context* c)
{
    const uint64_t a3 = c->gpr[3], b4 = c->gpr[4]; const KSide a = k_side((uint32_t)a3); KInv ia; if (a.line) ia = k_inv(a.m); KSide b; float d; bool odd;
    { JFrame f(c, 0x80); d = k_dist(c, a, &ia, (uint32_t)b4, b); odd = k_odd(c, b); }
    if (odd) { c->gpr[3] = a3; c->gpr[4] = b4; func_000D9BE0(c); drain(c); return; }
    c->fpr[1] = d;
}
static void n_0DA6D8(ppu_context* c)
{
    const uint64_t w = c->gpr[3], me = c->gpr[4]; const uint32_t an = (uint32_t)me; JFrame f(c, 0x1C0); const uint32_t list = f.b + 0x80; const KSide a = k_side(an); KInv ia; if (a.line) ia = k_inv(a.m);
    const uint32_t kind = k_type(c, a.obj); uint32_t n = 0; vm_write32(f.b + 0x74, 0); vm_write32(f.b + 0x70, list);
    for (uint32_t bn = rd32((uint32_t)w + 0x2C); bn; bn = rd32(bn + 0x28)) {
        KSide b; float d = k_dist(c, a, &ia, bn, b); const float r = rdf(an + 0x40); if (r < d) continue;
        if (k_odd(c, b)) { c->gpr[3] = me; c->gpr[4] = bn; func_000D9BE0(c); drain(c); d = (float)c->fpr[1]; if (r < d) continue; }
        if (kind != 8 && k_type(c, b.obj) == 8) continue;
        if (n > 63) break;
        vm_write32(list + 4 * n, bn); vm_write32(f.b + 0x74, ++n);
    }
    c->gpr[3] = w; c->gpr[4] = me; c->gpr[5] = me; c->gpr[6] = 0; c->gpr[7] = list; c->gpr[8] = n; func_000DA2E8(c); drain(c);
}
