// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "vector_compare.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorNegate(SIMDVectorSingle value)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSet(-VectorGetX(value), -VectorGetY(value), -VectorGetZ(value), -VectorGetW(value));
#elif defined(FOUNDATION_HAS_NEON)
    return vnegq_f32(value);
#else
    return _mm_xor_ps(value, s_SIMDNegativeZero);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleNegate(SIMDVectorDouble value)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    const uint64x2_t sign = vdupq_n_u64(s_F64SignBitMask);
    return SIMDVectorDoubleDetail::FromUIntPairs(veorq_u64(SIMDVectorDoubleDetail::GetLowBits(value), sign), veorq_u64(SIMDVectorDoubleDetail::GetHighBits(value), sign));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_xor_pd(BitCast<__m256d>(value), _mm256_set1_pd(-0.0)));
#elif defined(FOUNDATION_HAS_SSE2)
    const __m128d sign = _mm_set1_pd(-0.0);
    return SIMDVectorDoubleDetail::FromPairs(_mm_xor_pd(SIMDVectorDoubleDetail::GetLow(value), sign), _mm_xor_pd(SIMDVectorDoubleDetail::GetHigh(value), sign));
#else
    return -value;
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorAdd(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#pragma STDC FENV_ACCESS ON
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSet(VectorGetX(v0) + VectorGetX(v1), VectorGetY(v0) + VectorGetY(v1), VectorGetZ(v0) + VectorGetZ(v1), VectorGetW(v0) + VectorGetW(v1));
#else
    return v0 + v1;
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleAdd(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#pragma STDC FENV_ACCESS ON
    return v0 + v1;
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorAddInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSetInt(VectorGetIntX(v0) + VectorGetIntX(v1), VectorGetIntY(v0) + VectorGetIntY(v1), VectorGetIntZ(v0) + VectorGetIntZ(v1), VectorGetIntW(v0) + VectorGetIntW(v1));
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vaddq_u32(vreinterpretq_u32_f32(v0), vreinterpretq_u32_f32(v1)));
#else
    return _mm_castsi128_ps(_mm_add_epi32(_mm_castps_si128(v0), _mm_castps_si128(v1)));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleAddInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromUIntPairs(vaddq_u64(SIMDVectorDoubleDetail::GetLowBits(v0), SIMDVectorDoubleDetail::GetLowBits(v1)), vaddq_u64(SIMDVectorDoubleDetail::GetHighBits(v0), SIMDVectorDoubleDetail::GetHighBits(v1)));
#elif defined(FOUNDATION_HAS_AVX2)
    return BitCast<SIMDVectorDouble>(_mm256_add_epi64(BitCast<__m256i>(v0), BitCast<__m256i>(v1)));
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromUIntPairs(_mm_add_epi64(SIMDVectorDoubleDetail::GetLowBits(v0), SIMDVectorDoubleDetail::GetLowBits(v1)), _mm_add_epi64(SIMDVectorDoubleDetail::GetHighBits(v0), SIMDVectorDoubleDetail::GetHighBits(v1)));
#else
    const SIMDVectorDoubleDetail::UIntVector v0Bits = BitCast<SIMDVectorDoubleDetail::UIntVector>(v0);
    const SIMDVectorDoubleDetail::UIntVector v1Bits = BitCast<SIMDVectorDoubleDetail::UIntVector>(v1);
    return BitCast<SIMDVectorDouble>(v0Bits + v1Bits);
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorSubtract(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#pragma STDC FENV_ACCESS ON
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSet(VectorGetX(v0) - VectorGetX(v1), VectorGetY(v0) - VectorGetY(v1), VectorGetZ(v0) - VectorGetZ(v1), VectorGetW(v0) - VectorGetW(v1));
#else
    return v0 - v1;
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleSubtract(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#pragma STDC FENV_ACCESS ON
    return v0 - v1;
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMultiply(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#pragma STDC FENV_ACCESS ON
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSet(VectorGetX(v0) * VectorGetX(v1), VectorGetY(v0) * VectorGetY(v1), VectorGetZ(v0) * VectorGetZ(v1), VectorGetW(v0) * VectorGetW(v1));
#else
    return v0 * v1;
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMultiply(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#pragma STDC FENV_ACCESS ON
    return v0 * v1;
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMultiplyInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSetInt(VectorGetIntX(v0) * VectorGetIntX(v1), VectorGetIntY(v0) * VectorGetIntY(v1), VectorGetIntZ(v0) * VectorGetIntZ(v1), VectorGetIntW(v0) * VectorGetIntW(v1));
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vmulq_u32(vreinterpretq_u32_f32(v0), vreinterpretq_u32_f32(v1)));
#elif defined(FOUNDATION_HAS_SSE4)
    return _mm_castsi128_ps(_mm_mullo_epi32(_mm_castps_si128(v0), _mm_castps_si128(v1)));
#else
    const __m128i a = _mm_castps_si128(v0);
    const __m128i b = _mm_castps_si128(v1);
    const __m128i even = _mm_mul_epu32(a, b);
    const __m128i odd = _mm_mul_epu32(_mm_srli_si128(a, 4), _mm_srli_si128(b, 4));
    return _mm_castsi128_ps(_mm_unpacklo_epi32(_mm_shuffle_epi32(even, _MM_SHUFFLE(0, 0, 2, 0)), _mm_shuffle_epi32(odd, _MM_SHUFFLE(0, 0, 2, 0))));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMultiplyInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
    const SIMDVectorDoubleDetail::UIntVector v0Bits = BitCast<SIMDVectorDoubleDetail::UIntVector>(v0);
    const SIMDVectorDoubleDetail::UIntVector v1Bits = BitCast<SIMDVectorDoubleDetail::UIntVector>(v1);
    return BitCast<SIMDVectorDouble>(v0Bits * v1Bits);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorMultiplyUInt32Wide(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    const uint32x4_t a = vreinterpretq_u32_f32(v0);
    const uint32x4_t b = vreinterpretq_u32_f32(v1);
    return SIMDVectorDoubleDetail::FromUIntPairs(vmull_u32(vget_low_u32(a), vget_low_u32(b)), vmull_u32(vget_high_u32(a), vget_high_u32(b)));
#elif defined(FOUNDATION_HAS_SSE2)
    const __m128i a = _mm_castps_si128(v0);
    const __m128i b = _mm_castps_si128(v1);
    const __m128i even = _mm_mul_epu32(a, b);
    const __m128i odd = _mm_mul_epu32(_mm_srli_si128(a, 4), _mm_srli_si128(b, 4));
    return SIMDVectorDoubleDetail::FromUIntPairs(_mm_unpacklo_epi64(even, odd), _mm_unpackhi_epi64(even, odd));
#else
    return VectorDoubleSetInt(
        static_cast<u64>(VectorGetIntX(v0)) * static_cast<u64>(VectorGetIntX(v1)),
        static_cast<u64>(VectorGetIntY(v0)) * static_cast<u64>(VectorGetIntY(v1)),
        static_cast<u64>(VectorGetIntZ(v0)) * static_cast<u64>(VectorGetIntZ(v1)),
        static_cast<u64>(VectorGetIntW(v0)) * static_cast<u64>(VectorGetIntW(v1))
    );
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorDivide(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#pragma STDC FENV_ACCESS ON
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSet(VectorGetX(v0) / VectorGetX(v1), VectorGetY(v0) / VectorGetY(v1), VectorGetZ(v0) / VectorGetZ(v1), VectorGetW(v0) / VectorGetW(v1));
#else
    return v0 / v1;
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleDivide(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#pragma STDC FENV_ACCESS ON
    return v0 / v1;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMultiplyAdd(SIMDVectorSingle v0, SIMDVectorSingle v1, SIMDVectorSingle v2)noexcept{
#if defined(FOUNDATION_HAS_FMA3)
    return _mm_fmadd_ps(v0, v1, v2);
#elif defined(FOUNDATION_HAS_NEON)
    return vmlaq_f32(v2, v0, v1);
#else
    return VectorAdd(VectorMultiply(v0, v1), v2);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMultiplyAdd(SIMDVectorDouble v0, SIMDVectorDouble v1, SIMDVectorDouble v2)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromPairs(
        vfmaq_f64(SIMDVectorDoubleDetail::GetLow(v2), SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)),
        vfmaq_f64(SIMDVectorDoubleDetail::GetHigh(v2), SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1))
    );
#elif defined(FOUNDATION_HAS_FMA3) && defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_fmadd_pd(BitCast<__m256d>(v0), BitCast<__m256d>(v1), BitCast<__m256d>(v2)));
#elif defined(FOUNDATION_HAS_FMA3) && defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromPairs(
        _mm_fmadd_pd(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1), SIMDVectorDoubleDetail::GetLow(v2)),
        _mm_fmadd_pd(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1), SIMDVectorDoubleDetail::GetHigh(v2))
    );
#elif defined(FOUNDATION_HAS_FMA3) || defined(FOUNDATION_HAS_NEON)
    return __builtin_elementwise_fma(v0, v1, v2);
#else
    return VectorDoubleAdd(VectorDoubleMultiply(v0, v1), v2);
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMultiplyAddExpression(SIMDVectorSingle v0, SIMDVectorSingle v1, SIMDVectorSingle v2)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSet(VectorGetX(v0) * VectorGetX(v1) + VectorGetX(v2), VectorGetY(v0) * VectorGetY(v1) + VectorGetY(v2), VectorGetZ(v0) * VectorGetZ(v1) + VectorGetZ(v2), VectorGetW(v0) * VectorGetW(v1) + VectorGetW(v2));
#else
    return v0 * v1 + v2;
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMultiplyAddExpression(SIMDVectorDouble v0, SIMDVectorDouble v1, SIMDVectorDouble v2)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromPairs(
        SIMDVectorDoubleDetail::GetLow(v0) * SIMDVectorDoubleDetail::GetLow(v1)
            + SIMDVectorDoubleDetail::GetLow(v2),
        SIMDVectorDoubleDetail::GetHigh(v0) * SIMDVectorDoubleDetail::GetHigh(v1)
            + SIMDVectorDoubleDetail::GetHigh(v2)
    );
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(BitCast<__m256d>(v0) * BitCast<__m256d>(v1) + BitCast<__m256d>(v2));
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromPairs(
        SIMDVectorDoubleDetail::GetLow(v0) * SIMDVectorDoubleDetail::GetLow(v1)
            + SIMDVectorDoubleDetail::GetLow(v2),
        SIMDVectorDoubleDetail::GetHigh(v0) * SIMDVectorDoubleDetail::GetHigh(v1)
            + SIMDVectorDoubleDetail::GetHigh(v2)
    );
#else
    return v0 * v1 + v2;
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMultiplySubtract(SIMDVectorSingle v0, SIMDVectorSingle v1, SIMDVectorSingle v2)noexcept{
#if defined(FOUNDATION_HAS_FMA3)
    return _mm_fmsub_ps(v0, v1, v2);
#elif defined(FOUNDATION_HAS_NEON64)
    return vfmaq_f32(vnegq_f32(v2), v0, v1);
#else
    return VectorSubtract(VectorMultiply(v0, v1), v2);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMultiplySubtract(SIMDVectorDouble v0, SIMDVectorDouble v1, SIMDVectorDouble v2)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromPairs(
        vfmaq_f64(vnegq_f64(SIMDVectorDoubleDetail::GetLow(v2)), SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)),
        vfmaq_f64(vnegq_f64(SIMDVectorDoubleDetail::GetHigh(v2)), SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1))
    );
#elif defined(FOUNDATION_HAS_FMA3) && defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_fmsub_pd(BitCast<__m256d>(v0), BitCast<__m256d>(v1), BitCast<__m256d>(v2)));
#elif defined(FOUNDATION_HAS_FMA3) && defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromPairs(
        _mm_fmsub_pd(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1), SIMDVectorDoubleDetail::GetLow(v2)),
        _mm_fmsub_pd(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1), SIMDVectorDoubleDetail::GetHigh(v2))
    );
