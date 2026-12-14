// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "limit.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuSpanDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct LaunchInteger{
    u64 bits;
    b8 negative;


    template<typename T>
    [[nodiscard]] static constexpr LaunchInteger From(const T value)noexcept{
        return { static_cast<u64>(value), value < 0 };
    }

    [[nodiscard]] constexpr b8 fitsU32()const noexcept{
        return !negative && bits <= Limit<u32>::s_Max;
    }

    [[nodiscard]] constexpr b8 fitsI32()const noexcept{
        return fits(Limit<i32>::s_Min, Limit<i32>::s_Max);
    }

    [[nodiscard]] constexpr b8 fits(const i64 min, const u64 max)const noexcept{
        return negative ? min < 0 && bits >= static_cast<u64>(min) : bits <= max;
    }
};


template<typename T>
[[nodiscard]] constexpr u32 LaunchCount(const T value)noexcept{
    return LaunchInteger::From(value).fitsU32() ? static_cast<u32>(value) : 0u;
}


template<typename T>
[[nodiscard]] constexpr b8 BelowCpuThreshold(const u64 invocations, const T threshold)noexcept{
    return threshold > 0 && invocations < static_cast<u64>(threshold);
}


struct GpuForRange{
    u32 count = 0u;
    b8 countOverflow = false;
    b8 indexOverflow = false;
};


[[nodiscard]] constexpr GpuForRange CheckGpuForRange(const LaunchInteger start, const LaunchInteger end, const u64 stride, const b8 inclusive, const u64 maxIndex)noexcept{
    if(stride == 0u || (!start.negative && end.negative))
        return {};
    if(start.negative == end.negative && (end.bits < start.bits || (!inclusive && end.bits == start.bits)))
        return {};

    const u64 distance = end.bits - start.bits;
    if(start.negative && !end.negative && end.bits >= start.bits && (inclusive || distance != 0u))
        return { .indexOverflow = true };
    const u64 lastTrip = (distance - static_cast<u64>(!inclusive)) / stride;
    if(lastTrip >= Limit<u32>::s_Max)
        return { .countOverflow = true };
    if(lastTrip * stride > maxIndex - start.bits)
        return { .indexOverflow = true };
    return { .count = static_cast<u32>(lastTrip + 1u) };
}


template<typename Index, typename Step>
[[nodiscard]] constexpr Index GpuForStride(const Step step)noexcept{
    if(step <= 0 || static_cast<u64>(step) > static_cast<u64>(Limit<Index>::s_Max))
        return 0;
    return static_cast<Index>(step);
}


template<typename Index, typename Start, typename End, typename Step>
[[nodiscard]] constexpr u32 GpuForTripCount(const Start start, const End end, const Step step, const b8 inclusive)noexcept{
    constexpr u64 s_MaxIndex = static_cast<u64>(Limit<Index>::s_Max);
    const LaunchInteger first = LaunchInteger::From(start);
    const Index stride = GpuForStride<Index>(step);
    if(stride == 0 || !first.fits(static_cast<i64>(Limit<Index>::s_Min), s_MaxIndex))
        return 0u;
    return CheckGpuForRange(first, LaunchInteger::From(end), static_cast<u64>(stride), inclusive, s_MaxIndex).count;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

