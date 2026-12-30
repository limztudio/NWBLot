// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/handles.h>
#include <global/atomic.h>
#include <global/span.h>
#include <global/overflow.h>
#include <global/termination.h>

#include <concepts>
#include <ranges>
#include <type_traits>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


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
        , m_ops(&s_OwnerOperations<OwnerT>)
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
        if(m_ops != &s_OwnerOperations<OwnerT>)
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
    inline static constexpr OwnerOps s_OwnerOperations{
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
struct GpuDualBuffer : GpuDualResourceBase<GpuBuffer<T>, T>{
    using GpuDualResourceBase<GpuBuffer<T>, T>::GpuDualResourceBase;

    [[nodiscard]] constexpr u32 size()const noexcept{
        return static_cast<u32>(this->cpuSnapshot().size());
    }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return size() == 0u; }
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


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

