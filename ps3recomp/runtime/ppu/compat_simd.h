/* The AVX / AVX2 / FMA intrinsics our hand-written code uses, for the build without them (PORT_CPU_COMPAT: SSE4.1).
 * Force-included into every translation unit of that build only, after v242b_compat_fma.h. The normal build never sees it.
 *
 * A 256-bit value stays clang's 32-byte vector type; clang keeps it in two SSE registers. Every operation gives the bits the
 * real instruction gives (tests/compat_simd_test.c compares them on a CPU that has both). The combined multiply-add goes
 * through double precision: the product of two floats is exact there, so only the sum rounds before the result does.
 *   SPU code (SPU_USE_DISPATCH_MT) runs with MXCSR = toward zero: cutting twice is the same as cutting once.
 *   Everything else rounds to nearest: a sum that lands exactly between two floats although it was not exact is moved one
 *   step towards the exact value first. (Toward zero that step changes nothing.) No branches: the profile stays valid.
 *   One known difference: a result in the denormal range, computed to nearest without flush-to-zero, can be one step off. */
#ifndef PS3_COMPAT_SIMD_H
#define PS3_COMPAT_SIMD_H
#if !defined(__AVX2__)
#include <immintrin.h>
#include <smmintrin.h>
#include <string.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"

typedef float     __m256  __attribute__((__vector_size__(32), __aligned__(32)));
typedef double    __m256d __attribute__((__vector_size__(32), __aligned__(32)));
typedef long long __m256i __attribute__((__vector_size__(32), __aligned__(32)));
#define CX static __inline__ __attribute__((__always_inline__))
CX __m128  cx_lo(__m256 a)  { return __builtin_shufflevector(a, a, 0, 1, 2, 3); }
CX __m128  cx_hi(__m256 a)  { return __builtin_shufflevector(a, a, 4, 5, 6, 7); }
CX __m256  cx_j(__m128 l, __m128 h) { return __builtin_shufflevector(l, h, 0, 1, 2, 3, 4, 5, 6, 7); }
CX __m128i cx_loi(__m256i a) { return __builtin_shufflevector(a, a, 0, 1); }
CX __m128i cx_hii(__m256i a) { return __builtin_shufflevector(a, a, 2, 3); }
CX __m256i cx_ji(__m128i l, __m128i h) { return __builtin_shufflevector(l, h, 0, 1, 2, 3); }
CX __m128d cx_lod(__m256d a) { return __builtin_shufflevector(a, a, 0, 1); }
CX __m128d cx_hid(__m256d a) { return __builtin_shufflevector(a, a, 2, 3); }
CX __m256d cx_jd(__m128d l, __m128d h) { return __builtin_shufflevector(l, h, 0, 1, 2, 3); }

