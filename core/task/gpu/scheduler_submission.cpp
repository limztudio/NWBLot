// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "scheduler.h"
#include "scheduler_submission_bindings.h"

#include <core/task/gpu/runtime/packet_runtime_internal.h>
#include <core/task/gpu/graph/persistent_state_tracker.h>
#include <core/task/gpu/graph/task_graph.h>
#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/timing/gpu_timing.h>

#include <global/overflow.h>
#include <global/simd/vector.h>
#include <global/simd/vector_arithmetic.h>
#include <global/termination.h>
#include <global/timer.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_task_scheduler_submission{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AppendUniqueHostSignal(Vector<GpuHostSignalToken, Alloc::ScratchArena>& outSignals, const usize offset, const GpuHostSignalToken& token){
    for(usize idx = offset; idx < outSignals.size(); ++idx){
        if(outSignals[idx] == token)
            return;
    }
    outSignals.push_back(token);
}

[[nodiscard]] b8 CollectExternalDependencies(
    const Device& device,
    const GpuTaskGraph::DeclarationReadView& declarationAccess,
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuCompiledPacketView& packetView,
    const GpuSubmissionPacketId packetID,
    const usize hostSignalOffset,
    Vector<QueueSubmissionToken, Alloc::ScratchArena>& outWaitTokens,
    Vector<GpuHostSignalToken, Alloc::ScratchArena>& outWaitHostSignals,
    Vector<CpuTaskHandle, Alloc::ScratchArena>& outExecuteCpuTasks
){
    const GpuSubmissionPacket& packet = *packetView.plan;
    if(packet.externalDependencyCount == 0u)
        return true;

    const GpuExternalCompletionId* const externalDependencies = packetView.externalDependencies;
    const CpuTaskScheduler& cpuScheduler = device.getCpuScheduler();
    const u64 cpuDomainIdentity = cpuScheduler.domainIdentity();
    const u16 deviceGeneration = device.getDeviceGeneration();

    for(u32 dependencyIndex = 0u; dependencyIndex < packet.externalDependencyCount; ++dependencyIndex){
        const GpuExternalCompletionId completion = externalDependencies[dependencyIndex];
        if(!declarationAccess.validExternalCompletion(completion))
            return false;
        const GpuTaskGraphExternalCompletionView extView = declarationAccess.externalCompletionAt(completion.index);
        switch(extView.kind){
        case GpuExternalCompletionKind::GpuSubmissionToken:{
            const GpuPhysicalQueueInfo* const externalQueue = device.getPhysicalQueueInfo(GpuPhysicalQueueId{ .index = extView.token.physicalQueueIndex, .deviceGeneration = extView.token.deviceGeneration });
            if(!externalQueue || externalQueue->queueClass != extView.token.queue)
                return false;
            outWaitTokens.push_back(extView.token);
            break;
        }
        case GpuExternalCompletionKind::HostSignal:
            if(!extView.hostSignal.valid() || extView.hostSignal.deviceGeneration != deviceGeneration)
                return false;
            AppendUniqueHostSignal(outWaitHostSignals, hostSignalOffset, extView.hostSignal);
            break;
        case GpuExternalCompletionKind::CpuTask:{
            if(!extView.cpuTask.valid() || extView.cpuTask.domainIdentity != cpuDomainIdentity)
                return false;
            if(extView.cpuDependencyStage == GpuCpuDependencyStage::Record){
                if(cpuScheduler.queryStatus(extView.cpuTask) != CpuTaskStatus::Completed)
                    return false;
                break;
            }
            if(extView.cpuDependencyStage != GpuCpuDependencyStage::Execute)
                return false;
            b8 duplicateCpuTask = false;
            for(const CpuTaskHandle existing : outExecuteCpuTasks){
                if(existing == extView.cpuTask){
                    duplicateCpuTask = true;
                    break;
                }
            }
            if(!duplicateCpuTask)
                outExecuteCpuTasks.push_back(extView.cpuTask);
            break;
        }
        default:
            return false;
        }
    }

    return GpuPacketRuntimeDetail::ValidateInitialOwnershipCompletions(declarationAccess, planAccess, packetID);
}

