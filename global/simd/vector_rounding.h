// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "vector_arithmetic.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_HAS_SSE2) && !defined(FOUNDATION_HAS_SSE4)
namespace SIMDVectorArithmeticDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Rounding{
enum Enum : u8{
    Nearest,
    Truncate,
    Floor,
    Ceiling
};
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<Rounding::Enum Mode>
FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL RoundFixed(SIMDVectorSingle value)noexcept{
    const __m128i bits = _mm_castps_si128(value);
    const __m128i magnitude = _mm_and_si128(bits, _mm_set1_epi32(static_cast<i32>(s_F32AbsoluteBitMask)));
    const __m128i sign = _mm_and_si128(bits, _mm_set1_epi32(static_cast<i32>(s_F32SignBitMask)));
    const __m128i integral = _mm_cmpgt_epi32(magnitude, _mm_set1_epi32(static_cast<i32>(s_F32FractionLimitBits)));
    __m128i result{};
    if constexpr(Mode == Rounding::Floor || Mode == Rounding::Ceiling){
        const __m128 safe = _mm_andnot_ps(_mm_castsi128_ps(integral), value);
        __m128i integer = _mm_cvttps_epi32(safe);
        const __m128 truncated = _mm_cvtepi32_ps(integer);
        if constexpr(Mode == Rounding::Floor)
            integer = _mm_add_epi32(integer, _mm_castps_si128(_mm_cmpgt_ps(truncated, safe)));
        else
            integer = _mm_sub_epi32(integer, _mm_castps_si128(_mm_cmplt_ps(truncated, safe)));
        result = _mm_castps_si128(_mm_cvtepi32_ps(integer));
    }
    else{
        const __m128i isSmall = _mm_cmplt_epi32(magnitude, _mm_set1_epi32(static_cast<i32>(s_F32OneBits)));
        const __m128i exponent = _mm_srli_epi32(magnitude, static_cast<i32>(s_F32MantissaBitCount));
        const __m128i shift = _mm_sub_epi32(_mm_set1_epi32(static_cast<i32>(s_F32IntegerExponent)), exponent);
        const __m128i mask = SIMDVectorDetail::MultiSllEpi32(_mm_set1_epi32(-1), shift);
        result = _mm_andnot_si128(isSmall, _mm_and_si128(magnitude, mask));

        if constexpr(Mode == Rounding::Nearest){
            const __m128i unit = _mm_sub_epi32(_mm_setzero_si128(), mask);
            const __m128i fraction = _mm_andnot_si128(mask, magnitude);
            const __m128i half = _mm_srli_epi32(unit, 1);
            const __m128i odd = _mm_cmpgt_epi32(_mm_and_si128(result, unit), _mm_setzero_si128());
            const __m128i increment = _mm_or_si128(_mm_cmpgt_epi32(fraction, half), _mm_and_si128(_mm_cmpeq_epi32(fraction, half), odd));
            const __m128i smallResult = _mm_and_si128(_mm_cmpgt_epi32(magnitude, _mm_set1_epi32(static_cast<i32>(s_F32HalfBits))), _mm_set1_epi32(static_cast<i32>(s_F32OneBits)));
            result = _mm_add_epi32(result, _mm_and_si128(increment, unit));
            result = _mm_or_si128(_mm_and_si128(isSmall, smallResult), _mm_andnot_si128(isSmall, result));
        }
    }

    result = _mm_or_si128(_mm_and_si128(integral, magnitude), _mm_andnot_si128(integral, result));
    result = _mm_or_si128(result, sign);
    const __m128i isNaN = _mm_cmpgt_epi32(magnitude, _mm_set1_epi32(static_cast<i32>(s_F32InfinityBits)));
    const __m128 nan = _mm_and_ps(_mm_castsi128_ps(isNaN), value);
    const __m128 quietNaN = _mm_add_ps(nan, nan);
    return _mm_or_ps(_mm_and_ps(_mm_castsi128_ps(isNaN), quietNaN), _mm_andnot_ps(_mm_castsi128_ps(isNaN), _mm_castsi128_ps(result)));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorRound(SIMDVectorSingle value)noexcept{
#if defined(FOUNDATION_HAS_SSE4)
    return _mm_round_ps(value, _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC);
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorArithmeticDetail::RoundFixed<SIMDVectorArithmeticDetail::Rounding::Nearest>(value);
#elif defined(FOUNDATION_HAS_NEON)
#if defined(FOUNDATION_HAS_NEON64)
    return vrndnq_f32(value);
#else
    const uint32x4_t sign = vandq_u32(vreinterpretq_u32_f32(value), vreinterpretq_u32_f32(s_SIMDNegativeZero));
    const float32x4_t magic = vreinterpretq_f32_u32(vorrq_u32(vreinterpretq_u32_f32(s_SIMDNoFraction), sign));
    float32x4_t result = vaddq_f32(value, magic);
    result = vsubq_f32(result, magic);
    const uint32x4_t mask = vcleq_f32(vabsq_f32(value), s_SIMDNoFraction);
    return vbslq_f32(mask, result, value);
#endif
#else
    return SIMDConvertDetail::MakeF32(VectorScalarDetail::RoundToNearest(value.f[0]), VectorScalarDetail::RoundToNearest(value.f[1]), VectorScalarDetail::RoundToNearest(value.f[2]), VectorScalarDetail::RoundToNearest(value.f[3]));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleRound(SIMDVectorDouble value)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromPairs(vrndnq_f64(SIMDVectorDoubleDetail::GetLow(value)), vrndnq_f64(SIMDVectorDoubleDetail::GetHigh(value)));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_round_pd(BitCast<__m256d>(value), _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC));
#elif defined(FOUNDATION_HAS_SSE4)
    return SIMDVectorDoubleDetail::FromPairs(_mm_round_pd(SIMDVectorDoubleDetail::GetLow(value), _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC), _mm_round_pd(SIMDVectorDoubleDetail::GetHigh(value), _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC));
#else
    return VectorDoubleSet(VectorScalarDetail::RoundToNearest(value[0]), VectorScalarDetail::RoundToNearest(value[1]), VectorScalarDetail::RoundToNearest(value[2]), VectorScalarDetail::RoundToNearest(value[3]));
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorTruncate(SIMDVectorSingle value)noexcept{
#if defined(FOUNDATION_HAS_SSE4)
    return _mm_round_ps(value, _MM_FROUND_TO_ZERO | _MM_FROUND_NO_EXC);
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorArithmeticDetail::RoundFixed<SIMDVectorArithmeticDetail::Rounding::Truncate>(value);
#elif defined(FOUNDATION_HAS_NEON)
#if defined(FOUNDATION_HAS_NEON64)
    return vrndq_f32(value);
#else
    const uint32x4_t mask = vcltq_f32(vabsq_f32(value), s_SIMDNoFraction);
    const int32x4_t integer = vcvtq_s32_f32(value);
    const float32x4_t result = vcvtq_f32_s32(integer);
    return vbslq_f32(mask, result, value);
#endif
#else
    return SIMDConvertDetail::MakeU32(VectorScalarDetail::TruncateBits(value.f[0]), VectorScalarDetail::TruncateBits(value.f[1]), VectorScalarDetail::TruncateBits(value.f[2]), VectorScalarDetail::TruncateBits(value.f[3]));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleTruncate(SIMDVectorDouble value)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromPairs(vrndq_f64(SIMDVectorDoubleDetail::GetLow(value)), vrndq_f64(SIMDVectorDoubleDetail::GetHigh(value)));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_round_pd(BitCast<__m256d>(value), _MM_FROUND_TO_ZERO | _MM_FROUND_NO_EXC));
#elif defined(FOUNDATION_HAS_SSE4)
    return SIMDVectorDoubleDetail::FromPairs(_mm_round_pd(SIMDVectorDoubleDetail::GetLow(value), _MM_FROUND_TO_ZERO | _MM_FROUND_NO_EXC), _mm_round_pd(SIMDVectorDoubleDetail::GetHigh(value), _MM_FROUND_TO_ZERO | _MM_FROUND_NO_EXC));
#else
    return VectorDoubleSet(BitCast<f64>(VectorScalarDetail::TruncateBits(value[0])), BitCast<f64>(VectorScalarDetail::TruncateBits(value[1])), BitCast<f64>(VectorScalarDetail::TruncateBits(value[2])), BitCast<f64>(VectorScalarDetail::TruncateBits(value[3])));
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorFloor(SIMDVectorSingle value)noexcept{
#if defined(FOUNDATION_HAS_SSE4)
    return _mm_floor_ps(value);
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorArithmeticDetail::RoundFixed<SIMDVectorArithmeticDetail::Rounding::Floor>(value);
#elif defined(FOUNDATION_HAS_NEON)
#if defined(FOUNDATION_HAS_NEON64)
    return vrndmq_f32(value);
#else
    const uint32x4_t mask = vcltq_f32(vabsq_f32(value), s_SIMDNoFraction);
    const int32x4_t integer = vcvtq_s32_f32(value);
    float32x4_t result = vcvtq_f32_s32(integer);
    const uint32x4_t largerMask = vcgtq_f32(result, value);
    const float32x4_t larger = vcvtq_f32_s32(vreinterpretq_s32_u32(largerMask));
    result = vaddq_f32(result, larger);
    return vbslq_f32(mask, result, value);
#endif
#else
    return SIMDConvertDetail::MakeF32(Floor(value.f[0]), Floor(value.f[1]), Floor(value.f[2]), Floor(value.f[3]));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleFloor(SIMDVectorDouble value)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromPairs(vrndmq_f64(SIMDVectorDoubleDetail::GetLow(value)), vrndmq_f64(SIMDVectorDoubleDetail::GetHigh(value)));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_round_pd(BitCast<__m256d>(value), _MM_FROUND_TO_NEG_INF | _MM_FROUND_NO_EXC));
#elif defined(FOUNDATION_HAS_SSE4)
    return SIMDVectorDoubleDetail::FromPairs(_mm_round_pd(SIMDVectorDoubleDetail::GetLow(value), _MM_FROUND_TO_NEG_INF | _MM_FROUND_NO_EXC), _mm_round_pd(SIMDVectorDoubleDetail::GetHigh(value), _MM_FROUND_TO_NEG_INF | _MM_FROUND_NO_EXC));
#else
    return VectorDoubleSet(Floor(value[0]), Floor(value[1]), Floor(value[2]), Floor(value[3]));
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorCeiling(SIMDVectorSingle value)noexcept{
#if defined(FOUNDATION_HAS_SSE4)
    return _mm_ceil_ps(value);
#elif defined(FOUNDATION_HAS_SSE2)
    return SIMDVectorArithmeticDetail::RoundFixed<SIMDVectorArithmeticDetail::Rounding::Ceiling>(value);
#elif defined(FOUNDATION_HAS_NEON)
#if defined(FOUNDATION_HAS_NEON64)
    return vrndpq_f32(value);
#else
    const uint32x4_t mask = vcltq_f32(vabsq_f32(value), s_SIMDNoFraction);
    const int32x4_t integer = vcvtq_s32_f32(value);
    float32x4_t result = vcvtq_f32_s32(integer);
    const uint32x4_t smallerMask = vcltq_f32(result, value);
    const float32x4_t smaller = vcvtq_f32_s32(vreinterpretq_s32_u32(smallerMask));
    result = vsubq_f32(result, smaller);
    return vbslq_f32(mask, result, value);
#endif
#else
    return SIMDConvertDetail::MakeF32(Ceil(value.f[0]), Ceil(value.f[1]), Ceil(value.f[2]), Ceil(value.f[3]));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleCeiling(SIMDVectorDouble value)noexcept{
#if defined(FOUNDATION_HAS_NEON64)
    return SIMDVectorDoubleDetail::FromPairs(vrndpq_f64(SIMDVectorDoubleDetail::GetLow(value)), vrndpq_f64(SIMDVectorDoubleDetail::GetHigh(value)));
#elif defined(FOUNDATION_HAS_AVX)
    return BitCast<SIMDVectorDouble>(_mm256_round_pd(BitCast<__m256d>(value), _MM_FROUND_TO_POS_INF | _MM_FROUND_NO_EXC));
#elif defined(FOUNDATION_HAS_SSE4)
    return SIMDVectorDoubleDetail::FromPairs(_mm_round_pd(SIMDVectorDoubleDetail::GetLow(value), _MM_FROUND_TO_POS_INF | _MM_FROUND_NO_EXC), _mm_round_pd(SIMDVectorDoubleDetail::GetHigh(value), _MM_FROUND_TO_POS_INF | _MM_FROUND_NO_EXC));
#else
    return VectorDoubleSet(Ceil(value[0]), Ceil(value[1]), Ceil(value[2]), Ceil(value[3]));
#endif
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorFMod(SIMDVectorSingle numerator, SIMDVectorSingle denominator)noexcept{
    const Float4 a = BitCast<Float4>(numerator);
    const Float4 b = BitCast<Float4>(denominator);
    return VectorSet(FMod(a.x, b.x), FMod(a.y, b.y), FMod(a.z, b.z), FMod(a.w, b.w));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleFMod(SIMDVectorDouble a, SIMDVectorDouble b)noexcept{
    return VectorDoubleSet(FMod(a[0], b[0]), FMod(a[1], b[1]), FMod(a[2], b[2]), FMod(a[3], b[3]));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorRemainder(SIMDVectorSingle numerator, SIMDVectorSingle denominator)noexcept{
    const Float4 a = BitCast<Float4>(numerator);
    const Float4 b = BitCast<Float4>(denominator);
    return VectorSet(Remainder(a.x, b.x), Remainder(a.y, b.y), Remainder(a.z, b.z), Remainder(a.w, b.w));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleRemainder(SIMDVectorDouble a, SIMDVectorDouble b)noexcept{
    return VectorDoubleSet(Remainder(a[0], b[0]), Remainder(a[1], b[1]), Remainder(a[2], b[2]), Remainder(a[3], b[3]));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorModF(SIMDVectorSingle value, SIMDVectorSingle& outInteger)noexcept{
    outInteger = VectorTruncate(value);
    const SIMDVectorSingle integral = VectorEqual(value, outInteger);
    const SIMDVectorSingle fraction = VectorSubtract(VectorAndCInt(value, integral), VectorAndCInt(outInteger, integral));
    return VectorOrInt(fraction, VectorAndInt(value, s_SIMDNegativeZero));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleModF(SIMDVectorDouble value, SIMDVectorDouble& outInteger)noexcept{
    outInteger = VectorDoubleTruncate(value);
    const SIMDVectorDouble integral = VectorDoubleEqual(value, outInteger);
    const SIMDVectorDouble fraction = VectorDoubleSubtract(VectorDoubleAndCInt(value, integral), VectorDoubleAndCInt(outInteger, integral));
    return VectorDoubleOrInt(fraction, VectorDoubleAndInt(value, s_DoubleSIMDNegativeZero));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorMod(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
    const SIMDVectorSingle quotient = VectorFloor(VectorDivide(v0, v1));
    return VectorNegativeMultiplySubtract(v1, quotient, v0);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleMod(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
    const SIMDVectorDouble remainder = VectorDoubleFMod(v0, v1);
    const SIMDVectorDouble zero = VectorDoubleEqual(remainder, VectorDoubleZero());
    const SIMDVectorDouble wrap = VectorDoubleAndCInt(VectorDoubleNotEqualInt(VectorDoubleAndInt(VectorDoubleXorInt(remainder, v1), s_DoubleSIMDNegativeZero), VectorDoubleZero()), zero);
    const SIMDVectorDouble wrapped = VectorDoubleAdd(VectorDoubleAndInt(remainder, wrap), VectorDoubleAndInt(v1, wrap));
    return VectorDoubleSelect(VectorDoubleSelect(remainder, wrapped, wrap), VectorDoubleAndInt(v1, s_DoubleSIMDNegativeZero), zero);
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorModAngles(SIMDVectorSingle angles)noexcept{
    SIMDVectorSingle quotient = VectorMultiply(angles, s_SIMDReciprocalTwoPi);
    quotient = VectorRound(quotient);
    return VectorNegativeMultiplySubtract(s_SIMDTwoPi, quotient, angles);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleModAngles(SIMDVectorDouble angles)noexcept{
    return VectorDoubleSet(Remainder(angles[0], s_DoubleTwoPi), Remainder(angles[1], s_DoubleTwoPi), Remainder(angles[2], s_DoubleTwoPi), Remainder(angles[3], s_DoubleTwoPi));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL VectorFrac(SIMDVectorSingle value)noexcept{
    return VectorSubtract(value, VectorFloor(value));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDoubleFrac(SIMDVectorDouble value)noexcept{
    return VectorDoubleSubtract(value, VectorDoubleFloor(value));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