/* ---- one 128-bit instruction per half ---- */
#define CX2F(n, op) CX __m256  cx_##n(__m256 a, __m256 b)   { return cx_j(op(cx_lo(a), cx_lo(b)), op(cx_hi(a), cx_hi(b))); }
#define CX2D(n, op) CX __m256d cx_##n(__m256d a, __m256d b) { return cx_jd(op(cx_lod(a), cx_lod(b)), op(cx_hid(a), cx_hid(b))); }
#define CX2I(n, op) CX __m256i cx_##n(__m256i a, __m256i b) { return cx_ji(op(cx_loi(a), cx_loi(b)), op(cx_hii(a), cx_hii(b))); }
#define CX1F(n, op) CX __m256  cx_##n(__m256 a)  { return cx_j(op(cx_lo(a)), op(cx_hi(a))); }
#define CXSI(n, op) CX __m256i cx_##n(__m256i a, int k) { return cx_ji(op(cx_loi(a), k), op(cx_hii(a), k)); }
CX2F(add_ps, _mm_add_ps) CX2F(sub_ps, _mm_sub_ps) CX2F(mul_ps, _mm_mul_ps) CX2F(div_ps, _mm_div_ps)
CX2F(min_ps, _mm_min_ps) CX2F(max_ps, _mm_max_ps) CX2F(and_ps, _mm_and_ps) CX2F(or_ps, _mm_or_ps)
CX2F(xor_ps, _mm_xor_ps) CX2F(andnot_ps, _mm_andnot_ps) CX2F(unpacklo_ps, _mm_unpacklo_ps) CX2F(unpackhi_ps, _mm_unpackhi_ps)
CX __m128 cx_hadd4(__m128 a, __m128 b) { return _mm_add_ps(_mm_shuffle_ps(a, b, 0x88), _mm_shuffle_ps(a, b, 0xDD)); }
CX2F(hadd_ps, cx_hadd4) CX1F(sqrt_ps, _mm_sqrt_ps)
CX2D(add_pd, _mm_add_pd) CX2D(sub_pd, _mm_sub_pd) CX2D(mul_pd, _mm_mul_pd) CX2D(min_pd, _mm_min_pd) CX2D(max_pd, _mm_max_pd)
CX2D(and_pd, _mm_and_pd) CX2D(xor_pd, _mm_xor_pd)
CX2I(and_si, _mm_and_si128) CX2I(or_si, _mm_or_si128) CX2I(xor_si, _mm_xor_si128) CX2I(andnot_si, _mm_andnot_si128)
CX2I(add_epi32, _mm_add_epi32) CX2I(sub_epi32, _mm_sub_epi32) CX2I(mullo_epi32, _mm_mullo_epi32)
CX2I(cmpgt_epi32, _mm_cmpgt_epi32) CX2I(cmpeq_epi32, _mm_cmpeq_epi32)
CX2I(min_epi32, _mm_min_epi32) CX2I(max_epi32, _mm_max_epi32) CX2I(min_epu32, _mm_min_epu32) CX2I(max_epu32, _mm_max_epu32)
CX2I(unpacklo_epi32, _mm_unpacklo_epi32) CX2I(unpackhi_epi32, _mm_unpackhi_epi32)
CX2I(unpacklo_epi64, _mm_unpacklo_epi64) CX2I(unpackhi_epi64, _mm_unpackhi_epi64) CX2I(shuffle_epi8, _mm_shuffle_epi8)
CXSI(srli_epi32, _mm_srli_epi32) CXSI(slli_epi32, _mm_slli_epi32) CXSI(srai_epi32, _mm_srai_epi32)
CXSI(srli_epi16, _mm_srli_epi16) CXSI(slli_epi16, _mm_slli_epi16)

/* ---- load, store, make ---- */
CX __m256  cx_loadu_ps(const float* p) { return cx_j(_mm_loadu_ps(p), _mm_loadu_ps(p + 4)); }
CX void    cx_storeu_ps(float* p, __m256 a) { _mm_storeu_ps(p, cx_lo(a)); _mm_storeu_ps(p + 4, cx_hi(a)); }
CX __m256i cx_loadu_si(const void* p) { return cx_ji(_mm_loadu_si128((const __m128i*)p), _mm_loadu_si128((const __m128i*)p + 1)); }
CX void    cx_storeu_si(void* p, __m256i a) { _mm_storeu_si128((__m128i*)p, cx_loi(a)); _mm_storeu_si128((__m128i*)p + 1, cx_hii(a)); }
CX __m256  cx_set1_ps(float x) { const __m128 v = _mm_set1_ps(x); return cx_j(v, v); }
CX __m256d cx_set1_pd(double x) { const __m128d v = _mm_set1_pd(x); return cx_jd(v, v); }
CX __m256i cx_set1_epi32(int x) { const __m128i v = _mm_set1_epi32(x); return cx_ji(v, v); }
CX __m256i cx_set1_epi16(short x) { const __m128i v = _mm_set1_epi16(x); return cx_ji(v, v); }
CX __m256i cx_set1_epi8(char x) { const __m128i v = _mm_set1_epi8(x); return cx_ji(v, v); }
CX __m256i cx_set1_epi64x(long long x) { const __m128i v = _mm_set1_epi64x(x); return cx_ji(v, v); }
CX __m256  cx_setzero_ps(void) { return cx_j(_mm_setzero_ps(), _mm_setzero_ps()); }
CX __m256d cx_setzero_pd(void) { return cx_jd(_mm_setzero_pd(), _mm_setzero_pd()); }
CX __m256i cx_setzero_si(void) { return cx_ji(_mm_setzero_si128(), _mm_setzero_si128()); }
CX __m256i cx_setr_epi32(int a, int b, int c, int d, int e, int f, int g, int h) { return cx_ji(_mm_setr_epi32(a, b, c, d), _mm_setr_epi32(e, f, g, h)); }
CX __m256  cx_setr_ps(float a, float b, float c, float d, float e, float f, float g, float h) { return cx_j(_mm_setr_ps(a, b, c, d), _mm_setr_ps(e, f, g, h)); }
#define cx_setr_epi8(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, b0, b1, b2, b3, b4, b5, b6, b7, b8, b9, b10, b11, b12, b13, b14, b15) \
    cx_ji(_mm_setr_epi8(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15), \
          _mm_setr_epi8(b0, b1, b2, b3, b4, b5, b6, b7, b8, b9, b10, b11, b12, b13, b14, b15))
