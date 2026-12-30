// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/handles.h>
#include <global/simd/type.h>

#include <type_traits>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
[[nodiscard]] constexpr b8 IsGpuUintTextureElement()noexcept{
    using BaseT = RemoveCV_T<T>;
    if constexpr(IsSame_V<BaseT, Half2U> || IsSame_V<BaseT, Half4U>)
        return false;
    else if constexpr(
        IsSame_V<BaseT, u8>
        || IsSame_V<BaseT, u16>
        || IsSame_V<BaseT, u32>
        || IsSame_V<BaseT, u64>
    )
        return true;
    else if constexpr(requires(const BaseT& v){ v.x; }){
        using CompT = RemoveCV_T<decltype(BaseT::x)>;
        return IsSame_V<CompT, u8> || IsSame_V<CompT, u16> || IsSame_V<CompT, u32> || IsSame_V<CompT, u64>;
    }
    else
        return false;
}


template<typename T>
[[nodiscard]] constexpr b8 IsGpuAccelStructHandle()noexcept{
    return IsSame_V<RemoveCV_T<T>, GpuAccelStruct>;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

