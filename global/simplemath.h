// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "bit.h"
#include "compile.h"
#include "simd/macro.h"
#include "type.h"

#include <algorithm>
#include <cmath>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline constexpr i64 DivideFloorI64(const i64 value, const i64 divisor)noexcept{
    const i64 quotient = value / divisor;
    return quotient - (value % divisor < 0 ? 1 : 0);
}

[[nodiscard]] inline constexpr i64 DivideCeilI64(const i64 value, const i64 divisor)noexcept{
    const i64 quotient = value / divisor;
    return quotient + (value % divisor > 0 ? 1 : 0);
}

[[nodiscard]] inline f32 RoundF64ToF32Bound(const f64 value, const b8 upper)noexcept{
    const f32 rounded = static_cast<f32>(value);
    if(upper){
        if(static_cast<f64>(rounded) >= value)
            return rounded;
    }
    else{
        if(static_cast<f64>(rounded) <= value)
            return rounded;
    }
    if(rounded == 0.0f){
        if(upper)
            return BitCast<f32>(1u);
        return BitCast<f32>(0x80000001u);
    }
    const u32 bits = BitCast<u32>(rounded);
    if(upper == (rounded > 0.0f))
        return BitCast<f32>(bits + 1u);
    return BitCast<f32>(bits - 1u);
}

template<typename T>
[[nodiscard]] constexpr const T& Min(const T& a, const T& b)noexcept(IsArithmetic_V<T>){ return (a < b) ? a : b; }

template<typename T, typename Compare>
[[nodiscard]] constexpr const T& Min(const T& a, const T& b, Compare comp)noexcept(noexcept(static_cast<b8>(comp(a, b))) && IsNothrowDestructible_V<Compare>){ return comp(a, b) ? a : b; }

template<typename T>
[[nodiscard]] constexpr T Min(InitializerList<T> list)noexcept(IsArithmetic_V<T>){ return *std::min_element(list.begin(), list.end()); }

template<typename T, typename Compare>
[[nodiscard]] constexpr T Min(InitializerList<T> list, Compare comp)noexcept(
    noexcept(Compare(comp))
    && IsNothrowMoveConstructible_V<Compare>
    && IsNothrowDestructible_V<Compare>
    && noexcept(T(*list.begin()))
    && noexcept(static_cast<b8>(comp(*list.begin(), *list.begin())))
){
    return *std::min_element(list.begin(), list.end(), comp);
}

template<typename T>
[[nodiscard]] constexpr const T& Max(const T& a, const T& b)noexcept(IsArithmetic_V<T>){ return (a > b) ? a : b; }

template<typename T, typename Compare>
[[nodiscard]] constexpr const T& Max(const T& a, const T& b, Compare comp)noexcept(noexcept(static_cast<b8>(comp(a, b))) && IsNothrowDestructible_V<Compare>){ return comp(a, b) ? b : a; }

template<typename T>
[[nodiscard]] constexpr T Max(InitializerList<T> list)noexcept(IsArithmetic_V<T>){ return *std::max_element(list.begin(), list.end()); }

template<typename T, typename Compare>
[[nodiscard]] constexpr T Max(InitializerList<T> list, Compare comp)noexcept(
    noexcept(Compare(comp))
    && IsNothrowMoveConstructible_V<Compare>
    && IsNothrowDestructible_V<Compare>
    && noexcept(T(*list.begin()))
    && noexcept(static_cast<b8>(comp(*list.begin(), *list.begin())))
){
    return *std::max_element(list.begin(), list.end(), comp);
}

template<typename T>
[[nodiscard]] constexpr FOUNDATION_INLINE T Abs(const T value)noexcept(IsArithmetic_V<T>){
    if constexpr(IsSame_V<T, f32>)
        return BitCast<f32>(BitCast<u32>(value) & 0x7FFFFFFFu);
    else if constexpr(IsSame_V<T, f64>)
        return BitCast<f64>(BitCast<u64>(value) & 0x7FFFFFFFFFFFFFFFull);
    else if constexpr(IsIntegral_V<T> && IsSigned_V<T>){
        using U = std::make_unsigned_t<T>;
        return value < 0 ? static_cast<T>(U(0) - static_cast<U>(value)) : value;
    }
    else
        return value < static_cast<T>(0) ? -value : value;
}

