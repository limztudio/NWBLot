// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "vector_swizzle.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace SIMDVectorDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL AllComparisonMask(SIMDVectorSingle value)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return vminvq_u32(vreinterpretq_u32_f32(value)) != 0u;
#else
    return (VectorMoveMask(value) & VectorComponentMask::s_XYZW) == VectorComponentMask::s_XYZW;
#endif
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace SIMDVectorDoubleDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_HAS_SSE2)
FOUNDATION_INLINE NativeUIntPair EqualBitsPair(NativeUIntPair v0, NativeUIntPair v1)noexcept{
#if defined(FOUNDATION_HAS_SSE4)
    return _mm_cmpeq_epi64(v0, v1);
#else
    const __m128i words = _mm_cmpeq_epi32(v0, v1);
    return _mm_and_si128(words, _mm_shuffle_epi32(words, _MM_SHUFFLE(2, 3, 0, 1)));
#endif
}
#endif

template<u32 ActiveMask>
FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL AllComparisonMask(SIMDVectorDouble value)noexcept{
    static_assert(ActiveMask == VectorDoubleComponentMask::s_DoubleXYZ || ActiveMask == VectorDoubleComponentMask::s_DoubleXYZW);
#if defined(FOUNDATION_HAS_NEON64)
    constexpr u64 s_AllOnesLaneMask = 0xFFFFFFFFFFFFFFFFu;
    NativeUIntPair high = GetHighBits(value);
    if constexpr(ActiveMask == VectorDoubleComponentMask::s_DoubleXYZ)
        high = vsetq_lane_u64(s_AllOnesLaneMask, high, 1);
    return vminvq_u32(BitCast<uint32x4_t>(vandq_u64(GetLowBits(value), high))) != 0u;
#else
    return (VectorDoubleMoveMask(value) & ActiveMask) == ActiveMask;
#endif
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorEqual(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSetInt(
        VectorGetX(v0) == VectorGetX(v1) ? s_SelectTrueMask32 : 0u,
        VectorGetY(v0) == VectorGetY(v1) ? s_SelectTrueMask32 : 0u,
        VectorGetZ(v0) == VectorGetZ(v1) ? s_SelectTrueMask32 : 0u,
        VectorGetW(v0) == VectorGetW(v1) ? s_SelectTrueMask32 : 0u
    );
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vceqq_f32(v0, v1));
#else
    return _mm_cmpeq_ps(v0, v1);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleEqual(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromUIntPairs(vceqq_f64(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), vceqq_f64(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_cmp_pd(BitCast<__m256d>(v0), BitCast<__m256d>(v1), _CMP_EQ_OQ));
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromPairs(_mm_cmpeq_pd(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), _mm_cmpeq_pd(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#else
    return BitCast<SIMDVectorDouble>(v0 == v1);
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorEqualInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSetInt(
        VectorGetIntX(v0) == VectorGetIntX(v1) ? s_SelectTrueMask32 : 0u,
        VectorGetIntY(v0) == VectorGetIntY(v1) ? s_SelectTrueMask32 : 0u,
        VectorGetIntZ(v0) == VectorGetIntZ(v1) ? s_SelectTrueMask32 : 0u,
        VectorGetIntW(v0) == VectorGetIntW(v1) ? s_SelectTrueMask32 : 0u
    );
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vceqq_u32(vreinterpretq_u32_f32(v0), vreinterpretq_u32_f32(v1)));
#else
    return _mm_castsi128_ps(_mm_cmpeq_epi32(_mm_castps_si128(v0), _mm_castps_si128(v1)));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleEqualInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromUIntPairs(vceqq_u64(SIMDVectorDoubleDetail::GetLowBits(v0), SIMDVectorDoubleDetail::GetLowBits(v1)), vceqq_u64(SIMDVectorDoubleDetail::GetHighBits(v0), SIMDVectorDoubleDetail::GetHighBits(v1)));
#elif defined(FOUNDATION_HAS_AVX2)
    return BitCast<SIMDVectorDouble>(_mm256_cmpeq_epi64(BitCast<__m256i>(v0), BitCast<__m256i>(v1)));
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromUIntPairs(
        SIMDVectorDoubleDetail::EqualBitsPair(SIMDVectorDoubleDetail::GetLowBits(v0), SIMDVectorDoubleDetail::GetLowBits(v1)),
        SIMDVectorDoubleDetail::EqualBitsPair(SIMDVectorDoubleDetail::GetHighBits(v0), SIMDVectorDoubleDetail::GetHighBits(v1))
    );
#else
    const SIMDVectorDoubleDetail::UIntVector v0Bits = BitCast<SIMDVectorDoubleDetail::UIntVector>(v0);
    const SIMDVectorDoubleDetail::UIntVector v1Bits = BitCast<SIMDVectorDoubleDetail::UIntVector>(v1);
    return BitCast<SIMDVectorDouble>(v0Bits == v1Bits);
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorNearEqual(SIMDVectorSingle v0, SIMDVectorSingle v1, SIMDVectorSingle epsilon)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSetInt(
        Abs(VectorGetX(v0) - VectorGetX(v1)) <= VectorGetX(epsilon) ? s_SelectTrueMask32 : 0u,
        Abs(VectorGetY(v0) - VectorGetY(v1)) <= VectorGetY(epsilon) ? s_SelectTrueMask32 : 0u,
        Abs(VectorGetZ(v0) - VectorGetZ(v1)) <= VectorGetZ(epsilon) ? s_SelectTrueMask32 : 0u,
        Abs(VectorGetW(v0) - VectorGetW(v1)) <= VectorGetW(epsilon) ? s_SelectTrueMask32 : 0u
    );
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vcleq_f32(vabsq_f32(vsubq_f32(v0, v1)), epsilon));
#else
    const SIMDVectorSingle delta = _mm_andnot_ps(s_SIMDNegativeZero, _mm_sub_ps(v0, v1));
    return _mm_cmple_ps(delta, epsilon);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleNearEqual(SIMDVectorDouble v0, SIMDVectorDouble v1, SIMDVectorDouble epsilon)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromUIntPairs(
        vcleq_f64(vabsq_f64(vsubq_f64(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1))), SIMDVectorDoubleDetail::GetLow(epsilon)),
        vcleq_f64(vabsq_f64(vsubq_f64(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1))), SIMDVectorDoubleDetail::GetHigh(epsilon))
    );
#elif defined(FOUNDATION_HAS_AVX)
    const __m256d difference = _mm256_and_pd(_mm256_sub_pd(BitCast<__m256d>(v0), BitCast<__m256d>(v1)), BitCast<__m256d>(SIMDVectorDouble(s_DoubleSIMDAbsMask)));
    return BitCast<SIMDVectorDouble>(_mm256_cmp_pd(difference, BitCast<__m256d>(epsilon), _CMP_LE_OQ));
#elif defined(FOUNDATION_HAS_SSE2)
    const __m128d absMask = SIMDVectorDoubleDetail::GetLow(s_DoubleSIMDAbsMask);
    return SIMDVectorDoubleDetail::FromPairs(
        _mm_cmple_pd(_mm_and_pd(_mm_sub_pd(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), absMask), SIMDVectorDoubleDetail::GetLow(epsilon)),
        _mm_cmple_pd(_mm_and_pd(_mm_sub_pd(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)), absMask), SIMDVectorDoubleDetail::GetHigh(epsilon))
    );
