// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "type.h"
#include "assert.h"
#include "adhd_dispatch_profile.h"
#include "gpu_launch_range.h"
#include "span.h"
#include "string_view.h"
#include "atomic.h"
#include "hash_utils.h"
#include "overflow.h"
#include "termination.h"
#include "simplemath.h"
#include "simd/type.h"
#include "simd/convert_load.h"
#include "simd/convert_store.h"
#include "simd/vector_arithmetic.h"
#include "simd/vector_compare.h"
#include "simd/vector_exp_log.h"
#include "simd/vector_interp.h"
#include "simd/vector_reciprocal.h"
#include "simd/vector_rounding.h"
#include "simd/vector_select.h"
#include "simd/vector3.h"

#include <atomic>
#include <bit>
#include <coroutine>
#include <cstring>
#include <initializer_list>
#include <new>
#include <ranges>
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


template<typename ResourceT>
concept AdhdDualDispatchResource = requires(const ResourceT& resource){
    { resource.canRunCpu() } -> std::same_as<b8>;
    { resource.pendingUploadBytes() } -> std::same_as<u64>;
};

template<typename StorageT, typename T>
concept GpuBorrowedCpuStorage = std::ranges::borrowed_range<StorageT> && requires(StorageT& storage){
    Span<T>(storage.data(), storage.size());
};


template<typename GpuHandleT, typename T, typename ReadHandleT = GpuHandleT>
struct GpuDualResourceBase{
    GpuHandleT gpu{};
    Span<T> cpu{};

    constexpr GpuDualResourceBase()noexcept = default;
    constexpr GpuDualResourceBase(const GpuHandleT inGpu, const Span<T> inCpu)noexcept
        : gpu(inGpu)
        , cpu(inCpu)
    {}
    constexpr GpuDualResourceBase(const GpuHandleT inGpu, T* const inCpuData, const usize inCpuSize)noexcept
        : gpu(inGpu)
        , cpu(inCpuData, inCpuSize)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuDualResourceBase(const GpuHandleT inGpu, ContainerT& inCpuContainer)noexcept
        : gpu(inGpu)
        , cpu(inCpuContainer.data(), inCpuContainer.size())
    {}

    template<AdhdDualDispatchResource OwnerT>
    requires requires(OwnerT& owner, const OwnerT& state){
        { state.readCpu() } -> GpuBorrowedCpuStorage<const T>;
        { state.isGpuDirty() } -> std::same_as<b8>;
        { owner.acquireCpuRead() } -> GpuBorrowedCpuStorage<const T>;
        { owner.acquireCpuWrite(false) } -> GpuBorrowedCpuStorage<T>;
    }
    GpuDualResourceBase(const GpuHandleT inGpu, OwnerT& owner)noexcept
        : gpu(inGpu)
        , m_owner(&owner)
        , m_ops(&s_ops<OwnerT>)
    {}

    [[nodiscard]] constexpr b8 validGpu()const noexcept{ return gpu.valid(); }
    [[nodiscard]] constexpr b8 validCpu()const noexcept{ return cpuSnapshot().data() != nullptr; }
    [[nodiscard]] b8 canRunCpu()const noexcept{
        const Span<const T> snapshot = cpuSnapshot();
        if(!snapshot.data() || (m_ops && !m_ops->canRunCpu(m_owner)))
            return false;
        if constexpr(std::is_same_v<GpuHandleT, GpuSpan<T>>)
            return !validGpu() || gpu.count == snapshot.size();
        return true;
    }
    [[nodiscard]] b8 isGpuDirty()const noexcept{ return m_ops && m_ops->isGpuDirty(m_owner); }
    [[nodiscard]] u64 pendingUploadBytes()const noexcept{ return m_ops ? m_ops->pendingUploadBytes(m_owner) : 0u; }

    [[nodiscard]] constexpr Span<const T> acquireCpuRead()const{
        return m_ops ? m_ops->read(m_owner) : Span<const T>(cpu.data(), cpu.size());
    }
    [[nodiscard]] Span<T> acquireCpuWrite(const b8 overwriteAll)const{
        return m_ops ? m_ops->write(m_owner, overwriteAll) : cpu;
    }

    [[nodiscard]] const T& operator[](const usize index)const{ return acquireCpuRead()[index]; }
    [[nodiscard]] T& operator[](const usize index){ return acquireCpuWrite(false)[index]; }

    template<typename CmdT>
    [[nodiscard]] ReadHandleT acquireGpuRead(CmdT& cmd)const{
        return prepare<false, false>(cmd, false);
    }
    template<typename CmdT>
    [[nodiscard]] GpuHandleT acquireGpuWrite(CmdT& cmd, const b8 overwriteAll)const{
        return prepare<false, true>(cmd, overwriteAll);
    }
    template<typename PassT>
    [[nodiscard]] ReadHandleT prepareGraphRead(PassT& pass)const{
        return prepare<true, false>(pass, false);
    }
    template<typename PassT>
    [[nodiscard]] GpuHandleT prepareGraphWrite(PassT& pass, const b8 overwriteAll)const{
        return prepare<true, true>(pass, overwriteAll);
    }

    template<typename OwnerT>
    [[nodiscard]] OwnerT& ownerAs()const noexcept{
        if(m_ops != &s_ops<OwnerT>)
            TerminateInvariant();
        return *static_cast<OwnerT*>(m_owner);
    }

    [[nodiscard]] constexpr Span<const T> cpuSnapshot()const noexcept{
        return m_ops ? m_ops->snapshot(m_owner) : Span<const T>(cpu.data(), cpu.size());
    }

private:
    struct OwnerOps{
        b8 (*canRunCpu)(void*);
        b8 (*isGpuDirty)(void*);
        Span<const T> (*snapshot)(const void*);
        u64 (*pendingUploadBytes)(void*);
        Span<const T> (*read)(void*);
        Span<T> (*write)(void*, b8);
    };

    template<typename OwnerT>
    inline static constexpr OwnerOps s_ops{
        [](void* ptr){ return static_cast<OwnerT*>(ptr)->canRunCpu(); },
        [](void* ptr){ return static_cast<OwnerT*>(ptr)->isGpuDirty(); },
        [](const void* ptr){
            const auto& values = static_cast<const OwnerT*>(ptr)->readCpu();
            return Span<const T>(values.data(), values.size());
        },
        [](void* ptr){ return static_cast<OwnerT*>(ptr)->pendingUploadBytes(); },
        [](void* ptr){
            const auto& values = static_cast<OwnerT*>(ptr)->acquireCpuRead();
            return Span<const T>(values.data(), values.size());
        },
        [](void* ptr, const b8 overwriteAll){
            auto&& values = static_cast<OwnerT*>(ptr)->acquireCpuWrite(overwriteAll);
            return Span<T>(values.data(), values.size());
        },
    };

    template<b8 Graph, b8 Write, typename CmdT>
    [[nodiscard]] auto prepare(CmdT& cmd, const b8 overwriteAll)const{
        using HandleT = std::conditional_t<Write, GpuHandleT, ReadHandleT>;
        if(!m_ops){
            if constexpr(std::is_same_v<HandleT, GpuHandleT>)
                return gpu;
            else
                return HandleT(gpu.slot);
        }
        if constexpr(requires{ AdhdDualOwner(cmd, *this); }){
            auto& owner = AdhdDualOwner(cmd, *this);
            const auto acquired = [&](){
                if constexpr(Graph && Write)
                    return owner.prepareGraphWrite(cmd, overwriteAll);
                else if constexpr(Graph)
                    return owner.prepareGraphRead(cmd);
                else if constexpr(Write)
                    return owner.acquireGpuWrite(cmd, overwriteAll);
                else
                    return owner.acquireGpuRead(cmd);
            }();
            if constexpr(std::is_same_v<HandleT, GpuBuffer<T>>)
                return HandleT(acquired.slot);
            else
                return acquired;
        }
        else
            TerminateInvariant();
    }

    void* m_owner = nullptr;
    const OwnerOps* m_ops = nullptr;
};


template<typename T>
struct GpuDualSpan : GpuDualResourceBase<GpuSpan<T>, T>{
    using GpuDualResourceBase<GpuSpan<T>, T>::GpuDualResourceBase;

    [[nodiscard]] constexpr u32 size()const noexcept{
        return this->gpu.valid() ? this->gpu.count : static_cast<u32>(this->cpuSnapshot().size());
    }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return size() == 0u; }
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
struct GpuDualBuffer : GpuDualResourceBase<GpuBuffer<T>, T>{
    using GpuDualResourceBase<GpuBuffer<T>, T>::GpuDualResourceBase;

    [[nodiscard]] constexpr u32 size()const noexcept{
        return static_cast<u32>(this->cpuSnapshot().size());
    }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return size() == 0u; }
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

namespace GpuCpuFilterMode{
    enum Enum : u8{
        Point = 0u,
        Linear = 1u,
    };
};

namespace GpuCpuAddressMode{
    enum Enum : u8{
        Clamp = 0u,
        Wrap = 1u,
        Mirror = 2u,
        Border = 3u,
    };
};

namespace GpuCpuCompareOp{
    enum Enum : u8{
        Never = 0u,
        Less = 1u,
        Equal = 2u,
        LessEqual = 3u,
        Greater = 4u,
        NotEqual = 5u,
        GreaterEqual = 6u,
        Always = 7u,
    };
};

struct GpuCpuTextureMipLevel{
    u32 offsetTexels = 0u;
    u32 width = 0u;
    u32 height = 0u;
    u32 depthOrSlices = 1u;
    u32 rowPitchTexels = 0u;
    u32 slicePitchTexels = 0u;
};


struct GpuCpuSampler{
    GpuCpuFilterMode::Enum filter = GpuCpuFilterMode::Linear;
    GpuCpuAddressMode::Enum addressU = GpuCpuAddressMode::Clamp;
    GpuCpuAddressMode::Enum addressV = GpuCpuAddressMode::Clamp;
    GpuCpuAddressMode::Enum addressW = GpuCpuAddressMode::Clamp;
    GpuCpuFilterMode::Enum mipFilter = GpuCpuFilterMode::Linear;
    f32 mipLodBias = 0.0f;
    Float4U borderColor = Float4U(0.0f, 0.0f, 0.0f, 0.0f);
    u32 slot = 0xffffffffu;


    constexpr GpuCpuSampler()noexcept = default;
    constexpr GpuCpuSampler(const GpuSampler& s)noexcept
        : slot(s.slot)
    {}
    constexpr GpuCpuSampler(
        const GpuCpuFilterMode::Enum inFilter,
        const GpuCpuAddressMode::Enum inAddressU = GpuCpuAddressMode::Clamp,
        const GpuCpuAddressMode::Enum inAddressV = GpuCpuAddressMode::Clamp,
        const GpuCpuAddressMode::Enum inAddressW = GpuCpuAddressMode::Clamp,
        const Float4U inBorderColor = Float4U(0.0f, 0.0f, 0.0f, 0.0f),
        const f32 inMipLodBias = 0.0f,
        const u64 inSlot = 0xffffffffu,
        const GpuCpuFilterMode::Enum inMipFilter = GpuCpuFilterMode::Linear
    )noexcept
        : filter(inFilter)
        , addressU(inAddressU)
        , addressV(inAddressV)
        , addressW(inAddressW)
        , mipFilter(inMipFilter)
        , mipLodBias(inMipLodBias)
        , borderColor(inBorderColor)
        , slot(GpuSlotHandle::CheckedSlot(inSlot))
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return slot != 0xffffffffu; }
};

struct GpuCpuSamplerComparison{
    GpuCpuFilterMode::Enum filter = GpuCpuFilterMode::Linear;
    GpuCpuAddressMode::Enum addressU = GpuCpuAddressMode::Clamp;
    GpuCpuAddressMode::Enum addressV = GpuCpuAddressMode::Clamp;
    GpuCpuAddressMode::Enum addressW = GpuCpuAddressMode::Clamp;
    GpuCpuCompareOp::Enum compareOp = GpuCpuCompareOp::LessEqual;
    GpuCpuFilterMode::Enum mipFilter = GpuCpuFilterMode::Linear;
    f32 mipLodBias = 0.0f;
    Float4U borderColor = Float4U(0.0f, 0.0f, 0.0f, 0.0f);
    u32 slot = 0xffffffffu;


    constexpr GpuCpuSamplerComparison()noexcept = default;
    constexpr GpuCpuSamplerComparison(const GpuSamplerComparison& s)noexcept
        : slot(s.slot)
    {}
    constexpr GpuCpuSamplerComparison(
        const GpuCpuCompareOp::Enum inCompareOp,
        const GpuCpuFilterMode::Enum inFilter = GpuCpuFilterMode::Linear,
        const GpuCpuAddressMode::Enum inAddressU = GpuCpuAddressMode::Clamp,
        const GpuCpuAddressMode::Enum inAddressV = GpuCpuAddressMode::Clamp,
        const GpuCpuAddressMode::Enum inAddressW = GpuCpuAddressMode::Clamp,
        const Float4U inBorderColor = Float4U(0.0f, 0.0f, 0.0f, 0.0f),
        const f32 inMipLodBias = 0.0f,
        const u64 inSlot = 0xffffffffu,
        const GpuCpuFilterMode::Enum inMipFilter = GpuCpuFilterMode::Linear
    )noexcept
        : filter(inFilter)
        , addressU(inAddressU)
        , addressV(inAddressV)
        , addressW(inAddressW)
        , compareOp(inCompareOp)
        , mipFilter(inMipFilter)
        , mipLodBias(inMipLodBias)
        , borderColor(inBorderColor)
        , slot(GpuSlotHandle::CheckedSlot(inSlot))
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return slot != 0xffffffffu; }
};

static_assert(sizeof(GpuSampler) == 4u && sizeof(GpuSamplerComparison) == 4u);
static_assert(sizeof(GpuCpuSampler) == 32u && alignof(GpuCpuSampler) == 4u);
static_assert(sizeof(GpuCpuSamplerComparison) == 32u && alignof(GpuCpuSamplerComparison) == 4u);


struct GpuRawBuffer : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuRWRawBuffer : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuAccelStruct : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuDualRawBuffer : GpuDualResourceBase<GpuRWRawBuffer, u8, GpuRawBuffer>{
    using GpuDualResourceBase<GpuRWRawBuffer, u8, GpuRawBuffer>::GpuDualResourceBase;


    [[nodiscard]] constexpr GpuRawBuffer readOnlyGpu()const noexcept{ return GpuRawBuffer(gpu.slot); }
    [[nodiscard]] constexpr Span<const u8> readOnlyCpu()const{ return acquireCpuRead(); }
    [[nodiscard]] constexpr u32 sizeBytes()const noexcept{ return static_cast<u32>(cpuSnapshot().size()); }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return cpuSnapshot().empty() && !gpu.valid(); }
};

static_assert(sizeof(GpuDualSpan<u32>) == 48u && sizeof(GpuDualBuffer<u32>) == 40u && sizeof(GpuDualRawBuffer) == 40u);


struct GpuDualCoherenceState{
    enum State : u8{
        Synced = 0u,
        CpuAhead = 1u,
        GpuAhead = 2u,
    };


private:
    mutable Atomic<u8> m_state{ static_cast<u8>(Synced) };


public:
    constexpr GpuDualCoherenceState()noexcept = default;
    GpuDualCoherenceState(const GpuDualCoherenceState& other)noexcept
        : m_state(other.m_state.load(MemoryOrder::acquire))
    {}
    GpuDualCoherenceState& operator=(const GpuDualCoherenceState& other)noexcept{
        m_state.store(other.m_state.load(MemoryOrder::acquire), MemoryOrder::release);
        return *this;
    }
    GpuDualCoherenceState(GpuDualCoherenceState&& other)noexcept
        : m_state(other.m_state.load(MemoryOrder::acquire))
    {}
    GpuDualCoherenceState& operator=(GpuDualCoherenceState&& other)noexcept{
        m_state.store(other.m_state.load(MemoryOrder::acquire), MemoryOrder::release);
        return *this;
    }


    [[nodiscard]] b8 isSynced()const noexcept{
        return m_state.load(MemoryOrder::acquire) == static_cast<u8>(Synced);
    }
    [[nodiscard]] b8 isCpuAhead()const noexcept{
        return m_state.load(MemoryOrder::acquire) == static_cast<u8>(CpuAhead);
    }
    [[nodiscard]] b8 isGpuAhead()const noexcept{
        return m_state.load(MemoryOrder::acquire) == static_cast<u8>(GpuAhead);
    }
    void markSynced()const noexcept{
        m_state.store(static_cast<u8>(Synced), MemoryOrder::release);
    }
    void markCpuAhead()const noexcept{
        m_state.store(static_cast<u8>(CpuAhead), MemoryOrder::release);
    }
    void markGpuAhead()const noexcept{
        m_state.store(static_cast<u8>(GpuAhead), MemoryOrder::release);
    }
    [[nodiscard]] b8 consumeCpuAheadToSynced()const noexcept{
        u8 expected = static_cast<u8>(CpuAhead);
        return m_state.compare_exchange_strong(expected, static_cast<u8>(Synced), MemoryOrder::acq_rel, MemoryOrder::acquire);
    }
};


namespace GpuSpanDetail{
    template<typename ValueT>
    inline constexpr b8 s_IsFloatFilterableTexel =
        std::is_same_v<ValueT, f32>
        || std::is_same_v<ValueT, Float2U>
        || std::is_same_v<ValueT, Float3U>
        || std::is_same_v<ValueT, Float4U>
        || std::is_same_v<ValueT, Float4>
        || std::is_same_v<ValueT, Float16>
        || std::is_same_v<ValueT, Half2>
        || std::is_same_v<ValueT, Half3>
        || std::is_same_v<ValueT, Half4>;

    [[nodiscard]] constexpr u64 GridInvocationCount(const u32 x, const u32 y = 1u, const u32 z = 1u)noexcept{
        return TryMultiply<u64>(static_cast<u64>(x) * y, z).value_or(Limit<u64>::s_Max);
    }

    template<typename ParallelForFn, typename InvokeFn>
    inline void ForEachCpuGridIndex(ParallelForFn& forEachIndex, const u32 x, const u32 y, const u32 z, InvokeFn&& invoke){
        if(x == 0u || y == 0u || z == 0u)
            return;
        const u64 rows = static_cast<u64>(y) * z;
        if(rows == 1u){
            forEachIndex(x, [&](const u32 i){ invoke(i, 0u, 0u); });
            return;
        }

        const u32 maxRows = Limit<u32>::s_Max / x;
        if(rows <= maxRows){
            forEachIndex(x * static_cast<u32>(rows), [&](const u32 i){
                const u32 row = i / x;
                invoke(i % x, row % y, row / y);
            });
            return;
        }

        for(u64 first = 0u; first < rows; ){
            const u32 batchRows = rows - first > maxRows ? maxRows : static_cast<u32>(rows - first);
            forEachIndex(x * batchRows, [&, first](const u32 i){
                const u64 row = first + i / x;
                invoke(i % x, static_cast<u32>(row % y), static_cast<u32>(row / y));
            });
            first += batchRows;
        }
    }

    struct CpuCoroutineSlabArena final{
        static constexpr usize s_InitialSlabBytes = 65536u;
        static constexpr usize s_SlabAlign = 64u;

        u8* base = nullptr;
        usize capacity = 0u;
        usize used = 0u;
        usize peakNeeded = 0u;
        u32 depth = 0u;

        CpuCoroutineSlabArena()noexcept = default;
        ~CpuCoroutineSlabArena()noexcept{
            if(base){
                ::operator delete(base, std::align_val_t{ s_SlabAlign });
                base = nullptr;
            }
        }
        CpuCoroutineSlabArena(const CpuCoroutineSlabArena&) = delete;
        CpuCoroutineSlabArena& operator=(const CpuCoroutineSlabArena&) = delete;

        void beginWorkgroup()noexcept{
            if(depth++ == 0u){
                if(!base || peakNeeded > capacity){
                    const usize wanted = peakNeeded > s_InitialSlabBytes ? peakNeeded : s_InitialSlabBytes;
                    const usize nextCap = (wanted + (s_SlabAlign - 1u)) & ~(s_SlabAlign - 1u);
                    if(base)
                        ::operator delete(base, std::align_val_t{ s_SlabAlign });
                    base = static_cast<u8*>(::operator new(nextCap, std::align_val_t{ s_SlabAlign }, std::nothrow));
                    capacity = base ? nextCap : 0u;
                }
                used = 0u;
                peakNeeded = 0u;
            }
        }

        void endWorkgroup()noexcept{
            if(depth > 0u && --depth == 0u)
                used = 0u;
        }

        [[nodiscard]] void* allocate(const usize size){
            const usize alignedSize = (size + (s_SlabAlign - 1u)) & ~(s_SlabAlign - 1u);
            peakNeeded += alignedSize;
            if(depth > 0u && base && used + alignedSize <= capacity){
                void* const ptr = base + used;
                used += alignedSize;
                return ptr;
            }
            return ::operator new(size, std::align_val_t{ s_SlabAlign });
        }

        void deallocate(void* const ptr, const usize size)noexcept{
            if(!ptr)
                return;
            if(base){
                const usize ptrAddress = reinterpret_cast<usize>(ptr);
                const usize baseAddress = reinterpret_cast<usize>(base);
                if(ptrAddress >= baseAddress && ptrAddress - baseAddress < capacity){
                    const usize offset = ptrAddress - baseAddress;
                    const usize alignedSize = (size + (s_SlabAlign - 1u)) & ~(s_SlabAlign - 1u);
                    if(offset + alignedSize == used)
                        used = offset;
                    return;
                }
            }
            ::operator delete(ptr, size, std::align_val_t{ s_SlabAlign });
        }
    };

    [[nodiscard]] inline CpuCoroutineSlabArena& ThreadCoroutineSlab()noexcept{
        thread_local CpuCoroutineSlabArena s_Slab;
        return s_Slab;
    }

    struct CpuCoroutineSlabScope final{
        CpuCoroutineSlabArena& arena;

        CpuCoroutineSlabScope()noexcept
            : arena(ThreadCoroutineSlab())
        {
            arena.beginWorkgroup();
        }
        ~CpuCoroutineSlabScope()noexcept{
            arena.endWorkgroup();
        }
        CpuCoroutineSlabScope(const CpuCoroutineSlabScope&) = delete;
        CpuCoroutineSlabScope& operator=(const CpuCoroutineSlabScope&) = delete;
    };

    template<typename WaveMask>
    struct CpuWaveState final{
        WaveMask readyMask = 0u;
    };

    struct CpuWaveKey final{
        static constexpr u32 s_MaxDepth = 24u;
        u32 entries[s_MaxDepth]{};
        u8 depth = 0u;
        u32 overflowDepth = 0u;
        u64 overflowHash = s_Fnv64OffsetBasis;

        void reset()noexcept{
            depth = 0u;
            overflowDepth = 0u;
            overflowHash = s_Fnv64OffsetBasis;
        }

        [[nodiscard]] CpuWaveKey withSite(const u32 siteId)const noexcept{
            CpuWaveKey k = *this;
            if(k.depth < s_MaxDepth && k.overflowDepth == 0u){
                k.entries[k.depth] = siteId;
                ++k.depth;
            }
            else{
                ++k.overflowDepth;
                k.overflowHash = UpdateFnv64U32LittleEndian(k.overflowHash, siteId);
            }
            return k;
        }

        [[nodiscard]] bool operator==(const CpuWaveKey& rhs)const noexcept{
            if(depth != rhs.depth || overflowDepth != rhs.overflowDepth || overflowHash != rhs.overflowHash)
                return false;
            for(u8 i = 0u; i < depth; ++i){
                if(entries[i] != rhs.entries[i])
                    return false;
            }
            return true;
        }

        [[nodiscard]] bool operator<(const CpuWaveKey& rhs)const noexcept{
            const u8 n = (depth < rhs.depth) ? depth : rhs.depth;
            for(u8 i = 0u; i < n; ++i){
                if(entries[i] != rhs.entries[i])
                    return entries[i] < rhs.entries[i];
            }
            if(depth != rhs.depth)
                return depth < rhs.depth;
            if(overflowDepth != rhs.overflowDepth)
                return overflowDepth < rhs.overflowDepth;
            return overflowHash < rhs.overflowHash;
        }
    };

    struct CpuWaveScopeGuard final{
        CpuWaveKey& key;
        u8 prevDepth = 0u;
        u32 prevOverflowDepth = 0u;
        u64 prevOverflowHash = s_Fnv64OffsetBasis;

        CpuWaveScopeGuard(CpuWaveKey& inKey, const u32 siteId)noexcept
            : key(inKey)
            , prevDepth(inKey.depth)
            , prevOverflowDepth(inKey.overflowDepth)
            , prevOverflowHash(inKey.overflowHash)
        {
            if(key.depth < CpuWaveKey::s_MaxDepth && key.overflowDepth == 0u){
                key.entries[key.depth] = siteId;
                ++key.depth;
            }
            else{
                ++key.overflowDepth;
                key.overflowHash = UpdateFnv64U32LittleEndian(key.overflowHash, siteId);
            }
        }
        ~CpuWaveScopeGuard()noexcept{
            key.depth = prevDepth;
            key.overflowDepth = prevOverflowDepth;
            key.overflowHash = prevOverflowHash;
        }
        CpuWaveScopeGuard(const CpuWaveScopeGuard&) = delete;
        CpuWaveScopeGuard& operator=(const CpuWaveScopeGuard&) = delete;
    };

    struct CpuWaveLoopGuard final{
        CpuWaveKey& key;
        u8 prevDepth = 0u;
        u32 prevOverflowDepth = 0u;
        u64 prevOverflowHash = s_Fnv64OffsetBasis;
        u64 overflowBaseHash = s_Fnv64OffsetBasis;
        u32 overflowIter = 0u;
        u8 iterIndex = 0u;
        b8 hasEntryIter = false;

        CpuWaveLoopGuard(CpuWaveKey& inKey, const u32 siteId, const u32 initialIter = 0u)noexcept
            : key(inKey)
            , prevDepth(inKey.depth)
            , prevOverflowDepth(inKey.overflowDepth)
            , prevOverflowHash(inKey.overflowHash)
        {
            if(key.depth + 2u <= CpuWaveKey::s_MaxDepth && key.overflowDepth == 0u){
                key.entries[key.depth] = siteId;
                iterIndex = static_cast<u8>(key.depth + 1u);
                key.entries[iterIndex] = initialIter;
                key.depth = static_cast<u8>(key.depth + 2u);
                hasEntryIter = true;
            }
            else if(key.depth < CpuWaveKey::s_MaxDepth && key.overflowDepth == 0u){
                key.entries[key.depth] = siteId;
                ++key.depth;
                overflowBaseHash = key.overflowHash;
                overflowIter = initialIter;
                key.overflowDepth = 1u;
                key.overflowHash = UpdateFnv64U32LittleEndian(overflowBaseHash, overflowIter);
            }
            else{
                overflowBaseHash = UpdateFnv64U32LittleEndian(key.overflowHash, siteId);
                overflowIter = initialIter;
                key.overflowDepth += 2u;
                key.overflowHash = UpdateFnv64U32LittleEndian(overflowBaseHash, overflowIter);
            }
        }
        ~CpuWaveLoopGuard()noexcept{
            key.depth = prevDepth;
            key.overflowDepth = prevOverflowDepth;
            key.overflowHash = prevOverflowHash;
        }
        [[nodiscard]] b8 advanceAndContinue()noexcept{
            if(hasEntryIter)
                ++key.entries[iterIndex];
            else{
                ++overflowIter;
                key.overflowHash = UpdateFnv64U32LittleEndian(overflowBaseHash, overflowIter);
            }
            return true;
        }
        CpuWaveLoopGuard(const CpuWaveLoopGuard&) = delete;
        CpuWaveLoopGuard& operator=(const CpuWaveLoopGuard&) = delete;
    };

    template<typename WaveMask>
    struct CpuPromiseState;

    template<typename WaveMask>
    struct CpuActiveCoro final{
        void* rawHandle = nullptr;
        void (*resumeFn)(void*)noexcept = nullptr;
        bool (*doneFn)(void*)noexcept = nullptr;
        CpuPromiseState<WaveMask>* promiseState = nullptr;

        [[nodiscard]] b8 isRunnable()const noexcept{
            return rawHandle != nullptr && !doneFn(rawHandle) && promiseState->waitKind == 0u;
        }
        [[nodiscard]] b8 isWaiting(const u8 kind)const noexcept{
            return rawHandle != nullptr && !doneFn(rawHandle) && promiseState->waitKind == kind;
        }
        void resume()const noexcept{
            resumeFn(rawHandle);
        }
    };

    template<typename WaveMask>
    struct CpuPromiseState final{
        CpuActiveCoro<WaveMask> parent{};
        CpuActiveCoro<WaveMask>* activeSlot = nullptr;
        u8 waitKind = 0u;
        CpuWaveKey waitKey{};
        void* waitAwaiter = nullptr;
        void (*resolveWave)(void* const*, WaveMask)noexcept = nullptr;
    };

