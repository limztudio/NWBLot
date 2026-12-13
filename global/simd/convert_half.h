// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../bit.h"
#include "../not_null.h"
#include "type.h"
#include "constant.h"
#include "type_vector_small.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace HalfConvertDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr usize s_F16CVectorElementCount = 4u;
inline constexpr usize s_F16CVectorElementShift = 2u;
inline constexpr int s_F16CNearestRoundingControl = 0;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_HAS_F16C)
FOUNDATION_INLINE NotNull<Half*> FloatBufferToHalfF16C(const NotNull<Half*> outHalfBuffer, const NotNull<const f32*> floatBuffer, const usize count)noexcept{
    Half* const outHalfPtr = outHalfBuffer.get();
    const f32* const floatPtr = floatBuffer.get();
    usize i = 0u;
    const usize vectorCount = count >> s_F16CVectorElementShift;
    for(usize vectorIndex = 0u; vectorIndex < vectorCount; ++vectorIndex){
        const __m128 floatValue = _mm_loadu_ps(floatPtr + i);
        const __m128i halfValue = _mm_cvtps_ph(floatValue, s_F16CNearestRoundingControl);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(outHalfPtr + i), halfValue);
        i += s_F16CVectorElementCount;
    }

    for(; i < count; ++i)
        outHalfPtr[i] = static_cast<Half>(Float16Detail::FloatToHalfBits(floatPtr[i]));
    return outHalfBuffer;
}

FOUNDATION_INLINE NotNull<f32*> HalfBufferToFloatF16C(const NotNull<f32*> outFloatBuffer, const NotNull<const Half*> halfBuffer, const usize count)noexcept{
    f32* const outFloatPtr = outFloatBuffer.get();
    const Half* const halfPtr = halfBuffer.get();
    usize i = 0u;
    const usize vectorCount = count >> s_F16CVectorElementShift;
    for(usize vectorIndex = 0u; vectorIndex < vectorCount; ++vectorIndex){
        const __m128i halfValue = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(halfPtr + i));
        const __m128 floatValue = _mm_cvtph_ps(halfValue);
        _mm_storeu_ps(outFloatPtr + i, floatValue);
        i += s_F16CVectorElementCount;
    }

    for(; i < count; ++i)
        outFloatPtr[i] = Float16Detail::HalfBitsToFloat(halfPtr[i]);
    return outFloatBuffer;
}
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace UnsignedFloatConvertDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_ExponentFieldMask = 0x1fu;
inline constexpr u32 s_ExponentBitCount = 5u;
inline constexpr u32 s_ExponentBias = 15u;
inline constexpr u32 s_MaxMantissaBitCount = 10u;
inline constexpr u32 s_OverflowBits = 0x47800000u;
inline constexpr u32 s_MinNormalBits = 0x38800000u;
inline constexpr u32 s_NormalRoundingBiasBits = 0xc8000000u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<u32 MantissaBitCount>
[[nodiscard]] FOUNDATION_INLINE u32 ConvertFloatToUnsignedFloat(const f32 value)noexcept{
    static_assert(MantissaBitCount > 0u, "Unsigned floating-point values need a mantissa");
    static_assert(MantissaBitCount <= UnsignedFloatConvertDetail::s_MaxMantissaBitCount, "Unsupported unsigned floating-point mantissa width");

    u32 bits = BitCast<u32>(value);
    const u32 absBits = bits & s_F32AbsoluteBitMask;
    const u32 targetInf = UnsignedFloatConvertDetail::s_ExponentFieldMask << MantissaBitCount;
    const u32 targetMantissaMask = (1u << MantissaBitCount) - 1u;

    if(absBits > s_F32InfinityBits){
        const u32 payload = (absBits >> (s_F32MantissaBitCount - MantissaBitCount)) & targetMantissaMask;
        return targetInf | (payload != 0u ? payload : 1u);
    }
    if((bits & s_F32SignBitMask) != 0u || absBits == 0u)
        return 0u;

    bits = absBits;
    if(bits >= UnsignedFloatConvertDetail::s_OverflowBits)
        return targetInf;

    const u32 zeroThreshold = (s_F32ExponentBias - UnsignedFloatConvertDetail::s_ExponentBias - MantissaBitCount) << s_F32MantissaBitCount;
    if(bits <= zeroThreshold)
        return 0u;

    if(bits < UnsignedFloatConvertDetail::s_MinNormalBits){
        const u32 sourceExponent = bits >> s_F32MantissaBitCount;
        const u32 roundShift = (s_F32ExponentBias - 1u) - sourceExponent + (UnsignedFloatConvertDetail::s_MaxMantissaBitCount - MantissaBitCount);
        bits = s_F32ImplicitMantissaBit | (bits & s_F32MantissaBitMask);
        u32 result = bits >> roundShift;
        const u32 sticky = (bits & ((1u << (roundShift - 1u)) - 1u)) != 0u ? 1u : 0u;
        result += (result | sticky) & ((bits >> (roundShift - 1u)) & 1u);
        return result;
    }

    const u32 shift = s_F32MantissaBitCount - MantissaBitCount;
    bits += UnsignedFloatConvertDetail::s_NormalRoundingBiasBits;
    return ((bits + ((1u << (shift - 1u)) - 1u) + ((bits >> shift) & 1u)) >> shift) & ((1u << (UnsignedFloatConvertDetail::s_ExponentBitCount + MantissaBitCount)) - 1u);
}

