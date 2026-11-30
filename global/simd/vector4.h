// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "vector3.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL Vector4Equal(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{ return SIMDVectorDetail::AllComparisonMask(VectorEqual(v0, v1)); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL VectorDouble4Equal(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{ return SIMDVectorDoubleDetail::AllComparisonMask<VectorDoubleComponentMask::s_DoubleXYZW>(VectorDoubleEqual(v0, v1)); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL Vector4EqualInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{ return SIMDVectorDetail::AllComparisonMask(VectorEqualInt(v0, v1)); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL VectorDouble4EqualInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{ return SIMDVectorDoubleDetail::AllComparisonMask<VectorDoubleComponentMask::s_DoubleXYZW>(VectorDoubleEqualInt(v0, v1)); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL Vector4NearEqual(SIMDVectorSingle v0, SIMDVectorSingle v1, SIMDVectorSingle epsilon)noexcept{ return SIMDVectorDetail::AllComparisonMask(VectorNearEqual(v0, v1, epsilon)); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL VectorDouble4NearEqual(SIMDVectorDouble v0, SIMDVectorDouble v1, SIMDVectorDouble epsilon)noexcept{
    return SIMDVectorDoubleDetail::AllComparisonMask<VectorDoubleComponentMask::s_DoubleXYZW>(VectorDoubleNearEqual(v0, v1, epsilon));
}

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL Vector4NotEqualInt(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{ return !Vector4EqualInt(v0, v1); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL VectorDouble4NotEqualInt(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{ return !VectorDouble4EqualInt(v0, v1); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL Vector4Greater(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{ return SIMDVectorDetail::AllComparisonMask(VectorGreater(v0, v1)); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL VectorDouble4Greater(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{ return SIMDVectorDoubleDetail::AllComparisonMask<VectorDoubleComponentMask::s_DoubleXYZW>(VectorDoubleGreater(v0, v1)); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL Vector4GreaterOrEqual(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{ return SIMDVectorDetail::AllComparisonMask(VectorGreaterOrEqual(v0, v1)); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL VectorDouble4GreaterOrEqual(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
    return SIMDVectorDoubleDetail::AllComparisonMask<VectorDoubleComponentMask::s_DoubleXYZW>(VectorDoubleGreaterOrEqual(v0, v1));
}

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL Vector4Less(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{ return Vector4Greater(v1, v0); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL VectorDouble4Less(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{ return VectorDouble4Greater(v1, v0); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL Vector4LessOrEqual(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{ return Vector4GreaterOrEqual(v1, v0); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL VectorDouble4LessOrEqual(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{ return VectorDouble4GreaterOrEqual(v1, v0); }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL Vector4IsNaN(SIMDVectorSingle value)noexcept{ return (VectorMoveMask(VectorIsNaN(value)) & VectorComponentMask::s_XYZW) != 0; }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL VectorDouble4IsNaN(SIMDVectorDouble value)noexcept{ return (VectorDoubleMoveMask(VectorDoubleIsNaN(value)) & VectorDoubleComponentMask::s_DoubleXYZW) != 0; }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL Vector4IsInfinite(SIMDVectorSingle value)noexcept{ return (VectorMoveMask(VectorIsInfinite(value)) & VectorComponentMask::s_XYZW) != 0; }

FOUNDATION_INLINE b8 FOUNDATION_SIMD_CALL VectorDouble4IsInfinite(SIMDVectorDouble value)noexcept{ return (VectorDoubleMoveMask(VectorDoubleIsInfinite(value)) & VectorDoubleComponentMask::s_DoubleXYZW) != 0; }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Vector4Dot(SIMDVectorSingle v0, SIMDVectorSingle v1)noexcept{
#if defined(FOUNDATION_HAS_SCALAR)
    return VectorReplicate(VectorGetX(v0) * VectorGetX(v1) + VectorGetY(v0) * VectorGetY(v1) + VectorGetZ(v0) * VectorGetZ(v1) + VectorGetW(v0) * VectorGetW(v1));
#elif defined(FOUNDATION_HAS_NEON)
    float32x4_t product = vmulq_f32(v0, v1);
    float32x2_t lo = vget_low_f32(product);
    float32x2_t hi = vget_high_f32(product);
    lo = vadd_f32(lo, hi);
    lo = vpadd_f32(lo, lo);
    return vcombine_f32(lo, lo);
#elif defined(FOUNDATION_HAS_SSE4)
    return _mm_dp_ps(v0, v1, s_SIMDSse4Dot4BroadcastMask);
#elif defined(FOUNDATION_HAS_SSE2)
    const SIMDVectorSingle product = _mm_mul_ps(v0, v1);
    SIMDVectorSingle result = _mm_add_ss(product, _mm_shuffle_ps(product, product, _MM_SHUFFLE(1, 1, 1, 1)));
    result = _mm_add_ss(result, _mm_shuffle_ps(product, product, _MM_SHUFFLE(2, 2, 2, 2)));
    result = _mm_add_ss(result, _mm_shuffle_ps(product, product, _MM_SHUFFLE(3, 3, 3, 3)));
    return _mm_shuffle_ps(result, result, _MM_SHUFFLE(0, 0, 0, 0));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4Dot(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
#if defined(FOUNDATION_HAS_AVX2)
    return SIMDVectorDoubleDetail::Reduce4(VectorDoubleMultiply(v0, v1));
#else
    const SIMDVectorDouble product = VectorDoubleMultiply(v0, v1);
    SIMDVectorDouble result = VectorDoubleAdd(VectorDoubleSplatX(product), VectorDoubleSplatY(product));
    result = VectorDoubleAdd(result, VectorDoubleSplatZ(product));
    result = VectorDoubleAdd(result, VectorDoubleSplatW(product));
    return result;
#endif
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Vector4LengthSq(SIMDVectorSingle value)noexcept{
#if defined(FOUNDATION_HAS_SSE4)
    return _mm_dp_ps(value, value, s_SIMDSse4Dot4BroadcastMask);
#else
    return Vector4Dot(value, value);
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4LengthSq(SIMDVectorDouble value)noexcept{
    return VectorDouble4Dot(value, value);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4ReciprocalLength(SIMDVectorDouble value)noexcept{
#if defined(FOUNDATION_HAS_SSE2) && !defined(FOUNDATION_HAS_AVX)
    return SIMDVectorDoubleDetail::ReciprocalSqrtReplicated(VectorDouble4LengthSq(value));
#else
    return VectorDoubleReciprocalSqrt(VectorDouble4LengthSq(value));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4ReciprocalLengthEst(SIMDVectorDouble value)noexcept{
#if defined(FOUNDATION_HAS_SSE2) && !defined(FOUNDATION_HAS_AVX)
    return SIMDVectorDoubleDetail::ReciprocalSqrtReplicated(VectorDouble4LengthSq(value));
#else
    return VectorDoubleReciprocalSqrtEst(VectorDouble4LengthSq(value));
#endif
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Vector4Length(SIMDVectorSingle value)noexcept{
#if defined(FOUNDATION_HAS_SSE4)
    return _mm_sqrt_ps(_mm_dp_ps(value, value, s_SIMDSse4Dot4BroadcastMask));
#else
    return VectorSqrt(Vector4LengthSq(value));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4Length(SIMDVectorDouble value)noexcept{
    return VectorDoubleSqrt(VectorDouble4LengthSq(value));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Vector4Normalize(SIMDVectorSingle value)noexcept{
#if defined(FOUNDATION_HAS_SSE4)
    SIMDVectorSingle lengthSq = _mm_dp_ps(value, value, s_SIMDSse4Dot4BroadcastMask);
    const SIMDVectorSingle length = _mm_sqrt_ps(lengthSq);
    const SIMDVectorSingle zeroMask = _mm_cmpneq_ps(_mm_setzero_ps(), length);
    lengthSq = _mm_cmpneq_ps(lengthSq, s_SIMDInfinity);
    SIMDVectorSingle result = _mm_div_ps(value, length);
    result = _mm_and_ps(result, zeroMask);
    return _mm_or_ps(_mm_andnot_ps(lengthSq, s_SIMDQNaN), _mm_and_ps(result, lengthSq));
#else
    const SIMDVectorSingle lengthSq = Vector4LengthSq(value);
    const SIMDVectorSingle length = VectorSqrt(lengthSq);
    SIMDVectorSingle result = VectorDivide(value, length);
    result = VectorAndInt(result, VectorNotEqual(length, VectorZero()));
    return VectorSelect(s_SIMDQNaN, result, VectorNotEqualInt(lengthSq, s_SIMDInfinity));
#endif
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4Normalize(SIMDVectorDouble value)noexcept{
    const SIMDVectorDouble lengthSq = VectorDouble4LengthSq(value);
    const SIMDVectorDouble length = VectorDoubleSqrt(lengthSq);
    SIMDVectorDouble result = VectorDoubleDivide(value, length);
    result = VectorDoubleAndInt(result, VectorDoubleNotEqual(length, VectorDoubleZero()));
    return VectorDoubleSelect(s_DoubleSIMDQNaN, result, VectorDoubleNotEqualInt(lengthSq, s_DoubleSIMDInfinity));
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Vector4NormalizeOr(SIMDVectorSingle value, SIMDVectorSingle fallback, const f32 minLengthSquared)noexcept{
    const SIMDVectorSingle lengthSquared = Vector4LengthSq(value);
    return SIMDVectorDetail::NormalizeOrV(value, fallback, lengthSquared, minLengthSquared, VectorTrueInt());
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4NormalizeOr(SIMDVectorDouble value, SIMDVectorDouble fallback, const f64 minLengthSquared)noexcept{
    const SIMDVectorDouble lengthSquared = VectorDouble4LengthSq(value);
    return SIMDVectorDoubleDetail::NormalizeOrV(value, fallback, lengthSquared, minLengthSquared, VectorDoubleTrueInt());
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4ClampLengthV(SIMDVectorDouble value, SIMDVectorDouble lengthMin, SIMDVectorDouble lengthMax)noexcept{
    FOUNDATION_ASSERT((VectorDoubleGetY(lengthMin) == VectorDoubleGetX(lengthMin)) && (VectorDoubleGetZ(lengthMin) == VectorDoubleGetX(lengthMin)) && (VectorDoubleGetW(lengthMin) == VectorDoubleGetX(lengthMin)));
    FOUNDATION_ASSERT((VectorDoubleGetY(lengthMax) == VectorDoubleGetX(lengthMax)) && (VectorDoubleGetZ(lengthMax) == VectorDoubleGetX(lengthMax)) && (VectorDoubleGetW(lengthMax) == VectorDoubleGetX(lengthMax)));
    FOUNDATION_ASSERT(VectorDouble4GreaterOrEqual(lengthMin, s_DoubleSIMDZero));
    FOUNDATION_ASSERT(VectorDouble4GreaterOrEqual(lengthMax, s_DoubleSIMDZero));
    FOUNDATION_ASSERT(VectorDouble4GreaterOrEqual(lengthMax, lengthMin));

    const SIMDVectorDouble lengthSq = VectorDouble4LengthSq(value);
    return SIMDVectorDoubleDetail::ClampLengthV(value, lengthSq, lengthMin, lengthMax);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4ClampLength(SIMDVectorDouble value, f64 lengthMin, f64 lengthMax)noexcept{
    return VectorDouble4ClampLengthV(value, VectorDoubleReplicate(lengthMin), VectorDoubleReplicate(lengthMax));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Vector4Reflect(SIMDVectorSingle incident, SIMDVectorSingle normal)noexcept{
    const SIMDVectorSingle d = Vector4Dot(incident, normal);
    return VectorSubtract(incident, VectorMultiply(VectorAdd(d, d), normal));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4Reflect(SIMDVectorDouble incident, SIMDVectorDouble normal)noexcept{
    const SIMDVectorDouble d = VectorDouble4Dot(incident, normal);
    return VectorDoubleSubtract(incident, VectorDoubleMultiply(VectorDoubleAdd(d, d), normal));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Vector4RefractV(SIMDVectorSingle incident, SIMDVectorSingle normal, SIMDVectorSingle refractionIndex)noexcept{
    return SIMDVectorDetail::RefractV(incident, normal, refractionIndex, Vector4Dot(incident, normal));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4RefractV(SIMDVectorDouble incident, SIMDVectorDouble normal, SIMDVectorDouble refractionIndex)noexcept{
    return SIMDVectorDoubleDetail::RefractV(incident, normal, refractionIndex, VectorDouble4Dot(incident, normal));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL Vector4Refract(SIMDVectorSingle incident, SIMDVectorSingle normal, f32 refractionIndex)noexcept{ return Vector4RefractV(incident, normal, VectorReplicate(refractionIndex)); }

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4Refract(SIMDVectorDouble incident, SIMDVectorDouble normal, f64 refractionIndex)noexcept{ return VectorDouble4RefractV(incident, normal, VectorDoubleReplicate(refractionIndex)); }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4AngleBetweenNormals(SIMDVectorDouble n0, SIMDVectorDouble n1)noexcept{
    return SIMDVectorDoubleDetail::ACosReplicated(VectorDoubleClamp(VectorDouble4Dot(n0, n1), s_DoubleSIMDNegativeOne, s_DoubleSIMDOne));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4AngleBetweenNormalsEst(SIMDVectorDouble n0, SIMDVectorDouble n1)noexcept{
    return SIMDVectorDoubleDetail::ACosReplicated(VectorDoubleClamp(VectorDouble4Dot(n0, n1), s_DoubleSIMDNegativeOne, s_DoubleSIMDOne));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL VectorDouble4AngleBetweenVectors(SIMDVectorDouble v0, SIMDVectorDouble v1)noexcept{
    const SIMDVectorDouble reciprocalLength0 = VectorDouble4ReciprocalLength(v0);
    const SIMDVectorDouble reciprocalLength1 = VectorDouble4ReciprocalLength(v1);
    SIMDVectorDouble cosAngle = VectorDoubleMultiply(VectorDouble4Dot(v0, v1), VectorDoubleMultiply(reciprocalLength0, reciprocalLength1));
    cosAngle = VectorDoubleClamp(cosAngle, s_DoubleSIMDNegativeOne, s_DoubleSIMDOne);
    return SIMDVectorDoubleDetail::ACosReplicated(cosAngle);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

