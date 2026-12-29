/* one source, compiled twice: with the real AVX2 / FMA instructions and with compat_simd.h (see compat_simd_test.c) */
#include <immintrin.h>
#include <string.h>
#define F(i) _mm256_loadu_ps((const float*)in[i])
#define I(i) _mm256_loadu_si256((const __m256i*)in[i])
#define D(i) _mm256_castps_pd_(F(i))
#define X(i) _mm_loadu_ps((const float*)in[i])
#define XI(i) _mm_loadu_si128((const __m128i*)in[i])
static inline __m256d _mm256_castps_pd_(__m256 a) { __m256d r; memcpy(&r, &a, 32); return r; }
#define OF(n, e) static void n(const unsigned (*in)[8], void* o) { _mm256_storeu_ps((float*)o, e); }
#define OI(n, e) static void n(const unsigned (*in)[8], void* o) { _mm256_storeu_si256((__m256i*)o, e); }
#define OD(n, e) static void n(const unsigned (*in)[8], void* o) { const __m256d r = e; memcpy(o, &r, 32); }
#define OX(n, e) static void n(const unsigned (*in)[8], void* o) { _mm_storeu_ps((float*)o, e); }
#define OXI(n, e) static void n(const unsigned (*in)[8], void* o) { _mm_storeu_si128((__m128i*)o, e); }
#define ON(n, e) static void n(const unsigned (*in)[8], void* o) { *(unsigned*)o = (unsigned)(e); }
OX(fmadd4, _mm_fmadd_ps(X(0), X(1), X(2))) OX(fmsub4, _mm_fmsub_ps(X(0), X(1), X(2))) OX(fnmadd4, _mm_fnmadd_ps(X(0), X(1), X(2)))
OX(fmadd1, _mm_fmadd_ss(X(0), X(1), X(2))) OX(fmsub1, _mm_fmsub_ss(X(0), X(1), X(2))) OX(fnmadd1, _mm_fnmadd_ss(X(0), X(1), X(2)))
OF(fmadd8, _mm256_fmadd_ps(F(0), F(1), F(2))) OF(fmsub8, _mm256_fmsub_ps(F(0), F(1), F(2))) OF(fnmadd8, _mm256_fnmadd_ps(F(0), F(1), F(2)))
OF(add, _mm256_add_ps(F(0), F(1))) OF(sub, _mm256_sub_ps(F(0), F(1))) OF(mul, _mm256_mul_ps(F(0), F(1))) OF(dv, _mm256_div_ps(F(0), F(1)))
OF(mn, _mm256_min_ps(F(0), F(1))) OF(mx, _mm256_max_ps(F(0), F(1))) OF(an, _mm256_and_ps(F(0), F(1))) OF(orr, _mm256_or_ps(F(0), F(1)))
OF(xo, _mm256_xor_ps(F(0), F(1))) OF(ann, _mm256_andnot_ps(F(0), F(1))) OF(ul, _mm256_unpacklo_ps(F(0), F(1))) OF(uh, _mm256_unpackhi_ps(F(0), F(1)))
OF(had, _mm256_hadd_ps(F(0), F(1))) OF(sq, _mm256_sqrt_ps(F(0)))
OD(addd, _mm256_add_pd(D(0), D(1))) OD(subd, _mm256_sub_pd(D(0), D(1))) OD(muld, _mm256_mul_pd(D(0), D(1))) OD(mnd, _mm256_min_pd(D(0), D(1))) OD(mxd, _mm256_max_pd(D(0), D(1)))
OD(andd, _mm256_and_pd(D(0), D(1))) OD(xord, _mm256_xor_pd(D(0), D(1)))
OI(ai, _mm256_and_si256(I(0), I(1))) OI(oi, _mm256_or_si256(I(0), I(1))) OI(xi, _mm256_xor_si256(I(0), I(1))) OI(ani, _mm256_andnot_si256(I(0), I(1)))
OI(add32, _mm256_add_epi32(I(0), I(1))) OI(sub32, _mm256_sub_epi32(I(0), I(1))) OI(mul32, _mm256_mullo_epi32(I(0), I(1))) OI(gt32, _mm256_cmpgt_epi32(I(0), I(1))) OI(eq32, _mm256_cmpeq_epi32(I(0), I(3)))
OI(mn32, _mm256_min_epi32(I(0), I(1))) OI(mx32, _mm256_max_epi32(I(0), I(1))) OI(mnu, _mm256_min_epu32(I(0), I(1))) OI(mxu, _mm256_max_epu32(I(0), I(1)))
OI(ul32, _mm256_unpacklo_epi32(I(0), I(1))) OI(uh32, _mm256_unpackhi_epi32(I(0), I(1))) OI(ul64, _mm256_unpacklo_epi64(I(0), I(1))) OI(uh64, _mm256_unpackhi_epi64(I(0), I(1))) OI(sh8, _mm256_shuffle_epi8(I(0), I(1)))
OI(sr, _mm256_srli_epi32(I(0), 13)) OI(sl, _mm256_slli_epi32(I(0), 7)) OI(sa, _mm256_srai_epi32(I(0), 5)) OI(sr16, _mm256_srli_epi16(I(0), 3)) OI(sl16, _mm256_slli_epi16(I(0), 5)) OI(srn, _mm256_srli_epi32(I(0), (int)(in[4][0] & 63)))
OF(s1, _mm256_set1_ps(((const float*)in[0])[3])) OI(s1i, _mm256_set1_epi32((int)in[0][3])) OI(s1h, _mm256_set1_epi16((short)in[0][3])) OI(s1b, _mm256_set1_epi8((char)in[0][3])) OI(s1q, _mm256_set1_epi64x((long long)in[0][3] << 13))
OI(sr32, _mm256_setr_epi32((int)in[0][1], 2, 3, 4, 5, 6, 7, (int)in[0][0])) OF(srf, _mm256_setr_ps(1, 2, 3, 4, 5, 6, 7, 8)) OF(sm, _mm256_set_m128(X(0), X(1)))
OI(sre, _mm256_setr_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, -31))
OI(bc, _mm256_broadcastsi128_si256(XI(0))) OF(bs, _mm256_broadcastss_ps(X(0))) OF(bss, _mm256_broadcast_ss((const float*)in[0] + 2))
OF(shu, _mm256_shuffle_ps(F(0), F(1), 0x9C)) OF(per, _mm256_permute_ps(F(0), 0x6C)) OI(sh32, _mm256_shuffle_epi32(I(0), 0x1E)) OF(ble, _mm256_blend_ps(F(0), F(1), 0xA6))
OX(ex0, _mm256_extractf128_ps(F(0), 0)) OX(ex1, _mm256_extractf128_ps(F(0), 1)) OXI(ei1, _mm256_extracti128_si256(I(0), 1)) OF(in0, _mm256_insertf128_ps(F(0), X(1), 0)) OF(in1, _mm256_insertf128_ps(F(0), X(1), 1)) OI(ii1, _mm256_inserti128_si256(I(0), XI(1), 1))
OI(ie, _mm256_insert_epi32(I(0), (int)in[1][0], 7)) OF(p20, _mm256_permute2f128_ps(F(0), F(1), 0x20)) OF(p31, _mm256_permute2f128_ps(F(0), F(1), 0x31)) OF(p83, _mm256_permute2f128_ps(F(0), F(1), 0x83))
OI(pv, _mm256_permutevar8x32_epi32(I(0), I(1))) OF(pvf, _mm256_permutevar8x32_ps(F(0), I(1))) OF(pvp, _mm256_permutevar_ps(F(0), I(1)))
OF(bv, _mm256_blendv_ps(F(0), F(1), F(2))) OI(bvi, _mm256_blendv_epi8(I(0), I(1), I(2)))
OF(ga, _mm256_i32gather_ps((const float*)in[0], _mm256_and_si256(I(1), _mm256_set1_epi32(15)), 4)) OF(gm, _mm256_mask_i32gather_ps(F(2), (const float*)in[0], _mm256_and_si256(I(1), _mm256_set1_epi32(15)), F(1), 4)) OF(pd, _mm256_castpd_ps(_mm256_permute4x64_pd(_mm256_castps_pd(F(0)), 0xD8))) OI(gai, _mm256_i32gather_epi32((const int*)in[0], _mm256_and_si256(I(1), _mm256_set1_epi32(7)), 8))
OF(ceq, _mm256_cmp_ps(F(0), F(3), _CMP_EQ_OQ)) OF(clt, _mm256_cmp_ps(F(0), F(1), _CMP_LT_OQ)) OF(cle, _mm256_cmp_ps(F(0), F(3), _CMP_LE_OQ)) OF(cgt, _mm256_cmp_ps(F(0), F(1), _CMP_GT_OQ)) OF(cge, _mm256_cmp_ps(F(0), F(3), _CMP_GE_OQ)) OF(cngt, _mm256_cmp_ps(F(0), F(1), _CMP_NGT_UQ))
OD(cgd, _mm256_cmp_pd(D(0), D(1), _CMP_GT_OQ)) OD(cld, _mm256_cmp_pd(D(0), D(1), _CMP_LT_OQ))
ON(mm, _mm256_movemask_ps(F(0))) ON(mm8, _mm256_movemask_epi8(I(0))) ON(tz, _mm256_testz_si256(I(0), I(4))) ON(tz2, _mm256_testz_si256(I(4), I(5)))
OF(cif, _mm256_cvtepi32_ps(I(0))) OI(cfi, _mm256_cvttps_epi32(F(0))) OI(cfr, _mm256_cvtps_epi32(F(0))) OD(cpd, _mm256_cvtps_pd(X(0))) OX(cps, _mm256_cvtpd_ps(D(0))) OD(cid, _mm256_cvtepi32_pd(XI(0))) OXI(cdi, _mm256_cvttpd_epi32(D(0)))
OI(c8, _mm256_cvtepu8_epi32(XI(0))) OI(c16, _mm256_cvtepu16_epi32(XI(0)))
OI(slv, _mm256_sllv_epi32(I(0), I(4))) OI(srv, _mm256_srlv_epi32(I(0), I(4))) OXI(slv4, _mm_sllv_epi32(XI(0), XI(4))) OXI(srv4, _mm_srlv_epi32(XI(0), XI(4))) OXI(sav4, _mm_srav_epi32(XI(0), XI(4))) OI(slvw, _mm256_sllv_epi32(I(0), I(1)))
ON(t32, _tzcnt_u32(in[4][1] & 1 ? in[0][0] : 0)) ON(t64, (unsigned)_tzcnt_u64(in[4][1] & 1 ? (unsigned long long)in[0][0] << 20 : 0)) ON(css, ((union { float f; unsigned u; }){ _mm256_cvtss_f32(F(0)) }).u)
#define T(n) { #n, n }
const struct op { const char* n; void (*f)(const unsigned (*)[8], void*); } TABLE[] = {
 T(fmadd4), T(fmsub4), T(fnmadd4), T(fmadd1), T(fmsub1), T(fnmadd1), T(fmadd8), T(fmsub8), T(fnmadd8), T(add), T(sub), T(mul), T(dv), T(mn), T(mx), T(an), T(orr), T(xo), T(ann), T(ul), T(uh), T(had), T(sq),
 T(addd), T(subd), T(muld), T(mnd), T(mxd), T(andd), T(xord), T(ai), T(oi), T(xi), T(ani), T(add32), T(sub32), T(mul32), T(gt32), T(eq32), T(mn32), T(mx32), T(mnu), T(mxu), T(ul32), T(uh32), T(ul64), T(uh64), T(sh8),
 T(sr), T(sl), T(sa), T(sr16), T(sl16), T(srn), T(s1), T(s1i), T(s1h), T(s1b), T(s1q), T(sr32), T(srf), T(sm), T(sre), T(bc), T(bs), T(bss), T(shu), T(per), T(sh32), T(ble), T(ex0), T(ex1), T(ei1), T(in0), T(in1), T(ii1), T(ie),
 T(p20), T(p31), T(p83), T(pv), T(pvf), T(pvp), T(bv), T(bvi), T(ga), T(gm), T(pd), T(gai), T(ceq), T(clt), T(cle), T(cgt), T(cge), T(cngt), T(cgd), T(cld), T(mm), T(mm8), T(tz), T(tz2), T(cif), T(cfi), T(cfr), T(cpd), T(cps), T(cid), T(cdi),
 T(c8), T(c16), T(slv), T(srv), T(slv4), T(srv4), T(sav4), T(slvw), T(t32), T(t64), T(css), { 0, 0 } };
