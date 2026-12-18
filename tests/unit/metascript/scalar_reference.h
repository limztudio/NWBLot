// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>

#include <global/simd/vector4.h>

#include <cmath>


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

template<typename T>
[[nodiscard]] FOUNDATION_NOINLINE T ScalarSqrtReference(const T a)noexcept{
#pragma STDC FENV_ACCESS ON
#if defined(FOUNDATION_HAS_SSE2)
    if constexpr(IsSame_V<T, f32>)
        return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(a)));
    else if constexpr(IsSame_V<T, f64>)
        return _mm_cvtsd_f64(_mm_sqrt_sd(_mm_setzero_pd(), _mm_set_sd(a)));
#endif
    using std::sqrt;
    return static_cast<T>(sqrt(a));
}

};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