#else
    return BitCast<SIMDVectorDouble>(__builtin_elementwise_abs(v0 - v1) <= epsilon);
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorNotEqual(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return SIMDConvertDetail::MakeU32(v0.f[0] != v1.f[0] ? s_SelectTrueMask32 : 0u, v0.f[1] != v1.f[1] ? s_SelectTrueMask32 : 0u, v0.f[2] != v1.f[2] ? s_SelectTrueMask32 : 0u, v0.f[3] != v1.f[3] ? s_SelectTrueMask32 : 0u);
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vmvnq_u32(vceqq_f32(v0, v1)));
#else
    return _mm_cmpneq_ps(v0, v1);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleNotEqual(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    const uint64x2_t allBits = vdupq_n_u64(s_SelectTrueMask64);
    return SIMDVectorDoubleDetail::FromUIntPairs(veorq_u64(vceqq_f64(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), allBits), veorq_u64(vceqq_f64(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)), allBits));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_cmp_pd(BitCast<__m256d>(v0), BitCast<__m256d>(v1), _CMP_NEQ_UQ));
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromPairs(_mm_cmpneq_pd(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), _mm_cmpneq_pd(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#else
    return BitCast<SIMDVectorDouble>(v0 != v1);
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorNotEqualInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return SIMDConvertDetail::MakeU32(v0.u[0] != v1.u[0] ? s_SelectTrueMask32 : 0u, v0.u[1] != v1.u[1] ? s_SelectTrueMask32 : 0u, v0.u[2] != v1.u[2] ? s_SelectTrueMask32 : 0u, v0.u[3] != v1.u[3] ? s_SelectTrueMask32 : 0u);
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vmvnq_u32(vceqq_u32(vreinterpretq_u32_f32(v0), vreinterpretq_u32_f32(v1))));
#else
    const __m128i equal = _mm_cmpeq_epi32(_mm_castps_si128(v0), _mm_castps_si128(v1));
    return _mm_xor_ps(_mm_castsi128_ps(equal), s_SIMDNegOneMask);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleNotEqualInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
    return VectorDoubleXorInt(VectorDoubleEqualInt(v0, v1), VectorDoubleTrueInt());
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorGreater(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vcgtq_f32(v0, v1));
#elif defined(FOUNDATION_HAS_SCALAR)
    return VectorSetInt(VectorGetX(v0) > VectorGetX(v1) ? s_SelectTrueMask32 : 0u, VectorGetY(v0) > VectorGetY(v1) ? s_SelectTrueMask32 : 0u, VectorGetZ(v0) > VectorGetZ(v1) ? s_SelectTrueMask32 : 0u, VectorGetW(v0) > VectorGetW(v1) ? s_SelectTrueMask32 : 0u);
#else
    return _mm_cmpgt_ps(v0, v1);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleGreater(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromUIntPairs(vcgtq_f64(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), vcgtq_f64(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_cmp_pd(BitCast<__m256d>(v0), BitCast<__m256d>(v1), _CMP_GT_OQ));
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromPairs(_mm_cmpgt_pd(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), _mm_cmpgt_pd(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#else
    return BitCast<SIMDVectorDouble>(v0 > v1);
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorGreaterOrEqual(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSetInt(
        VectorGetX(v0) >= VectorGetX(v1) ? s_SelectTrueMask32 : 0u,
        VectorGetY(v0) >= VectorGetY(v1) ? s_SelectTrueMask32 : 0u,
        VectorGetZ(v0) >= VectorGetZ(v1) ? s_SelectTrueMask32 : 0u,
        VectorGetW(v0) >= VectorGetW(v1) ? s_SelectTrueMask32 : 0u
    );
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vcgeq_f32(v0, v1));
#else
    return _mm_cmpge_ps(v0, v1);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleGreaterOrEqual(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromUIntPairs(vcgeq_f64(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), vcgeq_f64(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_cmp_pd(BitCast<__m256d>(v0), BitCast<__m256d>(v1), _CMP_GE_OQ));
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromPairs(_mm_cmpge_pd(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), _mm_cmpge_pd(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#else
    return BitCast<SIMDVectorDouble>(v0 >= v1);
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorLess(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return SIMDConvertDetail::MakeU32(v0.f[0] < v1.f[0] ? s_SelectTrueMask32 : 0u, v0.f[1] < v1.f[1] ? s_SelectTrueMask32 : 0u, v0.f[2] < v1.f[2] ? s_SelectTrueMask32 : 0u, v0.f[3] < v1.f[3] ? s_SelectTrueMask32 : 0u);
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vcltq_f32(v0, v1));
#else
    return _mm_cmplt_ps(v0, v1);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleLess(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromUIntPairs(vcltq_f64(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), vcltq_f64(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_cmp_pd(BitCast<__m256d>(v0), BitCast<__m256d>(v1), _CMP_LT_OQ));
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromPairs(_mm_cmplt_pd(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), _mm_cmplt_pd(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#else
    return BitCast<SIMDVectorDouble>(v0 < v1);
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorLessOrEqual(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return SIMDConvertDetail::MakeU32(v0.f[0] <= v1.f[0] ? s_SelectTrueMask32 : 0u, v0.f[1] <= v1.f[1] ? s_SelectTrueMask32 : 0u, v0.f[2] <= v1.f[2] ? s_SelectTrueMask32 : 0u, v0.f[3] <= v1.f[3] ? s_SelectTrueMask32 : 0u);
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vcleq_f32(v0, v1));
#else
    return _mm_cmple_ps(v0, v1);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleLessOrEqual(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromUIntPairs(vcleq_f64(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), vcleq_f64(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_cmp_pd(BitCast<__m256d>(v0), BitCast<__m256d>(v1), _CMP_LE_OQ));
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromPairs(_mm_cmple_pd(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), _mm_cmple_pd(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#else
    return BitCast<SIMDVectorDouble>(v0 <= v1);
#endif
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorInBounds(SIMDVectorSingle value, SIMDVectorSingle bounds)noexcept{
    return VectorLessOrEqual(VectorAndInt(value, s_SIMDAbsMask), bounds);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleInBounds(SIMDVectorDouble value, SIMDVectorDouble bounds)noexcept{
    return VectorDoubleLessOrEqual(VectorDoubleAndInt(value, s_DoubleSIMDAbsMask), bounds);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorIsNaN(SIMDVectorSingle value)noexcept{
    return VectorNotEqual(value, value);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleIsNaN(SIMDVectorDouble value)noexcept{
    return VectorDoubleNotEqual(value, value);
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorIsInfinite(SIMDVectorSingle value)noexcept{
    return VectorEqualInt(VectorAndInt(value, s_SIMDAbsMask), s_SIMDInfinity);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleIsInfinite(SIMDVectorDouble value)noexcept{
    return VectorDoubleEqualInt(VectorDoubleAndInt(value, s_DoubleSIMDAbsMask), s_DoubleSIMDInfinity);
}

[[nodiscard]] FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL VectorIsFinite(SIMDVectorSingle value, u32 activeMask)noexcept{
    const SIMDVectorSingle invalid = VectorEqualInt(VectorAndInt(value, s_SIMDInfinity), s_SIMDInfinity);
    return (VectorMoveMask(invalid) & activeMask) == 0u;
}

[[nodiscard]] FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL VectorDoubleIsFinite(SIMDVectorDouble value, u32 activeMask)noexcept{
    const SIMDVectorDouble invalid = VectorDoubleEqualInt(VectorDoubleAndInt(value, s_DoubleSIMDInfinity), s_DoubleSIMDInfinity);
    return (VectorDoubleMoveMask(invalid) & activeMask) == 0u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorGreaterInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSetInt(
        VectorGetIntX(v0) > VectorGetIntX(v1) ? s_SelectTrueMask32 : 0u,
        VectorGetIntY(v0) > VectorGetIntY(v1) ? s_SelectTrueMask32 : 0u,
        VectorGetIntZ(v0) > VectorGetIntZ(v1) ? s_SelectTrueMask32 : 0u,
        VectorGetIntW(v0) > VectorGetIntW(v1) ? s_SelectTrueMask32 : 0u
    );
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vcgtq_s32(vreinterpretq_s32_f32(v0), vreinterpretq_s32_f32(v1)));
#else
    return _mm_castsi128_ps(_mm_cmpgt_epi32(_mm_castps_si128(v0), _mm_castps_si128(v1)));
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorLessInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
    return VectorGreaterInt(v1, v0);
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorGreaterOrEqualInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
    return VectorXorInt(VectorLessInt(v0, v1), s_SIMDNegOneMask);
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorLessOrEqualInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
    return VectorXorInt(VectorGreaterInt(v0, v1), s_SIMDNegOneMask);
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorGreaterUInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSetInt(v0.u[0] > v1.u[0] ? s_SelectTrueMask32 : 0u, v0.u[1] > v1.u[1] ? s_SelectTrueMask32 : 0u, v0.u[2] > v1.u[2] ? s_SelectTrueMask32 : 0u, v0.u[3] > v1.u[3] ? s_SelectTrueMask32 : 0u);
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vcgtq_u32(vreinterpretq_u32_f32(v0), vreinterpretq_u32_f32(v1)));
#else
    const __m128i signFlip = _mm_set1_epi32(static_cast<i32>(0x80000000u));
    return _mm_castsi128_ps(_mm_cmpgt_epi32(_mm_xor_si128(_mm_castps_si128(v0), signFlip), _mm_xor_si128(_mm_castps_si128(v1), signFlip)));
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorLessUInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
    return VectorGreaterUInt(v1, v0);
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorGreaterOrEqualUInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
    return VectorXorInt(VectorLessUInt(v0, v1), s_SIMDNegOneMask);
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorLessOrEqualUInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
    return VectorXorInt(VectorGreaterUInt(v0, v1), s_SIMDNegOneMask);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleGreaterInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromUIntPairs(
        vcgtq_s64(BitCast<int64x2_t>(SIMDVectorDoubleDetail::GetLow(v0)), BitCast<int64x2_t>(SIMDVectorDoubleDetail::GetLow(v1))),
        vcgtq_s64(BitCast<int64x2_t>(SIMDVectorDoubleDetail::GetHigh(v0)), BitCast<int64x2_t>(SIMDVectorDoubleDetail::GetHigh(v1)))
    );
#elif defined(FOUNDATION_HAS_AVX2)
    return BitCast<SIMDVectorDouble>(_mm256_cmpgt_epi64(BitCast<__m256i>(v0), BitCast<__m256i>(v1)));
#elif defined(FOUNDATION_HAS_SSE2) && defined(__SSE4_2__)
    return SIMDVectorDoubleDetail::FromUIntPairs(_mm_cmpgt_epi64(SIMDVectorDoubleDetail::GetLowBits(v0), SIMDVectorDoubleDetail::GetLowBits(v1)), _mm_cmpgt_epi64(SIMDVectorDoubleDetail::GetHighBits(v0), SIMDVectorDoubleDetail::GetHighBits(v1)));
#else
    using Int64Vec = i64 __attribute__((ext_vector_type(4)));
    return BitCast<SIMDVectorDouble>(BitCast<Int64Vec>(v0) > BitCast<Int64Vec>(v1));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleLessInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
    return VectorDoubleGreaterInt(v1, v0);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleGreaterOrEqualInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
    return VectorDoubleXorInt(VectorDoubleLessInt(v0, v1), VectorDoubleTrueInt());
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleLessOrEqualInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
    return VectorDoubleXorInt(VectorDoubleGreaterInt(v0, v1), VectorDoubleTrueInt());
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleGreaterUInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromUIntPairs(vcgtq_u64(SIMDVectorDoubleDetail::GetLowBits(v0), SIMDVectorDoubleDetail::GetLowBits(v1)), vcgtq_u64(SIMDVectorDoubleDetail::GetHighBits(v0), SIMDVectorDoubleDetail::GetHighBits(v1)));
#elif defined(FOUNDATION_HAS_AVX2)
    const __m256i signFlip = _mm256_set1_epi64x(static_cast<i64>(0x8000000000000000ULL));
    return BitCast<SIMDVectorDouble>(_mm256_cmpgt_epi64(_mm256_xor_si256(BitCast<__m256i>(v0), signFlip), _mm256_xor_si256(BitCast<__m256i>(v1), signFlip)));
#elif defined(FOUNDATION_HAS_SSE2) && defined(__SSE4_2__)
    const __m128i signFlip = _mm_set1_epi64x(static_cast<i64>(0x8000000000000000ULL));
    return SIMDVectorDoubleDetail::FromUIntPairs(
        _mm_cmpgt_epi64(_mm_xor_si128(SIMDVectorDoubleDetail::GetLowBits(v0), signFlip), _mm_xor_si128(SIMDVectorDoubleDetail::GetLowBits(v1), signFlip)),
        _mm_cmpgt_epi64(_mm_xor_si128(SIMDVectorDoubleDetail::GetHighBits(v0), signFlip), _mm_xor_si128(SIMDVectorDoubleDetail::GetHighBits(v1), signFlip))
    );
#else
    return BitCast<SIMDVectorDouble>(BitCast<SIMDVectorDoubleDetail::UIntVector>(v0) > BitCast<SIMDVectorDoubleDetail::UIntVector>(v1));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleLessUInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
    return VectorDoubleGreaterUInt(v1, v0);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleGreaterOrEqualUInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
    return VectorDoubleXorInt(VectorDoubleLessUInt(v0, v1), VectorDoubleTrueInt());
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleLessOrEqualUInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
    return VectorDoubleXorInt(VectorDoubleGreaterUInt(v0, v1), VectorDoubleTrueInt());
}

[[nodiscard]] FOUNDATION_INLINE Bool4 FOUNDATION_SIMD_CALL VectorMaskToBool4(const SIMDVectorSingle mask)noexcept{
    const u32 bits = VectorMoveMask(mask);
    return Bool4((bits & 1u) != 0u, (bits & 2u) != 0u, (bits & 4u) != 0u, (bits & 8u) != 0u);
}

[[nodiscard]] FOUNDATION_INLINE Bool3 FOUNDATION_SIMD_CALL VectorMaskToBool3(const SIMDVectorSingle mask)noexcept{
    const u32 bits = VectorMoveMask(mask);
    return Bool3((bits & 1u) != 0u, (bits & 2u) != 0u, (bits & 4u) != 0u);
}

[[nodiscard]] FOUNDATION_INLINE Bool2 FOUNDATION_SIMD_CALL VectorMaskToBool2(const SIMDVectorSingle mask)noexcept{
    const u32 bits = VectorMoveMask(mask);
    return Bool2((bits & 1u) != 0u, (bits & 2u) != 0u);
}

[[nodiscard]] FOUNDATION_INLINE Bool4 FOUNDATION_SIMD_CALL VectorDoubleMaskToBool4(const SIMDVectorDouble mask)noexcept{
    const u32 bits = VectorDoubleMoveMask(mask);
    return Bool4((bits & 1u) != 0u, (bits & 2u) != 0u, (bits & 4u) != 0u, (bits & 8u) != 0u);
}

[[nodiscard]] FOUNDATION_INLINE Bool3 FOUNDATION_SIMD_CALL VectorDoubleMaskToBool3(const SIMDVectorDouble mask)noexcept{
    const u32 bits = VectorDoubleMoveMask(mask);
    return Bool3((bits & 1u) != 0u, (bits & 2u) != 0u, (bits & 4u) != 0u);
}

[[nodiscard]] FOUNDATION_INLINE Bool2 FOUNDATION_SIMD_CALL VectorDoubleMaskToBool2(const SIMDVectorDouble mask)noexcept{
    const u32 bits = VectorDoubleMoveMask(mask);
    return Bool2((bits & 1u) != 0u, (bits & 2u) != 0u);
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Select(const b8 cond, const SIMDVectorSingle trueVal, const SIMDVectorSingle falseVal)noexcept{
    return cond ? trueVal : falseVal;
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL Select(const b8 cond, const SIMDVectorDouble trueVal, const SIMDVectorDouble falseVal)noexcept{
    return cond ? trueVal : falseVal;
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Select(const Bool2& cond, const SIMDVectorSingle trueVal, const SIMDVectorSingle falseVal)noexcept{
    const SIMDVectorSingle ctrl = VectorSetInt(cond.x ? s_SelectTrueMask32 : 0u, cond.y ? s_SelectTrueMask32 : 0u, 0u, 0u);
    return VectorSelect(falseVal, trueVal, ctrl);
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Select(const Bool3& cond, const SIMDVectorSingle trueVal, const SIMDVectorSingle falseVal)noexcept{
    const SIMDVectorSingle ctrl = VectorSetInt(cond.x ? s_SelectTrueMask32 : 0u, cond.y ? s_SelectTrueMask32 : 0u, cond.z ? s_SelectTrueMask32 : 0u, 0u);
    return VectorSelect(falseVal, trueVal, ctrl);
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Select(const Bool4& cond, const SIMDVectorSingle trueVal, const SIMDVectorSingle falseVal)noexcept{
    const SIMDVectorSingle ctrl = VectorSetInt(cond.x ? s_SelectTrueMask32 : 0u, cond.y ? s_SelectTrueMask32 : 0u, cond.z ? s_SelectTrueMask32 : 0u, cond.w ? s_SelectTrueMask32 : 0u);
    return VectorSelect(falseVal, trueVal, ctrl);
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL Select(const Bool2& cond, const SIMDVectorDouble trueVal, const SIMDVectorDouble falseVal)noexcept{
    const SIMDVectorDouble ctrl = VectorDoubleSetInt(cond.x ? ~u64(0u) : 0u, cond.y ? ~u64(0u) : 0u, 0u, 0u);
    return VectorDoubleSelect(falseVal, trueVal, ctrl);
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL Select(const Bool3& cond, const SIMDVectorDouble trueVal, const SIMDVectorDouble falseVal)noexcept{
    const SIMDVectorDouble ctrl = VectorDoubleSetInt(cond.x ? ~u64(0u) : 0u, cond.y ? ~u64(0u) : 0u, cond.z ? ~u64(0u) : 0u, 0u);
    return VectorDoubleSelect(falseVal, trueVal, ctrl);
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL Select(const Bool4& cond, const SIMDVectorDouble trueVal, const SIMDVectorDouble falseVal)noexcept{
    const SIMDVectorDouble ctrl = VectorDoubleSetInt(cond.x ? ~u64(0u) : 0u, cond.y ? ~u64(0u) : 0u, cond.z ? ~u64(0u) : 0u, cond.w ? ~u64(0u) : 0u);
    return VectorDoubleSelect(falseVal, trueVal, ctrl);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