CX __m256  cx_set_m128(__m128 h, __m128 l) { return cx_j(l, h); }
CX __m256i cx_bcast_si128(__m128i a) { return cx_ji(a, a); }
CX __m256  cx_bcastss(__m128 a) { const __m128 v = _mm_shuffle_ps(a, a, 0); return cx_j(v, v); }
CX __m256  cx_bcast_ss(const float* p) { return cx_set1_ps(*p); }
CX __m256  cx_castsi_ps(__m256i a) { return (__m256)a; }
CX __m256i cx_castps_si(__m256 a) { return (__m256i)a; }
CX __m256  cx_castpd_ps(__m256d a) { return (__m256)a; }
CX __m256d cx_castps_pd(__m256 a) { return (__m256d)a; }
CX __m256d cx_permute4x64_pd(__m256d a, int m) { __m256d r; for (int i = 0; i < 4; i++) r[i] = a[(m >> (2 * i)) & 3]; return r; }
CX __m256  cx_cast128(__m128 a) { return cx_j(a, _mm_setzero_ps()); }        /* the upper half is undefined in the original: 0 */
CX __m256i cx_cast128i(__m128i a) { return cx_ji(a, _mm_setzero_si128()); }
CX float   cx_cvtss(__m256 a) { return a[0]; }