#elif defined(FOUNDATION_HAS_FMA3) || defined(FOUNDATION_HAS_NEON)
    return __builtin_elementwise_fma(v0, v1, -v2);
#else
    return VectorDoubleSubtract(VectorDoubleMultiply(v0, v1), v2);
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorNegativeMultiplySubtract(SIMDVectorSingle v0, SIMDVectorSingle v1, SIMDVectorSingle v2)noexcept{
#if defined(FOUNDATION_HAS_FMA3)
    return _mm_fnmadd_ps(v0, v1, v2);
#elif defined(FOUNDATION_HAS_NEON)
    return vmlsq_f32(v2, v0, v1);
#else
    return VectorSubtract(v2, VectorMultiply(v0, v1));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleNegativeMultiplySubtract(SIMDVectorDouble v0, SIMDVectorDouble v1, SIMDVectorDouble v2)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromPairs(
        vfmsq_f64(SIMDVectorDoubleDetail::GetLow(v2), SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)),
        vfmsq_f64(SIMDVectorDoubleDetail::GetHigh(v2), SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1))
    );
#elif defined(FOUNDATION_HAS_FMA3) && defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_fnmadd_pd(BitCast<__m256d>(v0), BitCast<__m256d>(v1), BitCast<__m256d>(v2)));
#elif defined(FOUNDATION_HAS_FMA3) && defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromPairs(
        _mm_fnmadd_pd(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1), SIMDVectorDoubleDetail::GetLow(v2)),
        _mm_fnmadd_pd(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1), SIMDVectorDoubleDetail::GetHigh(v2))
    );