    template<typename WaveMask, typename PromiseT>
    [[nodiscard]] inline CpuActiveCoro<WaveMask> MakeActiveCoro(::std::coroutine_handle<PromiseT> h)noexcept{
        if(!h)
            return {};
        return CpuActiveCoro<WaveMask>{
            h.address(),
            [](void* const addr)noexcept{ ::std::coroutine_handle<PromiseT>::from_address(addr).resume(); },
            [](void* const addr)noexcept{ return ::std::coroutine_handle<PromiseT>::from_address(addr).done(); },
            &h.promise().__adhd_state
        };
    }

    struct CpuSlabPromiseAlloc{
        static void* operator new(const ::std::size_t size){
            return ThreadCoroutineSlab().allocate(size);
        }
        static void operator delete(void* const ptr, const ::std::size_t size)noexcept{
            ThreadCoroutineSlab().deallocate(ptr, size);
        }
    };

    template<typename WaveMask>
    struct CpuLaneTask final{
        struct promise_type final : CpuSlabPromiseAlloc{
            CpuPromiseState<WaveMask> __adhd_state{};

            CpuLaneTask get_return_object()noexcept{
                return CpuLaneTask{ ::std::coroutine_handle<promise_type>::from_promise(*this) };
            }
            ::std::suspend_always initial_suspend()const noexcept{ return {}; }
            ::std::suspend_always final_suspend()const noexcept{ return {}; }
            void return_void()const noexcept{}
            [[noreturn]] void unhandled_exception()const noexcept{ TerminateInvariant(); }
        };

        ::std::coroutine_handle<promise_type> handle{};
        constexpr CpuLaneTask()noexcept = default;
        explicit CpuLaneTask(::std::coroutine_handle<promise_type> h)noexcept : handle(h){}
        CpuLaneTask(CpuLaneTask&& o)noexcept : handle(o.handle){ o.handle = {}; }
        CpuLaneTask& operator=(CpuLaneTask&& o)noexcept{
            if(this != &o){
                if(handle) handle.destroy();
                handle = o.handle;
                o.handle = {};
            }
            return *this;
        }
        CpuLaneTask(const CpuLaneTask&) = delete;
        CpuLaneTask& operator=(const CpuLaneTask&) = delete;
        ~CpuLaneTask()noexcept{ if(handle) handle.destroy(); }

        [[nodiscard]] CpuActiveCoro<WaveMask> activeCoro()const noexcept{
            return MakeActiveCoro<WaveMask>(handle);
        }
    };

    template<typename WaveMask>
    struct CpuHelperFinalAwaiter final{
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        ::std::coroutine_handle<> await_suspend(::std::coroutine_handle<PromiseT> h)const noexcept{
            auto& s = h.promise().__adhd_state;
            const CpuActiveCoro<WaveMask> parent = s.parent;
            if(s.activeSlot)
                *s.activeSlot = parent;
            return parent.rawHandle ? ::std::coroutine_handle<>::from_address(parent.rawHandle) : ::std::noop_coroutine();
        }
        void await_resume()const noexcept{}
    };

    template<typename WaveMask>
    struct CpuHelperPromiseBase : CpuSlabPromiseAlloc{
        CpuPromiseState<WaveMask> __adhd_state{};

        ::std::suspend_always initial_suspend()const noexcept{ return {}; }
        CpuHelperFinalAwaiter<WaveMask> final_suspend()const noexcept{ return {}; }
        [[noreturn]] void unhandled_exception()const noexcept{ TerminateInvariant(); }
    };

    template<typename PromiseT, typename WaveMask>
    struct CpuHelperTaskBase{
        ::std::coroutine_handle<PromiseT> handle{};
        constexpr CpuHelperTaskBase()noexcept = default;
        explicit CpuHelperTaskBase(::std::coroutine_handle<PromiseT> h)noexcept : handle(h){}
        CpuHelperTaskBase(CpuHelperTaskBase&& o)noexcept : handle(o.handle){ o.handle = {}; }
        CpuHelperTaskBase& operator=(CpuHelperTaskBase&& o)noexcept{
            if(this != &o){
                if(handle) handle.destroy();
                handle = o.handle;
                o.handle = {};
            }
            return *this;
        }
        CpuHelperTaskBase(const CpuHelperTaskBase&) = delete;
        CpuHelperTaskBase& operator=(const CpuHelperTaskBase&) = delete;
        ~CpuHelperTaskBase()noexcept{ if(handle) handle.destroy(); }

        bool await_ready()const noexcept{ return false; }
        template<typename CallerPromiseT>
        ::std::coroutine_handle<PromiseT> await_suspend(::std::coroutine_handle<CallerPromiseT> caller)const noexcept{
            auto& hs = handle.promise().__adhd_state;
            hs.parent = MakeActiveCoro<WaveMask>(caller);
            hs.activeSlot = caller.promise().__adhd_state.activeSlot;
            if(hs.activeSlot)
                *hs.activeSlot = MakeActiveCoro<WaveMask>(handle);
            return handle;
        }
    };

    template<typename RetT, typename WaveMask>
    struct CpuHelperTask;

    template<typename RetT, typename WaveMask>
    struct CpuHelperPromise final : CpuHelperPromiseBase<WaveMask>{
        RetT value{};

        CpuHelperTask<RetT, WaveMask> get_return_object()noexcept;
        void return_value(RetT v)noexcept(std::is_nothrow_move_constructible_v<RetT>){ value = static_cast<RetT&&>(v); }
    };

    template<typename WaveMask>
    struct CpuHelperPromise<void, WaveMask> final : CpuHelperPromiseBase<WaveMask>{
        CpuHelperTask<void, WaveMask> get_return_object()noexcept;
        void return_void()const noexcept{}
    };

    template<typename RetT, typename WaveMask>
    struct CpuHelperTask final : CpuHelperTaskBase<CpuHelperPromise<RetT, WaveMask>, WaveMask>{
        using promise_type = CpuHelperPromise<RetT, WaveMask>;
        using CpuHelperTaskBase<promise_type, WaveMask>::CpuHelperTaskBase;

        RetT await_resume()noexcept(std::is_nothrow_move_constructible_v<RetT>){
            return static_cast<RetT&&>(this->handle.promise().value);
        }
    };

    template<typename WaveMask>
    struct CpuHelperTask<void, WaveMask> final : CpuHelperTaskBase<CpuHelperPromise<void, WaveMask>, WaveMask>{
        using promise_type = CpuHelperPromise<void, WaveMask>;
        using CpuHelperTaskBase<promise_type, WaveMask>::CpuHelperTaskBase;

        void await_resume()const noexcept{}
    };

    template<typename RetT, typename WaveMask>
    inline CpuHelperTask<RetT, WaveMask> CpuHelperPromise<RetT, WaveMask>::get_return_object()noexcept{
        return CpuHelperTask<RetT, WaveMask>{ ::std::coroutine_handle<CpuHelperPromise<RetT, WaveMask>>::from_promise(*this) };
    }

    template<typename WaveMask>
    inline CpuHelperTask<void, WaveMask> CpuHelperPromise<void, WaveMask>::get_return_object()noexcept{
        return CpuHelperTask<void, WaveMask>{ ::std::coroutine_handle<CpuHelperPromise<void, WaveMask>>::from_promise(*this) };
    }