/* ---- shuffles ---- */
#define cx_shuffle_ps(a, b, m) __extension__({ const __m256 a_ = (a), b_ = (b); cx_j(_mm_shuffle_ps(cx_lo(a_), cx_lo(b_), (m)), _mm_shuffle_ps(cx_hi(a_), cx_hi(b_), (m))); })
#define cx_permute_ps(a, m)    __extension__({ const __m256 p_ = (a); cx_j(_mm_shuffle_ps(cx_lo(p_), cx_lo(p_), (m)), _mm_shuffle_ps(cx_hi(p_), cx_hi(p_), (m))); })
#define cx_shuffle_epi32(a, m) __extension__({ const __m256i p_ = (a); cx_ji(_mm_shuffle_epi32(cx_loi(p_), (m)), _mm_shuffle_epi32(cx_hii(p_), (m))); })
#define cx_blend_ps(a, b, m)   __extension__({ const __m256 a_ = (a), b_ = (b); cx_j(_mm_blend_ps(cx_lo(a_), cx_lo(b_), (m) & 15), _mm_blend_ps(cx_hi(a_), cx_hi(b_), ((m) >> 4) & 15)); })
#define cx_extractf(a, i)      ((i) & 1 ? cx_hi(a) : cx_lo(a))
#define cx_extracti(a, i)      ((i) & 1 ? cx_hii(a) : cx_loi(a))
CX __m256  cx_insertf(__m256 a, __m128 b, int i) { return i & 1 ? cx_j(cx_lo(a), b) : cx_j(b, cx_hi(a)); }
CX __m256i cx_inserti(__m256i a, __m128i b, int i) { return i & 1 ? cx_ji(cx_loi(a), b) : cx_ji(b, cx_hii(a)); }
CX __m256i cx_insert_epi32(__m256i a, int x, int i) { typedef int v8 __attribute__((__vector_size__(32))); v8 v = (v8)a; v[i & 7] = x; return (__m256i)v; }
CX __m128  cx_half(__m256 a, __m256 b, int k) { return k & 8 ? _mm_setzero_ps() : k & 2 ? (k & 1 ? cx_hi(b) : cx_lo(b)) : (k & 1 ? cx_hi(a) : cx_lo(a)); }
CX __m256  cx_permute2f128(__m256 a, __m256 b, int m) { return cx_j(cx_half(a, b, m & 15), cx_half(a, b, (m >> 4) & 15)); }
CX __m128i cx_bytes4(__m128i i) { return _mm_add_epi32(_mm_mullo_epi32(_mm_and_si128(i, _mm_set1_epi32(3)), _mm_set1_epi32(0x04040404)), _mm_set1_epi32(0x03020100)); }
CX __m128i cx_pick8(__m256i a, __m128i i)   /* any of the eight words for each of four */
{
    const __m128i s = cx_bytes4(i), l = _mm_shuffle_epi8(cx_loi(a), s), h = _mm_shuffle_epi8(cx_hii(a), s);
    return _mm_castps_si128(_mm_blendv_ps(_mm_castsi128_ps(l), _mm_castsi128_ps(h), _mm_castsi128_ps(_mm_slli_epi32(i, 29))));
}
CX __m256i cx_permutevar8x32(__m256i a, __m256i i) { return cx_ji(cx_pick8(a, cx_loi(i)), cx_pick8(a, cx_hii(i))); }
CX __m256  cx_permutevar8x32f(__m256 a, __m256i i) { return (__m256)cx_permutevar8x32((__m256i)a, i); }
CX __m128  cx_permutevar4(__m128 a, __m128i i) { return _mm_castsi128_ps(_mm_shuffle_epi8(_mm_castps_si128(a), cx_bytes4(i))); }
CX __m256  cx_permutevar_ps(__m256 a, __m256i i) { return cx_j(cx_permutevar4(cx_lo(a), cx_loi(i)), cx_permutevar4(cx_hi(a), cx_hii(i))); }
CX __m256  cx_blendv_ps(__m256 a, __m256 b, __m256 m) { return cx_j(_mm_blendv_ps(cx_lo(a), cx_lo(b), cx_lo(m)), _mm_blendv_ps(cx_hi(a), cx_hi(b), cx_hi(m))); }
CX __m256i cx_blendv_epi8(__m256i a, __m256i b, __m256i m) { return cx_ji(_mm_blendv_epi8(cx_loi(a), cx_loi(b), cx_loi(m)), _mm_blendv_epi8(cx_hii(a), cx_hii(b), cx_hii(m))); }
CX __m256  cx_gather_ps(const float* p, __m256i i, int s) { __m256 r; const char* q = (const char*)p; int n[8]; cx_storeu_si(n, i);
    for (int k = 0; k < 8; k++) { float f; memcpy(&f, q + (long long)n[k] * s, 4); r[k] = f; } return r; }
CX __m256  cx_mask_gather_ps(__m256 r, const float* p, __m256i i, __m256 k, int s) { const char* q = (const char*)p; int n[8]; cx_storeu_si(n, i);   /* reads only where the top bit of k is set */
    const int m = _mm_movemask_ps(cx_lo(k)) | _mm_movemask_ps(cx_hi(k)) << 4; for (int j = 0; j < 8; j++) if (m >> j & 1) { float f; memcpy(&f, q + (long long)n[j] * s, 4); r[j] = f; } return r; }
CX __m256i cx_gather_epi32(const int* p, __m256i i, int s) { return (__m256i)cx_gather_ps((const float*)p, i, s); }

