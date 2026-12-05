// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <cmath>
#include <type_traits>

#include "../limit.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Float16Detail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_F32SignMask = 0x80000000u;
inline constexpr u32 s_F32AbsMask = 0x7FFFFFFFu;
inline constexpr u32 s_F32InfBits = 0x7F800000u;
inline constexpr u32 s_F32MantissaMask = 0x007FFFFFu;
inline constexpr u32 s_F32ImplicitBit = 0x00800000u;
inline constexpr u32 s_F32MantissaBits = 23u;
inline constexpr u32 s_F32ExponentBias = 127u;

inline constexpr u32 s_F32ToF16Overflow = 0x47800000u;
inline constexpr u32 s_F32ToF16Underflow = 0x33000000u;
inline constexpr u32 s_F32ToF16MinNormal = 0x38800000u;
inline constexpr u32 s_F32ToF16NormalExpAdj = 0xC8000000u;
inline constexpr u32 s_F32ToF16SubnormShift = 125u;
inline constexpr u32 s_F32ToF16SignShift = 16u;
inline constexpr u32 s_F32ToF16MantissaShift = 13u;

inline constexpr u16 s_F16SignMask = 0x8000u;
inline constexpr u16 s_F16ExpMask = 0x7C00u;
inline constexpr u32 s_F16ExpFieldMask = 0x1Fu;
inline constexpr u32 s_F16MantissaBits = 10u;
inline constexpr u16 s_F16MantissaMask = 0x03FFu;
inline constexpr u32 s_F16ImplicitBit = 0x0400u;
inline constexpr u16 s_F16QuietNaNBit = 0x0200u;
inline constexpr u32 s_F16RoundingBias = 0x0FFFu;
inline constexpr i32 s_F32ToF16BiasDelta = 112;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] constexpr FOUNDATION_INLINE u16 FloatToHalfBits(const f32 value)noexcept{
#if defined(FOUNDATION_HAS_F16C)
    if(!std::is_constant_evaluated()){
        const __m128 fv = _mm_set_ss(value);
        const __m128i hv = _mm_cvtps_ph(fv, 0);
        return static_cast<u16>(_mm_cvtsi128_si32(hv));
    }
#endif
    u32 bits = std::bit_cast<u32>(value);
    const u32 sign = (bits & s_F32SignMask) >> s_F32ToF16SignShift;
    bits &= s_F32AbsMask;

    u32 result = 0u;
    if(bits >= s_F32ToF16Overflow){
        result = static_cast<u32>(s_F16ExpMask) | ((bits > s_F32InfBits) ? (static_cast<u32>(s_F16QuietNaNBit) | ((bits >> s_F32ToF16MantissaShift) & static_cast<u32>(s_F16MantissaMask))) : 0u);
    }
    else if(bits <= s_F32ToF16Underflow){
        result = 0u;
    }
    else if(bits < s_F32ToF16MinNormal){
        const u32 shift = s_F32ToF16SubnormShift - (bits >> s_F32MantissaBits);
        bits = s_F32ImplicitBit | (bits & s_F32MantissaMask);
        result = bits >> (shift + 1u);
        const u32 sticky = (bits & ((1u << shift) - 1u)) != 0u ? 1u : 0u;
        result += (result | sticky) & ((bits >> shift) & 1u);
    }
    else{
        bits += s_F32ToF16NormalExpAdj;
        result = ((bits + s_F16RoundingBias + ((bits >> s_F32ToF16MantissaShift) & 1u)) >> s_F32ToF16MantissaShift) & 0x7FFFu;
    }

    return static_cast<u16>(result | sign);
}

