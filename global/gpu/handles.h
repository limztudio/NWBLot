// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/limit.h>
#include <global/simplemath.h>
#include <global/type.h>

#include <type_traits>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct GpuSlotHandle{
    u32 slot = 0xffffffffu;


    constexpr GpuSlotHandle()noexcept = default;
    constexpr GpuSlotHandle(const u64 inSlot)noexcept
        : slot(CheckedSlot(inSlot))
    {}


    [[nodiscard]] static constexpr u32 CheckedSlot(const u64 slot)noexcept{
        return slot < Limit<u32>::s_Max ? static_cast<u32>(slot) : Limit<u32>::s_Max;
    }
    [[nodiscard]] constexpr b8 valid()const noexcept{ return slot != 0xffffffffu; }
};


template<typename T>
struct GpuSpan;
template<typename T>
struct GpuDualSpan;
template<typename T>
struct GpuDualBuffer;


template<typename T>
struct GpuBuffer : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;

    [[nodiscard]] constexpr GpuSpan<T> subspan(const u64 first, const u64 length)const noexcept{
        return GpuSpan<T>(*this, Limit<u32>::s_Max).subspan(first, length);
    }
};


template<typename T>
struct GpuSpan{
    using ElementType = T;

    u32 slot = 0xffffffffu;
    u32 count = 0u;
    u32 byteOffset = 0u;


    constexpr GpuSpan()noexcept = default;
    constexpr GpuSpan(const u64 inSlot, const u64 inCount, const u64 inByteOffset = 0u)noexcept{
        const u32 checkedSlot = GpuSlotHandle::CheckedSlot(inSlot);
        if(checkedSlot == Limit<u32>::s_Max || inCount > Limit<u32>::s_Max
            || inByteOffset > Limit<u32>::s_Max || inByteOffset % sizeof(T) != 0u)
            return;
        slot = checkedSlot;
        count = static_cast<u32>(inCount);
        byteOffset = static_cast<u32>(inByteOffset);
    }
    constexpr GpuSpan(const GpuBuffer<T> inBuffer, const u64 inCount, const u64 inByteOffset = 0u)noexcept
        : GpuSpan(GpuSpan(inBuffer.slot, Limit<u32>::s_Max), inCount, inByteOffset)
    {}
    constexpr GpuSpan(const GpuSpan& base, const u64 length, const u64 relativeByteOffset = 0u)noexcept{
        if(!base.valid() || length > Limit<u32>::s_Max
            || relativeByteOffset % sizeof(T) != 0u || relativeByteOffset > Limit<u32>::s_Max - base.byteOffset)
            return;
        const u32 first = static_cast<u32>(relativeByteOffset / sizeof(T));
        if(first > base.count)
            return;
        slot = base.slot;
        byteOffset = base.byteOffset + static_cast<u32>(relativeByteOffset);
        count = Min<u32>(static_cast<u32>(length), base.count - first);
    }
    constexpr GpuSpan(const GpuDualSpan<T>& base, const u64 length, const u64 relativeByteOffset = 0u)noexcept
        : GpuSpan(base.gpu, length, relativeByteOffset)
    {}
    constexpr GpuSpan(const GpuDualBuffer<T>& base, const u64 length, const u64 relativeByteOffset = 0u)noexcept
        : GpuSpan(base.gpu, length, relativeByteOffset)
    {}

    [[nodiscard]] constexpr GpuSpan subspan(const u64 first, const u64 length = Limit<u32>::s_Max)const noexcept{
        if(first > Limit<u32>::s_Max / sizeof(T))
            return {};
        return GpuSpan(*this, length, first * sizeof(T));
    }


    [[nodiscard]] constexpr u32 size()const noexcept{ return count; }
    [[nodiscard]] constexpr u64 byteSize()const noexcept{ return static_cast<u64>(count) * static_cast<u64>(sizeof(T)); }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return count == 0u; }
    [[nodiscard]] constexpr b8 valid()const noexcept{ return slot != 0xffffffffu; }
};


template<typename T>
struct GpuPtr{
    using ValueType = T;

    u64 address = 0u;

    constexpr GpuPtr()noexcept = default;
    explicit constexpr GpuPtr(const u64 addr)noexcept : address(addr){}

    [[nodiscard]] constexpr b8 valid()const noexcept{ return address != 0u; }
    [[nodiscard]] constexpr u64 raw()const noexcept{ return address; }
    [[nodiscard]] constexpr GpuPtr<T> byteOffset(const u64 bytes)const noexcept{
        return GpuPtr<T>(address != 0u && bytes <= Limit<u64>::s_Max - address ? address + bytes : 0u);
    }
    [[nodiscard]] constexpr GpuPtr<T> offset(const u64 elements)const noexcept{
        return elements <= Limit<u64>::s_Max / sizeof(T) ? byteOffset(elements * sizeof(T)) : GpuPtr{};
    }
};
static_assert(sizeof(GpuPtr<u32>) == 8u && alignof(GpuPtr<u32>) == 8u, "GpuPtr<T> ABI mismatch");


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


template<typename T>
struct GpuTexture1D : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuRWTexture1D : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuTexture2DMS : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuTextureCubeArray : GpuSlotHandle{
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


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