/* ---- compare, mask ---- */
CX __m128 cx_cmp4(__m128 a, __m128 b, int p)
{
    switch (p & 15) { case 0: return _mm_cmpeq_ps(a, b); case 1: return _mm_cmplt_ps(a, b); case 2: return _mm_cmple_ps(a, b); case 3: return _mm_cmpunord_ps(a, b);
        case 4: return _mm_cmpneq_ps(a, b); case 5: return _mm_cmpnlt_ps(a, b); case 6: return _mm_cmpnle_ps(a, b); case 7: return _mm_cmpord_ps(a, b);
        case 9: return _mm_cmpnge_ps(a, b); case 10: return _mm_cmpngt_ps(a, b); case 13: return _mm_cmpge_ps(a, b); case 14: return _mm_cmpgt_ps(a, b); default: __builtin_trap(); }
}
CX __m128d cx_cmp2(__m128d a, __m128d b, int p)
{
    switch (p & 15) { case 0: return _mm_cmpeq_pd(a, b); case 1: return _mm_cmplt_pd(a, b); case 2: return _mm_cmple_pd(a, b); case 3: return _mm_cmpunord_pd(a, b);
        case 4: return _mm_cmpneq_pd(a, b); case 5: return _mm_cmpnlt_pd(a, b); case 6: return _mm_cmpnle_pd(a, b); case 7: return _mm_cmpord_pd(a, b);
        case 9: return _mm_cmpnge_pd(a, b); case 10: return _mm_cmpngt_pd(a, b); case 13: return _mm_cmpge_pd(a, b); case 14: return _mm_cmpgt_pd(a, b); default: __builtin_trap(); }
}
CX __m256  cx_cmp_ps(__m256 a, __m256 b, int p) { return cx_j(cx_cmp4(cx_lo(a), cx_lo(b), p), cx_cmp4(cx_hi(a), cx_hi(b), p)); }
CX __m256d cx_cmp_pd(__m256d a, __m256d b, int p) { return cx_jd(cx_cmp2(cx_lod(a), cx_lod(b), p), cx_cmp2(cx_hid(a), cx_hid(b), p)); }
CX int cx_movemask_ps(__m256 a) { return _mm_movemask_ps(cx_lo(a)) | _mm_movemask_ps(cx_hi(a)) << 4; }
CX int cx_movemask_epi8(__m256i a) { return (int)((unsigned)_mm_movemask_epi8(cx_loi(a)) | (unsigned)_mm_movemask_epi8(cx_hii(a)) << 16); }
CX int cx_testz(__m256i a, __m256i b) { const __m256i v = cx_and_si(a, b), z = v; const __m128i o = _mm_or_si128(cx_loi(z), cx_hii(z)); return _mm_testz_si128(o, o); }

/* ---- convert ---- */
CX __m256  cx_cvtepi32_ps(__m256i a) { return cx_j(_mm_cvtepi32_ps(cx_loi(a)), _mm_cvtepi32_ps(cx_hii(a))); }
CX __m256i cx_cvttps_epi32(__m256 a) { return cx_ji(_mm_cvttps_epi32(cx_lo(a)), _mm_cvttps_epi32(cx_hi(a))); }
CX __m256i cx_cvtps_epi32(__m256 a) { return cx_ji(_mm_cvtps_epi32(cx_lo(a)), _mm_cvtps_epi32(cx_hi(a))); }
CX __m256d cx_cvtps_pd(__m128 a) { return cx_jd(_mm_cvtps_pd(a), _mm_cvtps_pd(_mm_movehl_ps(a, a))); }
CX __m128  cx_cvtpd_ps(__m256d a) { return _mm_movelh_ps(_mm_cvtpd_ps(cx_lod(a)), _mm_cvtpd_ps(cx_hid(a))); }
CX __m256d cx_cvtepi32_pd(__m128i a) { return cx_jd(_mm_cvtepi32_pd(a), _mm_cvtepi32_pd(_mm_unpackhi_epi64(a, a))); }
CX __m128i cx_cvttpd_epi32(__m256d a) { return _mm_unpacklo_epi64(_mm_cvttpd_epi32(cx_lod(a)), _mm_cvttpd_epi32(cx_hid(a))); }
CX __m256i cx_cvtepu8_epi32(__m128i a) { return cx_ji(_mm_cvtepu8_epi32(a), _mm_cvtepu8_epi32(_mm_srli_si128(a, 4))); }
CX __m256i cx_cvtepu16_epi32(__m128i a) { return cx_ji(_mm_cvtepu16_epi32(a), _mm_cvtepu16_epi32(_mm_srli_si128(a, 8))); }

/* ---- a shift of its own for each word; 32 and more: nothing left (srav: the sign) ---- */
CX __m128i cx_pow2(__m128i n) { return _mm_cvttps_epi32(_mm_castsi128_ps(_mm_slli_epi32(_mm_add_epi32(n, _mm_set1_epi32(127)), 23))); }   /* 1 << n for 0..31 (31: 0x80000000) */
CX __m128i cx_small(__m128i n) { return _mm_cmpeq_epi32(_mm_min_epu32(n, _mm_set1_epi32(31)), n); }
CX __m128i cx_sllv4(__m128i a, __m128i n) { return _mm_and_si128(_mm_mullo_epi32(a, cx_pow2(_mm_and_si128(n, _mm_set1_epi32(31)))), cx_small(n)); }
CX __m128i cx_srlv4(__m128i a, __m128i n) { __m128i r; unsigned x[4], k[4]; _mm_storeu_si128((__m128i*)x, a); _mm_storeu_si128((__m128i*)k, n);
    r = _mm_setr_epi32((int)(x[0] >> (k[0] & 31)), (int)(x[1] >> (k[1] & 31)), (int)(x[2] >> (k[2] & 31)), (int)(x[3] >> (k[3] & 31))); return _mm_and_si128(r, cx_small(n)); }