template<typename T>
[[nodiscard]] constexpr FOUNDATION_INLINE T Clamp(const T value, const T minValue, const T maxValue)noexcept(IsArithmetic_V<T>){
    if(!(value > minValue))
        return minValue;
    if(value > maxValue)
        return maxValue;
    return value;
}

template<typename T>
[[nodiscard]] constexpr FOUNDATION_INLINE T Saturate(const T value)noexcept(IsArithmetic_V<T>){
    if(value < static_cast<T>(0))
        return static_cast<T>(0);
    if(value > static_cast<T>(1))
        return static_cast<T>(1);
    return value;
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Floor(const T value)noexcept(IsArithmetic_V<T>){
    using std::floor;
    return static_cast<T>(floor(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Ceil(const T value)noexcept(IsArithmetic_V<T>){
    using std::ceil;
    return static_cast<T>(ceil(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Round(const T value)noexcept(IsArithmetic_V<T>){
    if constexpr(IsSame_V<T, f32>){
#if defined(FOUNDATION_HAS_SSE4)
        return _mm_cvtss_f32(_mm_round_ss(_mm_setzero_ps(), _mm_set_ss(value), _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC));
#elif defined(FOUNDATION_HAS_NEON64)
        return vrndns_f32(value);
#else
        const u32 bits = BitCast<u32>(value);
        const u32 magnitude = bits & 0x7FFFFFFFu;
        const u32 sign = bits & 0x80000000u;
        const u32 exponent = magnitude >> 23u;
        if(exponent == 0xFFu && (magnitude & 0x007FFFFFu) != 0u)
            return value + value;
        if(exponent >= 150u)
            return value;
        if(exponent < 127u)
            return BitCast<f32>(sign | (magnitude > 0x3F000000u ? 0x3F800000u : 0u));

        const u32 unit = u32{ 1u } << (150u - exponent);
        const u32 fraction = magnitude & (unit - 1u);
        u32 integer = magnitude & ~(unit - 1u);
        const u32 halfway = unit >> 1u;
        if(fraction > halfway || (fraction == halfway && (integer & unit) != 0u))
            integer += unit;
        return BitCast<f32>(sign | integer);
#endif
    }
    else if constexpr(IsSame_V<T, f64>){
#if defined(FOUNDATION_HAS_SSE4)
        return _mm_cvtsd_f64(_mm_round_sd(_mm_setzero_pd(), _mm_set_sd(value), _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC));
#elif defined(FOUNDATION_HAS_NEON64)
        return vget_lane_f64(vrndn_f64(vdup_n_f64(value)), 0);
#else
        const u64 bits = BitCast<u64>(value);
        const u64 magnitude = bits & 0x7FFFFFFFFFFFFFFFull;
        const u64 sign = bits & 0x8000000000000000ull;
        const u64 exponent = magnitude >> 52u;
        if(exponent == 0x7FFull && (magnitude & 0x000FFFFFFFFFFFFFull) != 0ull)
            return value + value;
        if(exponent >= 1075ull)
            return value;
        if(exponent < 1023ull)
            return BitCast<f64>(sign | (magnitude > 0x3FE0000000000000ull ? 0x3FF0000000000000ull : 0ull));

        const u64 unit = u64{ 1ull } << (1075ull - exponent);
        const u64 fraction = magnitude & (unit - 1ull);
        u64 integer = magnitude & ~(unit - 1ull);
        const u64 halfway = unit >> 1ull;
        if(fraction > halfway || (fraction == halfway && (integer & unit) != 0ull))
            integer += unit;
        return BitCast<f64>(sign | integer);
#endif
    }
    else{
        using std::nearbyint;
        return static_cast<T>(nearbyint(value));
    }
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Truncate(const T value)noexcept(IsArithmetic_V<T>){
    using std::trunc;
    return static_cast<T>(trunc(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T ModF(const T value, T& outInteger)noexcept(IsArithmetic_V<T>){
    using std::modf;
    return static_cast<T>(modf(value, &outInteger));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T FMod(const T numerator, const T denominator)noexcept(IsArithmetic_V<T>){
    using std::fmod;
    return static_cast<T>(fmod(numerator, denominator));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Remainder(const T numerator, const T denominator)noexcept(IsArithmetic_V<T>){
    using std::remainder;
    return static_cast<T>(remainder(numerator, denominator));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Sqrt(const T value)noexcept(IsArithmetic_V<T>){
    using std::sqrt;
    return static_cast<T>(sqrt(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Sin(const T value)noexcept(IsArithmetic_V<T>){
    using std::sin;
    return static_cast<T>(sin(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Cos(const T value)noexcept(IsArithmetic_V<T>){
    using std::cos;
    return static_cast<T>(cos(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Tan(const T value)noexcept(IsArithmetic_V<T>){
    using std::tan;
    return static_cast<T>(tan(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T ASin(const T value)noexcept(IsArithmetic_V<T>){
    using std::asin;
    return static_cast<T>(asin(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T ACos(const T value)noexcept(IsArithmetic_V<T>){
    using std::acos;
    return static_cast<T>(acos(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T ATan(const T value)noexcept(IsArithmetic_V<T>){
    using std::atan;
    return static_cast<T>(atan(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T ATan2(const T y, const T x)noexcept(IsArithmetic_V<T>){
    using std::atan2;
    return static_cast<T>(atan2(y, x));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Exp(const T value)noexcept(IsArithmetic_V<T>){
    using std::exp;
    return static_cast<T>(exp(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Exp2(const T value)noexcept(IsArithmetic_V<T>){
    using std::exp2;
    return static_cast<T>(exp2(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Log(const T value)noexcept(IsArithmetic_V<T>){
    using std::log;
    return static_cast<T>(log(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Log2(const T value)noexcept(IsArithmetic_V<T>){
    using std::log2;
    return static_cast<T>(log2(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T Pow(const T base, const T exponent)noexcept(IsArithmetic_V<T>){
    using std::pow;
    return static_cast<T>(pow(base, exponent));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE T TanH(const T value)noexcept(IsArithmetic_V<T>){
    using std::tanh;
    return static_cast<T>(tanh(value));
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE b8 IsFinite(const T value)noexcept(IsArithmetic_V<T>){
    using std::isfinite;
    return isfinite(value);
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE b8 IsNaN(const T value)noexcept(IsArithmetic_V<T>){
    using std::isnan;
    return isnan(value);
}

template<typename T>
[[nodiscard]] FOUNDATION_INLINE b8 SignBit(const T value)noexcept(IsArithmetic_V<T>){
    using std::signbit;
    return signbit(value);
}

template<typename T>
    requires IsFloatingPoint_V<T>
[[nodiscard]] FOUNDATION_INLINE T Rcp(const T value)noexcept{
    return static_cast<T>(1) / value;
}

template<typename T>
    requires IsFloatingPoint_V<T>
[[nodiscard]] FOUNDATION_INLINE T Frac(const T value)noexcept{
    return value - Floor(value);
}

template<typename T>
    requires IsArithmetic_V<T>
[[nodiscard]] constexpr FOUNDATION_INLINE T Step(const T edge, const T value)noexcept{
    return (value >= edge) ? static_cast<T>(1) : static_cast<T>(0);
}

template<typename T>
    requires IsFloatingPoint_V<T>
[[nodiscard]] FOUNDATION_INLINE T SmoothStep(const T edge0, const T edge1, const T value)noexcept{
    const T t = Saturate((value - edge0) / (edge1 - edge0));
    return t * t * (static_cast<T>(3) - static_cast<T>(2) * t);
}

template<typename T>
    requires IsArithmetic_V<T>
[[nodiscard]] constexpr FOUNDATION_INLINE T Sign(const T value)noexcept{
    return (value > static_cast<T>(0)) ? static_cast<T>(1) : ((value < static_cast<T>(0)) ? static_cast<T>(-1) : static_cast<T>(0));
}

template<typename T>
    requires IsFloatingPoint_V<T>
[[nodiscard]] FOUNDATION_INLINE T Fma(const T a, const T b, const T c)noexcept{
    using std::fma;
    return static_cast<T>(fma(a, b, c));
}

template<typename T>
    requires IsArithmetic_V<T>
[[nodiscard]] constexpr FOUNDATION_INLINE T Mad(const T a, const T b, const T c)noexcept{
    return (a * b) + c;
}

template<typename T>
    requires IsFloatingPoint_V<T>
[[nodiscard]] constexpr FOUNDATION_INLINE T Radians(const T degrees)noexcept{
    return degrees * static_cast<T>(0.01745329251994329576923690768489);
}

template<typename T>
    requires IsFloatingPoint_V<T>
[[nodiscard]] constexpr FOUNDATION_INLINE T Degrees(const T radians)noexcept{
    return radians * static_cast<T>(57.295779513082320876798154814105);
}

template<typename T, typename ExpT>
    requires (IsFloatingPoint_V<T> && IsIntegral_V<ExpT>)
[[nodiscard]] FOUNDATION_INLINE T LdExp(const T value, const ExpT exp)noexcept{
    using std::ldexp;
    return static_cast<T>(ldexp(value, static_cast<int>(exp)));
}

template<typename T>
    requires IsFloatingPoint_V<T>
[[nodiscard]] FOUNDATION_INLINE T LdExp(const T value, const T exp)noexcept{
    return value * Exp2(exp);
}

template<typename T>
    requires IsFloatingPoint_V<T>
FOUNDATION_INLINE void SinCos(const T value, T& outSin, T& outCos)noexcept{
    outSin = Sin(value);
    outCos = Cos(value);
}

template<typename T>
    requires IsArithmetic_V<T>
[[nodiscard]] FOUNDATION_INLINE b8 IsInf(const T value)noexcept{
    using std::isinf;
    return isinf(value);
}

template<typename T>
[[nodiscard]] constexpr FOUNDATION_INLINE T Select(const b8 condition, const T trueValue, const T falseValue)noexcept{
    return condition ? trueValue : falseValue;
}

template<typename T>
    requires IsFloatingPoint_V<T>
[[nodiscard]] constexpr FOUNDATION_INLINE T Reflect(const T incident, const T normal)noexcept{
    return incident - static_cast<T>(2) * (incident * normal) * normal;
}

template<typename T>
    requires IsFloatingPoint_V<T>
[[nodiscard]] FOUNDATION_INLINE T Refract(const T incident, const T normal, const T eta)noexcept{
    const T d = incident * normal;
    const T k = static_cast<T>(1) - eta * eta * (static_cast<T>(1) - d * d);
    return (k < static_cast<T>(0)) ? static_cast<T>(0) : (eta * incident - (eta * d + Sqrt(k)) * normal);
}

template<typename T>
    requires (IsArithmetic_V<T> && sizeof(T) == sizeof(u32))
[[nodiscard]] constexpr FOUNDATION_INLINE u32 AsUInt(const T value)noexcept{
    return BitCast<u32>(value);
}

template<typename T>
    requires (IsArithmetic_V<T> && sizeof(T) == sizeof(i32))
[[nodiscard]] constexpr FOUNDATION_INLINE i32 AsInt(const T value)noexcept{
    return BitCast<i32>(value);
}

template<typename T>
    requires (IsArithmetic_V<T> && sizeof(T) == sizeof(f32))
[[nodiscard]] constexpr FOUNDATION_INLINE f32 AsFloat(const T value)noexcept{
    return BitCast<f32>(value);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