[[nodiscard]] constexpr FOUNDATION_INLINE f32 HalfBitsToFloat(const u16 value)noexcept{
#if defined(FOUNDATION_HAS_F16C)
    if(!std::is_constant_evaluated()){
        const __m128i hv = _mm_cvtsi32_si128(static_cast<int>(value));
        const __m128 fv = _mm_cvtph_ps(hv);
        return _mm_cvtss_f32(fv);
    }
#endif
    u32 mantissa = static_cast<u32>(value & s_F16MantissaMask);
    i32 exponent = static_cast<i32>(value & s_F16ExpMask);
    if(exponent == static_cast<i32>(s_F16ExpMask)){
        exponent = static_cast<i32>(s_F16ExpFieldMask) + s_F32ToF16BiasDelta;
    }
    else if(exponent != 0){
        exponent = static_cast<i32>((value >> s_F16MantissaBits) & s_F16ExpFieldMask);
    }
    else if(mantissa != 0u){
        exponent = 1;
        do{
            --exponent;
            mantissa <<= 1u;
        }while((mantissa & s_F16ImplicitBit) == 0u);
        mantissa &= static_cast<u32>(s_F16MantissaMask);
    }
    else{
        exponent = -s_F32ToF16BiasDelta;
    }

    const u32 result = ((static_cast<u32>(value) & static_cast<u32>(s_F16SignMask)) << s_F32ToF16SignShift)
        | (static_cast<u32>(exponent + s_F32ToF16BiasDelta) << s_F32MantissaBits)
        | (mantissa << s_F32ToF16MantissaShift);
    return std::bit_cast<f32>(result);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct alignas(2) Float16{
    u16 bits = 0u;

    constexpr Float16()noexcept = default;
    constexpr Float16(const f32 value)noexcept
        : bits(Float16Detail::FloatToHalfBits(value))
    {}
    explicit constexpr Float16(const f64 value)noexcept
        : bits(Float16Detail::FloatToHalfBits(static_cast<f32>(value)))
    {}
    template<typename T>
        requires (IsIntegral_V<T> && !IsSame_V<T, b8>)
    explicit constexpr Float16(const T value)noexcept
        : bits(Float16Detail::FloatToHalfBits(static_cast<f32>(value)))
    {}

    [[nodiscard]] static constexpr Float16 FromBits(const u16 rawBits)noexcept{
        Float16 result;
        result.bits = rawBits;
        return result;
    }

    [[nodiscard]] constexpr u16 toBits()const noexcept{ return bits; }

    [[nodiscard]] constexpr operator f32()const noexcept{ return Float16Detail::HalfBitsToFloat(bits); }
    [[nodiscard]] explicit constexpr operator f64()const noexcept{ return static_cast<f64>(Float16Detail::HalfBitsToFloat(bits)); }
    template<typename T>
        requires (IsIntegral_V<T> && !IsSame_V<T, b8>)
    [[nodiscard]] explicit constexpr operator T()const noexcept{ return static_cast<T>(Float16Detail::HalfBitsToFloat(bits)); }
    [[nodiscard]] explicit constexpr operator b8()const noexcept{ return (bits & 0x7FFFu) != 0u; }

    [[nodiscard]] constexpr Float16 operator+()const noexcept{ return *this; }
    [[nodiscard]] constexpr Float16 operator-()const noexcept{ return FromBits(static_cast<u16>(bits ^ Float16Detail::s_F16SignMask)); }

    constexpr Float16& operator+=(const Float16 rhs)noexcept{ bits = FloatToBitsSum(*this, rhs); return *this; }
    constexpr Float16& operator-=(const Float16 rhs)noexcept{ *this = Float16(static_cast<f32>(*this) - static_cast<f32>(rhs)); return *this; }
    constexpr Float16& operator*=(const Float16 rhs)noexcept{ *this = Float16(static_cast<f32>(*this) * static_cast<f32>(rhs)); return *this; }
    constexpr Float16& operator/=(const Float16 rhs)noexcept{ *this = Float16(static_cast<f32>(*this) / static_cast<f32>(rhs)); return *this; }

private:
    [[nodiscard]] static constexpr u16 FloatToBitsSum(const Float16 lhs, const Float16 rhs)noexcept{
        return Float16Detail::FloatToHalfBits(static_cast<f32>(lhs) + static_cast<f32>(rhs));
    }
};

static_assert(sizeof(Float16) == 2u && alignof(Float16) == 2u);

[[nodiscard]] constexpr FOUNDATION_INLINE Float16 operator+(const Float16 a, const Float16 b)noexcept{ return Float16(static_cast<f32>(a) + static_cast<f32>(b)); }
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 operator-(const Float16 a, const Float16 b)noexcept{ return Float16(static_cast<f32>(a) - static_cast<f32>(b)); }
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 operator*(const Float16 a, const Float16 b)noexcept{ return Float16(static_cast<f32>(a) * static_cast<f32>(b)); }
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 operator/(const Float16 a, const Float16 b)noexcept{ return Float16(static_cast<f32>(a) / static_cast<f32>(b)); }

[[nodiscard]] constexpr FOUNDATION_INLINE f32 operator+(const Float16 a, const f32 b)noexcept{ return static_cast<f32>(a) + b; }
[[nodiscard]] constexpr FOUNDATION_INLINE f32 operator-(const Float16 a, const f32 b)noexcept{ return static_cast<f32>(a) - b; }
[[nodiscard]] constexpr FOUNDATION_INLINE f32 operator*(const Float16 a, const f32 b)noexcept{ return static_cast<f32>(a) * b; }
[[nodiscard]] constexpr FOUNDATION_INLINE f32 operator/(const Float16 a, const f32 b)noexcept{ return static_cast<f32>(a) / b; }
[[nodiscard]] constexpr FOUNDATION_INLINE f32 operator+(const f32 a, const Float16 b)noexcept{ return a + static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE f32 operator-(const f32 a, const Float16 b)noexcept{ return a - static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE f32 operator*(const f32 a, const Float16 b)noexcept{ return a * static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE f32 operator/(const f32 a, const Float16 b)noexcept{ return a / static_cast<f32>(b); }

[[nodiscard]] constexpr FOUNDATION_INLINE f64 operator+(const Float16 a, const f64 b)noexcept{ return static_cast<f64>(static_cast<f32>(a)) + b; }
[[nodiscard]] constexpr FOUNDATION_INLINE f64 operator-(const Float16 a, const f64 b)noexcept{ return static_cast<f64>(static_cast<f32>(a)) - b; }
[[nodiscard]] constexpr FOUNDATION_INLINE f64 operator*(const Float16 a, const f64 b)noexcept{ return static_cast<f64>(static_cast<f32>(a)) * b; }
[[nodiscard]] constexpr FOUNDATION_INLINE f64 operator/(const Float16 a, const f64 b)noexcept{ return static_cast<f64>(static_cast<f32>(a)) / b; }
[[nodiscard]] constexpr FOUNDATION_INLINE f64 operator+(const f64 a, const Float16 b)noexcept{ return a + static_cast<f64>(static_cast<f32>(b)); }
[[nodiscard]] constexpr FOUNDATION_INLINE f64 operator-(const f64 a, const Float16 b)noexcept{ return a - static_cast<f64>(static_cast<f32>(b)); }
[[nodiscard]] constexpr FOUNDATION_INLINE f64 operator*(const f64 a, const Float16 b)noexcept{ return a * static_cast<f64>(static_cast<f32>(b)); }
[[nodiscard]] constexpr FOUNDATION_INLINE f64 operator/(const f64 a, const Float16 b)noexcept{ return a / static_cast<f64>(static_cast<f32>(b)); }

[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator==(const Float16 a, const Float16 b)noexcept{ return static_cast<f32>(a) == static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator!=(const Float16 a, const Float16 b)noexcept{ return static_cast<f32>(a) != static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator<(const Float16 a, const Float16 b)noexcept{ return static_cast<f32>(a) < static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator<=(const Float16 a, const Float16 b)noexcept{ return static_cast<f32>(a) <= static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator>(const Float16 a, const Float16 b)noexcept{ return static_cast<f32>(a) > static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator>=(const Float16 a, const Float16 b)noexcept{ return static_cast<f32>(a) >= static_cast<f32>(b); }

[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator==(const Float16 a, const f32 b)noexcept{ return static_cast<f32>(a) == b; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator!=(const Float16 a, const f32 b)noexcept{ return static_cast<f32>(a) != b; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator<(const Float16 a, const f32 b)noexcept{ return static_cast<f32>(a) < b; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator<=(const Float16 a, const f32 b)noexcept{ return static_cast<f32>(a) <= b; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator>(const Float16 a, const f32 b)noexcept{ return static_cast<f32>(a) > b; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator>=(const Float16 a, const f32 b)noexcept{ return static_cast<f32>(a) >= b; }

[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator==(const f32 a, const Float16 b)noexcept{ return a == static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator!=(const f32 a, const Float16 b)noexcept{ return a != static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator<(const f32 a, const Float16 b)noexcept{ return a < static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator<=(const f32 a, const Float16 b)noexcept{ return a <= static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator>(const f32 a, const Float16 b)noexcept{ return a > static_cast<f32>(b); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator>=(const f32 a, const Float16 b)noexcept{ return a >= static_cast<f32>(b); }

[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator==(const Float16 a, const f64 b)noexcept{ return static_cast<f64>(static_cast<f32>(a)) == b; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator!=(const Float16 a, const f64 b)noexcept{ return static_cast<f64>(static_cast<f32>(a)) != b; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator<(const Float16 a, const f64 b)noexcept{ return static_cast<f64>(static_cast<f32>(a)) < b; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator<=(const Float16 a, const f64 b)noexcept{ return static_cast<f64>(static_cast<f32>(a)) <= b; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator>(const Float16 a, const f64 b)noexcept{ return static_cast<f64>(static_cast<f32>(a)) > b; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator>=(const Float16 a, const f64 b)noexcept{ return static_cast<f64>(static_cast<f32>(a)) >= b; }

[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator==(const f64 a, const Float16 b)noexcept{ return a == static_cast<f64>(static_cast<f32>(b)); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator!=(const f64 a, const Float16 b)noexcept{ return a != static_cast<f64>(static_cast<f32>(b)); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator<(const f64 a, const Float16 b)noexcept{ return a < static_cast<f64>(static_cast<f32>(b)); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator<=(const f64 a, const Float16 b)noexcept{ return a <= static_cast<f64>(static_cast<f32>(b)); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator>(const f64 a, const Float16 b)noexcept{ return a > static_cast<f64>(static_cast<f32>(b)); }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 operator>=(const f64 a, const Float16 b)noexcept{ return a >= static_cast<f64>(static_cast<f32>(b)); }

template<>
struct Limit<Float16>{
    static inline constexpr Float16 s_Min = Float16::FromBits(0xFBFFu);
    static inline constexpr Float16 s_Max = Float16::FromBits(0x7BFFu);
    static inline constexpr Float16 s_Infinity = Float16::FromBits(0x7C00u);
    static inline constexpr Float16 s_QuietNaN = Float16::FromBits(0x7E00u);
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Float16 math overloads (found via ADL and unqualified/qualified calls regardless of simplemath.h include order)


[[nodiscard]] constexpr FOUNDATION_INLINE b8 IsFinite(const Float16 value)noexcept{
    return (value.bits & Float16Detail::s_F16ExpMask) != Float16Detail::s_F16ExpMask;
}
[[nodiscard]] constexpr FOUNDATION_INLINE b8 IsNaN(const Float16 value)noexcept{
    return (value.bits & Float16Detail::s_F16ExpMask) == Float16Detail::s_F16ExpMask && (value.bits & Float16Detail::s_F16MantissaMask) != 0u;
}
[[nodiscard]] constexpr FOUNDATION_INLINE b8 IsInf(const Float16 value)noexcept{
    return (value.bits & 0x7FFFu) == Float16Detail::s_F16ExpMask;
}
[[nodiscard]] constexpr FOUNDATION_INLINE b8 SignBit(const Float16 value)noexcept{
    return (value.bits & Float16Detail::s_F16SignMask) != 0u;
}
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 Abs(const Float16 value)noexcept{
    return Float16::FromBits(static_cast<u16>(value.bits & 0x7FFFu));
}
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 Min(const Float16 a, const Float16 b)noexcept{ return (a < b) ? a : b; }
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 Max(const Float16 a, const Float16 b)noexcept{ return (a > b) ? a : b; }
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 Clamp(const Float16 v, const Float16 lo, const Float16 hi)noexcept{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 Saturate(const Float16 v)noexcept{
    return Clamp(v, Float16(0.0f), Float16(1.0f));
}
[[nodiscard]] FOUNDATION_INLINE Float16 Floor(const Float16 v)noexcept{ return Float16(std::floor(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Ceil(const Float16 v)noexcept{ return Float16(std::ceil(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Round(const Float16 v)noexcept{ return Float16(std::round(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Truncate(const Float16 v)noexcept{ return Float16(std::trunc(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Frac(const Float16 v)noexcept{ const f32 f = static_cast<f32>(v); return Float16(f - std::floor(f)); }
[[nodiscard]] FOUNDATION_INLINE Float16 FMod(const Float16 a, const Float16 b)noexcept{ return Float16(std::fmod(static_cast<f32>(a), static_cast<f32>(b))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Remainder(const Float16 a, const Float16 b)noexcept{ return Float16(std::remainder(static_cast<f32>(a), static_cast<f32>(b))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Sqrt(const Float16 v)noexcept{ return Float16(std::sqrt(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Rcp(const Float16 v)noexcept{ return Float16(1.0f / static_cast<f32>(v)); }
[[nodiscard]] FOUNDATION_INLINE Float16 Sin(const Float16 v)noexcept{ return Float16(std::sin(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Cos(const Float16 v)noexcept{ return Float16(std::cos(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Tan(const Float16 v)noexcept{ return Float16(std::tan(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 ASin(const Float16 v)noexcept{ return Float16(std::asin(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 ACos(const Float16 v)noexcept{ return Float16(std::acos(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 ATan(const Float16 v)noexcept{ return Float16(std::atan(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 ATan2(const Float16 y, const Float16 x)noexcept{ return Float16(std::atan2(static_cast<f32>(y), static_cast<f32>(x))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Exp(const Float16 v)noexcept{ return Float16(std::exp(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Exp2(const Float16 v)noexcept{ return Float16(std::exp2(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Log(const Float16 v)noexcept{ return Float16(std::log(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Log2(const Float16 v)noexcept{ return Float16(std::log2(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Pow(const Float16 a, const Float16 b)noexcept{ return Float16(std::pow(static_cast<f32>(a), static_cast<f32>(b))); }
[[nodiscard]] FOUNDATION_INLINE Float16 TanH(const Float16 v)noexcept{ return Float16(std::tanh(static_cast<f32>(v))); }
[[nodiscard]] FOUNDATION_INLINE Float16 Fma(const Float16 a, const Float16 b, const Float16 c)noexcept{ return Float16(std::fma(static_cast<f32>(a), static_cast<f32>(b), static_cast<f32>(c))); }
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 Mad(const Float16 a, const Float16 b, const Float16 c)noexcept{ return Float16(static_cast<f32>(a) * static_cast<f32>(b) + static_cast<f32>(c)); }
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 Step(const Float16 edge, const Float16 v)noexcept{ return (v >= edge) ? Float16(1.0f) : Float16(0.0f); }
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 Sign(const Float16 v)noexcept{ const f32 f = static_cast<f32>(v); return (f > 0.0f) ? Float16(1.0f) : ((f < 0.0f) ? Float16(-1.0f) : Float16(0.0f)); }
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 SmoothStep(const Float16 edge0, const Float16 edge1, const Float16 v)noexcept{
    const f32 d = static_cast<f32>(edge1) - static_cast<f32>(edge0);
    f32 t = d != 0.0f ? (static_cast<f32>(v) - static_cast<f32>(edge0)) / d : 0.0f;
    t = (t < 0.0f) ? 0.0f : ((t > 1.0f) ? 1.0f : t);
    return Float16(t * t * (3.0f - 2.0f * t));
}
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 Radians(const Float16 deg)noexcept{ return Float16(static_cast<f32>(deg) * 0.017453292519943295769f); }
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 Degrees(const Float16 rad)noexcept{ return Float16(static_cast<f32>(rad) * 57.2957795130823208768f); }
[[nodiscard]] FOUNDATION_INLINE Float16 LdExp(const Float16 v, const i32 exp)noexcept{ return Float16(std::ldexp(static_cast<f32>(v), static_cast<int>(exp))); }
FOUNDATION_INLINE void SinCos(const Float16 v, Float16& outSin, Float16& outCos)noexcept{
    const f32 f = static_cast<f32>(v);
    outSin = Float16(std::sin(f));
    outCos = Float16(std::cos(f));
}
[[nodiscard]] constexpr FOUNDATION_INLINE Float16 Select(const b8 cond, const Float16 trueValue, const Float16 falseValue)noexcept{
    return cond ? trueValue : falseValue;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Half2, Half3, Half4 (SIMD/F16C-backed 16-bit floating-point storage vectors)


struct Half2{
    union{
        struct{
            Float16 x;
            Float16 y;
        };
        struct{
            Float16 r;
            Float16 g;
        };
        Float16 raw[2];
    };

    constexpr Half2()noexcept
        : x(), y()
    {}
    explicit constexpr Half2(const Float16 splat)noexcept
        : x(splat), y(splat)
    {}
    constexpr Half2(const Float16 xValue, const Float16 yValue)noexcept
        : x(xValue), y(yValue)
    {}
    explicit constexpr Half2(const Float16 (&values)[2])noexcept
        : x(values[0]), y(values[1])
    {}
    explicit FOUNDATION_INLINE Half2(const SIMDVectorSingle v)noexcept
        : Half2(FromFloatVec(v))
    {}

    [[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle toFloatVec()const noexcept{
#if defined(FOUNDATION_HAS_F16C)
        u32 packed = 0u;
        __builtin_memcpy(&packed, raw, sizeof(packed));
        return _mm_cvtph_ps(_mm_cvtsi32_si128(static_cast<int>(packed)));
#else
        return BitCast<SIMDVectorSingle>(Float4U(static_cast<f32>(x), static_cast<f32>(y), 0.0f, 0.0f));
#endif
    }

    [[nodiscard]] static FOUNDATION_INLINE Half2 FromFloatVec(const SIMDVectorSingle v)noexcept{
        Half2 out;
#if defined(FOUNDATION_HAS_F16C)
        const __m128i hv = _mm_cvtps_ph(v, 0);
        const u32 packed = static_cast<u32>(_mm_cvtsi128_si32(hv));
        __builtin_memcpy(out.raw, &packed, sizeof(out.raw));
#else
        Float4U f{};
        __builtin_memcpy(f.raw, &v, sizeof(f.raw));
        out.x = Float16(f.x);
        out.y = Float16(f.y);
#endif
        return out;
    }

    [[nodiscard]] friend FOUNDATION_INLINE b8 operator==(const Half2& lhs, const Half2& rhs)noexcept{
#if defined(FOUNDATION_HAS_F16C) && defined(FOUNDATION_HAS_SSE2)
        return (_mm_movemask_ps(_mm_cmpeq_ps(lhs.toFloatVec(), rhs.toFloatVec())) & 0x3) == 0x3;
#else
        return lhs.x == rhs.x && lhs.y == rhs.y;
#endif
    }
    [[nodiscard]] friend FOUNDATION_INLINE b8 operator!=(const Half2& lhs, const Half2& rhs)noexcept{ return !(lhs == rhs); }
};
static_assert(sizeof(Half2) == 4u && alignof(Half2) == 2u);

struct Half3{
    union{
        struct{
            Float16 x;
            Float16 y;
            Float16 z;
        };
        struct{
            Float16 r;
            Float16 g;
            Float16 b;
        };
        Float16 raw[3];
    };

    constexpr Half3()noexcept
        : x(), y(), z()
    {}
    explicit constexpr Half3(const Float16 splat)noexcept
        : x(splat), y(splat), z(splat)
    {}
    constexpr Half3(const Float16 xValue, const Float16 yValue, const Float16 zValue)noexcept
        : x(xValue), y(yValue), z(zValue)
    {}
    explicit constexpr Half3(const Float16 (&values)[3])noexcept
        : x(values[0]), y(values[1]), z(values[2])
    {}
    explicit FOUNDATION_INLINE Half3(const SIMDVectorSingle v)noexcept
        : Half3(FromFloatVec(v))
    {}

    [[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle toFloatVec()const noexcept{
#if defined(FOUNDATION_HAS_F16C) && defined(FOUNDATION_HAS_SSE2)
        u64 packed = 0u;
        __builtin_memcpy(&packed, raw, sizeof(raw));
        return _mm_cvtph_ps(_mm_cvtsi64_si128(static_cast<long long>(packed)));
#else
        return BitCast<SIMDVectorSingle>(Float4U(static_cast<f32>(x), static_cast<f32>(y), static_cast<f32>(z), 0.0f));
#endif
    }

    [[nodiscard]] static FOUNDATION_INLINE Half3 FromFloatVec(const SIMDVectorSingle v)noexcept{
        Half3 out;
#if defined(FOUNDATION_HAS_F16C)
        const __m128i hv = _mm_cvtps_ph(v, 0);
        const u64 packed = static_cast<u64>(_mm_cvtsi128_si64(hv));
        __builtin_memcpy(out.raw, &packed, sizeof(out.raw));
#else
        Float4U f{};
        __builtin_memcpy(f.raw, &v, sizeof(f.raw));
        out.x = Float16(f.x);
        out.y = Float16(f.y);
        out.z = Float16(f.z);
#endif
        return out;
    }

    [[nodiscard]] friend FOUNDATION_INLINE b8 operator==(const Half3& lhs, const Half3& rhs)noexcept{
#if defined(FOUNDATION_HAS_F16C) && defined(FOUNDATION_HAS_SSE2)
        return (_mm_movemask_ps(_mm_cmpeq_ps(lhs.toFloatVec(), rhs.toFloatVec())) & 0x7) == 0x7;
#else
        return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z;
#endif
    }
    [[nodiscard]] friend FOUNDATION_INLINE b8 operator!=(const Half3& lhs, const Half3& rhs)noexcept{ return !(lhs == rhs); }
};
static_assert(sizeof(Half3) == 6u && alignof(Half3) == 2u);

struct Half4{
    union{
        struct{
            Float16 x;
            Float16 y;
            Float16 z;
            Float16 w;
        };
        struct{
            Float16 r;
            Float16 g;
            Float16 b;
            Float16 a;
        };
        Float16 raw[4];
    };

    constexpr Half4()noexcept
        : x(), y(), z(), w()
    {}
    explicit constexpr Half4(const Float16 splat)noexcept
        : x(splat), y(splat), z(splat), w(splat)
    {}
    constexpr Half4(const Float16 xValue, const Float16 yValue, const Float16 zValue, const Float16 wValue)noexcept
        : x(xValue), y(yValue), z(zValue), w(wValue)
    {}
    explicit constexpr Half4(const Float16 (&values)[4])noexcept
        : x(values[0]), y(values[1]), z(values[2]), w(values[3])
    {}
    explicit FOUNDATION_INLINE Half4(const SIMDVectorSingle v)noexcept
        : Half4(FromFloatVec(v))
    {}

    [[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle toFloatVec()const noexcept{
#if defined(FOUNDATION_HAS_F16C)
        return _mm_cvtph_ps(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(raw)));
#else
        return BitCast<SIMDVectorSingle>(Float4U(static_cast<f32>(x), static_cast<f32>(y), static_cast<f32>(z), static_cast<f32>(w)));
#endif
    }

    [[nodiscard]] static FOUNDATION_INLINE Half4 FromFloatVec(const SIMDVectorSingle v)noexcept{
        Half4 out;
#if defined(FOUNDATION_HAS_F16C)
        _mm_storel_epi64(reinterpret_cast<__m128i*>(out.raw), _mm_cvtps_ph(v, 0));
#else
        Float4U f{};
        __builtin_memcpy(f.raw, &v, sizeof(f.raw));
        out.x = Float16(f.x);
        out.y = Float16(f.y);
        out.z = Float16(f.z);
        out.w = Float16(f.w);
#endif
        return out;
    }

    [[nodiscard]] friend FOUNDATION_INLINE b8 operator==(const Half4& lhs, const Half4& rhs)noexcept{
#if defined(FOUNDATION_HAS_F16C) && defined(FOUNDATION_HAS_SSE2)
        return _mm_movemask_ps(_mm_cmpeq_ps(lhs.toFloatVec(), rhs.toFloatVec())) == 0xF;
#else
        return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z && lhs.w == rhs.w;
#endif
    }
    [[nodiscard]] friend FOUNDATION_INLINE b8 operator!=(const Half4& lhs, const Half4& rhs)noexcept{ return !(lhs == rhs); }
};
static_assert(sizeof(Half4) == 8u && alignof(Half4) == 2u);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Small-width integer & boolean storage vectors (Char2..4, UChar2..4, Short2..4, UShort2..4, Bool2..4)


#define NWB_DETAIL_DEFINE_SMALL_INT_VEC2(Name, Elem) \
struct Name{ \
    union{ \
        struct{ Elem x; Elem y; }; \
        struct{ Elem r; Elem g; }; \
        Elem raw[2]; \
    }; \
    constexpr Name()noexcept : x(Elem{}), y(Elem{}) {} \
    explicit constexpr Name(const Elem splat)noexcept : x(splat), y(splat) {} \
    constexpr Name(const Elem xValue, const Elem yValue)noexcept : x(xValue), y(yValue) {} \
    explicit constexpr Name(const Elem (&values)[2])noexcept : x(values[0]), y(values[1]) {} \
    [[nodiscard]] friend constexpr FOUNDATION_INLINE b8 operator==(const Name& lhs, const Name& rhs)noexcept{ \
        return lhs.x == rhs.x && lhs.y == rhs.y; \
    } \
    [[nodiscard]] friend constexpr FOUNDATION_INLINE b8 operator!=(const Name& lhs, const Name& rhs)noexcept{ \
        return !(lhs == rhs); \
    } \
}; \
static_assert(sizeof(Name) == sizeof(Elem) * 2u && alignof(Name) == alignof(Elem))

#define NWB_DETAIL_DEFINE_SMALL_INT_VEC3(Name, Elem) \
struct Name{ \
    union{ \
        struct{ Elem x; Elem y; Elem z; }; \
        struct{ Elem r; Elem g; Elem b; }; \
        Elem raw[3]; \
    }; \
    constexpr Name()noexcept : x(Elem{}), y(Elem{}), z(Elem{}) {} \
    explicit constexpr Name(const Elem splat)noexcept : x(splat), y(splat), z(splat) {} \
    constexpr Name(const Elem xValue, const Elem yValue, const Elem zValue)noexcept : x(xValue), y(yValue), z(zValue) {} \
    explicit constexpr Name(const Elem (&values)[3])noexcept : x(values[0]), y(values[1]), z(values[2]) {} \
    [[nodiscard]] friend constexpr FOUNDATION_INLINE b8 operator==(const Name& lhs, const Name& rhs)noexcept{ \
        return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z; \
    } \
    [[nodiscard]] friend constexpr FOUNDATION_INLINE b8 operator!=(const Name& lhs, const Name& rhs)noexcept{ \
        return !(lhs == rhs); \
    } \
}; \
static_assert(sizeof(Name) == sizeof(Elem) * 3u && alignof(Name) == alignof(Elem))

#define NWB_DETAIL_DEFINE_SMALL_INT_VEC4(Name, Elem) \
struct Name{ \
    union{ \
        struct{ Elem x; Elem y; Elem z; Elem w; }; \
        struct{ Elem r; Elem g; Elem b; Elem a; }; \
        Elem raw[4]; \
    }; \
    constexpr Name()noexcept : x(Elem{}), y(Elem{}), z(Elem{}), w(Elem{}) {} \
    explicit constexpr Name(const Elem splat)noexcept : x(splat), y(splat), z(splat), w(splat) {} \
    constexpr Name(const Elem xValue, const Elem yValue, const Elem zValue, const Elem wValue)noexcept : x(xValue), y(yValue), z(zValue), w(wValue) {} \
    explicit constexpr Name(const Elem (&values)[4])noexcept : x(values[0]), y(values[1]), z(values[2]), w(values[3]) {} \
    [[nodiscard]] friend constexpr FOUNDATION_INLINE b8 operator==(const Name& lhs, const Name& rhs)noexcept{ \
        return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z && lhs.w == rhs.w; \
    } \
    [[nodiscard]] friend constexpr FOUNDATION_INLINE b8 operator!=(const Name& lhs, const Name& rhs)noexcept{ \
        return !(lhs == rhs); \
    } \
}; \
static_assert(sizeof(Name) == sizeof(Elem) * 4u && alignof(Name) == alignof(Elem))

NWB_DETAIL_DEFINE_SMALL_INT_VEC2(Char2,   i8);
NWB_DETAIL_DEFINE_SMALL_INT_VEC3(Char3,   i8);
NWB_DETAIL_DEFINE_SMALL_INT_VEC4(Char4,   i8);
NWB_DETAIL_DEFINE_SMALL_INT_VEC2(UChar2,  u8);
NWB_DETAIL_DEFINE_SMALL_INT_VEC3(UChar3,  u8);
NWB_DETAIL_DEFINE_SMALL_INT_VEC4(UChar4,  u8);
NWB_DETAIL_DEFINE_SMALL_INT_VEC2(Short2,  i16);
NWB_DETAIL_DEFINE_SMALL_INT_VEC3(Short3,  i16);
NWB_DETAIL_DEFINE_SMALL_INT_VEC4(Short4,  i16);
NWB_DETAIL_DEFINE_SMALL_INT_VEC2(UShort2, u16);
NWB_DETAIL_DEFINE_SMALL_INT_VEC3(UShort3, u16);
NWB_DETAIL_DEFINE_SMALL_INT_VEC4(UShort4, u16);

#undef NWB_DETAIL_DEFINE_SMALL_INT_VEC2
#undef NWB_DETAIL_DEFINE_SMALL_INT_VEC3
#undef NWB_DETAIL_DEFINE_SMALL_INT_VEC4


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Bool2, Bool3, Bool4 (matching HLSL/Slang bool2, bool3, bool4 elementwise logic & reductions)


struct Bool2{
    union{
        struct{ b8 x; b8 y; };
        struct{ b8 r; b8 g; };
        b8 raw[2];
    };

    constexpr Bool2()noexcept : x(false), y(false) {}
    explicit constexpr Bool2(const b8 splat)noexcept : x(splat), y(splat) {}
    constexpr Bool2(const b8 xValue, const b8 yValue)noexcept : x(xValue), y(yValue) {}
    explicit constexpr Bool2(const b8 (&values)[2])noexcept : x(values[0]), y(values[1]) {}

    [[nodiscard]] constexpr Bool2 operator!()const noexcept{ return Bool2(!x, !y); }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool2 operator&&(const Bool2& lhs, const Bool2& rhs)noexcept{ return Bool2(lhs.x && rhs.x, lhs.y && rhs.y); }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool2 operator||(const Bool2& lhs, const Bool2& rhs)noexcept{ return Bool2(lhs.x || rhs.x, lhs.y || rhs.y); }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool2 operator&(const Bool2& lhs, const Bool2& rhs)noexcept{ return lhs && rhs; }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool2 operator|(const Bool2& lhs, const Bool2& rhs)noexcept{ return lhs || rhs; }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool2 operator^(const Bool2& lhs, const Bool2& rhs)noexcept{ return Bool2(lhs.x != rhs.x, lhs.y != rhs.y); }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE b8 operator==(const Bool2& lhs, const Bool2& rhs)noexcept{ return lhs.x == rhs.x && lhs.y == rhs.y; }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE b8 operator!=(const Bool2& lhs, const Bool2& rhs)noexcept{ return !(lhs == rhs); }
};
static_assert(sizeof(Bool2) == 2u && alignof(Bool2) == 1u);

struct Bool3{
    union{
        struct{ b8 x; b8 y; b8 z; };
        struct{ b8 r; b8 g; b8 b; };
        b8 raw[3];
    };

    constexpr Bool3()noexcept : x(false), y(false), z(false) {}
    explicit constexpr Bool3(const b8 splat)noexcept : x(splat), y(splat), z(splat) {}
    constexpr Bool3(const b8 xValue, const b8 yValue, const b8 zValue)noexcept : x(xValue), y(yValue), z(zValue) {}
    explicit constexpr Bool3(const b8 (&values)[3])noexcept : x(values[0]), y(values[1]), z(values[2]) {}

    [[nodiscard]] constexpr Bool3 operator!()const noexcept{ return Bool3(!x, !y, !z); }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool3 operator&&(const Bool3& lhs, const Bool3& rhs)noexcept{ return Bool3(lhs.x && rhs.x, lhs.y && rhs.y, lhs.z && rhs.z); }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool3 operator||(const Bool3& lhs, const Bool3& rhs)noexcept{ return Bool3(lhs.x || rhs.x, lhs.y || rhs.y, lhs.z || rhs.z); }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool3 operator&(const Bool3& lhs, const Bool3& rhs)noexcept{ return lhs && rhs; }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool3 operator|(const Bool3& lhs, const Bool3& rhs)noexcept{ return lhs || rhs; }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool3 operator^(const Bool3& lhs, const Bool3& rhs)noexcept{ return Bool3(lhs.x != rhs.x, lhs.y != rhs.y, lhs.z != rhs.z); }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE b8 operator==(const Bool3& lhs, const Bool3& rhs)noexcept{ return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z; }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE b8 operator!=(const Bool3& lhs, const Bool3& rhs)noexcept{ return !(lhs == rhs); }
};
static_assert(sizeof(Bool3) == 3u && alignof(Bool3) == 1u);

struct Bool4{
    union{
        struct{ b8 x; b8 y; b8 z; b8 w; };
        struct{ b8 r; b8 g; b8 b; b8 a; };
        b8 raw[4];
    };

    constexpr Bool4()noexcept : x(false), y(false), z(false), w(false) {}
    explicit constexpr Bool4(const b8 splat)noexcept : x(splat), y(splat), z(splat), w(splat) {}
    constexpr Bool4(const b8 xValue, const b8 yValue, const b8 zValue, const b8 wValue)noexcept : x(xValue), y(yValue), z(zValue), w(wValue) {}
    explicit constexpr Bool4(const b8 (&values)[4])noexcept : x(values[0]), y(values[1]), z(values[2]), w(values[3]) {}

    [[nodiscard]] constexpr Bool4 operator!()const noexcept{ return Bool4(!x, !y, !z, !w); }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool4 operator&&(const Bool4& lhs, const Bool4& rhs)noexcept{ return Bool4(lhs.x && rhs.x, lhs.y && rhs.y, lhs.z && rhs.z, lhs.w && rhs.w); }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool4 operator||(const Bool4& lhs, const Bool4& rhs)noexcept{ return Bool4(lhs.x || rhs.x, lhs.y || rhs.y, lhs.z || rhs.z, lhs.w || rhs.w); }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool4 operator&(const Bool4& lhs, const Bool4& rhs)noexcept{ return lhs && rhs; }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool4 operator|(const Bool4& lhs, const Bool4& rhs)noexcept{ return lhs || rhs; }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE Bool4 operator^(const Bool4& lhs, const Bool4& rhs)noexcept{ return Bool4(lhs.x != rhs.x, lhs.y != rhs.y, lhs.z != rhs.z, lhs.w != rhs.w); }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE b8 operator==(const Bool4& lhs, const Bool4& rhs)noexcept{ return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z && lhs.w == rhs.w; }
    [[nodiscard]] friend constexpr FOUNDATION_INLINE b8 operator!=(const Bool4& lhs, const Bool4& rhs)noexcept{ return !(lhs == rhs); }
};
static_assert(sizeof(Bool4) == 4u && alignof(Bool4) == 1u);

[[nodiscard]] constexpr FOUNDATION_INLINE b8 Any(const Bool2& v)noexcept{ return v.x || v.y; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 Any(const Bool3& v)noexcept{ return v.x || v.y || v.z; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 Any(const Bool4& v)noexcept{ return v.x || v.y || v.z || v.w; }

[[nodiscard]] constexpr FOUNDATION_INLINE b8 All(const Bool2& v)noexcept{ return v.x && v.y; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 All(const Bool3& v)noexcept{ return v.x && v.y && v.z; }
[[nodiscard]] constexpr FOUNDATION_INLINE b8 All(const Bool4& v)noexcept{ return v.x && v.y && v.z && v.w; }

template<typename VecT>
    requires requires(const VecT& a){ a.x; a.y; }
[[nodiscard]] constexpr FOUNDATION_INLINE VecT Select(const Bool2& cond, const VecT& trueVal, const VecT& falseVal)noexcept{
    return VecT{ cond.x ? trueVal.x : falseVal.x, cond.y ? trueVal.y : falseVal.y };
}

template<typename VecT>
    requires requires(const VecT& a){ a.x; a.y; a.z; }
[[nodiscard]] constexpr FOUNDATION_INLINE VecT Select(const Bool3& cond, const VecT& trueVal, const VecT& falseVal)noexcept{
    return VecT{ cond.x ? trueVal.x : falseVal.x, cond.y ? trueVal.y : falseVal.y, cond.z ? trueVal.z : falseVal.z };
}

template<typename VecT>
    requires requires(const VecT& a){ a.x; a.y; a.z; a.w; }
[[nodiscard]] constexpr FOUNDATION_INLINE VecT Select(const Bool4& cond, const VecT& trueVal, const VecT& falseVal)noexcept{
    return VecT{ cond.x ? trueVal.x : falseVal.x, cond.y ? trueVal.y : falseVal.y, cond.z ? trueVal.z : falseVal.z, cond.w ? trueVal.w : falseVal.w };
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