CX __m128i cx_srav4(__m128i a, __m128i n) { int x[4]; unsigned k[4]; _mm_storeu_si128((__m128i*)x, a); _mm_storeu_si128((__m128i*)k, _mm_min_epu32(n, _mm_set1_epi32(31)));
    return _mm_setr_epi32(x[0] >> k[0], x[1] >> k[1], x[2] >> k[2], x[3] >> k[3]); }
CX2I(sllv_epi32, cx_sllv4) CX2I(srlv_epi32, cx_srlv4)

/* ---- combined multiply-add, one rounding ---- */
#if defined(SPU_USE_DISPATCH_MT)
CX __m128d cx_sum(__m128d p, __m128d c) { return _mm_add_pd(p, c); }
#else
CX __m128d cx_sum(__m128d p, __m128d c)
{
    const __m128d s = _mm_add_pd(p, c), t = _mm_sub_pd(s, p), e = _mm_add_pd(_mm_sub_pd(p, _mm_sub_pd(s, t)), _mm_sub_pd(c, t));   /* s + e = p + c, exactly */
    const __m128i b = _mm_castpd_si128(s);
    __m128i m = _mm_cmpeq_epi64(_mm_and_si128(b, _mm_set1_epi64x(0x1FFFFFFF)), _mm_set1_epi64x(0x10000000));                          /* between two floats ... */
    m = _mm_and_si128(m, _mm_castpd_si128(_mm_cmpneq_pd(e, _mm_setzero_pd())));                                                          /* ... but not exactly */
    const __m128i down = _mm_shuffle_epi32(_mm_srai_epi32(_mm_xor_si128(b, _mm_castpd_si128(e)), 31), 0xF5);                           /* e points towards zero: -1 */
    return _mm_castsi128_pd(_mm_add_epi64(b, _mm_and_si128(m, _mm_or_si128(down, _mm_set1_epi64x(1)))));
}
#endif
CX __m128 cx_fmadd4(__m128 a, __m128 b, __m128 c)
{
    const __m128d l = cx_sum(_mm_mul_pd(_mm_cvtps_pd(a), _mm_cvtps_pd(b)), _mm_cvtps_pd(c));
    const __m128d h = cx_sum(_mm_mul_pd(_mm_cvtps_pd(_mm_movehl_ps(a, a)), _mm_cvtps_pd(_mm_movehl_ps(b, b))), _mm_cvtps_pd(_mm_movehl_ps(c, c)));
    return _mm_movelh_ps(_mm_cvtpd_ps(l), _mm_cvtpd_ps(h));
}
CX __m128 cx_neg4(__m128 a) { return _mm_xor_ps(a, _mm_castsi128_ps(_mm_set1_epi32((int)0x80000000u))); }
CX __m128 cx_fmsub4(__m128 a, __m128 b, __m128 c)  { return cx_fmadd4(a, b, cx_neg4(c)); }
CX __m128 cx_fnmadd4(__m128 a, __m128 b, __m128 c) { return cx_fmadd4(cx_neg4(a), b, c); }
CX __m128 cx_fmadd1(__m128 a, __m128 b, __m128 c)  { return _mm_move_ss(a, cx_fmadd4(_mm_move_ss(_mm_setzero_ps(), a), _mm_move_ss(_mm_setzero_ps(), b), _mm_move_ss(_mm_setzero_ps(), c))); }
CX __m128 cx_fmsub1(__m128 a, __m128 b, __m128 c)  { return cx_fmadd1(a, b, cx_neg4(c)); }
CX __m128 cx_fnmadd1(__m128 a, __m128 b, __m128 c) { return _mm_move_ss(a, cx_fmadd1(cx_neg4(a), b, c)); }
#define CX3F(n, op) CX __m256 cx_##n(__m256 a, __m256 b, __m256 c) { return cx_j(op(cx_lo(a), cx_lo(b), cx_lo(c)), op(cx_hi(a), cx_hi(b), cx_hi(c))); }
CX3F(fmadd_ps, cx_fmadd4) CX3F(fmsub_ps, cx_fmsub4) CX3F(fnmadd_ps, cx_fnmadd4)

