// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/type.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuResourceKind{
    enum Enum : u8{
        Buffer,
        ConstantBuffer,
        Texture2D,
        RWTexture2D,
        Texture3D,
        RWTexture3D,
        Sampler,
        Texture2DArray,
        RWTexture2DArray,
        TextureCube,
        SamplerComparison,
        RawBuffer,
        RWRawBuffer,
        AccelStruct,
        Texture1D,
        RWTexture1D,
        Texture2DMS,
        TextureCubeArray,
        DeviceAddress,
        IndirectBuffer,
    };
};

namespace GpuResourceAccess{
    enum Enum : u8{
        Read,
        Write,
        ReadWrite,
    };
};

struct GpuResourceBinding{
    u32 slot = 0xffffffffu;
    GpuResourceKind::Enum kind = GpuResourceKind::Buffer;
    GpuResourceAccess::Enum access = GpuResourceAccess::Read;
    u64 byteOffset = 0u;
    u64 byteSize = 0u;
    u64 deviceAddress = 0u;
};


template<usize N>
struct GpuResourceBindings{
    static constexpr usize s_Count = N;

    GpuResourceBinding entries[N > 0u ? N : 1u]{};

    [[nodiscard]] constexpr const GpuResourceBinding& operator[](const usize idx)const noexcept{ return entries[idx]; }
    [[nodiscard]] constexpr GpuResourceBinding& operator[](const usize idx)noexcept{ return entries[idx]; }

    [[nodiscard]] constexpr usize size()const noexcept{ return N; }
    [[nodiscard]] constexpr const GpuResourceBinding* data()const noexcept{ return entries; }
    [[nodiscard]] constexpr GpuResourceBinding* data()noexcept{ return entries; }
    [[nodiscard]] constexpr const GpuResourceBinding* begin()const noexcept{ return entries; }
    [[nodiscard]] constexpr const GpuResourceBinding* end()const noexcept{ return entries + N; }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