#elif defined(FOUNDATION_HAS_FMA3) || defined(FOUNDATION_HAS_NEON)
    return __builtin_elementwise_fma(-v0, v1, v2);
#else
    return VectorDoubleSubtract(v2, VectorDoubleMultiply(v0, v1));
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorNegativeMultiplySubtractExpression(SIMDVectorSingle v0, SIMDVectorSingle v1, SIMDVectorSingle v2)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSet(VectorGetX(v2) - VectorGetX(v0) * VectorGetX(v1), VectorGetY(v2) - VectorGetY(v0) * VectorGetY(v1), VectorGetZ(v2) - VectorGetZ(v0) * VectorGetZ(v1), VectorGetW(v2) - VectorGetW(v0) * VectorGetW(v1));
#else
    return v2 - v0 * v1;
#endif
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorScale(SIMDVectorSingle value, f32 scale)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return SIMDConvertDetail::MakeF32(value.f[0] * scale, value.f[1] * scale, value.f[2] * scale, value.f[3] * scale);
#elif defined(FOUNDATION_HAS_NEON)
    return vmulq_n_f32(value, scale);
#else
    return _mm_mul_ps(_mm_set1_ps(scale), value);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleScale(SIMDVectorDouble value, f64 scale)noexcept{
    return VectorDoubleMultiply(value, VectorDoubleReplicate(scale));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMin(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSet(
        VectorGetX(v0) < VectorGetX(v1) ? VectorGetX(v0) : VectorGetX(v1), VectorGetY(v0) < VectorGetY(v1) ? VectorGetY(v0) : VectorGetY(v1), VectorGetZ(v0) < VectorGetZ(v1) ? VectorGetZ(v0) : VectorGetZ(v1),
        VectorGetW(v0) < VectorGetW(v1) ? VectorGetW(v0) : VectorGetW(v1)
    );
#elif defined(FOUNDATION_HAS_NEON)
    return vbslq_f32(vcltq_f32(v0, v1), v0, v1);
#else
    return _mm_min_ps(v0, v1);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMin(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    const float64x2_t low0 = SIMDVectorDoubleDetail::GetLow(v0);
    const float64x2_t low1 = SIMDVectorDoubleDetail::GetLow(v1);
    const float64x2_t high0 = SIMDVectorDoubleDetail::GetHigh(v0);
    const float64x2_t high1 = SIMDVectorDoubleDetail::GetHigh(v1);
    return SIMDVectorDoubleDetail::FromPairs(vbslq_f64(vcltq_f64(low0, low1), low0, low1), vbslq_f64(vcltq_f64(high0, high1), high0, high1));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_min_pd(BitCast<__m256d>(v0), BitCast<__m256d>(v1)));
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromPairs(_mm_min_pd(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), _mm_min_pd(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#else
    return (v0 < v1) ? v0 : v1;
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMax(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorSet(
        VectorGetX(v0) > VectorGetX(v1) ? VectorGetX(v0) : VectorGetX(v1), VectorGetY(v0) > VectorGetY(v1) ? VectorGetY(v0) : VectorGetY(v1), VectorGetZ(v0) > VectorGetZ(v1) ? VectorGetZ(v0) : VectorGetZ(v1),
        VectorGetW(v0) > VectorGetW(v1) ? VectorGetW(v0) : VectorGetW(v1)
    );
#elif defined(FOUNDATION_HAS_NEON)
    return vbslq_f32(vcgtq_f32(v0, v1), v0, v1);
#else
    return _mm_max_ps(v0, v1);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMax(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    const float64x2_t low0 = SIMDVectorDoubleDetail::GetLow(v0);
    const float64x2_t low1 = SIMDVectorDoubleDetail::GetLow(v1);
    const float64x2_t high0 = SIMDVectorDoubleDetail::GetHigh(v0);
    const float64x2_t high1 = SIMDVectorDoubleDetail::GetHigh(v1);
    return SIMDVectorDoubleDetail::FromPairs(vbslq_f64(vcgtq_f64(low0, low1), low0, low1), vbslq_f64(vcgtq_f64(high0, high1), high0, high1));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_max_pd(BitCast<__m256d>(v0), BitCast<__m256d>(v1)));
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorDoubleDetail::FromPairs(_mm_max_pd(SIMDVectorDoubleDetail::GetLow(v0), SIMDVectorDoubleDetail::GetLow(v1)), _mm_max_pd(SIMDVectorDoubleDetail::GetHigh(v0), SIMDVectorDoubleDetail::GetHigh(v1)));
#else
    return (v0 > v1) ? v0 : v1;
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMinInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    const i32 a0 = static_cast<i32>(VectorGetIntX(v0)), a1 = static_cast<i32>(VectorGetIntY(v0)), a2 = static_cast<i32>(VectorGetIntZ(v0)), a3 = static_cast<i32>(VectorGetIntW(v0));
    const i32 b0 = static_cast<i32>(VectorGetIntX(v1)), b1 = static_cast<i32>(VectorGetIntY(v1)), b2 = static_cast<i32>(VectorGetIntZ(v1)), b3 = static_cast<i32>(VectorGetIntW(v1));
    return VectorSetInt(static_cast<u32>(a0 < b0 ? a0 : b0), static_cast<u32>(a1 < b1 ? a1 : b1), static_cast<u32>(a2 < b2 ? a2 : b2), static_cast<u32>(a3 < b3 ? a3 : b3));
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_s32(vminq_s32(vreinterpretq_s32_f32(v0), vreinterpretq_s32_f32(v1)));
#elif defined(FOUNDATION_HAS_SSE4)
    return _mm_castsi128_ps(_mm_min_epi32(_mm_castps_si128(v0), _mm_castps_si128(v1)));
#else
    const __m128 m = _mm_castsi128_ps(_mm_cmplt_epi32(_mm_castps_si128(v0), _mm_castps_si128(v1)));
    return _mm_or_ps(_mm_and_ps(m, v0), _mm_andnot_ps(m, v1));
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMaxInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    const i32 a0 = static_cast<i32>(VectorGetIntX(v0)), a1 = static_cast<i32>(VectorGetIntY(v0)), a2 = static_cast<i32>(VectorGetIntZ(v0)), a3 = static_cast<i32>(VectorGetIntW(v0));
    const i32 b0 = static_cast<i32>(VectorGetIntX(v1)), b1 = static_cast<i32>(VectorGetIntY(v1)), b2 = static_cast<i32>(VectorGetIntZ(v1)), b3 = static_cast<i32>(VectorGetIntW(v1));
    return VectorSetInt(static_cast<u32>(a0 > b0 ? a0 : b0), static_cast<u32>(a1 > b1 ? a1 : b1), static_cast<u32>(a2 > b2 ? a2 : b2), static_cast<u32>(a3 > b3 ? a3 : b3));
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_s32(vmaxq_s32(vreinterpretq_s32_f32(v0), vreinterpretq_s32_f32(v1)));
#elif defined(FOUNDATION_HAS_SSE4)
    return _mm_castsi128_ps(_mm_max_epi32(_mm_castps_si128(v0), _mm_castps_si128(v1)));
#else
    const __m128 m = _mm_castsi128_ps(_mm_cmpgt_epi32(_mm_castps_si128(v0), _mm_castps_si128(v1)));
    return _mm_or_ps(_mm_and_ps(m, v0), _mm_andnot_ps(m, v1));
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMinUInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    const u32 a0 = VectorGetIntX(v0), a1 = VectorGetIntY(v0), a2 = VectorGetIntZ(v0), a3 = VectorGetIntW(v0);
    const u32 b0 = VectorGetIntX(v1), b1 = VectorGetIntY(v1), b2 = VectorGetIntZ(v1), b3 = VectorGetIntW(v1);
    return VectorSetInt(a0 < b0 ? a0 : b0, a1 < b1 ? a1 : b1, a2 < b2 ? a2 : b2, a3 < b3 ? a3 : b3);
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vminq_u32(vreinterpretq_u32_f32(v0), vreinterpretq_u32_f32(v1)));
#elif defined(FOUNDATION_HAS_SSE4)
    return _mm_castsi128_ps(_mm_min_epu32(_mm_castps_si128(v0), _mm_castps_si128(v1)));
#else
    const __m128i sign = _mm_set1_epi32(static_cast<i32>(0x80000000u));
    const __m128 m = _mm_castsi128_ps(_mm_cmplt_epi32(_mm_xor_si128(_mm_castps_si128(v0), sign), _mm_xor_si128(_mm_castps_si128(v1), sign)));
    return _mm_or_ps(_mm_and_ps(m, v0), _mm_andnot_ps(m, v1));
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMaxUInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    const u32 a0 = VectorGetIntX(v0), a1 = VectorGetIntY(v0), a2 = VectorGetIntZ(v0), a3 = VectorGetIntW(v0);
    const u32 b0 = VectorGetIntX(v1), b1 = VectorGetIntY(v1), b2 = VectorGetIntZ(v1), b3 = VectorGetIntW(v1);
    return VectorSetInt(a0 > b0 ? a0 : b0, a1 > b1 ? a1 : b1, a2 > b2 ? a2 : b2, a3 > b3 ? a3 : b3);
#elif defined(FOUNDATION_HAS_NEON)
    return vreinterpretq_f32_u32(vmaxq_u32(vreinterpretq_u32_f32(v0), vreinterpretq_u32_f32(v1)));
#elif defined(FOUNDATION_HAS_SSE4)
    return _mm_castsi128_ps(_mm_max_epu32(_mm_castps_si128(v0), _mm_castps_si128(v1)));
#else
    const __m128i sign = _mm_set1_epi32(static_cast<i32>(0x80000000u));
    const __m128 m = _mm_castsi128_ps(_mm_cmpgt_epi32(_mm_xor_si128(_mm_castps_si128(v0), sign), _mm_xor_si128(_mm_castps_si128(v1), sign)));
    return _mm_or_ps(_mm_and_ps(m, v0), _mm_andnot_ps(m, v1));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMinInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    const int64x2_t l0 = vreinterpretq_s64_u64(SIMDVectorDoubleDetail::GetLowBits(v0)), l1 = vreinterpretq_s64_u64(SIMDVectorDoubleDetail::GetLowBits(v1));
    const int64x2_t h0 = vreinterpretq_s64_u64(SIMDVectorDoubleDetail::GetHighBits(v0)), h1 = vreinterpretq_s64_u64(SIMDVectorDoubleDetail::GetHighBits(v1));
    return SIMDVectorDoubleDetail::FromUIntPairs(vbslq_u64(vcltq_s64(l0, l1), vreinterpretq_u64_s64(l0), vreinterpretq_u64_s64(l1)), vbslq_u64(vcltq_s64(h0, h1), vreinterpretq_u64_s64(h0), vreinterpretq_u64_s64(h1)));
#elif defined(FOUNDATION_HAS_AVX2)
    const __m256i m = _mm256_cmpgt_epi64(BitCast<__m256i>(v1), BitCast<__m256i>(v0));
    return BitCast<SIMDVectorDouble>(_mm256_blendv_pd(BitCast<__m256d>(v1), BitCast<__m256d>(v0), BitCast<__m256d>(m)));
#else
    using IV = i64 __attribute__((ext_vector_type(4)));
    const IV a = BitCast<IV>(v0), b = BitCast<IV>(v1);
    return BitCast<SIMDVectorDouble>((a < b) ? a : b);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMaxInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    const int64x2_t l0 = vreinterpretq_s64_u64(SIMDVectorDoubleDetail::GetLowBits(v0)), l1 = vreinterpretq_s64_u64(SIMDVectorDoubleDetail::GetLowBits(v1));
    const int64x2_t h0 = vreinterpretq_s64_u64(SIMDVectorDoubleDetail::GetHighBits(v0)), h1 = vreinterpretq_s64_u64(SIMDVectorDoubleDetail::GetHighBits(v1));
    return SIMDVectorDoubleDetail::FromUIntPairs(vbslq_u64(vcgtq_s64(l0, l1), vreinterpretq_u64_s64(l0), vreinterpretq_u64_s64(l1)), vbslq_u64(vcgtq_s64(h0, h1), vreinterpretq_u64_s64(h0), vreinterpretq_u64_s64(h1)));
#elif defined(FOUNDATION_HAS_AVX2)
    const __m256i m = _mm256_cmpgt_epi64(BitCast<__m256i>(v0), BitCast<__m256i>(v1));
    return BitCast<SIMDVectorDouble>(_mm256_blendv_pd(BitCast<__m256d>(v1), BitCast<__m256d>(v0), BitCast<__m256d>(m)));
#else
    using IV = i64 __attribute__((ext_vector_type(4)));
    const IV a = BitCast<IV>(v0), b = BitCast<IV>(v1);
    return BitCast<SIMDVectorDouble>((a > b) ? a : b);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMinUInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    const uint64x2_t l0 = SIMDVectorDoubleDetail::GetLowBits(v0), l1 = SIMDVectorDoubleDetail::GetLowBits(v1);
    const uint64x2_t h0 = SIMDVectorDoubleDetail::GetHighBits(v0), h1 = SIMDVectorDoubleDetail::GetHighBits(v1);
    return SIMDVectorDoubleDetail::FromUIntPairs(vbslq_u64(vcltq_u64(l0, l1), l0, l1), vbslq_u64(vcltq_u64(h0, h1), h0, h1));
#elif defined(FOUNDATION_HAS_AVX2)
    const __m256i sign = _mm256_set1_epi64x(static_cast<i64>(0x8000000000000000ull));
    const __m256i m = _mm256_cmpgt_epi64(_mm256_xor_si256(BitCast<__m256i>(v1), sign), _mm256_xor_si256(BitCast<__m256i>(v0), sign));
    return BitCast<SIMDVectorDouble>(_mm256_blendv_pd(BitCast<__m256d>(v1), BitCast<__m256d>(v0), BitCast<__m256d>(m)));
#else
    using UV = u64 __attribute__((ext_vector_type(4)));
    const UV a = BitCast<UV>(v0), b = BitCast<UV>(v1);
    return BitCast<SIMDVectorDouble>((a < b) ? a : b);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMaxUInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    const uint64x2_t l0 = SIMDVectorDoubleDetail::GetLowBits(v0), l1 = SIMDVectorDoubleDetail::GetLowBits(v1);
    const uint64x2_t h0 = SIMDVectorDoubleDetail::GetHighBits(v0), h1 = SIMDVectorDoubleDetail::GetHighBits(v1);
    return SIMDVectorDoubleDetail::FromUIntPairs(vbslq_u64(vcgtq_u64(l0, l1), l0, l1), vbslq_u64(vcgtq_u64(h0, h1), h0, h1));
#elif defined(FOUNDATION_HAS_AVX2)
    const __m256i sign = _mm256_set1_epi64x(static_cast<i64>(0x8000000000000000ull));
    const __m256i m = _mm256_cmpgt_epi64(_mm256_xor_si256(BitCast<__m256i>(v0), sign), _mm256_xor_si256(BitCast<__m256i>(v1), sign));
    return BitCast<SIMDVectorDouble>(_mm256_blendv_pd(BitCast<__m256d>(v1), BitCast<__m256d>(v0), BitCast<__m256d>(m)));
#else
    using UV = u64 __attribute__((ext_vector_type(4)));
    const UV a = BitCast<UV>(v0), b = BitCast<UV>(v1);
    return BitCast<SIMDVectorDouble>((a > b) ? a : b);
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorClamp(SIMDVectorSingle value, SIMDVectorSingle minValue, SIMDVectorSingle maxValue)noexcept{
    FOUNDATION_ASSERT((VectorMoveMask(VectorLessOrEqual(minValue, maxValue)) & VectorComponentMask::s_XYZW) == VectorComponentMask::s_XYZW);
    return VectorMin(maxValue, VectorMax(minValue, value));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleClamp(SIMDVectorDouble value, SIMDVectorDouble minValue, SIMDVectorDouble maxValue)noexcept{
    FOUNDATION_ASSERT((VectorDoubleMoveMask(VectorDoubleLessOrEqual(minValue, maxValue)) & VectorDoubleComponentMask::s_DoubleXYZW) == VectorDoubleComponentMask::s_DoubleXYZW);
    return VectorDoubleMin(maxValue, VectorDoubleMax(minValue, value));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorSaturate(SIMDVectorSingle value)noexcept{
    return VectorMin(VectorSplatOne(), VectorMax(VectorZero(), value));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleSaturate(SIMDVectorDouble value)noexcept{
    return VectorDoubleMin(VectorDoubleSplatOne(), VectorDoubleMax(VectorDoubleZero(), value));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorAbs(SIMDVectorSingle value)noexcept{
    return VectorAndInt(value, s_SIMDAbsMask);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleAbs(SIMDVectorDouble value)noexcept{
    return VectorDoubleAndInt(value, s_DoubleSIMDAbsMask);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorSum(SIMDVectorSingle value)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorReplicate(VectorGetX(value) + VectorGetY(value) + VectorGetZ(value) + VectorGetW(value));
#elif defined(FOUNDATION_HAS_NEON)
#if defined(FOUNDATION_HAS_NEON64)
    SIMDVectorSingle temp = vpaddq_f32(value, value);
    return vpaddq_f32(temp, temp);
#else
    float32x2_t lo = vget_low_f32(value);
    float32x2_t hi = vget_high_f32(value);
    lo = vadd_f32(lo, hi);
    lo = vpadd_f32(lo, lo);
    return vcombine_f32(lo, lo);
#endif
#elif defined(FOUNDATION_HAS_SSE4)
    SIMDVectorSingle temp = _mm_hadd_ps(value, value);
    return _mm_hadd_ps(temp, temp);
#else
    const __m128 paired = _mm_add_ps(value, _mm_shuffle_ps(value, value, _MM_SHUFFLE(2, 3, 0, 1)));
    return _mm_add_ps(_mm_shuffle_ps(paired, paired, _MM_SHUFFLE(0, 0, 0, 0)), _mm_shuffle_ps(paired, paired, _MM_SHUFFLE(2, 2, 2, 2)));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleSum(SIMDVectorDouble value)noexcept{
#if defined(FOUNDATION_HAS_AVX2)
    return SIMDVectorDoubleDetail::Reduce4(value);
#else
    const SIMDVectorDouble xy = VectorDoubleAdd(VectorDoubleSplatX(value), VectorDoubleSplatY(value));
    const SIMDVectorDouble xyz = VectorDoubleAdd(xy, VectorDoubleSplatZ(value));
    return VectorDoubleAdd(xyz, VectorDoubleSplatW(value));
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMergeX(SIMDVectorSingle x, SIMDVectorSingle y, SIMDVectorSingle z, SIMDVectorSingle w)noexcept{
    const SIMDVectorSingle xy = VectorPermute<0, 4, 1, 5>(x, y);
    const SIMDVectorSingle zw = VectorPermute<0, 4, 1, 5>(z, w);
    return VectorPermute<0, 1, 4, 5>(xy, zw);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMergeX(SIMDVectorDouble x, SIMDVectorDouble y, SIMDVectorDouble z, SIMDVectorDouble w)noexcept{
    const SIMDVectorDouble xy = VectorDoublePermute<0, 4, 1, 5>(x, y);
    const SIMDVectorDouble zw = VectorDoublePermute<0, 4, 1, 5>(z, w);
    return VectorDoublePermute<0, 1, 4, 5>(xy, zw);
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Vector4MaxComponent(SIMDVectorSingle value)noexcept{
    SIMDVectorSingle result = VectorMax(value, VectorSwizzle<2, 3, 0, 1>(value));
    result = VectorMax(result, VectorSwizzle<1, 0, 3, 2>(result));
    return result;
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4MaxComponent(SIMDVectorDouble value)noexcept{
    SIMDVectorDouble result = VectorDoubleMax(value, VectorDoubleSwizzle<2, 3, 0, 1>(value));
    result = VectorDoubleMax(result, VectorDoubleSwizzle<1, 0, 3, 2>(result));
    return result;
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Vector3MaxComponent(SIMDVectorSingle value)noexcept{
    return Vector4MaxComponent(VectorSwizzle<0, 1, 2, 0>(value));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble3MaxComponent(SIMDVectorDouble value)noexcept{
    return VectorDouble4MaxComponent(VectorDoubleSwizzle<0, 1, 2, 0>(value));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorStep(SIMDVectorSingle edge, SIMDVectorSingle value)noexcept{
    return VectorSelect(VectorZero(), s_SIMDOne, VectorGreaterOrEqual(value, edge));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleStep(SIMDVectorDouble edge, SIMDVectorDouble value)noexcept{
    return VectorDoubleSelect(VectorDoubleZero(), s_DoubleSIMDOne, VectorDoubleGreaterOrEqual(value, edge));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorSmoothStep(SIMDVectorSingle edge0, SIMDVectorSingle edge1, SIMDVectorSingle value)noexcept{
    const SIMDVectorSingle t = VectorSaturate(VectorDivide(VectorSubtract(value, edge0), VectorSubtract(edge1, edge0)));
    return VectorMultiply(VectorMultiply(t, t), VectorSubtract(VectorReplicate(3.0f), VectorScale(t, 2.0f)));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleSmoothStep(SIMDVectorDouble edge0, SIMDVectorDouble edge1, SIMDVectorDouble value)noexcept{
    const SIMDVectorDouble t = VectorDoubleSaturate(VectorDoubleDivide(VectorDoubleSubtract(value, edge0), VectorDoubleSubtract(edge1, edge0)));
    return VectorDoubleMultiply(VectorDoubleMultiply(t, t), VectorDoubleSubtract(VectorDoubleReplicate(3.0), VectorDoubleScale(t, 2.0)));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorSign(SIMDVectorSingle value)noexcept{
    const SIMDVectorSingle zero = VectorZero();
    const SIMDVectorSingle positive = VectorSelect(zero, s_SIMDOne, VectorGreater(value, zero));
    return VectorSelect(positive, s_SIMDNegativeOne, VectorLess(value, zero));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleSign(SIMDVectorDouble value)noexcept{
    const SIMDVectorDouble zero = VectorDoubleZero();
    const SIMDVectorDouble positive = VectorDoubleSelect(zero, s_DoubleSIMDOne, VectorDoubleGreater(value, zero));
    return VectorDoubleSelect(positive, s_DoubleSIMDNegativeOne, VectorDoubleLess(value, zero));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorRadians(SIMDVectorSingle degrees)noexcept{
    return VectorScale(degrees, s_Pi / 180.0f);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleRadians(SIMDVectorDouble degrees)noexcept{
    return VectorDoubleScale(degrees, s_DoublePi / 180.0);
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorDegrees(SIMDVectorSingle radians)noexcept{
    return VectorScale(radians, 180.0f / s_Pi);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleDegrees(SIMDVectorDouble radians)noexcept{
    return VectorDoubleScale(radians, 180.0 / s_DoublePi);
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL AsFloat(const SIMDVectorSingle value)noexcept{ return value; }
[[nodiscard]] FOUNDATION_INLINE Float4 AsFloat(const UInt4& value)noexcept{ return BitCast<Float4>(value); }
[[nodiscard]] FOUNDATION_INLINE Float4 AsFloat(const Int4& value)noexcept{ return BitCast<Float4>(value); }
[[nodiscard]] FOUNDATION_INLINE Float4U AsFloat(const UInt4U& value)noexcept{ return BitCast<Float4U>(value); }
[[nodiscard]] FOUNDATION_INLINE Float4U AsFloat(const Int4U& value)noexcept{ return BitCast<Float4U>(value); }
[[nodiscard]] FOUNDATION_INLINE Float3U AsFloat(const UInt3U& value)noexcept{ return BitCast<Float3U>(value); }
[[nodiscard]] FOUNDATION_INLINE Float3U AsFloat(const Int3U& value)noexcept{ return BitCast<Float3U>(value); }
[[nodiscard]] FOUNDATION_INLINE Float2U AsFloat(const UInt2U& value)noexcept{ return BitCast<Float2U>(value); }
[[nodiscard]] FOUNDATION_INLINE Float2U AsFloat(const Int2U& value)noexcept{ return BitCast<Float2U>(value); }

[[nodiscard]] FOUNDATION_INLINE UInt4 AsUInt(const Float4& value)noexcept{ return BitCast<UInt4>(value); }
[[nodiscard]] FOUNDATION_INLINE UInt4 AsUInt(const Int4& value)noexcept{ return BitCast<UInt4>(value); }
[[nodiscard]] FOUNDATION_INLINE UInt4U AsUInt(const Float4U& value)noexcept{ return BitCast<UInt4U>(value); }
[[nodiscard]] FOUNDATION_INLINE UInt4U AsUInt(const Int4U& value)noexcept{ return BitCast<UInt4U>(value); }
[[nodiscard]] FOUNDATION_INLINE UInt3U AsUInt(const Float3U& value)noexcept{ return BitCast<UInt3U>(value); }
[[nodiscard]] FOUNDATION_INLINE UInt3U AsUInt(const Int3U& value)noexcept{ return BitCast<UInt3U>(value); }
[[nodiscard]] FOUNDATION_INLINE UInt2U AsUInt(const Float2U& value)noexcept{ return BitCast<UInt2U>(value); }
[[nodiscard]] FOUNDATION_INLINE UInt2U AsUInt(const Int2U& value)noexcept{ return BitCast<UInt2U>(value); }

[[nodiscard]] FOUNDATION_INLINE Int4 AsInt(const Float4& value)noexcept{ return BitCast<Int4>(value); }
[[nodiscard]] FOUNDATION_INLINE Int4 AsInt(const UInt4& value)noexcept{ return BitCast<Int4>(value); }
[[nodiscard]] FOUNDATION_INLINE Int4U AsInt(const Float4U& value)noexcept{ return BitCast<Int4U>(value); }
[[nodiscard]] FOUNDATION_INLINE Int4U AsInt(const UInt4U& value)noexcept{ return BitCast<Int4U>(value); }
[[nodiscard]] FOUNDATION_INLINE Int3U AsInt(const Float3U& value)noexcept{ return BitCast<Int3U>(value); }
[[nodiscard]] FOUNDATION_INLINE Int3U AsInt(const UInt3U& value)noexcept{ return BitCast<Int3U>(value); }
[[nodiscard]] FOUNDATION_INLINE Int2U AsInt(const Float2U& value)noexcept{ return BitCast<Int2U>(value); }
[[nodiscard]] FOUNDATION_INLINE Int2U AsInt(const UInt2U& value)noexcept{ return BitCast<Int2U>(value); }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