    template<typename WaveMask>
    struct CpuBarrierAwaiter final{
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)const noexcept{
            auto& s = h.promise().__adhd_state;
            s.waitKind = 2u;
            s.waitKey.reset();
            s.waitAwaiter = nullptr;
            s.resolveWave = nullptr;
        }
        void await_resume()const noexcept{}
    };

    template<typename WaveMask>
    struct CpuFirstLaneAwaiter final{
        u32 lane; CpuWaveKey key; b8 result = false;
        static void Resolve(void* const* awaiters, const WaveMask readyMask)noexcept{
            const u32 first = static_cast<u32>(::std::countr_zero(readyMask));
            WaveMask wr = readyMask;
            while(wr != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(wr));
                wr &= ~(static_cast<WaveMask>(1u) << li);
                CpuFirstLaneAwaiter* a = static_cast<CpuFirstLaneAwaiter*>(awaiters[li]);
                a->result = (a->lane == first);
            }
        }
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)noexcept{
            auto& s = h.promise().__adhd_state;
            s.waitKind = 1u; s.waitKey = key; s.waitAwaiter = this; s.resolveWave = &Resolve;
        }
        b8 await_resume()const noexcept{ return result; }
    };

    template<typename WaveMask>
    [[nodiscard]] inline CpuFirstLaneAwaiter<WaveMask> WaveFirstLane(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key)noexcept{
        (void)w;
        return CpuFirstLaneAwaiter<WaveMask>{ lane, key };
    }

    template<int Mode, typename WaveMask>
    struct CpuWaveBoolAwaiter final{
        u32 lane; CpuWaveKey key; u8 pred; u32 resultU32 = 0u; b8 resultBool = false; UInt4 resultBallot = UInt4(0u, 0u, 0u, 0u);
        static void Resolve(void* const* awaiters, const WaveMask readyMask)noexcept{
            WaveMask trueMask = 0u;
            WaveMask m = readyMask;
            while(m != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(m));
                m &= ~(static_cast<WaveMask>(1u) << li);
                if(static_cast<const CpuWaveBoolAwaiter*>(awaiters[li])->pred != 0u)
                    trueMask |= (static_cast<WaveMask>(1u) << li);
            }
            WaveMask wr = readyMask;
            while(wr != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(wr));
                wr &= ~(static_cast<WaveMask>(1u) << li);
                CpuWaveBoolAwaiter* a = static_cast<CpuWaveBoolAwaiter*>(awaiters[li]);
                if constexpr(Mode == 0)
                    a->resultU32 = static_cast<u32>(::std::popcount(trueMask));
                else if constexpr(Mode == 1){
                    const WaveMask bm = (li == 0u) ? WaveMask(0u) : (trueMask & ((static_cast<WaveMask>(1u) << li) - static_cast<WaveMask>(1u)));
                    a->resultU32 = static_cast<u32>(::std::popcount(bm));
                }
                else if constexpr(Mode == 2)
                    a->resultBool = static_cast<b8>(trueMask == readyMask);
                else if constexpr(Mode == 3)
                    a->resultBool = static_cast<b8>(trueMask != 0u);
                else{
                    const u64 mask64 = static_cast<u64>(trueMask);
                    a->resultBallot = UInt4(
                        static_cast<u32>(mask64 & 0xffffffffull),
                        static_cast<u32>(mask64 >> 32u),
                        0u,
                        0u
                    );
                }
            }
        }
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)noexcept{
            (void)lane;
            auto& s = h.promise().__adhd_state;
            s.waitKind = 1u; s.waitKey = key; s.waitAwaiter = this; s.resolveWave = &Resolve;
        }
        auto await_resume()const noexcept{
            if constexpr(Mode == 0 || Mode == 1) return resultU32;
            else if constexpr(Mode == 4) return resultBallot;
            else return resultBool;
        }
    };

    template<int Mode, typename WaveMask>
    [[nodiscard]] inline CpuWaveBoolAwaiter<Mode, WaveMask> WaveBoolOp(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const bool pred)noexcept{
        (void)w;
        return CpuWaveBoolAwaiter<Mode, WaveMask>{ lane, key, pred ? u8(1u) : u8(0u) };
    }

    template<typename WaveMask, typename CleanT>
    struct CpuWaveReadFirstAwaiter final{
        CpuWaveKey key; CleanT val; CleanT result{};
        static void Resolve(void* const* awaiters, const WaveMask readyMask)noexcept{
            const u32 first = static_cast<u32>(::std::countr_zero(readyMask));
            const CleanT v = static_cast<const CpuWaveReadFirstAwaiter*>(awaiters[first])->val;
            WaveMask wr = readyMask;
            while(wr != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(wr));
                wr &= ~(static_cast<WaveMask>(1u) << li);
                static_cast<CpuWaveReadFirstAwaiter*>(awaiters[li])->result = v;
            }
        }
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)noexcept{
            auto& s = h.promise().__adhd_state;
            s.waitKind = 1u; s.waitKey = key; s.waitAwaiter = this; s.resolveWave = &Resolve;
        }
        CleanT await_resume()const noexcept{ return result; }
    };

    template<typename WaveMask, typename ValT>
    [[nodiscard]] inline CpuWaveReadFirstAwaiter<WaveMask, std::remove_cvref_t<ValT>> WaveReadFirst(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const ValT& val)noexcept{
        using CleanT = std::remove_cvref_t<ValT>;
        (void)w; (void)lane;
        return CpuWaveReadFirstAwaiter<WaveMask, CleanT>{ key, val };
    }

    template<u32 WaveSize, typename WaveMask, typename CleanT>
    struct CpuWaveReadAtAwaiter final{
        CpuWaveKey key; CleanT val; u32 targetLane; CleanT result{};
        static void Resolve(void* const* awaiters, const WaveMask readyMask)noexcept{
            WaveMask wr = readyMask;
            while(wr != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(wr));
                wr &= ~(static_cast<WaveMask>(1u) << li);
                CpuWaveReadAtAwaiter* a = static_cast<CpuWaveReadAtAwaiter*>(awaiters[li]);
                if(a->targetLane < WaveSize && (readyMask & (static_cast<WaveMask>(1u) << a->targetLane)) != 0u)
                    a->result = static_cast<const CpuWaveReadAtAwaiter*>(awaiters[a->targetLane])->val;
            }
        }
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)noexcept{
            auto& s = h.promise().__adhd_state;
            s.waitKind = 1u; s.waitKey = key; s.waitAwaiter = this; s.resolveWave = &Resolve;
        }
        CleanT await_resume()const noexcept{ return result; }
    };

    template<u32 WaveSize, typename WaveMask, typename ValT>
    [[nodiscard]] inline CpuWaveReadAtAwaiter<WaveSize, WaveMask, std::remove_cvref_t<ValT>> WaveReadAt(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const ValT& val, const u32 targetLane)noexcept{
        using CleanT = std::remove_cvref_t<ValT>;
        (void)w; (void)lane;
        return CpuWaveReadAtAwaiter<WaveSize, WaveMask, CleanT>{ key, val, targetLane };
    }

    template<u32 WaveSize, typename WaveMask, typename ValT>
    [[nodiscard]] inline CpuWaveReadAtAwaiter<WaveSize, WaveMask, std::remove_cvref_t<ValT>> QuadReadAcross(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const ValT& val, const u32 laneXorMask)noexcept{
        return WaveReadAt<WaveSize, WaveMask>(w, lane, key, val, lane ^ laneXorMask);
    }

    template<u32 WaveSize, typename WaveMask, typename ValT>
    [[nodiscard]] inline CpuWaveReadAtAwaiter<WaveSize, WaveMask, std::remove_cvref_t<ValT>> QuadReadLane(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const ValT& val, const u32 quadLane)noexcept{
        return WaveReadAt<WaveSize, WaveMask>(w, lane, key, val, (lane & ~3u) | (quadLane & 3u));
    }

    template<int Op, typename CleanT>
    inline void ApplyWaveCombine(CleanT& acc, const CleanT& cur)noexcept{
        const auto applyScalar = [](auto& a, const auto& b)noexcept{
            using S = std::remove_cvref_t<decltype(a)>;
            if constexpr(Op == 0 || Op == 5 || Op == 8) a = static_cast<S>(a + b);
            else if constexpr(Op == 1 || Op == 6 || Op == 9){ if(b < a) a = b; }
            else if constexpr(Op == 2 || Op == 7 || Op == 10){ if(b > a) a = b; }
            else if constexpr(Op == 3){ if constexpr(std::is_integral_v<S>) a = static_cast<S>(a | b); }
            else if constexpr(Op == 4){ if constexpr(std::is_integral_v<S>) a = static_cast<S>(a & b); }
            else if constexpr(Op == 11 || Op == 12) a = static_cast<S>(a * b);
            else if constexpr(Op == 13){ if constexpr(std::is_integral_v<S>) a = static_cast<S>(a ^ b); }
        };
        static_assert(Op >= 0 && Op <= 13, "Unsupported WaveCombine Op");
        if constexpr(std::is_same_v<CleanT, SIMDVectorSingle>){
            if constexpr(Op == 0) acc = VectorAdd(acc, cur);
            else if constexpr(Op == 1) acc = VectorMin(acc, cur);
            else if constexpr(Op == 2) acc = VectorMax(acc, cur);
            else if constexpr(Op == 3) acc = VectorOrInt(acc, cur);
            else if constexpr(Op == 4) acc = VectorAndInt(acc, cur);
            else if constexpr(Op == 5 || Op == 8) acc = VectorAddInt(acc, cur);
            else if constexpr(Op == 6) acc = VectorMinInt(acc, cur);
            else if constexpr(Op == 7) acc = VectorMaxInt(acc, cur);
            else if constexpr(Op == 9) acc = VectorMinUInt(acc, cur);
            else if constexpr(Op == 10) acc = VectorMaxUInt(acc, cur);
            else if constexpr(Op == 11) acc = VectorMultiply(acc, cur);
            else if constexpr(Op == 12) acc = VectorMultiplyInt(acc, cur);
            else if constexpr(Op == 13) acc = VectorXorInt(acc, cur);
        }
        else if constexpr(std::is_same_v<CleanT, SIMDVectorDouble>){
            if constexpr(Op == 0) acc = VectorDoubleAdd(acc, cur);
            else if constexpr(Op == 1) acc = VectorDoubleMin(acc, cur);
            else if constexpr(Op == 2) acc = VectorDoubleMax(acc, cur);
            else if constexpr(Op == 3) acc = VectorDoubleOrInt(acc, cur);
            else if constexpr(Op == 4) acc = VectorDoubleAndInt(acc, cur);
            else if constexpr(Op == 5 || Op == 8) acc = VectorDoubleAddInt(acc, cur);
            else if constexpr(Op == 6) acc = VectorDoubleMinInt(acc, cur);
            else if constexpr(Op == 7) acc = VectorDoubleMaxInt(acc, cur);
            else if constexpr(Op == 9) acc = VectorDoubleMinUInt(acc, cur);
            else if constexpr(Op == 10) acc = VectorDoubleMaxUInt(acc, cur);
            else if constexpr(Op == 11) acc = VectorDoubleMultiply(acc, cur);
            else if constexpr(Op == 12) acc = VectorDoubleMultiplyInt(acc, cur);
            else if constexpr(Op == 13) acc = VectorDoubleXorInt(acc, cur);
        }
        else if constexpr(requires{ acc.x; acc.y; }){
            applyScalar(acc.x, cur.x);
            applyScalar(acc.y, cur.y);
            if constexpr(requires{ acc.z; }) applyScalar(acc.z, cur.z);
            if constexpr(requires{ acc.w; }) applyScalar(acc.w, cur.w);
        }
        else{
            applyScalar(acc, cur);
        }
    }

    template<int Op, typename CleanT>
    [[nodiscard]] inline CleanT WavePrefixIdentity()noexcept{
        static_assert(Op >= 0 && Op <= 13, "Unsupported WaveCombine Op");
        if constexpr(Op == 0 || Op == 5 || Op == 8){
            if constexpr(std::is_same_v<CleanT, SIMDVectorSingle>) return VectorZero();
            else if constexpr(std::is_same_v<CleanT, SIMDVectorDouble>) return VectorDoubleZero();
            else return CleanT{};
        }
        else{
            if constexpr(std::is_same_v<CleanT, SIMDVectorSingle>){
                if constexpr(Op == 11) return VectorReplicate(1.0f);
                else return LoadInt(UInt4U(1u, 1u, 1u, 1u));
            }
            else if constexpr(std::is_same_v<CleanT, SIMDVectorDouble>){
                if constexpr(Op == 11) return VectorDoubleReplicate(1.0);
                else return VectorDoubleSetInt(1ull, 1ull, 1ull, 1ull);
            }
            else if constexpr(requires(CleanT c){ c.x; c.y; }){
                CleanT out{};
                out.x = static_cast<std::remove_cvref_t<decltype(out.x)>>(1);
                out.y = static_cast<std::remove_cvref_t<decltype(out.y)>>(1);
                if constexpr(requires{ out.z; }) out.z = static_cast<std::remove_cvref_t<decltype(out.z)>>(1);
                if constexpr(requires{ out.w; }) out.w = static_cast<std::remove_cvref_t<decltype(out.w)>>(1);
                return out;
            }
            else
                return static_cast<CleanT>(1);
        }
    }

    template<int Op, typename WaveMask, typename CleanT>
    struct CpuWaveReduceAwaiter final{
        CpuWaveKey key; CleanT val; CleanT result{};
        static void Resolve(void* const* awaiters, const WaveMask readyMask)noexcept{
            WaveMask m = readyMask;
            const u32 first = static_cast<u32>(::std::countr_zero(m));
            CleanT acc = static_cast<const CpuWaveReduceAwaiter*>(awaiters[first])->val;
            m &= ~(static_cast<WaveMask>(1u) << first);
            while(m != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(m));
                m &= ~(static_cast<WaveMask>(1u) << li);
                ApplyWaveCombine<Op>(acc, static_cast<const CpuWaveReduceAwaiter*>(awaiters[li])->val);
            }
            WaveMask wr = readyMask;
            while(wr != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(wr));
                wr &= ~(static_cast<WaveMask>(1u) << li);
                static_cast<CpuWaveReduceAwaiter*>(awaiters[li])->result = acc;
            }
        }
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)noexcept{
            auto& s = h.promise().__adhd_state;
            s.waitKind = 1u; s.waitKey = key; s.waitAwaiter = this; s.resolveWave = &Resolve;
        }
        CleanT await_resume()const noexcept{ return result; }
    };

    template<int Op, typename WaveMask, typename ValT>
    [[nodiscard]] inline CpuWaveReduceAwaiter<Op, WaveMask, std::remove_cvref_t<ValT>> WaveReduceOp(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const ValT& val)noexcept{
        using CleanT = std::remove_cvref_t<ValT>;
        (void)w; (void)lane;
        return CpuWaveReduceAwaiter<Op, WaveMask, CleanT>{ key, val };
    }

    template<int Op, typename WaveMask, typename CleanT>
    struct CpuWavePrefixAwaiter final{
        CpuWaveKey key; CleanT val; CleanT result{};
        static void Resolve(void* const* awaiters, const WaveMask readyMask)noexcept{
            CleanT acc = WavePrefixIdentity<Op, CleanT>();
            WaveMask m = readyMask;
            while(m != 0u){
                const u32 li = static_cast<u32>(::std::countr_zero(m));
                m &= ~(static_cast<WaveMask>(1u) << li);
                CpuWavePrefixAwaiter* a = static_cast<CpuWavePrefixAwaiter*>(awaiters[li]);
                a->result = acc;
                ApplyWaveCombine<Op>(acc, a->val);
            }
        }
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        void await_suspend(::std::coroutine_handle<PromiseT> h)noexcept{
            auto& s = h.promise().__adhd_state;
            s.waitKind = 1u; s.waitKey = key; s.waitAwaiter = this; s.resolveWave = &Resolve;
        }
        CleanT await_resume()const noexcept{ return result; }
    };

    template<int Op, typename WaveMask, typename ValT>
    [[nodiscard]] inline CpuWavePrefixAwaiter<Op, WaveMask, std::remove_cvref_t<ValT>> WavePrefixOp(CpuWaveState<WaveMask>& w, const u32 lane, const CpuWaveKey& key, const ValT& val)noexcept{
        using CleanT = std::remove_cvref_t<ValT>;
        (void)w; (void)lane;
        return CpuWavePrefixAwaiter<Op, WaveMask, CleanT>{ key, val };
    }

    template<typename WaveMask, u32 GroupLanes>
    struct CpuLaneTaskStorage final{
        static constexpr u32 s_InlineCap = 1024u;
        CpuLaneTask<WaveMask> inlineTasks[(GroupLanes <= s_InlineCap) ? GroupLanes : 1u]{};
        CpuLaneTask<WaveMask>* heapTasks = nullptr;

        CpuLaneTaskStorage()noexcept{
            if constexpr(GroupLanes > s_InlineCap)
                heapTasks = new(std::nothrow) CpuLaneTask<WaveMask>[GroupLanes]{};
        }
        ~CpuLaneTaskStorage()noexcept{ delete[] heapTasks; }
        CpuLaneTaskStorage(const CpuLaneTaskStorage&) = delete;
        CpuLaneTaskStorage& operator=(const CpuLaneTaskStorage&) = delete;

        [[nodiscard]] CpuLaneTask<WaveMask>* data()noexcept{
            if constexpr(GroupLanes > s_InlineCap)
                return heapTasks;
            else
                return inlineTasks;
        }
        [[nodiscard]] CpuLaneTask<WaveMask>& operator[](const u32 idx)noexcept{
            return data()[idx];
        }
    };

    template<u32 WaveSize, typename WaveMask>
    inline void RunCpuCoroutineWorkgroup(
        const u32 groupLanes,
        const bool usesWaveSync,
        CpuLaneTask<WaveMask>* const laneTasks,
        CpuWaveState<WaveMask>* const waves = nullptr
    )noexcept{
        struct ActiveCoroBuffer final{
            CpuActiveCoro<WaveMask> inlineStorage[1024u]{};
            CpuActiveCoro<WaveMask>* heapStorage = nullptr;
            CpuActiveCoro<WaveMask>* ptr = nullptr;

            explicit ActiveCoroBuffer(const u32 count)noexcept{
                if(count <= 1024u){
                    ptr = inlineStorage;
                }
                else{
                    heapStorage = new(std::nothrow) CpuActiveCoro<WaveMask>[count]{};
                    ptr = heapStorage;
                }
            }
            ~ActiveCoroBuffer()noexcept{ delete[] heapStorage; }
            ActiveCoroBuffer(const ActiveCoroBuffer&) = delete;
            ActiveCoroBuffer& operator=(const ActiveCoroBuffer&) = delete;
        };

        ActiveCoroBuffer activeBuf(groupLanes);
        CpuActiveCoro<WaveMask>* const active = activeBuf.ptr;
        if(!active || !laneTasks)
            return;
        for(u32 li = 0u; li < groupLanes; ++li){
            active[li] = laneTasks[li].activeCoro();
            if(active[li].promiseState)
                active[li].promiseState->activeSlot = &active[li];
        }
        if(usesWaveSync && waves){
            const u32 waveCount = (groupLanes + WaveSize - 1u) / WaveSize;
            while(true){
                b8 progressed = true;
                while(progressed){
                    progressed = false;
                    for(u32 li = 0u; li < groupLanes; ++li){
                        if(active[li].isRunnable()){
                            active[li].resume();
                            progressed = true;
                        }
                    }
                }
                b8 resolvedWave = false;
                for(u32 wi = 0u; wi < waveCount; ++wi){
                    const u32 base = wi * WaveSize;
                    const u32 end = (base + WaveSize < groupLanes) ? (base + WaveSize) : groupLanes;
                    b8 hasTargetKey = false;
                    CpuWaveKey targetKey{};
                    for(u32 li = base; li < end; ++li){
                        if(active[li].isWaiting(1u)){
                            const auto* s = active[li].promiseState;
                            if(!hasTargetKey || s->waitKey < targetKey){
                                targetKey = s->waitKey;
                                hasTargetKey = true;
                            }
                        }
                    }
                    if(hasTargetKey){
                        WaveMask mask = 0u;
                        void* waiters[WaveSize]{};
                        void (*resolveFn)(void* const*, WaveMask)noexcept = nullptr;
                        for(u32 li = base; li < end; ++li){
                            if(active[li].isWaiting(1u)){
                                auto* s = active[li].promiseState;
                                if(s->waitKey == targetKey){
                                    const u32 wl = li - base;
                                    mask |= (static_cast<WaveMask>(1u) << wl);
                                    waiters[wl] = s->waitAwaiter;
                                    if(!resolveFn)
                                        resolveFn = s->resolveWave;
                                    s->waitKind = 0u;
                                    s->waitKey.reset();
                                    s->waitAwaiter = nullptr;
                                    s->resolveWave = nullptr;
                                }
                            }
                        }
                        waves[wi].readyMask = mask;
                        if(resolveFn)
                            resolveFn(waiters, mask);
                        resolvedWave = true;
                    }
                }
                if(resolvedWave)
                    continue;
                b8 releasedBarrier = false;
                for(u32 li = 0u; li < groupLanes; ++li){
                    if(active[li].isWaiting(2u)){
                        active[li].promiseState->waitKind = 0u;
                        releasedBarrier = true;
                    }
                }
                if(!releasedBarrier)
                    break;
            }
        }
        else{
            b8 anyRunning = true;
            while(anyRunning){
                anyRunning = false;
                for(u32 li = 0u; li < groupLanes; ++li){
                    if(active[li].rawHandle && !active[li].doneFn(active[li].rawHandle)){
                        active[li].resume();
                        if(!active[li].doneFn(active[li].rawHandle))
                            anyRunning = true;
                    }
                }
            }
        }
    }

    [[nodiscard]] inline Span<u8> ResolveCpuRawSpan(const Span<u8> s)noexcept{ return s; }
    [[nodiscard]] inline Span<const u8> ResolveCpuRawSpan(const Span<const u8> s)noexcept{ return s; }
    [[nodiscard]] inline Span<const u8> ResolveCpuRawSpan(const GpuDualRawBuffer& b){ return b.acquireCpuRead(); }
    [[nodiscard]] inline Span<u8> ResolveCpuRawSpan(GpuDualRawBuffer& b){ return b.acquireCpuWrite(false); }
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<u8>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<const u8>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuDualRawBuffer>)
    [[nodiscard]] inline auto ResolveCpuRawSpan(ContainerT& v)noexcept{
        if constexpr(requires{ v.acquireCpuWrite(false); }){
            auto& cpu = v.acquireCpuWrite(false);
            return Span<u8>(cpu.data(), cpu.size());
        }
        else if constexpr(requires{ v.data(); v.size(); }){
            using ElemT = std::remove_pointer_t<decltype(v.data())>;
            if constexpr(std::is_const_v<ElemT>)
                return Span<const u8>(reinterpret_cast<const u8*>(v.data()), v.size() * sizeof(std::remove_cv_t<ElemT>));
            else
                return Span<u8>(reinterpret_cast<u8*>(v.data()), v.size() * sizeof(std::remove_cv_t<ElemT>));
        }
        else if constexpr(requires{ v.data.data(); v.data.size(); }){
            using ElemT = std::remove_pointer_t<decltype(v.data.data())>;
            return Span<ElemT>(v.data.data(), v.data.size());
        }
    }
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<u8>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<const u8>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuDualRawBuffer>)
    [[nodiscard]] inline auto ResolveCpuRawSpan(const ContainerT& v)noexcept{
        if constexpr(requires{ v.acquireCpuRead(); }){
            const auto& cpu = v.acquireCpuRead();
            return Span<const u8>(cpu.data(), cpu.size());
        }
        else if constexpr(requires{ v.data(); v.size(); }){
            using ElemT = std::remove_cv_t<std::remove_pointer_t<decltype(v.data())>>;
            return Span<const u8>(reinterpret_cast<const u8*>(v.data()), v.size() * sizeof(ElemT));
        }
        else if constexpr(requires{ v.data.data(); v.data.size(); }){
            using ElemT = std::remove_pointer_t<decltype(v.data.data())>;
            return Span<ElemT>(v.data.data(), v.data.size());
        }
    }

    template<typename ValueT>
    [[nodiscard]] inline SIMDVectorSingle LoadFilterFloatVec(const ValueT& v)noexcept{
        if constexpr(std::is_same_v<ValueT, Float16>)
            return VectorReplicate(static_cast<f32>(v));
        else if constexpr(std::is_same_v<ValueT, Half2> || std::is_same_v<ValueT, Half3> || std::is_same_v<ValueT, Half4>)
            return LoadHalf(v);
        else
            return LoadFloat(v);
    }

    template<typename ValueT>
    inline void StoreFilterFloatVec(const SIMDVectorSingle v, ValueT& out)noexcept{
        if constexpr(std::is_same_v<ValueT, Float16>){
            f32 s = 0.0f;
            StoreFloat(v, s);
            out = Float16(s);
        }
        else if constexpr(std::is_same_v<ValueT, Half2>){
            out = Half2::FromFloatVec(v);
        }
        else if constexpr(std::is_same_v<ValueT, Half3>){
            out = Half3::FromFloatVec(v);
        }
        else if constexpr(std::is_same_v<ValueT, Half4>){
            out = Half4::FromFloatVec(v);
        }
        else{
            StoreFloat(v, out);
        }
    }

    template<typename ValueT>
    [[nodiscard]] constexpr ValueT BorderTexelValue(const Float4U& borderColor)noexcept{
        if constexpr(std::is_same_v<ValueT, Float16>)
            return Float16(borderColor.x);
        else if constexpr(std::is_same_v<ValueT, Half2>)
            return Half2(Float16(borderColor.x), Float16(borderColor.y));
        else if constexpr(std::is_same_v<ValueT, Half3>)
            return Half3(Float16(borderColor.x), Float16(borderColor.y), Float16(borderColor.z));
        else if constexpr(std::is_same_v<ValueT, Half4>)
            return Half4(Float16(borderColor.x), Float16(borderColor.y), Float16(borderColor.z), Float16(borderColor.w));
        else if constexpr(std::is_same_v<ValueT, Float2U>)
            return Float2U(borderColor.x, borderColor.y);
        else if constexpr(std::is_same_v<ValueT, Float3U>)
            return Float3U(borderColor.x, borderColor.y, borderColor.z);
        else if constexpr(std::is_same_v<ValueT, Float4U>)
            return borderColor;
        else if constexpr(std::is_same_v<ValueT, Float4>)
            return Float4(borderColor.x, borderColor.y, borderColor.z, borderColor.w);
        else if constexpr(std::is_same_v<ValueT, f32>)
            return borderColor.x;
        else
            return ValueT{};
    }

    [[nodiscard]] constexpr b8 ApplyAddressMode1D(const i32 idx, const u32 dim, const GpuCpuAddressMode::Enum mode, u32& outCoord)noexcept{
        if(dim == 0u){
            outCoord = 0u;
            return false;
        }
        const i32 idim = static_cast<i32>(dim);
        switch(mode){
        case GpuCpuAddressMode::Clamp:
            outCoord = static_cast<u32>(idx < 0 ? 0 : (idx >= idim ? idim - 1 : idx));
            return true;
        case GpuCpuAddressMode::Wrap:{
            i32 m = idx % idim;
            if(m < 0)
                m += idim;
            outCoord = static_cast<u32>(m);
            return true;
        }
        case GpuCpuAddressMode::Mirror:{
            const i32 period = idim * 2;
            i32 m = idx % period;
            if(m < 0)
                m += period;
            if(m >= idim)
                m = period - 1 - m;
            outCoord = static_cast<u32>(m);
            return true;
        }
        case GpuCpuAddressMode::Border:
            if(idx < 0 || idx >= idim){
                outCoord = 0u;
                return false;
            }
            outCoord = static_cast<u32>(idx);
            return true;
        default:
            outCoord = static_cast<u32>(idx < 0 ? 0 : (idx >= idim ? idim - 1 : idx));
            return true;
        }
    }

    inline void ComputeLinearTexelCoords3D(
        const f32 u, const f32 v, const f32 w,
        const u32 width, const u32 height, const u32 depth,
        i32& outX0, i32& outY0, i32& outZ0,
        f32& outTx, f32& outTy, f32& outTz
    )noexcept{
        const SIMDVectorSingle uv = VectorSet(u, v, w, 0.0f);
        const SIMDVectorSingle dims = VectorSet(static_cast<f32>(width), static_cast<f32>(height), static_cast<f32>(depth), 1.0f);
        const SIMDVectorSingle scaled = VectorMultiplyAdd(uv, dims, VectorReplicate(-0.5f));
        const SIMDVectorSingle floored = VectorFloor(scaled);
        const SIMDVectorSingle frac = VectorSubtract(scaled, floored);
        Float3U coords{};
        Float3U fracs{};
        StoreFloat(floored, coords);
        StoreFloat(frac, fracs);
        outX0 = static_cast<i32>(coords.x);
        outY0 = static_cast<i32>(coords.y);
        outZ0 = static_cast<i32>(coords.z);
        outTx = fracs.x;
        outTy = fracs.y;
        outTz = fracs.z;
    }

    inline void ComputeNearestTexelCoords3D(
        const f32 u, const f32 v, const f32 w,
        const u32 width, const u32 height, const u32 depth,
        i32& outX0, i32& outY0, i32& outZ0
    )noexcept{
        const SIMDVectorSingle uv = VectorSet(u, v, w, 0.0f);
        const SIMDVectorSingle dims = VectorSet(static_cast<f32>(width), static_cast<f32>(height), static_cast<f32>(depth), 1.0f);
        const SIMDVectorSingle floored = VectorFloor(VectorMultiply(uv, dims));
        Float3U coords{};
        StoreFloat(floored, coords);
        outX0 = static_cast<i32>(coords.x);
        outY0 = static_cast<i32>(coords.y);
        outZ0 = static_cast<i32>(coords.z);
    }

    [[nodiscard]] inline SIMDVectorSingle ApplyCompareOp4(const GpuCpuCompareOp::Enum op, const SIMDVectorSingle cmpRef, const SIMDVectorSingle samples)noexcept{
        SIMDVectorSingle mask = VectorZero();
        switch(op){
        case GpuCpuCompareOp::Never:        return VectorZero();
        case GpuCpuCompareOp::Less:         mask = VectorLess(cmpRef, samples); break;
        case GpuCpuCompareOp::Equal:        mask = VectorEqual(cmpRef, samples); break;
        case GpuCpuCompareOp::LessEqual:    mask = VectorLessOrEqual(cmpRef, samples); break;
        case GpuCpuCompareOp::Greater:      mask = VectorGreater(cmpRef, samples); break;
        case GpuCpuCompareOp::NotEqual:     mask = VectorNotEqual(cmpRef, samples); break;
        case GpuCpuCompareOp::GreaterEqual: mask = VectorGreaterOrEqual(cmpRef, samples); break;
        case GpuCpuCompareOp::Always:       return VectorSplatOne();
        }
        return VectorSelect(VectorZero(), VectorSplatOne(), mask);
    }

    template<typename ValueT>
    [[nodiscard]] inline ValueT BilinearFilter(const ValueT& c00, const ValueT& c10, const ValueT& c01, const ValueT& c11, const f32 tx, const f32 ty)noexcept{
        const SIMDVectorSingle r0 = VectorLerp(LoadFilterFloatVec(c00), LoadFilterFloatVec(c10), tx);
        const SIMDVectorSingle r1 = VectorLerp(LoadFilterFloatVec(c01), LoadFilterFloatVec(c11), tx);
        ValueT out{};
        StoreFilterFloatVec(VectorLerp(r0, r1, ty), out);
        return out;
    }

    template<typename ValueT>
    [[nodiscard]] inline ValueT TrilinearFilter(
        const ValueT& c000, const ValueT& c100, const ValueT& c010, const ValueT& c110,
        const ValueT& c001, const ValueT& c101, const ValueT& c011, const ValueT& c111,
        const f32 tx, const f32 ty, const f32 tz
    )noexcept{
        const SIMDVectorSingle r00 = VectorLerp(LoadFilterFloatVec(c000), LoadFilterFloatVec(c100), tx);
        const SIMDVectorSingle r10 = VectorLerp(LoadFilterFloatVec(c010), LoadFilterFloatVec(c110), tx);
        const SIMDVectorSingle r01 = VectorLerp(LoadFilterFloatVec(c001), LoadFilterFloatVec(c101), tx);
        const SIMDVectorSingle r11 = VectorLerp(LoadFilterFloatVec(c011), LoadFilterFloatVec(c111), tx);
        const SIMDVectorSingle z0 = VectorLerp(r00, r10, ty);
        const SIMDVectorSingle z1 = VectorLerp(r01, r11, ty);
        ValueT out{};
        StoreFilterFloatVec(VectorLerp(z0, z1, tz), out);
        return out;
    }

    template<typename ValueT>
    [[nodiscard]] constexpr f32 ExtractFloatChannel0(const ValueT& v)noexcept{
        if constexpr(requires{ v.x; })
            return static_cast<f32>(v.x);
        else
            return static_cast<f32>(v);
    }

    template<u32 Channel, typename ValueT>
    [[nodiscard]] constexpr auto ExtractGatherChannel(const ValueT& v)noexcept{
        if constexpr(requires{ v.x; }){
            using ScalarT = std::remove_cvref_t<decltype(v.x)>;
            if constexpr(Channel == 0u)
                return v.x;
            else if constexpr(Channel == 1u){
                if constexpr(requires{ v.y; }) return v.y;
                else return ScalarT{};
            }
            else if constexpr(Channel == 2u){
                if constexpr(requires{ v.z; }) return v.z;
                else return ScalarT{};
            }
            else{
                if constexpr(requires{ v.w; }) return v.w;
                else return ScalarT{};
            }
        }
        else{
            if constexpr(Channel == 0u) return v;
            else return ValueT{};
        }
    }

    template<u32 Channel, typename ValueT>
    [[nodiscard]] constexpr auto PackGatherVec4(const ValueT& c01, const ValueT& c11, const ValueT& c10, const ValueT& c00)noexcept{
        const auto s01 = ExtractGatherChannel<Channel>(c01);
        const auto s11 = ExtractGatherChannel<Channel>(c11);
        const auto s10 = ExtractGatherChannel<Channel>(c10);
        const auto s00 = ExtractGatherChannel<Channel>(c00);
        using ScalarT = std::remove_cvref_t<decltype(s00)>;
        if constexpr(std::is_same_v<ValueT, Half4U>)
            return Half4U(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, Float16>)
            return Half4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, u32>)
            return UInt4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, i32>)
            return Int4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, u16>)
            return UShort4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, i16>)
            return Short4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, u8>)
            return UChar4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, i8>)
            return Char4(s01, s11, s10, s00);
        else
            return Float4(static_cast<f32>(s01), static_cast<f32>(s11), static_cast<f32>(s10), static_cast<f32>(s00));
    }

    template<typename CoordElemT>
    [[nodiscard]] constexpr u32 ClampCoordToU32(const CoordElemT v)noexcept{
        if constexpr(std::is_signed_v<CoordElemT>)
            return v <= CoordElemT{ 0 } ? 0u : static_cast<u32>(v);
        else
            return static_cast<u32>(v);
    }

    [[nodiscard]] constexpr u32 ComputeDefaultSlicePitchTexels(const u32 width, const u32 height, const u32 rowPitchTexels, const u32 slicePitchTexels)noexcept{
        if(slicePitchTexels != 0u)
            return slicePitchTexels;
        const u64 effectiveRowPitch = static_cast<u64>(rowPitchTexels != 0u ? rowPitchTexels : width);
        const u64 required = effectiveRowPitch * static_cast<u64>(height);
        if(required > static_cast<u64>(Limit<u32>::s_Max))
            return 0u;
        return static_cast<u32>(required);
    }

    template<typename ValueT, typename TexT, typename SampleMipFn>
    [[nodiscard]] inline ValueT SampleMipFiltered(
        const TexT& tex,
        const GpuCpuSampler& sampler,
        const f32 lod,
        SampleMipFn&& sampleSingleMip
    )noexcept{
        if(!tex.valid())
            return ValueT{};
        const u32 mCount = tex.mipCount();
        if(mCount <= 1u || lod <= 0.0f)
            return sampleSingleMip(tex.mipView(0u));
        const u32 maxMip = mCount - 1u;
        const f32 clampedLod = Min<f32>(lod, static_cast<f32>(maxMip));
        if constexpr(s_IsFloatFilterableTexel<ValueT>){
            if(sampler.mipFilter == GpuCpuFilterMode::Linear){
                const u32 m0 = static_cast<u32>(VectorGetX(VectorFloor(VectorReplicate(clampedLod))));
                const u32 m1 = Min<u32>(m0 + 1u, maxMip);
                const f32 frac = clampedLod - static_cast<f32>(m0);
                const ValueT v0 = sampleSingleMip(tex.mipView(m0));
                if(m0 == m1 || frac <= 0.0f)
                    return v0;
                const ValueT v1 = sampleSingleMip(tex.mipView(m1));
                ValueT out{};
                StoreFilterFloatVec(VectorLerp(LoadFilterFloatVec(v0), LoadFilterFloatVec(v1), frac), out);
                return out;
            }
        }
        const u32 nearestMip = Min<u32>(
            static_cast<u32>(VectorGetX(VectorFloor(VectorAdd(VectorReplicate(clampedLod), VectorReplicate(0.5f))))),
            maxMip
        );
        return sampleSingleMip(tex.mipView(nearestMip));
    }

    template<typename GradXT, typename GradYT>
    [[nodiscard]] inline f32 ComputeGradLod2D(const GradXT& ddx, const GradYT& ddy, const u32 width, const u32 height, const f32 mipLodBias)noexcept{
        const SIMDVectorSingle dims = VectorSet(static_cast<f32>(width), static_cast<f32>(height), 0.0f, 0.0f);
        const SIMDVectorSingle gx = VectorMultiply(VectorSet(static_cast<f32>(ddx.x), static_cast<f32>(ddx.y), 0.0f, 0.0f), dims);
        const SIMDVectorSingle gy = VectorMultiply(VectorSet(static_cast<f32>(ddy.x), static_cast<f32>(ddy.y), 0.0f, 0.0f), dims);
        const SIMDVectorSingle dots = VectorSet(VectorGetX(Vector3Dot(gx, gx)), VectorGetX(Vector3Dot(gy, gy)), 0.0f, 0.0f);
        const SIMDVectorSingle roots = VectorSqrt(dots);
        const f32 rho = VectorGetX(VectorMax(roots, VectorSplatY(roots)));
        return (rho > 0.0f) ? (VectorGetX(VectorLog2(VectorReplicate(rho))) + mipLodBias) : mipLodBias;
    }

    template<typename GradXT, typename GradYT>
    [[nodiscard]] inline f32 ComputeGradLod3D(const GradXT& ddx, const GradYT& ddy, const u32 width, const u32 height, const u32 depth, const f32 mipLodBias)noexcept{
        const SIMDVectorSingle dims = VectorSet(static_cast<f32>(width), static_cast<f32>(height), static_cast<f32>(depth), 0.0f);
        const SIMDVectorSingle gx = VectorMultiply(VectorSet(static_cast<f32>(ddx.x), static_cast<f32>(ddx.y), static_cast<f32>(ddx.z), 0.0f), dims);
        const SIMDVectorSingle gy = VectorMultiply(VectorSet(static_cast<f32>(ddy.x), static_cast<f32>(ddy.y), static_cast<f32>(ddy.z), 0.0f), dims);
        const SIMDVectorSingle dots = VectorSet(VectorGetX(Vector3Dot(gx, gx)), VectorGetX(Vector3Dot(gy, gy)), 0.0f, 0.0f);
        const SIMDVectorSingle roots = VectorSqrt(dots);
        const f32 rho = VectorGetX(VectorMax(roots, VectorSplatY(roots)));
        return (rho > 0.0f) ? (VectorGetX(VectorLog2(VectorReplicate(rho))) + mipLodBias) : mipLodBias;
    }

    template<typename Derived, typename T>
    struct GpuCpuTextureOpsBase{
        using ValueT = std::remove_const_t<T>;


    private:
        [[nodiscard]] constexpr const Derived& self()const noexcept{ return *static_cast<const Derived*>(this); }

        template<typename CoordT>
        [[nodiscard]] constexpr T* resolveTexelPtr(const CoordT& coord)const noexcept{
            if(!self().valid())
                return nullptr;
            const usize idx = self().indexOfCoord(coord);
            return (idx < self().texels.size()) ? (self().texels.data() + idx) : nullptr;
        }

        [[nodiscard]] static T& fallbackTexel()noexcept{
            thread_local ValueT s_Fallback{};
            s_Fallback = ValueT{};
            return s_Fallback;
        }


    public:
        template<typename CoordT>
        [[nodiscard]] T& operator[](const CoordT& coord)const noexcept{
            if(T* const p = resolveTexelPtr(coord))
                return *p;
            return fallbackTexel();
        }

        template<typename CoordT>
        [[nodiscard]] constexpr ValueT load(const CoordT& coord)const noexcept{
            if(T* const p = resolveTexelPtr(coord))
                return *p;
            return ValueT{};
        }

        template<typename CoordT>
        [[nodiscard]] constexpr ValueT loadUniform(const CoordT& coord)const noexcept{
            return load(coord);
        }

        template<typename CoordT, typename AssignT>
        constexpr void store(const CoordT& coord, const AssignT& value)const noexcept requires (!std::is_const_v<T>){
            if(T* const p = resolveTexelPtr(coord))
                *p = static_cast<T>(value);
        }

        template<typename CoordT, typename AssignT>
        constexpr void storeUniform(const CoordT& coord, const AssignT& value)const noexcept requires (!std::is_const_v<T>){
            store(coord, value);
        }

        template<typename CoordT> ValueT atomicAdd(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<T> || std::is_same_v<T, f32>)){
            T* const p = resolveTexelPtr(coord);
            if(!p)
                return ValueT{};
            ::std::atomic_ref<T> ref(*p);
            if constexpr(std::is_integral_v<T>)
                return ref.fetch_add(value);
            else{
                ValueT prev = ref.load();
                while(!ref.compare_exchange_weak(prev, prev + value)){}
                return prev;
            }
        }
        template<typename CoordT> ValueT atomicAnd(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){
            T* const p = resolveTexelPtr(coord);
            return p ? ::std::atomic_ref<T>(*p).fetch_and(value) : ValueT{};
        }
        template<typename CoordT> ValueT atomicOr(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){
            T* const p = resolveTexelPtr(coord);
            return p ? ::std::atomic_ref<T>(*p).fetch_or(value) : ValueT{};
        }
        template<typename CoordT> ValueT atomicXor(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){
            T* const p = resolveTexelPtr(coord);
            return p ? ::std::atomic_ref<T>(*p).fetch_xor(value) : ValueT{};
        }
        template<typename CoordT> ValueT atomicExchange(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<T> || std::is_same_v<T, f32>)){
            T* const p = resolveTexelPtr(coord);
            return p ? ::std::atomic_ref<T>(*p).exchange(value) : ValueT{};
        }
        template<typename CoordT> ValueT atomicMin(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<T> || std::is_same_v<T, f32>)){
            T* const p = resolveTexelPtr(coord);
            if(!p)
                return ValueT{};
            ::std::atomic_ref<T> ref(*p);
            ValueT prev = ref.load();
            while(value < prev && !ref.compare_exchange_weak(prev, value)){}
            return prev;
        }
        template<typename CoordT> ValueT atomicMax(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<T> || std::is_same_v<T, f32>)){
            T* const p = resolveTexelPtr(coord);
            if(!p)
                return ValueT{};
            ::std::atomic_ref<T> ref(*p);
            ValueT prev = ref.load();
            while(value > prev && !ref.compare_exchange_weak(prev, value)){}
            return prev;
        }
        template<typename CoordT> ValueT atomicCompareExchange(const CoordT& coord, const ValueT compareValue, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){
            T* const p = resolveTexelPtr(coord);
            if(!p)
                return ValueT{};
            ValueT expected = compareValue;
            ::std::atomic_ref<T>(*p).compare_exchange_strong(expected, value);
            return expected;
        }
    };
};


template<typename T>
struct GpuCpuConstant{
    const T* value = nullptr;


    constexpr GpuCpuConstant()noexcept = default;
    constexpr GpuCpuConstant(const T& inVal)noexcept
        : value(&inVal)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return value != nullptr; }
    [[nodiscard]] constexpr T load()const noexcept{ return value ? *value : T{}; }
    [[nodiscard]] constexpr T loadUniform()const noexcept{ return load(); }
};


struct GpuCpuRawBuffer{
    Span<const u8> data{};


    constexpr GpuCpuRawBuffer()noexcept = default;
    constexpr GpuCpuRawBuffer(const Span<const u8> inData)noexcept
        : data(inData)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuRawBuffer>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<const u8>>)
        && requires(const ContainerT& c){ GpuSpanDetail::ResolveCpuRawSpan(c); }
    constexpr GpuCpuRawBuffer(const ContainerT& c)noexcept
        : data(GpuSpanDetail::ResolveCpuRawSpan(c))
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return data.data() != nullptr; }
    [[nodiscard]] constexpr u32 sizeBytes()const noexcept{ return static_cast<u32>(data.size()); }

    template<typename ElemT>
    [[nodiscard]] ElemT load(const u32 byteOffset)const noexcept{
        ElemT v{};
        if(data.data() != nullptr && static_cast<usize>(byteOffset) + sizeof(ElemT) <= data.size())
            ::std::memcpy(&v, data.data() + byteOffset, sizeof(ElemT));
        return v;
    }
    template<typename ElemT>
    [[nodiscard]] ElemT loadUniform(const u32 byteOffset)const noexcept{ return load<ElemT>(byteOffset); }
    [[nodiscard]] u32 loadU32(const u32 byteOffset)const noexcept{ return load<u32>(byteOffset); }
    [[nodiscard]] u32 loadU32Uniform(const u32 byteOffset)const noexcept{ return load<u32>(byteOffset); }
    [[nodiscard]] UInt2U loadU32x2(const u32 byteOffset)const noexcept{ return load<UInt2U>(byteOffset); }
    [[nodiscard]] UInt2U loadU32x2Uniform(const u32 byteOffset)const noexcept{ return loadU32x2(byteOffset); }
    [[nodiscard]] UInt3U loadU32x3(const u32 byteOffset)const noexcept{ return load<UInt3U>(byteOffset); }
    [[nodiscard]] UInt3U loadU32x3Uniform(const u32 byteOffset)const noexcept{ return loadU32x3(byteOffset); }
    [[nodiscard]] UInt4 loadU32x4(const u32 byteOffset)const noexcept{
        const UInt4U u = load<UInt4U>(byteOffset);
        return UInt4(u.x, u.y, u.z, u.w);
    }
    [[nodiscard]] UInt4 loadU32x4Uniform(const u32 byteOffset)const noexcept{ return loadU32x4(byteOffset); }
};


struct GpuCpuRWRawBuffer{
    Span<u8> data{};
    bool isParallel = false;


