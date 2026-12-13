// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>

#include <global/simd/vector4.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::Metascript{

[[nodiscard]] FOUNDATION_NOINLINE inline SIMDVectorSingle FOUNDATION_SIMD_CALL DotSingleReference(const SIMDVectorSingle a, const SIMDVectorSingle b)noexcept{
    return Vector4Dot(a, b);
}

[[nodiscard]] FOUNDATION_NOINLINE inline SIMDVectorDouble FOUNDATION_SIMD_CALL DotDoubleReference(const SIMDVectorDouble a, const SIMDVectorDouble b)noexcept{
    return VectorDouble4Dot(a, b);
}

template<typename T>
[[nodiscard]] FOUNDATION_NOINLINE T ScalarMultiplyReference(T a, T b)noexcept{
#pragma STDC FENV_ACCESS ON
    return a * b;
}

template<typename T>
[[nodiscard]] FOUNDATION_NOINLINE T ScalarNegateReference(T a)noexcept{
#pragma STDC FENV_ACCESS ON
    return -a;
}

template<typename T>
[[nodiscard]] FOUNDATION_NOINLINE T ScalarPostIncrementReference(T a)noexcept{
#pragma STDC FENV_ACCESS ON
    return a++;
}

template<typename T>
[[nodiscard]] FOUNDATION_NOINLINE T ScalarPreIncrementReference(T a)noexcept{
#pragma STDC FENV_ACCESS ON
    return ++a;
}

template<typename T>
[[nodiscard]] FOUNDATION_NOINLINE T ScalarPostDecrementReference(T a)noexcept{
#pragma STDC FENV_ACCESS ON
    return a--;
}

template<typename T>
[[nodiscard]] FOUNDATION_NOINLINE T ScalarPreDecrementReference(T a)noexcept{
#pragma STDC FENV_ACCESS ON
    return --a;
}

};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

