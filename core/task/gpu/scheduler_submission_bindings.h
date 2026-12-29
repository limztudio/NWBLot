// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/task/gpu/runtime/packet_runtime.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuTaskSubmissionDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ResolvedTimingTicket{
    GpuSubmissionPacketId packet;
    NotNull<GpuTimingSubmissionTicket*> timingTicket;
};

struct ResolvedSubmissionHook{
    GpuSubmissionPacketId packet;
    QueueSubmissionPreSubmitHook hook;
};

struct TimingPacketChain{
    usize first = Limit<usize>::s_Max;
    usize last = Limit<usize>::s_Max;
};

struct TaskSubmissionBindings : NoCopy{
    Alloc::ScratchArena& scratchArena;
    Vector<ResolvedTimingTicket, Alloc::ScratchArena> timingTickets;
    Vector<ResolvedSubmissionHook, Alloc::ScratchArena> submissionHooks;
    Vector<usize, Alloc::ScratchArena> nextTimingTicket;
    Optional<HashMap<NotNull<GpuTimingSubmissionTicket*>, usize, Alloc::ScratchArena>> timingTicketIndices;
    Vector<TimingPacketChain, Alloc::ScratchArena> timingPacketChains;
    Vector<u32, Alloc::ScratchArena> submissionHookIndices;
    u64 packetGeneration = 0u;
    u32 packetRangeFirstIndex = 0u;


public:
    explicit TaskSubmissionBindings(Alloc::ScratchArena& scratchArena)noexcept
        : scratchArena(scratchArena)
        , timingTickets(scratchArena)
        , submissionHooks(scratchArena)
        , nextTimingTicket(scratchArena)
        , timingPacketChains(scratchArena)
        , submissionHookIndices(scratchArena)
    {}


public:
    [[nodiscard]] b8 resolve(
        const GpuTaskGraph::DeclarationReadView& declarationAccess,
        const GpuCompiledGraph::ReadView& planAccess,
        const GpuSubmissionPacketRange& range,
        Span<const GpuTaskGraphTaskTimingTicket> taskTimingTickets,
        Span<const GpuTaskGraphTaskSubmissionHook> taskSubmissionHooks
    );
    [[nodiscard]] b8 validateOwnedTimingTicket(GpuSubmissionPacketId packet, GpuTimingSubmissionTicket* timingTicket)const noexcept;
    [[nodiscard]] b8 validateTicket(GpuSubmissionPacketId packet, const Optional<NotNull<GpuTimingSubmissionTicket*>>& ticket)const noexcept{
        return validateOwnedTimingTicket(packet, ticket ? ticket->get() : nullptr);
    }
    [[nodiscard]] const QueueSubmissionPreSubmitHook* findPacketHook(GpuSubmissionPacketId packet)const noexcept;
    [[nodiscard]] const QueueSubmissionPreSubmitHook* collectPacket(GpuSubmissionPacketId packet, Vector<NotNull<GpuTimingSubmissionTicket*>, Alloc::ScratchArena>& inOutTimingTickets)const;


private:
    [[nodiscard]] usize packetOffset(const GpuSubmissionPacketId packet)const noexcept{
        if(packet.generation != packetGeneration || packet.index < packetRangeFirstIndex)
            return Limit<usize>::s_Max;
        return static_cast<usize>(packet.index - packetRangeFirstIndex);
    }
};

class CpuTaskHostSignalCache final : NoCopy{
private:
    struct Entry{
        CpuTaskHandle cpuTask;
        Optional<GpuHostSignalToken> hostSignal;
    };


public:
    explicit CpuTaskHostSignalCache(Alloc::ScratchArena& scratchArena)noexcept
        : m_entries(scratchArena)
    {}


public:
    [[nodiscard]] Expected<Optional<GpuHostSignalToken>> resolve(Device& device, CpuTaskHandle cpuTask);


private:
    Vector<Entry, Alloc::ScratchArena> m_entries;
};

class TaskCompletionBindings final : NoCopy{
private:
    struct ResolvedEntry{
        GpuSubmissionPacketId packet;
        GpuTaskId task;
        CpuTaskHandle completionTask;
        b8 attached = false;
    };


public:
    explicit TaskCompletionBindings(Alloc::ScratchArena& scratchArena)noexcept
        : m_entries(scratchArena)
    {}


public:
    [[nodiscard]] b8 empty()const noexcept{ return m_entries.empty(); }
    [[nodiscard]] b8 resolve(
        const GpuTaskGraph::DeclarationReadView& declarationAccess,
        const GpuCompiledGraph::ReadView& planAccess,
        const GpuSubmissionPacketRange& range,
        u64 cpuDomainIdentity,
        Span<const GpuTaskGraphTaskCompletionBinding> bindings
    );
    [[nodiscard]] b8 packetHasBinding(GpuSubmissionPacketId packet)const noexcept;
    void attachPacket(Device& device, GpuSubmissionPacketId packet, const QueueSubmissionToken& token);
    void cancelUnattached(CpuTaskScheduler& cpuScheduler)noexcept;


private:
    Vector<ResolvedEntry, Alloc::ScratchArena> m_entries;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

