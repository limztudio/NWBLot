// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "type_vector_small.h"
#include "vector_construct.h"
#include "vector_access.h"
#include "vector_select.h"
#include "vector_compare.h"
#include "vector_arithmetic.h"
#include "vector_reciprocal.h"
#include "vector_rounding.h"
#include "vector_exp_log.h"
#include "vector_trig.h"
#include "vector_inverse_trig.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Float16MathDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] FOUNDATION_INLINE Float16 FOUNDATION_SIMD_CALL WrapRemainderFiniteOrRaw(const SIMDVectorSingle va, const SIMDVectorSingle vb, const SIMDVectorSingle raw)noexcept{
    const SIMDVectorSingle nonFiniteA = VectorOrInt(VectorIsNaN(va), VectorIsInfinite(va));
    const SIMDVectorSingle keepA = VectorAndCInt(VectorIsInfinite(vb), nonFiniteA);
    return Float16(VectorGetX(VectorSelect(raw, va, keepA)));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] FOUNDATION_INLINE Float16 Floor(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorFloor(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Ceil(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorCeiling(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Round(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorRound(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Truncate(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorTruncate(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 ModF(const Float16 v, Float16& outInteger)noexcept{
    SIMDVectorSingle integer;
    const SIMDVectorSingle fraction = VectorModF(VectorReplicate(static_cast<f32>(v)), integer);
    outInteger = Float16(VectorGetX(integer));
    return Float16(VectorGetX(fraction));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Frac(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorFrac(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 FMod(const Float16 a, const Float16 b)noexcept{
    const SIMDVectorSingle va = VectorReplicate(static_cast<f32>(a));
    const SIMDVectorSingle vb = VectorReplicate(static_cast<f32>(b));
    const SIMDVectorSingle raw = VectorNegativeMultiplySubtract(vb, VectorTruncate(VectorDivide(va, vb)), va);
    return Float16MathDetail::WrapRemainderFiniteOrRaw(va, vb, raw);
}

[[nodiscard]] FOUNDATION_INLINE Float16 Remainder(const Float16 a, const Float16 b)noexcept{
    const SIMDVectorSingle va = VectorReplicate(static_cast<f32>(a));
    const SIMDVectorSingle vb = VectorReplicate(static_cast<f32>(b));
    const SIMDVectorSingle raw = VectorNegativeMultiplySubtract(vb, VectorRound(VectorDivide(va, vb)), va);
    return Float16MathDetail::WrapRemainderFiniteOrRaw(va, vb, raw);
}

[[nodiscard]] FOUNDATION_INLINE Float16 Sqrt(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorSqrt(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Rcp(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorReciprocal(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Sin(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorSin(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Cos(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorCos(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Tan(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorTan(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 ASin(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorASin(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 ACos(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorACos(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 ATan(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorATan(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 ATan2(const Float16 y, const Float16 x)noexcept{
    return Float16(VectorGetX(VectorATan2(VectorReplicate(static_cast<f32>(y)), VectorReplicate(static_cast<f32>(x)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Exp(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorExp(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Exp2(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorExp2(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Log(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorLog(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Log2(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorLog2(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Pow(const Float16 a, const Float16 b)noexcept{
    return Float16(VectorGetX(VectorPow(VectorReplicate(static_cast<f32>(a)), VectorReplicate(static_cast<f32>(b)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 TanH(const Float16 v)noexcept{
    return Float16(VectorGetX(VectorTanH(VectorReplicate(static_cast<f32>(v)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 Fma(const Float16 a, const Float16 b, const Float16 c)noexcept{
    return Float16(VectorGetX(VectorMultiplyAdd(VectorReplicate(static_cast<f32>(a)), VectorReplicate(static_cast<f32>(b)), VectorReplicate(static_cast<f32>(c)))));
}

[[nodiscard]] FOUNDATION_INLINE Float16 LdExp(const Float16 v, const i32 exp)noexcept{
    return Float16(VectorGetX(VectorLdExp(VectorReplicate(static_cast<f32>(v)), VectorReplicate(static_cast<f32>(exp)))));
}

FOUNDATION_INLINE void FOUNDATION_SIMD_CALL VectorHalfSinCos(SIMDVectorSingle& outSin, SIMDVectorSingle& outCos, SIMDVectorSingle value)noexcept{
    SIMDVectorSingle sinVec;
    SIMDVectorSingle cosVec;
    VectorSinCos(sinVec, cosVec, value);
    outSin = Half4::FromFloatVec(sinVec).toFloatVec();
    outCos = Half4::FromFloatVec(cosVec).toFloatVec();
}

FOUNDATION_INLINE void SinCos(const Float16 v, Float16& outSin, Float16& outCos)noexcept{
    SIMDVectorSingle sinVec;
    SIMDVectorSingle cosVec;
    VectorSinCos(sinVec, cosVec, VectorReplicate(static_cast<f32>(v)));
    outSin = Float16(VectorGetX(sinVec));
    outCos = Float16(VectorGetX(cosVec));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

