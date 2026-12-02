// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "type.h"
#include "span.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct GpuSlotHandle{
    u32 slot = 0xffffffffu;


    constexpr GpuSlotHandle()noexcept = default;
    constexpr GpuSlotHandle(const u32 inSlot)noexcept
        : slot(inSlot)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return slot != 0xffffffffu; }
};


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


template<typename T>
struct GpuDualSpan{
    GpuSpan<T> gpu{};
    Span<T> cpu{};


    constexpr GpuDualSpan()noexcept = default;
    constexpr GpuDualSpan(const GpuSpan<T> inGpu, const Span<T> inCpu)noexcept
        : gpu(inGpu)
        , cpu(inCpu)
    {}
    constexpr GpuDualSpan(const GpuSpan<T> inGpu, T* const inCpuData, const usize inCpuSize)noexcept
        : gpu(inGpu)
        , cpu(inCpuData, inCpuSize)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuDualSpan(const GpuSpan<T> inGpu, ContainerT& inCpuContainer)noexcept
        : gpu(inGpu)
        , cpu(inCpuContainer.data(), inCpuContainer.size())
    {}


    [[nodiscard]] constexpr u32 size()const noexcept{
        return gpu.valid() ? gpu.count : static_cast<u32>(cpu.size());
    }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return size() == 0u; }
    [[nodiscard]] constexpr b8 validGpu()const noexcept{ return gpu.valid(); }
    [[nodiscard]] constexpr b8 validCpu()const noexcept{ return cpu.data() != nullptr; }
};


template<typename T>
struct GpuBuffer : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuConstant : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuTexture2D : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuRWTexture2D : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuTexture3D : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuRWTexture3D : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuSampler : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuTexture2DArray : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuRWTexture2DArray : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuTextureCube : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuSamplerComparison : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuRawBuffer : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuRWRawBuffer : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuAccelStruct : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
[[nodiscard]] constexpr b8 IsGpuUintTextureElement()noexcept{
    using BaseT = std::remove_cv_t<T>;
    if constexpr(std::is_same_v<BaseT, u32>)
        return true;
    else if constexpr(requires(const BaseT& v){ v.x; })
        return std::is_same_v<std::remove_cv_t<decltype(BaseT::x)>, u32>;
    else
        return false;
}


template<typename T>
[[nodiscard]] constexpr b8 IsGpuAccelStructHandle()noexcept{
    return std::is_same_v<std::remove_cv_t<T>, GpuAccelStruct>;
}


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
    };
};

namespace GpuResourceAccess{
    enum Enum : u8{
        Read,
        ReadWrite,
    };
};

struct GpuResourceBinding{
    u32 slot = 0xffffffffu;
    GpuResourceKind::Enum kind = GpuResourceKind::Buffer;
    GpuResourceAccess::Enum access = GpuResourceAccess::Read;
};

template<usize N>
struct GpuResourceBindings{
    static constexpr usize s_Count = N;
    GpuResourceBinding entries[N > 0u ? N : 1u]{};


    [[nodiscard]] constexpr usize size()const noexcept{ return N; }
    [[nodiscard]] constexpr const GpuResourceBinding* data()const noexcept{ return entries; }
    [[nodiscard]] constexpr GpuResourceBinding* data()noexcept{ return entries; }
    [[nodiscard]] constexpr const GpuResourceBinding* begin()const noexcept{ return entries; }
    [[nodiscard]] constexpr const GpuResourceBinding* end()const noexcept{ return entries + N; }
    [[nodiscard]] constexpr const GpuResourceBinding& operator[](const usize idx)const noexcept{ return entries[idx]; }
    [[nodiscard]] constexpr GpuResourceBinding& operator[](const usize idx)noexcept{ return entries[idx]; }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

