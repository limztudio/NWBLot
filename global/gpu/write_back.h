// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/generic.h>
#include <global/span.h>
#include <global/simd/type.h>
#include <global/simd/convert_load.h>
#include <global/simd/convert_store.h>

#include <cstring>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, typename DeviceT, typename BufferT>
class GpuMappedReadback final : NoCopy{
    static_assert(IsTriviallyCopyable_V<T> && IsStandardLayout_V<T> && IsImplicitLifetime_V<T>);


public:
    GpuMappedReadback(DeviceT& device, BufferT& buffer, const Span<T> alignedStorage)
        : m_device(device)
        , m_buffer(buffer)
    {
        if(alignedStorage.empty() || alignedStorage.size() > buffer.getCreationDescription().byteSize / sizeof(T))
            return;
        using AccessMode = decltype(buffer.getCreationDescription().cpuAccess);
        const auto mapped = device.mapBuffer(buffer, AccessMode::Read);
        if(!mapped)
            return;
        m_mapped = true;
        const void* const source = *mapped;
        if(!source)
            return;
        if constexpr(s_HasConstStartLifetimeAsArray){
            if(reinterpret_cast<usize>(source) % alignof(T) == 0u){
                m_values = Span<const T>(StartLifetimeAsArray<T>(source, alignedStorage.size()), alignedStorage.size());
                return;
            }
        }
        FOUNDATION_MEMCPY(alignedStorage.data(), alignedStorage.size_bytes(), source, alignedStorage.size_bytes());
        m_values = alignedStorage;
    }
    ~GpuMappedReadback()noexcept(noexcept(m_device.unmapBuffer(m_buffer))){
        if(m_mapped)
            m_device.unmapBuffer(m_buffer);
    }


public:
    [[nodiscard]] Span<const T> values()const noexcept{ return m_values; }


private:
    DeviceT& m_device;
    BufferT& m_buffer;
    Span<const T> m_values;
    b8 m_mapped = false;
};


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
    static_assert(::IsSame_V<LaneT, f32> || ::IsSame_V<LaneT, f64>);
    if(addr == 0u)
        return;
    if constexpr(::IsSame_V<LaneT, f64>){
        const Double4 packed(lanes[0u], lanes[1u], lanes[2u], lanes[3u]);
        *reinterpret_cast<SIMDVectorDouble*>(addr) = ::LoadDouble(packed);
    }
    else{
        const Float4 packed(lanes[0u], lanes[1u], lanes[2u], lanes[3u]);
        *reinterpret_cast<SIMDVectorSingle*>(addr) = ::LoadFloat(packed);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

