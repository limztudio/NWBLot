// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "type.h"
#include "span.h"
#include "atomic.h"
#include "hash_utils.h"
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
#include <new>
#include <type_traits>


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
struct GpuBuffer : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuSpan{
    using ElementType = T;

    u32 slot = 0xffffffffu;
    u32 count = 0u;
    u32 byteOffset = 0u;


    constexpr GpuSpan()noexcept = default;
    constexpr GpuSpan(const u32 inSlot, const u32 inCount, const u32 inByteOffset = 0u)noexcept
        : slot(inSlot)
        , count(inCount)
        , byteOffset(inByteOffset)
    {}
    constexpr GpuSpan(const GpuBuffer<T> inBuffer, const u32 inCount, const u32 inByteOffset = 0u)noexcept
        : slot(inBuffer.slot)
        , count(inCount)
        , byteOffset(inByteOffset)
    {}


    [[nodiscard]] constexpr u32 size()const noexcept{ return count; }
    [[nodiscard]] constexpr u64 byteSize()const noexcept{ return static_cast<u64>(count) * static_cast<u64>(sizeof(T)); }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return count == 0u; }
    [[nodiscard]] constexpr b8 valid()const noexcept{ return slot != 0xffffffffu; }
};


template<typename GpuHandleT, typename T>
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

    [[nodiscard]] constexpr b8 validGpu()const noexcept{ return gpu.valid(); }
    [[nodiscard]] constexpr b8 validCpu()const noexcept{ return cpu.data() != nullptr; }
};


template<typename T>
struct GpuDualSpan : GpuDualResourceBase<GpuSpan<T>, T>{
    using GpuDualResourceBase<GpuSpan<T>, T>::GpuDualResourceBase;

    [[nodiscard]] constexpr u32 size()const noexcept{
        return this->gpu.valid() ? this->gpu.count : static_cast<u32>(this->cpu.size());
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
        return GpuPtr<T>(address != 0u ? (address + bytes) : 0u);
    }
    [[nodiscard]] constexpr GpuPtr<T> offset(const usize elements)const noexcept{
        return byteOffset(static_cast<u64>(elements) * static_cast<u64>(sizeof(T)));
    }
};
static_assert(sizeof(GpuPtr<u32>) == 8u && alignof(GpuPtr<u32>) == 8u, "GpuPtr<T> ABI mismatch");


template<typename T>
struct GpuDualBuffer : GpuDualResourceBase<GpuBuffer<T>, T>{
    using GpuDualResourceBase<GpuBuffer<T>, T>::GpuDualResourceBase;

    [[nodiscard]] constexpr u32 size()const noexcept{
        return static_cast<u32>(this->cpu.size());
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
        const u32 inSlot = 0xffffffffu,
        const GpuCpuFilterMode::Enum inMipFilter = GpuCpuFilterMode::Linear
    )noexcept
        : filter(inFilter)
        , addressU(inAddressU)
        , addressV(inAddressV)
        , addressW(inAddressW)
        , mipFilter(inMipFilter)
        , mipLodBias(inMipLodBias)
        , borderColor(inBorderColor)
        , slot(inSlot)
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
        const u32 inSlot = 0xffffffffu,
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
        , slot(inSlot)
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


struct GpuDualRawBuffer{
    GpuRWRawBuffer gpu{};
    Span<u8> cpu{};


    constexpr GpuDualRawBuffer()noexcept = default;
    constexpr GpuDualRawBuffer(const GpuRWRawBuffer inGpu, const Span<u8> inCpu)noexcept
        : gpu(inGpu)
        , cpu(inCpu)
    {}
    constexpr GpuDualRawBuffer(const GpuRWRawBuffer inGpu, u8* const inCpuData, const usize inCpuSize)noexcept
        : gpu(inGpu)
        , cpu(inCpuData, inCpuSize)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<u8>>)
        && requires(ContainerT& c){ Span<u8>(c.data(), c.size()); }
    constexpr GpuDualRawBuffer(const GpuRWRawBuffer inGpu, ContainerT& inCpuContainer)noexcept
        : gpu(inGpu)
        , cpu(inCpuContainer.data(), inCpuContainer.size())
    {}


    [[nodiscard]] constexpr GpuRawBuffer readOnlyGpu()const noexcept{ return GpuRawBuffer(gpu.slot); }
    [[nodiscard]] constexpr Span<const u8> readOnlyCpu()const noexcept{ return Span<const u8>(cpu.data(), cpu.size()); }
    [[nodiscard]] constexpr u32 sizeBytes()const noexcept{ return static_cast<u32>(cpu.size()); }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return cpu.empty() && !gpu.valid(); }
    [[nodiscard]] constexpr b8 validGpu()const noexcept{ return gpu.valid(); }
    [[nodiscard]] constexpr b8 validCpu()const noexcept{ return cpu.data() != nullptr; }
};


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