CX unsigned cx_tzcnt32(unsigned x) { return x ? (unsigned)__builtin_ctz(x) : 32u; }
CX unsigned long long cx_tzcnt64(unsigned long long x) { return x ? (unsigned long long)__builtin_ctzll(x) : 64u; }

#undef CX
#undef CX2F
#undef CX2D
#undef CX2I
#undef CX1F
#undef CX3F
#undef CXSI
#pragma clang diagnostic pop
#pragma clang diagnostic ignored "-Wpsabi"
#ifndef CX_NO_NAMES   /* the test keeps the real ones */
#define _mm_fmadd_ps cx_fmadd4
#define _mm_fmsub_ps cx_fmsub4
#define _mm_fnmadd_ps cx_fnmadd4
#define _mm_fmadd_ss cx_fmadd1
#define _mm_fmsub_ss cx_fmsub1
#define _mm_fnmadd_ss cx_fnmadd1
#define _mm_sllv_epi32 cx_sllv4
#define _mm_srlv_epi32 cx_srlv4
#define _mm_srav_epi32 cx_srav4
#define _mm_popcnt_u32(x) __builtin_popcount(x)
#define _tzcnt_u32 cx_tzcnt32
#define _tzcnt_u64 cx_tzcnt64
#ifndef __FMA__
#define __FMA__ 1   /* spu_helpers.h and others: the packed form above instead of four calls */
#endif
#define _mm256_add_ps cx_add_ps
#define _mm256_sub_ps cx_sub_ps
#define _mm256_mul_ps cx_mul_ps
#define _mm256_div_ps cx_div_ps
#define _mm256_min_ps cx_min_ps
#define _mm256_max_ps cx_max_ps
#define _mm256_and_ps cx_and_ps
#define _mm256_or_ps cx_or_ps
#define _mm256_xor_ps cx_xor_ps
#define _mm256_andnot_ps cx_andnot_ps
#define _mm256_unpacklo_ps cx_unpacklo_ps
#define _mm256_unpackhi_ps cx_unpackhi_ps
#define _mm256_hadd_ps cx_hadd_ps
#define _mm256_sqrt_ps cx_sqrt_ps
#define _mm256_add_pd cx_add_pd
#define _mm256_sub_pd cx_sub_pd
#define _mm256_mul_pd cx_mul_pd
#define _mm256_min_pd cx_min_pd
#define _mm256_max_pd cx_max_pd
#define _mm256_and_pd cx_and_pd
#define _mm256_xor_pd cx_xor_pd
#define _mm256_add_epi32 cx_add_epi32
#define _mm256_sub_epi32 cx_sub_epi32
#define _mm256_mullo_epi32 cx_mullo_epi32
#define _mm256_cmpgt_epi32 cx_cmpgt_epi32
#define _mm256_cmpeq_epi32 cx_cmpeq_epi32
#define _mm256_min_epi32 cx_min_epi32
#define _mm256_max_epi32 cx_max_epi32
#define _mm256_min_epu32 cx_min_epu32
#define _mm256_max_epu32 cx_max_epu32
#define _mm256_unpacklo_epi32 cx_unpacklo_epi32
#define _mm256_unpackhi_epi32 cx_unpackhi_epi32
#define _mm256_unpacklo_epi64 cx_unpacklo_epi64
#define _mm256_unpackhi_epi64 cx_unpackhi_epi64
#define _mm256_shuffle_epi8 cx_shuffle_epi8
#define _mm256_srli_epi32 cx_srli_epi32
#define _mm256_slli_epi32 cx_slli_epi32
#define _mm256_srai_epi32 cx_srai_epi32
#define _mm256_srli_epi16 cx_srli_epi16
#define _mm256_slli_epi16 cx_slli_epi16
#define _mm256_loadu_ps cx_loadu_ps
#define _mm256_storeu_ps cx_storeu_ps
#define _mm256_set1_ps cx_set1_ps
#define _mm256_set1_pd cx_set1_pd
#define _mm256_set1_epi32 cx_set1_epi32
#define _mm256_set1_epi16 cx_set1_epi16
#define _mm256_set1_epi8 cx_set1_epi8
#define _mm256_set1_epi64x cx_set1_epi64x
#define _mm256_setzero_ps cx_setzero_ps
#define _mm256_setzero_pd cx_setzero_pd
#define _mm256_setr_epi32 cx_setr_epi32
#define _mm256_setr_ps cx_setr_ps
#define _mm256_setr_epi8 cx_setr_epi8
#define _mm256_set_m128 cx_set_m128
#define _mm256_shuffle_ps cx_shuffle_ps
#define _mm256_permute_ps cx_permute_ps
#define _mm256_shuffle_epi32 cx_shuffle_epi32
#define _mm256_blend_ps cx_blend_ps
#define _mm256_insert_epi32 cx_insert_epi32
#define _mm256_permutevar_ps cx_permutevar_ps
#define _mm256_blendv_ps cx_blendv_ps
#define _mm256_blendv_epi8 cx_blendv_epi8
#define _mm256_cmp_ps cx_cmp_ps
#define _mm256_cmp_pd cx_cmp_pd
#define _mm256_movemask_ps cx_movemask_ps
#define _mm256_movemask_epi8 cx_movemask_epi8
#define _mm256_cvtepi32_ps cx_cvtepi32_ps
#define _mm256_cvttps_epi32 cx_cvttps_epi32
#define _mm256_cvtps_epi32 cx_cvtps_epi32
#define _mm256_cvtps_pd cx_cvtps_pd
#define _mm256_cvtpd_ps cx_cvtpd_ps
#define _mm256_cvtepi32_pd cx_cvtepi32_pd
#define _mm256_cvttpd_epi32 cx_cvttpd_epi32
#define _mm256_cvtepu8_epi32 cx_cvtepu8_epi32
#define _mm256_cvtepu16_epi32 cx_cvtepu16_epi32
#define _mm256_sllv_epi32 cx_sllv_epi32
#define _mm256_srlv_epi32 cx_srlv_epi32
#define _mm256_fmadd_ps cx_fmadd_ps
#define _mm256_fmsub_ps cx_fmsub_ps
#define _mm256_fnmadd_ps cx_fnmadd_ps
#define _mm256_load_ps cx_loadu_ps
#define _mm256_store_ps cx_storeu_ps
#define _mm256_loadu_si256 cx_loadu_si
#define _mm256_load_si256 cx_loadu_si
#define _mm256_storeu_si256 cx_storeu_si
#define _mm256_store_si256 cx_storeu_si
#define _mm256_setzero_si256 cx_setzero_si
#define _mm256_and_si256 cx_and_si
#define _mm256_or_si256 cx_or_si
#define _mm256_xor_si256 cx_xor_si
#define _mm256_andnot_si256 cx_andnot_si
#define _mm256_broadcastsi128_si256 cx_bcast_si128
#define _mm256_broadcastss_ps cx_bcastss
#define _mm256_broadcast_ss cx_bcast_ss
#define _mm256_castsi256_ps cx_castsi_ps
#define _mm256_castps_si256 cx_castps_si
#define _mm256_castpd_ps cx_castpd_ps
#define _mm256_castps_pd cx_castps_pd
#define _mm256_permute4x64_pd cx_permute4x64_pd
#define _mm256_castps256_ps128 cx_lo
#define _mm256_castsi256_si128 cx_loi
#define _mm256_castps128_ps256 cx_cast128
#define _mm256_castsi128_si256 cx_cast128i
#define _mm256_cvtss_f32 cx_cvtss
#define _mm256_extractf128_ps cx_extractf
#define _mm256_extracti128_si256 cx_extracti
#define _mm256_insertf128_ps cx_insertf
#define _mm256_inserti128_si256 cx_inserti
#define _mm256_permute2f128_ps cx_permute2f128
#define _mm256_permutevar8x32_epi32 cx_permutevar8x32
#define _mm256_permutevar8x32_ps cx_permutevar8x32f
#define _mm256_i32gather_ps cx_gather_ps
#define _mm256_mask_i32gather_ps cx_mask_gather_ps
#define _mm256_i32gather_epi32 cx_gather_epi32
#define _mm256_testz_si256 cx_testz
#endif
#endif
#endif