[[nodiscard]] FOUNDATION_INLINE Half ConvertFloatToHalf(const f32 value)noexcept{
    return static_cast<Half>(Float16Detail::FloatToHalfBits(value));
}

[[nodiscard]] FOUNDATION_INLINE f32 ConvertHalfToFloat(const Half value)noexcept{
    return Float16Detail::HalfBitsToFloat(value);
}

FOUNDATION_INLINE NotNull<Half*> ConvertFloatBufferToHalf(const NotNull<Half*> outHalfBuffer, const NotNull<const f32*> floatBuffer, const usize count)noexcept{
#if defined(FOUNDATION_HAS_F16C)
    return HalfConvertDetail::FloatBufferToHalfF16C(outHalfBuffer, floatBuffer, count);
#else
    for(usize i = 0u; i < count; ++i)
        outHalfBuffer.get()[i] = ConvertFloatToHalf(floatBuffer.get()[i]);
    return outHalfBuffer;
#endif
}

FOUNDATION_INLINE NotNull<f32*> ConvertHalfBufferToFloat(const NotNull<f32*> outFloatBuffer, const NotNull<const Half*> halfBuffer, const usize count)noexcept{
#if defined(FOUNDATION_HAS_F16C)
    return HalfConvertDetail::HalfBufferToFloatF16C(outFloatBuffer, halfBuffer, count);
#else
    for(usize i = 0u; i < count; ++i)
        outFloatBuffer.get()[i] = ConvertHalfToFloat(halfBuffer.get()[i]);
    return outFloatBuffer;
#endif
}

[[nodiscard]] FOUNDATION_INLINE Half4U MakeHalf4U(const f32 x, const f32 y, const f32 z, const f32 w)noexcept{
    const Float4U values(x, y, z, w);
    Half4U result;
    ConvertFloatBufferToHalf(MakeNotNull(result.raw), MakeNotNull(values.raw), HalfConvertDetail::s_F16CVectorElementCount);
    return result;
}

[[nodiscard]] FOUNDATION_INLINE Float4U LoadHalf4U(const Half4U& value)noexcept{
    Float4U result{};
    ConvertHalfBufferToFloat(MakeNotNull(result.raw), MakeNotNull(value.raw), HalfConvertDetail::s_F16CVectorElementCount);
    return result;
}

[[nodiscard]] FOUNDATION_INLINE f32 F16ToF32(const u32 halfBits)noexcept{
    return ConvertHalfToFloat(static_cast<Half>(halfBits & 0xffffu));
}

[[nodiscard]] FOUNDATION_INLINE u32 F32ToF16(const f32 value)noexcept{
    return static_cast<u32>(ConvertFloatToHalf(value));
}

[[nodiscard]] FOUNDATION_INLINE UInt2U F32ToF16(const Float2U& value)noexcept{
    return UInt2U(F32ToF16(value.x), F32ToF16(value.y));
}

[[nodiscard]] FOUNDATION_INLINE UInt3U F32ToF16(const Float3U& value)noexcept{
    return UInt3U(F32ToF16(value.x), F32ToF16(value.y), F32ToF16(value.z));
}

[[nodiscard]] FOUNDATION_INLINE UInt4U F32ToF16(const Float4U& value)noexcept{
    return UInt4U(F32ToF16(value.x), F32ToF16(value.y), F32ToF16(value.z), F32ToF16(value.w));
}

[[nodiscard]] FOUNDATION_INLINE UInt4 F32ToF16(const Float4& value)noexcept{
    return UInt4(F32ToF16(value.x), F32ToF16(value.y), F32ToF16(value.z), F32ToF16(value.w));
}

[[nodiscard]] FOUNDATION_INLINE UInt4 FOUNDATION_SIMD_CALL F32ToF16(SIMDVectorSingle value)noexcept{
    return F32ToF16(BitCast<Float4>(value));
}

template<typename T>
    requires (IsSame_V<T, UInt2U> || IsSame_V<T, Int2U>)
[[nodiscard]] FOUNDATION_INLINE Float2U F16ToF32(const T& bits)noexcept{
    return Float2U(F16ToF32(bits.x), F16ToF32(bits.y));
}

template<typename T>
    requires (IsSame_V<T, UInt3U> || IsSame_V<T, Int3U>)
[[nodiscard]] FOUNDATION_INLINE Float3U F16ToF32(const T& bits)noexcept{
    return Float3U(F16ToF32(bits.x), F16ToF32(bits.y), F16ToF32(bits.z));
}

template<typename T>
    requires (IsSame_V<T, UInt4U> || IsSame_V<T, Int4U>)
[[nodiscard]] FOUNDATION_INLINE Float4U F16ToF32(const T& bits)noexcept{
    return Float4U(F16ToF32(bits.x), F16ToF32(bits.y), F16ToF32(bits.z), F16ToF32(bits.w));
}

template<typename T>
    requires (IsSame_V<T, UInt4> || IsSame_V<T, Int4>)
[[nodiscard]] FOUNDATION_INLINE Float4 F16ToF32(const T& bits)noexcept{
    return Float4(F16ToF32(bits.x), F16ToF32(bits.y), F16ToF32(bits.z), F16ToF32(bits.w));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

