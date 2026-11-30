// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "type.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
struct GpuSpan{
    u32 slot = 0xffffffffu;
    u32 count = 0u;
    u32 byteOffset = 0u;


    constexpr GpuSpan()noexcept = default;
    constexpr GpuSpan(const u32 inSlot, const u32 inCount, const u32 inByteOffset = 0u)noexcept
        : slot(inSlot)
        , count(inCount)
        , byteOffset(inByteOffset)
    {}


    [[nodiscard]] constexpr u32 size()const noexcept{ return count; }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return count == 0u; }
    [[nodiscard]] constexpr b8 valid()const noexcept{ return slot != 0xffffffffu; }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