namespace __hidden_gpu_span{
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
        CpuLaneTask<WaveMask>* const laneTasks,
        const bool usesWaveSync,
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
    [[nodiscard]] inline Span<u8> ResolveCpuRawSpan(const GpuDualRawBuffer& b)noexcept{ return b.cpu; }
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
    }
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<u8>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<const u8>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuDualRawBuffer>)
    [[nodiscard]] inline Span<const u8> ResolveCpuRawSpan(const ContainerT& v)noexcept{
        if constexpr(requires{ v.acquireCpuRead(); }){
            const auto& cpu = v.acquireCpuRead();
            return Span<const u8>(cpu.data(), cpu.size());
        }
        else if constexpr(requires{ v.data(); v.size(); }){
            using ElemT = std::remove_cv_t<std::remove_pointer_t<decltype(v.data())>>;
            return Span<const u8>(reinterpret_cast<const u8*>(v.data()), v.size() * sizeof(ElemT));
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
        if constexpr(std::is_same_v<ScalarT, u32>)
            return UInt4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, i32>)
            return Int4(s01, s11, s10, s00);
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
                const u32 m0 = static_cast<u32>(Floor(clampedLod));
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
        const u32 nearestMip = Min<u32>(static_cast<u32>(Floor(clampedLod + 0.5f)), maxMip);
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
}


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
        && requires(const ContainerT& c){ __hidden_gpu_span::ResolveCpuRawSpan(c); }
    constexpr GpuCpuRawBuffer(const ContainerT& c)noexcept
        : data(__hidden_gpu_span::ResolveCpuRawSpan(c))
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return data.data() != nullptr; }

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
    [[nodiscard]] UInt2U loadU32x2(const u32 byteOffset)const noexcept{ return UInt2U(loadU32(byteOffset), loadU32(byteOffset + 4u)); }
    [[nodiscard]] UInt2U loadU32x2Uniform(const u32 byteOffset)const noexcept{ return loadU32x2(byteOffset); }
    [[nodiscard]] UInt3U loadU32x3(const u32 byteOffset)const noexcept{ return UInt3U(loadU32(byteOffset), loadU32(byteOffset + 4u), loadU32(byteOffset + 8u)); }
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
        && requires(ContainerT& c){ __hidden_gpu_span::ResolveCpuRawSpan(c); }
    constexpr GpuCpuRWRawBuffer(ContainerT& c, const bool inParallel = false)noexcept
        : data(__hidden_gpu_span::ResolveCpuRawSpan(c))
        , isParallel(inParallel)
    {}


    [[nodiscard]] constexpr operator GpuCpuRawBuffer()const noexcept{
        return GpuCpuRawBuffer(Span<const u8>(data.data(), data.size()));
    }
    [[nodiscard]] constexpr b8 valid()const noexcept{ return data.data() != nullptr; }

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
    [[nodiscard]] UInt2U loadU32x2(const u32 byteOffset)const noexcept{ return UInt2U(loadU32(byteOffset), loadU32(byteOffset + 4u)); }
    [[nodiscard]] UInt2U loadU32x2Uniform(const u32 byteOffset)const noexcept{ return loadU32x2(byteOffset); }
    [[nodiscard]] UInt3U loadU32x3(const u32 byteOffset)const noexcept{ return UInt3U(loadU32(byteOffset), loadU32(byteOffset + 4u), loadU32(byteOffset + 8u)); }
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
        storeU32(byteOffset, v.x);
        storeU32(byteOffset + 4u, v.y);
        storeU32(byteOffset + 8u, v.z);
        storeU32(byteOffset + 12u, v.w);
    }
    void storeU32x4Uniform(const u32 byteOffset, const UInt4& v)const noexcept{ storeU32x4(byteOffset, v); }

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
struct GpuCpuTexture2D : __hidden_gpu_span::GpuCpuTextureOpsBase<GpuCpuTexture2D<T>, T>{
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
            const GpuCpuTexture2D<T> mv = mipView(__hidden_gpu_span::ClampCoordToU32(coord.z));
            return mv.valid() ? mv.texels[mv.indexOf(__hidden_gpu_span::ClampCoordToU32(coord.x), __hidden_gpu_span::ClampCoordToU32(coord.y))] : ValueT{};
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
        return indexOf(__hidden_gpu_span::ClampCoordToU32(coord.x), __hidden_gpu_span::ClampCoordToU32(coord.y));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        if(!valid())
            return ValueT{};
        const auto fetchTexel = [&](const i32 ix, const i32 iy)noexcept -> ValueT{
            u32 cx = 0u;
            u32 cy = 0u;
            if(!__hidden_gpu_span::ApplyAddressMode1D(ix, width, sampler.addressU, cx)
                || !__hidden_gpu_span::ApplyAddressMode1D(iy, height, sampler.addressV, cy))
                return __hidden_gpu_span::BorderTexelValue<ValueT>(sampler.borderColor);
            return texels[indexOf(cx, cy)];
        };
        i32 x0 = 0;
        i32 y0 = 0;
        i32 zUnused = 0;
        if constexpr(__hidden_gpu_span::s_IsFloatFilterableTexel<ValueT>){
            if(sampler.filter == GpuCpuFilterMode::Linear){
                f32 tx = 0.0f;
                f32 ty = 0.0f;
                f32 tzUnused = 0.0f;
                __hidden_gpu_span::ComputeLinearTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused, tx, ty, tzUnused);
                return __hidden_gpu_span::BilinearFilter(fetchTexel(x0, y0), fetchTexel(x0 + 1, y0), fetchTexel(x0, y0 + 1), fetchTexel(x0 + 1, y0 + 1), tx, ty);
            }
        }
        __hidden_gpu_span::ComputeNearestTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused);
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
        return __hidden_gpu_span::SampleMipFiltered<ValueT>(*this, sampler, lod, [&](const GpuCpuTexture2D<T>& mv)noexcept{
            return mv.sampleSingleMip(sampler, uv);
        });
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& sampler, const UvT& uv, const f32 lod)const noexcept{
        return sampleLevel(sampler, uv, lod);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& sampler, const UvT& uv, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(sampler, uv, __hidden_gpu_span::ComputeGradLod2D(ddx, ddy, width, height, sampler.mipLodBias));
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
            if(!__hidden_gpu_span::ApplyAddressMode1D(ix, width, sampler.addressU, cx)
                || !__hidden_gpu_span::ApplyAddressMode1D(iy, height, sampler.addressV, cy))
                return sampler.borderColor.x;
            return __hidden_gpu_span::ExtractFloatChannel0(texels[indexOf(cx, cy)]);
        };
        i32 x0 = 0;
        i32 y0 = 0;
        i32 zUnused = 0;
        if(sampler.filter == GpuCpuFilterMode::Point){
            __hidden_gpu_span::ComputeNearestTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused);
            const f32 s = fetchScalar(x0, y0);
            const SIMDVectorSingle passBits = __hidden_gpu_span::ApplyCompareOp4(sampler.compareOp, VectorReplicate(cmpValue), VectorSet(s, s, s, s));
            return VectorGetX(passBits);
        }
        f32 tx = 0.0f;
        f32 ty = 0.0f;
        f32 tzUnused = 0.0f;
        __hidden_gpu_span::ComputeLinearTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused, tx, ty, tzUnused);
        const SIMDVectorSingle samples = VectorSet(
            fetchScalar(x0, y0),
            fetchScalar(x0 + 1, y0),
            fetchScalar(x0, y0 + 1),
            fetchScalar(x0 + 1, y0 + 1)
        );
        const SIMDVectorSingle passBits = __hidden_gpu_span::ApplyCompareOp4(sampler.compareOp, VectorReplicate(cmpValue), samples);
        Float4U taps{};
        StoreFloat(passBits, taps);
        return __hidden_gpu_span::BilinearFilter(taps.x, taps.y, taps.z, taps.w, tx, ty);
    }

    template<typename UvT>
    [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuCpuSamplerComparison& sampler, const UvT& uv, const f32 cmpValue)const noexcept{
        return sampleCmpLevelZero(sampler, uv, cmpValue);
    }

    template<u32 Channel, typename UvT>
    [[nodiscard]] auto gatherChannel(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        if(!valid())
            return __hidden_gpu_span::PackGatherVec4<Channel>(ValueT{}, ValueT{}, ValueT{}, ValueT{});
        const auto fetchTexel = [&](const i32 ix, const i32 iy)noexcept -> ValueT{
            u32 cx = 0u;
            u32 cy = 0u;
            if(!__hidden_gpu_span::ApplyAddressMode1D(ix, width, sampler.addressU, cx)
                || !__hidden_gpu_span::ApplyAddressMode1D(iy, height, sampler.addressV, cy))
                return __hidden_gpu_span::BorderTexelValue<ValueT>(sampler.borderColor);
            return texels[indexOf(cx, cy)];
        };
        i32 x0 = 0;
        i32 y0 = 0;
        i32 zUnused = 0;
        f32 tx = 0.0f;
        f32 ty = 0.0f;
        f32 tzUnused = 0.0f;
        __hidden_gpu_span::ComputeLinearTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused, tx, ty, tzUnused);
        return __hidden_gpu_span::PackGatherVec4<Channel>(fetchTexel(x0, y0 + 1), fetchTexel(x0 + 1, y0 + 1), fetchTexel(x0 + 1, y0), fetchTexel(x0, y0));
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
struct GpuCpuTexture3D : __hidden_gpu_span::GpuCpuTextureOpsBase<GpuCpuTexture3D<T>, T>{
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
        , slicePitchTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    constexpr GpuCpuTexture3D(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inDepth, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels)) * static_cast<usize>(inDepth))
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , depth(inDepth)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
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
        , slicePitchTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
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
        const u32 slice = lvl.slicePitchTexels != 0u ? lvl.slicePitchTexels : __hidden_gpu_span::ComputeDefaultSlicePitchTexels(lvl.width, lvl.height, pitch, 0u);
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTexture3D<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width, lvl.height, lvl.depthOrSlices, pitch, slice);
    }
    template<typename CoordT>
    [[nodiscard]] ValueT load(const CoordT& coord)const noexcept{
        if(!valid())
            return ValueT{};
        if constexpr(requires{ coord.w; }){
            const GpuCpuTexture3D<T> mv = mipView(__hidden_gpu_span::ClampCoordToU32(coord.w));
            return mv.valid() ? mv.texels[mv.indexOf(__hidden_gpu_span::ClampCoordToU32(coord.x), __hidden_gpu_span::ClampCoordToU32(coord.y), __hidden_gpu_span::ClampCoordToU32(coord.z))] : ValueT{};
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
        return static_cast<usize>(cz) * static_cast<usize>(slicePitchTexels)
            + static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels)
            + static_cast<usize>(cx);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        return indexOf(__hidden_gpu_span::ClampCoordToU32(coord.x), __hidden_gpu_span::ClampCoordToU32(coord.y), __hidden_gpu_span::ClampCoordToU32(coord.z));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        if(!valid())
            return ValueT{};
        const auto fetchTexel = [&](const i32 ix, const i32 iy, const i32 iz)noexcept -> ValueT{
            u32 cx = 0u;
            u32 cy = 0u;
            u32 cz = 0u;
            if(!__hidden_gpu_span::ApplyAddressMode1D(ix, width, sampler.addressU, cx)
                || !__hidden_gpu_span::ApplyAddressMode1D(iy, height, sampler.addressV, cy)
                || !__hidden_gpu_span::ApplyAddressMode1D(iz, depth, sampler.addressW, cz))
                return __hidden_gpu_span::BorderTexelValue<ValueT>(sampler.borderColor);
            return texels[indexOf(cx, cy, cz)];
        };
        i32 x0 = 0;
        i32 y0 = 0;
        i32 z0 = 0;
        if constexpr(__hidden_gpu_span::s_IsFloatFilterableTexel<ValueT>){
            if(sampler.filter == GpuCpuFilterMode::Linear){
                f32 tx = 0.0f;
                f32 ty = 0.0f;
                f32 tz = 0.0f;
                __hidden_gpu_span::ComputeLinearTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), static_cast<f32>(uv.z), width, height, depth, x0, y0, z0, tx, ty, tz);
                return __hidden_gpu_span::TrilinearFilter(
                    fetchTexel(x0, y0, z0),     fetchTexel(x0 + 1, y0, z0),     fetchTexel(x0, y0 + 1, z0),     fetchTexel(x0 + 1, y0 + 1, z0),
                    fetchTexel(x0, y0, z0 + 1), fetchTexel(x0 + 1, y0, z0 + 1), fetchTexel(x0, y0 + 1, z0 + 1), fetchTexel(x0 + 1, y0 + 1, z0 + 1),
                    tx, ty, tz
                );
            }
        }
        __hidden_gpu_span::ComputeNearestTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), static_cast<f32>(uv.z), width, height, depth, x0, y0, z0);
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
        return __hidden_gpu_span::SampleMipFiltered<ValueT>(*this, sampler, lod, [&](const GpuCpuTexture3D<T>& mv)noexcept{
            return mv.sampleSingleMip(sampler, uv);
        });
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& sampler, const UvT& uv, const f32 level)const noexcept{
        return sampleLevel(sampler, uv, level);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& sampler, const UvT& uv, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(sampler, uv, __hidden_gpu_span::ComputeGradLod3D(ddx, ddy, width, height, depth, sampler.mipLodBias));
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
struct GpuCpuTexture2DArray : __hidden_gpu_span::GpuCpuTextureOpsBase<GpuCpuTexture2DArray<T>, T>{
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
        , slicePitchTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    constexpr GpuCpuTexture2DArray(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inArraySize, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels)) * static_cast<usize>(inArraySize))
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , arraySize(inArraySize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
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
        , slicePitchTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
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
        const u32 slice = lvl.slicePitchTexels != 0u ? lvl.slicePitchTexels : __hidden_gpu_span::ComputeDefaultSlicePitchTexels(lvl.width, lvl.height, pitch, 0u);
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTexture2DArray<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width, lvl.height, slices, pitch, slice);
    }
    template<typename CoordT>
    [[nodiscard]] ValueT load(const CoordT& coord)const noexcept{
        if(!valid())
            return ValueT{};
        if constexpr(requires{ coord.w; }){
            const GpuCpuTexture2DArray<T> mv = mipView(__hidden_gpu_span::ClampCoordToU32(coord.w));
            return mv.valid() ? mv.texels[mv.indexOf(__hidden_gpu_span::ClampCoordToU32(coord.x), __hidden_gpu_span::ClampCoordToU32(coord.y), __hidden_gpu_span::ClampCoordToU32(coord.z))] : ValueT{};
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
        return static_cast<usize>(cs) * static_cast<usize>(slicePitchTexels)
            + static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels)
            + static_cast<usize>(cx);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        return indexOf(__hidden_gpu_span::ClampCoordToU32(coord.x), __hidden_gpu_span::ClampCoordToU32(coord.y), __hidden_gpu_span::ClampCoordToU32(coord.z));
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
        const f32 maxS = static_cast<f32>(arraySize - 1u);
        return static_cast<u32>(Floor(Clamp(z + 0.5f, 0.0f, maxS)));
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
        return __hidden_gpu_span::SampleMipFiltered<ValueT>(*this, sampler, lod, [&](const GpuCpuTexture2DArray<T>& mv)noexcept{
            return mv.sampleSingleMip(sampler, uv);
        });
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& sampler, const UvT& uv, const f32 lod)const noexcept{
        return sampleLevel(sampler, uv, lod);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& sampler, const UvT& uv, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(sampler, uv, __hidden_gpu_span::ComputeGradLod2D(ddx, ddy, width, height, sampler.mipLodBias));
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

    template<typename UvT> [[nodiscard]] auto gatherRed(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherRed(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : __hidden_gpu_span::PackGatherVec4<0u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherRedUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherRed(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherGreen(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherGreen(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : __hidden_gpu_span::PackGatherVec4<1u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherGreenUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherGreen(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherBlue(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherBlue(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : __hidden_gpu_span::PackGatherVec4<2u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherBlueUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherBlue(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherAlpha(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherAlpha(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : __hidden_gpu_span::PackGatherVec4<3u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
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
        , faceStrideTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}
    constexpr GpuCpuTextureCube(T* const inData, const u32 inFaceSize, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels)) * 6u)
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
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
        , faceStrideTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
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
        const u32 stride = lvl.slicePitchTexels != 0u ? lvl.slicePitchTexels : __hidden_gpu_span::ComputeDefaultSlicePitchTexels(lvl.width, lvl.width, pitch, 0u);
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
        return __hidden_gpu_span::SampleMipFiltered<ValueT>(*this, s, lod, [&](const GpuCpuTextureCube<T>& mv)noexcept{
            return mv.sampleSingleMip(s, dir);
        });
    }
    template<typename DirT> [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& s, const DirT& dir, const f32 lod)const noexcept{ return sampleLevel(s, dir, lod); }
    template<typename DirT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& s, const DirT& dir, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(s, dir, __hidden_gpu_span::ComputeGradLod3D(ddx, ddy, faceSize, faceSize, faceSize, s.mipLodBias));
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
            return __hidden_gpu_span::PackGatherVec4<Channel>(ValueT{}, ValueT{}, ValueT{}, ValueT{});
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
    [[nodiscard]] constexpr b8 valid()const noexcept{ return gpu.valid() || cpu.valid(); }
    [[nodiscard]] constexpr GpuConstCpuTextureCube<T> readOnlyCpu()const noexcept{
        return GpuConstCpuTextureCube<T>(cpu);
    }
};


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
    [[nodiscard]] constexpr b8 valid()const noexcept{ return gpu.valid() || cpu.valid(); }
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
        Texture1D,
        RWTexture1D,
        Texture2DMS,
        TextureCubeArray,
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