    constexpr GpuCpuRWRawBuffer()noexcept = default;
    constexpr GpuCpuRWRawBuffer(const Span<u8> inData, const bool inParallel = false)noexcept
        : data(inData)
        , isParallel(inParallel)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuRWRawBuffer>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<u8>>)
        && requires(ContainerT& c){
            { GpuSpanDetail::ResolveCpuRawSpan(c) } -> std::convertible_to<Span<u8>>;
        }
    constexpr GpuCpuRWRawBuffer(ContainerT& c, const bool inParallel = false)noexcept
        : data(GpuSpanDetail::ResolveCpuRawSpan(c))
        , isParallel(inParallel)
    {}


    [[nodiscard]] constexpr operator GpuCpuRawBuffer()const noexcept{
        return GpuCpuRawBuffer(Span<const u8>(data.data(), data.size()));
    }
    [[nodiscard]] constexpr b8 valid()const noexcept{ return data.data() != nullptr; }
    [[nodiscard]] constexpr u32 sizeBytes()const noexcept{ return static_cast<u32>(data.size()); }

    template<typename ElemT>
    [[nodiscard]] ElemT load(const u32 byteOffset)const noexcept{
        ElemT v{};
        if(data.data() != nullptr && static_cast<usize>(byteOffset) + sizeof(ElemT) <= data.size())
            ::std::memcpy(&v, data.data() + byteOffset, sizeof(ElemT));
        return v;
    }
    template<typename ElemT> [[nodiscard]] ElemT loadUniform(const u32 byteOffset)const noexcept{ return load<ElemT>(byteOffset); }
    [[nodiscard]] u32 loadU32(const u32 byteOffset)const noexcept{ return load<u32>(byteOffset); }
    [[nodiscard]] u32 loadU32Uniform(const u32 byteOffset)const noexcept{ return load<u32>(byteOffset); }
    [[nodiscard]] UInt2U loadU32x2(const u32 byteOffset)const noexcept{ return load<UInt2U>(byteOffset); }
    [[nodiscard]] UInt2U loadU32x2Uniform(const u32 byteOffset)const noexcept{ return loadU32x2(byteOffset); }
    [[nodiscard]] UInt3U loadU32x3(const u32 byteOffset)const noexcept{ return load<UInt3U>(byteOffset); }
    [[nodiscard]] UInt3U loadU32x3Uniform(const u32 byteOffset)const noexcept{ return loadU32x3(byteOffset); }
    [[nodiscard]] UInt4 loadU32x4(const u32 byteOffset)const noexcept{
        const UInt4U u = load<UInt4U>(byteOffset);
        return UInt4(u.x, u.y, u.z, u.w);
    }
    [[nodiscard]] UInt4 loadU32x4Uniform(const u32 byteOffset)const noexcept{ return loadU32x4(byteOffset); }

    template<typename ElemT>
    void store(const u32 byteOffset, const ElemT& v)const noexcept{
        if(data.data() != nullptr && static_cast<usize>(byteOffset) + sizeof(ElemT) <= data.size())
            ::std::memcpy(data.data() + byteOffset, &v, sizeof(ElemT));
    }
    template<typename ElemT> void storeUniform(const u32 byteOffset, const ElemT& v)const noexcept{ store<ElemT>(byteOffset, v); }
    void storeU32(const u32 byteOffset, const u32 v)const noexcept{ store<u32>(byteOffset, v); }
    void storeU32Uniform(const u32 byteOffset, const u32 v)const noexcept{ storeU32(byteOffset, v); }
    void storeU32x2(const u32 byteOffset, const UInt2U& v)const noexcept{ store<UInt2U>(byteOffset, v); }
    void storeU32x2Uniform(const u32 byteOffset, const UInt2U& v)const noexcept{ storeU32x2(byteOffset, v); }
    void storeU32x3(const u32 byteOffset, const UInt3U& v)const noexcept{ store<UInt3U>(byteOffset, v); }
    void storeU32x3Uniform(const u32 byteOffset, const UInt3U& v)const noexcept{ storeU32x3(byteOffset, v); }
    void storeU32x4(const u32 byteOffset, const UInt4& v)const noexcept{
        store<UInt4U>(byteOffset, UInt4U(v.x, v.y, v.z, v.w));
    }
    void storeU32x4Uniform(const u32 byteOffset, const UInt4& v)const noexcept{ storeU32x4(byteOffset, v); }
    void storeU32x4(const u32 byteOffset, const UInt4U& v)const noexcept{ store<UInt4U>(byteOffset, v); }
    void storeU32x4Uniform(const u32 byteOffset, const UInt4U& v)const noexcept{ storeU32x4(byteOffset, v); }

    template<typename WordT>
    [[nodiscard]] u8* alignedBytePtr(const u32 byteOffset)const noexcept{
        constexpr usize s_ReqAlign = (alignof(WordT) > ::std::atomic_ref<WordT>::required_alignment)
            ? alignof(WordT) : ::std::atomic_ref<WordT>::required_alignment;
        if(data.data() == nullptr || static_cast<usize>(byteOffset) + sizeof(WordT) > data.size()
            || (reinterpret_cast<usize>(data.data() + byteOffset) & (s_ReqAlign - 1u)) != 0u)
            return nullptr;
        return data.data() + byteOffset;
    }

    template<typename WordT, typename ParallelFn, typename SeqFn>
    [[nodiscard]] WordT applyAtomicOp(const u32 byteOffset, ParallelFn&& parallelFn, SeqFn&& seqFn)const noexcept{
        u8* const bytes = alignedBytePtr<WordT>(byteOffset);
        if(!bytes)
            return WordT{};
        if(isParallel)
            return parallelFn(*reinterpret_cast<WordT*>(bytes));
        WordT value{};
        ::std::memcpy(&value, bytes, sizeof(WordT));
        const WordT prev = value;
        seqFn(value);
        ::std::memcpy(bytes, &value, sizeof(WordT));
        return prev;
    }

    u32 atomicAdd(const u32 off, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ return ::std::atomic_ref<u32>(r).fetch_add(v); }, [&](u32& r){ r += v; }); }
    u32 atomicMin(const u32 off, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ ::std::atomic_ref<u32> ar(r); u32 p = ar.load(); while(v < p && !ar.compare_exchange_weak(p, v)){} return p; }, [&](u32& r){ if(v < r) r = v; }); }
    u32 atomicMax(const u32 off, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ ::std::atomic_ref<u32> ar(r); u32 p = ar.load(); while(v > p && !ar.compare_exchange_weak(p, v)){} return p; }, [&](u32& r){ if(v > r) r = v; }); }
    u32 atomicAnd(const u32 off, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ return ::std::atomic_ref<u32>(r).fetch_and(v); }, [&](u32& r){ r &= v; }); }
    u32 atomicOr(const u32 off, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ return ::std::atomic_ref<u32>(r).fetch_or(v); }, [&](u32& r){ r |= v; }); }
    u32 atomicXor(const u32 off, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ return ::std::atomic_ref<u32>(r).fetch_xor(v); }, [&](u32& r){ r ^= v; }); }
    u32 atomicExchange(const u32 off, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ return ::std::atomic_ref<u32>(r).exchange(v); }, [&](u32& r){ r = v; }); }
    u32 atomicCompareExchange(const u32 off, const u32 cmp, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ u32 e = cmp; ::std::atomic_ref<u32>(r).compare_exchange_strong(e, v); return e; }, [&](u32& r){ if(r == cmp) r = v; }); }

    u64 atomicAdd64(const u32 off, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ return ::std::atomic_ref<u64>(r).fetch_add(v); }, [&](u64& r){ r += v; }); }
    u64 atomicMin64(const u32 off, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ ::std::atomic_ref<u64> ar(r); u64 p = ar.load(); while(v < p && !ar.compare_exchange_weak(p, v)){} return p; }, [&](u64& r){ if(v < r) r = v; }); }
    u64 atomicMax64(const u32 off, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ ::std::atomic_ref<u64> ar(r); u64 p = ar.load(); while(v > p && !ar.compare_exchange_weak(p, v)){} return p; }, [&](u64& r){ if(v > r) r = v; }); }
    u64 atomicAnd64(const u32 off, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ return ::std::atomic_ref<u64>(r).fetch_and(v); }, [&](u64& r){ r &= v; }); }
    u64 atomicOr64(const u32 off, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ return ::std::atomic_ref<u64>(r).fetch_or(v); }, [&](u64& r){ r |= v; }); }
    u64 atomicXor64(const u32 off, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ return ::std::atomic_ref<u64>(r).fetch_xor(v); }, [&](u64& r){ r ^= v; }); }
    u64 atomicExchange64(const u32 off, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ return ::std::atomic_ref<u64>(r).exchange(v); }, [&](u64& r){ r = v; }); }
    u64 atomicCompareExchange64(const u32 off, const u64 cmp, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ u64 e = cmp; ::std::atomic_ref<u64>(r).compare_exchange_strong(e, v); return e; }, [&](u64& r){ if(r == cmp) r = v; }); }

    f32 atomicAddF32(const u32 off, const f32 v)const noexcept{ return applyAtomicOp<f32>(off, [&](f32& r){ ::std::atomic_ref<f32> ar(r); f32 p = ar.load(); while(!ar.compare_exchange_weak(p, p + v)){} return p; }, [&](f32& r){ r += v; }); }
    f32 atomicMinF32(const u32 off, const f32 v)const noexcept{ return applyAtomicOp<f32>(off, [&](f32& r){ ::std::atomic_ref<f32> ar(r); f32 p = ar.load(); while(v < p && !ar.compare_exchange_weak(p, v)){} return p; }, [&](f32& r){ if(v < r) r = v; }); }
    f32 atomicMaxF32(const u32 off, const f32 v)const noexcept{ return applyAtomicOp<f32>(off, [&](f32& r){ ::std::atomic_ref<f32> ar(r); f32 p = ar.load(); while(v > p && !ar.compare_exchange_weak(p, v)){} return p; }, [&](f32& r){ if(v > r) r = v; }); }
    f32 atomicCompareExchangeF32(const u32 off, const f32 cmp, const f32 v)const noexcept{ return applyAtomicOp<f32>(off, [&](f32& r){ f32 e = cmp; ::std::atomic_ref<f32>(r).compare_exchange_strong(e, v); return e; }, [&](f32& r){ if(::std::bit_cast<u32>(r) == ::std::bit_cast<u32>(cmp)) r = v; }); }
};


template<typename T>
struct GpuCpuTexture2D : GpuSpanDetail::GpuCpuTextureOpsBase<GpuCpuTexture2D<T>, T>{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    Span<const GpuCpuTextureMipLevel> mipLevels{};
    u32 width = 0u;
    u32 height = 0u;
    u32 rowPitchTexels = 0u;