[[nodiscard]] b8 ResolveExecuteCpuTaskHostSignals(
    const Span<const CpuTaskHandle> cpuTasks,
    const usize hostSignalOffset,
    Device& device,
    GpuTaskSubmissionDetail::CpuTaskHostSignalCache& cache,
    Vector<GpuHostSignalToken, Alloc::ScratchArena>& outWaitHostSignals
){
    for(const CpuTaskHandle cpuTask : cpuTasks){
        const auto resolved = cache.resolve(device, cpuTask);
        if(!resolved)
            return false;
        if(resolved->has_value())
            AppendUniqueHostSignal(outWaitHostSignals, hostSignalOffset, **resolved);
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuTaskScheduler::PreparedTimingTicketsUnwindScope final : NoCopy{
private:
    struct Mode{
        enum Enum : u8{
            Rollback,
            Abandon,
            Released,
        };
    };


public:
    PreparedTimingTicketsUnwindScope(const NotNull<GpuTimingSubmissionTicket*>* const tickets, usize& preparedTicketCount)noexcept
        : m_tickets(tickets)
        , m_preparedTicketCount(preparedTicketCount)
    {}
    ~PreparedTimingTicketsUnwindScope()noexcept{
        static_assert(noexcept(static_cast<GpuTimingSubmissionTicket*>(nullptr)->rollbackPreparedSubmission()));
        static_assert(noexcept(static_cast<GpuTimingSubmissionTicket*>(nullptr)->abandonWithoutCallbacks()));

        if(m_mode == Mode::Rollback){
            while(m_preparedTicketCount > 0u)
                m_tickets[--m_preparedTicketCount]->rollbackPreparedSubmission();
        }
        else if(m_mode == Mode::Abandon){
            while(m_preparedTicketCount > 0u)
                m_tickets[--m_preparedTicketCount]->abandonWithoutCallbacks();
        }
    }


public:
    void abandonOnUnwind()noexcept{ m_mode = Mode::Abandon; }

    void release()noexcept{ m_mode = Mode::Released; }


private:
    const NotNull<GpuTimingSubmissionTicket*>* m_tickets = nullptr;
    usize& m_preparedTicketCount;
    Mode::Enum m_mode = Mode::Rollback;
};


class GpuTaskScheduler::SubmittingPacketUnwindScope final : NoCopy{
public:
    SubmittingPacketUnwindScope(GpuTaskGraph& graph, GpuGraphSubmissionTransaction& transaction, const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess)noexcept
        : m_graph(graph)
        , m_compiledGraph(compiledGraph)
        , m_planAccess(planAccess)
        , m_transaction(transaction)
    {}
    ~SubmittingPacketUnwindScope()noexcept{
        if(!m_submissionLease)
            return;

        NothrowScopedLock resolutionLock(m_transaction.m_resolutionMutex);
        m_transaction.abandonSubmittingPacketAfterExceptionWithinSubmissionOperation(m_graph, *m_submissionLease, m_compiledGraph, m_planAccess, m_packet);
    }


public:
    void arm(const GpuSubmissionPacketId packet, GpuPacketSubmissionLease& submissionLease)noexcept{
        if(m_submissionLease)
            FOUNDATION_FATAL_ASSERT_MSG(false, "packet submission unwind scope may arm exactly once");
        m_packet = packet;
        m_submissionLease = &submissionLease;
    }

    void release()noexcept{ m_submissionLease = nullptr; }


private:
    GpuTaskGraph& m_graph;
    const GpuCompiledGraph& m_compiledGraph;
    const GpuCompiledGraph::ReadView& m_planAccess;
    GpuGraphSubmissionTransaction& m_transaction;
    GpuPacketSubmissionLease* m_submissionLease = nullptr;
    GpuSubmissionPacketId m_packet;
};


struct GpuTaskScheduler::BatchEntryState final{
    GpuSubmissionPacketId packet;
    const GpuRecordedPacket* recordedPacket = nullptr;
    usize timingTicketOffset = 0u;
    usize timingTicketCount = 0u;
    usize waitTokenOffset = 0u;
    usize waitTokenCount = 0u;
    usize waitHostSignalOffset = 0u;
    usize waitHostSignalCount = 0u;
    usize ownershipBeginCount = 0u;
    usize preparedTimingTicketCount = 0u;
    usize intraBatchSameQueueElisionCount = 0u;
    GpuPacketRuntimeDetail::PacketWaitStatistics waitStatistics;
    GpuPacketSubmissionLease submissionLease;
    GpuGraphSubmissionTransaction::NativeSubmissionInfo nativeSubmissionInfo;
};

class GpuTaskScheduler::BatchOwnershipBuffer final : NoCopy{
private:
    struct SlabHeader{
        SlabHeader* prev = nullptr;
        SlabHeader* next = nullptr;
        usize capacity = 0u;
        usize beginIndex = 0u;
        usize endIndex = 0u;
        usize byteSize = 0u;
    };


private:
    [[nodiscard]] static constexpr usize SlabHeaderAlignedBytes()noexcept{
        constexpr usize headerSize = sizeof(SlabHeader);
        constexpr usize slotAlign = alignof(CommandList::GraphSubmissionOwnership);
        return (headerSize + slotAlign - 1u) & ~(slotAlign - 1u);
    }

    [[nodiscard]] static constexpr usize SlabAlignment()noexcept{
        return Max(alignof(SlabHeader), alignof(CommandList::GraphSubmissionOwnership));
    }

    [[nodiscard]] static CommandList::GraphSubmissionOwnership* SlabSlots(SlabHeader& slab)noexcept{
        return reinterpret_cast<CommandList::GraphSubmissionOwnership*>(reinterpret_cast<u8*>(&slab) + SlabHeaderAlignedBytes());
    }


public:
    BatchOwnershipBuffer(Alloc::ScratchArena& scratchArena, const usize initialEntryCount)noexcept
        : m_scratchArena(scratchArena)
        , m_defaultSlabCapacity(Max<usize>(initialEntryCount, 16u))
    {}
    ~BatchOwnershipBuffer()noexcept{
        clear();
    }


public:
    [[nodiscard]] usize count()const noexcept{ return m_activeCount; }

    [[nodiscard]] b8 acquire(CommandList& commandList)noexcept{
        if(!m_tail || m_tail->endIndex == m_tail->capacity){
            if(!appendSlab())
                return false;
        }
        CommandList::GraphSubmissionOwnership* const slot = SlabSlots(*m_tail) + m_tail->endIndex;
        new(slot) CommandList::GraphSubmissionOwnership(commandList);
        if(!slot->m_acquired){
            slot->~GraphSubmissionOwnership();
            return false;
        }
        ++m_tail->endIndex;
        ++m_activeCount;
        return true;
    }

    void popTo(const usize targetCount)noexcept{
        while(m_activeCount > targetCount && m_tail){
            if(m_tail->endIndex > m_tail->beginIndex){
                --m_tail->endIndex;
                SlabSlots(*m_tail)[m_tail->endIndex].~GraphSubmissionOwnership();
                --m_activeCount;
                continue;
            }
            popEmptyTailSlab();
        }
    }

    void acceptNext(usize acceptCount)noexcept{
        while(acceptCount > 0u && m_head){
            if(m_head->beginIndex < m_head->endIndex){
                CommandList::GraphSubmissionOwnership& slot = SlabSlots(*m_head)[m_head->beginIndex];
                slot.accept();
                slot.~GraphSubmissionOwnership();
                ++m_head->beginIndex;
                --m_activeCount;
                --acceptCount;
                continue;
            }
            popEmptyHeadSlab();
        }
    }

    void acceptAll()noexcept{
        while(m_head){
            CommandList::GraphSubmissionOwnership* const slots = SlabSlots(*m_head);
            while(m_head->beginIndex < m_head->endIndex){
                slots[m_head->beginIndex].accept();
                slots[m_head->beginIndex].~GraphSubmissionOwnership();
                ++m_head->beginIndex;
                --m_activeCount;
            }
            popEmptyHeadSlab();
        }
        m_tail = nullptr;
    }

    void clear()noexcept{
        while(m_tail){
            CommandList::GraphSubmissionOwnership* const slots = SlabSlots(*m_tail);
            while(m_tail->endIndex > m_tail->beginIndex){
                --m_tail->endIndex;
                slots[m_tail->endIndex].~GraphSubmissionOwnership();
                --m_activeCount;
            }
            popEmptyTailSlab();
        }
        m_head = nullptr;
    }


private:
    [[nodiscard]] b8 appendSlab()noexcept{
        const usize capacity = m_defaultSlabCapacity;
        if(MultiplyOverflows<usize>(capacity, sizeof(CommandList::GraphSubmissionOwnership)))
            return false;
        const usize payloadBytes = capacity * sizeof(CommandList::GraphSubmissionOwnership);
        if(AddOverflows<usize>(SlabHeaderAlignedBytes(), payloadBytes))
            return false;
        const usize byteSize = SlabHeaderAlignedBytes() + payloadBytes;
        void* const memory = m_scratchArena.allocate(SlabAlignment(), byteSize);
        if(!memory)
            return false;
        SlabHeader* const slab = new(memory) SlabHeader();
        slab->capacity = capacity;
        slab->byteSize = byteSize;
        slab->prev = m_tail;
        if(m_tail)
            m_tail->next = slab;
        else
            m_head = slab;
        m_tail = slab;
        return true;
    }

    void popEmptyTailSlab()noexcept{
        SlabHeader* const dead = m_tail;
        SlabHeader* const prev = dead->prev;
        if(prev)
            prev->next = nullptr;
        else
            m_head = nullptr;
        m_tail = prev;
        const usize byteSize = dead->byteSize;
        dead->~SlabHeader();
        m_scratchArena.deallocate(dead, SlabAlignment(), byteSize);
    }

    void popEmptyHeadSlab()noexcept{
        SlabHeader* const dead = m_head;
        SlabHeader* const next = dead->next;
        if(next)
            next->prev = nullptr;
        else
            m_tail = nullptr;
        m_head = next;
        const usize byteSize = dead->byteSize;
        dead->~SlabHeader();
        m_scratchArena.deallocate(dead, SlabAlignment(), byteSize);
    }


private:
    Alloc::ScratchArena& m_scratchArena;
    usize m_defaultSlabCapacity = 16u;
    SlabHeader* m_head = nullptr;
    SlabHeader* m_tail = nullptr;
    usize m_activeCount = 0u;
};

class GpuTaskScheduler::BatchEntryBuffer final : NoCopy{
    static_assert(IsNothrowConstructible_V<BatchEntryState>);


public:
    BatchEntryBuffer(Alloc::ScratchArena& scratchArena, const usize count)noexcept
        : m_scratchArena(scratchArena)
    {
        if(count == 0u || MultiplyOverflows<usize>(count, sizeof(BatchEntryState)))
            return;

        const usize byteSize = count * sizeof(BatchEntryState);
        void* const storage = m_scratchArena.allocate(alignof(BatchEntryState), byteSize);
        if(!storage)
            return;

        m_entries = static_cast<BatchEntryState*>(storage);
        m_byteSize = byteSize;
        for(usize index = 0u; index < count; ++index)
            new(m_entries + index) BatchEntryState();
        m_count = count;
    }
    ~BatchEntryBuffer()noexcept{
        if(!m_entries)
            return;

        for(usize index = m_count; index > 0u; --index)
            m_entries[index - 1u].~BatchEntryState();
        m_scratchArena.deallocate(m_entries, alignof(BatchEntryState), m_byteSize);
    }


public:
    [[nodiscard]] BatchEntryState& operator[](const usize index)noexcept{ return m_entries[index]; }


public:
    [[nodiscard]] b8 valid()const noexcept{ return m_entries != nullptr; }
    [[nodiscard]] BatchEntryState* data()noexcept{ return m_entries; }


private:
    Alloc::ScratchArena& m_scratchArena;
    BatchEntryState* m_entries = nullptr;
    usize m_count = 0u;
    usize m_byteSize = 0u;
};

class GpuTaskScheduler::BatchPreparedTimingTicketsUnwindScope final : NoCopy{
private:
    struct Mode{
        enum Enum : u8{
            Rollback,
            Abandon,
            Released,
        };
    };


public:
    BatchPreparedTimingTicketsUnwindScope(
        BatchEntryState* const entries,
        const Vector<NotNull<GpuTimingSubmissionTicket*>, Alloc::ScratchArena>& tickets,
        const usize& entryCount
    )noexcept
        : m_entries(entries)
        , m_tickets(tickets)
        , m_entryCount(entryCount)
    {}
    ~BatchPreparedTimingTicketsUnwindScope()noexcept{
        if(m_mode == Mode::Released || !m_entries)
            return;

        for(usize entryIndex = m_beginIndex; entryIndex < m_entryCount; ++entryIndex){
            BatchEntryState& entry = m_entries[entryIndex];
            while(entry.preparedTimingTicketCount > 0u){
                const usize ticketIndex = entry.timingTicketOffset + --entry.preparedTimingTicketCount;
                if(m_mode == Mode::Rollback)
                    m_tickets[ticketIndex]->rollbackPreparedSubmission();
                else
                    m_tickets[ticketIndex]->abandonWithoutCallbacks();
            }
        }
    }


public:
    void abandonOnUnwind()noexcept{ m_mode = Mode::Abandon; }
    void advanceTo(const usize beginIndex)noexcept{ m_beginIndex = beginIndex; }
    void release()noexcept{ m_mode = Mode::Released; }


private:
    BatchEntryState* m_entries = nullptr;
    const Vector<NotNull<GpuTimingSubmissionTicket*>, Alloc::ScratchArena>& m_tickets;
    usize m_beginIndex = 0u;
    const usize& m_entryCount;
    Mode::Enum m_mode = Mode::Rollback;
};

class GpuTaskScheduler::BatchSubmittingPacketsUnwindScope final : NoCopy{
public:
    BatchSubmittingPacketsUnwindScope(GpuTaskGraph& graph, GpuGraphSubmissionTransaction& transaction, const GpuCompiledGraph& compiledGraph, const GpuCompiledGraph::ReadView& planAccess, BatchEntryState* const entries)noexcept
        : m_graph(graph)
        , m_compiledGraph(compiledGraph)
        , m_planAccess(planAccess)
        , m_transaction(transaction)
        , m_entries(entries)
    {}
    ~BatchSubmittingPacketsUnwindScope()noexcept{
        if(!m_entries || m_beginIndex >= m_endIndex)
            return;

        NothrowScopedLock resolutionLock(m_transaction.m_resolutionMutex);
        for(usize entryIndex = m_beginIndex; entryIndex < m_endIndex; ++entryIndex){
            BatchEntryState& entry = m_entries[entryIndex];
            if(entry.submissionLease.valid())
                m_transaction.abandonSubmittingPacketAfterExceptionWithinSubmissionOperation(m_graph, entry.submissionLease, m_compiledGraph, m_planAccess, entry.packet);
        }
    }


public:
    void arm(const usize endIndex)noexcept{ m_endIndex = endIndex; }
    void advanceTo(const usize beginIndex)noexcept{ m_beginIndex = beginIndex; }
    void release()noexcept{ m_endIndex = 0u; }


private:
    GpuTaskGraph& m_graph;
    const GpuCompiledGraph& m_compiledGraph;
    const GpuCompiledGraph::ReadView& m_planAccess;
    GpuGraphSubmissionTransaction& m_transaction;
    BatchEntryState* m_entries = nullptr;
    usize m_beginIndex = 0u;
    usize m_endIndex = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 GpuTaskScheduler::submitPacketWithinSubmissionOperation(
    const GpuTaskGraph::DeclarationReadView& declarationAccess,
    const GpuCompiledGraph& compiledGraph,
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuRecordedGraph& recordedGraph,
    const GpuRecordedGraph::ArtifactOperation& artifactAccess,
    const GpuSubmissionPacketId& packetID,
    const Span<const NotNull<GpuTimingSubmissionTicket*>> timingTickets,
    const QueueSubmissionPreSubmitHook* const preSubmitHook,
    const GpuTaskSubmissionDetail::TaskCallbackBindings<GpuTaskGraphTaskAcceptedCallback>& taskAcceptedCallbacks,
    GpuTaskSubmissionDetail::CpuTaskHostSignalCache& cpuHostSignalCache,
    GpuTaskSubmissionDetail::TaskCompletionBindings* const taskCompletionBindings,
    Alloc::ScratchArena& scratchArena,
    GpuTaskGraph& graph,
    GpuGraphSubmissionTransaction& transaction
)const{
    if(!declarationAccess.validFor(graph) || !planAccess.validFor(compiledGraph) || !artifactAccess.validFor(recordedGraph) || !GpuGraphSubmissionTransaction::SubmissionOperation::ActiveFor(transaction))
        return false;

    const usize timingTicketCount = timingTickets.size();
    if(
        device().getDeviceGeneration() != planAccess.deviceGeneration()
        || !recordedGraph.validForWithinArtifactOperation(graph, declarationAccess, compiledGraph, planAccess, artifactAccess)
        || !transaction.validFor(planAccess)
        || (timingTicketCount != 0u && !timingTickets.data())
        || (preSubmitHook && !preSubmitHook->valid())
    )
        return false;

    const GpuCompiledPacketView packetView = planAccess.packet(packetID);
    if(!packetView.valid())
        return false;
    const GpuSubmissionPacket& packet = *packetView.plan;
    GpuTimingSubmissionTicket* const ownedTimingTicket = recordedGraph.packetTimingTicket(packetID, artifactAccess);
    if(packet.recordsTiming != static_cast<b8>(ownedTimingTicket))
        return false;
    Vector<NotNull<GpuTimingSubmissionTicket*>, Alloc::ScratchArena> submissionTimingTickets(scratchArena);
    submissionTimingTickets.reserve(timingTicketCount + (ownedTimingTicket ? 1u : 0u));
    if(ownedTimingTicket)
        submissionTimingTickets.push_back(MakeNotNull(ownedTimingTicket));
    for(usize timingTicketIndex = 0u; timingTicketIndex < timingTicketCount; ++timingTicketIndex){
        if(timingTickets[timingTicketIndex].get() != ownedTimingTicket)
            submissionTimingTickets.push_back(timingTickets[timingTicketIndex]);
    }
    if(!graph.packetReadyForSubmission(compiledGraph, planAccess, packetID, recordedGraph.recordingAttemptGenerationWithinArtifactOperation(artifactAccess)))
        return false;

    const GpuRecordedPacket* const recordedPacket = recordedGraph.findWithinArtifactOperation(packetID, artifactAccess);
    const GpuPhysicalQueueInfo* const queue = planAccess.queueInfo(packet.queue);
    if(!recordedPacket || recordedPacket->commandListCount == 0u || recordedPacket->commandListCount > GpuRecordedPacket::s_MaxCommandLists || !queue || !device().matchesPhysicalQueueIdentity(packet.queue)){
        return false;
    }
    for(u8 commandListIndex = 0u; commandListIndex < recordedPacket->commandListCount; ++commandListIndex){
        CommandList* const commandList = recordedPacket->commandLists[commandListIndex];
        if(!commandList)
            return false;
    }

    Vector<QueueSubmissionToken, Alloc::ScratchArena> waitTokens(scratchArena);
    waitTokens.reserve(packet.dependencyCount + packet.externalDependencyCount + (packet.joinsAcceptedQueueFrontier ? planAccess.packetCount() : 0u));
    Vector<GpuHostSignalToken, Alloc::ScratchArena> waitHostSignals(scratchArena);
    Vector<CpuTaskHandle, Alloc::ScratchArena> pendingExecuteCpuTasks(scratchArena);
    if(packet.externalDependencyCount != 0u){
        waitHostSignals.reserve(packet.externalDependencyCount);
        pendingExecuteCpuTasks.reserve(packet.externalDependencyCount);
    }
    const GpuPacketDependency* const dependencies = packetView.dependencies;
    for(u32 dependencyIndex = 0u; dependencyIndex < packet.dependencyCount; ++dependencyIndex){
        const QueueSubmissionToken token = transaction.packetToken(dependencies[dependencyIndex].producer);
        if(!token.valid())
            return false;
        waitTokens.push_back(token);
    }

    if(!__hidden_gpu_task_scheduler_submission::CollectExternalDependencies(
        device(),
        declarationAccess,
        planAccess,
        packetView,
        packetID,
        0u,
        waitTokens,
        waitHostSignals,
        pendingExecuteCpuTasks
    ))
        return false;

    if(packet.joinsAcceptedQueueFrontier && !transaction.appendAcceptedQueueFrontierWaitTokens(packet.queue, waitTokens))
        return false;

    SubmittingPacketUnwindScope submittingPacketUnwind(graph, transaction, compiledGraph, planAccess);
    usize preparedTimingTicketCount = 0u;
    PreparedTimingTicketsUnwindScope preparedTimingTicketsUnwind(submissionTimingTickets.data(), preparedTimingTicketCount);
    for(; preparedTimingTicketCount < submissionTimingTickets.size(); ++preparedTimingTicketCount){
        if(submissionTimingTickets[preparedTimingTicketCount]->prepareSubmissionAfterCommandListValidation(Span<CommandList* const>(recordedPacket->commandLists.data(), recordedPacket->commandListCount), waitTokens))
            continue;
        return false;
    }

    Array<Optional<CommandList::GraphSubmissionOwnership>, GpuRecordedPacket::s_MaxCommandLists> graphSubmissionOwnerships;
    for(u8 commandListIndex = 0u; commandListIndex < recordedPacket->commandListCount; ++commandListIndex){
        graphSubmissionOwnerships[commandListIndex].emplace(*recordedPacket->commandLists[commandListIndex]);
        if(graphSubmissionOwnerships[commandListIndex].value().m_acquired)
            continue;
        return false;
    }

    for(const QueueSubmissionToken& waitToken : waitTokens){
        if(device().validateSubmissionWaitToken(waitToken))
            continue;
        return false;
    }

    if(!__hidden_gpu_task_scheduler_submission::ResolveExecuteCpuTaskHostSignals(pendingExecuteCpuTasks, 0u, device(), cpuHostSignalCache, waitHostSignals))
        return false;

    GpuGraphSubmissionTransaction::NativeSubmissionInfo nativeSubmissionInfo;
    nativeSubmissionInfo.commandListCount = recordedPacket->commandListCount;
    const GpuPacketRuntimeDetail::PacketWaitStatistics waitStatistics = GpuPacketRuntimeDetail::CountPacketWaitStatistics(packet.queue, waitTokens, scratchArena);
    nativeSubmissionInfo.plannedWaitTokenCount = waitStatistics.plannedWaitTokenCount;
    nativeSubmissionInfo.sameQueueWaitElisionCount = waitStatistics.sameQueueWaitElisionCount;
    nativeSubmissionInfo.mergedTimelineWaitCount = waitStatistics.mergedTimelineWaitCount;

    GpuPacketSubmissionLease submissionLease;
    if(!transaction.beginPacketSubmission(graph, compiledGraph, packetID, recordedGraph.recordingAttemptGeneration(), submissionLease))
        return false;
    preparedTimingTicketsUnwind.abandonOnUnwind();
    submittingPacketUnwind.arm(packetID, submissionLease);

    QueueSubmissionDesc submitDesc;
    if(!waitTokens.empty())
        submitDesc.setWaitTokens(waitTokens);
    if(!waitHostSignals.empty())
        submitDesc.setWaitHostSignals(waitHostSignals);
    if(preSubmitHook)
        submitDesc.setPreSubmitHook(*preSubmitHook);
    const Timer submissionBegin = TimerNow();
    const auto submission = device().executeGraphCommandLists(recordedPacket->commandLists.data(), recordedPacket->commandListCount, packet.queue, submitDesc);
    const QueueSubmissionToken token = submission ? submission->token : QueueSubmissionToken{};
    const usize emittedTimelineWaitCount = submission ? submission->timelineWaitCount : 0u;
    if(token.valid()){
        for(u8 commandListIndex = 0u; commandListIndex < recordedPacket->commandListCount; ++commandListIndex){
            graphSubmissionOwnerships[commandListIndex].value().accept();
            graphSubmissionOwnerships[commandListIndex].reset();
        }
        if(m_persistentStateTracker){
            if(const CommandListResourceStateHandoff* const seed = recordedGraph.packetStateSeed(packetID, artifactAccess); seed && seed->valid())
                m_persistentStateTracker->commitAcceptedHandoff(*seed);
        }
    }
    else{
        for(u8 commandListIndex = 0u; commandListIndex < recordedPacket->commandListCount; ++commandListIndex)
            graphSubmissionOwnerships[commandListIndex].reset();
    }
    b8 accepted = false;
    {
        SubmittingPacketUnwindScope resolutionSubmittingPacketUnwind(graph, transaction, compiledGraph, planAccess);
        PreparedTimingTicketsUnwindScope resolutionPreparedTimingTicketsUnwind(submissionTimingTickets.data(), preparedTimingTicketCount);
        ScopedLock resolutionLock(transaction.m_resolutionMutex);
        resolutionPreparedTimingTicketsUnwind.abandonOnUnwind();
        resolutionSubmittingPacketUnwind.arm(packetID, submissionLease);
        preparedTimingTicketsUnwind.release();
        submittingPacketUnwind.release();

        if(!token.valid()){
            b8 timingResolved = true;
            for(const auto timingTicket : submissionTimingTickets){
                if(!timingTicket->resolveSubmission({}))
                    timingResolved = false;
            }
            resolutionPreparedTimingTicketsUnwind.release();
            resolutionSubmittingPacketUnwind.release();
            transaction.rejectSubmittingPacket(graph, submissionLease, compiledGraph, planAccess, packetID);
            if(submissionLease.valid())
                FOUNDATION_FATAL_ASSERT_MSG(false, "rejected native submission must consume its exact packet lease");
            if(!timingResolved)
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("GPU task graph: Rejected packet failed to discard prepared timing ownership"));
            return false;
        }

        FOUNDATION_ASSERT(token.matchesPhysicalQueue(packet.queue.index, packet.queue.deviceGeneration));
        if(emittedTimelineWaitCount > waitStatistics.timelineWaitCount)
            TerminateInvariant();
        nativeSubmissionInfo.timelineWaitCount = emittedTimelineWaitCount;
        nativeSubmissionInfo.inheritedTimelineWaitElisionCount = waitStatistics.timelineWaitCount - emittedTimelineWaitCount;
        nativeSubmissionInfo.submissionSeconds = DurationInSeconds<f64>(TimerNow(), submissionBegin);
        resolutionPreparedTimingTicketsUnwind.release();
        resolutionSubmittingPacketUnwind.release();
        accepted = transaction.acceptSubmittingPacket(graph, submissionLease, compiledGraph, packetID, token, nativeSubmissionInfo, submissionTimingTickets.data(), submissionTimingTickets.size(), taskAcceptedCallbacks);
    }
    if(taskCompletionBindings)
        taskCompletionBindings->attachPacket(device(), packetID, token);
    return accepted;
}

b8 GpuTaskScheduler::submitPacketBatchWithinSubmissionOperation(
    const GpuTaskGraph::DeclarationReadView& declarationAccess,
    const GpuCompiledGraph& compiledGraph,
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuRecordedGraph& recordedGraph,
    const GpuRecordedGraph::ArtifactOperation& artifactAccess,
    const usize batchStart,
    const usize batchEnd,
    const GpuPhysicalQueueId& batchQueue,
    const GpuTaskSubmissionDetail::TaskSubmissionBindings& bindings,
    const GpuTaskSubmissionDetail::TaskCallbackBindings<GpuTaskGraphTaskAcceptedCallback>& taskAcceptedCallbacks,
    const b8 packetsValidatedReady,
    GpuTaskSubmissionDetail::CpuTaskHostSignalCache& cpuHostSignalCache,
    GpuTaskSubmissionDetail::TaskCompletionBindings* const taskCompletionBindings,
    Alloc::ScratchArena& scratchArena,
    GpuTaskGraph& graph,
    GpuGraphSubmissionTransaction& transaction,
    GpuSubmissionPacketId* const outFailedPacket
)const{
    if(!declarationAccess.validFor(graph) || !planAccess.validFor(compiledGraph) || !artifactAccess.validFor(recordedGraph) || !GpuGraphSubmissionTransaction::SubmissionOperation::ActiveFor(transaction))
        return false;
    if(
        device().getDeviceGeneration() != planAccess.deviceGeneration()
        || !recordedGraph.validForWithinArtifactOperation(graph, declarationAccess, compiledGraph, planAccess, artifactAccess)
        || !transaction.validFor(planAccess)
        || !device().matchesPhysicalQueueIdentity(batchQueue)
    )
        return false;
    const GpuPhysicalQueueInfo* const batchQueueInfo = planAccess.queueInfo(batchQueue);
    if(!batchQueueInfo || batchStart >= batchEnd)
        return false;

    const usize initialBatchCount = batchEnd - batchStart;
    BatchEntryBuffer entries(scratchArena, initialBatchCount);
    if(!entries.valid())
        return false;
    BatchOwnershipBuffer ownerships(scratchArena, initialBatchCount);
    Vector<NotNull<GpuTimingSubmissionTicket*>, Alloc::ScratchArena> allTimingTickets(scratchArena);
    Vector<NotNull<GpuTimingSubmissionTicket*>, Alloc::ScratchArena> collectedTimingTickets(scratchArena);
    if(!bindings.timingTickets.empty()){
        allTimingTickets.reserve(bindings.timingTickets.size() + initialBatchCount);
        collectedTimingTickets.reserve(bindings.timingTickets.size());
    }
    Vector<QueueSubmissionToken, Alloc::ScratchArena> allWaitTokens(scratchArena);
    Vector<GpuHostSignalToken, Alloc::ScratchArena> allWaitHostSignals(scratchArena);
    Vector<CpuTaskHandle, Alloc::ScratchArena> entryExecuteCpuTasks(scratchArena);
    Optional<HashSet<CommandList*, Alloc::ScratchArena>> seenCommandLists;
    if(initialBatchCount > 8u)
        seenCommandLists.emplace(initialBatchCount * 2u, scratchArena);
    struct ValidatedQueueMaxToken{
        u64 maxValidatedValue = 0u;
        u16 physicalQueueIndex = Limit<u16>::s_Max;
        u16 deviceGeneration = 0u;
        CommandQueue::Enum queue = CommandQueue::kCount;
    };
    Array<ValidatedQueueMaxToken, 16> validatedWaitCache{};
    usize validatedWaitCacheCount = 0u;
    const auto validateWaitTokenCached = [&](const QueueSubmissionToken& waitToken)noexcept -> b8{
        for(usize index = 0u; index < validatedWaitCacheCount; ++index){
            ValidatedQueueMaxToken& cached = validatedWaitCache[index];
            if(cached.physicalQueueIndex == waitToken.physicalQueueIndex && cached.deviceGeneration == waitToken.deviceGeneration && cached.queue == waitToken.queue){
                if(waitToken.value <= cached.maxValidatedValue)
                    return true;
                if(!device().validateSubmissionWaitToken(waitToken))
                    return false;
                cached.maxValidatedValue = waitToken.value;
                return true;
            }
        }
        if(!device().validateSubmissionWaitToken(waitToken))
            return false;
        if(validatedWaitCacheCount < validatedWaitCache.size())
            validatedWaitCache[validatedWaitCacheCount++] = ValidatedQueueMaxToken{
                .maxValidatedValue = waitToken.value,
                .physicalQueueIndex = waitToken.physicalQueueIndex,
                .deviceGeneration = waitToken.deviceGeneration,
                .queue = waitToken.queue,
            };
        return true;
    };

    const u64 recordingAttemptGeneration = recordedGraph.recordingAttemptGenerationWithinArtifactOperation(artifactAccess);
    const b8 allBatchPacketsReady = packetsValidatedReady || graph.packetsReadyForSubmission(compiledGraph, planAccess, GpuSubmissionPacketRange{ planAccess.packetIdAt(batchStart), initialBatchCount }, recordingAttemptGeneration);
    const auto truncateTimingTickets = [&](const usize targetSize)noexcept{
        while(allTimingTickets.size() > targetSize)
            allTimingTickets.pop_back();
    };
    const auto truncateWaitTokens = [&](const usize targetSize)noexcept{
        while(allWaitTokens.size() > targetSize)
            allWaitTokens.pop_back();
    };
    const auto truncateWaitHostSignals = [&](const usize targetSize)noexcept{
        while(allWaitHostSignals.size() > targetSize)
            allWaitHostSignals.pop_back();
    };

    usize activeBatchCount = 0u;
    BatchSubmittingPacketsUnwindScope batchSubmittingUnwind(graph, transaction, compiledGraph, planAccess, entries.data());
    BatchPreparedTimingTicketsUnwindScope batchTimingUnwind(entries.data(), allTimingTickets, activeBatchCount);
    GpuSubmissionPacketId trailingSinglePacket;
    const QueueSubmissionPreSubmitHook* trailingHook = nullptr;
    const auto prepareEntry = [&](const usize entryIndex) -> b8{
        BatchEntryState& entry = entries[entryIndex];
        const GpuSubmissionPacketId packetID = planAccess.packetIdAt(batchStart + entryIndex);
        entry.packet = packetID;

        const GpuCompiledPacketView packetView = planAccess.packet(packetID);
        if(!packetView.valid())
            return false;
        const GpuSubmissionPacket& packet = *packetView.plan;
        if(packet.queue != batchQueue)
            return false;

        GpuTimingSubmissionTicket* const ownedTimingTicket = recordedGraph.packetTimingTicket(packetID, artifactAccess);
        if(packet.recordsTiming != static_cast<b8>(ownedTimingTicket))
            return false;
        if(!allBatchPacketsReady && !graph.packetReadyForSubmission(compiledGraph, planAccess, packetID, recordingAttemptGeneration))
            return false;

        const GpuRecordedPacket* const recordedPacket = recordedGraph.findWithinArtifactOperation(packetID, artifactAccess);
        if(!recordedPacket || recordedPacket->commandListCount == 0u || recordedPacket->commandListCount > GpuRecordedPacket::s_MaxCommandLists)
            return false;
        for(u8 commandListIndex = 0u; commandListIndex < recordedPacket->commandListCount; ++commandListIndex){
            CommandList* const commandList = recordedPacket->commandLists[commandListIndex];
            if(!commandList)
                return false;
            if(seenCommandLists){
                if(!seenCommandLists->insert(commandList).second)
                    return false;
            }
            else{
                for(usize earlierEntry = 0u; earlierEntry < entryIndex; ++earlierEntry){
                    const GpuRecordedPacket* const earlierPacket = entries[earlierEntry].recordedPacket;
                    for(u8 earlierCmdIndex = 0u; earlierCmdIndex < earlierPacket->commandListCount; ++earlierCmdIndex){
                        if(earlierPacket->commandLists[earlierCmdIndex] == commandList)
                            return false;
                    }
                }
            }
        }
        entry.recordedPacket = recordedPacket;

        const QueueSubmissionPreSubmitHook* const packetHook = bindings.collectPacket(packetID, collectedTimingTickets);
        if(packetHook != nullptr){
            if(entryIndex + 1u != initialBatchCount)
                return false;
            trailingHook = packetHook;
        }
        entry.timingTicketOffset = allTimingTickets.size();
        if(ownedTimingTicket)
            allTimingTickets.push_back(MakeNotNull(ownedTimingTicket));
        for(const NotNull<GpuTimingSubmissionTicket*> ticket : collectedTimingTickets){
            if(ticket.get() != ownedTimingTicket)
                allTimingTickets.push_back(ticket);
        }
        entry.timingTicketCount = allTimingTickets.size() - entry.timingTicketOffset;

        entry.waitTokenOffset = allWaitTokens.size();
        entry.waitHostSignalOffset = allWaitHostSignals.size();
        entryExecuteCpuTasks.clear();
        if(packet.dependencyCount != 0u){
            if(!transaction.appendPacketDependencyWaitTokensWithinSubmissionOperation(
                planAccess,
                Span<const GpuPacketDependency>(packetView.dependencies, packet.dependencyCount),
                batchStart,
                batchStart + entryIndex,
                allWaitTokens,
                entry.intraBatchSameQueueElisionCount
            )){
                truncateTimingTickets(entry.timingTicketOffset);
                truncateWaitTokens(entry.waitTokenOffset);
                truncateWaitHostSignals(entry.waitHostSignalOffset);
                return false;
            }
        }

        if(!__hidden_gpu_task_scheduler_submission::CollectExternalDependencies(
            device(),
            declarationAccess,
            planAccess,
            packetView,
            packetID,
            entry.waitHostSignalOffset,
            allWaitTokens,
            allWaitHostSignals,
            entryExecuteCpuTasks
        )){
            truncateTimingTickets(entry.timingTicketOffset);
            truncateWaitTokens(entry.waitTokenOffset);
            truncateWaitHostSignals(entry.waitHostSignalOffset);
            return false;
        }
        if(packet.joinsAcceptedQueueFrontier && !transaction.appendAcceptedQueueFrontierWaitTokens(batchQueue, allWaitTokens)){
            truncateTimingTickets(entry.timingTicketOffset);
            truncateWaitTokens(entry.waitTokenOffset);
            truncateWaitHostSignals(entry.waitHostSignalOffset);
            return false;
        }

        entry.waitTokenCount = allWaitTokens.size() - entry.waitTokenOffset;
        const Span<const QueueSubmissionToken> entryWaitTokens(
            entry.waitTokenCount != 0u ? allWaitTokens.data() + entry.waitTokenOffset : nullptr,
            entry.waitTokenCount
        );

        if(entry.timingTicketCount != 0u){
            Vector<QueueSubmissionToken, Alloc::ScratchArena> ticketWaitTokens(scratchArena);
            ticketWaitTokens.assign(entryWaitTokens.begin(), entryWaitTokens.end());
            for(usize ticketOffset = 0u; ticketOffset < entry.timingTicketCount; ++ticketOffset){
                if(allTimingTickets[entry.timingTicketOffset + ticketOffset]->prepareSubmissionAfterCommandListValidation(Span<CommandList* const>(recordedPacket->commandLists.data(), recordedPacket->commandListCount), ticketWaitTokens)){
                    ++entry.preparedTimingTicketCount;
                    continue;
                }
                while(entry.preparedTimingTicketCount > 0u)
                    allTimingTickets[entry.timingTicketOffset + --entry.preparedTimingTicketCount]->rollbackPreparedSubmission();
                truncateTimingTickets(entry.timingTicketOffset);
                truncateWaitTokens(entry.waitTokenOffset);
                truncateWaitHostSignals(entry.waitHostSignalOffset);
                return false;
            }
        }

        entry.ownershipBeginCount = ownerships.count();
        for(u8 commandListIndex = 0u; commandListIndex < recordedPacket->commandListCount; ++commandListIndex){
            if(ownerships.acquire(*recordedPacket->commandLists[commandListIndex]))
                continue;
            ownerships.popTo(entry.ownershipBeginCount);
            while(entry.preparedTimingTicketCount > 0u)
                allTimingTickets[entry.timingTicketOffset + --entry.preparedTimingTicketCount]->rollbackPreparedSubmission();
            truncateTimingTickets(entry.timingTicketOffset);
            truncateWaitTokens(entry.waitTokenOffset);
            truncateWaitHostSignals(entry.waitHostSignalOffset);
            return false;
        }

        for(const QueueSubmissionToken& waitToken : entryWaitTokens){
            if(validateWaitTokenCached(waitToken))
                continue;
            ownerships.popTo(entry.ownershipBeginCount);
            while(entry.preparedTimingTicketCount > 0u)
                allTimingTickets[entry.timingTicketOffset + --entry.preparedTimingTicketCount]->rollbackPreparedSubmission();
            truncateTimingTickets(entry.timingTicketOffset);
            truncateWaitTokens(entry.waitTokenOffset);
            truncateWaitHostSignals(entry.waitHostSignalOffset);
            return false;
        }

        if(!__hidden_gpu_task_scheduler_submission::ResolveExecuteCpuTaskHostSignals(entryExecuteCpuTasks, entry.waitHostSignalOffset, device(), cpuHostSignalCache, allWaitHostSignals)){
            ownerships.popTo(entry.ownershipBeginCount);
            while(entry.preparedTimingTicketCount > 0u)
                allTimingTickets[entry.timingTicketOffset + --entry.preparedTimingTicketCount]->rollbackPreparedSubmission();
            truncateTimingTickets(entry.timingTicketOffset);
            truncateWaitTokens(entry.waitTokenOffset);
            truncateWaitHostSignals(entry.waitHostSignalOffset);
            return false;
        }
        entry.waitHostSignalCount = allWaitHostSignals.size() - entry.waitHostSignalOffset;

        if(entry.waitTokenCount != 0u)
            entry.waitStatistics = GpuPacketRuntimeDetail::CountPacketWaitStatistics(batchQueue, entryWaitTokens, scratchArena);
        entry.nativeSubmissionInfo.commandListCount = recordedPacket->commandListCount;
        entry.nativeSubmissionInfo.plannedWaitTokenCount = entry.waitStatistics.plannedWaitTokenCount + entry.intraBatchSameQueueElisionCount;
        entry.nativeSubmissionInfo.sameQueueWaitElisionCount = entry.waitStatistics.sameQueueWaitElisionCount + entry.intraBatchSameQueueElisionCount;
        entry.nativeSubmissionInfo.mergedTimelineWaitCount = entry.waitStatistics.mergedTimelineWaitCount;
        return true;
    };

    for(usize entryIndex = 0u; entryIndex < initialBatchCount; ++entryIndex){
        if(!prepareEntry(entryIndex)){
            if(entryIndex == 0u){
                if(outFailedPacket)
                    *outFailedPacket = entries[0u].packet;
                return false;
            }
            trailingSinglePacket = entries[entryIndex].packet;
            break;
        }
        ++activeBatchCount;
    }

    const usize preparedBatchCount = activeBatchCount;
    Vector<GpuSubmissionPacketId, Alloc::ScratchArena> batchPackets(scratchArena);
    batchPackets.resize(preparedBatchCount);
    Vector<GpuPacketSubmissionLease*, Alloc::ScratchArena> batchLeases(scratchArena);
    batchLeases.resize(preparedBatchCount);
    for(usize entryIndex = 0u; entryIndex < preparedBatchCount; ++entryIndex){
        batchPackets[entryIndex] = entries[entryIndex].packet;
        batchLeases[entryIndex] = &entries[entryIndex].submissionLease;
    }
    const usize claimedBatchCount = transaction.beginPacketSubmissionBatch(
        graph,
        compiledGraph,
        Span<const GpuSubmissionPacketId>(batchPackets.data(), preparedBatchCount),
        recordingAttemptGeneration,
        batchLeases.data()
    );
    if(claimedBatchCount == 0u){
        if(outFailedPacket)
            *outFailedPacket = entries[0u].packet;
        return false;
    }
    if(claimedBatchCount < preparedBatchCount){
        ownerships.popTo(entries[claimedBatchCount].ownershipBeginCount);
        for(usize cleanupIndex = claimedBatchCount; cleanupIndex < preparedBatchCount; ++cleanupIndex){
            BatchEntryState& cleanupEntry = entries[cleanupIndex];
            while(cleanupEntry.preparedTimingTicketCount > 0u)
                allTimingTickets[cleanupEntry.timingTicketOffset + --cleanupEntry.preparedTimingTicketCount]->rollbackPreparedSubmission();
        }
        trailingSinglePacket = entries[claimedBatchCount].packet;
        activeBatchCount = claimedBatchCount;
    }
    batchTimingUnwind.abandonOnUnwind();
    batchSubmittingUnwind.arm(activeBatchCount);

    Vector<Device::GraphCommandListBatchEntry, Alloc::ScratchArena> deviceEntries(scratchArena);
    deviceEntries.resize(activeBatchCount);
    for(usize entryIndex = 0u; entryIndex < activeBatchCount; ++entryIndex){
        const BatchEntryState& entry = entries[entryIndex];
        deviceEntries[entryIndex].commandLists = entry.recordedPacket->commandLists.data();
        deviceEntries[entryIndex].numCommandLists = entry.recordedPacket->commandListCount;
        const b8 hasHostWaits = entry.waitHostSignalCount != 0u;
        const b8 nextHasHostWaits = (entryIndex + 1u < activeBatchCount) && entries[entryIndex + 1u].waitHostSignalCount != 0u;
        const b8 hasCompletionBinding = taskCompletionBindings && taskCompletionBindings->packetHasBinding(entry.packet);
        deviceEntries[entryIndex].allowSignalCoalescing =
            (entryIndex + 1u < activeBatchCount)
            && !hasHostWaits
            && !nextHasHostWaits
            && !hasCompletionBinding
            && (planAccess.packetRuntimeFlags(entry.packet.index) & GpuCompiledGraph::PacketRuntimeFlag::HasCrossQueueConsumer) == 0u
        ;
        if(entry.waitTokenCount != 0u)
            deviceEntries[entryIndex].submitDesc.setWaitTokens(Span<const QueueSubmissionToken>(allWaitTokens.data() + entry.waitTokenOffset, entry.waitTokenCount));
        if(entry.waitHostSignalCount != 0u)
            deviceEntries[entryIndex].submitDesc.setWaitHostSignals(Span<const GpuHostSignalToken>(allWaitHostSignals.data() + entry.waitHostSignalOffset, entry.waitHostSignalCount));
    }
    if(trailingHook != nullptr && activeBatchCount == initialBatchCount)
        deviceEntries[activeBatchCount - 1u].submitDesc.setPreSubmitHook(*trailingHook);
    Vector<QueueSubmissionReceipt, Alloc::ScratchArena> receipts(scratchArena);
    receipts.resize(activeBatchCount);

    const Timer submissionBegin = TimerNow();
    const Device::GraphCommandListBatchResult batchResult = device().executeGraphCommandListsBatch(
        Span<const Device::GraphCommandListBatchEntry>(deviceEntries.data(), deviceEntries.size()),
        batchQueue,
        Span<QueueSubmissionReceipt>(receipts.data(), receipts.size())
    );

    if(batchResult.status == Device::GraphCommandListBatchResult::Status::Accepted){
        const f64 batchSeconds = DurationInSeconds<f64>(TimerNow(), submissionBegin);
        const f64 perPacketSeconds = VectorDoubleGetX(VectorDoubleDivide(VectorDoubleReplicate(batchSeconds), VectorDoubleReplicate(static_cast<f64>(activeBatchCount))));
        Vector<GpuGraphSubmissionTransaction::NativeSubmissionInfo, Alloc::ScratchArena> batchNativeInfos(scratchArena);
        batchNativeInfos.resize(activeBatchCount);
        Vector<usize, Alloc::ScratchArena> batchTimingOffsets(scratchArena);
        batchTimingOffsets.resize(activeBatchCount);
        Vector<usize, Alloc::ScratchArena> batchTimingCounts(scratchArena);
        batchTimingCounts.resize(activeBatchCount);
        ownerships.acceptAll();
        if(m_persistentStateTracker){
            for(usize entryIndex = 0u; entryIndex < activeBatchCount; ++entryIndex){
                if(const CommandListResourceStateHandoff* const seed = recordedGraph.packetStateSeed(entries[entryIndex].packet, artifactAccess); seed && seed->valid())
                    m_persistentStateTracker->commitAcceptedHandoff(*seed);
            }
        }
        for(usize entryIndex = 0u; entryIndex < activeBatchCount; ++entryIndex){
            BatchEntryState& entry = entries[entryIndex];
            FOUNDATION_ASSERT(receipts[entryIndex].token.valid() && receipts[entryIndex].token.matchesPhysicalQueue(batchQueue.index, batchQueue.deviceGeneration));
            if(receipts[entryIndex].timelineWaitCount > entry.waitStatistics.timelineWaitCount)
                TerminateInvariant();
            entry.nativeSubmissionInfo.timelineWaitCount = receipts[entryIndex].timelineWaitCount;
            entry.nativeSubmissionInfo.inheritedTimelineWaitElisionCount = entry.waitStatistics.timelineWaitCount - receipts[entryIndex].timelineWaitCount;
            entry.nativeSubmissionInfo.submissionSeconds = perPacketSeconds;
            batchNativeInfos[entryIndex] = entry.nativeSubmissionInfo;
            batchTimingOffsets[entryIndex] = entry.timingTicketOffset;
            batchTimingCounts[entryIndex] = entry.timingTicketCount;
        }

        b8 batchAccepted = false;
        {
            ScopedLock resolutionLock(transaction.m_resolutionMutex);
            batchTimingUnwind.release();
            batchSubmittingUnwind.release();
            batchAccepted = transaction.acceptSubmittingPacketBatch(
                compiledGraph,
                Span<const GpuSubmissionPacketId>(batchPackets.data(), activeBatchCount),
                receipts.data(),
                batchLeases.data(),
                batchNativeInfos.data(),
                allTimingTickets.data(),
                batchTimingOffsets.data(),
                batchTimingCounts.data(),
                taskAcceptedCallbacks,
                graph,
                outFailedPacket
            );
        }
        if(taskCompletionBindings){
            for(usize entryIndex = 0u; entryIndex < activeBatchCount; ++entryIndex)
                taskCompletionBindings->attachPacket(device(), entries[entryIndex].packet, receipts[entryIndex].token);
        }
        if(!batchAccepted)
            return false;
    }
    else if(batchResult.status == Device::GraphCommandListBatchResult::Status::NativeSubmitFailed){
        ownerships.clear();
        ScopedLock resolutionLock(transaction.m_resolutionMutex);
        batchTimingUnwind.release();
        batchSubmittingUnwind.release();
        b8 timingResolved = true;
        for(usize entryIndex = 0u; entryIndex < activeBatchCount; ++entryIndex){
            BatchEntryState& entry = entries[entryIndex];
            for(usize ticketOffset = 0u; ticketOffset < entry.timingTicketCount; ++ticketOffset){
                if(!allTimingTickets[entry.timingTicketOffset + ticketOffset]->resolveSubmission({}))
                    timingResolved = false;
            }
            transaction.rejectSubmittingPacket(graph, entry.submissionLease, compiledGraph, planAccess, entry.packet);
            if(entry.submissionLease.valid())
                FOUNDATION_FATAL_ASSERT_MSG(false, "rejected native submission must consume its exact packet lease");
        }
        if(!timingResolved)
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("GPU task graph: Rejected packet failed to discard prepared timing ownership"));
        if(outFailedPacket)
            *outFailedPacket = entries[0u].packet;
        return false;
    }
    else{
        for(usize entryIndex = 0u; entryIndex < activeBatchCount; ++entryIndex){
            BatchEntryState& entry = entries[entryIndex];
            const Timer entryBegin = TimerNow();
            const auto submission = device().executeGraphCommandLists(entry.recordedPacket->commandLists.data(), entry.recordedPacket->commandListCount, batchQueue, deviceEntries[entryIndex].submitDesc);
            const QueueSubmissionToken token = submission ? submission->token : QueueSubmissionToken{};
            const usize emittedTimelineWaitCount = submission ? submission->timelineWaitCount : 0u;
            if(!token.valid()){
                ownerships.clear();
                ScopedLock resolutionLock(transaction.m_resolutionMutex);
                batchTimingUnwind.release();
                batchSubmittingUnwind.release();
                b8 timingResolved = true;
                for(usize rejectIndex = entryIndex; rejectIndex < activeBatchCount; ++rejectIndex){
                    BatchEntryState& rejectEntry = entries[rejectIndex];
                    for(usize ticketOffset = 0u; ticketOffset < rejectEntry.timingTicketCount; ++ticketOffset){
                        if(!allTimingTickets[rejectEntry.timingTicketOffset + ticketOffset]->resolveSubmission({}))
                            timingResolved = false;
                    }
                    transaction.rejectSubmittingPacket(graph, rejectEntry.submissionLease, compiledGraph, planAccess, rejectEntry.packet);
                    if(rejectEntry.submissionLease.valid())
                        FOUNDATION_FATAL_ASSERT_MSG(false, "rejected native submission must consume its exact packet lease");
                }
                if(!timingResolved)
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("GPU task graph: Rejected packet failed to discard prepared timing ownership"));
                if(outFailedPacket)
                    *outFailedPacket = entry.packet;
                return false;
            }

            ownerships.acceptNext(entry.recordedPacket->commandListCount);
            if(m_persistentStateTracker){
                if(const CommandListResourceStateHandoff* const seed = recordedGraph.packetStateSeed(entry.packet, artifactAccess); seed && seed->valid())
                    m_persistentStateTracker->commitAcceptedHandoff(*seed);
            }
            FOUNDATION_ASSERT(token.matchesPhysicalQueue(batchQueue.index, batchQueue.deviceGeneration));
            if(emittedTimelineWaitCount > entry.waitStatistics.timelineWaitCount)
                TerminateInvariant();
            entry.nativeSubmissionInfo.timelineWaitCount = emittedTimelineWaitCount;
            entry.nativeSubmissionInfo.inheritedTimelineWaitElisionCount = entry.waitStatistics.timelineWaitCount - emittedTimelineWaitCount;
            entry.nativeSubmissionInfo.submissionSeconds = DurationInSeconds<f64>(TimerNow(), entryBegin);

            b8 accepted = false;
            {
                ScopedLock resolutionLock(transaction.m_resolutionMutex);
                batchTimingUnwind.advanceTo(entryIndex + 1u);
                batchSubmittingUnwind.advanceTo(entryIndex + 1u);
                accepted = transaction.acceptSubmittingPacket(
                    graph,
                    entry.submissionLease,
                    compiledGraph,
                    entry.packet,
                    token,
                    entry.nativeSubmissionInfo,
                    entry.timingTicketCount != 0u ? allTimingTickets.data() + entry.timingTicketOffset : nullptr,
                    entry.timingTicketCount,
                    taskAcceptedCallbacks
                );
                if(!accepted){
                    ownerships.clear();
                    batchTimingUnwind.release();
                    batchSubmittingUnwind.release();
                    b8 timingResolved = true;
                    for(usize rejectIndex = entryIndex + 1u; rejectIndex < activeBatchCount; ++rejectIndex){
                        BatchEntryState& rejectEntry = entries[rejectIndex];
                        for(usize ticketOffset = 0u; ticketOffset < rejectEntry.timingTicketCount; ++ticketOffset){
                            if(!allTimingTickets[rejectEntry.timingTicketOffset + ticketOffset]->resolveSubmission({}))
                                timingResolved = false;
                        }
                        transaction.rejectSubmittingPacket(graph, rejectEntry.submissionLease, compiledGraph, planAccess, rejectEntry.packet);
                    }
                    if(!timingResolved)
                        NWB_LOGGER_ERROR(FOUNDATION_TEXT("GPU task graph: Rejected packet failed to discard prepared timing ownership"));
                    if(outFailedPacket)
                        *outFailedPacket = entry.packet;
                }
            }
            if(taskCompletionBindings)
                taskCompletionBindings->attachPacket(device(), entry.packet, token);
            if(!accepted)
                return false;
        }
        batchTimingUnwind.release();
        batchSubmittingUnwind.release();
    }

    if(trailingSinglePacket.valid()){
        const QueueSubmissionPreSubmitHook* const trailingHook = bindings.collectPacket(trailingSinglePacket, collectedTimingTickets);
        if(!submitPacketWithinSubmissionOperation(
            declarationAccess,
            compiledGraph,
            planAccess,
            recordedGraph,
            artifactAccess,
            trailingSinglePacket,
            Span<const NotNull<GpuTimingSubmissionTicket*>>(collectedTimingTickets.data(), collectedTimingTickets.size()),
            trailingHook,
            taskAcceptedCallbacks,
            cpuHostSignalCache,
            taskCompletionBindings,
            scratchArena,
            graph,
            transaction
        )){
            if(outFailedPacket)
                *outFailedPacket = trailingSinglePacket;
            return false;
        }
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

