// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/handles.h>
#include <global/simd/type.h>

#include <type_traits>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
[[nodiscard]] constexpr b8 IsGpuUintTextureElement()noexcept{
    using BaseT = std::remove_cv_t<T>;
    if constexpr(std::is_same_v<BaseT, Half2U> || std::is_same_v<BaseT, Half4U>)
        return false;
    else if constexpr(
        std::is_same_v<BaseT, u8>
        || std::is_same_v<BaseT, u16>
        || std::is_same_v<BaseT, u32>
        || std::is_same_v<BaseT, u64>
    )
        return true;
    else if constexpr(requires(const BaseT& v){ v.x; }){
        using CompT = std::remove_cv_t<decltype(BaseT::x)>;
        return std::is_same_v<CompT, u8> || std::is_same_v<CompT, u16> || std::is_same_v<CompT, u32> || std::is_same_v<CompT, u64>;
    }
    else
        return false;
}


template<typename T>
[[nodiscard]] constexpr b8 IsGpuAccelStructHandle()noexcept{
    return std::is_same_v<std::remove_cv_t<T>, GpuAccelStruct>;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

