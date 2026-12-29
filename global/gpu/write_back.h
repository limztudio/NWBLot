// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/span.h>
#include <global/simd/type.h>
#include <global/simd/convert_load.h>
#include <global/simd/convert_store.h>

#include <cstring>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
[[nodiscard]] inline u64 GpuSpanDataAddress(const Span<const T> span)noexcept{
    return reinterpret_cast<u64>(static_cast<const void*>(span.data()));
}

inline void GpuStoreWriteBackBoolCell(const Span<b8> span, const b8 value)noexcept{
    if(!span.empty())
        span[0u] = value;
}

[[nodiscard]] inline u64 GpuSimdFloat4Address(const SIMDVectorSingle& vec)noexcept{
    return reinterpret_cast<u64>(static_cast<const void*>(&vec));
}
inline void GpuUnpackSimdFloat4(const SIMDVectorSingle& vec, Array<f32, 4u>& outLanes)noexcept{
    Float4 packed{};
    ::StoreFloat(vec, packed);
    for(usize i = 0u; i < 4u; ++i)
        outLanes[i] = packed.raw[i];
}
[[nodiscard]] inline u64 GpuSimdDouble4Address(const SIMDVectorDouble& vec)noexcept{
    return reinterpret_cast<u64>(static_cast<const void*>(&vec));
}
inline void GpuUnpackSimdDouble4(const SIMDVectorDouble& vec, Array<f64, 4u>& outLanes)noexcept{
    Double4 packed{};
    ::StoreDouble(vec, packed);
    for(usize i = 0u; i < 4u; ++i)
        outLanes[i] = packed.raw[i];
}
template<typename LaneT>
inline void GpuStoreWriteBackSimdLanes(const u64 addr, const Array<LaneT, 4u>& lanes)noexcept{
    static_assert(::std::is_same_v<LaneT, f32> || ::std::is_same_v<LaneT, f64>);
    if(addr == 0u)
        return;
    if constexpr(::std::is_same_v<LaneT, f64>){
        const Double4 packed(lanes[0u], lanes[1u], lanes[2u], lanes[3u]);
        *reinterpret_cast<SIMDVectorDouble*>(addr) = ::LoadDouble(packed);
    }
    else{
        const Float4 packed(lanes[0u], lanes[1u], lanes[2u], lanes[3u]);
        *reinterpret_cast<SIMDVectorSingle*>(addr) = ::LoadFloat(packed);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

