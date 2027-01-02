// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "quaternion_arithmetic.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL QuaternionSlerpV(SIMDVectorSingle q0, SIMDVectorSingle q1, SIMDVectorSingle t)noexcept{
    FOUNDATION_ASSERT((VectorGetY(t) == VectorGetX(t)) && (VectorGetZ(t) == VectorGetX(t)) && (VectorGetW(t) == VectorGetX(t)));

    const SIMDVectorSingle oneMinusEpsilon = VectorReplicate(1.0f - SIMDQuaternionDetail::s_QuaternionInterpolationEpsilon);
    SIMDVectorSingle cosOmega = QuaternionDot(q0, q1);
    SIMDVectorSingle control = VectorLess(cosOmega, VectorZero());
    SIMDVectorSingle sign = VectorSelect(s_SIMDOne, s_SIMDNegativeOne, control);

    cosOmega = VectorMultiply(cosOmega, sign);
    control = VectorLess(cosOmega, oneMinusEpsilon);

    SIMDVectorSingle sinOmega = VectorNegativeMultiplySubtract(cosOmega, cosOmega, s_SIMDOne);
    sinOmega = VectorSqrt(VectorMax(sinOmega, VectorZero()));

    const SIMDVectorSingle omega = VectorATan2(sinOmega, cosOmega);
    const SIMDVectorSingle oneMinusT = VectorSubtract(s_SIMDOne, t);
    const SIMDVectorSingle v01 = VectorMergeX(oneMinusT, t, VectorZero(), VectorZero());

    SIMDVectorSingle s0 = VectorMultiply(v01, omega);
    s0 = VectorSin(s0);
    s0 = VectorMultiply(s0, VectorReciprocal(sinOmega));
    s0 = VectorSelect(v01, s0, control);

    SIMDVectorSingle s1 = VectorSplatY(s0);
    s0 = VectorSplatX(s0);
    s1 = VectorMultiply(s1, sign);

    const SIMDVectorSingle result = VectorMultiply(q0, s0);
    return VectorMultiplyAdd(q1, s1, result);
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL QuaternionSlerp(SIMDVectorSingle q0, SIMDVectorSingle q1, f32 t)noexcept{
    return QuaternionSlerpV(q0, q1, VectorReplicate(t));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL QuaternionNlerpV(SIMDVectorSingle q0, SIMDVectorSingle q1, SIMDVectorSingle t)noexcept{
    const SIMDVectorSingle cosOmega = QuaternionDot(q0, q1);
    const SIMDVectorSingle sign = VectorSelect(s_SIMDOne, s_SIMDNegativeOne, VectorLess(cosOmega, VectorZero()));
    const SIMDVectorSingle signedQ1 = VectorMultiply(q1, sign);
    return QuaternionNormalize(VectorLerpV(q0, signedQ1, t));
}

FOUNDATION_INLINE SIMDVectorSingle FOUNDATION_SIMD_CALL QuaternionNlerp(SIMDVectorSingle q0, SIMDVectorSingle q1, f32 t)noexcept{
    return QuaternionNlerpV(q0, q1, VectorReplicate(t));
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL QuaternionDoubleSlerpV(SIMDVectorDouble q0, SIMDVectorDouble q1, SIMDVectorDouble t)noexcept{
    FOUNDATION_ASSERT((VectorDoubleGetY(t) == VectorDoubleGetX(t)) && (VectorDoubleGetZ(t) == VectorDoubleGetX(t)) && (VectorDoubleGetW(t) == VectorDoubleGetX(t)));

    const SIMDVectorDouble oneMinusEpsilon = VectorDoubleReplicate(1.0 - SIMDQuaternionDoubleDetail::s_DoubleQuaternionInterpolationEpsilon);
    SIMDVectorDouble cosOmega = QuaternionDoubleDot(q0, q1);
    SIMDVectorDouble control = VectorDoubleLess(cosOmega, VectorDoubleZero());
    SIMDVectorDouble sign = VectorDoubleSelect(s_DoubleSIMDOne, s_DoubleSIMDNegativeOne, control);

    cosOmega = VectorDoubleMultiply(cosOmega, sign);
    control = VectorDoubleLess(cosOmega, oneMinusEpsilon);

    SIMDVectorDouble sinOmega = VectorDoubleNegativeMultiplySubtract(cosOmega, cosOmega, s_DoubleSIMDOne);
    sinOmega = VectorDoubleSqrt(sinOmega);

    const SIMDVectorDouble omega = SIMDVectorDoubleDetail::ATan2Replicated(sinOmega, cosOmega);
    SIMDVectorDouble signMask = VectorDoubleSplatSignMask();
    SIMDVectorDouble v01 = VectorDoubleShiftLeft(t, VectorDoubleZero(), 2);
    signMask = VectorDoubleShiftLeft(signMask, VectorDoubleZero(), 3);
    v01 = VectorDoubleXorInt(v01, signMask);
    v01 = VectorDoubleAdd(s_DoubleSIMDIdentityR0, v01);

    SIMDVectorDouble s0 = VectorDoubleMultiply(v01, omega);
    s0 = VectorDoubleSin(s0);
    s0 = VectorDoubleMultiply(s0, VectorDoubleReciprocal(sinOmega));
    s0 = VectorDoubleSelect(v01, s0, control);

    SIMDVectorDouble s1 = VectorDoubleSplatY(s0);
    s0 = VectorDoubleSplatX(s0);
    s1 = VectorDoubleMultiply(s1, sign);

    SIMDVectorDouble result = VectorDoubleMultiply(q0, s0);
    return VectorDoubleMultiplyAdd(q1, s1, result);
}

FOUNDATION_INLINE SIMDVectorDouble FOUNDATION_SIMD_CALL QuaternionDoubleSlerp(SIMDVectorDouble q0, SIMDVectorDouble q1, f64 t)noexcept{
    return QuaternionDoubleSlerpV(q0, q1, VectorDoubleReplicate(t));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