    constexpr GpuCpuTexture2D()noexcept = default;
    constexpr GpuCpuTexture2D(const Span<T> inTexels, const u32 inWidth, const u32 inHeight, const u32 inRowPitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inTexels)
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    constexpr GpuCpuTexture2D(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inRowPitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth) * static_cast<usize>(inHeight))
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture2D<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture2D(ContainerT& inContainer, const u32 inWidth, const u32 inHeight, const u32 inRowPitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inContainer.data(), inContainer.size())
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture2D(const GpuCpuTexture2D<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , mipLevels(mutableTex.mipLevels)
        , width(mutableTex.width)
        , height(mutableTex.height)
        , rowPitchTexels(mutableTex.rowPitchTexels)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        if(texels.data() == nullptr || width == 0u || height == 0u || rowPitchTexels < width)
            return false;
        const usize required = static_cast<usize>(height - 1u) * static_cast<usize>(rowPitchTexels) + static_cast<usize>(width);
        return texels.size() >= required;
    }
    [[nodiscard]] constexpr u32 mipCount()const noexcept{
        return mipLevels.empty() ? (valid() ? 1u : 0u) : static_cast<u32>(mipLevels.size());
    }
    [[nodiscard]] constexpr UInt2U getDimensions()const noexcept{
        return UInt2U(width, height);
    }
    [[nodiscard]] constexpr UInt2U getDimensions(const u32 mip)const noexcept{
        if(mipLevels.empty())
            return UInt2U(width, height);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        return UInt2U(mipLevels[cm].width, mipLevels[cm].height);
    }
    [[nodiscard]] GpuCpuTexture2D<T> mipView(const u32 mip)const noexcept{
        if(!valid())
            return GpuCpuTexture2D<T>{};
        if(mipLevels.empty())
            return GpuCpuTexture2D<T>(texels, width, height, rowPitchTexels);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        const GpuCpuTextureMipLevel& lvl = mipLevels[cm];
        if(static_cast<usize>(lvl.offsetTexels) >= texels.size() || lvl.width == 0u || lvl.height == 0u)
            return GpuCpuTexture2D<T>{};
        const u32 pitch = lvl.rowPitchTexels != 0u ? lvl.rowPitchTexels : lvl.width;
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTexture2D<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width, lvl.height, pitch);
    }
    template<typename CoordT>
    [[nodiscard]] ValueT load(const CoordT& coord)const noexcept{
        if(!valid())
            return ValueT{};
        if constexpr(requires{ coord.z; }){
            const GpuCpuTexture2D<T> mv = mipView(GpuSpanDetail::ClampCoordToU32(coord.z));
            return mv.valid() ? mv.texels[mv.indexOf(GpuSpanDetail::ClampCoordToU32(coord.x), GpuSpanDetail::ClampCoordToU32(coord.y))] : ValueT{};
        }
        else{
            return texels[indexOfCoord(coord)];
        }
    }
    template<typename CoordT>
    [[nodiscard]] ValueT loadUniform(const CoordT& coord)const noexcept{
        return load(coord);
    }
    [[nodiscard]] constexpr usize indexOf(const u32 x, const u32 y)const noexcept{
        const u32 cx = (width > 0u && x < width) ? x : (width > 0u ? width - 1u : 0u);
        const u32 cy = (height > 0u && y < height) ? y : (height > 0u ? height - 1u : 0u);
        return static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels) + static_cast<usize>(cx);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        return indexOf(GpuSpanDetail::ClampCoordToU32(coord.x), GpuSpanDetail::ClampCoordToU32(coord.y));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        if(!valid())
            return ValueT{};
        const auto fetchTexel = [&](const i32 ix, const i32 iy)noexcept -> ValueT{
            u32 cx = 0u;
            u32 cy = 0u;
            if(!GpuSpanDetail::ApplyAddressMode1D(ix, width, sampler.addressU, cx)
                || !GpuSpanDetail::ApplyAddressMode1D(iy, height, sampler.addressV, cy))
                return GpuSpanDetail::BorderTexelValue<ValueT>(sampler.borderColor);
            return texels[indexOf(cx, cy)];
        };
        i32 x0 = 0;
        i32 y0 = 0;
        i32 zUnused = 0;
        if constexpr(GpuSpanDetail::s_IsFloatFilterableTexel<ValueT>){
            if(sampler.filter == GpuCpuFilterMode::Linear){
                f32 tx = 0.0f;
                f32 ty = 0.0f;
                f32 tzUnused = 0.0f;
                GpuSpanDetail::ComputeLinearTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused, tx, ty, tzUnused);
                return GpuSpanDetail::BilinearFilter(fetchTexel(x0, y0), fetchTexel(x0 + 1, y0), fetchTexel(x0, y0 + 1), fetchTexel(x0 + 1, y0 + 1), tx, ty);
            }
        }
        GpuSpanDetail::ComputeNearestTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused);
        return fetchTexel(x0, y0);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sample(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        return mipLevels.empty()
            ? sampleSingleMip(sampler, uv)
            : sampleLevel(sampler, uv, sampler.mipLodBias);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleUniform(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevel(const GpuCpuSampler& sampler, const UvT& uv, const f32 lod)const noexcept{
        return GpuSpanDetail::SampleMipFiltered<ValueT>(*this, sampler, lod, [&](const GpuCpuTexture2D<T>& mv)noexcept{
            return mv.sampleSingleMip(sampler, uv);
        });
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& sampler, const UvT& uv, const f32 lod)const noexcept{
        return sampleLevel(sampler, uv, lod);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& sampler, const UvT& uv, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(sampler, uv, GpuSpanDetail::ComputeGradLod2D(ddx, ddy, width, height, sampler.mipLodBias));
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGradUniform(const GpuCpuSampler& sampler, const UvT& uv, const GradXT& dx, const GradYT& dy)const noexcept{
        return sampleGrad(sampler, uv, dx, dy);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleBias(const GpuCpuSampler& sampler, const UvT& uv, const f32 bias)const noexcept{
        return sampleLevel(sampler, uv, bias + sampler.mipLodBias);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleBiasUniform(const GpuCpuSampler& sampler, const UvT& uv, const f32 bias)const noexcept{
        return sampleBias(sampler, uv, bias);
    }

    template<typename UvT>
    [[nodiscard]] f32 sampleCmpLevelZero(const GpuCpuSamplerComparison& sampler, const UvT& uv, const f32 cmpValue)const noexcept{
        if(!valid())
            return 0.0f;
        const auto fetchScalar = [&](const i32 ix, const i32 iy)noexcept -> f32{
            u32 cx = 0u;
            u32 cy = 0u;
            if(!GpuSpanDetail::ApplyAddressMode1D(ix, width, sampler.addressU, cx)
                || !GpuSpanDetail::ApplyAddressMode1D(iy, height, sampler.addressV, cy))
                return sampler.borderColor.x;
            return GpuSpanDetail::ExtractFloatChannel0(texels[indexOf(cx, cy)]);
        };
        i32 x0 = 0;
        i32 y0 = 0;
        i32 zUnused = 0;
        if(sampler.filter == GpuCpuFilterMode::Point){
            GpuSpanDetail::ComputeNearestTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused);
            const f32 s = fetchScalar(x0, y0);
            const SIMDVectorSingle passBits = GpuSpanDetail::ApplyCompareOp4(sampler.compareOp, VectorReplicate(cmpValue), VectorSet(s, s, s, s));
            return VectorGetX(passBits);
        }
        f32 tx = 0.0f;
        f32 ty = 0.0f;
        f32 tzUnused = 0.0f;
        GpuSpanDetail::ComputeLinearTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused, tx, ty, tzUnused);
        const SIMDVectorSingle samples = VectorSet(
            fetchScalar(x0, y0),
            fetchScalar(x0 + 1, y0),
            fetchScalar(x0, y0 + 1),
            fetchScalar(x0 + 1, y0 + 1)
        );
        const SIMDVectorSingle passBits = GpuSpanDetail::ApplyCompareOp4(sampler.compareOp, VectorReplicate(cmpValue), samples);
        const SIMDVectorSingle col0 = VectorSwizzle<0u, 2u, 0u, 2u>(passBits);
        const SIMDVectorSingle col1 = VectorSwizzle<1u, 3u, 1u, 3u>(passBits);
        const SIMDVectorSingle rows = VectorLerp(col0, col1, tx);
        return VectorGetX(VectorLerp(rows, VectorSplatY(rows), ty));
    }

    template<typename UvT>
    [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuCpuSamplerComparison& sampler, const UvT& uv, const f32 cmpValue)const noexcept{
        return sampleCmpLevelZero(sampler, uv, cmpValue);
    }

    template<u32 Channel, typename UvT>
    [[nodiscard]] auto gatherChannel(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        if(!valid())
            return GpuSpanDetail::PackGatherVec4<Channel>(ValueT{}, ValueT{}, ValueT{}, ValueT{});
        const auto fetchTexel = [&](const i32 ix, const i32 iy)noexcept -> ValueT{
            u32 cx = 0u;
            u32 cy = 0u;
            if(!GpuSpanDetail::ApplyAddressMode1D(ix, width, sampler.addressU, cx)
                || !GpuSpanDetail::ApplyAddressMode1D(iy, height, sampler.addressV, cy))
                return GpuSpanDetail::BorderTexelValue<ValueT>(sampler.borderColor);
            return texels[indexOf(cx, cy)];
        };
        i32 x0 = 0;
        i32 y0 = 0;
        i32 zUnused = 0;
        f32 tx = 0.0f;
        f32 ty = 0.0f;
        f32 tzUnused = 0.0f;
        GpuSpanDetail::ComputeLinearTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused, tx, ty, tzUnused);
        return GpuSpanDetail::PackGatherVec4<Channel>(fetchTexel(x0, y0 + 1), fetchTexel(x0 + 1, y0 + 1), fetchTexel(x0 + 1, y0), fetchTexel(x0, y0));
    }

    template<typename UvT> [[nodiscard]] auto gatherRed(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<0u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherRedUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<0u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherGreen(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<1u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherGreenUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<1u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherBlue(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<2u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherBlueUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<2u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherAlpha(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<3u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherAlphaUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<3u>(s, uv); }
};


template<typename T>
struct GpuCpuTexture3D : GpuSpanDetail::GpuCpuTextureOpsBase<GpuCpuTexture3D<T>, T>{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    Span<const GpuCpuTextureMipLevel> mipLevels{};
    u32 width = 0u;
    u32 height = 0u;
    u32 depth = 0u;
    u32 rowPitchTexels = 0u;
    u32 slicePitchTexels = 0u;


    constexpr GpuCpuTexture3D()noexcept = default;
    constexpr GpuCpuTexture3D(const Span<T> inTexels, const u32 inWidth, const u32 inHeight, const u32 inDepth, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inTexels)
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , depth(inDepth)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    constexpr GpuCpuTexture3D(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inDepth, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels)) * static_cast<usize>(inDepth))
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , depth(inDepth)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture3D<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture3D(ContainerT& inContainer, const u32 inWidth, const u32 inHeight, const u32 inDepth, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inContainer.data(), inContainer.size())
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , depth(inDepth)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture3D(const GpuCpuTexture3D<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , mipLevels(mutableTex.mipLevels)
        , width(mutableTex.width)
        , height(mutableTex.height)
        , depth(mutableTex.depth)
        , rowPitchTexels(mutableTex.rowPitchTexels)
        , slicePitchTexels(mutableTex.slicePitchTexels)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        if(texels.data() == nullptr || width == 0u || height == 0u || depth == 0u || rowPitchTexels < width)
            return false;
        const u64 minSlicePitch = static_cast<u64>(rowPitchTexels) * static_cast<u64>(height);
        if(static_cast<u64>(slicePitchTexels) < minSlicePitch)
            return false;
        const usize required = static_cast<usize>(depth - 1u) * static_cast<usize>(slicePitchTexels)
            + static_cast<usize>(height - 1u) * static_cast<usize>(rowPitchTexels)
            + static_cast<usize>(width);
        return texels.size() >= required;
    }
    [[nodiscard]] constexpr u32 mipCount()const noexcept{
        return mipLevels.empty() ? (valid() ? 1u : 0u) : static_cast<u32>(mipLevels.size());
    }
    [[nodiscard]] constexpr UInt3U getDimensions()const noexcept{
        return UInt3U(width, height, depth);
    }
    [[nodiscard]] constexpr UInt3U getDimensions(const u32 mip)const noexcept{
        if(mipLevels.empty())
            return UInt3U(width, height, depth);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        return UInt3U(mipLevels[cm].width, mipLevels[cm].height, mipLevels[cm].depthOrSlices);
    }
    [[nodiscard]] GpuCpuTexture3D<T> mipView(const u32 mip)const noexcept{
        if(!valid())
            return GpuCpuTexture3D<T>{};
        if(mipLevels.empty())
            return GpuCpuTexture3D<T>(texels, width, height, depth, rowPitchTexels, slicePitchTexels);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        const GpuCpuTextureMipLevel& lvl = mipLevels[cm];
        if(static_cast<usize>(lvl.offsetTexels) >= texels.size() || lvl.width == 0u || lvl.height == 0u || lvl.depthOrSlices == 0u)
            return GpuCpuTexture3D<T>{};
        const u32 pitch = lvl.rowPitchTexels != 0u ? lvl.rowPitchTexels : lvl.width;
        const u32 slice = lvl.slicePitchTexels != 0u ? lvl.slicePitchTexels : GpuSpanDetail::ComputeDefaultSlicePitchTexels(lvl.width, lvl.height, pitch, 0u);
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTexture3D<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width, lvl.height, lvl.depthOrSlices, pitch, slice);
    }
    template<typename CoordT>
    [[nodiscard]] ValueT load(const CoordT& coord)const noexcept{
        if(!valid())
            return ValueT{};
        if constexpr(requires{ coord.w; }){
            const GpuCpuTexture3D<T> mv = mipView(GpuSpanDetail::ClampCoordToU32(coord.w));
            return mv.valid() ? mv.texels[mv.indexOf(GpuSpanDetail::ClampCoordToU32(coord.x), GpuSpanDetail::ClampCoordToU32(coord.y), GpuSpanDetail::ClampCoordToU32(coord.z))] : ValueT{};
        }
        else{
            return texels[indexOfCoord(coord)];
        }
    }
    template<typename CoordT>
    [[nodiscard]] ValueT loadUniform(const CoordT& coord)const noexcept{
        return load(coord);
    }
    [[nodiscard]] constexpr usize indexOf(const u32 x, const u32 y, const u32 z)const noexcept{
        const u32 cx = (width > 0u && x < width) ? x : (width > 0u ? width - 1u : 0u);
        const u32 cy = (height > 0u && y < height) ? y : (height > 0u ? height - 1u : 0u);
        const u32 cz = (depth > 0u && z < depth) ? z : (depth > 0u ? depth - 1u : 0u);
        return static_cast<usize>(cz) * static_cast<usize>(slicePitchTexels) + static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels) + static_cast<usize>(cx);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        return indexOf(GpuSpanDetail::ClampCoordToU32(coord.x), GpuSpanDetail::ClampCoordToU32(coord.y), GpuSpanDetail::ClampCoordToU32(coord.z));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        if(!valid())
            return ValueT{};
        const auto fetchTexel = [&](const i32 ix, const i32 iy, const i32 iz)noexcept -> ValueT{
            u32 cx = 0u;
            u32 cy = 0u;
            u32 cz = 0u;
            if(!GpuSpanDetail::ApplyAddressMode1D(ix, width, sampler.addressU, cx)
                || !GpuSpanDetail::ApplyAddressMode1D(iy, height, sampler.addressV, cy)
                || !GpuSpanDetail::ApplyAddressMode1D(iz, depth, sampler.addressW, cz))
                return GpuSpanDetail::BorderTexelValue<ValueT>(sampler.borderColor);
            return texels[indexOf(cx, cy, cz)];
        };
        i32 x0 = 0;
        i32 y0 = 0;
        i32 z0 = 0;
        if constexpr(GpuSpanDetail::s_IsFloatFilterableTexel<ValueT>){
            if(sampler.filter == GpuCpuFilterMode::Linear){
                f32 tx = 0.0f;
                f32 ty = 0.0f;
                f32 tz = 0.0f;
                GpuSpanDetail::ComputeLinearTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), static_cast<f32>(uv.z), width, height, depth, x0, y0, z0, tx, ty, tz);
                return GpuSpanDetail::TrilinearFilter(
                    fetchTexel(x0, y0, z0),     fetchTexel(x0 + 1, y0, z0),     fetchTexel(x0, y0 + 1, z0),     fetchTexel(x0 + 1, y0 + 1, z0),
                    fetchTexel(x0, y0, z0 + 1), fetchTexel(x0 + 1, y0, z0 + 1), fetchTexel(x0, y0 + 1, z0 + 1), fetchTexel(x0 + 1, y0 + 1, z0 + 1),
                    tx, ty, tz
                );
            }
        }
        GpuSpanDetail::ComputeNearestTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), static_cast<f32>(uv.z), width, height, depth, x0, y0, z0);
        return fetchTexel(x0, y0, z0);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sample(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        return mipLevels.empty()
            ? sampleSingleMip(sampler, uv)
            : sampleLevel(sampler, uv, sampler.mipLodBias);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleUniform(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevel(const GpuCpuSampler& sampler, const UvT& uv, const f32 lod)const noexcept{
        return GpuSpanDetail::SampleMipFiltered<ValueT>(*this, sampler, lod, [&](const GpuCpuTexture3D<T>& mv)noexcept{
            return mv.sampleSingleMip(sampler, uv);
        });
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& sampler, const UvT& uv, const f32 level)const noexcept{
        return sampleLevel(sampler, uv, level);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& sampler, const UvT& uv, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(sampler, uv, GpuSpanDetail::ComputeGradLod3D(ddx, ddy, width, height, depth, sampler.mipLodBias));
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGradUniform(const GpuCpuSampler& sampler, const UvT& uv, const GradXT& dx, const GradYT& dy)const noexcept{
        return sampleGrad(sampler, uv, dx, dy);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleBias(const GpuCpuSampler& sampler, const UvT& uv, const f32 bias)const noexcept{
        return sampleLevel(sampler, uv, bias + sampler.mipLodBias);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleBiasUniform(const GpuCpuSampler& sampler, const UvT& uv, const f32 bias)const noexcept{
        return sampleBias(sampler, uv, bias);
    }
};


template<typename T>
struct GpuCpuTexture2DArray : GpuSpanDetail::GpuCpuTextureOpsBase<GpuCpuTexture2DArray<T>, T>{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    Span<const GpuCpuTextureMipLevel> mipLevels{};
    u32 width = 0u;
    u32 height = 0u;
    u32 arraySize = 0u;
    u32 rowPitchTexels = 0u;
    u32 slicePitchTexels = 0u;


    constexpr GpuCpuTexture2DArray()noexcept = default;
    constexpr GpuCpuTexture2DArray(const Span<T> inTexels, const u32 inWidth, const u32 inHeight, const u32 inArraySize, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inTexels)
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , arraySize(inArraySize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    constexpr GpuCpuTexture2DArray(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inArraySize, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels)) * static_cast<usize>(inArraySize))
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , arraySize(inArraySize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture2DArray<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture2DArray(ContainerT& inContainer, const u32 inWidth, const u32 inHeight, const u32 inArraySize, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inContainer.data(), inContainer.size())
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , arraySize(inArraySize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture2DArray(const GpuCpuTexture2DArray<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , mipLevels(mutableTex.mipLevels)
        , width(mutableTex.width)
        , height(mutableTex.height)
        , arraySize(mutableTex.arraySize)
        , rowPitchTexels(mutableTex.rowPitchTexels)
        , slicePitchTexels(mutableTex.slicePitchTexels)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        if(texels.data() == nullptr || width == 0u || height == 0u || arraySize == 0u || rowPitchTexels < width)
            return false;
        const u64 minSlicePitch = static_cast<u64>(rowPitchTexels) * static_cast<u64>(height);
        if(static_cast<u64>(slicePitchTexels) < minSlicePitch)
            return false;
        const usize required = static_cast<usize>(arraySize - 1u) * static_cast<usize>(slicePitchTexels)
            + static_cast<usize>(height - 1u) * static_cast<usize>(rowPitchTexels)
            + static_cast<usize>(width);
        return texels.size() >= required;
    }
    [[nodiscard]] constexpr u32 mipCount()const noexcept{
        return mipLevels.empty() ? (valid() ? 1u : 0u) : static_cast<u32>(mipLevels.size());
    }
    [[nodiscard]] constexpr UInt3U getDimensions()const noexcept{
        return UInt3U(width, height, arraySize);
    }
    [[nodiscard]] constexpr UInt3U getDimensions(const u32 mip)const noexcept{
        if(mipLevels.empty())
            return UInt3U(width, height, arraySize);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        return UInt3U(mipLevels[cm].width, mipLevels[cm].height, mipLevels[cm].depthOrSlices != 0u ? mipLevels[cm].depthOrSlices : arraySize);
    }
    [[nodiscard]] GpuCpuTexture2DArray<T> mipView(const u32 mip)const noexcept{
        if(!valid())
            return GpuCpuTexture2DArray<T>{};
        if(mipLevels.empty())
            return GpuCpuTexture2DArray<T>(texels, width, height, arraySize, rowPitchTexels, slicePitchTexels);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        const GpuCpuTextureMipLevel& lvl = mipLevels[cm];
        const u32 slices = lvl.depthOrSlices != 0u ? lvl.depthOrSlices : arraySize;
        if(static_cast<usize>(lvl.offsetTexels) >= texels.size() || lvl.width == 0u || lvl.height == 0u || slices == 0u)
            return GpuCpuTexture2DArray<T>{};
        const u32 pitch = lvl.rowPitchTexels != 0u ? lvl.rowPitchTexels : lvl.width;
        const u32 slice = lvl.slicePitchTexels != 0u ? lvl.slicePitchTexels : GpuSpanDetail::ComputeDefaultSlicePitchTexels(lvl.width, lvl.height, pitch, 0u);
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTexture2DArray<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width, lvl.height, slices, pitch, slice);
    }
    template<typename CoordT>
    [[nodiscard]] ValueT load(const CoordT& coord)const noexcept{
        if(!valid())
            return ValueT{};
        if constexpr(requires{ coord.w; }){
            const GpuCpuTexture2DArray<T> mv = mipView(GpuSpanDetail::ClampCoordToU32(coord.w));
            return mv.valid() ? mv.texels[mv.indexOf(GpuSpanDetail::ClampCoordToU32(coord.x), GpuSpanDetail::ClampCoordToU32(coord.y), GpuSpanDetail::ClampCoordToU32(coord.z))] : ValueT{};
        }
        else{
            return texels[indexOfCoord(coord)];
        }
    }
    template<typename CoordT>
    [[nodiscard]] ValueT loadUniform(const CoordT& coord)const noexcept{
        return load(coord);
    }
    [[nodiscard]] constexpr usize indexOf(const u32 x, const u32 y, const u32 slice)const noexcept{
        const u32 cx = (width > 0u && x < width) ? x : (width > 0u ? width - 1u : 0u);
        const u32 cy = (height > 0u && y < height) ? y : (height > 0u ? height - 1u : 0u);
        const u32 cs = (arraySize > 0u && slice < arraySize) ? slice : (arraySize > 0u ? arraySize - 1u : 0u);
        return static_cast<usize>(cs) * static_cast<usize>(slicePitchTexels) + static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels) + static_cast<usize>(cx);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        return indexOf(GpuSpanDetail::ClampCoordToU32(coord.x), GpuSpanDetail::ClampCoordToU32(coord.y), GpuSpanDetail::ClampCoordToU32(coord.z));
    }
    [[nodiscard]] GpuCpuTexture2D<T> sliceView(const u32 slice)const noexcept{
        if(!valid())
            return GpuCpuTexture2D<T>{};
        const u32 cs = (slice < arraySize) ? slice : (arraySize - 1u);
        const usize offset = static_cast<usize>(cs) * static_cast<usize>(slicePitchTexels);
        if(offset >= texels.size())
            return GpuCpuTexture2D<T>{};
        const usize sliceSpanCount = Min<usize>(static_cast<usize>(slicePitchTexels), texels.size() - offset);
        return GpuCpuTexture2D<T>(Span<T>(texels.data() + offset, sliceSpanCount), width, height, rowPitchTexels);
    }
    [[nodiscard]] u32 clampSliceIndex(const f32 z)const noexcept{
        if(arraySize <= 1u || z <= 0.0f)
            return 0u;
        const SIMDVectorSingle zVec = VectorAdd(VectorReplicate(z), VectorReplicate(0.5f));
        const SIMDVectorSingle clampedVec = VectorClamp(zVec, VectorZero(), VectorReplicate(static_cast<f32>(arraySize - 1u)));
        return static_cast<u32>(VectorGetX(VectorFloor(clampedVec)));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        if(!valid())
            return ValueT{};
        return sliceView(clampSliceIndex(static_cast<f32>(uv.z))).sampleSingleMip(sampler, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y)));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sample(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        return mipLevels.empty()
            ? sampleSingleMip(sampler, uv)
            : sampleLevel(sampler, uv, sampler.mipLodBias);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleUniform(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevel(const GpuCpuSampler& sampler, const UvT& uv, const f32 lod)const noexcept{
        return GpuSpanDetail::SampleMipFiltered<ValueT>(*this, sampler, lod, [&](const GpuCpuTexture2DArray<T>& mv)noexcept{
            return mv.sampleSingleMip(sampler, uv);
        });
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& sampler, const UvT& uv, const f32 lod)const noexcept{
        return sampleLevel(sampler, uv, lod);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& sampler, const UvT& uv, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(sampler, uv, GpuSpanDetail::ComputeGradLod2D(ddx, ddy, width, height, sampler.mipLodBias));
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGradUniform(const GpuCpuSampler& sampler, const UvT& uv, const GradXT& dx, const GradYT& dy)const noexcept{
        return sampleGrad(sampler, uv, dx, dy);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleBias(const GpuCpuSampler& sampler, const UvT& uv, const f32 bias)const noexcept{
        return sampleLevel(sampler, uv, bias + sampler.mipLodBias);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleBiasUniform(const GpuCpuSampler& sampler, const UvT& uv, const f32 bias)const noexcept{
        return sampleBias(sampler, uv, bias);
    }

    template<typename UvT>
    [[nodiscard]] f32 sampleCmpLevelZero(const GpuCpuSamplerComparison& sampler, const UvT& uv, const f32 cmpValue)const noexcept{
        if(!valid())
            return 0.0f;
        return sliceView(clampSliceIndex(static_cast<f32>(uv.z))).sampleCmpLevelZero(sampler, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y)), cmpValue);
    }

    template<typename UvT>
    [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuCpuSamplerComparison& sampler, const UvT& uv, const f32 cmpValue)const noexcept{
        return sampleCmpLevelZero(sampler, uv, cmpValue);
    }

    template<typename UvT> [[nodiscard]] auto gatherRed(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherRed(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : GpuSpanDetail::PackGatherVec4<0u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherRedUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherRed(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherGreen(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherGreen(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : GpuSpanDetail::PackGatherVec4<1u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherGreenUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherGreen(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherBlue(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherBlue(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : GpuSpanDetail::PackGatherVec4<2u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherBlueUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherBlue(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherAlpha(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherAlpha(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : GpuSpanDetail::PackGatherVec4<3u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherAlphaUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherAlpha(s, uv); }
};


template<typename T>
struct GpuCpuTextureCube{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    Span<const GpuCpuTextureMipLevel> mipLevels{};
    u32 faceSize = 0u;
    u32 rowPitchTexels = 0u;
    u32 faceStrideTexels = 0u;


    constexpr GpuCpuTextureCube()noexcept = default;
    constexpr GpuCpuTextureCube(const Span<T> inTexels, const u32 inFaceSize, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inTexels)
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}
    constexpr GpuCpuTextureCube(T* const inData, const u32 inFaceSize, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels)) * 6u)
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTextureCube<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTextureCube(ContainerT& inContainer, const u32 inFaceSize, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inContainer.data(), inContainer.size())
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTextureCube(const GpuCpuTextureCube<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , mipLevels(mutableTex.mipLevels)
        , faceSize(mutableTex.faceSize)
        , rowPitchTexels(mutableTex.rowPitchTexels)
        , faceStrideTexels(mutableTex.faceStrideTexels)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        if(texels.data() == nullptr || faceSize == 0u || rowPitchTexels < faceSize)
            return false;
        const u64 minFaceStride = static_cast<u64>(rowPitchTexels) * static_cast<u64>(faceSize);
        if(static_cast<u64>(faceStrideTexels) < minFaceStride)
            return false;
        const usize required = 5u * static_cast<usize>(faceStrideTexels)
            + static_cast<usize>(faceSize - 1u) * static_cast<usize>(rowPitchTexels)
            + static_cast<usize>(faceSize);
        return texels.size() >= required;
    }
    [[nodiscard]] constexpr u32 mipCount()const noexcept{
        return mipLevels.empty() ? (valid() ? 1u : 0u) : static_cast<u32>(mipLevels.size());
    }
    [[nodiscard]] constexpr UInt2U getDimensions()const noexcept{
        return UInt2U(faceSize, faceSize);
    }
    [[nodiscard]] constexpr UInt2U getDimensions(const u32 mip)const noexcept{
        if(mipLevels.empty())
            return UInt2U(faceSize, faceSize);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        return UInt2U(mipLevels[cm].width, mipLevels[cm].height);
    }
    [[nodiscard]] GpuCpuTextureCube<T> mipView(const u32 mip)const noexcept{
        if(!valid())
            return GpuCpuTextureCube<T>{};
        if(mipLevels.empty())
            return GpuCpuTextureCube<T>(texels, faceSize, rowPitchTexels, faceStrideTexels);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        const GpuCpuTextureMipLevel& lvl = mipLevels[cm];
        if(static_cast<usize>(lvl.offsetTexels) >= texels.size() || lvl.width == 0u)
            return GpuCpuTextureCube<T>{};
        const u32 pitch = lvl.rowPitchTexels != 0u ? lvl.rowPitchTexels : lvl.width;
        const u32 stride = lvl.slicePitchTexels != 0u ? lvl.slicePitchTexels : GpuSpanDetail::ComputeDefaultSlicePitchTexels(lvl.width, lvl.width, pitch, 0u);
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTextureCube<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width, pitch, stride);
    }
    [[nodiscard]] GpuCpuTexture2D<T> faceView(const u32 face)const noexcept{
        if(!valid())
            return GpuCpuTexture2D<T>{};
        const u32 cf = (face < 6u) ? face : 5u;
        const usize offset = static_cast<usize>(cf) * static_cast<usize>(faceStrideTexels);
        if(offset >= texels.size())
            return GpuCpuTexture2D<T>{};
        const usize faceSpanCount = Min<usize>(static_cast<usize>(faceStrideTexels), texels.size() - offset);
        return GpuCpuTexture2D<T>(Span<T>(texels.data() + offset, faceSpanCount), faceSize, faceSize, rowPitchTexels);
    }
    template<typename DirT>
    static void ProjectDirection(const DirT& dir, u32& outFace, Float2U& outUv)noexcept{
        const f32 x = static_cast<f32>(dir.x);
        const f32 y = static_cast<f32>(dir.y);
        const f32 z = static_cast<f32>(dir.z);
        const f32 ax = Abs(x);
        const f32 ay = Abs(y);
        const f32 az = Abs(z);
        f32 ma = 1.0f;
        f32 sc = 0.0f;
        f32 tc = 0.0f;
        if(ax >= ay && ax >= az){
            ma = ax > 0.0f ? ax : 1.0f;
            if(x >= 0.0f){ outFace = 0u; sc = -z; tc = -y; }
            else         { outFace = 1u; sc =  z; tc = -y; }
        }
        else if(ay >= az){
            ma = ay > 0.0f ? ay : 1.0f;
            if(y >= 0.0f){ outFace = 2u; sc =  x; tc =  z; }
            else         { outFace = 3u; sc =  x; tc = -z; }
        }
        else{
            ma = az > 0.0f ? az : 1.0f;
            if(z >= 0.0f){ outFace = 4u; sc =  x; tc = -y; }
            else         { outFace = 5u; sc = -x; tc = -y; }
        }
        const f32 inv2Ma = 0.5f / ma;
        outUv = Float2U(sc * inv2Ma + 0.5f, tc * inv2Ma + 0.5f);
    }

    template<typename DirT>
    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const DirT& dir)const noexcept{
        if(!valid())
            return ValueT{};
        u32 face = 0u;
        Float2U uv{};
        ProjectDirection(dir, face, uv);
        return faceView(face).sampleSingleMip(sampler, uv);
    }

    template<typename DirT>
    [[nodiscard]] ValueT sample(const GpuCpuSampler& sampler, const DirT& dir)const noexcept{
        return mipLevels.empty()
            ? sampleSingleMip(sampler, dir)
            : sampleLevel(sampler, dir, sampler.mipLodBias);
    }
    template<typename DirT> [[nodiscard]] ValueT sampleUniform(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return sample(s, dir); }
    template<typename DirT>
    [[nodiscard]] ValueT sampleLevel(const GpuCpuSampler& s, const DirT& dir, const f32 lod)const noexcept{
        return GpuSpanDetail::SampleMipFiltered<ValueT>(*this, s, lod, [&](const GpuCpuTextureCube<T>& mv)noexcept{
            return mv.sampleSingleMip(s, dir);
        });
    }
    template<typename DirT> [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& s, const DirT& dir, const f32 lod)const noexcept{ return sampleLevel(s, dir, lod); }
    template<typename DirT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& s, const DirT& dir, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(s, dir, GpuSpanDetail::ComputeGradLod3D(ddx, ddy, faceSize, faceSize, faceSize, s.mipLodBias));
    }
    template<typename DirT, typename GradXT, typename GradYT> [[nodiscard]] ValueT sampleGradUniform(const GpuCpuSampler& s, const DirT& dir, const GradXT& dx, const GradYT& dy)const noexcept{ return sampleGrad(s, dir, dx, dy); }
    template<typename DirT> [[nodiscard]] ValueT sampleBias(const GpuCpuSampler& s, const DirT& dir, const f32 bias)const noexcept{ return sampleLevel(s, dir, bias + s.mipLodBias); }
    template<typename DirT> [[nodiscard]] ValueT sampleBiasUniform(const GpuCpuSampler& s, const DirT& dir, const f32 bias)const noexcept{ return sampleBias(s, dir, bias); }
    template<typename DirT>
    [[nodiscard]] f32 sampleCmpLevelZero(const GpuCpuSamplerComparison& sampler, const DirT& dir, const f32 cmpValue)const noexcept{
        if(!valid())
            return 0.0f;
        u32 face = 0u;
        Float2U uv{};
        ProjectDirection(dir, face, uv);
        return faceView(face).sampleCmpLevelZero(sampler, uv, cmpValue);
    }
    template<typename DirT> [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuCpuSamplerComparison& s, const DirT& dir, const f32 cmpValue)const noexcept{ return sampleCmpLevelZero(s, dir, cmpValue); }
    template<u32 Channel, typename DirT>
    [[nodiscard]] auto gatherChannel(const GpuCpuSampler& sampler, const DirT& dir)const noexcept{
        if(!valid())
            return GpuSpanDetail::PackGatherVec4<Channel>(ValueT{}, ValueT{}, ValueT{}, ValueT{});
        u32 face = 0u;
        Float2U uv{};
        ProjectDirection(dir, face, uv);
        return faceView(face).template gatherChannel<Channel>(sampler, uv);
    }
    template<typename DirT> [[nodiscard]] auto gatherRed(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherChannel<0u>(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherRedUniform(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherRed(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherGreen(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherChannel<1u>(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherGreenUniform(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherGreen(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherBlue(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherChannel<2u>(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherBlueUniform(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherBlue(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherAlpha(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherChannel<3u>(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherAlphaUniform(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherAlpha(s, dir); }
};


static_assert(sizeof(GpuCpuTexture2D<u32>) == 48u);
static_assert(sizeof(GpuCpuTexture3D<u32>) == 56u);
static_assert(sizeof(GpuCpuTexture2DArray<u32>) == 56u);
static_assert(sizeof(GpuCpuTextureCube<u32>) == 48u);


template<typename T>
using GpuConstCpuTexture2D = GpuCpuTexture2D<const std::remove_const_t<T>>;
template<typename T>
using GpuConstCpuTexture3D = GpuCpuTexture3D<const std::remove_const_t<T>>;
template<typename T>
using GpuConstCpuTexture2DArray = GpuCpuTexture2DArray<const std::remove_const_t<T>>;
template<typename T>
using GpuConstCpuTextureCube = GpuCpuTextureCube<const std::remove_const_t<T>>;


template<typename T>
struct GpuCpuPtr{
    using ValueT = std::remove_const_t<T>;

    u64 address = 0u;
    bool isParallel = false;


    constexpr GpuCpuPtr()noexcept = default;
    explicit constexpr GpuCpuPtr(const u64 deviceAddress, const bool inParallel = false)noexcept
        : address(deviceAddress)
        , isParallel(inParallel)
        , m_origin(deviceAddress)
    {}
    explicit constexpr GpuCpuPtr(const GpuPtr<ValueT> inPtr, const bool inParallel = false)noexcept
        : GpuCpuPtr(inPtr.address, inParallel)
    {}
    template<typename U>
    requires (std::is_same_v<T, U> || (std::is_const_v<T> && std::is_same_v<ValueT, U>))
    constexpr GpuCpuPtr(const GpuCpuPtr<U>& inPtr, const bool inParallel)noexcept
        : address(inPtr.address)
        , isParallel(inParallel)
        , m_origin(inPtr.m_origin)
        , m_hostCount(inPtr.m_hostCount)
    {}
    template<typename P>
    requires (std::is_pointer_v<std::remove_reference_t<P>> && std::is_convertible_v<P, T*>)
    GpuCpuPtr(P&& inPtr, const bool inParallel = false)noexcept
        : address(reinterpret_cast<uintptr_t>(static_cast<T*>(inPtr)))
        , isParallel(inParallel)
        , m_origin(address)
        , m_hostCount(Limit<usize>::s_Max)
    {}
    GpuCpuPtr(const Span<T> inSpan, const bool inParallel = false)noexcept
        : address(inSpan.empty() ? 0u : reinterpret_cast<uintptr_t>(inSpan.data()))
        , isParallel(inParallel)
        , m_origin(address)
        , m_hostCount(inSpan.size())
    {}
    template<typename U, usize N>
    requires (std::is_convertible_v<U(*)[], T(*)[]>)
    GpuCpuPtr(U (&inArray)[N], const bool inParallel = false)noexcept
        : GpuCpuPtr(Span<T>(inArray, N), inParallel)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    GpuCpuPtr(ContainerT& inContainer, const bool inParallel = false)noexcept
        : GpuCpuPtr(Span<T>(inContainer.data(), inContainer.size()), inParallel)
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuPtr(const GpuCpuPtr<U>& mutablePtr)noexcept
        : GpuCpuPtr(mutablePtr, mutablePtr.isParallel)
    {}


    [[nodiscard]] b8 valid()const noexcept{ return rawPointer() != nullptr; }
    [[nodiscard]] constexpr u64 raw()const noexcept{ return address; }
    [[nodiscard]] constexpr GpuCpuPtr<T> rawPtr()const noexcept{ return *this; }
    [[nodiscard]] constexpr GpuCpuPtr<T> byteOffset(const u64 bytes)const noexcept{
        if(!address || bytes > Limit<u64>::s_Max - address)
            return {};
        GpuCpuPtr result = *this;
        result.address += bytes;
        if(m_hostCount){
            if(address != m_origin || bytes % sizeof(ValueT) != 0u || bytes / sizeof(ValueT) >= m_hostCount)
                return {};
            result.m_origin = result.address;
            result.m_hostCount -= static_cast<usize>(bytes / sizeof(ValueT));
        }
        return result;
    }
    [[nodiscard]] constexpr GpuCpuPtr<T> offset(const usize elements)const noexcept{
        return elements <= Limit<u64>::s_Max / sizeof(ValueT) ? byteOffset(elements * sizeof(ValueT)) : GpuCpuPtr{};
    }
    [[nodiscard]] T* rawPointer(usize idx = 0u)const noexcept;
    [[nodiscard]] T& operator[](const usize idx)const noexcept{
        T* const p = rawPointer(idx);
        if(!p)
            TerminateInvariant();
        return *p;
    }
    [[nodiscard]] ValueT load(const usize idx = 0u)const noexcept{
        const T* const p = rawPointer(idx);
        return p ? *p : ValueT{};
    }
    [[nodiscard]] ValueT loadUniform(const usize idx = 0u)const noexcept{ return load(idx); }
    template<typename AssignT>
    void store(const AssignT& value)const noexcept requires (!std::is_const_v<T>){ store(0u, value); }
    template<typename AssignT>
    void store(const usize idx, const AssignT& value)const noexcept requires (!std::is_const_v<T>){
        if(T* const p = rawPointer(idx))
            *p = static_cast<ValueT>(value);
    }
    template<typename AssignT>
    void storeUniform(const AssignT& value)const noexcept requires (!std::is_const_v<T>){ store(value); }
    template<typename AssignT>
    void storeUniform(const usize idx, const AssignT& value)const noexcept requires (!std::is_const_v<T>){ store(idx, value); }

    template<typename ParallelFn, typename SeqFn>
    [[nodiscard]] ValueT applyAtomicOp(const usize idx, ParallelFn&& parallelFn, SeqFn&& seqFn)const noexcept
        requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>))
    {
        ValueT* const p = rawPointer(idx);
        if(!p)
            return ValueT{};
        if((reinterpret_cast<uintptr_t>(p) % ::std::atomic_ref<ValueT>::required_alignment) != 0u)
            TerminateInvariant();
        if(isParallel)
            return parallelFn(*p);
        const ValueT prev = *p;
        seqFn(*p);
        return prev;
    }

    ValueT atomicAdd(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>)){
        return applyAtomicOp(idx, [&](ValueT& r){
            ::std::atomic_ref<ValueT> ar(r);
            if constexpr(std::is_integral_v<ValueT>)
                return ar.fetch_add(value);
            else{
                ValueT prev = ar.load();
                while(!ar.compare_exchange_weak(prev, prev + value)){}
                return prev;
            }
        }, [&](ValueT& r){ r += value; });
    }
    ValueT atomicMul(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>)){
        return applyAtomicOp(idx, [&](ValueT& r){
            ::std::atomic_ref<ValueT> ar(r);
            ValueT prev = ar.load();
            while(!ar.compare_exchange_weak(prev, static_cast<ValueT>(prev * value))){}
            return prev;
        }, [&](ValueT& r){ r = static_cast<ValueT>(r * value); });
    }
    ValueT atomicMin(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>)){
        return applyAtomicOp(idx, [&](ValueT& r){
            ::std::atomic_ref<ValueT> ar(r);
            ValueT prev = ar.load();
            while(value < prev && !ar.compare_exchange_weak(prev, value)){}
            return prev;
        }, [&](ValueT& r){ if(value < r) r = value; });
    }
    ValueT atomicMax(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>)){
        return applyAtomicOp(idx, [&](ValueT& r){
            ::std::atomic_ref<ValueT> ar(r);
            ValueT prev = ar.load();
            while(value > prev && !ar.compare_exchange_weak(prev, value)){}
            return prev;
        }, [&](ValueT& r){ if(value > r) r = value; });
    }
    ValueT atomicAnd(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<ValueT>){
        return applyAtomicOp(idx, [&](ValueT& r){ return ::std::atomic_ref<ValueT>(r).fetch_and(value); }, [&](ValueT& r){ r &= value; });
    }
    ValueT atomicOr(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<ValueT>){
        return applyAtomicOp(idx, [&](ValueT& r){ return ::std::atomic_ref<ValueT>(r).fetch_or(value); }, [&](ValueT& r){ r |= value; });
    }
    ValueT atomicXor(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<ValueT>){
        return applyAtomicOp(idx, [&](ValueT& r){ return ::std::atomic_ref<ValueT>(r).fetch_xor(value); }, [&](ValueT& r){ r ^= value; });
    }
    ValueT atomicExchange(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>)){
        return applyAtomicOp(idx, [&](ValueT& r){ return ::std::atomic_ref<ValueT>(r).exchange(value); }, [&](ValueT& r){ r = value; });
    }
    ValueT atomicCompareExchange(const usize idx, const ValueT compareValue, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>)){
        return applyAtomicOp(idx, [&](ValueT& r){
            ValueT expected = compareValue;
            ::std::atomic_ref<ValueT>(r).compare_exchange_strong(expected, value);
            return expected;
        }, [&](ValueT& r){
            if constexpr(std::is_same_v<ValueT, f32>){
                if(::std::bit_cast<u32>(r) == ::std::bit_cast<u32>(compareValue))
                    r = value;
            }
            else{
                if(r == compareValue)
                    r = value;
            }
        });
    }


private:
    template<typename> friend struct GpuCpuPtr;
    u64 m_origin = 0u;
    usize m_hostCount = 0u;
};


static_assert(sizeof(GpuCpuPtr<u32>) == 32u && alignof(GpuCpuPtr<u32>) == 8u, "GpuCpuPtr<T> ABI mismatch");


template<typename T>
using GpuConstCpuPtr = GpuCpuPtr<const std::remove_const_t<T>>;

template<typename SrcT, typename DstT>
struct GpuCpuMappedPtr{
    using ConvertFn = DstT(*)(const SrcT&, b8)noexcept;

    GpuCpuPtr<const SrcT> source{};
    ConvertFn convert = nullptr;


    [[nodiscard]] b8 valid()const noexcept{ return source.valid() && convert != nullptr; }
    [[nodiscard]] constexpr u64 raw()const noexcept{ return source.raw(); }
    [[nodiscard]] constexpr GpuCpuMappedPtr rawPtr()const noexcept{ return *this; }
    [[nodiscard]] constexpr GpuCpuMappedPtr byteOffset(const u64 bytes)const noexcept{
        return { source.byteOffset(bytes), convert };
    }
    [[nodiscard]] constexpr GpuCpuMappedPtr offset(const usize elements)const noexcept{
        return { source.offset(elements), convert };
    }
    [[nodiscard]] DstT operator[](const usize index)const noexcept{
        const SrcT* const ptr = source.rawPointer(index);
        return (ptr && convert) ? convert(*ptr, source.isParallel) : DstT{};
    }
    [[nodiscard]] DstT load(const usize index = 0u)const noexcept{ return (*this)[index]; }
    [[nodiscard]] DstT loadUniform(const usize index = 0u)const noexcept{ return (*this)[index]; }
};


template<typename T>
struct GpuCpuTexture1D : GpuSpanDetail::GpuCpuTextureOpsBase<GpuCpuTexture1D<T>, T>{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    Span<const GpuCpuTextureMipLevel> mipLevels{};
    u32 width = 0u;


    constexpr GpuCpuTexture1D()noexcept = default;
    constexpr GpuCpuTexture1D(const Span<T> inTexels, const u32 inWidth, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inTexels)
        , mipLevels(inMips)
        , width(inWidth)
    {}
    constexpr GpuCpuTexture1D(T* const inData, const u32 inWidth, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(inWidth))
        , mipLevels(inMips)
        , width(inWidth)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture1D<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture1D(ContainerT& inContainer, const u32 inWidth, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inContainer.data(), inContainer.size())
        , mipLevels(inMips)
        , width(inWidth)
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture1D(const GpuCpuTexture1D<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , mipLevels(mutableTex.mipLevels)
        , width(mutableTex.width)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        return texels.data() != nullptr && width > 0u && texels.size() >= static_cast<usize>(width);
    }
    [[nodiscard]] constexpr u32 mipCount()const noexcept{
        return mipLevels.empty() ? (valid() ? 1u : 0u) : static_cast<u32>(mipLevels.size());
    }
    [[nodiscard]] constexpr u32 getDimensions()const noexcept{ return width; }
    [[nodiscard]] constexpr u32 getDimensions(const u32 mip)const noexcept{
        if(mipLevels.empty())
            return width;
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        return mipLevels[cm].width;
    }
    [[nodiscard]] GpuCpuTexture1D<T> mipView(const u32 mip)const noexcept{
        if(!valid())
            return GpuCpuTexture1D<T>{};
        if(mipLevels.empty())
            return GpuCpuTexture1D<T>(texels, width);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        const GpuCpuTextureMipLevel& lvl = mipLevels[cm];
        if(static_cast<usize>(lvl.offsetTexels) >= texels.size() || lvl.width == 0u)
            return GpuCpuTexture1D<T>{};
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTexture1D<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width);
    }
    [[nodiscard]] constexpr usize indexOf(const u32 x)const noexcept{
        return (width > 0u && x < width) ? static_cast<usize>(x) : (width > 0u ? static_cast<usize>(width - 1u) : 0u);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        if constexpr(requires{ coord.x; })
            return indexOf(GpuSpanDetail::ClampCoordToU32(coord.x));
        else
            return indexOf(GpuSpanDetail::ClampCoordToU32(coord));
    }
    template<typename CoordT>
    [[nodiscard]] ValueT load(const CoordT& coord)const noexcept{
        if(!valid())
            return ValueT{};
        if constexpr(requires{ coord.y; }){
            const GpuCpuTexture1D<T> mv = mipView(GpuSpanDetail::ClampCoordToU32(coord.y));
            return mv.valid() ? mv.texels[mv.indexOf(GpuSpanDetail::ClampCoordToU32(coord.x))] : ValueT{};
        }
        else{
            return texels[indexOfCoord(coord)];
        }
    }
    template<typename CoordT>
    [[nodiscard]] ValueT loadUniform(const CoordT& coord)const noexcept{ return load(coord); }

    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const f32 u)const noexcept{
        if(!valid())
            return ValueT{};
        const auto fetchTexel = [&](const i32 ix)noexcept -> ValueT{
            u32 cx = 0u;
            if(!GpuSpanDetail::ApplyAddressMode1D(ix, width, sampler.addressU, cx))
                return GpuSpanDetail::BorderTexelValue<ValueT>(sampler.borderColor);
            return texels[indexOf(cx)];
        };
        i32 x0 = 0;
        i32 yUnused = 0;
        i32 zUnused = 0;
        if constexpr(GpuSpanDetail::s_IsFloatFilterableTexel<ValueT>){
            if(sampler.filter == GpuCpuFilterMode::Linear){
                f32 tx = 0.0f;
                f32 tyUnused = 0.0f;
                f32 tzUnused = 0.0f;
                GpuSpanDetail::ComputeLinearTexelCoords3D(u, 0.0f, 0.0f, width, 1u, 1u, x0, yUnused, zUnused, tx, tyUnused, tzUnused);
                ValueT out{};
                GpuSpanDetail::StoreFilterFloatVec(VectorLerp(GpuSpanDetail::LoadFilterFloatVec(fetchTexel(x0)), GpuSpanDetail::LoadFilterFloatVec(fetchTexel(x0 + 1)), tx), out);
                return out;
            }
        }
        GpuSpanDetail::ComputeNearestTexelCoords3D(u, 0.0f, 0.0f, width, 1u, 1u, x0, yUnused, zUnused);
        return fetchTexel(x0);
    }

    [[nodiscard]] ValueT sample(const GpuCpuSampler& sampler, const f32 u)const noexcept{
        return mipLevels.empty() ? sampleSingleMip(sampler, u) : sampleLevel(sampler, u, sampler.mipLodBias);
    }
    [[nodiscard]] ValueT sampleUniform(const GpuCpuSampler& s, const f32 u)const noexcept{ return sample(s, u); }
    [[nodiscard]] ValueT sampleLevel(const GpuCpuSampler& sampler, const f32 u, const f32 lod)const noexcept{
        return GpuSpanDetail::SampleMipFiltered<ValueT>(*this, sampler, lod, [&](const GpuCpuTexture1D<T>& mv)noexcept{
            return mv.sampleSingleMip(sampler, u);
        });
    }
    [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& s, const f32 u, const f32 lod)const noexcept{ return sampleLevel(s, u, lod); }
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& sampler, const f32 u, const f32 ddx, const f32 ddy)const noexcept{
        const SIMDVectorSingle ddxv = VectorAbs(VectorSet(ddx, ddy, 0.0f, 0.0f));
        const SIMDVectorSingle scaled = VectorMultiply(ddxv, VectorReplicate(static_cast<f32>(width)));
        const SIMDVectorSingle rhoVec = VectorMax(scaled, VectorSplatY(scaled));
        const f32 rho = VectorGetX(rhoVec);
        const f32 lod = (rho > 0.0f) ? (VectorGetX(VectorLog2(rhoVec)) + sampler.mipLodBias) : sampler.mipLodBias;
        return sampleLevel(sampler, u, lod);
    }
    [[nodiscard]] ValueT sampleGradUniform(const GpuCpuSampler& s, const f32 u, const f32 ddx, const f32 ddy)const noexcept{ return sampleGrad(s, u, ddx, ddy); }
    [[nodiscard]] ValueT sampleBias(const GpuCpuSampler& s, const f32 u, const f32 bias)const noexcept{ return sampleLevel(s, u, bias + s.mipLodBias); }
    [[nodiscard]] ValueT sampleBiasUniform(const GpuCpuSampler& s, const f32 u, const f32 bias)const noexcept{ return sampleBias(s, u, bias); }
    [[nodiscard]] f32 sampleCmpLevelZero(const GpuCpuSamplerComparison& sampler, const f32 u, const f32 cmpValue)const noexcept{
        if(!valid())
            return 0.0f;
        const auto fetchScalar = [&](const i32 ix)noexcept -> f32{
            u32 cx = 0u;
            if(!GpuSpanDetail::ApplyAddressMode1D(ix, width, sampler.addressU, cx))
                return sampler.borderColor.x;
            return GpuSpanDetail::ExtractFloatChannel0(texels[indexOf(cx)]);
        };
        i32 x0 = 0;
        i32 yUnused = 0;
        i32 zUnused = 0;
        if(sampler.filter == GpuCpuFilterMode::Point){
            GpuSpanDetail::ComputeNearestTexelCoords3D(u, 0.0f, 0.0f, width, 1u, 1u, x0, yUnused, zUnused);
            const f32 s = fetchScalar(x0);
            const SIMDVectorSingle passBits = GpuSpanDetail::ApplyCompareOp4(sampler.compareOp, VectorReplicate(cmpValue), VectorSet(s, s, s, s));
            return VectorGetX(passBits);
        }
        f32 tx = 0.0f;
        f32 tyUnused = 0.0f;
        f32 tzUnused = 0.0f;
        GpuSpanDetail::ComputeLinearTexelCoords3D(u, 0.0f, 0.0f, width, 1u, 1u, x0, yUnused, zUnused, tx, tyUnused, tzUnused);
        const SIMDVectorSingle samples = VectorSet(fetchScalar(x0), fetchScalar(x0 + 1), 0.0f, 0.0f);
        const SIMDVectorSingle passBits = GpuSpanDetail::ApplyCompareOp4(sampler.compareOp, VectorReplicate(cmpValue), samples);
        return VectorGetX(VectorLerp(passBits, VectorSplatY(passBits), tx));
    }
    [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuCpuSamplerComparison& s, const f32 u, const f32 cmpValue)const noexcept{ return sampleCmpLevelZero(s, u, cmpValue); }
};


template<typename T>
struct GpuCpuTexture2DMS{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    u32 width = 0u;
    u32 height = 0u;
    u32 sampleCount = 1u;
    u32 rowPitchTexels = 0u;


    constexpr GpuCpuTexture2DMS()noexcept = default;
    constexpr GpuCpuTexture2DMS(const Span<T> inTexels, const u32 inWidth, const u32 inHeight, const u32 inSampleCount = 1u, const u32 inRowPitchTexels = 0u)noexcept
        : texels(inTexels)
        , width(inWidth)
        , height(inHeight)
        , sampleCount(inSampleCount != 0u ? inSampleCount : 1u)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    constexpr GpuCpuTexture2DMS(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inSampleCount = 1u, const u32 inRowPitchTexels = 0u)noexcept
        : texels(inData, static_cast<usize>(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth) * static_cast<usize>(inHeight) * static_cast<usize>(inSampleCount != 0u ? inSampleCount : 1u))
        , width(inWidth)
        , height(inHeight)
        , sampleCount(inSampleCount != 0u ? inSampleCount : 1u)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture2DMS<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture2DMS(ContainerT& inContainer, const u32 inWidth, const u32 inHeight, const u32 inSampleCount = 1u, const u32 inRowPitchTexels = 0u)noexcept
        : texels(inContainer.data(), inContainer.size())
        , width(inWidth)
        , height(inHeight)
        , sampleCount(inSampleCount != 0u ? inSampleCount : 1u)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture2DMS(const GpuCpuTexture2DMS<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , width(mutableTex.width)
        , height(mutableTex.height)
        , sampleCount(mutableTex.sampleCount)
        , rowPitchTexels(mutableTex.rowPitchTexels)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        if(texels.data() == nullptr || width == 0u || height == 0u || sampleCount == 0u || rowPitchTexels < width)
            return false;
        const auto rowOffsetRes = TryMultiply<usize>(static_cast<usize>(height - 1u), static_cast<usize>(rowPitchTexels));
        if(!rowOffsetRes.has_value() || rowOffsetRes.value() > Limit<usize>::s_Max - static_cast<usize>(width))
            return false;
        const usize sliceTexels = rowOffsetRes.value() + static_cast<usize>(width);
        const auto requiredRes = TryMultiply<usize>(sliceTexels, static_cast<usize>(sampleCount));
        return requiredRes.has_value() && texels.size() >= requiredRes.value();
    }
    [[nodiscard]] constexpr UInt3U getDimensions()const noexcept{
        return UInt3U(width, height, sampleCount);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr ValueT load(const CoordT& coord, const i32 sampleIndex = 0)const noexcept{
        if(!valid())
            return ValueT{};
        const u32 cx = Min<u32>(GpuSpanDetail::ClampCoordToU32(coord.x), width - 1u);
        const u32 cy = Min<u32>(GpuSpanDetail::ClampCoordToU32(coord.y), height - 1u);
        const u32 cs = Min<u32>(GpuSpanDetail::ClampCoordToU32(sampleIndex), sampleCount - 1u);
        const usize idx = (static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels) + static_cast<usize>(cx)) * static_cast<usize>(sampleCount) + static_cast<usize>(cs);
        return (idx < texels.size()) ? texels[idx] : ValueT{};
    }
    template<typename CoordT>
    [[nodiscard]] constexpr ValueT loadUniform(const CoordT& coord, const i32 sampleIndex = 0)const noexcept{
        return load(coord, sampleIndex);
    }
    [[nodiscard]] constexpr Float2U getSamplePosition(const i32 sampleIndex)const noexcept{
        if(sampleCount == 1u)
            return Float2U(0.0f, 0.0f);
        if(sampleCount == 2u){
            static constexpr Float2U kPos2[2] = { { 0.25f, 0.25f }, { -0.25f, -0.25f } };
            return kPos2[static_cast<u32>(sampleIndex) & 1u];
        }
        if(sampleCount == 4u){
            static constexpr Float2U kPos4[4] = { { -0.125f, -0.375f }, { 0.375f, -0.125f }, { -0.375f, 0.125f }, { 0.125f, 0.375f } };
            return kPos4[static_cast<u32>(sampleIndex) & 3u];
        }
        if(sampleCount == 8u){
            static constexpr Float2U kPos8[8] = {
                {  0.0625f, -0.1875f }, { -0.0625f,  0.1875f }, {  0.3125f,  0.0625f }, { -0.1875f, -0.3125f },
                { -0.3125f,  0.3125f }, { -0.4375f, -0.0625f }, {  0.1875f,  0.4375f }, {  0.4375f, -0.4375f },
            };
            return kPos8[static_cast<u32>(sampleIndex) & 7u];
        }
        if(sampleCount == 16u){
            static constexpr Float2U kPos16[16] = {
                {  0.0625f,  0.0625f }, { -0.0625f, -0.1875f }, { -0.1875f,  0.1250f }, {  0.2500f, -0.0625f },
                { -0.3125f, -0.1250f }, {  0.1250f,  0.3125f }, {  0.3125f,  0.1875f }, {  0.1875f, -0.3125f },
                { -0.1250f,  0.3750f }, {  0.0000f, -0.4375f }, { -0.2500f, -0.3750f }, { -0.3750f,  0.2500f },
                { -0.5000f,  0.0000f }, {  0.4375f, -0.2500f }, {  0.3750f,  0.4375f }, { -0.4375f, -0.5000f },
            };
            return kPos16[static_cast<u32>(sampleIndex) & 15u];
        }
        FOUNDATION_ASSERT(false && "Unsupported MSAA sample count");
        return Float2U(0.0f, 0.0f);
    }
};


template<typename T>
struct GpuCpuTextureCubeArray{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    Span<const GpuCpuTextureMipLevel> mipLevels{};
    u32 faceSize = 0u;
    u32 cubeCount = 0u;
    u32 rowPitchTexels = 0u;
    u32 faceStrideTexels = 0u;


    constexpr GpuCpuTextureCubeArray()noexcept = default;
    constexpr GpuCpuTextureCubeArray(const Span<T> inTexels, const u32 inFaceSize, const u32 inCubeCount, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inTexels)
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , cubeCount(inCubeCount)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}
    constexpr GpuCpuTextureCubeArray(T* const inData, const u32 inFaceSize, const u32 inCubeCount, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels)) * 6u * static_cast<usize>(inCubeCount))
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , cubeCount(inCubeCount)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTextureCubeArray<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTextureCubeArray(ContainerT& inContainer, const u32 inFaceSize, const u32 inCubeCount, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inContainer.data(), inContainer.size())
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , cubeCount(inCubeCount)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTextureCubeArray(const GpuCpuTextureCubeArray<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , mipLevels(mutableTex.mipLevels)
        , faceSize(mutableTex.faceSize)
        , cubeCount(mutableTex.cubeCount)
        , rowPitchTexels(mutableTex.rowPitchTexels)
        , faceStrideTexels(mutableTex.faceStrideTexels)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        if(texels.data() == nullptr || faceSize == 0u || cubeCount == 0u || rowPitchTexels < faceSize)
            return false;
        const auto minFaceStrideRes = TryMultiply<usize>(static_cast<usize>(rowPitchTexels), static_cast<usize>(faceSize));
        if(!minFaceStrideRes.has_value() || static_cast<usize>(faceStrideTexels) < minFaceStrideRes.value())
            return false;
        const auto totalFacesRes = TryMultiply<usize>(static_cast<usize>(cubeCount), static_cast<usize>(6u));
        if(!totalFacesRes.has_value() || totalFacesRes.value() == 0u)
            return false;
        const auto faceBaseRes = TryMultiply<usize>(totalFacesRes.value() - 1u, static_cast<usize>(faceStrideTexels));
        if(!faceBaseRes.has_value())
            return false;
        const auto rowOffRes = TryMultiply<usize>(static_cast<usize>(faceSize - 1u), static_cast<usize>(rowPitchTexels));
        if(!rowOffRes.has_value() || rowOffRes.value() > Limit<usize>::s_Max - static_cast<usize>(faceSize))
            return false;
        const usize lastFaceTexel = rowOffRes.value() + static_cast<usize>(faceSize);
        if(faceBaseRes.value() > Limit<usize>::s_Max - lastFaceTexel)
            return false;
        return texels.size() >= faceBaseRes.value() + lastFaceTexel;
    }
    [[nodiscard]] constexpr u32 mipCount()const noexcept{
        return mipLevels.empty() ? (valid() ? 1u : 0u) : static_cast<u32>(mipLevels.size());
    }
    [[nodiscard]] constexpr UInt3U getDimensions()const noexcept{
        return UInt3U(faceSize, faceSize, cubeCount);
    }
    [[nodiscard]] constexpr UInt3U getDimensions(const u32 mip)const noexcept{
        if(mipLevels.empty())
            return UInt3U(faceSize, faceSize, cubeCount);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        return UInt3U(mipLevels[cm].width, mipLevels[cm].height, mipLevels[cm].depthOrSlices != 0u ? mipLevels[cm].depthOrSlices : cubeCount);
    }
    [[nodiscard]] GpuCpuTextureCubeArray<T> mipView(const u32 mip)const noexcept{
        if(!valid())
            return GpuCpuTextureCubeArray<T>{};
        if(mipLevels.empty())
            return GpuCpuTextureCubeArray<T>(texels, faceSize, cubeCount, rowPitchTexels, faceStrideTexels);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        const GpuCpuTextureMipLevel& lvl = mipLevels[cm];
        const u32 cubes = lvl.depthOrSlices != 0u ? lvl.depthOrSlices : cubeCount;
        if(static_cast<usize>(lvl.offsetTexels) >= texels.size() || lvl.width == 0u || cubes == 0u)
            return GpuCpuTextureCubeArray<T>{};
        const u32 pitch = lvl.rowPitchTexels != 0u ? lvl.rowPitchTexels : lvl.width;
        const u32 stride = lvl.slicePitchTexels != 0u ? lvl.slicePitchTexels : GpuSpanDetail::ComputeDefaultSlicePitchTexels(lvl.width, lvl.width, pitch, 0u);
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTextureCubeArray<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width, cubes, pitch, stride);
    }
    [[nodiscard]] GpuCpuTextureCube<T> cubeSliceView(const f32 arrayCoord)const noexcept{
        if(!valid())
            return GpuCpuTextureCube<T>{};
        const f32 rounded = VectorGetX(VectorFloor(VectorAdd(VectorReplicate(arrayCoord), VectorReplicate(0.5f))));
        const u32 ci = rounded <= 0.0f ? 0u : Min<u32>(static_cast<u32>(rounded), cubeCount - 1u);
        const usize cubeStride = static_cast<usize>(faceStrideTexels) * 6u;
        const usize off = static_cast<usize>(ci) * cubeStride;
        if(off >= texels.size())
            return GpuCpuTextureCube<T>{};
        const usize avail = Min<usize>(cubeStride, texels.size() - off);
        return GpuCpuTextureCube<T>(Span<T>(texels.data() + off, avail), faceSize, rowPitchTexels, faceStrideTexels);
    }

    template<typename Coord4T>
    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const Coord4T& coord)const noexcept{
        if(!valid())
            return ValueT{};
        return cubeSliceView(static_cast<f32>(coord.w)).sampleSingleMip(sampler, Float3U(static_cast<f32>(coord.x), static_cast<f32>(coord.y), static_cast<f32>(coord.z)));
    }
    template<typename Coord4T> [[nodiscard]] ValueT sample(const GpuCpuSampler& s, const Coord4T& c)const noexcept{
        return mipLevels.empty() ? sampleSingleMip(s, c) : sampleLevel(s, c, s.mipLodBias);
    }
    template<typename Coord4T> [[nodiscard]] ValueT sampleUniform(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return sample(s, c); }
    template<typename Coord4T>
    [[nodiscard]] ValueT sampleLevel(const GpuCpuSampler& s, const Coord4T& c, const f32 lod)const noexcept{
        return GpuSpanDetail::SampleMipFiltered<ValueT>(*this, s, lod, [&](const GpuCpuTextureCubeArray<T>& mv)noexcept{
            return mv.sampleSingleMip(s, c);
        });
    }
    template<typename Coord4T> [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& s, const Coord4T& c, const f32 lod)const noexcept{ return sampleLevel(s, c, lod); }
    template<typename Coord4T, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& s, const Coord4T& c, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(s, c, GpuSpanDetail::ComputeGradLod3D(ddx, ddy, faceSize, faceSize, faceSize, s.mipLodBias));
    }
    template<typename Coord4T, typename GradXT, typename GradYT> [[nodiscard]] ValueT sampleGradUniform(const GpuCpuSampler& s, const Coord4T& c, const GradXT& dx, const GradYT& dy)const noexcept{ return sampleGrad(s, c, dx, dy); }
    template<typename Coord4T> [[nodiscard]] ValueT sampleBias(const GpuCpuSampler& s, const Coord4T& c, const f32 bias)const noexcept{ return sampleLevel(s, c, bias + s.mipLodBias); }
    template<typename Coord4T> [[nodiscard]] ValueT sampleBiasUniform(const GpuCpuSampler& s, const Coord4T& c, const f32 bias)const noexcept{ return sampleBias(s, c, bias); }
    template<typename Coord4T>
    [[nodiscard]] f32 sampleCmpLevelZero(const GpuCpuSamplerComparison& sampler, const Coord4T& c, const f32 cmpValue)const noexcept{
        if(!valid())
            return 0.0f;
        return cubeSliceView(static_cast<f32>(c.w)).sampleCmpLevelZero(sampler, Float3U(static_cast<f32>(c.x), static_cast<f32>(c.y), static_cast<f32>(c.z)), cmpValue);
    }
    template<typename Coord4T> [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuCpuSamplerComparison& s, const Coord4T& c, const f32 cmpValue)const noexcept{ return sampleCmpLevelZero(s, c, cmpValue); }
    template<u32 Channel, typename Coord4T>
    [[nodiscard]] auto gatherChannel(const GpuCpuSampler& sampler, const Coord4T& c)const noexcept{
        if(!valid())
            return GpuSpanDetail::PackGatherVec4<Channel>(ValueT{}, ValueT{}, ValueT{}, ValueT{});
        return cubeSliceView(static_cast<f32>(c.w)).template gatherChannel<Channel>(sampler, Float3U(static_cast<f32>(c.x), static_cast<f32>(c.y), static_cast<f32>(c.z)));
    }
    template<typename Coord4T> [[nodiscard]] auto gatherRed(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherChannel<0u>(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherRedUniform(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherRed(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherGreen(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherChannel<1u>(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherGreenUniform(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherGreen(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherBlue(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherChannel<2u>(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherBlueUniform(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherBlue(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherAlpha(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherChannel<3u>(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherAlphaUniform(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherAlpha(s, c); }
};


template<typename T>
using GpuConstCpuTexture1D = GpuCpuTexture1D<const std::remove_const_t<T>>;
template<typename T>
using GpuConstCpuTexture2DMS = GpuCpuTexture2DMS<const std::remove_const_t<T>>;
template<typename T>
using GpuConstCpuTextureCubeArray = GpuCpuTextureCubeArray<const std::remove_const_t<T>>;


template<typename DstT>
struct GpuCpuMappedConstant{
    DstT value{};
    b8 isValid = false;


    [[nodiscard]] constexpr b8 valid()const noexcept{ return isValid; }
    [[nodiscard]] constexpr DstT load()const noexcept{ return isValid ? value : DstT{}; }
    [[nodiscard]] constexpr DstT loadUniform()const noexcept{ return load(); }
};


template<typename SrcT, typename DstT>
struct GpuCpuMappedSpan{
    using ConvertFn = DstT (*)(const SrcT&, b8)noexcept;

    Span<const SrcT> source{};
    ConvertFn convert = nullptr;
    b8 isParallel = false;


    [[nodiscard]] constexpr b8 valid()const noexcept{ return source.data() != nullptr && convert != nullptr; }
    [[nodiscard]] constexpr usize size()const noexcept{ return source.size(); }
    [[nodiscard]] static constexpr usize elementSize()noexcept{
        if constexpr(requires{ typename DstT::__AdhdSlotType; })
            return sizeof(typename DstT::__AdhdSlotType);
        else
            return sizeof(SrcT);
    }
    [[nodiscard]] constexpr usize size_bytes()const noexcept{ return size() * elementSize(); }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return source.empty(); }
    [[nodiscard]] DstT operator[](const usize idx)const noexcept{
        return (idx < source.size() && convert != nullptr) ? convert(source[idx], isParallel) : DstT{};
    }
    [[nodiscard]] DstT loadUniform(const usize idx)const noexcept{ return (*this)[idx]; }
};


template<typename DstT, typename SrcT>
[[nodiscard]] inline GpuCpuMappedSpan<SrcT, DstT> MakeGpuCpuMappedSpan(
    const Span<const SrcT> inSource,
    DstT (*inConvert)(const SrcT&, b8)noexcept,
    const b8 inParallel
)noexcept{
    return GpuCpuMappedSpan<SrcT, DstT>{ inSource, inConvert, inParallel };
}


template<typename T>
[[nodiscard]] constexpr b8 AdhdCpuSpanValid(const Span<T> base)noexcept{
    return base.data() != nullptr;
}

template<typename SrcT, typename DstT>
[[nodiscard]] constexpr b8 AdhdCpuSpanValid(const GpuCpuMappedSpan<SrcT, DstT> base)noexcept{
    return base.valid();
}


template<typename T>
[[nodiscard]] constexpr Span<T> AdhdCpuElementSubspan(const Span<T> base, const u64 first, const u64 count = Limit<u32>::s_Max, const usize elementSize = sizeof(T))noexcept{
    if(!base.data() || !elementSize || first > Limit<u32>::s_Max / elementSize || first > base.size() || count > Limit<u32>::s_Max)
        return {};
    const usize start = static_cast<usize>(first);
    return base.subspan(start, Min<usize>(static_cast<usize>(count), base.size() - start));
}

template<typename SrcT, typename DstT>
[[nodiscard]] constexpr GpuCpuMappedSpan<SrcT, DstT> AdhdCpuElementSubspan(const GpuCpuMappedSpan<SrcT, DstT> base, const u64 first, const u64 count = Limit<u32>::s_Max)noexcept{
    return { AdhdCpuElementSubspan(base.source, first, count, base.elementSize()), base.convert, base.isParallel };
}


template<typename T>
[[nodiscard]] constexpr Span<T> AdhdCpuByteSubspan(const Span<T> base, const u64 count, const u64 relativeByteOffset = 0u)noexcept{
    if(relativeByteOffset % sizeof(T) != 0u)
        return {};
    return AdhdCpuElementSubspan(base, relativeByteOffset / sizeof(T), count);
}

template<typename SrcT, typename DstT>
[[nodiscard]] constexpr GpuCpuMappedSpan<SrcT, DstT> AdhdCpuByteSubspan(const GpuCpuMappedSpan<SrcT, DstT> base, const u64 count, const u64 relativeByteOffset = 0u)noexcept{
    if(relativeByteOffset % base.elementSize() != 0u)
        return {};
    return AdhdCpuElementSubspan(base, relativeByteOffset / base.elementSize(), count);
}


namespace GpuCpuRayConstants{
    inline constexpr u32 s_RayFlagNone = 0x00u;
    inline constexpr u32 s_RayFlagForceOpaque = 0x01u;
    inline constexpr u32 s_RayFlagForceNonOpaque = 0x02u;
    inline constexpr u32 s_RayFlagAcceptFirstHitAndEndSearch = 0x04u;
    inline constexpr u32 s_RayFlagSkipClosestHitShader = 0x08u;
    inline constexpr u32 s_RayFlagCullBackFacingTriangles = 0x10u;
    inline constexpr u32 s_RayFlagCullFrontFacingTriangles = 0x20u;
    inline constexpr u32 s_RayFlagCullOpaque = 0x40u;
    inline constexpr u32 s_RayFlagCullNonOpaque = 0x80u;
    inline constexpr u32 s_RayFlagSkipTriangles = 0x100u;
    inline constexpr u32 s_RayFlagSkipProceduralPrimitives = 0x200u;

    inline constexpr u32 s_CommittedNothing = 0u;
    inline constexpr u32 s_CommittedTriangleHit = 1u;
    inline constexpr u32 s_CommittedProceduralPrimitiveHit = 2u;
    inline constexpr u32 s_CandidateNonOpaqueTriangle = 0u;
    inline constexpr u32 s_CandidateProceduralPrimitive = 1u;
    inline constexpr u32 s_HitKindTriangleFrontFace = 0xFEu;
    inline constexpr u32 s_HitKindTriangleBackFace = 0xFFu;
};


struct GpuCpuRayDesc{
    Float3U Origin{};
    f32 TMin = 0.0f;
    Float3U Direction{};
    f32 TMax = 0.0f;
};


struct GpuCpuAccelTriangle{
    Float3U v0{};
    Float3U v1{};
    Float3U v2{};
    u32 instanceId = 0u;
    u32 instanceIndex = 0u;
    u32 primitiveIndex = 0u;
    u32 geometryIndex = 0u;
    u32 instanceMask = 0xFFu;
    b8 isOpaque = true;
    Float34U objectToWorld3x4 = []()noexcept{
        Float34U m{};
        m._11 = 1.0f;
        m._22 = 1.0f;
        m._33 = 1.0f;
        return m;
    }();
    Float34U worldToObject3x4 = []()noexcept{
        Float34U m{};
        m._11 = 1.0f;
        m._22 = 1.0f;
        m._33 = 1.0f;
        return m;
    }();
};


struct GpuCpuAccelStruct{
    Span<const GpuCpuAccelTriangle> triangles{};


    constexpr GpuCpuAccelStruct()noexcept = default;
    constexpr GpuCpuAccelStruct(const Span<const GpuCpuAccelTriangle> inTriangles)noexcept
        : triangles(inTriangles)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<const GpuCpuAccelTriangle>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuAccelStruct>)
        && requires(const ContainerT& c){ Span<const GpuCpuAccelTriangle>(c.data(), c.size()); }
    constexpr GpuCpuAccelStruct(const ContainerT& inTriangles)noexcept
        : triangles(inTriangles.data(), inTriangles.size())
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return triangles.data() != nullptr; }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return triangles.empty(); }
    [[nodiscard]] constexpr usize size()const noexcept{ return triangles.size(); }
    [[nodiscard]] constexpr const GpuCpuAccelStruct& get()const noexcept{ return *this; }
    [[nodiscard]] constexpr const GpuCpuAccelStruct& getUniform()const noexcept{ return *this; }
};


struct GpuDualAccelStruct{
    GpuAccelStruct gpu{};
    GpuCpuAccelStruct cpu{};


    constexpr GpuDualAccelStruct()noexcept = default;
    constexpr GpuDualAccelStruct(const GpuAccelStruct inGpu, const GpuCpuAccelStruct inCpu)noexcept
        : gpu(inGpu)
        , cpu(inCpu)
    {}
    constexpr GpuDualAccelStruct(const GpuAccelStruct inGpu, const Span<const GpuCpuAccelTriangle> inTriangles)noexcept
        : gpu(inGpu)
        , cpu(inTriangles)
    {}


    [[nodiscard]] constexpr b8 validGpu()const noexcept{ return gpu.valid(); }
    [[nodiscard]] constexpr b8 validCpu()const noexcept{ return cpu.valid(); }
    [[nodiscard]] constexpr b8 canRunCpu()const noexcept{ return validCpu(); }
    [[nodiscard]] constexpr u64 pendingUploadBytes()const noexcept{ return 0u; }
    [[nodiscard]] constexpr b8 valid()const noexcept{ return gpu.valid() || cpu.valid(); }
};


class GpuCpuBindlessTable final{
public:
    static constexpr usize s_InlineSlots = 64u;


    struct BufferEntry{
        u32 slot = 0xffffffffu;
        b8 isWritable = false;
        const void* typeTag = nullptr;
        usize elemAlign = 1u;
        void* data = nullptr;
        usize byteSize = 0u;
    };

    struct ConstantEntry{
        u32 slot = 0xffffffffu;
        const void* typeTag = nullptr;
        usize valueAlign = 1u;
        const void* data = nullptr;
        usize byteSize = 0u;
    };

    struct TextureEntry{
        u32 slot = 0xffffffffu;
        u8 dimKind = 0u;
        b8 isWritable = false;
        const void* typeTag = nullptr;
        usize elemAlign = 1u;
        void* data = nullptr;
        usize texelCount = 0u;
        usize elemByteSize = 0u;
        const GpuCpuTextureMipLevel* mipLevels = nullptr;
        usize mipCount = 0u;
        u32 width = 0u;
        u32 height = 0u;
        u32 depthOrArray = 0u;
        u32 rowPitchTexels = 0u;
        u32 slicePitchTexels = 0u;
    };

    struct SamplerEntry{
        u32 slot = 0xffffffffu;
        GpuCpuSampler sampler{};
    };

    struct SamplerComparisonEntry{
        u32 slot = 0xffffffffu;
        GpuCpuSamplerComparison sampler{};
    };

    struct AccelStructEntry{
        u32 slot = 0xffffffffu;
        GpuCpuAccelStruct accel{};
    };

    struct DeviceAddressEntry{
        u64 baseAddress = 0u;
        u64 byteSize = 0u;
        b8 isWritable = false;
        const void* typeTag = nullptr;
        void* data = nullptr;
    };


public:
    constexpr GpuCpuBindlessTable()noexcept = default;
    GpuCpuBindlessTable(const GpuCpuBindlessTable&) = delete;
    GpuCpuBindlessTable& operator=(const GpuCpuBindlessTable&) = delete;

    [[nodiscard]] static const GpuCpuBindlessTable*& CurrentStorage()noexcept{
        static thread_local const GpuCpuBindlessTable* s_Current = nullptr;
        return s_Current;
    }

    [[nodiscard]] static const GpuCpuBindlessTable* Current()noexcept{
        return CurrentStorage();
    }

    template<auto Resolver, typename... Args>
    [[nodiscard]] static auto ResolveCurrent(const Args... args)noexcept{
        const GpuCpuBindlessTable* const table = Current();
        using Resource = decltype((table->*Resolver)(args...));
        return table ? (table->*Resolver)(args...) : Resource{};
    }

    void clear()noexcept{
        m_buffers.clear();
        m_rawBuffers.clear();
        m_constants.clear();
        m_textures.clear();
        m_samplers.clear();
        m_samplerComparisons.clear();
        m_accels.clear();
        m_deviceAddresses.clear();
    }

    template<typename T>
    b8 bindBuffer(const u64 slot, const Span<T> span)noexcept{
        using ValueT = std::remove_const_t<T>;
        const auto byteSizeRes = TryMultiply<usize>(span.size(), sizeof(ValueT));
        if(!byteSizeRes.has_value())
            return false;
        BufferEntry* const e = m_buffers.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->isWritable = !std::is_const_v<T>;
        e->typeTag = TypeTag<ValueT>();
        e->elemAlign = alignof(ValueT);
        e->data = const_cast<void*>(static_cast<const void*>(span.data()));
        e->byteSize = byteSizeRes.value();
        return true;
    }
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<std::remove_pointer_t<decltype(std::declval<ContainerT&>().data())>>>)
        && requires(ContainerT& c){ c.data(); c.size(); }
    b8 bindBuffer(const u64 slot, ContainerT& container)noexcept{
        using ElemT = std::remove_pointer_t<decltype(container.data())>;
        return bindBuffer<ElemT>(slot, Span<ElemT>(container.data(), container.size()));
    }

    b8 bindRawBuffer(const u64 slot, const Span<u8> bytes)noexcept{
        BufferEntry* const e = m_rawBuffers.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->isWritable = true;
        e->typeTag = TypeTag<u8>();
        e->elemAlign = 1u;
        e->data = bytes.data();
        e->byteSize = bytes.size();
        return true;
    }
    b8 bindRawBuffer(const u64 slot, const Span<const u8> bytes)noexcept{
        BufferEntry* const e = m_rawBuffers.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->isWritable = false;
        e->typeTag = TypeTag<u8>();
        e->elemAlign = 1u;
        e->data = const_cast<u8*>(bytes.data());
        e->byteSize = bytes.size();
        return true;
    }

    template<typename T>
    b8 bindConstant(const u64 slot, const T& value)noexcept{
        using ValueT = std::remove_const_t<T>;
        ConstantEntry* const e = m_constants.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->typeTag = TypeTag<ValueT>();
        e->valueAlign = alignof(ValueT);
        e->data = &value;
        e->byteSize = sizeof(ValueT);
        return true;
    }
    template<typename T>
    b8 bindConstant(const u64, const T&&) = delete;

    template<typename T>
    b8 bindTexture1D(const u64 slot, const GpuCpuTexture1D<T>& tex)noexcept{
        return storeTexture(slot, 1u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), tex.mipLevels, tex.width, 1u, 1u, tex.width, 0u, !std::is_const_v<T>, tex.texels);
    }
    template<typename T>
    b8 bindTexture2D(const u64 slot, const GpuCpuTexture2D<T>& tex)noexcept{
        return storeTexture(slot, 2u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), tex.mipLevels, tex.width, tex.height, 1u, tex.rowPitchTexels, 0u, !std::is_const_v<T>, tex.texels);
    }
    template<typename T>
    b8 bindTexture3D(const u64 slot, const GpuCpuTexture3D<T>& tex)noexcept{
        return storeTexture(slot, 3u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), tex.mipLevels, tex.width, tex.height, tex.depth, tex.rowPitchTexels, tex.slicePitchTexels, !std::is_const_v<T>, tex.texels);
    }
    template<typename T>
    b8 bindTexture2DArray(const u64 slot, const GpuCpuTexture2DArray<T>& tex)noexcept{
        return storeTexture(slot, 4u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), tex.mipLevels, tex.width, tex.height, tex.arraySize, tex.rowPitchTexels, tex.slicePitchTexels, !std::is_const_v<T>, tex.texels);
    }
    template<typename T>
    b8 bindTexture2DMS(const u64 slot, const GpuCpuTexture2DMS<T>& tex)noexcept{
        return storeTexture(slot, 5u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), {}, tex.width, tex.height, tex.sampleCount, tex.rowPitchTexels, 0u, false, tex.texels);
    }
    template<typename T>
    b8 bindTextureCube(const u64 slot, const GpuCpuTextureCube<T>& tex)noexcept{
        return storeTexture(slot, 6u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), tex.mipLevels, tex.faceSize, tex.faceSize, 1u, tex.rowPitchTexels, tex.faceStrideTexels, false, tex.texels);
    }
    template<typename T>
    b8 bindTextureCubeArray(const u64 slot, const GpuCpuTextureCubeArray<T>& tex)noexcept{
        return storeTexture(slot, 7u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), tex.mipLevels, tex.faceSize, tex.faceSize, tex.cubeCount, tex.rowPitchTexels, tex.faceStrideTexels, false, tex.texels);
    }

    b8 bindSampler(const u64 slot, const GpuCpuSampler& sampler)noexcept{
        SamplerEntry* const e = m_samplers.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->sampler = sampler;
        return true;
    }
    b8 bindSamplerComparison(const u64 slot, const GpuCpuSamplerComparison& sampler)noexcept{
        SamplerComparisonEntry* const e = m_samplerComparisons.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->sampler = sampler;
        return true;
    }
    b8 bindAccelStruct(const u64 slot, const GpuCpuAccelStruct& accel)noexcept{
        AccelStructEntry* const e = m_accels.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->accel = accel;
        return true;
    }

    template<typename T>
    b8 bindBufferDeviceAddress(const u64 gpuAddress, const Span<T> span)noexcept{
        using ValueT = std::remove_const_t<T>;
        if(gpuAddress % alignof(ValueT) != 0u || reinterpret_cast<uintptr_t>(span.data()) % alignof(ValueT) != 0u)
            return false;
        const auto bytes = TryMultiply<u64>(static_cast<u64>(span.size()), sizeof(ValueT));
        return bytes.has_value() && bindDeviceAddress(gpuAddress, bytes.value(), !std::is_const_v<T>, TypeTag<ValueT>(), const_cast<ValueT*>(span.data()));
    }
    b8 bindRawBufferDeviceAddress(const u64 gpuAddress, const Span<u8> bytes)noexcept{
        return bindDeviceAddress(gpuAddress, static_cast<u64>(bytes.size()), true, nullptr, bytes.data());
    }
    b8 bindRawBufferDeviceAddress(const u64 gpuAddress, const Span<const u8> bytes)noexcept{
        return bindDeviceAddress(gpuAddress, static_cast<u64>(bytes.size()), false, nullptr, const_cast<u8*>(bytes.data()));
    }

    template<typename T>
    [[nodiscard]] Span<T> resolveBuffer(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const BufferEntry* const e = m_buffers.findBySlot(slot);
        if(!e || !e->data || (!std::is_const_v<T> && !e->isWritable)
            || e->typeTag != TypeTag<ValueT>()
            || (reinterpret_cast<uintptr_t>(e->data) % alignof(ValueT)) != 0u)
            return Span<T>{};
        const usize count = e->byteSize / sizeof(ValueT);
        if constexpr(std::is_const_v<T>)
            return Span<T>(static_cast<const ValueT*>(e->data), count);
        else
            return Span<T>(static_cast<ValueT*>(e->data), count);
    }

    template<typename T>
    [[nodiscard]] Span<T> resolveSpan(const u64 slot, const u64 count, const u64 byteOffset = 0u)const noexcept{
        return AdhdCpuByteSubspan(resolveBuffer<T>(slot), count, byteOffset);
    }

    template<typename T>
    [[nodiscard]] GpuCpuPtr<T> resolveBufferDeviceAddress(const u64 gpuAddress, const b8 isParallel = false)const noexcept{
        using ValueT = std::remove_const_t<T>;
        if(!gpuAddress || gpuAddress % alignof(ValueT) != 0u)
            return {};
        for(usize i = 0u; i < m_deviceAddresses.count; ++i){
            const DeviceAddressEntry& e = m_deviceAddresses.data()[i];
            if(gpuAddress < e.baseAddress || gpuAddress - e.baseAddress >= e.byteSize)
                continue;
            const u64 rel = gpuAddress - e.baseAddress;
            if((!std::is_const_v<T> && !e.isWritable)
                || (e.typeTag && (e.typeTag != TypeTag<ValueT>() || rel % sizeof(ValueT) != 0u)))
                return {};
            u8* const raw = static_cast<u8*>(e.data) + static_cast<usize>(rel);
            if(reinterpret_cast<uintptr_t>(raw) % alignof(ValueT) != 0u)
                return {};
            const usize count = static_cast<usize>((e.byteSize - rel) / sizeof(ValueT));
            return GpuCpuPtr<T>(Span<T>(reinterpret_cast<T*>(raw), count), isParallel);
        }
        return {};
    }

    [[nodiscard]] GpuCpuRawBuffer resolveRawBuffer(const u64 slot)const noexcept{
        const BufferEntry* const e = m_rawBuffers.findBySlot(slot);
        if(!e || !e->data)
            return GpuCpuRawBuffer{};
        return GpuCpuRawBuffer(Span<const u8>(static_cast<const u8*>(e->data), e->byteSize));
    }

    [[nodiscard]] GpuCpuRWRawBuffer resolveRWRawBuffer(const u64 slot, const bool isParallel = false)const noexcept{
        const BufferEntry* const e = m_rawBuffers.findBySlot(slot);
        if(!e || !e->data || !e->isWritable)
            return GpuCpuRWRawBuffer{};
        return GpuCpuRWRawBuffer(Span<u8>(static_cast<u8*>(e->data), e->byteSize), isParallel);
    }

    template<typename T>
    [[nodiscard]] GpuCpuConstant<T> resolveConstant(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const ConstantEntry* const e = m_constants.findBySlot(slot);
        if(!e || !e->data || e->byteSize < sizeof(ValueT)
            || e->typeTag != TypeTag<ValueT>()
            || (reinterpret_cast<uintptr_t>(e->data) % alignof(ValueT)) != 0u)
            return GpuCpuConstant<T>{};
        return GpuCpuConstant<T>(*static_cast<const ValueT*>(e->data));
    }

    template<typename T>
    [[nodiscard]] GpuCpuTexture1D<T> resolveTexture1D(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 1u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTexture1D<T>{};
        return GpuCpuTexture1D<T>(makeTexSpan<T>(*e), e->width, Span<const GpuCpuTextureMipLevel>(e->mipLevels, e->mipCount));
    }
    template<typename T>
    [[nodiscard]] GpuCpuTexture2D<T> resolveTexture2D(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 2u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTexture2D<T>{};
        return GpuCpuTexture2D<T>(makeTexSpan<T>(*e), e->width, e->height, e->rowPitchTexels, Span<const GpuCpuTextureMipLevel>(e->mipLevels, e->mipCount));
    }
    template<typename T>
    [[nodiscard]] GpuCpuTexture3D<T> resolveTexture3D(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 3u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTexture3D<T>{};
        return GpuCpuTexture3D<T>(makeTexSpan<T>(*e), e->width, e->height, e->depthOrArray, e->rowPitchTexels, e->slicePitchTexels, Span<const GpuCpuTextureMipLevel>(e->mipLevels, e->mipCount));
    }
    template<typename T>
    [[nodiscard]] GpuCpuTexture2DArray<T> resolveTexture2DArray(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 4u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTexture2DArray<T>{};
        return GpuCpuTexture2DArray<T>(makeTexSpan<T>(*e), e->width, e->height, e->depthOrArray, e->rowPitchTexels, e->slicePitchTexels, Span<const GpuCpuTextureMipLevel>(e->mipLevels, e->mipCount));
    }
    template<typename T>
    [[nodiscard]] GpuCpuTexture2DMS<T> resolveTexture2DMS(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 5u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTexture2DMS<T>{};
        return GpuCpuTexture2DMS<T>(makeTexSpan<T>(*e), e->width, e->height, e->depthOrArray, e->rowPitchTexels);
    }
    template<typename T>
    [[nodiscard]] GpuCpuTextureCube<T> resolveTextureCube(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 6u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTextureCube<T>{};
        return GpuCpuTextureCube<T>(makeTexSpan<T>(*e), e->width, e->rowPitchTexels, e->slicePitchTexels, Span<const GpuCpuTextureMipLevel>(e->mipLevels, e->mipCount));
    }
    template<typename T>
    [[nodiscard]] GpuCpuTextureCubeArray<T> resolveTextureCubeArray(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 7u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTextureCubeArray<T>{};
        return GpuCpuTextureCubeArray<T>(makeTexSpan<T>(*e), e->width, e->depthOrArray, e->rowPitchTexels, e->slicePitchTexels, Span<const GpuCpuTextureMipLevel>(e->mipLevels, e->mipCount));
    }
    [[nodiscard]] GpuCpuSampler resolveSampler(const u64 slot)const noexcept{
        const SamplerEntry* const e = m_samplers.findBySlot(slot);
        return e ? e->sampler : GpuCpuSampler{};
    }
    [[nodiscard]] GpuCpuSamplerComparison resolveSamplerComparison(const u64 slot)const noexcept{
        const SamplerComparisonEntry* const e = m_samplerComparisons.findBySlot(slot);
        return e ? e->sampler : GpuCpuSamplerComparison{};
    }
    [[nodiscard]] GpuCpuAccelStruct resolveAccelStruct(const u64 slot)const noexcept{
        const AccelStructEntry* const e = m_accels.findBySlot(slot);
        return e ? e->accel : GpuCpuAccelStruct{};
    }


private:
    template<typename EntryT, usize InlineCap = s_InlineSlots>
    struct EntryArray final{
        EntryT inlineEntries[InlineCap]{};
        EntryT* heapEntries = nullptr;
        usize count = 0u;
        usize capacity = InlineCap;

        constexpr EntryArray()noexcept = default;
        ~EntryArray()noexcept{
            delete[] heapEntries;
        }
        EntryArray(const EntryArray&) = delete;
        EntryArray& operator=(const EntryArray&) = delete;

        [[nodiscard]] constexpr const EntryT* data()const noexcept{ return heapEntries ? heapEntries : inlineEntries; }
        [[nodiscard]] constexpr EntryT* data()noexcept{ return heapEntries ? heapEntries : inlineEntries; }
        void clear()noexcept{ count = 0u; }

        [[nodiscard]] EntryT* allocNext()noexcept{
            if(count == capacity){
                if(capacity > Limit<usize>::s_Max / 2u)
                    return nullptr;
                const usize nextCap = capacity * 2u;
                EntryT* const nextHeap = new (std::nothrow) EntryT[nextCap];
                if(!nextHeap)
                    return nullptr;
                const EntryT* const src = data();
                for(usize i = 0u; i < count; ++i)
                    nextHeap[i] = src[i];
                delete[] heapEntries;
                heapEntries = nextHeap;
                capacity = nextCap;
            }
            return &data()[count++];
        }

        [[nodiscard]] EntryT* allocOrFindBySlot(const u64 slot)noexcept{
            const u32 checkedSlot = GpuSlotHandle::CheckedSlot(slot);
            if(checkedSlot == Limit<u32>::s_Max)
                return nullptr;
            EntryT* const arr = data();
            for(usize i = 0u; i < count; ++i){
                if(arr[i].slot == checkedSlot)
                    return &arr[i];
            }
            EntryT* const entry = allocNext();
            if(entry)
                entry->slot = checkedSlot;
            return entry;
        }

        [[nodiscard]] const EntryT* findBySlot(const u64 slot)const noexcept{
            if(slot >= Limit<u32>::s_Max)
                return nullptr;
            const EntryT* const arr = data();
            for(usize i = 0u; i < count; ++i){
                if(arr[i].slot == slot)
                    return &arr[i];
            }
            return nullptr;
        }
    };

    template<typename ValueT>
    [[nodiscard]] static const void* TypeTag()noexcept{
        static constexpr u8 s_Tag = 0u;
        return &s_Tag;
    }

    b8 bindDeviceAddress(const u64 gpuAddress, const u64 byteSize, const b8 isWritable, const void* const typeTag, void* const data)noexcept{
        if(!gpuAddress || !data || !byteSize || byteSize - 1u > Limit<u64>::s_Max - gpuAddress)
            return false;
        DeviceAddressEntry* entry = nullptr;
        for(usize i = 0u; i < m_deviceAddresses.count; ++i){
            DeviceAddressEntry& other = m_deviceAddresses.data()[i];
            if(other.baseAddress == gpuAddress)
                entry = &other;
            else if(other.baseAddress < gpuAddress ? gpuAddress - other.baseAddress < other.byteSize : other.baseAddress - gpuAddress < byteSize)
                return false;
        }
        if(!entry)
            entry = m_deviceAddresses.allocNext();
        if(!entry)
            return false;
        *entry = DeviceAddressEntry{ gpuAddress, byteSize, isWritable, typeTag, data };
        return true;
    }

    template<typename ElemT>
    b8 storeTexture(
        const u64 slot,
        const u8 dimKind,
        const usize elemByteSize,
        const void* const typeTag,
        const usize elemAlign,
        const Span<const GpuCpuTextureMipLevel> mips,
        const u32 width,
        const u32 height,
        const u32 depthOrArray,
        const u32 rowPitchTexels,
        const u32 slicePitchTexels,
        const b8 isWritable,
        const Span<ElemT> texels
    )noexcept{
        TextureEntry* const e = m_textures.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->dimKind = dimKind;
        e->isWritable = isWritable;
        e->typeTag = typeTag;
        e->elemAlign = elemAlign;
        e->data = const_cast<void*>(static_cast<const void*>(texels.data()));
        e->texelCount = texels.size();
        e->elemByteSize = elemByteSize;
        e->mipLevels = mips.data();
        e->mipCount = mips.size();
        e->width = width;
        e->height = height;
        e->depthOrArray = depthOrArray;
        e->rowPitchTexels = rowPitchTexels;
        e->slicePitchTexels = slicePitchTexels;
        return true;
    }

    [[nodiscard]] const TextureEntry* findTexture(
        const u64 slot,
        const u8 dimKind,
        const usize elemByteSize,
        const void* const typeTag,
        const usize elemAlign,
        const b8 requireWritable
    )const noexcept{
        const TextureEntry* const e = m_textures.findBySlot(slot);
        if(!e || !e->data || e->dimKind != dimKind || e->elemByteSize != elemByteSize
            || e->typeTag != typeTag
            || (reinterpret_cast<uintptr_t>(e->data) % elemAlign) != 0u
            || (requireWritable && !e->isWritable))
            return nullptr;
        return e;
    }

    template<typename T>
    [[nodiscard]] static Span<T> makeTexSpan(const TextureEntry& e)noexcept{
        using ValueT = std::remove_const_t<T>;
        if constexpr(std::is_const_v<T>)
            return Span<T>(static_cast<const ValueT*>(e.data), e.texelCount);
        else
            return Span<T>(static_cast<ValueT*>(e.data), e.texelCount);
    }


private:
    EntryArray<BufferEntry> m_buffers{};
    EntryArray<BufferEntry> m_rawBuffers{};
    EntryArray<ConstantEntry> m_constants{};
    EntryArray<TextureEntry> m_textures{};
    EntryArray<SamplerEntry> m_samplers{};
    EntryArray<SamplerComparisonEntry> m_samplerComparisons{};
    EntryArray<AccelStructEntry> m_accels{};
    EntryArray<DeviceAddressEntry, 16u> m_deviceAddresses{};
};


template<typename T>
T* GpuCpuPtr<T>::rawPointer(const usize idx)const noexcept{
    if(!m_origin || address < m_origin || m_origin % alignof(ValueT) != 0u || (address - m_origin) % sizeof(ValueT) != 0u)
        return nullptr;
    const u64 candidate = offset(idx).raw();
    if(!candidate)
        return nullptr;
    const usize index = static_cast<usize>((candidate - m_origin) / sizeof(ValueT));
    if(m_hostCount)
        return reinterpret_cast<T*>(static_cast<uintptr_t>(candidate));
    const auto resolved = GpuCpuBindlessTable::ResolveCurrent<&GpuCpuBindlessTable::resolveBufferDeviceAddress<T>>(m_origin, isParallel);
    return index < resolved.m_hostCount ? reinterpret_cast<T*>(static_cast<uintptr_t>(resolved.m_origin)) + index : nullptr;
}


class GpuCpuBindlessScope final{
public:
    explicit GpuCpuBindlessScope(const GpuCpuBindlessTable* const table)noexcept
        : m_previous(GpuCpuBindlessTable::CurrentStorage())
    {
        GpuCpuBindlessTable::CurrentStorage() = table;
    }
    explicit GpuCpuBindlessScope(const GpuCpuBindlessTable& table)noexcept
        : GpuCpuBindlessScope(&table)
    {}
    GpuCpuBindlessScope(const GpuCpuBindlessScope&) = delete;
    GpuCpuBindlessScope& operator=(const GpuCpuBindlessScope&) = delete;
    ~GpuCpuBindlessScope()noexcept{
        GpuCpuBindlessTable::CurrentStorage() = m_previous;
    }

private:
    const GpuCpuBindlessTable* m_previous = nullptr;
};

template<typename T, typename ContainerT>
[[nodiscard]] constexpr GpuConstCpuTexture2D<T> MakeGpuConstCpuTexture2D(const ContainerT& container, const u32 width, const u32 height)noexcept{
    return GpuConstCpuTexture2D<T>(Span<const std::remove_const_t<T>>(container.data(), container.size()), width, height);
}

template<typename T, typename ContainerT>
[[nodiscard]] constexpr GpuConstCpuTexture3D<T> MakeGpuConstCpuTexture3D(const ContainerT& container, const u32 width, const u32 height, const u32 depth)noexcept{
    return GpuConstCpuTexture3D<T>(Span<const std::remove_const_t<T>>(container.data(), container.size()), width, height, depth);
}

template<typename T, typename ContainerT>
[[nodiscard]] constexpr GpuConstCpuTexture2DArray<T> MakeGpuConstCpuTexture2DArray(const ContainerT& container, const u32 width, const u32 height, const u32 arraySize)noexcept{
    return GpuConstCpuTexture2DArray<T>(Span<const std::remove_const_t<T>>(container.data(), container.size()), width, height, arraySize);
}

template<typename T, typename ContainerT>
[[nodiscard]] constexpr GpuConstCpuTextureCube<T> MakeGpuConstCpuTextureCube(const ContainerT& container, const u32 faceSize)noexcept{
    return GpuConstCpuTextureCube<T>(Span<const std::remove_const_t<T>>(container.data(), container.size()), faceSize);
}


template<typename T>
struct GpuDualTextureCube{
    GpuTextureCube<T> gpu{};
    GpuCpuTextureCube<T> cpu{};


    constexpr GpuDualTextureCube()noexcept = default;
    constexpr GpuDualTextureCube(const GpuTextureCube<T> inGpu, const GpuCpuTextureCube<T>& inCpu)noexcept
        : gpu(inGpu)
        , cpu(inCpu)
    {}


    [[nodiscard]] constexpr b8 validGpu()const noexcept{ return gpu.valid(); }
    [[nodiscard]] constexpr b8 validCpu()const noexcept{ return cpu.valid(); }
    [[nodiscard]] constexpr b8 canRunCpu()const noexcept{ return validCpu(); }
    [[nodiscard]] constexpr u64 pendingUploadBytes()const noexcept{ return 0u; }
    [[nodiscard]] constexpr b8 valid()const noexcept{ return gpu.valid() || cpu.valid(); }
    [[nodiscard]] constexpr GpuConstCpuTextureCube<T> readOnlyCpu()const noexcept{
        return GpuConstCpuTextureCube<T>(cpu);
    }
};


template<u32 StaticFlags = 0u>
struct GpuCpuRayQuery{
    GpuCpuAccelStruct m_accel{};
    GpuCpuRayDesc m_ray{};
    u32 m_rayFlags = StaticFlags;
    u32 m_instanceMask = 0xFFu;
    usize m_cursor = 0u;
    b8 m_done = true;

    u32 m_committedStatus = GpuCpuRayConstants::s_CommittedNothing;
    f32 m_committedT = 0.0f;
    u32 m_committedInstanceId = 0u;
    u32 m_committedInstanceIndex = 0u;
    u32 m_committedPrimitiveIndex = 0u;
    u32 m_committedGeometryIndex = 0u;
    Float2U m_committedBary{};
    b8 m_committedFrontFace = true;
    Float34U m_committedObjectToWorld3x4 = Identity3x4();
    Float34U m_committedWorldToObject3x4 = Identity3x4();

    b8 m_hasCandidate = false;
    u32 m_candidateType = GpuCpuRayConstants::s_CandidateNonOpaqueTriangle;
    f32 m_candidateT = 0.0f;
    u32 m_candidateInstanceId = 0u;
    u32 m_candidateInstanceIndex = 0u;
    u32 m_candidatePrimitiveIndex = 0u;
    u32 m_candidateGeometryIndex = 0u;
    Float2U m_candidateBary{};
    b8 m_candidateFrontFace = true;
    Float34U m_candidateObjectToWorld3x4 = Identity3x4();
    Float34U m_candidateWorldToObject3x4 = Identity3x4();


    [[nodiscard]] static Float34U Identity3x4()noexcept{
        Float34U m{};
        m._11 = 1.0f;
        m._22 = 1.0f;
        m._33 = 1.0f;
        return m;
    }

    void TraceRayInline(
        const GpuCpuAccelStruct& accel,
        const u32 rayFlags,
        const u32 instanceMask,
        const GpuCpuRayDesc& ray
    )noexcept{
        m_accel = accel;
        m_ray = ray;
        m_rayFlags = StaticFlags | rayFlags;
        m_instanceMask = instanceMask;
        m_cursor = 0u;
        m_committedStatus = GpuCpuRayConstants::s_CommittedNothing;
        m_committedT = ray.TMax;
        m_committedObjectToWorld3x4 = Identity3x4();
        m_committedWorldToObject3x4 = Identity3x4();
        m_hasCandidate = false;
        m_candidateType = GpuCpuRayConstants::s_CandidateNonOpaqueTriangle;
        m_candidateObjectToWorld3x4 = Identity3x4();
        m_candidateWorldToObject3x4 = Identity3x4();
        m_done = !accel.valid() || accel.empty() || ray.TMax < ray.TMin;
    }

    [[nodiscard]] b8 Proceed()noexcept{
        m_hasCandidate = false;
        if(m_done)
            return false;
        if((m_rayFlags & GpuCpuRayConstants::s_RayFlagSkipTriangles) != 0u){
            m_done = true;
            return false;
        }
        const SIMDVectorSingle rayOrg = LoadFloat(m_ray.Origin);
        const SIMDVectorSingle rayDir = LoadFloat(m_ray.Direction);
        while(m_cursor < m_accel.triangles.size()){
            const GpuCpuAccelTriangle& tri = m_accel.triangles[m_cursor++];
            if((tri.instanceMask & m_instanceMask) == 0u)
                continue;
            b8 opaque = tri.isOpaque;
            if((m_rayFlags & GpuCpuRayConstants::s_RayFlagForceOpaque) != 0u)
                opaque = true;
            else if((m_rayFlags & GpuCpuRayConstants::s_RayFlagForceNonOpaque) != 0u)
                opaque = false;
            if(opaque && (m_rayFlags & GpuCpuRayConstants::s_RayFlagCullOpaque) != 0u)
                continue;
            if(!opaque && (m_rayFlags & GpuCpuRayConstants::s_RayFlagCullNonOpaque) != 0u)
                continue;

            const SIMDVectorSingle v0 = LoadFloat(tri.v0);
            const SIMDVectorSingle e1 = VectorSubtract(LoadFloat(tri.v1), v0);
            const SIMDVectorSingle e2 = VectorSubtract(LoadFloat(tri.v2), v0);
            const SIMDVectorSingle pvec = Vector3Cross(rayDir, e2);
            const f32 det = VectorGetX(Vector3Dot(e1, pvec));
            if(det > -1e-7f && det < 1e-7f)
                continue;
            const b8 frontFace = (det > 0.0f);
            if(!frontFace && (m_rayFlags & GpuCpuRayConstants::s_RayFlagCullBackFacingTriangles) != 0u)
                continue;
            if(frontFace && (m_rayFlags & GpuCpuRayConstants::s_RayFlagCullFrontFacingTriangles) != 0u)
                continue;

            const f32 invDet = 1.0f / det;
            const SIMDVectorSingle tvec = VectorSubtract(rayOrg, v0);
            const f32 u = VectorGetX(Vector3Dot(tvec, pvec)) * invDet;
            if(u < 0.0f || u > 1.0f)
                continue;
            const SIMDVectorSingle qvec = Vector3Cross(tvec, e1);
            const f32 v = VectorGetX(Vector3Dot(rayDir, qvec)) * invDet;
            if(v < 0.0f || (u + v) > 1.0f)
                continue;
            const f32 t = VectorGetX(Vector3Dot(e2, qvec)) * invDet;
            if(t < m_ray.TMin || t > m_committedT)
                continue;

            if(opaque){
                m_committedStatus = GpuCpuRayConstants::s_CommittedTriangleHit;
                m_committedT = t;
                m_committedInstanceId = tri.instanceId;
                m_committedInstanceIndex = tri.instanceIndex;
                m_committedPrimitiveIndex = tri.primitiveIndex;
                m_committedGeometryIndex = tri.geometryIndex;
                m_committedBary = Float2U(u, v);
                m_committedFrontFace = frontFace;
                m_committedObjectToWorld3x4 = tri.objectToWorld3x4;
                m_committedWorldToObject3x4 = tri.worldToObject3x4;
                if((m_rayFlags & GpuCpuRayConstants::s_RayFlagAcceptFirstHitAndEndSearch) != 0u){
                    m_done = true;
                    return false;
                }
            }
            else{
                m_hasCandidate = true;
                m_candidateType = GpuCpuRayConstants::s_CandidateNonOpaqueTriangle;
                m_candidateT = t;
                m_candidateInstanceId = tri.instanceId;
                m_candidateInstanceIndex = tri.instanceIndex;
                m_candidatePrimitiveIndex = tri.primitiveIndex;
                m_candidateGeometryIndex = tri.geometryIndex;
                m_candidateBary = Float2U(u, v);
                m_candidateFrontFace = frontFace;
                m_candidateObjectToWorld3x4 = tri.objectToWorld3x4;
                m_candidateWorldToObject3x4 = tri.worldToObject3x4;
                return true;
            }
        }
        m_done = true;
        return false;
    }

    void CommitNonOpaqueTriangleHit()noexcept{
        if(!m_hasCandidate)
            return;
        m_committedStatus = GpuCpuRayConstants::s_CommittedTriangleHit;
        m_committedT = m_candidateT;
        m_committedInstanceId = m_candidateInstanceId;
        m_committedInstanceIndex = m_candidateInstanceIndex;
        m_committedPrimitiveIndex = m_candidatePrimitiveIndex;
        m_committedGeometryIndex = m_candidateGeometryIndex;
        m_committedBary = m_candidateBary;
        m_committedFrontFace = m_candidateFrontFace;
        m_committedObjectToWorld3x4 = m_candidateObjectToWorld3x4;
        m_committedWorldToObject3x4 = m_candidateWorldToObject3x4;
        if((m_rayFlags & GpuCpuRayConstants::s_RayFlagAcceptFirstHitAndEndSearch) != 0u)
            m_done = true;
    }

    void Abort()noexcept{
        m_hasCandidate = false;
        m_done = true;
    }

    [[nodiscard]] constexpr u32 CommittedStatus()const noexcept{ return m_committedStatus; }
    [[nodiscard]] constexpr f32 CommittedRayT()const noexcept{ return m_committedT; }
    [[nodiscard]] constexpr u32 CommittedInstanceID()const noexcept{ return m_committedInstanceId; }
    [[nodiscard]] constexpr u32 CommittedInstanceIndex()const noexcept{ return m_committedInstanceIndex; }
    [[nodiscard]] constexpr u32 CommittedPrimitiveIndex()const noexcept{ return m_committedPrimitiveIndex; }
    [[nodiscard]] constexpr u32 CommittedGeometryIndex()const noexcept{ return m_committedGeometryIndex; }
    [[nodiscard]] constexpr Float2U CommittedTriangleBarycentrics()const noexcept{ return m_committedBary; }
    [[nodiscard]] constexpr b8 CommittedTriangleFrontFace()const noexcept{ return m_committedFrontFace; }
    [[nodiscard]] Float34U CommittedWorldToObject3x4()const noexcept{ return m_committedWorldToObject3x4; }
    [[nodiscard]] Float34U CommittedObjectToWorld3x4()const noexcept{ return m_committedObjectToWorld3x4; }

    [[nodiscard]] constexpr u32 CandidateType()const noexcept{ return m_candidateType; }
    [[nodiscard]] constexpr u32 CandidateInstanceID()const noexcept{ return m_candidateInstanceId; }
    [[nodiscard]] constexpr u32 CandidateInstanceIndex()const noexcept{ return m_candidateInstanceIndex; }
    [[nodiscard]] constexpr u32 CandidatePrimitiveIndex()const noexcept{ return m_candidatePrimitiveIndex; }
    [[nodiscard]] constexpr u32 CandidateGeometryIndex()const noexcept{ return m_candidateGeometryIndex; }
    [[nodiscard]] constexpr Float2U CandidateTriangleBarycentrics()const noexcept{ return m_candidateBary; }
    [[nodiscard]] constexpr f32 CandidateTriangleRayT()const noexcept{ return m_candidateT; }
    [[nodiscard]] constexpr b8 CandidateTriangleFrontFace()const noexcept{ return m_candidateFrontFace; }
    [[nodiscard]] Float34U CandidateWorldToObject3x4()const noexcept{ return m_candidateWorldToObject3x4; }
    [[nodiscard]] Float34U CandidateObjectToWorld3x4()const noexcept{ return m_candidateObjectToWorld3x4; }

    [[nodiscard]] constexpr Float3U WorldRayOrigin()const noexcept{ return m_ray.Origin; }
    [[nodiscard]] constexpr Float3U WorldRayDirection()const noexcept{ return m_ray.Direction; }
    [[nodiscard]] constexpr f32 RayTMin()const noexcept{ return m_ray.TMin; }
    [[nodiscard]] constexpr u32 RayFlags()const noexcept{ return m_rayFlags; }
};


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

struct GpuVariantString{
    using value_type = char;
    using view_type = AStringView;

    static constexpr usize s_StorageBytes = 512u;
    static constexpr usize s_MaxLength = 509u;


    char m_storage[s_MaxLength + 1u]{};
    u16 m_size = 0u;


    constexpr GpuVariantString()noexcept = default;
    constexpr explicit GpuVariantString(const AStringView text)noexcept{
        if(!assign(text))
            clear();
    }
    constexpr GpuVariantString(const char* text)noexcept{
        if(!assign(text))
            clear();
    }


    constexpr void clear()noexcept{
        m_size = 0u;
        m_storage[0u] = '\0';
    }

    [[nodiscard]] constexpr b8 assign(const char* text)noexcept{
        return text == nullptr ? (clear(), true) : assign(AStringView(text));
    }

    [[nodiscard]] constexpr b8 assign(const AStringView text)noexcept{
        const usize textSize = text.size();
        if(text.empty()){
            clear();
            return true;
        }
        if(textSize > s_MaxLength){
            clear();
            return false;
        }
        for(usize i = 0u; i < textSize; ++i){
            if(text[i] == '\0'){
                clear();
                return false;
            }
            m_storage[i] = text[i];
        }
        m_size = static_cast<u16>(textSize);
        m_storage[m_size] = '\0';
        return true;
    }

    [[nodiscard]] constexpr AStringView view()const noexcept{
        return AStringView(m_storage, m_size);
    }

    [[nodiscard]] constexpr operator AStringView()const noexcept{
        return view();
    }

    [[nodiscard]] constexpr explicit operator b8()const noexcept{
        return m_size != 0u;
    }

    [[nodiscard]] constexpr const char* c_str()const noexcept{
        return m_storage;
    }

    [[nodiscard]] constexpr const char* data()const noexcept{
        return m_storage;
    }

    [[nodiscard]] constexpr usize size()const noexcept{
        return m_size;
    }

    [[nodiscard]] constexpr b8 empty()const noexcept{
        return m_size == 0u;
    }

    [[nodiscard]] constexpr usize find(const AStringView needle, const usize pos = 0u)const noexcept{
        return view().find(needle, pos);
    }

    [[nodiscard]] constexpr usize find(const char ch, const usize pos = 0u)const noexcept{
        return view().find(ch, pos);
    }
};

static_assert(sizeof(GpuVariantString) == GpuVariantString::s_StorageBytes, "GpuVariantString must stay 512 bytes");
static_assert(alignof(GpuVariantString) == 2u, "GpuVariantString alignment must stay 2 bytes");

[[nodiscard]] inline constexpr b8 operator==(const GpuVariantString& lhs, const GpuVariantString& rhs)noexcept{
    return lhs.view() == rhs.view();
}

[[nodiscard]] inline constexpr b8 operator!=(const GpuVariantString& lhs, const GpuVariantString& rhs)noexcept{
    return !(lhs == rhs);
}

[[nodiscard]] inline constexpr b8 operator==(const GpuVariantString& lhs, const AStringView rhs)noexcept{
    return lhs.view() == rhs;
}

[[nodiscard]] inline constexpr b8 operator!=(const GpuVariantString& lhs, const AStringView rhs)noexcept{
    return !(lhs == rhs);
}

[[nodiscard]] inline constexpr b8 operator==(const AStringView lhs, const GpuVariantString& rhs)noexcept{
    return lhs == rhs.view();
}

[[nodiscard]] inline constexpr b8 operator!=(const AStringView lhs, const GpuVariantString& rhs)noexcept{
    return !(lhs == rhs);
}


template<typename CmdT, typename T = u8>
concept AdhdStagingContext = requires(const CmdT& cmd, const Span<const T> values, const Span<const u8> bytes){
    { cmd.template findResidentSpan<T>(values) } -> std::same_as<GpuSpan<T>>;
    { cmd.template findResidentBuffer<T>(values) } -> std::same_as<GpuBuffer<T>>;
    { cmd.findResidentRaw(bytes) } -> std::same_as<GpuRawBuffer>;
    { cmd.template hasPendingWriteBack<T>(values) } -> std::same_as<b8>;
    { cmd.hasPendingWriteBackRaw(bytes) } -> std::same_as<b8>;
};

template<typename CmdT, typename HandleT>
inline void AdhdDiscardWriteBack(CmdT& cmd, const HandleT& handle)noexcept{
    if(handle.valid && !handle.reused)
        cmd.writeBackBatch().discardLastUnrecorded(handle.entryIndex);
}

template<typename T, AdhdStagingContext<std::remove_const_t<T>> CmdT>
[[nodiscard]] inline GpuSpan<std::remove_const_t<T>> AdhdFindResidentSpan(const CmdT& cmd, const Span<const T> values)noexcept{
    return cmd.template findResidentSpan<std::remove_const_t<T>>(values);
}

template<typename T, AdhdStagingContext<std::remove_const_t<T>> CmdT>
[[nodiscard]] inline GpuBuffer<std::remove_const_t<T>> AdhdFindResidentBuffer(const CmdT& cmd, const Span<const T> values)noexcept{
    return cmd.template findResidentBuffer<std::remove_const_t<T>>(values);
}

template<AdhdStagingContext CmdT>
[[nodiscard]] inline GpuRawBuffer AdhdFindResidentRaw(const CmdT& cmd, const Span<const u8> values)noexcept{
    return cmd.findResidentRaw(values);
}

template<typename T, AdhdStagingContext<std::remove_const_t<T>> CmdT>
[[nodiscard]] inline b8 AdhdHasPendingWriteBack(const CmdT& cmd, const Span<const T> values)noexcept{
    return cmd.template hasPendingWriteBack<std::remove_const_t<T>>(values);
}

template<AdhdStagingContext CmdT>
[[nodiscard]] inline b8 AdhdHasPendingWriteBackRaw(const CmdT& cmd, const Span<const u8> values)noexcept{
    return cmd.hasPendingWriteBackRaw(values);
}

template<AdhdStagingContext CmdT>
[[nodiscard]] inline b8 AdhdHasPendingWriteBackSimdFloat4(const CmdT& cmd, const SIMDVectorSingle& vec)noexcept{
    return AdhdHasPendingWriteBackRaw(cmd, Span<const u8>(reinterpret_cast<const u8*>(&vec), sizeof(vec)));
}

template<AdhdStagingContext CmdT>
[[nodiscard]] inline b8 AdhdHasPendingWriteBackSimdDouble4(const CmdT& cmd, const SIMDVectorDouble& vec)noexcept{
    return AdhdHasPendingWriteBackRaw(cmd, Span<const u8>(reinterpret_cast<const u8*>(&vec), sizeof(vec)));
}

namespace GpuSpanDetail{
    template<typename Resource>
    [[nodiscard]] constexpr b8 RequiresCpu(const Resource& resource)noexcept{
        if constexpr(requires{ resource.validGpu(); resource.validCpu(); })
            return !resource.validGpu() && resource.validCpu();
        return false;
    }

    struct LaunchMemoryRange{
        u64 start = 0u;
        u64 size = 0u;

        [[nodiscard]] constexpr b8 overlaps(const LaunchMemoryRange& other)const noexcept{
            if(!size || !other.size)
                return false;
            return start <= other.start ? other.start - start < size : start - other.start < other.size;
        }
    };

    struct LaunchStorage{
        LaunchMemoryRange host{};
        LaunchMemoryRange device{};
        u32 slot = 0xffffffffu;

        template<typename T>
        [[nodiscard]] static LaunchStorage From(const T& resource)noexcept{
            if constexpr(requires{ resource.gpu; resource.cpuSnapshot(); }){
                LaunchStorage storage = From(resource.gpu);
                storage.host = From(resource.cpuSnapshot()).host;
                return storage;
            }
            else if constexpr(requires{ resource.gpu.slot; }){
                LaunchStorage storage = From(resource.gpu);
                if constexpr(requires{ resource.cpu.texels; })
                    storage.host = From(resource.cpu.texels).host;
                return storage;
            }
            else if constexpr(requires{ resource.gpuSrv().slot; }){
                LaunchStorage storage = From(resource.gpuSrv());
                if constexpr(requires{ resource.readCpu().texels; })
                    storage.host = From(resource.readCpu().texels).host;
                return storage;
            }
            else if constexpr(requires{ resource.texels; })
                return From(resource.texels);
            else if constexpr(requires{ resource.readCpu(); }){
                LaunchStorage storage = From(resource.readCpu());
                if constexpr(requires{ resource.gpuSpan(); })
                    storage.slot = resource.gpuSpan().slot;
                else
                    storage.slot = resource.gpuRaw().slot;
                storage.device = { 0u, storage.host.size };
                return storage;
            }
            else if constexpr(requires{ resource.data(); resource.size(); }){
                return { .host = { reinterpret_cast<u64>(resource.data()), static_cast<u64>(resource.size()) * sizeof(*resource.data()) }, .device = {}, .slot = 0xffffffffu };
            }
            else if constexpr(requires{ resource.byteOffset; resource.byteSize(); })
                return { .host = {}, .device = { resource.byteOffset, resource.byteSize() }, .slot = resource.slot };
            else
                return { .host = {}, .device = { 0u, Limit<u64>::s_Max }, .slot = resource.slot };
        }
        template<typename Command>
        [[nodiscard]] b8 overlaps(const LaunchStorage& other, Command& cmd)const noexcept{
            if(host.overlaps(other.host))
                return true;
            if(slot == 0xffffffffu || other.slot == 0xffffffffu || !device.size || !other.device.size)
                return false;
            if(slot == other.slot)
                return device.overlaps(other.device);
            if constexpr(requires{ cmd.graphics().getDevice().getDescriptorHeap().resourceViewsOverlap(slot, device.start, device.size, other.slot, other.device.start, other.device.size); }){
                return cmd.graphics().getDevice().getDescriptorHeap().resourceViewsOverlap(
                    slot, device.start, device.size, other.slot, other.device.start, other.device.size);
            }
            return false;
        }
    };

    struct LaunchAccess{
        LaunchStorage storage;
        b8 writable;

        template<typename T>
        LaunchAccess(const T& resource, const b8 write)noexcept
            : storage(LaunchStorage::From(resource)), writable(write)
        {}
    };
};

template<typename Command = std::nullptr_t>
[[nodiscard]] b8 AdhdLaunchOverlaps(const std::initializer_list<GpuSpanDetail::LaunchAccess> resources, Command&& cmd = nullptr)noexcept{
    for(auto a = resources.begin(); a != resources.end(); ++a){
        for(auto b = a + 1; b != resources.end(); ++b){
            if((a->writable || b->writable) && a->storage.overlaps(b->storage, cmd))
                return true;
        }
    }
    return false;
}

template<typename A, typename B, typename Command = std::nullptr_t>
[[nodiscard]] b8 AdhdLaunchOverlaps(const A& left, const B& right, Command&& cmd = nullptr)noexcept{
    const auto a = GpuSpanDetail::LaunchStorage::From(left);
    const auto b = GpuSpanDetail::LaunchStorage::From(right);
    return a.overlaps(b, cmd);
}

struct AdhdDispatchCost{
    u64 uploadBytes = 0u;
    u64 readbackBytes = 0u;
    b8 requiresGpu = false;
    b8 requiresCpu = false;
    AdhdDispatchProfile::Limits limits;
    u32 transferBytesPerInvocation = 16u;


    template<typename Command>
    [[nodiscard]] static AdhdDispatchCost For(Command& cmd, const b8 graph){
        AdhdDispatchCost cost;
        if constexpr(requires{ cmd.graphics().adhdDispatchProfile(); }){
            const AdhdDispatchProfile& profile = cmd.graphics().adhdDispatchProfile();
            if(profile.calibrated){
                cost.limits = graph ? profile.graph : profile.direct;
                cost.transferBytesPerInvocation = 2u * sizeof(u32);
            }
        }
        return cost;
    }


private:
    [[nodiscard]] static constexpr u64 AddBytes(const u64 lhs, const u64 rhs)noexcept{
        return rhs > Limit<u64>::s_Max - lhs ? Limit<u64>::s_Max : lhs + rhs;
    }

    template<typename ContainerT>
    [[nodiscard]] static constexpr u64 ByteSize(const ContainerT& values)noexcept{
        return TryMultiply<u64>(static_cast<u64>(values.size()), sizeof(*values.data())).value_or(Limit<u64>::s_Max);
    }

public:
    template<typename ContainerT>
    constexpr AdhdDispatchCost& host(const ContainerT& values, const b8 writable, const b8 overwriteAll)noexcept{
        const u64 bytes = ByteSize(values);
        if(!overwriteAll)
            uploadBytes = AddBytes(uploadBytes, bytes);
        if(writable)
            readbackBytes = AddBytes(readbackBytes, bytes);
        return *this;
    }

    constexpr AdhdDispatchCost& cell(const u64 bytes)noexcept{
        uploadBytes = AddBytes(uploadBytes, bytes);
        readbackBytes = AddBytes(readbackBytes, bytes);
        return *this;
    }

    template<AdhdDualDispatchResource DualT>
    AdhdDispatchCost& dual(const DualT& resource, const b8 overwriteAll)noexcept{
        if(!resource.canRunCpu())
            requiresGpu = true;
        else{
            requiresCpu = requiresCpu || GpuSpanDetail::RequiresCpu(resource);
            if(!overwriteAll)
                uploadBytes = AddBytes(uploadBytes, resource.pendingUploadBytes());
        }
        return *this;
    }

    [[nodiscard]] constexpr b8 shouldRunCpu(const u64 workCount)const noexcept{
        const u64 allowance = AddBytes(uploadBytes, readbackBytes) / transferBytesPerInvocation;
        return !requiresGpu && (requiresCpu || workCount <= Min<u64>(limits.staged, AddBytes(limits.resident, allowance)));
    }
};

struct AdhdSerialFor{
    template<typename Fn>
    void operator()(const u32 count, Fn&& fn)const{
        for(u32 i = 0u; i < count; ++i)
            fn(i);
    }
};

template<typename Kernel>
class AdhdComputeLaunch final{
public:
    template<typename Command>
    explicit AdhdComputeLaunch(Command& cmd)noexcept{
        if constexpr(Kernel::s_NeedsFloat64 && requires{ cmd.graphics().getDevice().supportsShaderFloat64(); })
            m_requiresCpu = !cmd.graphics().getDevice().supportsShaderFloat64();
        if constexpr(Kernel::s_NeedsInt8 && requires{ cmd.graphics().getDevice().supportsShaderInt8(); })
            m_requiresCpu |= !cmd.graphics().getDevice().supportsShaderInt8();
        if constexpr(Kernel::s_NeedsStorageBuffer8BitAccess && requires{ cmd.graphics().getDevice().supportsStorageBuffer8BitAccess(); })
            m_requiresCpu |= !cmd.graphics().getDevice().supportsStorageBuffer8BitAccess();
        if constexpr(Kernel::s_NeedsUniformAndStorageBuffer8BitAccess && requires{ cmd.graphics().getDevice().supportsUniformAndStorageBuffer8BitAccess(); })
            m_requiresCpu |= !cmd.graphics().getDevice().supportsUniformAndStorageBuffer8BitAccess();
        if constexpr(Kernel::s_NeedsUniformAndStorageBuffer16BitAccess && requires{ cmd.graphics().getDevice().supportsUniformAndStorageBuffer16BitAccess(); })
            m_requiresCpu |= !cmd.graphics().getDevice().supportsUniformAndStorageBuffer16BitAccess();
        if constexpr(Kernel::s_NeedsNativeWaveSize){
            m_waveSize = WaveSize(cmd);
            m_cpuAllowed = m_waveSize == 4u || m_waveSize == 8u || m_waveSize == 16u || m_waveSize == 32u || m_waveSize == 64u;
        }
    }

    [[nodiscard]] b8 cpuAllowed()const noexcept{ return m_cpuAllowed; }
    [[nodiscard]] b8 requiresCpu()const noexcept{ return m_requiresCpu; }

    template<typename Command>
    [[nodiscard]] AdhdDispatchCost cost(Command& cmd, const b8 graph)const{
        AdhdDispatchCost result = AdhdDispatchCost::For(cmd, graph);
        result.requiresCpu = m_requiresCpu;
        return result;
    }

    template<b8 Parallel, b8 HasSpecs, typename ForEach, typename... Args>
    void run(ForEach&& forEach, Args&&... args)const{
        if constexpr(!Kernel::s_NeedsNativeWaveSize){
            if constexpr(Parallel)
                Kernel::RunCpuWith(forEach, static_cast<Args&&>(args)...);
            else
                Kernel::RunCpu(static_cast<Args&&>(args)...);
        }
        else{
            const auto execute = [&]<u32 Width>(){
                if constexpr(Kernel::s_HasCpuSpecConstants && !HasSpecs)
                    Kernel::template RunCpuImpl<Parallel, Width>(forEach, typename Kernel::SpecConstants{}, static_cast<Args&&>(args)...);
                else
                    Kernel::template RunCpuImpl<Parallel, Width>(forEach, static_cast<Args&&>(args)...);
            };
            switch(m_waveSize){
            case 4u: execute.template operator()<4u>(); break;
            case 8u: execute.template operator()<8u>(); break;
            case 16u: execute.template operator()<16u>(); break;
            case 32u: execute.template operator()<32u>(); break;
            case 64u: execute.template operator()<64u>(); break;
            default: TerminateInvariant();
            }
        }
    }

private:
    template<typename Command>
    [[nodiscard]] static u32 WaveSize(Command& cmd)noexcept{
        if constexpr(requires{ cmd.shaderLoadOptions().requiredWaveSize; }){
            if(const u32 width = cmd.shaderLoadOptions().requiredWaveSize)
                return width;
        }
        else if constexpr(requires{ cmd.shaderLoadOptions().value().requiredWaveSize; }){
            const auto& options = cmd.shaderLoadOptions();
            if(options.has_value() && options.value().requiredWaveSize)
                return options.value().requiredWaveSize;
        }
        if constexpr(requires{ cmd.graphics().getDevice().getWaveLaneCounts(); }){
            const auto lanes = cmd.graphics().getDevice().getWaveLaneCounts();
            if(lanes.minWaveLaneCount == lanes.maxWaveLaneCount)
                return lanes.minWaveLaneCount;
        }
        return 0u;
    }

    u32 m_waveSize = 0u;
    b8 m_cpuAllowed = true;
    b8 m_requiresCpu = false;
};

template<typename Command>
inline void AdhdRejectLaunch(Command& cmd){
    if constexpr(requires{ cmd.rejectDispatch().has_value(); }){
        if(cmd.rejectDispatch().has_value())
            TerminateInvariant();
    }
    else if constexpr(requires{ static_cast<b8>(cmd.rejectDispatch()); }){
        if(cmd.rejectDispatch())
            TerminateInvariant();
    }
    else if constexpr(requires{ cmd.rejectDispatch(); })
        cmd.rejectDispatch();
    else
        TerminateInvariant();
}

template<typename Command>
[[nodiscard]] inline auto AdhdRejectGraphLaunch(Command& cmd) -> decltype(cmd.submitCpuCompletedBarrier()){
    if constexpr(requires{ cmd.rejectDispatch(); })
        return cmd.rejectDispatch();
    else
        TerminateInvariant();
}

template<typename Command>
[[nodiscard]] inline b8 AdhdBeginLaunch(Command& cmd){
    if constexpr(requires{ cmd.beginDispatch(); })
        return cmd.beginDispatch();
    if constexpr(requires{ cmd.canSubmit(); }){
        if(!cmd.canSubmit())
            return false;
    }
    if constexpr(requires{ cmd.hasCommandRecordingFailed(); })
        return !cmd.hasCommandRecordingFailed();
    return true;
}

template<typename Command, typename Result>
inline b8 AdhdCheckLaunch(Command& cmd, const Result& result){
    if constexpr(requires{ result.has_value(); }){
        if(result.has_value())
            return true;
    }
    else if(result)
        return true;
    AdhdRejectLaunch(cmd);
    return false;
}

template<typename ScopeT>
class AdhdGpuComputeScopeAutoFlushGuard final{
public:
    explicit AdhdGpuComputeScopeAutoFlushGuard(ScopeT& scope)noexcept
        : m_scope(scope)
    {}
    AdhdGpuComputeScopeAutoFlushGuard(const AdhdGpuComputeScopeAutoFlushGuard&) = delete;
    AdhdGpuComputeScopeAutoFlushGuard& operator=(const AdhdGpuComputeScopeAutoFlushGuard&) = delete;
    ~AdhdGpuComputeScopeAutoFlushGuard()noexcept{
        if(m_scope.hasUnsubmittedTasks() && !m_scope.flushAsync()){
            FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("AdhdGpuComputeScopeAutoFlushGuard: flushAsync failed"));
        }
    }

private:
    ScopeT& m_scope;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

